/* SPDX-License-Identifier: MPL-2.0 */
#ifndef I2C_CONTROLLER_H
#define I2C_CONTROLLER_H

#include <exec/types.h>
#include <libraries/i2c.h>

struct I2CBus;

struct I2CTransfer {
    UBYTE address;
    const UBYTE *write;
    UWORD write_size;
    UBYTE *read;
    UWORD read_size;
    UWORD sent, received;
    BOOL read_only;
};

struct I2CBus {
    struct I2CBus *next;
    APTR node;
    volatile UBYTE *registers;
    UBYTE (*transfer)(struct I2CBus *, struct I2CTransfer *);
    struct pci_dev *board;
    struct Node owner;
    void (*init)(struct I2CBus *);
    APTR gpio;
    BOOL enabled_memory;
    UBYTE released_reset;
    UBYTE power_offset, previous_power;
    ULONG frequency;
    BOOL timing_invalid;
};

#ifdef __amigaos4__
typedef struct PCIEIFace I2CPciClient;
#else
typedef struct Library I2CPciClient;
#endif

struct I2CDriver {
    struct I2C_Base base;
    APTR tree;
    I2CPciClient *pci;
    struct I2CBus *buses;
    struct I2CBus *default_bus;
    ULONG described_buses;
#ifdef __amigaos4__
    BOOL shutdown;
#endif
};

BOOL discoverI2C(struct I2CDriver *driver);
void releaseI2C(struct I2CDriver *driver);
void initBsc(struct I2CBus *bus);
UBYTE bscTransfer(struct I2CBus *bus, struct I2CTransfer *transfer);
UBYTE designWareTransfer(struct I2CBus *bus, struct I2CTransfer *transfer);
ULONG transferI2C(struct I2C_Base *base, struct I2CBus *bus, struct I2CTransfer *transfer);

#endif
