/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#ifdef __amigaos4__
#include <inline4/pcie.h>
#define IPCIE PCIEBase
#else
#include <proto/pcie.h>
#endif
