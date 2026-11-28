#pragma once

#include <cstddef>
#include <cstdint>

namespace Artifact {

struct alignas(16) LocalFogConstants {
    std::uint32_t w, h, mode;
    float time;
    float worldToLightClip[16];
    float lightClipToTexture[4];
    std::uint32_t sampleCount;
    float cameraPosition[3];
    float volumeLow[3];
    float extinctionAtFullDensity;
    float volumeHigh[3];
    float windSpeed;
    float fogTint[3];
    float rayLimit;
    float beamTint[3];
    float tanHalfFov;
    float beamShape[4];
    float inverseViewProjection[16];
    float cameraDepthToClip[4];
    std::uint32_t useDeviceDepth;
    std::uint32_t premultiplied;
    std::uint32_t outputStraightRgba;
    std::uint32_t orthographic;
};

static_assert(sizeof(LocalFogConstants) == 288);
static_assert(offsetof(LocalFogConstants, worldToLightClip) == 16);
static_assert(offsetof(LocalFogConstants, inverseViewProjection) == 192);
static_assert(offsetof(LocalFogConstants, useDeviceDepth) == 272);

} // namespace Artifact
