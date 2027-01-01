/* SPDX-License-Identifier: MPL-2.0 */
#include "controller.h"
#include "acpi_i2c.h"
#include <stddef.h>
#include "devicetree_address.h"
#include "i2c_private.h"
#include <common/bcm_gpio.h>
#include <common/bcm_i2c.h>
#include <common/endian.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <libraries/pcitags.h>
#include "tree_client.h"
#include "exec_client.h"
#include "pci_client.h"
#ifndef __amigaos4__
#include <proto/timer.h>
#endif

static BOOL matches(APTR DeviceTreeBase, APTR key, const char *name, const char *expected)
{
    APTR property = DT_FindProperty(key, name);
    if (!property) {
        return FALSE;
    }

    const UBYTE *s = DT_GetPropValue(property);
    ULONG length = DT_GetPropLen(property);
    for (ULONG pos = 0; s && pos < length;) {
        ULONG first = pos, i = 0;
        while (pos < length && s[pos]) {
            ++pos;
        }
        if (pos == length) {
            return FALSE;
        }
        while (first + i < pos && expected[i] && s[first + i] == expected[i]) {
            ++i;
        }
        if (i == pos - first && !expected[i]) {
            return TRUE;
        }
        ++pos;
    }
    return FALSE;
}

static APTR alias(APTR DeviceTreeBase, const char *key, const char *name)
{
    APTR aliases = DT_OpenKey(key);
    if (!aliases) {
        return NULL;
    }
    APTR prop = DT_FindProperty(aliases, name);
    const char *value = prop ? DT_GetPropValue(prop) : NULL;
    ULONG length = prop ? DT_GetPropLen(prop) : 0;
    APTR result = NULL;
    if (value && length > 1 && value[0] == '/' && !value[length - 1]) {
        result = DT_OpenKey(value);
    }
    DT_CloseKey(aliases);
    return result;
}

static struct I2CBus *newBus(struct I2CDriver *driver, APTR node)
{
    struct ExecBase *SysBase = driver->base.SysBase;
#ifdef __amigaos4__
    const struct TagItem tags[] = {
        {AVT_Type, MEMF_SHARED}, {AVT_ClearWithValue, 0}, {TAG_DONE, 0}
    };
    struct I2CBus *bus = AllocVecTagList(sizeof(*bus), tags);
#else
    struct I2CBus *bus = AllocMem(sizeof(*bus), MEMF_PUBLIC | MEMF_CLEAR);
#endif
    if (bus) {
        bus->node = node;
        bus->next = driver->buses;
        driver->buses = bus;
    }
    return bus;
}

static void freeBus(struct I2CDriver *driver, struct I2CBus *bus)
{
    struct ExecBase *SysBase = driver->base.SysBase;
#ifdef __amigaos4__
    FreeVec(bus);
#else
    FreeMem(bus, sizeof(*bus));
#endif
}

