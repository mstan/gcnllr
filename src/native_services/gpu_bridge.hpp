// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <vector>
namespace gxruntime::gxcore { struct EfbCopyCommand; }
namespace gcnllr::gpu_bridge {
void initialize();
std::vector<uint8_t> read_efb(uint32_t& width,uint32_t& height);
void clear_efb(const gxruntime::gxcore::EfbCopyCommand& copy);
bool present(const uint8_t* yuy2,uint32_t width,uint32_t height,uint32_t stride);
bool peek_scanout(uint16_t x,uint16_t y,uint32_t* value);
void finish();
void release();
}
