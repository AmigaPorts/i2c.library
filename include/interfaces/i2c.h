/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include <exec/interfaces.h>
#include <libraries/i2c.h>

// Native main interface version 1. Keep the order of sfd/i2c_lib.sfd.
struct I2CIFace {
    struct InterfaceData Data;
    ULONG APICALL (*Obtain)(struct I2CIFace *Self);
    ULONG APICALL (*Release)(struct I2CIFace *Self);
    APTR APICALL (*Expunge)(struct I2CIFace *Self);
    struct Interface *APICALL (*Clone)(struct I2CIFace *Self);

    BYTE APICALL (*AllocI2C)(struct I2CIFace *Self, UBYTE delay, char *name);
    void APICALL (*FreeI2C)(struct I2CIFace *Self);
    ULONG APICALL (*SetI2CDelay)(struct I2CIFace *Self, ULONG ticks);
    void APICALL (*InitI2C)(struct I2CIFace *Self);
    ULONG APICALL (*SendI2C)(struct I2CIFace *Self, UBYTE address, UWORD size, UBYTE *data);
    ULONG APICALL (*ReceiveI2C)(struct I2CIFace *Self, UBYTE address, UWORD size, UBYTE *data);
    STRPTR APICALL (*GetI2COpponent)(struct I2CIFace *Self);
    STRPTR APICALL (*I2CErrText)(struct I2CIFace *Self, ULONG error);
    void APICALL (*ShutDownI2C)(struct I2CIFace *Self);
    BYTE APICALL (*BringBackI2C)(struct I2CIFace *Self);
    APTR APICALL (*FindI2CBus)(struct I2CIFace *Self, APTR controller);
    ULONG APICALL (*TransferI2C)(struct I2CIFace *Self, APTR bus, const struct I2CRequest *request);
};
