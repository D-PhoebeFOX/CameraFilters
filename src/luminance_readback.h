// CameraFilters - CPU-side luminance extraction from a mapped back-buffer.
//
// The renderers copy the final frame to a staging/readback resource at a low
// rate, then call SubmitTexture(). It samples a 64x64 grid, converts the
// container encoding (PQ / scRGB / sRGB) to paper-white-relative linear and
// feeds histogram::SubmitLuma().
#pragma once

#include <stdint.h>

namespace cfx {
namespace luminance_readback {

enum class Format {
    RGBA8 = 0,
    BGRA8,
    R10G10B10A2,
    B10G10R10A2, // Vulkan A2R10G10B10: blue in the low bits
    RGBA16F,
};

void SubmitTexture(const void* data, uint32_t rowPitch, uint32_t width, uint32_t height, Format format,
                   bool pq, bool scrgb, bool srgb, float paperWhite, bool exposureInput = false);

} // namespace luminance_readback
} // namespace cfx
