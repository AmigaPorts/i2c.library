/* SPDX-License-Identifier: MPL-2.0 */
// Compile with the AmigaOS 4 SDK. Exercise real discovery and cleanup
// with one Intel controller described by an ACPI companion node.
#include "controller.h"
#include "i2c_private.h"
#include <devices/timer.h>
#include <exec/exec.h>
#include <interfaces/devicetree.h>
#include <interfaces/exec.h>
#include <interfaces/pcie.h>
#include <interfaces/i2c.h>
#include <libraries/pcitags.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { return __LINE__ % 255 + 1; } } while (0)

enum Failure {
    NONE, TREE, ROOT, PCI, BUS, OWNER, WRONG_TYPE, BAR_WRAP,
    NO_PORT, NO_REQUEST, NO_TIMER, TIMER_ERROR, STUCK_D3, LOSES_BAR
};
static enum Failure failure;
static struct Library resource, pci_library;
static struct DeviceTreeIFace tree;
static struct PCIEIFace pci;
static struct I2CBus bus;
static struct pci_dev other, board = {.vendor = 0x8086, .device = 0x9d60};
static struct ExecBase sys;
static struct ExecIFace exec;
static unsigned root, node, refs, opened, claimed, allocated, selected, touched;
static ULONG regs[256];
static UWORD command;
static BOOL invalid;
static struct MsgPort replies;
static struct TimeRequest timer;
static BOOL port_live, request_live, timer_open, waited;
static UWORD power;
static unsigned transitions;

static APTR allocateObject(struct ExecIFace *self, ULONG type, const struct TagItem *tags)
{
    invalid |= self != &exec || !claimed || power != 0x800b;
    if (type == ASOT_PORT) {
        invalid |= port_live || tags != NULL;
        port_live = failure != NO_PORT;
        return port_live ? &replies : NULL;
    }

    invalid |= type != ASOT_IOREQUEST || !port_live || request_live;
    BOOL size = FALSE, reply = FALSE;
    for (; tags && tags->ti_Tag != TAG_DONE; ++tags) {
        size |= tags->ti_Tag == ASOIOR_Size && tags->ti_Data == sizeof(timer);
        reply |= tags->ti_Tag == ASOIOR_ReplyPort && tags->ti_Data == (ULONG)&replies;
    }
    invalid |= !size || !reply;
    request_live = failure != NO_REQUEST;
    return request_live ? &timer : NULL;
}

static void releaseObject(struct ExecIFace *self, ULONG type, APTR object)
{
    invalid |= self != &exec || timer_open || !port_live;
    if (type == ASOT_PORT) {
        invalid |= request_live || object != &replies;
        port_live = FALSE;
    } else {
        invalid |= type != ASOT_IOREQUEST || !request_live || object != &timer;
        request_live = FALSE;
    }
}

static LONG openTimer(struct ExecIFace *self, CONST_STRPTR name, ULONG unit, struct IORequest *io, ULONG flags)
{
    invalid |= self != &exec || !request_live || io != &timer.Request || timer_open ||
        strcmp(name, TIMERNAME) || unit != UNIT_MICROHZ || flags;
    timer_open = failure != NO_TIMER;
    return timer_open ? 0 : -1;
}

static APTR closeTimer(struct ExecIFace *self, struct IORequest *io)
{
    invalid |= self != &exec || !timer_open || io != &timer.Request || !waited;
    timer_open = FALSE;
    return NULL;
}

static BYTE delayTimer(struct ExecIFace *self, struct IORequest *io)
{
    invalid |= self != &exec || !timer_open || io != &timer.Request || transitions != 1 ||
        io->io_Command != TR_ADDREQUEST || timer.Time.Seconds || timer.Time.Microseconds != 10000;
    waited = TRUE;
    return failure == TIMER_ERROR ? -1 : 0;
}

static APTR resourceByName(struct ExecIFace *self, CONST_STRPTR name)
{
    invalid |= self != &exec || strcmp(name, "devicetree.resource") != 0;
    return &resource;
}

static struct Library *openPci(struct ExecIFace *self, CONST_STRPTR name, ULONG version)
{
    invalid |= self != &exec || strcmp(name, "pcie.library") != 0 || version != 2;
    ++opened;
    return &pci_library;
}

static APTR closePci(struct ExecIFace *self, struct Library *lib)
{
    invalid |= self != &exec || lib != &pci_library || !opened || claimed || allocated;
    --opened;
    return NULL;
}

