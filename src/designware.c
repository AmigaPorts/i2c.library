/* SPDX-License-Identifier: MPL-2.0 */
#include "controller.h"
#include <common/endian.h>

/* Intel PCH register reference, Serial I/O I2C Memory Mapped Registers. */
enum {
    IC_CON = 0, IC_TAR = 4, IC_DATA_CMD = 0x10,
    IC_RAW_INTR_STAT = 0x34, IC_INTR_MASK = 0x30, IC_CLR_INTR = 0x40,
    IC_ENABLE = 0x6c, IC_STATUS = 0x70, IC_TX_ABRT_SOURCE = 0x80,
    IC_ENABLE_STATUS = 0x9c
};

enum {
    TX_ABORT = 1 << 6, STOP_DETECTED = 1 << 9,
    TX_SPACE = 1 << 1, RX_DATA = 1 << 3, BUS_ACTIVE = 1,
    READ_BYTE = 1 << 8, SEND_STOP = 1 << 9, RESTART = 1 << 10
};

static BOOL setEnabled(volatile UBYTE *regs, ULONG value)
{
    wr32le(regs + IC_ENABLE, value);

    for (unsigned count = 0; count < 10000; ++count) {
        if ((rd32le(regs + IC_ENABLE_STATUS) & 1) == value) {
            return TRUE;
        }
    }
    return FALSE;
}

UBYTE designWareTransfer(struct I2CBus *bus, struct I2CTransfer *xfer)
{
    volatile UBYTE *regs = bus->registers;
    if ((!xfer->write_size && !xfer->read_size) || xfer->address > 127 ||
        (xfer->write_size && !xfer->write) || (xfer->read_size && !xfer->read)) {
        return I2C_REJECT;
    }
    if (rd32le(regs + IC_STATUS) & (BUS_ACTIVE | RX_DATA)) {
        return I2C_HARDW_BUSY;
    }

    ULONG enable = rd32le(regs + IC_ENABLE) & 1;
    ULONG config = rd32le(regs + IC_CON);
    ULONG speed = config & 6;
    if (bus->board) {
        // Intel mobile PCH vol.2 section 16.2.1: reset SPEED=3 is reserved,
        // not an already configured firmware speed. ACPI supplies the rate.
        if (bus->timing_invalid) {
            return I2C_UNSUPPORTED;
        }
        if (bus->frequency) {
            speed = bus->frequency == 100000 ? 2 : bus->frequency == 400000 ? 4 : 0;
        }
        if (speed != 2 && speed != 4) {
            return I2C_UNSUPPORTED;
        }
        unsigned high = speed == 2 ? 0x14 : 0x1c;
        ULONG hcnt = rd32le(regs + high), lcnt = rd32le(regs + high + 4);
        if (hcnt < 6 || hcnt > (speed == 2 ? 65525u : 65535u) || lcnt < 8 || lcnt > 0xffff) {
            return I2C_UNSUPPORTED;
        }
    }
    ULONG target = rd32le(regs + IC_TAR);
    ULONG mask = rd32le(regs + IC_INTR_MASK);
    if (!setEnabled(regs, 0)) {
        setEnabled(regs, enable);
        return I2C_HARDW_BUSY;
    }

    /* Retain firmware clock counts; select the discovered speed and 7-bit master mode. */
    wr32le(regs + IC_INTR_MASK, 0);
    wr32le(regs + IC_CON, (config & ~0x16UL) | 0x61 | speed);
    wr32le(regs + IC_TAR, xfer->address);
    rd32le(regs + IC_CLR_INTR);

    UBYTE result = SCL_TIMEOUT;
    if (setEnabled(regs, 1)) {
        unsigned idle = 0;
        ULONG reads = 0;
        while (idle++ < 100000) {
            ULONG raw = rd32le(regs + IC_RAW_INTR_STAT);
            if (raw & TX_ABORT) {
                ULONG cause = rd32le(regs + IC_TX_ABRT_SOURCE);
                result = (cause & 7) ? I2C_NO_REPLY : (cause & 8) ? I2C_REJECT : I2C_HARDW_BUSY;
                break;
            }

            ULONG status = rd32le(regs + IC_STATUS);
            if ((status & RX_DATA) && xfer->received < reads) {
                xfer->read[xfer->received++] = rd32le(regs + IC_DATA_CMD);
                idle = 0;
                continue;
            }
            if (raw & STOP_DETECTED) {
                if (xfer->sent == xfer->write_size && xfer->received == xfer->read_size) {
                    result = I2C_OK;
                }
                break;
            }
            if (!(status & TX_SPACE)) {
                continue;
            }
            ULONG command;
            if (xfer->sent < xfer->write_size) {
                command = xfer->write[xfer->sent++];
            } else if (reads < xfer->read_size && reads == xfer->received) {
                /* One outstanding read also works on controllers with a one-entry FIFO. */
                command = READ_BYTE;
                if (xfer->write_size && !reads) {
                    command |= RESTART;
                }
                ++reads;
            } else {
                continue;
            }
            if (xfer->sent == xfer->write_size && reads == xfer->read_size) {
                command |= SEND_STOP;
            }
            wr32le(regs + IC_DATA_CMD, command);
            idle = 0;
        }
    }

    if (result != I2C_OK && (rd32le(regs + IC_STATUS) & BUS_ACTIVE)) {
        wr32le(regs + IC_ENABLE, 3); /* Abort the outstanding master transfer. */
        for (unsigned count = 0; count < 10000 && (rd32le(regs + IC_ENABLE) & 2); ++count) {
        }
    }
    if (!setEnabled(regs, 0)) {
        return SCL_TIMEOUT;
    }
    rd32le(regs + IC_CLR_INTR);
    wr32le(regs + IC_CON, config);
    wr32le(regs + IC_TAR, target);
    wr32le(regs + IC_INTR_MASK, mask);
    return setEnabled(regs, enable) ? result : SCL_TIMEOUT;
}
