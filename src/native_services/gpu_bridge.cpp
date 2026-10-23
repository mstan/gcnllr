// SPDX-License-Identifier: MIT
#include "gpu_bridge.hpp"
#include <gxruntime/gxcore/shader.hpp>
#include <aurora/aurora.h>
#include "gfx/common.hpp"
#include "gfx/texture.hpp"
#include "gfx/clear.hpp"
#include "gfx/gxcore_draw.hpp"
#include "gfx/pipeline_cache.hpp"
#include "gfx/render_worker.hpp"
#include "gfx/efb_readback.hpp"
#include "gfx/depth_peek.hpp"
#include "gx/gx.hpp"
#include "imgui.hpp"
#include "window.hpp"
#include "webgpu/gpu.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <avrt.h>
#endif

namespace aurora::gfx {
void machine_copy_clear(const wgpu::RenderPipeline&,ClipRect,wgpu::Color,float);
}

namespace gcnllr::gpu_bridge {
namespace gfx=aurora::gfx;
namespace gpu=aurora::webgpu;
namespace worker=aurora::gfx::render_worker;
static gpu::TextureWithSampler scanout;
static std::array<wgpu::RenderPipeline,8> clear_pipelines;
static std::vector<uint8_t> pixels;
static wgpu::Buffer readback_buffer;
static uint64_t readback_capacity{};
static std::vector<gfx::TextureHandle> display_textures;
static size_t pending_displays{};
#ifdef _WIN32
static HANDLE main_schedule{},render_schedule{};
#endif

void initialize() {
#ifdef _WIN32
    // Real-time media work must not compete as a background batch job.
    // MMCSS scopes the scheduling request to the two deadline-bearing threads
    // and reverts it on those same threads during normal service shutdown.
    DWORD index{};main_schedule=AvSetMmThreadCharacteristicsW(L"Games",&index);
    worker::enqueue_work([] {DWORD index{};render_schedule=AvSetMmThreadCharacteristicsW(L"Games",&index);});
    worker::synchronize();
    std::fprintf(stderr,"[native-gx-scheduler] main=%s render=%s\n",
        main_schedule ? "MMCSS Games" : "normal",render_schedule ? "MMCSS Games" : "normal");
#endif
    // Compile the general fallback before any firmware time or audio starts.
    // Other fixed-function variants share these shaders and remain small;
    // first-use guest geometry must neither disappear nor pause boot for DXC.
    if (gfx::ubershader_mode()!=0) {
        gfx::gxcore::PipelineConfig config{};
        config.msaaSamples=gpu::g_graphicsConfig.msaaSamples;config.depthOnly=2;
        config.key.color_update=1;config.key.blend_enable=1;config.key.depth_func=3;
        config.key.src_factor=config.key.src_factor_alpha=4;
        config.key.dst_factor=config.key.dst_factor_alpha=5;
        const auto ref=gfx::pipeline_ref(config);
        wgpu::RenderPipeline pipeline;
        if (!gfx::get_pipeline(ref,pipeline) || !pipeline)
            throw std::runtime_error("Native GPU fallback pipeline did not compile");
    }
}
bool settle_framebuffer() {
    // Aurora's first begin binds the window-sized EFB before VI's pending
    // native framebuffer resize. Start a continuation on the settled target
    // before any retail copy or draw can reference the obsolete attachment.
    finish();
    return gfx::begin_frame(false);
}
void record_display_copy(const gxruntime::gxcore::EfbCopyCommand& copy) {
    if (!copy.width || !copy.height || copy.src_x+copy.width>640 || copy.src_y+copy.height>480)
        throw std::runtime_error("Display copy outside supported EFB");
    if (pending_displays==display_textures.size()) display_textures.emplace_back();
    auto& texture=display_textures[pending_displays++];
    if (!texture || texture->size.width!=copy.width || texture->size.height!=copy.height)
        texture=gfx::new_render_texture(copy.width,copy.height,GX_TF_RGBA8,"GameCube display band");
    const auto& fb=gpu::g_frameBuffer;
    const gfx::ClipRect rect{int(copy.src_x*fb.size.width/640),int(copy.src_y*fb.size.height/480),
        int(copy.width*fb.size.width/640),int(copy.height*fb.size.height/480)};
    if (rect.width!=int(copy.width) || rect.height!=int(copy.height))
        throw std::runtime_error("Display-band GPU scaling is unsupported");
    gfx::resolve_pass(texture,rect,false,false,false,{},0,GX_TF_RGBA8);
    if (copy.clear && (copy.color_update || copy.alpha_update || copy.depth_update)) {
        const unsigned key=unsigned(copy.color_update)|unsigned(copy.alpha_update)*2|unsigned(copy.depth_update)*4;
        auto& pipeline=clear_pipelines[key];
        if (!pipeline) pipeline=gfx::clear::create_pipeline({.msaaSamples=gpu::g_graphicsConfig.msaaSamples,
            .clearColor=copy.color_update,.clearAlpha=copy.alpha_update,.clearDepth=copy.depth_update});
        float z=copy.clear_z/16777215.f;if (aurora::gx::UseReversedZ) z=1-z;
        gfx::machine_copy_clear(pipeline,rect,{copy.clear_r/255.,copy.clear_g/255.,copy.clear_b/255.,copy.clear_a/255.},z);
    }
}
std::vector<CopiedImage> take_display_copies() {
    if (!pending_displays) return {};
    if (!gfx::segment_frame()) throw std::runtime_error("Display fence submission failed");
    struct Result {std::vector<CopiedImage> images;};
    auto result=std::make_shared<Result>();
    std::vector<gfx::TextureHandle> textures(display_textures.begin(),display_textures.begin()+pending_displays);
    worker::enqueue_work([textures=std::move(textures),result] {
        uint64_t total=0;std::vector<uint64_t> offsets;
        for (const auto& texture:textures) {
            offsets.push_back(total);total+=uint64_t((texture->size.width*4+255)&~255u)*texture->size.height;
        }
        if (!readback_buffer || readback_capacity<total) {
            const wgpu::BufferDescriptor descriptor{.label="GameCube completed display copies",
                .usage=wgpu::BufferUsage::MapRead|wgpu::BufferUsage::CopyDst,.size=total};
            readback_buffer=gpu::g_device.CreateBuffer(&descriptor);readback_capacity=total;
        }
        auto encoder=gpu::g_device.CreateCommandEncoder();
        for (size_t i=0;i<textures.size();i++) {
            const auto& texture=textures[i];
            const wgpu::TexelCopyTextureInfo source{.texture=texture->texture};
            const wgpu::TexelCopyBufferInfo destination{.layout={.offset=offsets[i],
                .bytesPerRow=(texture->size.width*4+255)&~255u,.rowsPerImage=texture->size.height},.buffer=readback_buffer};
            encoder.CopyTextureToBuffer(&source,&destination,&texture->size);
        }
        const auto commands=encoder.Finish();gpu::g_queue.Submit(1,&commands);
        auto buffer=readback_buffer;
        const auto future=buffer.MapAsync(wgpu::MapMode::Read,0,total,wgpu::CallbackMode::WaitAnyOnly,
            [buffer,total,textures,offsets,result](wgpu::MapAsyncStatus status,wgpu::StringView) {
                if (status!=wgpu::MapAsyncStatus::Success) return;
                const auto* mapped=static_cast<const uint8_t*>(buffer.GetConstMappedRange(0,total));
                if (mapped) for (size_t i=0;i<textures.size();i++) {
                    const auto& t=textures[i];const auto w=t->size.width,h=t->size.height;
                    CopiedImage image{w,h,std::vector<uint8_t>(size_t(w)*h*4)};
                    const bool bgra=t->format==wgpu::TextureFormat::BGRA8Unorm;
                    const size_t stride=(w*4+255)&~255u;
                    for (uint32_t y=0;y<h;y++) {
                        auto* row=image.rgba.data()+size_t(y)*w*4;
                        std::memcpy(row,mapped+offsets[i]+size_t(y)*stride,w*4);
                        if (bgra) for (uint32_t x=0;x<w;x++) std::swap(row[x*4],row[x*4+2]);
                    }
                    result->images.push_back(std::move(image));
                }
                buffer.Unmap();
            });
        gpu::g_instance.WaitAny(future,5000000000ull);
    });
    worker::synchronize();
    if (result->images.size()!=pending_displays) throw std::runtime_error("Display fence readback failed");
    pending_displays=0;
    return std::move(result->images);
}

std::vector<uint8_t> read_efb(uint32_t& width,uint32_t& height) {
    // End a recording segment without presenting or clearing the EFB.
    if (!gfx::segment_frame()) throw std::runtime_error("EFB submission failed");
    const auto& fb=gpu::g_graphicsConfig.msaaSamples>1 ? gpu::g_frameBufferResolved : gpu::g_frameBuffer;
    width=fb.size.width;height=fb.size.height;
    struct Result {std::vector<uint8_t> rgba;};
    auto result=std::make_shared<Result>();
    // This is a synchronous caller-visible copy, not an occasional screenshot.
    // Wait on the GPU completion event itself, without a timer/polling floor or
    // a new large staging allocation for every band of every BIOS frame.
    const auto texture=fb.texture;
    const auto size=fb.size;
    const bool bgra=fb.format==wgpu::TextureFormat::BGRA8Unorm;
    worker::enqueue_work([texture,size,bgra,result] {
        const uint32_t stride=(size.width*4+255)&~255u;
        const uint64_t bytes=uint64_t(stride)*size.height;
        if (!readback_buffer || readback_capacity<bytes) {
            const wgpu::BufferDescriptor descriptor{.label="GameCube EFB CPU copy",
                .usage=wgpu::BufferUsage::MapRead|wgpu::BufferUsage::CopyDst,.size=bytes};
            readback_buffer=gpu::g_device.CreateBuffer(&descriptor);readback_capacity=bytes;
        }
        auto encoder=gpu::g_device.CreateCommandEncoder();
        const wgpu::TexelCopyTextureInfo source{.texture=texture};
        const wgpu::TexelCopyBufferInfo destination{
            .layout={.bytesPerRow=stride,.rowsPerImage=size.height},.buffer=readback_buffer};
        encoder.CopyTextureToBuffer(&source,&destination,&size);
        const auto commands=encoder.Finish();gpu::g_queue.Submit(1,&commands);
        auto buffer=readback_buffer;
        const auto future=buffer.MapAsync(wgpu::MapMode::Read,0,bytes,wgpu::CallbackMode::WaitAnyOnly,
            [buffer,bytes,stride,size,bgra,result](wgpu::MapAsyncStatus status,wgpu::StringView) {
                if (status!=wgpu::MapAsyncStatus::Success) return;
                const auto* mapped=static_cast<const uint8_t*>(buffer.GetConstMappedRange(0,bytes));
                if (mapped) {
                    result->rgba.resize(size_t(size.width)*size.height*4);
                    for (uint32_t y=0;y<size.height;y++) {
                        auto* row=result->rgba.data()+size_t(y)*size.width*4;
                        std::memcpy(row,mapped+size_t(y)*stride,size.width*4);
                        if (bgra) for (uint32_t x=0;x<size.width;x++) std::swap(row[x*4],row[x*4+2]);
                    }
                }
                buffer.Unmap();
            });
        gpu::g_instance.WaitAny(future,5000000000ull);
    });
    worker::synchronize();
    auto rgba=std::move(result->rgba);
    if (!width || !height || rgba.size()!=size_t(width)*height*4)
        throw std::runtime_error("Actual GPU EFB readback failed");
    return rgba;
}
void clear_efb(const gxruntime::gxcore::EfbCopyCommand& copy) {
    if (!copy.clear || (!copy.color_update && !copy.alpha_update && !copy.depth_update)) return;
    worker::enqueue_work([copy] {
        const unsigned key=unsigned(copy.color_update)|unsigned(copy.alpha_update)*2|unsigned(copy.depth_update)*4;
        auto& pipeline=clear_pipelines[key];
        if (!pipeline) pipeline=gfx::clear::create_pipeline({.msaaSamples=gpu::g_graphicsConfig.msaaSamples,
            .clearColor=copy.color_update,.clearAlpha=copy.alpha_update,.clearDepth=copy.depth_update});
        const auto& fb=gpu::g_frameBuffer;
        wgpu::RenderPassColorAttachment color{};
        color.view=fb.view;color.loadOp=wgpu::LoadOp::Load;color.storeOp=wgpu::StoreOp::Store;
        if (gpu::g_graphicsConfig.msaaSamples>1) color.resolveTarget=gpu::g_frameBufferResolved.view;
        wgpu::RenderPassDepthStencilAttachment depth{};
        depth.view=gpu::g_depthBuffer.view;depth.depthLoadOp=wgpu::LoadOp::Load;depth.depthStoreOp=wgpu::StoreOp::Store;
        const wgpu::RenderPassDescriptor descriptor{.label="GameCube EFB copy clear",
            .colorAttachmentCount=1,.colorAttachments=&color,.depthStencilAttachment=&depth};
        auto encoder=gpu::g_device.CreateCommandEncoder();
        auto pass=encoder.BeginRenderPass(&descriptor);
        pass.SetPipeline(pipeline);
        const wgpu::Color clear{copy.clear_r/255.,copy.clear_g/255.,copy.clear_b/255.,copy.clear_a/255.};
        pass.SetBlendConstant(&clear);
        float z=copy.clear_z/16777215.f;if (aurora::gx::UseReversedZ) z=1-z;
        pass.SetViewport(0,0,float(fb.size.width),float(fb.size.height),z,z);
        const uint32_t left=std::min(fb.size.width,uint32_t(uint64_t(copy.src_x)*fb.size.width/640));
        const uint32_t top=std::min(fb.size.height,uint32_t(uint64_t(copy.src_y)*fb.size.height/480));
        const uint32_t right=std::min(fb.size.width,uint32_t(uint64_t(copy.src_x+copy.width)*fb.size.width/640));
        const uint32_t bottom=std::min(fb.size.height,uint32_t(uint64_t(copy.src_y+copy.height)*fb.size.height/480));
        if (right>left && bottom>top) {pass.SetScissorRect(left,top,right-left,bottom-top);pass.Draw(3);}
        pass.End();const auto commands=encoder.Finish();gpu::g_queue.Submit(1,&commands);
    });
}
bool present(const uint8_t* yuy2,uint32_t width,uint32_t height,uint32_t stride) {
    if (!yuy2 || !width || !height || width>640 || height>576 || (width&1) || stride<width*2)
        throw std::runtime_error("Invalid VI scanout");
    // The previous present must be submitted before its texture is updated.
    // Queue ordering then protects the previous frame without a GPU idle wait.
    worker::synchronize();
    if (!scanout.texture || scanout.size.width!=width || scanout.size.height!=height)
        scanout=gpu::create_render_texture(width,height,false);
    pixels.resize(size_t(width)*height*4);
    const bool bgra=scanout.format==wgpu::TextureFormat::BGRA8Unorm;
    for (uint32_t y=0;y<height;y++) for (uint32_t x=0;x<width;x+=2) {
        const auto* pair=yuy2+size_t(y)*stride+x*2;
        const int d=int(pair[1])-128,e=int(pair[3])-128;
        const int red=409*e+128,green=-100*d-208*e+128,blue=516*d+128;
        const auto clamp=[](int value){return uint8_t(std::clamp(value,0,255));};
        for (unsigned n=0;n<2;n++) {
            const int c=298*(int(pair[n*2])-16);
            auto* out=pixels.data()+(size_t(y)*width+x+n)*4;
            out[bgra?2:0]=clamp((c+red)>>8);out[1]=clamp((c+green)>>8);
            out[bgra?0:2]=clamp((c+blue)>>8);out[3]=255;
        }
    }
    const wgpu::TexelCopyTextureInfo destination{.texture=scanout.texture};
    const wgpu::TexelCopyBufferLayout layout{.bytesPerRow=width*4,.rowsPerImage=height};
    gpu::g_queue.WriteTexture(&destination,pixels.data(),pixels.size(),&layout,&scanout.size);
    worker::enqueue_work([] {gpu::set_present_source_override(&scanout);});
    aurora_end_frame();
    worker::enqueue_work([] {gpu::set_present_source_override(nullptr);});
    aurora::imgui::new_frame(aurora::window::get_window_size());
    const bool ok=gfx::begin_frame(true);
    worker::synchronize();
    return ok;
}
void finish() {
    gfx::finish();
    gfx::end_frame([](wgpu::CommandEncoder& encoder) {
        const auto commands=encoder.Finish();gpu::g_queue.Submit(1,&commands);gfx::after_submit();
    });
    worker::synchronize();
}
bool peek_scanout(uint16_t x,uint16_t y,uint32_t* value) {
    if (!value || !scanout.texture || x>=scanout.size.width || y>=scanout.size.height) return false;
    worker::synchronize();
    const auto rgba=gfx::read_texture_rgba8(scanout.texture,scanout.size,scanout.format);
    if (rgba.size()!=size_t(scanout.size.width)*scanout.size.height*4) return false;
    const auto* p=rgba.data()+(size_t(y)*scanout.size.width+x)*4;
    *value=(uint32_t(p[3])<<24)|(uint32_t(p[0])<<16)|(uint32_t(p[1])<<8)|p[2];
    return true;
}
void release() {
    worker::synchronize();scanout={};clear_pipelines={};pixels.clear();readback_buffer={};readback_capacity=0;
    display_textures.clear();pending_displays=0;
#ifdef _WIN32
    worker::enqueue_work([] {if (render_schedule) {AvRevertMmThreadCharacteristics(render_schedule);render_schedule=nullptr;}});
    worker::synchronize();
    if (main_schedule) {AvRevertMmThreadCharacteristics(main_schedule);main_schedule=nullptr;}
#endif
}
}
