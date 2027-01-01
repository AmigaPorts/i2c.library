/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#ifdef __amigaos4__
#include <exec/execbase.h>
#include <inline4/exec.h>
#define IExec ((struct ExecIFace *)SysBase->MainInterface)
#else
#include <proto/exec.h>
#endif
