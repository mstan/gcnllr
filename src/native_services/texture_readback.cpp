// SPDX-License-Identifier: GPL-3.0-or-later
// Ordered RGBA readback adapted from pinned RecompCore Aurora gfx/texture.cpp.
// Retains the caller's bytes/format contract; uses completion events and a
// staging buffer owned by Aurora's render worker instead of per-copy polling.
#include "gfx/common.hpp"
#include "gfx/texture.hpp"
#include "gfx/render_worker.hpp"
#include "webgpu/gpu.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <thread>

namespace aurora::gfx {
namespace {
struct ReadbackPool {
    wgpu::Buffer buffer;
    uint64_t capacity{},reads{},allocations{},polls{};
    ~ReadbackPool() {
        std::fprintf(stderr,"[native-gpu-readback] reads=%llu allocations=%llu fallback-polls=%llu capacity=%llu\n",
            (unsigned long long)reads,(unsigned long long)allocations,
            (unsigned long long)polls,(unsigned long long)capacity);
    }
};
struct ReadbackResult {
    std::vector<uint8_t> rgba;
    std::exception_ptr error;
    bool done{};
};
}

std::vector<uint8_t> read_texture_rgba8(const TextureHandle& texture) {
    if(!texture || render_worker::is_worker_thread())return {};
    return read_texture_rgba8(texture->texture,texture->size,texture->format);
}
std::vector<uint8_t> read_texture_rgba8(const wgpu::Texture& texture,wgpu::Extent3D size,
                                      wgpu::TextureFormat format) {
    if(!texture || render_worker::is_worker_thread() || !size.width || !size.height ||
       size.width>(UINT32_MAX-255u)/4u)return {};
    const bool bgra=format==wgpu::TextureFormat::BGRA8Unorm || format==wgpu::TextureFormat::BGRA8UnormSrgb;
    if(!bgra && format!=wgpu::TextureFormat::RGBA8Unorm && format!=wgpu::TextureFormat::RGBA8UnormSrgb)return {};
    auto result=std::make_shared<ReadbackResult>();
    render_worker::enqueue_work([texture,size,bgra,result] {
        // This worker exits (and destroys its TLS) before webgpu::shutdown.
        // Nothing is retained on the machine/FIFO thread across device teardown.
        static thread_local ReadbackPool pool;
        try {
            const uint32_t stride=(size.width*4u+255u)&~255u;
            const uint64_t bytes=uint64_t(stride)*size.height;
            if(!pool.buffer || pool.capacity<bytes) {
                const wgpu::BufferDescriptor descriptor{.label="GX ordered copy readback",
                    .usage=wgpu::BufferUsage::MapRead|wgpu::BufferUsage::CopyDst,.size=bytes};
                pool.buffer=webgpu::g_device.CreateBuffer(&descriptor);pool.capacity=bytes;++pool.allocations;
            }
            ++pool.reads;
            auto buffer=pool.buffer;
            auto encoder=webgpu::g_device.CreateCommandEncoder();
            if(!buffer || !encoder)return;
            const wgpu::TexelCopyTextureInfo source{.texture=texture};
            const wgpu::TexelCopyBufferInfo destination{
                .layout={.bytesPerRow=stride,.rowsPerImage=size.height},.buffer=buffer};
            const wgpu::Extent3D extent{.width=size.width,.height=size.height,.depthOrArrayLayers=1};
            encoder.CopyTextureToBuffer(&source,&destination,&extent);
            const auto commands=encoder.Finish();webgpu::g_queue.Submit(1,&commands);
            const auto future=buffer.MapAsync(wgpu::MapMode::Read,0,bytes,wgpu::CallbackMode::WaitAnyOnly,
                [buffer,bytes,stride,size,bgra,result](wgpu::MapAsyncStatus status,wgpu::StringView) {
                    if(status==wgpu::MapAsyncStatus::Success) {
                        try {
                            const auto* mapped=static_cast<const uint8_t*>(buffer.GetConstMappedRange(0,bytes));
                            if(mapped) {
                                result->rgba.resize(size_t(size.width)*size.height*4u);
                                for(uint32_t y=0;y<size.height;y++) {
                                    auto* row=result->rgba.data()+size_t(y)*size.width*4u;
                                    std::memcpy(row,mapped+size_t(y)*stride,size.width*4u);
                                    if(bgra)for(uint32_t x=0;x<size.width;x++)std::swap(row[x*4u],row[x*4u+2u]);
                                }
                            }
                        }catch(...) {result->error=std::current_exception();}
                        buffer.Unmap();
                    }
                    result->done=true;
                });
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            webgpu::g_instance.WaitAny(future,5000000000ull);
            // Hosts without timed WaitAny retain a bounded portable fallback.
            // WaitAnyOnly callbacks execute here; no asynchronous result race.
            while(!result->done && std::chrono::steady_clock::now()<deadline) {
                ++pool.polls;webgpu::g_instance.WaitAny(future,0);
                if(!result->done)std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
            if(!result->done || result->rgba.empty()) {pool.buffer={};pool.capacity=0;}
        }catch(...) {result->error=std::current_exception();pool.buffer={};pool.capacity=0;}
    });
    render_worker::synchronize();
    if(result->error)std::rethrow_exception(result->error);
    return result->done?std::move(result->rgba):std::vector<uint8_t>{};
}
}
