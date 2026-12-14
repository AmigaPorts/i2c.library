/* SPDX-License-Identifier: MPL-2.0 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ULONG regs[64], commands[64], count, reads, received;
static ULONG abort_cause, timeout, hold, observed_config, writes;
static struct I2CBus bus = {.registers = (UBYTE*)regs};

static unsigned offset(volatile void* address)
{
    return (volatile UBYTE*)address - (volatile UBYTE*)regs;
}

ULONG rd32le(volatile void* address)
{
    unsigned off = offset(address);
    if (off == 0x70) {
        return (timeout ? 0 : 2) | (reads > received ? 8 : 0) | hold;
    }
    if (off == 0x10) {
        return 0x20 + received++;
    }
    if (off == 0x40) {
        regs[0x34 / 4] = 0;
    }
    if (off == 0x80) {
        return abort_cause;
    }
    return regs[off / 4];
}

void wr32le(volatile void* address, ULONG value)
{
    unsigned off = offset(address);
    ++writes;
    regs[off / 4] = value;
    if (off == 0x6c) {
        regs[0x9c / 4] = value & 1;
    }
    if (off == 0x10) {
        observed_config = regs[0];
        assert(count < 64);
        commands[count++] = value;
        if (value & 256) {
            ++reads;
        }
        if (value & 512) {
            regs[0x34 / 4] |= 512;
        }
        if (abort_cause) {
            regs[0x34 / 4] |= 64;
        }
    }
}

static void reset(void)
{
    memset(regs, 0, sizeof(regs));
    count = reads = received = abort_cause = timeout = hold = writes = observed_config = 0;
    bus.board = 0;
    bus.frequency = 0;
    bus.timing_invalid = false;
    regs[0] = 0x65;
    regs[1] = 0x73;
    regs[12] = 0x51;
    regs[0x6c / 4] = regs[0x9c / 4] = 1;
}

static void restored(ULONG config)
{
    assert(regs[0] == config && regs[1] == 0x73 && regs[12] == 0x51 && regs[0x6c / 4] == 1);
}

static void check(unsigned write_size, unsigned read_size)
{
    UBYTE source[] = {1, 2, 3}, destination[40] = {0};
    struct I2CTransfer transfer = {
        .address = 0x42, .write = source, .write_size = write_size,
        .read = destination, .read_size = read_size
    };
    reset();
    assert(designWareTransfer(&bus, &transfer) == I2C_OK);
    assert(count == write_size + read_size && transfer.received == read_size && transfer.sent == write_size);
    for (unsigned i = 0; i < count; ++i) {
        ULONG expected = i < write_size ? source[i] : 256;
        if (i == write_size && write_size && read_size) {
            expected |= 1024;
        }
        if (i == count - 1) {
            expected |= 512;
        }
        assert(commands[i] == expected);
    }
    for (unsigned i = 0; i < read_size; ++i) {
        assert(destination[i] == 0x20 + i);
    }
    restored(0x65);
}

int main(void)
{
    check(1, 0);
    check(0, 1);
    check(3, 0);
    check(0, 32);
    check(2, 32);

    UBYTE source = 7;
    struct I2CTransfer transfer = {.address = 0x42, .write = &source, .write_size = 1};
    reset();
    abort_cause = 1;
    assert(designWareTransfer(&bus, &transfer) == I2C_NO_REPLY);
    reset();
    transfer.sent = 0;
    abort_cause = 8;
    assert(designWareTransfer(&bus, &transfer) == I2C_REJECT);
    reset();
    transfer.sent = 0;
    timeout = 1;
    assert(designWareTransfer(&bus, &transfer) == SCL_TIMEOUT);
    reset();
    hold = 1;
    assert(designWareTransfer(&bus, &transfer) == I2C_HARDW_BUSY && !count);

    for (unsigned mode = 0; mode < 2; ++mode) {
        reset();
        bus.board = &bus;
        bus.frequency = mode ? 400000 : 100000;
        regs[0] = 0x77;
        regs[0x14 / 4] = 500;
        regs[0x18 / 4] = 588;
        regs[0x1c / 4] = 75;
        regs[0x20 / 4] = 163;
        transfer.sent = 0;
        assert(designWareTransfer(&bus, &transfer) == I2C_OK);
        assert(observed_config == (mode ? 0x65u : 0x63u));
        restored(0x77);
        assert(regs[0x1c / 4] == 75 && regs[0x20 / 4] == 163);

        transfer.sent = 0;
        abort_cause = 1;
        assert(designWareTransfer(&bus, &transfer) == I2C_NO_REPLY);
        restored(0x77);
        transfer.sent = 0;
        abort_cause = 0;
        timeout = 1;
        assert(designWareTransfer(&bus, &transfer) == SCL_TIMEOUT);
        restored(0x77);
    }

    for (unsigned invalid = 0; invalid < 7; ++invalid) {
        reset();
        bus.board = &bus;
        bus.frequency = 400000;
        regs[0] = 0x77;
        regs[0x1c / 4] = 75;
        regs[0x20 / 4] = 163;
        transfer.sent = 0;
        switch (invalid) {
        case 0: bus.frequency = 0; break;
        case 1: bus.frequency = 1000000; break;
        case 2: bus.timing_invalid = true; break;
        case 3: regs[0x1c / 4] = 5; break;
        case 4: regs[0x20 / 4] = 7; break;
        case 5: regs[0x1c / 4] = 65536; break;
        case 6: regs[0x20 / 4] = 65536; break;
        }
        assert(designWareTransfer(&bus, &transfer) == I2C_UNSUPPORTED && !writes && !count);
    }
    puts("Passed 5 transfer traces, 4 errors, both Intel rates/restoration, 7 rejected timing cases");
    return 0;
}
