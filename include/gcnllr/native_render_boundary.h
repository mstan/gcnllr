/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_RENDER_BOUNDARY_H
#define GCNLLR_NATIVE_RENDER_BOUNDARY_H
#ifdef __cplusplus
extern "C" {
#endif
/* Finish preceding machine-owned graphics ingress before a typed native
 * submission. The callback and its opaque user remain on the machine thread;
 * no foreign CPU layout or rendering command stream crosses this interface. */
typedef int (*GcnNativeRenderBoundary)(void* user);
typedef void (*GcnBindNativeRenderBoundary)(GcnNativeRenderBoundary,void* user);
#ifdef __cplusplus
}
#endif
#endif
