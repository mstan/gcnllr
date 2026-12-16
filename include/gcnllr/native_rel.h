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
typedef struct GcnNativeRelCheckpoint GcnNativeRelCheckpoint;
/* Same-owner state; restore the paired guest memory first. Generated dispatch
 * bindings/operands remain the function-native caller's responsibility. */
GcnNativeRelCheckpoint* gcn_native_rel_capture(GcnNativeRel*);
bool gcn_native_rel_restore(GcnNativeRel*,const GcnNativeRelCheckpoint*);
void gcn_native_rel_checkpoint_close(GcnNativeRelCheckpoint*);
typedef struct GcnNativeRelStats {u64 bindings,verifications,rejections,resolutions;} GcnNativeRelStats;
typedef struct {
    const GcnNativeRelSection* section;
    u32 address;
    const u8* linked_code;
} GcnNativeRelPublication;
/* The callback publishes or withdraws the batch as one operation. A failed
 * callback must leave its caller-owned dispatch table intact. */
typedef bool (*GcnNativeRelPublish)(void*, const GcnNativeRelPublication*, u32 count, bool loading);
/* Observe the guest's OSModuleInfo list and linked code. Never loads or links
 * guest bytes. Relocation masks permit operand fields, not opcode changes. */
GcnNativeRel* gcn_native_rel_create(CPUState*,const GcnNativeRelCatalog*);
void gcn_native_rel_set_operand_binder(GcnNativeRel*,GcnNativeRelOperandBinder);
bool gcn_native_rel_resolve(void*,CPUState*,u32,u32*,u32*);
bool gcn_native_rel_linked(GcnNativeRel*,u32 header,GcnNativeRelPublish,void*);
bool gcn_native_rel_unlinked(GcnNativeRel*,u32 header,GcnNativeRelPublish,void*);
bool gcn_native_rel_refresh(GcnNativeRel*,GcnNativeRelPublish,void*);
/* A bound section whose live code matches its catalog body. */
bool gcn_native_rel_current(const GcnNativeRel*,u32 section);
void gcn_native_rel_invalidate(GcnNativeRel*,u32,u32);
/* Invalidate the same range and report whether a live code binding was hit. */
bool gcn_native_rel_invalidate_code(GcnNativeRel*,u32,u32);
GcnNativeRelStats gcn_native_rel_stats(const GcnNativeRel*);
void gcn_native_rel_destroy(GcnNativeRel*);
#ifdef __cplusplus
}
#endif
#endif