static struct Interface *obtain(struct ExecIFace *self, struct Library *lib, CONST_STRPTR name,
    ULONG version, const struct TagItem *tags)
{
    invalid |= self != &exec || strcmp(name, "main") != 0 || version != 1 || tags != NULL;
    invalid |= lib != &resource && lib != &pci_library;
    if ((lib == &resource && failure == TREE) || (lib == &pci_library && failure == PCI)) {
        return NULL;
    }
    ++refs;
    return lib == &resource ? (APTR)&tree : (APTR)&pci;
}

static void drop(struct ExecIFace *self, struct Interface *iface)
{
    invalid |= self != &exec || !refs || claimed || allocated;
    invalid |= (APTR)iface != &tree && (APTR)iface != &pci;
    --refs;
}

static APTR allocate(struct ExecIFace *self, ULONG size, const struct TagItem *tags)
{
    invalid |= self != &exec || size != sizeof(bus) || !tags || allocated;
    if (failure == BUS) {
        return NULL;
    }
    ++allocated;
    memset(&bus, 0, sizeof(bus));
    return &bus;
}

static void freeBus(struct ExecIFace *self, APTR memory)
{
    invalid |= self != &exec || memory != &bus || !allocated || claimed;
    --allocated;
}

static APTR openKey(struct DeviceTreeIFace *self, CONST_STRPTR name)
{
    invalid |= self != &tree;
    return failure != ROOT && !strcmp(name, "/") ? &root : NULL;
}

static void closeKey(struct DeviceTreeIFace *self, APTR key)
{
    invalid |= self != &tree || key != &root;
}

static APTR child(struct DeviceTreeIFace *self, APTR key, APTR prev)
{
    invalid |= self != &tree;
    return key == &root && !prev ? &node : NULL;
}

static APTR parent(struct DeviceTreeIFace *self, APTR key)
{
    invalid |= self != &tree || key != &node;
    return &root;
}

static ULONG adr[] = {0, 0x150000};
static char compatible[] = "acpi,device", hid[] = "PNP0A08";

static APTR property(struct DeviceTreeIFace *self, APTR key, CONST_STRPTR name)
{
    invalid |= self != &tree;
    if (key == &root && !strcmp(name, "acpi,hid")) {
        return hid;
    }
    if (key == &node && !strcmp(name, "compatible")) {
        return compatible;
    }
    return key == &node && !strcmp(name, "acpi,adr") ? adr : NULL;
}

static ULONG length(struct DeviceTreeIFace *self, APTR prop)
{
    invalid |= self != &tree;
    return prop == adr ? sizeof(adr) : prop == hid ? sizeof(hid) : sizeof(compatible);
}

static CONST_APTR value(struct DeviceTreeIFace *self, APTR prop)
{
    invalid |= self != &tree;
    return prop;
}

static struct pci_dev *next(struct PCIEIFace *self, UWORD vendor, UWORD device, struct pci_dev *prev)
{
    invalid |= self != &pci || vendor != 0xffff || device != 0xffff;
    return !prev ? &other : prev == &other ? &board : NULL;
}

static struct pci_dev *slot(struct PCIEIFace *self, UBYTE number, ULONG devfn)
{
    invalid |= self != &pci || number != 0 || devfn != 0x15 * 8;
    ++selected;
    return &board;
}

static ULONG attributes(struct PCIEIFace *self, struct pci_dev *dev, struct TagItem *tags)
{
    invalid |= self != &pci || dev != &board || tags[0].ti_Tag != PRM_MemoryAddr0 ||
        tags[1].ti_Tag != PRM_MemorySize0 || tags[2].ti_Tag != PRM_MemoryFlags0;
    *(ULONG *)tags[0].ti_Data = failure == BAR_WRAP ? 0xfffffe00UL : (ULONG)regs;
    *(ULONG *)tags[1].ti_Data = sizeof(regs);
    *(ULONG *)tags[2].ti_Data = 0;
    return 3;
}

static BOOL owner(struct PCIEIFace *self, struct pci_dev *dev, struct TagItem *tags)
{
    invalid |= self != &pci || dev != &board || tags[0].ti_Tag != PRM_BoardOwner;
    if (tags[0].ti_Data) {
        invalid |= claimed || tags[0].ti_Data != (ULONG)&bus.owner;
        claimed = failure != OWNER;
        return claimed;
    }
    invalid |= !claimed || command || regs[0x204 / 4];
    claimed = 0;
    return TRUE;
}

static ULONG capability(struct PCIEIFace *self, struct pci_dev *dev, UBYTE id)
{
    invalid |= self != &pci || dev != &board || !claimed || id != 1;
    return power ? 0x80 : 0;
}

static UWORD readCommand(struct PCIEIFace *self, UBYTE reg, struct pci_dev *dev)
{
    if (reg == 0x84) {
        invalid |= self != &pci || dev != &board || !claimed || (transitions && !waited);
        return power;
    }
    invalid |= power && (power != 0x8008 || !waited);
    invalid |= self != &pci || dev != &board || !claimed || reg != 4;
    return command;
}

