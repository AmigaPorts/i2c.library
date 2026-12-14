/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "controller.h"
#include "gpio.h"
#include <common/bcm_i2c.h>
#include <common/endian.h>

#define CORE_CLOCK (150 * 1000 * 1000)
#define I2C_SPEED 100000

void initBsc(struct I2CBus *bus)
{
    volatile tI2cRegs *pI2c = (volatile tI2cRegs *)bus->registers;
    volatile tGpioRegs *pGpio = bus->gpio;
    UBYTE ubPinSda = 44;
    UBYTE ubPinScl = 45;

    // Abort any stuck transfer left by VC4 (I2CEN 0->1 edge clears TA) and
    // flush the FIFO.  SendI2C and ReceiveI2C always keep I2CEN=1 in their
    // CLEAR write, so they never create another 0->1 edge; the stale TX SR
    // byte from VC4 is therefore never re-armed into the FIFO.
    wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_CLEAR_FIFO_ONE_SHOT); // 0->1 edge aborts stuck TA
    wr32le(&pI2c->S, I2C_S_CLKT | I2C_S_ERR | I2C_S_DONE);

    gpioSetAlternate(pGpio, ubPinSda, GPIO44_AF_I2C0_SDA);
    gpioSetAlternate(pGpio, ubPinScl, GPIO45_AF_I2C0_SCL);
    gpioSetPull(pGpio, ubPinSda, GPIO_PULL_OFF);
    gpioSetPull(pGpio, ubPinScl, GPIO_PULL_OFF);
    wr32le(&pI2c->DIV, 6 * (CORE_CLOCK / I2C_SPEED));
}

static UBYTE bscWrite(struct I2CBus *bus, struct I2CTransfer *xfer)
{
    volatile tI2cRegs *pI2c = (volatile tI2cRegs *)bus->registers;
    UWORD uwDataSize = xfer->write_size;
    const UBYTE *pData = xfer->write;
    UBYTE ubAddress = xfer->address;

    if (rd32le(&pI2c->S) & I2C_S_TA) {
        return I2C_HARDW_BUSY;
    }

    UBYTE ubIoError = I2C_OK;
    wr32le(&pI2c->A, ubAddress);
    wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_CLEAR_FIFO_ONE_SHOT);
    wr32le(&pI2c->S, I2C_S_CLKT | I2C_S_ERR | I2C_S_DONE);
    wr32le(&pI2c->DLEN, uwDataSize);
    wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_ST | I2C_C_WRITE_PACKET);

    UWORD uwBytesCopied = 0;
    ULONG ulTimeout = 2000000;
    while (!(rd32le(&pI2c->S) & I2C_S_DONE) && ulTimeout--) {
        while (uwDataSize && (rd32le(&pI2c->S) & I2C_S_TXW)) {
            wr32le(&pI2c->FIFO, *(pData++));
            uwBytesCopied++;
            --uwDataSize;
        }
    }
    if (rd32le(&pI2c->S) & I2C_S_TA) {
        wr32le(&pI2c->C, 0);
        wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_CLEAR_FIFO_ONE_SHOT);
    }

    ULONG ulStatus = rd32le(&pI2c->S);
    wr32le(&pI2c->S, I2C_S_DONE);

    if ((ulStatus & I2C_S_ERR) || uwDataSize) {
        ubIoError = I2C_REJECT;
    }

    xfer->sent = uwBytesCopied;
    return ubIoError;
}

static UBYTE bscRead(struct I2CBus *bus, struct I2CTransfer *xfer)
{
    volatile tI2cRegs *pI2c = (volatile tI2cRegs *)bus->registers;
    UWORD uwDataSize = xfer->read_size;
    UBYTE *pData = xfer->read;
    UBYTE ubAddress = xfer->address;

    if (rd32le(&pI2c->S) & I2C_S_TA) {
        return I2C_HARDW_BUSY;
    }

    UBYTE ubIoError = I2C_OK;
    wr32le(&pI2c->A, ubAddress);
    wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_CLEAR_FIFO_ONE_SHOT);
    wr32le(&pI2c->S, I2C_S_CLKT | I2C_S_ERR | I2C_S_DONE);
    wr32le(&pI2c->DLEN, uwDataSize);
    wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_ST | I2C_C_READ_PACKET);

    UWORD uwBytesRead = 0;
    ULONG ulTimeout = 2000000;
    while (!(rd32le(&pI2c->S) & I2C_S_DONE) && ulTimeout--) {
        while (uwDataSize && (rd32le(&pI2c->S) & I2C_S_RXD)) {
            *(pData++) = rd32le(&pI2c->FIFO) & 0xFF;
            uwBytesRead++;
            --uwDataSize;
        }
    }
    // If TA still set after timeout, abort the stuck transfer
    if (rd32le(&pI2c->S) & I2C_S_TA) {
        wr32le(&pI2c->C, 0);
        wr32le(&pI2c->C, I2C_C_I2CEN | I2C_C_CLEAR_FIFO_ONE_SHOT);
    }

    // Transfer done, now read all pending stuff in fifo
    while (uwDataSize && (rd32le(&pI2c->S) & I2C_S_RXD)) {
        *(pData++) = rd32le(&pI2c->FIFO) & 0xFF;
        uwBytesRead++;
        --uwDataSize;
    }

    ULONG ulStatus = rd32le(&pI2c->S);
    wr32le(&pI2c->S, I2C_S_DONE);

    if ((ulStatus & I2C_S_ERR) || uwDataSize) {
        ubIoError = I2C_NO_REPLY;
    }

    xfer->received = uwBytesRead;
    return ubIoError;
}

UBYTE bscTransfer(struct I2CBus *bus, struct I2CTransfer *xfer)
{
    if (xfer->write_size && xfer->read_size) {
        return I2C_UNSUPPORTED;
    }
    return (xfer->read_size || xfer->read_only) ? bscRead(bus, xfer) : bscWrite(bus, xfer);
}