#ifndef __amigaos4__
static BOOL findBsc(struct I2CDriver *driver, APTR root)
{
    APTR DeviceTreeBase = driver->tree;
    APTR controller = alias(DeviceTreeBase, "/__symbols__", "i2c0if");
    if (!controller) {
        controller = alias(DeviceTreeBase, "/aliases", "i2c0");
        /* Raspberry Pi aliases can name a channel of the pinctrl mux.
         * Its i2c-parent phandle identifies the underlying BSC. */
        APTR mux = controller ? DT_GetParent(controller) : NULL;
        if (mux && matches(DeviceTreeBase, mux, "compatible", "i2c-mux-pinctrl")) {
            APTR parent = DT_FindProperty(mux, "i2c-parent");
            APTR soc = DT_GetParent(mux);
            DT_CloseKey(controller);
            controller = NULL;
            if (parent && DT_GetPropLen(parent) == sizeof(ULONG) && soc) {
                const ULONG *wanted = DT_GetPropValue(parent);
                APTR child = NULL;
                while (wanted && *wanted && (child = DT_GetChild(soc, child))) {
                    APTR prop = DT_FindProperty(child, "phandle");
                    if (prop && DT_GetPropLen(prop) == sizeof(ULONG)) {
                        const ULONG *handle = DT_GetPropValue(prop);
                        if (handle && *handle == *wanted) {
                            controller = child;
                            break;
                        }
                    }
                }
            }
        }
    }
    if (!controller || !matches(DeviceTreeBase, controller, "compatible", "brcm,bcm2835-i2c")) {
        return FALSE;
    }
    APTR gpio = dtFindCompatible(DeviceTreeBase, root, NULL, "brcm,bcm2835-gpio");
    if (!gpio) {
        gpio = dtFindCompatible(DeviceTreeBase, root, NULL, "brcm,bcm2711-gpio");
    }
    ULONG i2c_address, gpio_address, size;
    if (!gpio || !dtGetRegister(DeviceTreeBase, controller, 0, &i2c_address, &size) ||
        size < sizeof(tI2cRegs) || !dtGetRegister(DeviceTreeBase, gpio, 0, &gpio_address, &size) ||
        size < offsetof(tGpioRegs, GPPUDCLK) + sizeof(ULONG) * 2) {
        return FALSE;
    }
    struct I2CBus *bus = newBus(driver, controller);
    if (!bus) {
        return FALSE;
    }
    bus->registers = (volatile UBYTE *)i2c_address;
    driver->default_bus = bus;
    driver->base.I2cHwRegs = (APTR)i2c_address;
    bus->init = initBsc;
    bus->transfer = bscTransfer;
    bus->gpio = (APTR)gpio_address;
    return TRUE;
}

#endif

static BOOL integer(APTR DeviceTreeBase, APTR node, const char *name, ULONG *value)
{
    APTR prop = DT_FindProperty(node, name);
    if (!prop || DT_GetPropLen(prop) != 8) {
        return FALSE;
    }
    const ULONG *cells = DT_GetPropValue(prop);
    if (!cells || cells[0]) {
        return FALSE;
    }
    *value = cells[1];
    return TRUE;
}

static struct pci_dev *acpiFunction(struct I2CDriver *driver, APTR key, unsigned depth)
{
    APTR DeviceTreeBase = driver->tree;
    I2CPciClient *PCIEBase = driver->pci;
    APTR parent = DT_GetParent(key);
    ULONG adr, bus = 0;
    if (depth > 32 || !parent || !integer(DeviceTreeBase, key, "acpi,adr", &adr) ||
        (adr >> 16) > 31 || (adr & 65535) > 7) {
        return NULL;
    }
    if (matches(DeviceTreeBase, parent, "acpi,hid", "PNP0A08") ||
        matches(DeviceTreeBase, parent, "acpi,hid", "PNP0A03")) {
        ULONG segment;
        if (DT_FindProperty(parent, "acpi,seg") &&
            (!integer(DeviceTreeBase, parent, "acpi,seg", &segment) || segment)) {
            return NULL;
        }
        if (DT_FindProperty(parent, "acpi,bbn") && !integer(DeviceTreeBase, parent, "acpi,bbn", &bus)) {
            return NULL;
        }
    } else {
        struct pci_dev *bridge = acpiFunction(driver, parent, depth + 1);
        if (!bridge || (bridge->devclass >> 8) != 0x0604) {
            return NULL;
        }
        bus = pci_read_config_byte(0x19, bridge);
    }
    return bus <= 255 ? pci_find_slot(bus, (adr >> 16) * 8 + (adr & 7)) : NULL;
}

/* PME_Status is write-one-to-clear. Preserve a pending wake event. */
static void setPowerState(I2CPciClient *PCIEBase, struct pci_dev *board,
    ULONG offset, UWORD control, UWORD state)
{
    pci_write_config_word(offset, (control & ~0x8003U) | state, board);
}

