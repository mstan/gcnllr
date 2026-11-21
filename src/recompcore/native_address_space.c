/* SPDX-License-Identifier: MIT */
#if defined(__linux__)
#define _GNU_SOURCE
#endif

#include "native_address_space.h"
#include <stddef.h>

#if UINTPTR_MAX > UINT32_MAX && (defined(_WIN32) || defined(__linux__))
#define GUEST_SPACE_BYTES ((size_t)UINT32_MAX + 1u)
#define MEM1_CACHED 0x80000000u
#define MEM1_UNCACHED 0xc0000000u

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Resolve the placeholder APIs dynamically so older supported Windows
 * versions can still use the checked provider without loader dependencies. */
typedef PVOID (WINAPI *ReserveView)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, PVOID, ULONG);
typedef PVOID (WINAPI *MapView)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, PVOID, ULONG);
typedef void (WINAPI *GenericProcedure)(void);
#define RESERVE_PLACEHOLDER 0x00040000u
#define REPLACE_PLACEHOLDER 0x00004000u
#define PRESERVE_PLACEHOLDER 0x00000002u

static void view_boundaries(uint32_t size, size_t boundaries[6]) {
    boundaries[0] = 0;
    boundaries[1] = MEM1_CACHED;
    boundaries[2] = MEM1_CACHED + size;
    boundaries[3] = MEM1_UNCACHED;
    boundaries[4] = MEM1_UNCACHED + size;
    boundaries[5] = GUEST_SPACE_BYTES;
}

bool gcn_native_address_space_open(GcnNativeAddressSpace* space, uint32_t mem1_size) {
    *space = (GcnNativeAddressSpace){0};
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    if (!mem1_size || mem1_size >= 0x40000000u || mem1_size % info.dwAllocationGranularity)
        return false;
    const HMODULE kernel = GetModuleHandleW(L"kernelbase.dll");
    if (!kernel)
        return false;
    const ReserveView reserve = (ReserveView)(GenericProcedure)GetProcAddress(kernel, "VirtualAlloc2");
    const MapView map = (MapView)(GenericProcedure)GetProcAddress(kernel, "MapViewOfFile3");
    if (!reserve || !map)
        return false;
    const HANDLE store = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                            0, mem1_size, NULL);
    if (!store)
        return false;
    uint8_t* base = reserve(NULL, NULL, GUEST_SPACE_BYTES, MEM_RESERVE | RESERVE_PLACEHOLDER,
                            PAGE_NOACCESS, NULL, 0);
    unsigned split = 0, mapped = 0;
    size_t limits[6];
    view_boundaries(mem1_size, limits);
    if (base) {
        while (split < 4 && VirtualFree(base + limits[split], limits[split+1]-limits[split],
                                        MEM_RELEASE | PRESERVE_PLACEHOLDER))
            ++split;
        if (split == 4) {
            for (unsigned alias = 1; alias <= 3; alias += 2) {
                if (map(store, NULL, base + limits[alias], 0, mem1_size, REPLACE_PLACEHOLDER,
                        PAGE_READWRITE, NULL, 0) != base + limits[alias])
                    break;
                mapped |= 1u << alias;
            }
        }
    }
    uint8_t* mem1 = NULL;
    if (mapped == ((1u << 1) | (1u << 3)))
        mem1 = MapViewOfFile(store, FILE_MAP_WRITE, 0, 0, mem1_size);
    CloseHandle(store);
    if (!mem1) {
        if (base) {
            for (unsigned i = 0; i <= split; ++i) {
                if (mapped & (1u << i))
                    UnmapViewOfFile(base + limits[i]);
                else
                    VirtualFree(base + limits[i], 0, MEM_RELEASE);
            }
        }
        return false;
    }
    *space = (GcnNativeAddressSpace){base, mem1, mem1_size};
    return true;
}

void gcn_native_address_space_close(GcnNativeAddressSpace* space) {
    uint8_t* base = space->base;
    if (!base)
        return;
    size_t limits[6];
    view_boundaries(space->mem1_size, limits);
    UnmapViewOfFile(space->mem1);
    UnmapViewOfFile(base + limits[1]);
    UnmapViewOfFile(base + limits[3]);
    for (unsigned i = 0; i <= 4; i += 2)
        VirtualFree(base + limits[i], 0, MEM_RELEASE);
    *space = (GcnNativeAddressSpace){0};
}

#else
#include <sys/mman.h>
#include <unistd.h>

bool gcn_native_address_space_open(GcnNativeAddressSpace* space, uint32_t mem1_size) {
    *space = (GcnNativeAddressSpace){0};
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0 || !mem1_size || mem1_size >= 0x40000000u || mem1_size % page_size)
        return false;
    const int store = memfd_create("gcnllr-mem1", MFD_CLOEXEC);
    if (store < 0)
        return false;
    uint8_t* base = MAP_FAILED;
    if (ftruncate(store, mem1_size) == 0)
        base = mmap(NULL, GUEST_SPACE_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    const bool mapped = base != MAP_FAILED &&
        mmap(base + MEM1_CACHED, mem1_size, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_SHARED,
             store, 0) == base + MEM1_CACHED &&
        mmap(base + MEM1_UNCACHED, mem1_size, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_SHARED,
             store, 0) == base + MEM1_UNCACHED;
    uint8_t* mem1 = mapped ? mmap(NULL, mem1_size, PROT_READ | PROT_WRITE, MAP_SHARED, store, 0)
                           : MAP_FAILED;
    close(store);
    if (mem1 == MAP_FAILED) {
        if (base != MAP_FAILED)
            munmap(base, GUEST_SPACE_BYTES);
        return false;
    }
    *space = (GcnNativeAddressSpace){base, mem1, mem1_size};
    return true;
}

void gcn_native_address_space_close(GcnNativeAddressSpace* space) {
    if (space->base) {
        munmap(space->mem1, space->mem1_size);
        munmap(space->base, GUEST_SPACE_BYTES);
    }
    *space = (GcnNativeAddressSpace){0};
}
#endif

#else
bool gcn_native_address_space_open(GcnNativeAddressSpace* space, uint32_t mem1_size) {
    (void)mem1_size;
    *space = (GcnNativeAddressSpace){0};
    return false;
}

void gcn_native_address_space_close(GcnNativeAddressSpace* space) {
    (void)space;
}
#endif
