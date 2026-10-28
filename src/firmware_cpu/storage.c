/* SPDX-License-Identifier: MIT
 * BIOS-only storage descriptor. The separate native firmware API executes
 * actual reset/ROM code; there is no title image or startup data to seed. */
#include "StaticRecompABI.h"
#include "edge_intercept_abi.h"
#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif
static int no_title(CPUState* cpu,u32 address) {(void)cpu;(void)address;return 0;}
EXPORT const StaticRecompModuleDesc* staticrecomp_get_module(void) {
    static const StaticRecompModuleDesc descriptor={
        .abi_version=5,.cpu_abi_version=GXRUNTIME_CPU_ABI_VERSION,.cpu_state_size=sizeof(CPUState),
        .game_id="GCNIPL",.entry_point=0xFFF00100u,.dispatch=no_title
    };
    return &descriptor;
}
/* No title-dispatch loop is present. Firmware edges use the required owner
 * callback bound through GcnFirmwareModuleApi, including reset/BS1 handoff. */
EXPORT void bluewake_set_edge_service(BluewakeEdgeServiceFn fn,void* owner) {(void)fn;(void)owner;}