static BOOL wakeBus(struct I2CDriver *driver, struct I2CBus *bus)
{
    I2CPciClient *PCIEBase = driver->pci;
    struct ExecBase *SysBase = driver->base.SysBase;
    ULONG capability = FindCapability(bus->board, 1);
    if (!capability) {
        return TRUE;
    }
    if (capability > 0xf8) {
        return FALSE;
    }

    ULONG offset = capability + 4;
    UWORD control = pci_read_config_word(offset, bus->board);
    UWORD state = control & 3;
    if (!state) {
        return TRUE;
    }
    /* A reset on return from D3 could discard the firmware's BAR assignment. */
    if (control == 0xffff || (state == 3 && !(control & 8))) {
        return FALSE;
    }

#ifdef __amigaos4__
    struct MsgPort *replies = AllocSysObject(ASOT_PORT, NULL);
    if (!replies) {
        return FALSE;
    }

    const struct TagItem tags[] = {
        {ASOIOR_Size, sizeof(struct TimeRequest)},
        {ASOIOR_ReplyPort, (ULONG)replies},
        {TAG_DONE, 0}
    };
    struct TimeRequest *timer = AllocSysObject(ASOT_IOREQUEST, tags);
    BOOL waited = FALSE;
    if (timer) {
        if (!OpenDevice(TIMERNAME, UNIT_MICROHZ, &timer->Request, 0)) {
            bus->power_offset = offset;
            bus->previous_power = state;
            setPowerState(PCIEBase, bus->board, offset, control, 0);

            /* PCI PM requires 10 ms after D3hot -> D0 before accessing the device. */
            timer->Request.io_Command = TR_ADDREQUEST;
            timer->Time.Seconds = 0;
            timer->Time.Microseconds = 10000;
            waited = DoIO(&timer->Request) == 0;
            CloseDevice(&timer->Request);
        }
        FreeSysObject(ASOT_IOREQUEST, timer);
    }
    FreeSysObject(ASOT_PORT, replies);
#else
    struct timerequest timer = {0};
    struct IORequest *io = &timer.tr_node;
    io->io_Message.mn_Length = sizeof(timer);
    if (OpenDevice(TIMERNAME, UNIT_MICROHZ, io, 0)) {
        return FALSE;
    }
    struct Device *TimerBase = io->io_Device;
    struct EClockVal start, now;
    ULONG frequency = ReadEClock(&start);
    if (frequency) {
        bus->power_offset = offset;
        bus->previous_power = state;
        setPowerState(PCIEBase, bus->board, offset, control, 0);
        /* PCI PM requires 10 ms after D3hot -> D0. Round up a timer tick. */
        ULONG ticks = frequency / 100 + (frequency % 100 != 0) + 1;
        ReadEClock(&start);
        do {
            ReadEClock(&now);
        } while ((ULONG)(now.ev_lo - start.ev_lo) < ticks);
    }
    CloseDevice(io);
    BOOL waited = frequency != 0;
#endif
    return waited && !(pci_read_config_word(offset, bus->board) & 3);
}

/* Intel mobile PCH I/O datasheet, vol. 2, section 16.3.1.
 * The low two bits release the I2C core. DMA has its own reset bit. */
enum { LPSS_RESETS = 0x204, LPSS_I2C_RELEASE = 3, DW_COMP_TYPE = 0xfc };

static BOOL enablePciController(I2CPciClient *PCIEBase, struct I2CBus *bus)
{
    UBYTE *regs = (UBYTE *)bus->registers;
    ULONG reset = pci_inl(regs + LPSS_RESETS);
    if (reset == 0xffffffff) {
        return FALSE;
    }

    bus->released_reset = ~reset & LPSS_I2C_RELEASE;
    if (bus->released_reset) {
        pci_outl(reset | LPSS_I2C_RELEASE, regs + LPSS_RESETS);
    }

    for (unsigned count = 0; count < 10000; ++count) {
        if (pci_inl(regs + DW_COMP_TYPE) == 0x44570140UL) {
            return TRUE;
        }
    }
    return FALSE;
}

