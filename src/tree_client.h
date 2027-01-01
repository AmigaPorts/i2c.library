/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#ifdef __amigaos4__
#include <inline4/devicetree.h>
#define IDeviceTree ((struct DeviceTreeIFace *)DeviceTreeBase)
#else
#define __NOLIBBASE__
#include <proto/devicetree.h>
#endif