static void writeCommand(struct PCIEIFace *self, UBYTE reg, UWORD word, struct pci_dev *dev)
{
    if (reg == 0x84) {
        invalid |= self != &pci || dev != &board || !claimed || command || transitions > 1;
        invalid |= transitions ? (word != 11 || !waited) : (word != 8 || !timer_open);
        ++transitions;
        if (failure != STUCK_D3) {
            power = word | 0x8000;
        }
        return;
    }
    invalid |= self != &pci || dev != &board || !claimed || reg != 4 || word != (command ^ 2);
    command = word;
}

static ULONG readReg(struct PCIEIFace *self, APTR address)
{
    invalid |= self != &pci || !claimed || command != 2;
    ++touched;
    if (address == &regs[0xfc / 4]) {
        return failure == WRONG_TYPE ? 0 : 0x44570140;
    }
    invalid |= address != &regs[0x204 / 4];
    return regs[0x204 / 4];
}

static void writeReg(struct PCIEIFace *self, ULONG data, APTR address)
{
    invalid |= self != &pci || !claimed || command != 2 || address != &regs[0x204 / 4];
    regs[0x204 / 4] = data;
}

extern const struct Resident i2cResident;
static struct I2CDriver instance;
static unsigned locked, removed, deleted, transactions;

static void initLock(struct ExecIFace *self, struct SignalSemaphore *lock)
{
    invalid |= self != &exec || lock != &instance.base.SemIo;
}

static void lockBus(struct ExecIFace *self, struct SignalSemaphore *lock)
{
    initLock(self, lock);
    invalid |= locked != 0;
    ++locked;
}

static void unlockBus(struct ExecIFace *self, struct SignalSemaphore *lock)
{
    initLock(self, lock);
    invalid |= locked != 1;
    --locked;
}

static void unlinkLibrary(struct ExecIFace *self, struct Node *item)
{
    invalid |= self != &exec || item != &instance.base.LibNode.lib_Node || removed || locked;
    ++removed;
}

static void deleteLibrary(struct ExecIFace *self, struct Library *library)
{
    invalid |= self != &exec || library != &instance.base.LibNode || !removed || claimed || allocated || refs;
    ++deleted;
}

static UBYTE exchange(struct I2CBus *target, struct I2CTransfer *request)
{
    invalid |= target != &bus || locked != 1 || request->address != 0x2c;
    invalid |= request->write_size != 2 || request->read_size != 1 || request->write[0] != 0x20;
    request->read[0] = 0x55;
    request->sent = 2;
    request->received = 1;
    ++transactions;
    return I2C_OK;
}

static ULONG tag(const struct TagItem *items, ULONG wanted)
{
    for (; items->ti_Tag != TAG_DONE; ++items) {
        if (items->ti_Tag == wanted) {
            return items->ti_Data;
        }
    }
    return 0;
}

static int testResident(void)
{
    const struct TagItem *tags = i2cResident.rt_Init;
    const struct TagItem *const *interfaces = (APTR)tag(tags, CLT_Interfaces);
    struct I2CDriver *(*init)(struct I2CDriver *, BPTR, struct ExecIFace *) = (APTR)tag(tags, CLT_InitFunc);
    CHECK(interfaces && init && tag(tags, CLT_DataSize) == sizeof(instance));
    CHECK(i2cResident.rt_Flags == (RTF_NATIVE | RTF_AUTOINIT));
    CHECK(!strcmp((char *)tag(interfaces[0], MIT_Name), "__library"));
    CHECK(!strcmp((char *)tag(interfaces[1], MIT_Name), "main"));
    CHECK(tag(interfaces[1], MIT_Version) == 1);

    struct LibraryManagerInterface manager = {0};
    struct I2CIFace client = {0};
    memcpy(&manager.Obtain, (APTR)tag(interfaces[0], MIT_VectorTable), sizeof(manager) - sizeof(manager.Data));
    memcpy(&client.Obtain, (APTR)tag(interfaces[1], MIT_VectorTable), sizeof(client) - sizeof(client.Data));
    exec.Data.LibBase = (struct Library *)&sys;
    exec.InitSemaphore = initLock;
    exec.ObtainSemaphore = lockBus;
    exec.ReleaseSemaphore = unlockBus;
    exec.Remove = unlinkLibrary;
    exec.DeleteLibrary = deleteLibrary;
    CHECK(init(&instance, (BPTR)123, &exec) == &instance);
    manager.Data.LibBase = &instance.base.LibNode;
    CHECK(!manager.Open(42));
    client.Data.LibBase = manager.Open(41);
    CHECK(client.Data.LibBase == &instance.base.LibNode);
    CHECK(client.FindI2CBus(&node) == &bus);
    bus.transfer = exchange;
    UBYTE address[] = {0x20, 0}, data = 0;
    struct I2CRequest req = {0x2c, 2, address, 1, &data};
    CHECK(client.TransferI2C(&other, &req) == (I2C_REJECT << 8));
    client.ShutDownI2C();
    CHECK(client.TransferI2C(&bus, &req) == ((I2C_ACTIVE << 16) | (I2C_HARDW_BUSY << 8)));
    CHECK(!transactions && !locked);
    CHECK(client.BringBackI2C() == I2C_OK);
    CHECK(client.TransferI2C(&bus, &req) == 1 && data == 0x55 && transactions == 1);
    CHECK(instance.base.SendBytes == 2 && instance.base.RecvBytes == 1);
    CHECK(!manager.LibExpunge() && !deleted && claimed);
    CHECK(manager.Close() == (APTR)123 && deleted == 1 && removed == 1);
    CHECK(!invalid && !locked && !claimed && !allocated && !opened && !refs && !command);
    return 0;
}