static void releaseBus(struct I2CDriver *driver, struct I2CBus *bus)
{
    I2CPciClient *PCIEBase = driver->pci;
    if (bus->board) {
        if (bus->released_reset) {
            UBYTE *reg = (UBYTE *)bus->registers + LPSS_RESETS;
            ULONG reset = pci_inl(reg);
            if (reset != 0xffffffff) {
                pci_outl(reset & ~bus->released_reset, reg);
                pci_inl(reg);
            }
        }
        if (bus->enabled_memory) {
            UWORD command = pci_read_config_word(4, bus->board);
            pci_write_config_word(4, command & ~2, bus->board);
        }
        if (bus->power_offset) {
            UWORD control = pci_read_config_word(bus->power_offset, bus->board);
            if (control != 0xffff) {
                setPowerState(PCIEBase, bus->board, bus->power_offset, control, bus->previous_power);
            }
        }
        struct TagItem tags[] = {{PRM_BoardOwner, 0}, {TAG_DONE, 0}};
        SetBoardAttrsA(bus->board, tags);
    }
}

static void findPciBus(struct I2CDriver *driver, struct pci_dev *board)
{
    I2CPciClient *PCIEBase = driver->pci;
    /* Sunrise Point-LP exposes up to six DesignWare Serial IO I2C functions. */
    if (board->vendor != 0x8086 || board->device < 0x9d60 || board->device > 0x9d65) {
        return;
    }

    ++driver->described_buses;
    ULONG address = 0, size = 0, flags = 0;
    struct TagItem attrs[] = {
        {PRM_MemoryAddr0, (ULONG)&address}, {PRM_MemorySize0, (ULONG)&size},
        {PRM_MemoryFlags0, (ULONG)&flags}, {TAG_DONE, 0}
    };
    if (GetBoardAttrsA(board, attrs) != 3 || !address || (flags & 1) ||
        size < LPSS_RESETS + 4 || size - 1 > ~0UL - address) {
        return;
    }

    struct I2CBus *bus = newBus(driver, NULL);
    if (!bus) {
        return;
    }
    bus->owner.ln_Name = "i2c.library";
    struct TagItem owner[] = {{PRM_BoardOwner, (ULONG)&bus->owner}, {TAG_DONE, 0}};
    if (SetBoardAttrsA(board, owner)) {
        bus->board = board;
        if (wakeBus(driver, bus)) {
            UWORD command = pci_read_config_word(4, board);
            if (command != 0xffff && !(command & 2)) {
                pci_write_config_word(4, command | 2, board);
                bus->enabled_memory = TRUE;
            }
            command = pci_read_config_word(4, board);
            if (command != 0xffff && (command & 2)) {
                bus->registers = (volatile UBYTE *)address;
                if (enablePciController(PCIEBase, bus)) {
                    bus->transfer = designWareTransfer;
                    return;
                }
            }
        }
        releaseBus(driver, bus);
    }
    driver->buses = bus->next;
    freeBus(driver, bus);
}

/* Each enabled peripheral's GenericSerialBus resource names its controller.
 * Select a rate all described targets can use; no motherboard-specific path
 * or fallback address is introduced. Keep firmware SCL count registers. */
