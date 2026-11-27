/* SPDX-License-Identifier: MIT
 * Included by native_fiber.cpp. Only parked, owned stacks are copied. Windows
 * keeps its documented Fiber scheduler/TEB ownership; restoration lands through
 * RtlRestoreContext on that same fiber, from a temporary lower stack frame.
 * No opaque OS fiber structure is inspected or modified.
 */
struct GcnFiberImage {
    GcnNativeFiber* fiber{};
    bool finished{}, discarded{};
    std::uintptr_t low{};
    std::vector<unsigned char> bytes;
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    CONTEXT context{};
#elif defined(__linux__)
    ucontext_t context{};
#endif
};

struct GcnNativeFiberCheckpoint {
    GcnNativeFibers* owner{};
    std::vector<GcnFiberImage> images;
};

#if defined(_WIN32)
#if defined(_M_X64) || defined(__x86_64__)
#if defined(_MSC_VER)
#define GCN_FIBER_NOINLINE __declspec(noinline)
#define GCN_FIBER_ALLOCA _alloca
#else
#define GCN_FIBER_NOINLINE __attribute__((noinline))
#define GCN_FIBER_ALLOCA __builtin_alloca
#endif

/* This helper's whole frame is below both the current and restored stack.
 * Its caller never returns after copying over the abandoned future frames. */
[[noreturn]] static GCN_FIBER_NOINLINE void fiber_restore_low(GcnNativeFiber* fiber) {
    GcnFiberImage* image=fiber->pending;
    fiber->pending=nullptr;
    fiber->suspended=image->context;
    std::memcpy(reinterpret_cast<void*>(image->low),image->bytes.data(),image->bytes.size());
    delete image;
    fiber->restored=true;
    RtlRestoreContext(&fiber->suspended,nullptr);
    std::terminate();
}

[[noreturn]] static GCN_FIBER_NOINLINE void fiber_restore_jump(GcnNativeFiber* fiber) {
    volatile unsigned char marker{};
    const auto here=reinterpret_cast<std::uintptr_t>(&marker);
    const auto low=fiber->pending->low;
    const std::size_t gap=(here>low ? here-low : 0u)+32768u;
    /* Both live and target stacks were validated with 64 KiB of spare space.
     * The allocation is probed by the compiler's ordinary stack machinery. */
    auto* scratch=static_cast<volatile unsigned char*>(GCN_FIBER_ALLOCA(gap));
    scratch[0]=0;
    fiber_restore_low(fiber);
}

static GCN_FIBER_NOINLINE void fiber_switch_windows(GcnNativeFiber* previous,GcnNativeFiber* target) {
    if (previous->owner->checkpointable && previous!=&previous->owner->root) {
        /* GetCurrentThreadStackLimits follows the current OS fiber's bounds. */
        using Limits=void (WINAPI *)(PULONG_PTR,PULONG_PTR);
        static auto limits=reinterpret_cast<Limits>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetCurrentThreadStackLimits"));
        ULONG_PTR low{},high{};
        if(limits)limits(&low,&high);
        previous->stack_low=low;previous->stack_high=high;
        RtlCaptureContext(&previous->suspended);
        if(previous->restored) { previous->restored=false;return; }
        previous->context_valid=low && high && previous->suspended.Rsp>=low+65536u && previous->suspended.Rsp<high;
    }
    SwitchToFiber(target->handle);
    if(previous->pending)fiber_restore_jump(previous);
}
#else
static void fiber_switch_windows(GcnNativeFiber*,GcnNativeFiber* target) { SwitchToFiber(target->handle); }
#endif
#endif

bool gcn_native_fibers_checkpoint_supported(void) {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    auto kernel=GetModuleHandleW(L"kernel32.dll");
    if(!GetProcAddress(kernel,"GetCurrentThreadStackLimits"))return false;
    /* Do not bypass shadow-stack protection. This stack-image provider has
     * not qualified restoring CET shadow stacks; refuse that profile early. */
    using Policy=BOOL (WINAPI *)(HANDLE,PROCESS_MITIGATION_POLICY,PVOID,SIZE_T);
    auto policy=reinterpret_cast<Policy>(GetProcAddress(kernel,"GetProcessMitigationPolicy"));
    PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY shadow{};
    if(policy && policy(GetCurrentProcess(),ProcessUserShadowStackPolicy,&shadow,sizeof(shadow)) &&
       shadow.EnableUserShadowStack)return false;
    return true;
#elif defined(__linux__)
    return true;
#else
    return false;
#endif
}