int main(void)
{
    sys.MainInterface = (APTR)&exec;
    exec.OpenResource = resourceByName;
    exec.OpenLibrary = openPci;
    exec.CloseLibrary = closePci;
    exec.GetInterface = obtain;
    exec.DropInterface = drop;
    exec.AllocVecTagList = allocate;
    exec.FreeVec = freeBus;
    exec.AllocSysObject = allocateObject;
    exec.FreeSysObject = releaseObject;
    exec.OpenDevice = openTimer;
    exec.CloseDevice = closeTimer;
    exec.DoIO = delayTimer;
    tree.DT_OpenKey = openKey;
    tree.DT_CloseKey = closeKey;
    tree.DT_GetParent = parent;
    tree.DT_GetChild = child;
    tree.DT_FindProperty = property;
    tree.DT_GetPropLen = length;
    tree.DT_GetPropValue = value;
    pci.Data.LibBase = &pci_library;
    pci.pci_find_device = next;
    pci.pci_find_slot = slot;
    pci.GetBoardAttrsA = attributes;
    pci.SetBoardAttrsA = owner;
    pci.FindCapability = capability;
    pci.pci_read_config_word = readCommand;
    pci.pci_write_config_word = writeCommand;
    pci.pci_inl = readReg;
    pci.pci_outl = writeReg;

    struct I2CDriver driver = {.base.SysBase = &sys};
    for (failure = NONE; failure <= BAR_WRAP; ++failure) {
        touched = 0;
        BOOL ok = discoverI2C(&driver);
        CHECK(!!ok == (failure == NONE));
        if (ok) {
            CHECK(selected == 1 && claimed && command == 2 && regs[0x204 / 4] == 3);
            CHECK(FindI2CBus(&node, &driver.base) == &bus);
            CHECK(FindI2CBus(&board, &driver.base) == &bus);
            CHECK(FindI2CBus(NULL, &driver.base) == &bus);
            CHECK(!FindI2CBus(&other, &driver.base));
            releaseI2C(&driver);
        }
        CHECK(!!touched == (ok || failure == WRONG_TYPE));
        CHECK(!driver.tree && !driver.pci && !driver.buses && !driver.default_bus);
        CHECK(!invalid && !claimed && !allocated && !opened && !refs && !command);
    }
    // Both EliteBook controllers were found asleep (PMCSR 000b). Also
    // check that the write-one-to-clear PME status survives both writes.
    for (failure = NO_PORT; failure <= LOSES_BAR; ++failure) {
        power = failure == LOSES_BAR ? 0x8003 : 0x800b;
        transitions = touched = 0;
        waited = FALSE;
        CHECK(!discoverI2C(&driver));
        CHECK(!invalid && !port_live && !request_live && !timer_open);
        CHECK(!claimed && !allocated && !opened && !refs && !command && !touched);
        CHECK(transitions == ((failure == TIMER_ERROR || failure == STUCK_D3) ? 2 : 0));
        CHECK(power == (failure == LOSES_BAR ? 0x8003 : 0x800b));
    }
    power = 0x800b;
    failure = NONE;
    CHECK(discoverI2C(&driver));
    CHECK(!invalid && !port_live && !request_live && !timer_open && waited);
    CHECK(power == 0x8008 && transitions == 1 && touched);
    releaseI2C(&driver);
    CHECK(!invalid && transitions == 2 && power == 0x800b);
    power = 0;
    return testResident();
}
