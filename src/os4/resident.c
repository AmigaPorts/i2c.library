/* SPDX-License-Identifier: MPL-2.0 */
#include "controller.h"
#include "i2c_private.h"
#include <exec/exec.h>
#include <interfaces/exec.h>
#include <interfaces/i2c.h>
#include <stddef.h>

static const char name[] = LIBRARY_NAME;
static const char version[] = VERSION_STRING;

LONG doNotExecute(void)
{
    return RETURN_FAIL;
}

static ULONG obtain(struct Interface *self)
{
    return __atomic_fetch_add(&self->Data.RefCount, 1, __ATOMIC_RELAXED);
}

static ULONG release(struct Interface *self)
{
    return __atomic_fetch_sub(&self->Data.RefCount, 1, __ATOMIC_RELAXED);
}

static struct Library *openLibrary(struct LibraryManagerInterface *self, ULONG requested)
{
    struct Library *library = self->Data.LibBase;
    if (requested > library->lib_Version) {
        return NULL;
    }

    ++library->lib_OpenCnt;
    library->lib_Flags &= ~LIBF_DELEXP;
    AllocI2C(0, NULL, (struct I2C_Base *)library);
    InitI2C((struct I2C_Base *)library);
    return library;
}

static APTR expungeLibrary(struct LibraryManagerInterface *self)
{
    struct Library *library = self->Data.LibBase;
    if (library->lib_OpenCnt) {
        library->lib_Flags |= LIBF_DELEXP;
        return NULL;
    }

    struct I2CDriver *driver = (struct I2CDriver *)library;
    struct ExecIFace *exec = (struct ExecIFace *)driver->base.SysBase->MainInterface;
    BPTR segment = driver->base.SegList;
    exec->Remove(&library->lib_Node);
    releaseI2C(driver);
    exec->DeleteLibrary(library);
    return (APTR)segment;
}

static APTR closeLibrary(struct LibraryManagerInterface *self)
{
    struct Library *library = self->Data.LibBase;
    if (library->lib_OpenCnt) {
        FreeI2C((struct I2C_Base *)library);
        if (!--library->lib_OpenCnt && (library->lib_Flags & LIBF_DELEXP)) {
            return expungeLibrary(self);
        }
    }
    return NULL;
}

static struct I2C_Base *baseOf(struct I2CIFace *self)
{
    return (struct I2C_Base *)self->Data.LibBase;
}

static BYTE allocateBus(struct I2CIFace *self, UBYTE delay, char *owner)
{
    return AllocI2C(delay, owner, baseOf(self));
}

static void freeBus(struct I2CIFace *self)
{
    FreeI2C(baseOf(self));
}

static ULONG setDelay(struct I2CIFace *self, ULONG ticks)
{
    return SetI2CDelay(ticks, baseOf(self));
}

static void initBus(struct I2CIFace *self)
{
    InitI2C(baseOf(self));
}

static ULONG sendBytes(struct I2CIFace *self, UBYTE address, UWORD size, UBYTE *data)
{
    return SendI2C(address, size, data, baseOf(self));
}

static ULONG receiveBytes(struct I2CIFace *self, UBYTE address, UWORD size, UBYTE *data)
{
    return ReceiveI2C(address, size, data, baseOf(self));
}

static STRPTR opponent(struct I2CIFace *self)
{
    return GetI2COpponent(baseOf(self));
}

static STRPTR errorText(struct I2CIFace *self, ULONG error)
{
    return I2CErrText(error, baseOf(self));
}

static void setShutdown(struct I2CIFace *self, BOOL shutdown)
{
    struct I2CDriver *driver = (struct I2CDriver *)self->Data.LibBase;
    struct ExecIFace *exec = (struct ExecIFace *)driver->base.SysBase->MainInterface;
    exec->ObtainSemaphore(&driver->base.SemIo);
    driver->shutdown = shutdown;
    exec->ReleaseSemaphore(&driver->base.SemIo);
}

static void shutdownBus(struct I2CIFace *self)
{
    setShutdown(self, TRUE);
}

static BYTE resumeBus(struct I2CIFace *self)
{
    setShutdown(self, FALSE);
    return I2C_OK;
}

static APTR findBus(struct I2CIFace *self, APTR controller)
{
    return FindI2CBus(controller, baseOf(self));
}

static ULONG transfer(struct I2CIFace *self, APTR bus, const struct I2CRequest *request)
{
    return TransferI2C(bus, request, baseOf(self));
}

static const APTR managerMethods[] = {
    obtain, release, NULL, NULL, openLibrary, closeLibrary, expungeLibrary, NULL, (APTR)-1
};

static const APTR methods[] = {
    obtain, release, NULL, NULL, allocateBus, freeBus, setDelay, initBus, sendBytes, receiveBytes,
    opponent, errorText, shutdownBus, resumeBus, findBus, transfer, (APTR)-1
};

_Static_assert(sizeof(methods) - sizeof(APTR) == sizeof(struct I2CIFace) - offsetof(struct I2CIFace, Obtain),
    "i2c main interface size");

static const struct TagItem managerTags[] = {
    {MIT_Name, (ULONG)"__library"}, {MIT_VectorTable, (ULONG)managerMethods}, {MIT_Version, 1}, {TAG_DONE, 0}
};

static const struct TagItem mainTags[] = {
    {MIT_Name, (ULONG)"main"}, {MIT_VectorTable, (ULONG)methods}, {MIT_Version, 1}, {TAG_DONE, 0}
};

static const struct TagItem *const interfaces[] = {managerTags, mainTags, NULL};

static struct I2CDriver *init(struct I2CDriver *driver, BPTR seglist, struct ExecIFace *exec)
{
    struct Library *library = &driver->base.LibNode;
    library->lib_Node.ln_Type = NT_LIBRARY;
    library->lib_Node.ln_Name = (STRPTR)name;
    library->lib_IdString = (STRPTR)version;
    library->lib_Version = LIBRARY_VERSION;
    library->lib_Revision = LIBRARY_REVISION;
    driver->base.SysBase = (struct ExecBase *)exec->Data.LibBase;
    driver->base.SegList = seglist;
    exec->InitSemaphore(&driver->base.SemIo);
    return discoverI2C(driver) ? driver : NULL;
}

static const struct TagItem libraryTags[] = {
    {CLT_DataSize, sizeof(struct I2CDriver)}, {CLT_InitFunc, (ULONG)init},
    {CLT_Interfaces, (ULONG)interfaces}, {CLT_NoLegacyIFace, TRUE}, {TAG_DONE, 0}
};

const struct Resident i2cResident __attribute__((used)) = {
    RTC_MATCHWORD, (struct Resident *)&i2cResident, (APTR)(&i2cResident + 1),
    RTF_NATIVE | RTF_AUTOINIT, LIBRARY_VERSION, NT_LIBRARY, 0,
    (STRPTR)name, (STRPTR)version, (APTR)libraryTags
};