static void findBusTiming(struct I2CDriver *driver, APTR root)
{
    APTR DeviceTreeBase = driver->tree;
    APTR key = NULL;
    while ((key = dtFindCompatible(DeviceTreeBase, root, key, "acpi,device"))) {
        if (DT_FindProperty(key, "acpi,alias")) {
            continue;
        }
        APTR prop = DT_FindProperty(key, "acpi,crs");
        if (!prop) {
            continue;
        }
        const UBYTE *resources = DT_GetPropValue(prop);
        ULONG length = DT_GetPropLen(prop);
        struct AcpiI2CConnection connection;
        int found;
        for (unsigned index = 0; (found = acpiI2CConnection(resources, length, index, &connection)) > 0; ++index) {
            for (struct I2CBus *bus = driver->buses; bus; bus = bus->next) {
                APTR path = bus->node ? DT_FindProperty(bus->node, "acpi,path") : NULL;
                if (!bus->board || !path || !acpiI2CPathMatches(connection.source, connection.source_length,
                    DT_GetPropValue(path), DT_GetPropLen(path))) {
                    continue;
                }
                if (connection.frequency != 100000 && connection.frequency != 400000) {
                    bus->timing_invalid = TRUE;
                } else if (!bus->frequency || connection.frequency < bus->frequency) {
                    bus->frequency = connection.frequency;
                }
            }
        }
        if (found < 0) {
            // A malformed resource on this controller's own child must not
            // silently leave that child's speed constraint unaccounted for.
            APTR parent = DT_GetParent(key);
            for (struct I2CBus *bus = driver->buses; bus; bus = bus->next) {
                if (bus->board && bus->node == parent) {
                    bus->timing_invalid = TRUE;
                }
            }
        }
    }
}

BOOL discoverI2C(struct I2CDriver *driver)
{
    struct ExecBase *SysBase = driver->base.SysBase;
    APTR DeviceTreeBase = OpenResource("devicetree.resource");
    if (!DeviceTreeBase) {
        return FALSE;
    }
#ifdef __amigaos4__
    DeviceTreeBase = GetInterface(DeviceTreeBase, "main", 1, NULL);
    if (!DeviceTreeBase) {
        return FALSE;
    }
#endif
    driver->tree = DeviceTreeBase;
    APTR root = DT_OpenKey("/");
    if (!root) {
        releaseI2C(driver);
        return FALSE;
    }

    APTR key = NULL;
#ifndef __amigaos4__
    // On OS4 only use BARs mapped by pcie.library. A raw device-tree
    // register address alone does not grant access to that physical page.
    findBsc(driver, root);

    while ((key = dtFindCompatible(DeviceTreeBase, root, key, "snps,designware-i2c"))) {
        ++driver->described_buses;
        ULONG address, size;
        if (dtGetRegister(DeviceTreeBase, key, 0, &address, &size) && address &&
            size >= 0x100 && rd32le((UBYTE *)address + 0xfc) == 0x44570140UL) {
            struct I2CBus *bus = newBus(driver, key);
            if (bus) {
                bus->registers = (volatile UBYTE *)address;
                bus->transfer = designWareTransfer;
            }
        }
    }

#endif
    struct Library *library = OpenLibrary("pcie.library", 2);
    if (!library) {
        library = OpenLibrary("bcmpcie.library", 2);
    }

#ifdef __amigaos4__
    if (library) {
        driver->pci = (APTR)GetInterface(library, "main", 1, NULL);
        if (!driver->pci) {
            CloseLibrary(library);
        }
    }
#else
    driver->pci = library;
#endif
    I2CPciClient *PCIEBase = driver->pci;

    if (PCIEBase) {
        struct pci_dev *board = NULL;
        while ((board = pci_find_device(0xffff, 0xffff, board))) {
            findPciBus(driver, board);
        }

        /* ACPI identifies the bus used by each peripheral. A PCI controller
         * without an ACPI companion can still be selected by its board. */
        key = NULL;
        while ((key = dtFindCompatible(DeviceTreeBase, root, key, "acpi,device"))) {
            if (!DT_FindProperty(key, "acpi,alias") && DT_FindProperty(key, "acpi,adr")) {
                board = acpiFunction(driver, key, 0);
                for (struct I2CBus *bus = driver->buses; board && bus; bus = bus->next) {
                    if (board == bus->board && !bus->node) {
                        bus->node = key;
                        break;
                    }
                }
            }
        }
    }

    findBusTiming(driver, root);

    APTR preferred = alias(DeviceTreeBase, "/aliases", "i2c0");
    if (preferred) {
        struct I2CBus *bus = FindI2CBus(preferred, &driver->base);
        if (bus) {
            driver->default_bus = bus;
        }
        DT_CloseKey(preferred);
    } else if (!driver->default_bus && driver->described_buses == 1 && driver->buses) {
        driver->default_bus = driver->buses;
    }
    DT_CloseKey(root);
    if (!driver->buses) {
        releaseI2C(driver);
        return FALSE;
    }
    return TRUE;
}