GcnNativeFibers* gcn_native_fibers_open_checkpointable(void) {
    if(!gcn_native_fibers_checkpoint_supported())return nullptr;
    auto* set=gcn_native_fibers_open();
    if(set)set->checkpointable=true;
    return set;
}

GcnNativeFiberCheckpoint* gcn_native_fibers_capture(GcnNativeFibers* set) {
    if(!set || !set->checkpointable || set->current!=&set->root)return nullptr;
    auto* checkpoint=new(std::nothrow)GcnNativeFiberCheckpoint;
    if(!checkpoint)return nullptr;
    checkpoint->owner=set;
    try {
        for(auto* fiber=set->created;fiber;fiber=fiber->next) {
            if(fiber->discarded)continue;
            GcnFiberImage image;image.fiber=fiber;image.finished=fiber->finished;
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
            if(fiber->pending) {
                // Restore parks this logical image until its fiber next runs.
                // A replay may checkpoint again before every guest thread has
                // resumed; retain its queued bytes, never the abandoned stack.
                image=*fiber->pending;
            } else {
                if(!fiber->context_valid) { delete checkpoint;return nullptr; }
                image.context=fiber->suspended;image.low=image.context.Rsp;
                image.bytes.resize(fiber->stack_high-image.low);
                std::memcpy(image.bytes.data(),reinterpret_cast<void*>(image.low),image.bytes.size());
            }
#elif defined(__linux__)
            image.context=fiber->handle;
            image.low=reinterpret_cast<std::uintptr_t>(fiber->handle.uc_stack.ss_sp);
            image.bytes.resize(fiber->handle.uc_stack.ss_size);
            std::memcpy(image.bytes.data(),reinterpret_cast<void*>(image.low),image.bytes.size());
#else
            delete checkpoint;return nullptr;
#endif
            checkpoint->images.push_back(std::move(image));
        }
    } catch(const std::bad_alloc&) { delete checkpoint;return nullptr; }
    for(auto& image:checkpoint->images)++image.fiber->checkpoint_refs;
    return checkpoint;
}

bool gcn_native_fibers_restore(GcnNativeFibers* set,const GcnNativeFiberCheckpoint* checkpoint) {
    if(!set || !checkpoint || checkpoint->owner!=set || set->current!=&set->root)return false;
    /* Allocate all Windows pending images before changing any live state. */
    std::vector<GcnFiberImage*> prepared;
    try {
        for(const auto& image:checkpoint->images) {
            auto* fiber=image.fiber;
            if(!fiber || fiber->owner!=set || !fiber->checkpoint_refs)throw std::bad_alloc();
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
            if(!fiber->context_valid || fiber->suspended.Rsp<fiber->stack_low+65536u ||
               image.low<fiber->stack_low+65536u || image.low>fiber->stack_high ||
               image.bytes.size()!=fiber->stack_high-image.low)throw std::bad_alloc();
            auto* copy=new GcnFiberImage(image);
            try { prepared.push_back(copy); } catch(...) { delete copy;throw; }
#elif defined(__linux__)
            if(image.low!=reinterpret_cast<std::uintptr_t>(fiber->handle.uc_stack.ss_sp) ||
               image.bytes.size()!=fiber->handle.uc_stack.ss_size)throw std::bad_alloc();
#else
            return false;
#endif
        }
    } catch(const std::bad_alloc&) { for(auto* p:prepared)delete p;return false; }
    for(auto* fiber=set->created;fiber;fiber=fiber->next)fiber->discarded=true;
    std::size_t index=0;
    for(const auto& image:checkpoint->images) {
        auto* fiber=image.fiber;fiber->finished=image.finished;fiber->discarded=image.discarded;
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
        delete fiber->pending;fiber->pending=prepared[index++];
#elif defined(__linux__)
        fiber->handle=image.context;
        std::memcpy(reinterpret_cast<void*>(image.low),image.bytes.data(),image.bytes.size());
#endif
    }
    for(auto* fiber=set->created;fiber;) {
        auto* next=fiber->next;
        if(fiber->discarded && !fiber->checkpoint_refs)
            (void)gcn_native_fiber_discard(set,fiber);
        fiber=next;
    }
    return true;
}

void gcn_native_fibers_checkpoint_close(GcnNativeFiberCheckpoint* checkpoint) {
    if(!checkpoint)return;
    for(auto& image:checkpoint->images) {
        auto* fiber=image.fiber;
        if(fiber->checkpoint_refs)--fiber->checkpoint_refs;
        if(!fiber->checkpoint_refs && fiber->discarded)
            (void)gcn_native_fiber_discard(checkpoint->owner,fiber);
    }
    delete checkpoint;
}
