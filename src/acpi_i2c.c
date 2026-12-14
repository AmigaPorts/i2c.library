/* SPDX-License-Identifier: MPL-2.0 */
#include "acpi_i2c.h"

/* ACPI 6.4 section 6.4.3.8.2.1, I2C Serial Bus Connection Descriptor.
 * https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/06_Device_Configuration/Device_Configuration.html
 * Independently implemented from the resource format; no AML interpreter. */

static unsigned little16(const uint8_t* p)
{
    return p[0] | (unsigned)p[1] << 8;
}

int acpiI2CConnection(const uint8_t* resources, unsigned bytes, unsigned index,
    struct AcpiI2CConnection* connection)
{
    if (!resources || !connection) {
        return -1;
    }

    struct AcpiI2CConnection result = {0};
    unsigned seen = 0;
    for (unsigned at = 0; at < bytes;) {
        unsigned tag = resources[at], header = tag & 128 ? 3 : 1;
        if (bytes - at < header) {
            return -1;
        }
        unsigned length = header == 3 ? little16(resources + at + 1) : tag & 7;
        if (length > bytes - at - header) {
            return -1;
        }
        const uint8_t* data = resources + at + header;
        if (header == 1 && (tag >> 3) == 15) {
            if (length != 1 || at + 2 != bytes) {
                return -1;
            }
            if (data[0]) {
                unsigned sum = 0;
                for (unsigned i = 0; i < bytes; ++i) {
                    sum += resources[i];
                }
                if (sum & 255) {
                    return -1;
                }
            }
            if (seen > index) {
                *connection = result;
                return 1;
            }
            return 0;
        }
        if (tag == 0x8e) {
            if (length < 9 || (data[0] != 1 && data[0] != 2)) {
                return -1;
            }
            if (data[2] == 1) {
                unsigned specific = little16(data + 7);
                if (data[6] != 1 || specific < 6 || specific >= length - 9 ||
                    (data[4] & ~1u) || data[5]) {
                    return -1;
                }
                const uint8_t* source = data + 9 + specific;
                unsigned available = length - 9 - specific, end = 0;
                while (end < available && source[end]) {
                    ++end;
                }
                if (!end || end + 1 != available) {
                    return -1;
                }
                unsigned address = little16(data + 13);
                bool ten_bit = data[4] & 1;
                if (address > (ten_bit ? 1023u : 127u)) {
                    return -1;
                }
                if (seen++ == index) {
                    result = (struct AcpiI2CConnection){
                        (uint32_t)data[9] | (uint32_t)data[10] << 8 |
                        (uint32_t)data[11] << 16 | (uint32_t)data[12] << 24,
                        address, ten_bit, source, available};
                }
            }
        }
        at += header + length;
    }
    return -1;
}

static unsigned segment(const uint8_t* path, unsigned length, unsigned* offset, uint8_t name[4])
{
    unsigned size = 0;
    while (*offset < length && path[*offset] && path[*offset] != '.') {
        uint8_t byte = path[(*offset)++];
        if (size == 4 || !(byte == '_' || (byte >= 'A' && byte <= 'Z') ||
            (size && byte >= '0' && byte <= '9'))) {
            return 0;
        }
        name[size++] = byte;
    }
    if (!size) {
        return 0;
    }
    while (size < 4) {
        name[size++] = '_';
    }
    if (*offset == length || (!path[*offset] && *offset != length - 1)) {
        return 0;
    }
    return path[(*offset)++] == '.' ? 2 : 1;
}

bool acpiI2CPathMatches(const uint8_t* source, unsigned source_length,
    const uint8_t* path, unsigned path_length)
{
    if (!source || !path || source_length < 3 || path_length < 3 || source[0] != '\\' || path[0] != '\\') {
        return false;
    }
    unsigned s = 1, p = 1;
    for (;;) {
        uint8_t sn[4], pn[4];
        unsigned a = segment(source, source_length, &s, sn);
        unsigned b = segment(path, path_length, &p, pn);
        if (!a || a != b) {
            return false;
        }
        for (unsigned i = 0; i < 4; ++i) {
            if (sn[i] != pn[i]) {
                return false;
            }
        }
        if (a == 1) {
            return true;
        }
    }
}