void releaseI2C(struct I2CDriver *driver)
{
    struct ExecBase *SysBase = driver->base.SysBase;
    while (driver->buses) {
        struct I2CBus *bus = driver->buses;
        driver->buses = bus->next;
        releaseBus(driver, bus);
        freeBus(driver, bus);
    }
    if (driver->pci) {
#ifdef __amigaos4__
        struct Library *library = driver->pci->Data.LibBase;
        DropInterface((struct Interface *)driver->pci);
        CloseLibrary(library);
#else
        CloseLibrary(driver->pci);
#endif
        driver->pci = NULL;
    }
#ifdef __amigaos4__
    if (driver->tree) {
        DropInterface(driver->tree);
    }
#endif
    driver->tree = NULL;
    driver->default_bus = NULL;
    driver->described_buses = 0;
    driver->base.I2cHwRegs = NULL;
}

APTR FindI2CBus(REGARG(APTR controller, "a0"), REGARG(struct I2C_Base *base, "a6"))
{
    struct I2CDriver *driver = (struct I2CDriver *)base;
    if (!controller) {
        return driver->default_bus;
    }
    for (struct I2CBus *bus = driver->buses; bus; bus = bus->next) {
        if (bus->node == controller || bus->board == controller) {
            return bus;
        }
    }
    return NULL;
}

ULONG transferI2C(struct I2C_Base *base, struct I2CBus *bus, struct I2CTransfer *xfer)
{
    struct ExecBase *SysBase = base->SysBase;
    ObtainSemaphore(&base->SemIo);
#ifdef __amigaos4__
    if (((struct I2CDriver *)base)->shutdown) {
        ReleaseSemaphore(&base->SemIo);
        return (I2C_ACTIVE << 16) | (I2C_HARDW_BUSY << 8);
    }
#endif
    base->SendCalls += xfer->write_size || (!xfer->read_size && !xfer->read_only);
    base->RecvCalls += xfer->read_size || xfer->read_only;
    UBYTE error = bus ? bus->transfer(bus, xfer) : I2C_HARDW_BUSY;
    base->SendBytes += xfer->sent;
    base->RecvBytes += xfer->received;
    /* V40 counts either an address NACK or a rejected write as Unheard.
     * A busy controller increments only the call counter. */
    if (error == I2C_NO_REPLY || error == I2C_REJECT) {
        ++base->Unheard;
    } else if (error != I2C_OK && error != I2C_HARDW_BUSY) {
        ++base->Errors;
    }
    ReleaseSemaphore(&base->SemIo);
    return error ? (ULONG)error << 8 : 1;
}

ULONG TransferI2C(REGARG(APTR handle, "a0"), REGARG(const struct I2CRequest *request, "a1"),
    REGARG(struct I2C_Base *base, "a6"))
{
    struct I2CDriver *driver = (struct I2CDriver *)base;
    struct I2CBus *bus = driver->buses;
    while (bus && bus != handle) {
        bus = bus->next;
    }
    if (!bus || !request || request->address > 127 ||
        (request->write_size && !request->write_data) || (request->read_size && !request->read_data)) {
        return I2C_REJECT << 8;
    }
    struct I2CTransfer xfer = {
        .address = request->address, .write = request->write_data, .write_size = request->write_size,
        .read = request->read_data, .read_size = request->read_size
    };
    return transferI2C(base, bus, &xfer);
}
