// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <memory>
#include <vector>
namespace gxruntime::gxcore { struct EfbCopyCommand; }
namespace gcnllr::gpu_bridge {
void initialize();
bool settle_framebuffer();
struct CopiedImage {uint32_t width{},height{};std::vector<uint8_t> yuy2;};
struct EncodedImage;
using EncodedImageHandle=std::shared_ptr<const EncodedImage>;
struct DisplayCopyFilter {
    uint32_t low{},high{};
    bool clamp_top{},clamp_bottom{};
};
void record_display_copy(const gxruntime::gxcore::EfbCopyCommand& copy,const DisplayCopyFilter& filter);
std::vector<CopiedImage> take_display_copies();
// Immutable encoded YUY2 generations. Creating these submits GPU work without
// mapping it; consumers may scan out directly or explicitly obtain real bytes.
std::vector<EncodedImageHandle> retain_display_copies();
CopiedImage materialize_display_copy(const EncodedImageHandle&);
bool present_display_copy(const EncodedImageHandle&,uint32_t width,uint32_t height);
std::vector<uint8_t> read_efb(uint32_t& width,uint32_t& height);
std::vector<uint32_t> read_depth(uint32_t& width,uint32_t& height);
void release_depth();
void clear_efb(const gxruntime::gxcore::EfbCopyCommand& copy);
bool present(const uint8_t* yuy2,uint32_t width,uint32_t height,uint32_t stride);
bool peek_scanout(uint16_t x,uint16_t y,uint32_t* value);
void finish();
void release();
}
