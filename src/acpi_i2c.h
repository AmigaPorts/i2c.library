/* SPDX-License-Identifier: MPL-2.0 */
#ifndef ACPI_I2C_H
#define ACPI_I2C_H

#include <stdbool.h>
#include <stdint.h>

struct AcpiI2CConnection {
    uint32_t frequency;
    uint16_t address;
    bool ten_bit;
    const uint8_t* source;
    unsigned source_length;
};

// Decode a standard ACPI GenericSerialBus I2C connection from a bounded _CRS.
// Return 1 when found, 0 at the end of a valid resource list, -1 if malformed.
int acpiI2CConnection(const uint8_t* resources, unsigned bytes, unsigned index,
    struct AcpiI2CConnection* connection);
bool acpiI2CPathMatches(const uint8_t* source, unsigned source_length,
    const uint8_t* path, unsigned path_length);

#endif
