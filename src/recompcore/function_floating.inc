/* SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct {
    DrNativeFloat nonvolatile[18];
    u32 fpscr;
    bool valid;
} GcnNativeFloatingState;

static void function_floating_save(GcnNativeFloatingState* state,const DrNativeCpu* native,u32 msr) {
    /* A thread saving with FP disabled does not own the physical FP bank. */
    state->valid=(msr&0x2000u)!=0;
    if(!state->valid)return;
    memcpy(state->nonvolatile,native->nonvolatile_fpr,sizeof(state->nonvolatile));
    state->fpscr=native->fpscr;
}

static void function_floating_restore(const GcnNativeFloatingState* state,DrNativeCpu* native,u32 msr) {
    /* With lazy FP disabled, the physical bank can still belong to another
     * thread. Preserve it for the interpreter's real FPU-owner trap. ABI 5
     * guards FP use after every resume; integer code can remain native. */
    if(!state->valid || !(msr&0x2000u))return;
    memcpy(native->nonvolatile_fpr,state->nonvolatile,sizeof(state->nonvolatile));
    native->fpscr=state->fpscr;
}
