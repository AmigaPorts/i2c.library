/* SPDX-License-Identifier: MPL-2.0 */
#include <stdint.h>
#include <stdbool.h>
#define I2C_CONTROLLER_H
typedef unsigned char UBYTE;
typedef uint32_t ULONG;
typedef unsigned short UWORD;
typedef bool BOOL;
#define TRUE true
#define FALSE false
enum { I2C_OK, I2C_REJECT, I2C_NO_REPLY, SDA_TRASHED, SDA_LO, SDA_HI, SCL_TIMEOUT, SCL_HI, I2C_HARDW_BUSY, I2C_UNSUPPORTED };
struct I2CBus { volatile UBYTE *registers; void *board; ULONG frequency; BOOL timing_invalid; };
struct I2CTransfer {
    UBYTE address;
    const UBYTE *write;
    UWORD write_size;
    UBYTE *read;
    UWORD read_size, sent, received;
    BOOL read_only;
};
ULONG rd32le(volatile void *);
void wr32le(volatile void *,ULONG);
UBYTE designWareTransfer(struct I2CBus *,struct I2CTransfer *);
