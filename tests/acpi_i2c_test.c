/* SPDX-License-Identifier: MPL-2.0 */
#include "acpi_i2c.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    /* Synthetic standard I2cSerialBus resource, not a platform dump. */
    uint8_t resource[] = {
        0x8e, 30, 0, 1, 0, 1, 2, 0, 0, 1, 6, 0,
        0x80, 0x1a, 6, 0, 0x42, 0,
        '\\', '_', 'S', 'B', '.', 'P', 'C', 'I', '0', '.', 'I', '2', 'C', '2', 0,
        0x79, 0
    };
    struct AcpiI2CConnection result;
    assert(acpiI2CConnection(resource, sizeof(resource), 0, &result) == 1);
    assert(result.frequency == 400000 && result.address == 0x42 && !result.ten_bit);
    const uint8_t path[] = "\\_SB_.PCI0.I2C2";
    assert(acpiI2CPathMatches(result.source, result.source_length, path, sizeof(path)));
    assert(!acpiI2CPathMatches(result.source, result.source_length, path, sizeof(path) - 1));
    assert(!acpiI2CPathMatches(result.source, result.source_length,
        (const uint8_t*)"\\_SB_.PCI0.I2C1", sizeof(path)));
    assert(acpiI2CConnection(resource, sizeof(resource), 1, &result) == 0);
    for (unsigned size = 0; size < sizeof(resource); ++size) {
        assert(acpiI2CConnection(resource, size, 0, &result) == -1);
    }

    uint8_t copy[sizeof(resource)];
    memcpy(copy, resource, sizeof(copy));
    copy[1] = 255;
    assert(acpiI2CConnection(copy, sizeof(copy), 0, &result) == -1);
    memcpy(copy, resource, sizeof(copy));
    copy[10] = 255;
    assert(acpiI2CConnection(copy, sizeof(copy), 0, &result) == -1);
    memcpy(copy, resource, sizeof(copy));
    copy[17] = 1;
    assert(acpiI2CConnection(copy, sizeof(copy), 0, &result) == -1);
    copy[7] = 1;
    assert(acpiI2CConnection(copy, sizeof(copy), 0, &result) == 1 && result.ten_bit);
    assert(result.address == 0x142);
    unsigned sum = 0;
    for (unsigned i = 0; i < sizeof(copy); ++i) {
        sum += copy[i];
    }
    copy[sizeof(copy) - 1] = -sum;
    assert(acpiI2CConnection(copy, sizeof(copy), 0, &result) == 1);
    copy[sizeof(copy) - 1] ^= 1;
    assert(acpiI2CConnection(copy, sizeof(copy), 0, &result) == -1);
    puts("ACPI I2C resource bounds, addresses, paths and checksum passed");
    return 0;
}
