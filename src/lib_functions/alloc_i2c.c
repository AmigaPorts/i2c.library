/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <exec/types.h>
#include "exec_client.h"
#include "i2c_private.h"
#include "controller.h"

BYTE AllocI2C(
    __attribute__((unused)) REGARG(UBYTE Delay_Type, "d0"),
    __attribute__((unused)) REGARG(char *Name, "a1"),
    REGARG(struct I2C_Base *i2cBase, "a6")
)
{
    if (i2cBase->LibNode.lib_OpenCnt != 1) {
        return I2C_OK;
    }

    struct ExecBase *SysBase = i2cBase->SysBase;
    ObtainSemaphore(&i2cBase->SemIo);

    i2cBase->SendCalls = 0;
    i2cBase->SendBytes = 0;
    i2cBase->RecvCalls = 0;
    i2cBase->RecvBytes = 0;
    i2cBase->Lost = 0;
    i2cBase->Unheard = 0;
    i2cBase->Overflows = 0;
    i2cBase->Errors = 0;

    i2cBase->HwType = 2; // use legacy value because not every app supports arbitrary numbers

    struct I2CDriver *driver = (struct I2CDriver *)i2cBase;
    for (struct I2CBus *bus = driver->buses; bus; bus = bus->next) {
        if (bus->init) {
            bus->init(bus);
        }
    }
    ReleaseSemaphore(&i2cBase->SemIo);
    return I2C_OK;
}
