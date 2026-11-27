/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_fiber.h"
#include <cstdint>
#include <cstdio>

static unsigned failures;
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);++failures; } } while(0)
struct Guest { GcnNativeFibers* owner; unsigned tick{}; double sum{}; std::uint64_t hash{}; };
static void guest(void* user) {
    auto* state=static_cast<Guest*>(user);
    volatile std::uint64_t words[64];
    for(unsigned i=0;i<64;i++)words[i]=i*19u;
    double sum=1.0;
    for(unsigned tick=1;tick<=9;tick++) {
        sum=sum+tick*0.125;
        words[tick%64]=words[tick%64]^tick;
        state->tick=tick;state->sum=sum;state->hash=0;
        for(unsigned i=0;i<64;i++)state->hash=(state->hash^words[i])*16777619u;
        CHECK(!gcn_native_fibers_capture(state->owner));
        CHECK(gcn_native_fiber_switch_to(state->owner,gcn_native_fibers_root(state->owner)));
    }
}
static std::uint64_t expected_hash(unsigned tick) {
    std::uint64_t words[64],hash=0;
    for(unsigned i=0;i<64;i++)words[i]=i*19u;
    for(unsigned t=1;t<=tick;t++)words[t%64]^=t;
    for(auto word:words)hash=(hash^word)*16777619u;
    return hash;
}
static void advance(GcnNativeFibers* set,GcnNativeFiber* fiber,Guest& state,unsigned tick) {
    CHECK(gcn_native_fiber_switch_to(set,fiber));
    CHECK(state.tick==tick);
    CHECK(state.sum==1.0+tick*(tick+1)*0.0625);
    CHECK(state.hash==expected_hash(tick));
}
int main() {
    { auto* set=gcn_native_fibers_open();CHECK(set);Guest state{set};
      auto* fiber=gcn_native_fiber_create(set,guest,&state);CHECK(fiber);
      for(unsigned t=1;t<=9;t++)advance(set,fiber,state,t);
      CHECK(gcn_native_fiber_switch_to(set,fiber));CHECK(!gcn_native_fiber_switch_to(set,fiber));
      CHECK(!gcn_native_fibers_capture(set));gcn_native_fibers_close(set); }
    if(!gcn_native_fibers_checkpoint_supported()) {
        std::puts("ordinary portable fibers passed; checkpoint backend unavailable");return failures?1:0;
    }
    auto* set=gcn_native_fibers_open_checkpointable();CHECK(set);
    Guest a{set},b{set};auto* first=gcn_native_fiber_create(set,guest,&a);auto* second=gcn_native_fiber_create(set,guest,&b);
    CHECK(first && second);
    for(unsigned t=1;t<=3;t++) { advance(set,first,a,t);advance(set,second,b,t); }
    auto* early=gcn_native_fibers_capture(set);CHECK(early);if(!early)return 1;
    Guest future{set};auto* transient=gcn_native_fiber_create(set,guest,&future);
    advance(set,transient,future,1);
    for(unsigned t=4;t<=7;t++) { advance(set,first,a,t);advance(set,second,b,t); }
    auto* later=gcn_native_fibers_capture(set);CHECK(later);if(!later)return 1;
    CHECK(gcn_native_fiber_discard(set,transient));
    for(unsigned t=8;t<=9;t++) { advance(set,first,a,t);advance(set,second,b,t); }
    CHECK(gcn_native_fiber_switch_to(set,first));CHECK(gcn_native_fiber_switch_to(set,second));
    auto* other=gcn_native_fibers_open_checkpointable();CHECK(other);
    CHECK(!gcn_native_fibers_restore(other,early));gcn_native_fibers_close(other);
    CHECK(gcn_native_fibers_restore(set,early));
    auto* parked=gcn_native_fibers_capture(set);CHECK(parked);if(!parked)return 1;
    /* Closing the source immediately cannot invalidate pending restoration. */
    gcn_native_fibers_checkpoint_close(early);
    advance(set,first,a,4);
    auto* partial=gcn_native_fibers_capture(set);CHECK(partial);if(!partial)return 1;
    advance(set,second,b,4);
    CHECK(gcn_native_fibers_restore(set,parked));gcn_native_fibers_checkpoint_close(parked);
    advance(set,first,a,4);advance(set,second,b,4);
    CHECK(gcn_native_fibers_restore(set,partial));gcn_native_fibers_checkpoint_close(partial);
    advance(set,first,a,5);advance(set,second,b,4);
    CHECK(gcn_native_fibers_restore(set,later));gcn_native_fibers_checkpoint_close(later);
    advance(set,first,a,8);advance(set,second,b,8);
    advance(set,transient,future,2);
    CHECK(gcn_native_fiber_discard(set,first));CHECK(gcn_native_fiber_discard(set,second));
    CHECK(gcn_native_fiber_discard(set,transient));
    gcn_native_fibers_close(set);
    if(!failures)std::puts("fiber rollback: nested stack data, FP locals, completed entries, branch restores and source lifetime passed");
    return failures?1:0;
}
