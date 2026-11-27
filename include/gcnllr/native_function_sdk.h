/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_FUNCTION_SDK_H
#define GCNLLR_NATIVE_FUNCTION_SDK_H
#include "backend/native_function_abi.h"
#include "gcnllr/native_sdk_math.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Whole SDK calls with the standard guest ABI. The selected implementation
 * never silently executes the original instruction body. Other guest code
 * remains ordinary native AOT code. */
void gcn_native_function_sdk(DrNativeCpu*,GcnSdkMatrixOperation,u32 entry);
#ifdef __cplusplus
}
#endif
#endif
