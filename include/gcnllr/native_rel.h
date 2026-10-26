/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_REL_H
#define GCNLLR_NATIVE_REL_H
#include "core/cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
#define GCN_NATIVE_REL_ABI 1u
typedef struct GcnNativeRelSection {
    u32 module_id, section, canonical, size;
    const u32* words;
    const u32* masks;
} GcnNativeRelSection;
typedef struct GcnNativeRelCatalog {
    u32 abi, count;
    const GcnNativeRelSection* sections;
} GcnNativeRelCatalog;
typedef bool (*GcnNativeRelResolver)(void*,CPUState*,u32,u32* canonical,u32* bias);
/* Optional native-module preparation after full masked code verification.
 * Reads real linked words; must not modify guest memory or CPU state. */
typedef int (*GcnNativeRelOperandBinder)(u32 module_id,u32 section,const u8* code,u32 size);
typedef struct GcnNativeRel GcnNativeRel;
typedef struct GcnNativeRelStats {u64 bindings,verifications,rejections,resolutions;} GcnNativeRelStats;
/* Observe the guest's OSModuleInfo list and linked code. Never loads or links
 * guest bytes. Relocation masks permit operand fields, not opcode changes. */
GcnNativeRel* gcn_native_rel_create(CPUState*,const GcnNativeRelCatalog*);
void gcn_native_rel_set_operand_binder(GcnNativeRel*,GcnNativeRelOperandBinder);
bool gcn_native_rel_resolve(void*,CPUState*,u32,u32*,u32*);
void gcn_native_rel_invalidate(GcnNativeRel*,u32,u32);
GcnNativeRelStats gcn_native_rel_stats(const GcnNativeRel*);
void gcn_native_rel_destroy(GcnNativeRel*);
#ifdef __cplusplus
}
#endif
#endif
