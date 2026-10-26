/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_SOFTWARE_GX_PROVIDER_H
#define GCNLLR_SOFTWARE_GX_PROVIDER_H
#include "gcnllr/native_gx.h"
#if defined(_WIN32) && defined(GCNLLR_SOFTWARE_GX_BUILD)
#define SWGX_API __declspec(dllexport)
#elif defined(__GNUC__)
#define SWGX_API __attribute__((visibility("default")))
#else
#define SWGX_API
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* Bind presentation before start; the borrowed API must outlive stop. A
 * hidden start may omit presentation. This selects no emulation backend. */
SWGX_API int gcnllr_software_gx_bind_display_v1(const GcnllrDisplayApi*);
SWGX_API const char* gcnllr_software_gx_identity_v1(void);
SWGX_API const GcnllrNativeGxApi* gcnllr_native_gx_get_api(uint32_t abi);
#ifdef __cplusplus
}
#endif
#endif
