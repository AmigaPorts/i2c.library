/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "i2c_private.h"
#include "controller.h"

ULONG SendI2C(
	REGARG(UBYTE ubAddress, "d0"),
	REGARG(UWORD uwDataSize, "d1"),
	REGARG(UBYTE pData[], "a1"),
	REGARG(struct I2C_Base *i2cBase, "a6")
)
{
    struct I2CDriver *driver = (struct I2CDriver *)i2cBase;
    struct I2CTransfer xfer = {
        .address = ubAddress >> 1, .write = pData, .write_size = uwDataSize,
        .read_only = FALSE
    };
    return transferI2C(i2cBase, driver->default_bus, &xfer);
}
