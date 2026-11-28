#pragma once

#include <cstddef>
#include <cstdint>

namespace Artifact {

// Matches HeightFogDeviceDepthConstants in HeightFogDeviceDepthCS.hlsl.
// The matrix is column-major and inverts the actual raster view-projection.
struct alignas(16) HeightFogDeviceDepthConstants {
    float inverse[16];
    float camera[3], extinction;
    float fog[3], falloff;
    std::uint32_t w, h;
    float ground, clearDepth;
    float scale, bias;
    std::uint32_t premultiplied;
    float vToClipScale;
    float backgroundDistance = 0.f;
    float backgroundPadding[3]{};
};

static_assert(offsetof(HeightFogDeviceDepthConstants, camera) == 64);
static_assert(offsetof(HeightFogDeviceDepthConstants, fog) == 80);
static_assert(offsetof(HeightFogDeviceDepthConstants, w) == 96);
static_assert(offsetof(HeightFogDeviceDepthConstants, scale) == 112);
static_assert(offsetof(HeightFogDeviceDepthConstants, backgroundDistance) == 128);
static_assert(sizeof(HeightFogDeviceDepthConstants) == 144);

} // namespace Artifact
