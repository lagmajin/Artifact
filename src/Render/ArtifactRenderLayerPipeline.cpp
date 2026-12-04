module;
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

#include <QDebug>

#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Buffer.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/TextureView.h>

#include "../../../ArtifactCore/include/Define/DllExportMacro.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

module Artifact.Render.Pipeline;

import Layer.Blend;
import Artifact.Layer.Abstract;
import Artifact.Effect.Abstract;
import Graphics.LayerBlendPipeline;
import Graphics.GPUcomputeContext;
import Graphics.Compute;

import Artifact.Render.Config;
import Memory.SharedPtr;
import Core.ArtifactArray;

namespace Artifact
{
 using namespace Diligent;
 using ArtifactCore::BlendMode;
 using ArtifactCore::GpuContext;
 using ArtifactCore::LayerBlendPipeline;

 namespace
 {
 static constexpr const char* kRevealShader = R"(
cbuffer RevealParams : register(b0) {
 float4 RowX; float4 RowY; float4 Settings; float4 Pattern;
};
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);
Texture2D<float2> g_RevealMap : register(t1);
uint revealHash(uint value) {
 value ^= value >> 16; value *= 0x7feb352du;
 value ^= value >> 15; value *= 0x846ca68bu;
 return value ^ (value >> 16);
}
[numthreads(8,8,1)]
void RevealCS(uint3 id : SV_DispatchThreadID) {
 uint width, height; g_OutputTexture.GetDimensions(width, height);
 if (id.x >= width || id.y >= height) return;
 float2 pixel = float2(id.xy) + 0.5;
 float2 uv = float2(dot(RowX.xy, pixel) + RowX.z, dot(RowY.xy, pixel) + RowY.z);
 float coverage = 0.0;
 // Settings: progress, softness, pattern, angle radians.
 if (all(uv >= 0.0) && all(uv <= 1.0) && Settings.x > 0.0) {
  float t;
  float support = 1.0;
  if (Settings.z >= 2.5) {
   uint mapWidth, mapHeight; g_RevealMap.GetDimensions(mapWidth, mapHeight);
   uint2 cell = min(uint2(uv * float2(mapWidth, mapHeight)), uint2(mapWidth - 1, mapHeight - 1));
   float2 map = g_RevealMap.Load(int3(cell, 0));
   t = saturate(map.x); support = saturate(map.y);
  } else if (Settings.z < 0.5) {
   float2 axis = float2(cos(Settings.w) * RowX.w, sin(Settings.w));
   float low = min(0.0, axis.x) + min(0.0, axis.y);
   t = saturate((dot(uv, axis) - low) / max(1e-6, abs(axis.x) + abs(axis.y)));
  } else if (Settings.z < 1.5) {
   float2 extent = max(Pattern.xy, 1.0 - Pattern.xy);
   float2 metric = float2(RowX.w, 1.0);
   t = saturate(length((uv - Pattern.xy) * metric) / max(1e-6, length(extent * metric)));
  } else {
   uint2 cell = min(uint2(floor(uv * 128.0)), uint2(127,127));
   t = float(revealHash(cell.x ^ revealHash(cell.y ^ uint(Pattern.z))) & 0x00ffffffu) / 16777215.0;
  }
  if (Pattern.w > 0.5) t = 1.0 - t;
  coverage = Settings.x >= 1.0 ? 1.0 :
     (Settings.y <= 0.0 ? (Settings.x >= t ? 1.0 : 0.0) :
      smoothstep(t - Settings.y * 0.5, t + Settings.y * 0.5, Settings.x));
  coverage *= support;
 }
 // Resident input is linear-premultiplied; scale all components together.
 float4 color = (g_InputTexture[id.xy]).bgra * coverage;
 // Export sprite PSO uses SRC_ALPHA, so its boundary explicitly requests
 // linear straight RGBA; viewport compositing keeps premultiplied BGRA.
if (RowY.w > 0.5) {
  color.rgb = color.a > 1e-6 ? color.rgb / color.a : float3(0,0,0);
  g_OutputTexture[id.xy] = color;
} else {
  g_OutputTexture[id.xy] = color.bgra;
}
}
)";

  // Post-composite for a per-effect mask. This mirrors what
  // ArtifactAbstractEffect::applyConfigured does on the CPU: the effect result
  // already sits in g_InputTexture and the unprocessed source is bound as
  // g_SourceTexture, and the two are blended by a coverage term the CPU path
  // accumulates in exactly this order:
  //
  //   coverage  = mix
  //   coverage  = 0 when an effect region is set and excludes the pixel
  //   coverage *= (primary inverted ? 1 - primaryAlpha : primaryAlpha) * opacity
  //   coverage *= product of each additional mask image's alpha
  //   result    = lerp(source, effect, coverage)
  //
  // The primary mask is bound separately from the additional mask product
  // because the inversion applies to the primary only. Folding them together on
  // the CPU would make an inverted primary also invert the additional masks,
  // which is not what the CPU path computes.
  inline constexpr const char* kEffectMaskCompositeShader = R"(
cbuffer EffectMaskParams : register(b0)
{
    float g_MaskOpacity;
    float g_MaskInverted;
    float g_Mix;
    float g_RegionEnabled;
    float g_HasAdditionalMask;
    float g_Pad0;
    float g_Pad1;
    float4 g_Region;      // x, y, width, height in surface pixels
};
Texture2D<float4> g_InputTexture : register(t0);
Texture2D<float4> g_SourceTexture : register(t1);
Texture2D<float4> g_MaskTexture : register(t2);
Texture2D<float4> g_AdditionalMaskTexture : register(t3);
RWTexture2D<float4> g_OutputTexture : register(u0);
[numthreads(8,8,1)]
void EffectMaskCompositeCS(uint3 id : SV_DispatchThreadID) {
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;

    float coverage = g_Mix;

    // The CPU path tests region.contains(QPointF(x + 0.5, y + 0.5)), which is
    // a half-open test: the right and bottom edges are excluded.
    if (g_RegionEnabled > 0.5) {
        const float2 pixel = float2(id.xy) + 0.5;
        const bool inside = pixel.x >= g_Region.x && pixel.y >= g_Region.y &&
                            pixel.x < g_Region.x + g_Region.z &&
                            pixel.y < g_Region.y + g_Region.w;
        if (!inside) coverage = 0.0;
    }

    uint maskWidth, maskHeight;
    g_MaskTexture.GetDimensions(maskWidth, maskHeight);
    if (maskWidth > 0 && maskHeight > 0 && coverage > 0.0) {
        // The mask is stretched over the surface rather than rejected when the
        // sizes differ, matching the CPU path: the normalized destination
        // coordinate picks the mask texel. A 1:1 mask reduces to the same texel
        // the direct lookup would have used, so the two paths agree there too.
        const float2 uv = (float2(id.xy) + 0.5) / float2(width, height);
        const float2 maskPixel = uv * float2(maskWidth, maskHeight);
        const uint2 maskCoord = min(uint2(maskPixel),
                                    uint2(maskWidth - 1, maskHeight - 1));
        float maskAlpha = g_MaskTexture.Load(int3(maskCoord, 0)).a;
        if (g_MaskInverted > 0.5) maskAlpha = 1.0 - maskAlpha;
        coverage *= saturate(maskAlpha * g_MaskOpacity);
    }

    // The additional masks arrive already multiplied together at the surface
    // resolution, so this is a 1:1 lookup. They are never inverted: the CPU
    // path only inverts the primary. The host still binds a texture into this
    // slot when there are none, so the flag rather than the binding decides
    // whether the term applies.
    if (g_HasAdditionalMask > 0.5 && coverage > 0.0) {
        const float additional =
            g_AdditionalMaskTexture.Load(int3(int2(id.xy), 0)).a;
        coverage *= saturate(additional);
    }

    const float4 effect = g_InputTexture[id.xy];
    const float4 source = g_SourceTexture[id.xy];
    g_OutputTexture[id.xy] = lerp(source, effect, coverage);
}
)";

  inline constexpr const char* kScreenSpaceGlobalIlluminationShader = R"(
cbuffer SSGIParams : register(b0)
{
    uint g_InputWidth;
    uint g_InputHeight;
    uint g_OutputWidth;
    uint g_OutputHeight;
    uint g_RaySteps;
    float g_Intensity;
    float g_DepthThickness;
    float g_RadiusPixels;
};

Texture2D<float> g_Depth : register(t0);
Texture2D<float4> g_Normal : register(t1);
Texture2D<float4> g_Albedo : register(t2);
RWTexture2D<float4> g_Output : register(u0);

static const float2 kDirections[8] = {
    float2(1.0, 0.0), float2(0.7071, 0.7071),
    float2(0.0, 1.0), float2(-0.7071, 0.7071),
    float2(-1.0, 0.0), float2(-0.7071, -0.7071),
    float2(0.0, -1.0), float2(0.7071, -0.7071)
};

[numthreads(8, 8, 1)]
void ScreenSpaceGICS(uint3 dispatchId : SV_DispatchThreadID)
{
    if (dispatchId.x >= g_OutputWidth || dispatchId.y >= g_OutputHeight) return;

    const float2 outputUV = (float2(dispatchId.xy) + 0.5) /
                            float2(g_OutputWidth, g_OutputHeight);
    const int2 centerPixel = clamp(
        int2(outputUV * float2(g_InputWidth, g_InputHeight)),
        int2(0, 0), int2(g_InputWidth - 1, g_InputHeight - 1));
    const float centerDepth = g_Depth.Load(int3(centerPixel, 0));
    if (centerDepth >= 0.999999) {
        g_Output[dispatchId.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    const float3 centerNormal = normalize(
        g_Normal.Load(int3(centerPixel, 0)).xyz * 2.0 - 1.0);
    float occlusion = 0.0;
    float totalWeight = 0.0;
    const uint stepCount = clamp(g_RaySteps, 1u, 24u);

    [unroll]
    for (uint directionIndex = 0; directionIndex < 8; ++directionIndex) {
        const float2 direction = kDirections[directionIndex];
        [loop]
        for (uint stepIndex = 1; stepIndex <= 24; ++stepIndex) {
            if (stepIndex > stepCount) break;
            const float distanceWeight = 1.0 -
                (float(stepIndex - 1) / max(1.0, float(stepCount)));
            const float radius = g_RadiusPixels *
                (float(stepIndex) / float(stepCount));
            const int2 samplePixel = clamp(
                centerPixel + int2(round(direction * radius)),
                int2(0, 0), int2(g_InputWidth - 1, g_InputHeight - 1));
            const float sampleDepth = g_Depth.Load(int3(samplePixel, 0));
            if (sampleDepth >= 0.999999) continue;

            // D3D depth increases away from the camera. Only a sample that
            // is meaningfully closer than the shaded point can occlude it.
            const float occluder = saturate(
                (centerDepth - sampleDepth - g_DepthThickness) /
                max(g_DepthThickness * 4.0, 0.000001));
            if (occluder <= 0.0) continue;

            const float3 sampleNormal = normalize(
                g_Normal.Load(int3(samplePixel, 0)).xyz * 2.0 - 1.0);
            const float normalWeight = saturate(dot(centerNormal, sampleNormal));
            const float weight = normalWeight * distanceWeight;
            occlusion += occluder * weight;
            totalWeight += weight;
        }
    }

    const float ao = 1.0 - saturate(
        (totalWeight > 0.0 ? occlusion / totalWeight : 0.0) * g_Intensity);
    g_Output[dispatchId.xy] = float4(ao, ao, ao, 1.0);
}
)";

  inline constexpr const char* kScreenSpaceAOCompositeShader = R"(
Texture2D<float4> g_SourceColor : register(t0);
Texture2D<float4> g_AOMask : register(t1);
RWTexture2D<float4> g_DestinationColor : register(u0);

[numthreads(8, 8, 1)]
void ScreenSpaceAOCompositeCS(uint3 dispatchId : SV_DispatchThreadID)
{
    uint width, height;
    g_DestinationColor.GetDimensions(width, height);
    if (dispatchId.x >= width || dispatchId.y >= height) return;
    uint aoWidth, aoHeight;
    g_AOMask.GetDimensions(aoWidth, aoHeight);
    const uint2 aoPixel = min(dispatchId.xy * uint2(aoWidth, aoHeight) /
                              uint2(width, height),
                              uint2(aoWidth - 1, aoHeight - 1));
    const float4 source = g_SourceColor.Load(int3(dispatchId.xy, 0));
    const float ao = saturate(g_AOMask.Load(int3(aoPixel, 0)).r);
    g_DestinationColor[dispatchId.xy] = float4(source.rgb * ao, source.a);
}
)";

  inline constexpr const char* kFastApproximateAntiAliasingShader = R"(
Texture2D<float4> g_SourceColor : register(t0);
RWTexture2D<float4> g_DestinationColor : register(u0);

float luma(float3 rgb) { return dot(rgb, float3(0.299, 0.587, 0.114)); }

[numthreads(8, 8, 1)]
void FastApproximateAntiAliasingCS(uint3 dispatchId : SV_DispatchThreadID)
{
    uint width, height;
    g_DestinationColor.GetDimensions(width, height);
    if (dispatchId.x >= width || dispatchId.y >= height) return;

    const int2 p = int2(dispatchId.xy);
    const int2 maxP = int2(width - 1, height - 1);
    const float4 center = g_SourceColor.Load(int3(p, 0)).bgra;
    const float3 north = g_SourceColor.Load(int3(clamp(p + int2(0, -1), int2(0, 0), maxP), 0)).bgra.rgb;
    const float3 south = g_SourceColor.Load(int3(clamp(p + int2(0,  1), int2(0, 0), maxP), 0)).bgra.rgb;
    const float3 west  = g_SourceColor.Load(int3(clamp(p + int2(-1, 0), int2(0, 0), maxP), 0)).bgra.rgb;
    const float3 east  = g_SourceColor.Load(int3(clamp(p + int2( 1, 0), int2(0, 0), maxP), 0)).bgra.rgb;
    const float centerLuma = luma(center.rgb);
    const float minLuma = min(centerLuma, min(min(luma(north), luma(south)), min(luma(west), luma(east))));
    const float maxLuma = max(centerLuma, max(max(luma(north), luma(south)), max(luma(west), luma(east))));
    const float contrast = maxLuma - minLuma;
    // Preserve flat color and text/UI-like areas; only soften true high-contrast
    // raster edges. The cross filter is intentionally bounded to avoid blur.
    const float edge = saturate((contrast - 0.0312) / max(maxLuma * 0.125, 0.001));
    const float3 filtered = (north + south + west + east + center.rgb * 2.0) / 6.0;
    g_DestinationColor[dispatchId.xy] = float4(lerp(center.rgb, filtered, edge * 0.55), center.a).bgra;
}
)";

  inline constexpr const char* kGaussianBlurShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer GaussianBlurParams : register(b0)
{
    float g_Sigma;
    uint g_Horizontal;
    float2 g_Pad;
    // CPU-normalized kernel weights, packed as float4 to match cbuffer array
    // register spacing. Offset -64..64 maps to element 0..128.
    float4 g_Weights[33];
};

[numthreads(8, 8, 1)]
void GaussianBlurCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float sigma = max(0.1, g_Sigma);
    const int radius = min(64, (int)ceil(sigma * 3.0));
    float4 sum = 0.0;
    [loop] for (int i = -radius; i <= radius; ++i) {
        int2 p = int2(id.xy);
        if (g_Horizontal != 0) p.x = clamp(p.x + i, 0, int(width) - 1);
        else p.y = clamp(p.y + i, 0, int(height) - 1);
        const uint weightIndex = uint(i + 64);
        const float weight = g_Weights[weightIndex / 4][weightIndex % 4];
        // layerFloat is the internal linear-premultiplied surface. Filter
        // all channels together; multiplying RGB by alpha again would darken
        // transparent edges.
        const float4 sample = g_InputTexture.Load(int3(p, 0));
        sum += sample * weight;
    }
    g_OutputTexture[id.xy] = sum;
}
)";

  inline constexpr const char* kVignetteShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer VignetteParams : register(b0)
{
    float g_Amount;
    float g_Radius;
    float g_Feather;
    float g_CenterX;
    float g_CenterY;
    float3 g_Pad;
};

[numthreads(8, 8, 1)]
void VignetteCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float cx = g_CenterX * width;
    const float cy = g_CenterY * height;
    const float maxX = max(cx, width - cx);
    const float maxY = max(cy, height - cy);
    const float maxDistance = sqrt(maxX * maxX + maxY * maxY) *
                              max(g_Radius, 0.0001);
    const float distance = length(float2(id.x - cx, id.y - cy));
    const float feather = clamp(g_Feather, 0.01, 2.0);
    const float edge = saturate((distance - maxDistance * feather) /
                                (maxDistance * (1.0 - feather) + 0.001));
    const float factor = 1.0 - edge * saturate(g_Amount);
    const float4 color = g_InputTexture.Load(int3(id.xy, 0));
    g_OutputTexture[id.xy] = float4(color.rgb * factor, color.a);
}
)";

  inline constexpr const char* kSharpenShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer SharpenParams : register(b0)
{
    float g_Amount;
    float g_Sigma;
    float g_Threshold;
    float g_Pad;
};

float4 sampleClamped(int2 p, uint width, uint height)
{
    return g_InputTexture.Load(int3(clamp(p, int2(0, 0),
        int2(width - 1, height - 1)), 0));
}

[numthreads(8, 8, 1)]
void SharpenCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float sigma = max(g_Sigma, 0.1);
    const int radius = max(1, (int)ceil(sigma * 3.0));
    float4 blurred = float4(0.0, 0.0, 0.0, 0.0);
    float weightSum = 0.0;
    [loop] for (int y = -radius; y <= radius; ++y) {
        [loop] for (int x = -radius; x <= radius; ++x) {
            const float distanceSquared = float(x * x + y * y);
            const float weight = exp(-0.5 * distanceSquared / (sigma * sigma));
            blurred += sampleClamped(int2(id.xy) + int2(x, y), width, height) * weight;
            weightSum += weight;
        }
    }
    const float4 source = g_InputTexture.Load(int3(id.xy, 0));
    blurred /= max(weightSum, 0.0001);
    float4 result = source + (source - blurred) * g_Amount;
    if (g_Threshold > 0.0) {
        const float3 difference = abs(source.rgb - blurred.rgb) * g_Amount;
        const float enabled = step(g_Threshold,
            max(difference.r, max(difference.g, difference.b)));
        result.rgb = lerp(source.rgb, result.rgb, enabled);
    }
    g_OutputTexture[id.xy] = float4(max(result.rgb, 0.0), source.a);
}
)";

  inline constexpr const char* kStripesShader = R"(
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer StripesParams : register(b0)
{
    float g_Frequency;
    float g_Angle;
    float g_Thickness;
    float g_Offset;
};

[numthreads(8, 8, 1)]
void StripesCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float radians = g_Angle * 3.14159265359 / 180.0;
    const float projection = (float(id.x) * cos(radians) + float(id.y) * sin(radians)) *
        max(g_Frequency, 0.5) / max(float(width), float(height)) + g_Offset;
    const float stripe = abs(projection - trunc(projection)) < saturate(g_Thickness) ? 1.0 : 0.0;
    g_OutputTexture[id.xy] = float4(stripe, stripe, stripe, 1.0);
}
)";

  inline constexpr const char* kHexGridShader = R"(
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer HexGridParams : register(b0)
{
    float g_CellSize;
    float g_LineWidth;
    float g_Angle;
    float g_Pad;
};

[numthreads(8, 8, 1)]
void HexGridCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float cell = max(g_CellSize, 4.0);
    const float line = max(g_LineWidth, 0.5);
    const float radians = g_Angle * 0.0174532925;
    const float rotatedX = float(id.x) * cos(radians) - float(id.y) * sin(radians);
    const float rotatedY = float(id.x) * sin(radians) + float(id.y) * cos(radians);
    const float hexHeight = cell * 0.8660254;
    const float q = rotatedX / cell;
    const float r = rotatedY / hexHeight;
    const float qFraction = q - floor(q);
    const float rFraction = r - floor(r);
    const int row = int(floor(r));
    const float2 delta = (row & 1) == 0
        ? float2((qFraction - 0.5) * cell, (rFraction - 0.5) * hexHeight)
        : float2(qFraction * cell, (rFraction - 0.5) * hexHeight);
    const float distance = max(abs(delta.x) / cell, abs(delta.y) / hexHeight) * 2.0;
    const float value = distance > 1.0 - line / cell ? 0.0 : 1.0;
    g_OutputTexture[id.xy] = float4(value, value, value, 1.0);
}
)";

  inline constexpr const char* kVoronoiShader = R"(
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer VoronoiParams : register(b0)
{
    float g_Scale;
    float g_Jitter;
    float g_Mode;
    float g_Seed;
};

float voronoiHash(float p)
{
    p *= 0.1031;
    p = fmod(p * 289.0, 289.0);
    p = (p * 34.0 + 1.0) * p;
    return fmod(p, 289.0) / 289.0;
}

float voronoiHash2(float x, float y)
{
    return voronoiHash(x + voronoiHash(y) * 57.0);
}

[numthreads(8, 8, 1)]
void VoronoiCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float scale = max(g_Scale, 1.0);
    const float jitter = clamp(g_Jitter, 0.0, 2.0);
    const float seedOffset = g_Seed * 123.456;
    const float fx = float(id.x) / scale;
    const float fy = float(id.y) / scale;
    const int cx = int(floor(fx));
    const int cy = int(floor(fy));
    float best = 1e12;
    float second = 1e12;
    float cellValue = 0.0;
    [loop] for (int dy = -1; dy <= 1; ++dy) {
        [loop] for (int dx = -1; dx <= 1; ++dx) {
            const int gx = cx + dx;
            const int gy = cy + dy;
            const float rn = voronoiHash2(float(gx) + seedOffset, float(gy) - seedOffset);
            const float px = float(gx) + (rn - 0.5) * jitter;
            const float py = float(gy) +
                (voronoiHash2(float(gy) + seedOffset, float(gx) + seedOffset) - 0.5) * jitter;
            const float ddx = fx - px;
            const float ddy = fy - py;
            const float d2 = ddx * ddx + ddy * ddy;
            if (d2 < best) {
                second = best;
                best = d2;
                cellValue = voronoiHash2(float(gx) * 3.7 + seedOffset, float(gy) * 7.3 - seedOffset);
            } else if (d2 < second) {
                second = d2;
            }
        }
    }
    const int mode = int(g_Mode + 0.5);
    float v;
    if (mode == 1) v = sqrt(second) - sqrt(best);
    else if (mode == 2) v = sqrt(second);
    else if (mode == 3) v = cellValue;
    else v = sqrt(best);
    v = saturate(v);
    g_OutputTexture[id.xy] = float4(v, v, v, 1.0);
}
)";

  inline constexpr const char* kBricksShader = R"(
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer BricksParams : register(b0)
{
    float g_BrickWidth;
    float g_BrickHeight;
    float g_MortarWidth;
    float g_Offset;
};

[numthreads(8, 8, 1)]
void BricksCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float w = max(g_BrickWidth, 8.0);
    const float h = max(g_BrickHeight, 4.0);
    const float mw = max(g_MortarWidth, 0.0);
    const float off = saturate(g_Offset);
    const int row = int(floor(float(id.y) / h));
    const float rowOff = (row & 1) == 1 ? off * w : 0.0;
    const float bx = fmod(float(id.x) - rowOff + w * 1000.0, w);
    const float by = fmod(float(id.y), h);
    const bool inMortar = bx < mw || bx > w - mw || by < mw || by > h - mw;
    const float v = inMortar ? 0.0 : 1.0;
    g_OutputTexture[id.xy] = float4(v, v, v, 1.0);
}
)";

  inline constexpr const char* kKaleidoscopeShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer KaleidoscopeParams : register(b0)
{
    float g_Segments;
    float g_CenterX;
    float g_CenterY;
    float g_Rotation;
    float g_Zoom;
    float g_Feather;
    float g_Mirror;
    float g_Pad;
};

static const float kKaleidoPI = 3.14159265;

float4 kaleidoSampleBilinear(uint2 size, float2 uv)
{
    float2 f = uv * float2(size);
    int2 p0 = int2(floor(f));
    int2 p1 = p0 + int2(1, 1);
    p0 = clamp(p0, int2(0, 0), int2(size - 1));
    p1 = clamp(p1, int2(0, 0), int2(size - 1));
    float2 t = frac(f);
    float4 c00 = g_InputTexture[p0];
    float4 c10 = g_InputTexture[int2(p1.x, p0.y)];
    float4 c01 = g_InputTexture[int2(p0.x, p1.y)];
    float4 c11 = g_InputTexture[p1];
    return lerp(lerp(c00, c10, t.x), lerp(c01, c11, t.x), t.y);
}

[numthreads(8, 8, 1)]
void KaleidoscopeCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float segments = max(2.0, g_Segments);
    const float cx = g_CenterX * width;
    const float cy = g_CenterY * height;
    const float dx = float(id.x) - cx;
    const float dy = float(id.y) - cy;
    const float r = length(float2(dx, dy));
    const float theta = atan2(dy, dx);
    const float segAngle = 2.0 * kKaleidoPI / segments;
    float folded = fmod(theta, segAngle);
    if (folded < 0.0) folded += segAngle;
    const int seg = int(floor(theta / segAngle));
    float srcAngle;
    if (g_Mirror > 0.5) {
        folded = segAngle * 0.5 - abs(folded - segAngle * 0.5);
        srcAngle = folded;
    } else {
        srcAngle = folded + segAngle * seg;
    }
    srcAngle += g_Rotation * (kKaleidoPI / 180.0);
    const float srcR = r / max(g_Zoom, 0.01);
    const float sx = cx + srcR * cos(srcAngle);
    const float sy = cy + srcR * sin(srcAngle);
    const float2 uv = float2(sx / width, sy / height);
    float4 color = kaleidoSampleBilinear(uint2(width, height), uv);
    if (g_Feather > 0.001) {
        const float maxR = length(float2(max(cx, width - cx), max(cy, height - cy)));
        const float fade = 1.0 - saturate((r - maxR * (1.0 - g_Feather)) / max(maxR * g_Feather, 0.001));
        const float4 orig = g_InputTexture[id.xy];
        color = lerp(orig, color, fade);
    }
    g_OutputTexture[id.xy] = color;
}
)";

  // Standard prelude prepended to every generic-resident shader body.
  // Bodies declare their own g_InputTexture/g_OutputTexture views; the
  // renderer only guarantees ResidentGenericParams at b0 plus the views it
  // binds for the record's resource kind.
  inline constexpr const char* kResidentGenericPrelude = R"(
cbuffer ResidentGenericParams : register(b0)
{
    float g_P0;
    float g_P1;
    float g_P2;
    float g_P3;
    float g_P4;
    float g_P5;
    float g_P6;
    float g_P7;
    float g_P8;
    float g_P9;
    float g_P10;
    float g_P11;
    float g_P12;
    float g_P13;
    float g_P14;
    float g_P15;
    float g_Width;
    float g_Height;
    float g_Time;
    float g_Frame;
    // 1.0 when g_HistoryTexture holds a real neighbouring frame, 0.0 when the
    // caller had none (cold start, seek, or an invalidated history).  A
    // temporal shader must check this and degrade rather than blend against
    // an unrelated frame.  Non-temporal shaders simply ignore it.
    float g_HistoryValid;
};
)";

  inline constexpr const char* kChromaticAberrationShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);
cbuffer ChromaticAberrationParams : register(b0)
{
    float g_RedShift;
    float g_BlueShift;
    float g_CenterX;
    float g_CenterY;
};

float4 sampleClamped(int2 p, uint width, uint height)
{
    return g_InputTexture.Load(int3(clamp(p, int2(0, 0),
        int2(width - 1, height - 1)), 0)).bgra;
}

[numthreads(8, 8, 1)]
void ChromaticAberrationCS(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    g_OutputTexture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float2 position = float2(id.xy);
    const float2 center = float2(g_CenterX * width, g_CenterY * height);
    const float2 delta = position - center;
    const float distance = length(delta);
    const float2 direction = distance > 0.0 ? delta / distance : float2(0.0, 0.0);
    const float normalizedDistance = distance / max(max(width, height) * 0.7, 1.0);
    const float4 red = sampleClamped(
        int2(position + direction * normalizedDistance * g_RedShift + 0.5),
        width, height);
    const float4 blue = sampleClamped(
        int2(position - direction * normalizedDistance * g_BlueShift + 0.5),
        width, height);
    float4 output = g_InputTexture.Load(int3(id.xy, 0)).bgra;
    output.r = red.r;
    output.b = blue.b;
    g_OutputTexture[id.xy] = output.bgra;
}
)";

  inline constexpr const char* kLensDistortionShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);

cbuffer LensDistortionParams : register(b0)
{
    float g_Distortion;
    float g_RadialQuadratic;
    float g_Cx;
    float g_Cy;
    float g_Zoom;
    float g_Invert;
    float g_TangentialX;
    float g_TangentialY;
    float g_TransparentEdges;
    float3 g_Pad;
};

float4 sampleLinear(float2 position, uint width, uint height)
{
    position = clamp(position, float2(0.0, 0.0),
                     float2(width - 1, height - 1));
    const int2 lower = int2(floor(position));
    const float2 fraction = frac(position);
    const int2 upperX = min(lower + int2(1, 0), int2(width - 1, height - 1));
    const int2 upperY = min(lower + int2(0, 1), int2(width - 1, height - 1));
    const int2 upperXY = min(lower + int2(1, 1), int2(width - 1, height - 1));
    const float4 a = g_InputTexture[uint2(lower)];
    const float4 b = g_InputTexture[uint2(upperX)];
    const float4 c = g_InputTexture[uint2(upperY)];
    const float4 d = g_InputTexture[uint2(upperXY)];
    return lerp(lerp(a, b, fraction.x), lerp(c, d, fraction.x), fraction.y);
}

[numthreads(8, 8, 1)]
void LensDistortionCS(uint3 dispatchId : SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_OutputTexture.GetDimensions(width, height);
    if (dispatchId.x >= width || dispatchId.y >= height) return;

    const float2 center = float2(g_Cx * width, g_Cy * height);
    const float2 delta = float2(dispatchId.xy) - center;
    const float maxRadius = max(0.5 * min(width, height), 1.0);
    const float nx = delta.x / maxRadius;
    const float ny = delta.y / maxRadius;
    const float r2 = nx * nx + ny * ny;
    const float sign = g_Invert > 0.5 ? -1.0 : 1.0;
    const float k = sign * g_Distortion / 100.0;
    const float k2 = sign * g_RadialQuadratic / 100.0;
    const float radial = (1.0 + k * r2 + k2 * r2 * r2) /
                         max(g_Zoom, 0.001);
    const float2 source = center + maxRadius * float2(
        nx * radial + 2.0 * g_TangentialX * nx * ny +
            g_TangentialY * (r2 + 2.0 * nx * nx),
        ny * radial + g_TangentialX * (r2 + 2.0 * ny * ny) +
            2.0 * g_TangentialY * nx * ny);

    if (g_TransparentEdges > 0.5 &&
        (source.x < 0.0 || source.y < 0.0 ||
         source.x > float(width - 1) || source.y > float(height - 1))) {
        g_OutputTexture[dispatchId.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    // The resident surface is linear-premultiplied RGBA. Bilinear sampling
    // therefore interpolates coverage and color together without a hidden
    // straight-alpha conversion.
    g_OutputTexture[dispatchId.xy] = sampleLinear(source, width, height);
}
)";

  inline constexpr const char* kChromaKeyShader = R"(
Texture2D<float4> g_InputTexture : register(t0);
RWTexture2D<float4> g_OutputTexture : register(u0);

cbuffer ChromaKeyParams : register(b0)
{
    float g_KeyR;
    float g_KeyG;
    float g_KeyB;
    float g_HueTolerance;
    float g_EdgeSoftness;
    float g_ClipBlack;
    float g_ClipWhite;
    float g_DespillStrength;
    float g_DespillMode;
    float g_ViewMode;
    float g_Choke;
    float g_MatteBlur;
    float g_DetailRecovery;
    float g_LightWrapIntensity;
    float g_LightWrapWidth;
    float g_Pad;
};

float3 rgbToYCbCr(float3 color)
{
    const float y = dot(color, float3(0.299, 0.587, 0.114));
    return float3(y, (color.b - y) * 0.564, (color.r - y) * 0.713);
}

float baseAlpha(float3 color)
{
    const float3 pixel = rgbToYCbCr(max(color, 0.0));
    const float3 key = rgbToYCbCr(max(float3(g_KeyR, g_KeyG, g_KeyB), 0.0));
    const float chroma = length(pixel.yz - key.yz);
    const float luma = abs(pixel.x - key.x);
    const float distance = sqrt(chroma * chroma +
                                (luma * 0.35) * (luma * 0.35));
    const float softness = max(g_EdgeSoftness, 1.0e-4);
    const float t = saturate((distance - g_HueTolerance) / softness);
    const float smooth = t * t * (3.0 - 2.0 * t);
    const float range = max(g_ClipWhite - g_ClipBlack, 1.0e-4);
    float clipped = saturate((smooth - g_ClipBlack) / range);
    if (g_DetailRecovery > 1.0e-4 && clipped > 0.0 && clipped < 1.0) {
        clipped = saturate(clipped + (smooth - clipped) * g_DetailRecovery);
    }
    return clipped;
}

float3 despillColor(float3 color, float alpha)
{
    const int mode = (int)(g_DespillMode + 0.5);
    if (mode <= 0 || g_DespillStrength <= 0.0 || alpha >= 0.999)
        return max(color, 0.0);
    const float spill = (1.0 - alpha) * saturate(g_DespillStrength);
    if (mode == 1) {
        if (g_KeyG >= g_KeyR && g_KeyG >= g_KeyB)
            color.g -= max(0.0, color.g - max(color.r, color.b)) * spill;
        else if (g_KeyR >= g_KeyG && g_KeyR >= g_KeyB)
            color.r -= max(0.0, color.r - max(color.g, color.b)) * spill;
        else
            color.b -= max(0.0, color.b - max(color.r, color.b)) * spill;
        return max(color, 0.0);
    } else if (mode == 2) {
        const float luma = dot(max(color, 0.0), float3(0.299, 0.587, 0.114));
        return max(lerp(color, float3(luma, luma, luma), spill), 0.0);
    } else if (mode == 3) {
        if (g_KeyG >= g_KeyR && g_KeyG >= g_KeyB) {
            const float target = (color.r + color.b) * 0.5;
            if (color.g > target) color.g = max(target, color.g - (color.g - target) * spill);
        } else if (g_KeyR >= g_KeyG && g_KeyR >= g_KeyB) {
            const float target = (color.g + color.b) * 0.5;
            if (color.r > target) color.r = max(target, color.r - (color.r - target) * spill);
        } else {
            const float target = (color.r + color.g) * 0.5;
            if (color.b > target) color.b = max(target, color.b - (color.b - target) * spill);
        }
        return max(color, 0.0);
    }
    return max(color, 0.0);
}

[numthreads(8, 8, 1)]
void ChromaKeyCS(uint3 dispatchId : SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_OutputTexture.GetDimensions(width, height);
    if (dispatchId.x >= width || dispatchId.y >= height) return;

    const float4 stored = g_InputTexture.Load(int3(dispatchId.xy, 0)).bgra;
    const float sourceAlpha = saturate(stored.a);
    const float3 straight = sourceAlpha > 1.0e-6
        ? stored.rgb / sourceAlpha
        : float3(0.0, 0.0, 0.0);
    const float alpha = baseAlpha(straight);
    const float3 color = despillColor(straight, alpha);
    const int viewMode = (int)(g_ViewMode + 0.5);
    if (viewMode == 1) {
        g_OutputTexture[dispatchId.xy] = float4(alpha, alpha, alpha, 1.0).bgra;
        return;
    }
    if (viewMode == 2) {
        g_OutputTexture[dispatchId.xy] = float4(color, 1.0).bgra;
        return;
    }
    if (viewMode == 3) {
        g_OutputTexture[dispatchId.xy] = (float4(
            1.0 - alpha, alpha,
            0.15 * (1.0 - abs(alpha * 2.0 - 1.0)), 1.0)).bgra;
        return;
    }
    const float matte = saturate(alpha * sourceAlpha);
    // Keying/despill use logical straight RGB; the resident surface remains
    // linear-premultiplied BGRA at the effect boundary.
    g_OutputTexture[dispatchId.xy] = float4(color * matte, matte).bgra;
}
)";

  struct GaussianBlurParams
  {
   float sigma = 0.0f;
   Uint32 horizontal = 0;
   float pad[2] = {};
   float weights[33 * 4] = {};
  };
  static_assert(sizeof(GaussianBlurParams) == 16 + 33 * 16);

  struct VignetteParams
  {
   float amount = 0.0f;
   float radius = 0.0f;
   float feather = 0.0f;
   float centerX = 0.5f;
   float centerY = 0.5f;
   float pad[3] = {};
  };

  struct SharpenParams
  {
   float amount = 1.0f;
   float sigma = 1.0f;
   float threshold = 0.0f;
   float pad = 0.0f;
  };

  struct StripesParams
  {
   float frequency = 10.0f;
   float angle = 0.0f;
   float thickness = 0.5f;
   float offset = 0.0f;
  };

  struct HexGridParams
  {
   float cellSize = 32.0f;
   float lineWidth = 2.0f;
   float angle = 0.0f;
   float pad = 0.0f;
  };

  struct VoronoiParams
  {
   float scale = 20.0f;
   float jitter = 1.0f;
   float mode = 0.0f;
   float seed = 0.0f;
  };

  struct BricksParams
  {
   float brickWidth = 64.0f;
   float brickHeight = 32.0f;
   float mortarWidth = 3.0f;
   float offset = 0.5f;
  };

  struct KaleidoscopeParams
  {
   float segments = 6.0f;
   float centerX = 0.5f;
   float centerY = 0.5f;
   float rotation = 0.0f;
   float zoom = 1.0f;
   float feather = 0.0f;
   float mirror = 1.0f;
   float pad = 0.0f;
  };

  // Mirrors kResidentGenericPrelude: 16 effect parameters followed by the
  // standard width/height/time/frame uniforms plus the history-valid flag.
  // Sixteen effect parameters plus frame metadata; HLSL rounds b0 to 96 bytes.
  struct alignas(16) ResidentGenericParams
  {
   float p[16] = {};
   float width = 0.0f;
   float height = 0.0f;
   float time = 0.0f;
   float frame = 0.0f;
   float historyValid = 0.0f;
  };

  struct GenericResidentEntry
  {
   std::unique_ptr<ArtifactCore::ComputeExecutor> executor;
   RefCntAutoPtr<IBuffer> params;
   std::string source;
   std::string fullSource;
   std::string entryPoint = "main";
   GpuGenericResourceKind resource = GpuGenericResourceKind::Filter;
   bool usesLookupTable = false;
   RefCntAutoPtr<ITexture> lookupTexture;
   ArtifactCore::SharedPtr<const GpuEffectLookupTable> lookupSnapshot;
  };

  struct ChromaticAberrationParams
  {
   float redShift = 0.0f;
   float blueShift = 0.0f;
   float centerX = 0.5f;
   float centerY = 0.5f;
  };

  struct LensDistortionParams
  {
   float distortion = 0.0f;
   float radialQuadratic = 0.0f;
   float centerX = 0.5f;
   float centerY = 0.5f;
   float zoom = 1.0f;
   float invert = 0.0f;
   float tangentialX = 0.0f;
   float tangentialY = 0.0f;
   float transparentEdges = 0.0f;
   float pad[3] = {};
  };

  struct ChromaKeyParams
  {
   float keyR = 0.0f;
   float keyG = 1.0f;
   float keyB = 0.0f;
   float hueTolerance = 0.28f;
   float edgeSoftness = 0.12f;
   float clipBlack = 0.0f;
   float clipWhite = 1.0f;
   float despillStrength = 0.7f;
   float despillMode = 1.0f;
   float viewMode = 0.0f;
   float choke = 0.0f;
   float matteBlur = 0.0f;
   float detailRecovery = 0.0f;
   float lightWrapIntensity = 0.0f;
   float lightWrapWidth = 4.0f;
   float pad = 0.0f;
  };

  inline constexpr const char* kScreenSpaceGlobalIlluminationResolveShader = R"(
cbuffer SSGIResolveParams : register(b0)
{
    uint g_InputWidth;
    uint g_InputHeight;
    uint g_OutputWidth;
    uint g_OutputHeight;
    uint g_HistoryValid;
    uint g_TemporalEnabled;
    uint g_DenoiseEnabled;
    float g_HistoryWeight;
    float g_DepthSigma;
    float g_NormalSigma;
    float g_VelocityScale;
    float _padding0;
};

Texture2D<float4> g_RawGI : register(t0);
Texture2D<float4> g_HistoryGI : register(t1);
Texture2D<float> g_ResolveDepth : register(t2);
Texture2D<float4> g_ResolveNormal : register(t3);
Texture2D<float4> g_ResolveVelocity : register(t4);
RWTexture2D<float4> g_ResolvedGI : register(u0);

[numthreads(8, 8, 1)]
void ScreenSpaceGIResolveCS(uint3 dispatchId : SV_DispatchThreadID)
{
    if (dispatchId.x >= g_OutputWidth || dispatchId.y >= g_OutputHeight) return;

    const float2 outputSize = float2(g_OutputWidth, g_OutputHeight);
    const float2 inputSize = float2(g_InputWidth, g_InputHeight);
    const float2 uv = (float2(dispatchId.xy) + 0.5) / outputSize;
    const int2 fullPixel = clamp(int2(uv * inputSize), int2(0, 0),
                                 int2(g_InputWidth - 1, g_InputHeight - 1));
    const float centerDepth = g_ResolveDepth.Load(int3(fullPixel, 0));
    const float3 centerNormal = normalize(
        g_ResolveNormal.Load(int3(fullPixel, 0)).xyz * 2.0 - 1.0);

    float3 filtered = float3(0.0, 0.0, 0.0);
    float totalWeight = 0.0;
    const int filterRadius = g_DenoiseEnabled != 0 ? 1 : 0;
    [loop]
    for (int y = -1; y <= 1; ++y) {
        [loop]
        for (int x = -1; x <= 1; ++x) {
            if (abs(x) > filterRadius || abs(y) > filterRadius) continue;
            const int2 sampleOutput = clamp(
                int2(dispatchId.xy) + int2(x, y), int2(0, 0),
                int2(g_OutputWidth - 1, g_OutputHeight - 1));
            const float2 sampleUV =
                (float2(sampleOutput) + 0.5) / outputSize;
            const int2 sampleFull = clamp(int2(sampleUV * inputSize),
                int2(0, 0), int2(g_InputWidth - 1, g_InputHeight - 1));
            const float sampleDepth =
                g_ResolveDepth.Load(int3(sampleFull, 0));
            const float3 sampleNormal = normalize(
                g_ResolveNormal.Load(int3(sampleFull, 0)).xyz * 2.0 - 1.0);
            const float depthWeight = exp(-abs(sampleDepth - centerDepth) /
                                          max(g_DepthSigma, 0.000001));
            const float normalWeight = pow(
                saturate(dot(centerNormal, sampleNormal)), g_NormalSigma);
            const float spatialWeight = (x == 0 && y == 0) ? 1.0 : 0.75;
            const float weight = depthWeight * normalWeight * spatialWeight;
            filtered += g_RawGI.Load(int3(sampleOutput, 0)).rgb * weight;
            totalWeight += weight;
        }
    }
    filtered = totalWeight > 0.0
        ? filtered / totalWeight
        : g_RawGI.Load(int3(dispatchId.xy, 0)).rgb;

    if (g_TemporalEnabled != 0 && g_HistoryValid != 0) {
        const float2 velocity =
            (g_ResolveVelocity.Load(int3(fullPixel, 0)).xy * 2.0 - 1.0) *
            g_VelocityScale;
        const int2 historyPixel = clamp(
            int2(round(float2(dispatchId.xy) - velocity * outputSize)),
            int2(0, 0), int2(g_OutputWidth - 1, g_OutputHeight - 1));
        const float3 history = g_HistoryGI.Load(int3(historyPixel, 0)).rgb;
        filtered = lerp(filtered, history, saturate(g_HistoryWeight));
    }

    g_ResolvedGI[dispatchId.xy] = float4(filtered, 1.0);
}
)";

  struct alignas(16) ScreenSpaceGlobalIlluminationParams
  {
   Uint32 inputWidth = 0;
   Uint32 inputHeight = 0;
   Uint32 outputWidth = 0;
   Uint32 outputHeight = 0;
   Uint32 raySteps = 8;
   float intensity = 1.0f;
   float depthThickness = 0.01f;
   float radiusPixels = 24.0f;
  };

  struct alignas(16) ScreenSpaceGlobalIlluminationResolveParams
  {
   Uint32 inputWidth = 0;
   Uint32 inputHeight = 0;
   Uint32 outputWidth = 0;
   Uint32 outputHeight = 0;
   Uint32 historyValid = 0;
   Uint32 temporalEnabled = 1;
   Uint32 denoiseEnabled = 1;
   float historyWeight = 0.9f;
   float depthSigma = 0.01f;
   float normalSigma = 16.0f;
   float velocityScale = 1.0f;
   float padding0 = 0.0f;
  };

  struct TextureBundle
  {
   RefCntAutoPtr<ITexture> texture;
   RefCntAutoPtr<ITextureView> srv;
   RefCntAutoPtr<ITextureView> uav;
   RefCntAutoPtr<ITextureView> rtv;
  };

  bool createTextureBundle(IRenderDevice* device,
                           Uint32 width,
                           Uint32 height,
                           TEXTURE_FORMAT format,
                           BIND_FLAGS bindFlags,
                           const char* name,
                           TextureBundle& bundle)
  {
   if (!device || width == 0 || height == 0)
   {
    return false;
   }

   TextureDesc desc;
   desc.Name = name;
   desc.Type = RESOURCE_DIM_TEX_2D;
   desc.Width = width;
   desc.Height = height;
   desc.Format = format;
   desc.MipLevels = 1;
   desc.ArraySize = 1;
   desc.SampleCount = 1;
   desc.Usage = USAGE_DEFAULT;
   desc.BindFlags = bindFlags;

   bundle = {};
   device->CreateTexture(desc, nullptr, &bundle.texture);
   if (!bundle.texture)
   {
    qWarning() << "[RenderPipeline] CreateTexture failed for" << name
               << "size=" << width << "x" << height << "format=" << int(format);
    return false;
   }

   const bool needsSrv = (bindFlags & BIND_SHADER_RESOURCE) != 0;
   const bool needsUav = (bindFlags & BIND_UNORDERED_ACCESS) != 0;
   const bool needsRtv = (bindFlags & BIND_RENDER_TARGET) != 0;

   bundle.srv = needsSrv
                    ? bundle.texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)
                    : nullptr;
   bundle.uav = needsUav
                    ? bundle.texture->GetDefaultView(TEXTURE_VIEW_UNORDERED_ACCESS)
                    : nullptr;
   bundle.rtv = needsRtv
                    ? bundle.texture->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET)
                    : nullptr;

   if ((needsSrv && !bundle.srv) || (needsUav && !bundle.uav) ||
       (needsRtv && !bundle.rtv))
   {
    qWarning() << "[RenderPipeline] Missing default views for" << name;
    bundle = {};
    return false;
   }

   return true;
  }
 } // namespace

 class RenderPipeline::Impl
 {
 public:
  RefCntAutoPtr<IRenderDevice> device_;
 TextureBundle accum_;
 TextureBundle temp_;
 // Untouched copy of accum_ taken before an adjustment-layer pointwise pass.
 // The mask mix needs the pre-adjustment pixels to lerp against, and accum_
 // is overwritten in place, so it cannot serve as its own reference.
 TextureBundle adjustmentOriginal_;
 // Third scratch target for the adjustment blend fold.  The fold needs a
 // distinct destination because blendLayers reads SrcTex and DstTex while
 // writing OutTex, and accum_/temp_ are both live at that point.
 TextureBundle adjustmentBlend_;
  // Snapshot of the layer taken before any rasterizer effect runs. A per-effect
  // mask blends the finished result against this, so the untouched pixels have
  // to survive the effect passes. It is a dedicated bundle rather than a reuse
  // of temp_, because temp_ is the scratch target every spatial node writes
  // through and is therefore live at the moment the snapshot would be taken.
  TextureBundle effectMaskSource_;
 TextureBundle layer_;
 TextureBundle layerFloat_;
 std::array<TextureBundle, 3> timelineTransitionTargets_;
 // Persistent scratch for batched multi-matte accumulation.
 TextureBundle matteAccum_;
  std::array<TextureBundle, 3> matteSources_;
  TextureBundle emission_;
  TextureBundle normal_;
  TextureBundle velocity_;
  std::array<TextureBundle, 2> motionBlurScratch_;
  TextureBundle objectId_;
  TextureBundle materialId_;
  TextureBundle albedo_;
  TextureBundle position_;
  TextureBundle uv_;
  TextureBundle screenSpaceGI_;
  ArtifactCore::SharedPtr<GpuContext> screenSpaceGIContext_;
  ArtifactCore::SharedPtr<GpuContext> blendContext_;
  std::unique_ptr<LayerBlendPipeline> blendPipeline_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> screenSpaceGIExecutor_;
  RefCntAutoPtr<IBuffer> screenSpaceGIParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> screenSpaceGIResolveExecutor_;
  RefCntAutoPtr<IBuffer> screenSpaceGIResolveParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> screenSpaceAOCompositeExecutor_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> fastApproximateAntiAliasingExecutor_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> gaussianBlurExecutor_;
  RefCntAutoPtr<IBuffer> gaussianBlurParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> sharpenExecutor_;
  RefCntAutoPtr<IBuffer> sharpenParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> stripesExecutor_;
  RefCntAutoPtr<IBuffer> stripesParams_;
   std::unique_ptr<ArtifactCore::ComputeExecutor> hexGridExecutor_;
   RefCntAutoPtr<IBuffer> hexGridParams_;
   std::unique_ptr<ArtifactCore::ComputeExecutor> voronoiExecutor_;
   RefCntAutoPtr<IBuffer> voronoiParams_;
   std::unique_ptr<ArtifactCore::ComputeExecutor> bricksExecutor_;
   RefCntAutoPtr<IBuffer> bricksParams_;
   std::unique_ptr<ArtifactCore::ComputeExecutor> kaleidoscopeExecutor_;
   RefCntAutoPtr<IBuffer> kaleidoscopeParams_;
   std::unordered_map<std::uint32_t, GenericResidentEntry> genericEntries_;
  struct RevealMapSlot {
    const ArtifactAbstractLayer* owner = nullptr;
    std::uint64_t revision = 0;
    RefCntAutoPtr<ITexture> texture;
  };
  RevealMapSlot revealMaps_[32]; // 64 MiB maximum per pipeline at 512x512 RG32F.
  ArtifactCore::ComputeExecutor* revealExecutor_ = nullptr;
  RefCntAutoPtr<IBuffer> revealParams_;
  bool revealPreparationAttempted_ = false;
  bool revealCapacityReported_ = false;
  std::uint64_t revealMapPreparedEpoch_ = 0;
  const void* revealLayersData_ = nullptr;
  std::size_t revealLayerCount_ = 0;
  // Per-effect mask composite.  The mask image is CPU-resident (an
  // ImageF32x4_RGBA owned by the effect), so it is uploaded into effectMask_
  // before the spatial pass and blended afterwards.  Unlike matteSources_,
  // which serves spine and adjustment masks, this slot is exclusive to effect
  // masks and is therefore a single bundle rather than an array.
  TextureBundle effectMask_;
  // Product of the additional effect mask images (addEffectMaskImage), kept at
  // the surface resolution because those masks are authored 1:1 against it.
  // Separate from effectMask_ so an inverted primary does not invert the
  // additional masks, matching the CPU blend order.
  TextureBundle effectAdditionalMask_;
  // Owner-lane CPU workspace, bounded by the current pipeline dimensions.
  // Build once when the additional-mask cache is first used; retain capacity
  // for later passes and release it with the pipeline on resize/destruction.
  ArtifactCore::Array<float> effectAdditionalMaskCoverage_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> effectMaskExecutor_;
  RefCntAutoPtr<IBuffer> effectMaskParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> vignetteExecutor_;
  RefCntAutoPtr<IBuffer> vignetteParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> chromaticAberrationExecutor_;
  RefCntAutoPtr<IBuffer> chromaticAberrationParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> lensDistortionExecutor_;
  RefCntAutoPtr<IBuffer> lensDistortionParams_;
  std::unique_ptr<ArtifactCore::ComputeExecutor> chromaKeyExecutor_;
  RefCntAutoPtr<IBuffer> chromaKeyParams_;
  TextureBundle screenSpaceGIHistory_[2];
  Uint32 screenSpaceGIHistoryWriteIndex_ = 0;
  bool screenSpaceGIHistoryValid_ = false;
  // Per-layer history for GPU-resident temporal effects.  Separate from the
  // CPU-side ArtifactEffectFrameSampler because these are GPU textures that
  // must stay on the device: a readback would violate the hot-path rule that
  // rendered results must not round-trip through the CPU.
  //
  // Slot is assigned per layer so a layer's own previous frame is available
  // without aliasing another layer's.  Frames older than the ring are simply
  // unavailable and the node reports historyValid == false.
  struct LayerHistorySlot {
    bool used = false;
    bool valid = false;
    std::uint32_t key = 0;
    std::int64_t lastRenderedFrame = 0;
    TextureBundle frame[2];
    Uint32 writeIndex = 0;
  };
  // Fixed capacity: a bounded pool, not a growable map.  Layers beyond the
  // capacity get no GPU history and fall back to the CPU path, which is the
  // explicit bounded policy the hot-path rules require.
  static constexpr Uint32 kMaxLayerHistorySlots = 8;
  std::array<LayerHistorySlot, kMaxLayerHistorySlots> layerHistory_;
  Uint32 width_ = 0;
  Uint32 height_ = 0;
  TEXTURE_FORMAT format_ = TEX_FORMAT_UNKNOWN;
  RenderPipeline::AuxiliaryTargetRequest auxiliaryRequest_;
 };

 RenderPipeline::RenderPipeline()
     : impl_(new Impl())
 {
 }

 RenderPipeline::~RenderPipeline()
 {
  destroy();
  delete impl_;
  impl_ = nullptr;
 }

void RenderPipeline::prepareRevealMaps(IDeviceContext* ctx,
    const QList<ArtifactAbstractLayerPtr>& layers) {
 if (!ctx || !impl_->device_) return;
 const auto epoch = ArtifactAbstractLayer::revealPreparationEpoch();
 if (impl_->revealMapPreparedEpoch_ == epoch && impl_->revealLayersData_ == layers.data() &&
     impl_->revealLayerCount_ == layers.size()) return;
 impl_->revealMapPreparedEpoch_ = epoch;
 impl_->revealLayersData_ = layers.data(); impl_->revealLayerCount_ = layers.size();
 // Cold setup boundary: only changed maps create/upload resources. Never
 // upload a Progress change. Slots absent from this composition are retired.
 for (auto& slot : impl_->revealMaps_) {
  if (!slot.owner) continue;
  const auto found = std::find_if(layers.begin(), layers.end(), [&](const auto& layer) {
   return layer.get() == slot.owner && layer->revealEnabled() && layer->revealMapView().width > 0;
  });
  if (found == layers.end()) slot = {};
 }
 for (const auto& layer : layers) {
  if (!layer || !layer->revealEnabled()) continue;
  const auto map = layer->revealMapView();
  if (!map.timingSupport || map.failed) continue;
  Impl::RevealMapSlot* slot = nullptr;
  for (auto& candidate : impl_->revealMaps_) {
   if (candidate.owner == layer.get()) { slot = &candidate; break; }
  }
  if (slot && slot->revision == map.revision) continue;
  if (!slot) for (auto& candidate : impl_->revealMaps_) {
   if (!candidate.owner) { slot = &candidate; break; }
  }
  if (!slot) {
   if (!impl_->revealCapacityReported_) {
    qWarning() << "[Reveal] map cache capacity exceeded (32 maps); pending layers require a released slot";
    impl_->revealCapacityReported_ = true;
   }
   continue; // Retry when a slot is released; never allocate an extra texture.
  }
  *slot = {};
  slot->owner = layer.get(); slot->revision = map.revision;
  TextureDesc desc;
  desc.Name = "Layer Reveal Timing Support"; desc.Type = RESOURCE_DIM_TEX_2D;
  desc.Width = static_cast<Uint32>(map.width); desc.Height = static_cast<Uint32>(map.height);
  desc.Format = TEX_FORMAT_RG32_FLOAT; desc.Usage = USAGE_IMMUTABLE;
  desc.BindFlags = BIND_SHADER_RESOURCE;
  TextureSubResData subresource;
  subresource.pData = map.timingSupport;
  subresource.Stride = static_cast<Uint64>(map.width) * sizeof(float) * 2;
  TextureData data; data.pSubResources = &subresource; data.NumSubresources = 1;
  impl_->device_->CreateTexture(desc, &data, &slot->texture);
 }
}

ITextureView* RenderPipeline::revealMapSRV(const ArtifactAbstractLayer* layer) const {
 if (!layer) return nullptr;
 const auto map = layer->revealMapView();
 for (const auto& slot : impl_->revealMaps_) {
  if (slot.owner == layer && slot.revision == map.revision && slot.texture)
   return slot.texture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE);
 }
 return nullptr;
}

bool RenderPipeline::prepareReveal(IDeviceContext* ctx) {
 if (impl_->revealExecutor_) return true;
 if (!ctx || !impl_->device_ || impl_->revealPreparationAttempted_) return false;
 impl_->revealPreparationAttempted_ = true;
 impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
     ? impl_->screenSpaceGIContext_ : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
 auto* executor = new ArtifactCore::ComputeExecutor(*impl_->screenSpaceGIContext_);
 BufferDesc buffer;
 buffer.Name = "Composition Reveal Params";
 buffer.Usage = USAGE_DYNAMIC; buffer.Size = sizeof(float) * 16;
 buffer.BindFlags = BIND_UNIFORM_BUFFER; buffer.CPUAccessFlags = CPU_ACCESS_WRITE;
 impl_->device_->CreateBuffer(buffer, nullptr, &impl_->revealParams_);
 static const ShaderResourceVariableDesc variables[] = {
   {SHADER_TYPE_COMPUTE, "g_RevealMap", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
   {SHADER_TYPE_COMPUTE, "RevealParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
   {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
   {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
 ArtifactCore::ComputePipelineDesc desc;
 desc.name = "Composition Reveal PSO"; desc.shaderSource = kRevealShader;
 desc.entryPoint = "RevealCS"; desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
 desc.variables = variables; desc.variableCount = 4;
 desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
 if (!impl_->revealParams_ || !executor->build(desc) ||
     !executor->createShaderResourceBinding(true) ||
     !executor->setBuffer("RevealParams", impl_->revealParams_)) {
   qWarning() << "[Reveal] GPU shader/resource preparation failed";
   delete executor; impl_->revealParams_.Release(); return false;
 }
 impl_->revealExecutor_ = executor;
 return true;
}

bool RenderPipeline::initialize(IRenderDevice* device,
                                Uint32 width,
                                Uint32 height,
                                TEXTURE_FORMAT format)
{
 return initialize(device, width, height, format, AuxiliaryTargetRequest{});
}

bool RenderPipeline::initialize(IRenderDevice* device,
                                Uint32 width,
                                Uint32 height,
                                TEXTURE_FORMAT format,
                                AuxiliaryTargetRequest auxiliaryTargets)
 {
  if (!device || width == 0 || height == 0)
  {
   destroy();
   return false;
  }

  const TEXTURE_FORMAT resolvedFormat = format != TEX_FORMAT_UNKNOWN
                                             ? format
                                             : RenderConfig::LinearColorFormat;

  const bool sameSize = impl_->device_ == device &&
                        impl_->width_ == width &&
                        impl_->height_ == height &&
                        impl_->format_ == resolvedFormat &&
                        impl_->auxiliaryRequest_ == auxiliaryTargets &&
                        ready();
  if (sameSize)
  {
   return true;
  }

  destroy();
  impl_->device_ = device;
  impl_->width_ = width;
  impl_->height_ = height;
  impl_->format_ = resolvedFormat;
  impl_->auxiliaryRequest_ = auxiliaryTargets;

  if (!createTextures(device, width, height, resolvedFormat, auxiliaryTargets))
  {
   destroy();
   return false;
  }

  return true;
 }

 void RenderPipeline::resize(Uint32 width, Uint32 height)
 {
  if (!impl_->device_ || width == 0 || height == 0)
  {
   destroy();
   return;
  }

  if (impl_->width_ == width && impl_->height_ == height && ready())
  {
   return;
  }

  initialize(impl_->device_, width, height, impl_->format_,
             impl_->auxiliaryRequest_);
 }

 void RenderPipeline::destroy()
 {
  impl_->accum_ = {};
  impl_->temp_ = {};
  impl_->adjustmentOriginal_ = {};
  impl_->adjustmentBlend_ = {};
  impl_->effectMaskSource_ = {};
  impl_->effectMask_ = {};
  impl_->effectAdditionalMask_ = {};
  impl_->effectAdditionalMaskCoverage_ = {};
  impl_->layer_ = {};
  impl_->layerFloat_ = {};
  for (auto& target : impl_->timelineTransitionTargets_) target = {};
  impl_->matteAccum_ = {};
  for (auto& matteSource : impl_->matteSources_) {
   matteSource = {};
  }
  impl_->emission_ = {};
  impl_->normal_ = {};
  impl_->velocity_ = {};
  for (auto& scratch : impl_->motionBlurScratch_) {
   scratch = {};
  }
  impl_->objectId_ = {};
  impl_->materialId_ = {};
  impl_->albedo_ = {};
  impl_->position_ = {};
  impl_->uv_ = {};
  impl_->screenSpaceGI_ = {};
  impl_->blendPipeline_.reset();
  impl_->blendContext_.reset();
  impl_->screenSpaceGIExecutor_.reset();
  delete impl_->revealExecutor_;
  impl_->revealExecutor_ = nullptr;
  impl_->revealParams_.Release();
  impl_->revealPreparationAttempted_ = false;
  impl_->revealCapacityReported_ = false;
  impl_->revealMapPreparedEpoch_ = 0;
  impl_->revealLayersData_ = nullptr; impl_->revealLayerCount_ = 0;
  for (auto& slot : impl_->revealMaps_) slot = {};
  impl_->screenSpaceGIContext_.reset();
  impl_->screenSpaceGIParams_.Release();
  impl_->screenSpaceGIResolveExecutor_.reset();
  impl_->screenSpaceGIResolveParams_.Release();
  impl_->screenSpaceAOCompositeExecutor_.reset();
  impl_->fastApproximateAntiAliasingExecutor_.reset();
  impl_->gaussianBlurExecutor_.reset();
  impl_->gaussianBlurParams_.Release();
  impl_->sharpenExecutor_.reset();
  impl_->sharpenParams_.Release();
  impl_->stripesExecutor_.reset();
  impl_->stripesParams_.Release();
   impl_->hexGridExecutor_.reset();
   impl_->hexGridParams_.Release();
   impl_->voronoiExecutor_.reset();
   impl_->voronoiParams_.Release();
   impl_->bricksExecutor_.reset();
   impl_->bricksParams_.Release();
   impl_->kaleidoscopeExecutor_.reset();
   impl_->kaleidoscopeParams_.Release();
   impl_->genericEntries_.clear();
  impl_->vignetteExecutor_.reset();
  impl_->vignetteParams_.Release();
  impl_->chromaticAberrationExecutor_.reset();
  impl_->chromaticAberrationParams_.Release();
  impl_->lensDistortionExecutor_.reset();
  impl_->lensDistortionParams_.Release();
  impl_->chromaKeyExecutor_.reset();
  impl_->chromaKeyParams_.Release();
  impl_->screenSpaceGIHistory_[0] = {};
  impl_->screenSpaceGIHistory_[1] = {};
  impl_->screenSpaceGIHistoryWriteIndex_ = 0;
  impl_->screenSpaceGIHistoryValid_ = false;
  for (auto& slot : impl_->layerHistory_) {
   slot.used = false;
   slot.valid = false;
   slot.key = 0;
   slot.lastRenderedFrame = 0;
   slot.writeIndex = 0;
   slot.frame[0] = {};
   slot.frame[1] = {};
  }
  impl_->width_ = 0;
  impl_->height_ = 0;
  impl_->format_ = TEX_FORMAT_UNKNOWN;
  impl_->auxiliaryRequest_ = RenderPipeline::AuxiliaryTargetRequest{};
  impl_->device_ = nullptr;
 }

 bool RenderPipeline::applySpatialEffect(
    IDeviceContext* ctx, ITextureView* inputSRV,
    ITextureView* scratchUAV, ITextureView* outputUAV,
    const GpuSpatialEffectNode& node,
    ITextureView* historySRV,
    bool historyValid,
    ITextureView* revealMap)
 {
  if (!ctx || !impl_->device_ || !inputSRV || !scratchUAV || !outputUAV ||
      scratchUAV == outputUAV ||
      impl_->width_ == 0 || impl_->height_ == 0) {
   return false;
  }
  if (node.kind == GpuSpatialEffectKind::HexGrid) {
   if (!impl_->hexGridExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->hexGridExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Hex Grid Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(HexGridParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->hexGridParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "HexGridParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Hex Grid PSO";
    desc.shaderSource = kHexGridShader;
    desc.entryPoint = "HexGridCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->hexGridParams_ || !impl_->hexGridExecutor_->build(desc) ||
        !impl_->hexGridExecutor_->createShaderResourceBinding(true) ||
        !impl_->hexGridExecutor_->setBuffer("HexGridParams", impl_->hexGridParams_)) {
     impl_->hexGridExecutor_.reset();
     impl_->hexGridParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->hexGridParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   HexGridParams params;
   params.cellSize = std::clamp(node.parameters[0], 4.0f, 1024.0f);
   params.lineWidth = std::clamp(node.parameters[1], 0.5f, 1024.0f);
   params.angle = std::isfinite(node.parameters[2]) ? node.parameters[2] : 0.0f;
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->hexGridParams_, MAP_WRITE);
   // Generators read no source pixels, so the final UAV is safe even when
   // inputSRV aliases it. Avoid a scratch dispatch plus full-surface copy.
   if (!impl_->hexGridExecutor_->setTextureView("g_OutputTexture", outputUAV)) {
    return false;
   }
   impl_->hexGridExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Voronoi) {
   if (!impl_->voronoiExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->voronoiExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Voronoi Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(VoronoiParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->voronoiParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "VoronoiParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Voronoi PSO";
    desc.shaderSource = kVoronoiShader;
    desc.entryPoint = "VoronoiCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->voronoiParams_ || !impl_->voronoiExecutor_->build(desc) ||
        !impl_->voronoiExecutor_->createShaderResourceBinding(true) ||
        !impl_->voronoiExecutor_->setBuffer("VoronoiParams", impl_->voronoiParams_)) {
     impl_->voronoiExecutor_.reset();
     impl_->voronoiParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->voronoiParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   VoronoiParams params;
   params.scale = std::clamp(node.parameters[0], 1.0f, 1024.0f);
   params.jitter = std::clamp(node.parameters[1], 0.0f, 2.0f);
   params.mode = std::clamp(node.parameters[2], 0.0f, 3.0f);
   params.seed = std::isfinite(node.parameters[3]) ? node.parameters[3] : 0.0f;
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->voronoiParams_, MAP_WRITE);
   if (!impl_->voronoiExecutor_->setTextureView("g_OutputTexture", outputUAV)) {
    return false;
   }
   impl_->voronoiExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Bricks) {
   if (!impl_->bricksExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->bricksExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Bricks Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(BricksParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->bricksParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "BricksParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Bricks PSO";
    desc.shaderSource = kBricksShader;
    desc.entryPoint = "BricksCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->bricksParams_ || !impl_->bricksExecutor_->build(desc) ||
        !impl_->bricksExecutor_->createShaderResourceBinding(true) ||
        !impl_->bricksExecutor_->setBuffer("BricksParams", impl_->bricksParams_)) {
     impl_->bricksExecutor_.reset();
     impl_->bricksParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->bricksParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   BricksParams params;
   params.brickWidth = std::clamp(node.parameters[0], 8.0f, 2048.0f);
   params.brickHeight = std::clamp(node.parameters[1], 4.0f, 2048.0f);
   params.mortarWidth = std::clamp(node.parameters[2], 0.0f, 256.0f);
   params.offset = std::clamp(node.parameters[3], 0.0f, 1.0f);
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->bricksParams_, MAP_WRITE);
   if (!impl_->bricksExecutor_->setTextureView("g_OutputTexture", outputUAV)) {
    return false;
   }
   impl_->bricksExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Kaleidoscope) {
   if (!impl_->kaleidoscopeExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->kaleidoscopeExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Kaleidoscope Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(KaleidoscopeParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->kaleidoscopeParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "KaleidoscopeParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Kaleidoscope PSO";
    desc.shaderSource = kKaleidoscopeShader;
    desc.entryPoint = "KaleidoscopeCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->kaleidoscopeParams_ || !impl_->kaleidoscopeExecutor_->build(desc) ||
        !impl_->kaleidoscopeExecutor_->createShaderResourceBinding(true) ||
        !impl_->kaleidoscopeExecutor_->setBuffer("KaleidoscopeParams", impl_->kaleidoscopeParams_)) {
     impl_->kaleidoscopeExecutor_.reset();
     impl_->kaleidoscopeParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->kaleidoscopeParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   KaleidoscopeParams params;
   params.segments = std::clamp(node.parameters[0], 2.0f, 64.0f);
   params.centerX = std::clamp(node.parameters[1], 0.0f, 1.0f);
   params.centerY = std::clamp(node.parameters[2], 0.0f, 1.0f);
   params.rotation = std::isfinite(node.parameters[3]) ? node.parameters[3] : 0.0f;
   params.zoom = std::max(node.parameters[4], 0.01f);
   params.feather = std::clamp(node.parameters[5], 0.0f, 1.0f);
   params.mirror = node.parameters[6] > 0.5f ? 1.0f : 0.0f;
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->kaleidoscopeParams_, MAP_WRITE);
   if (!impl_->kaleidoscopeExecutor_->setTextureView("g_InputTexture", inputSRV) ||
       !impl_->kaleidoscopeExecutor_->setTextureView("g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->kaleidoscopeExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Generic) {
   GpuGenericShaderRecord record{};
   if (!findGpuGenericShader(node.genericKey, &record)) return false;
   const bool needsInput = record.resource == GpuGenericResourceKind::Filter;
   if (record.usesLookupTable && !node.lookupTable) return false;
   GenericResidentEntry& entry = impl_->genericEntries_[node.genericKey];
   if (!entry.executor || entry.source != record.shaderBody ||
       entry.entryPoint != (record.entryPoint ? record.entryPoint : "main") ||
       entry.resource != record.resource || entry.usesLookupTable != record.usesLookupTable) {
    entry = GenericResidentEntry{};
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    entry.executor =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Generic Resident Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(ResidentGenericParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &entry.params);
    entry.source = record.shaderBody ? record.shaderBody : "";
    entry.entryPoint = record.entryPoint ? record.entryPoint : "main";
    entry.resource = record.resource;
    entry.usesLookupTable = record.usesLookupTable;
    entry.fullSource = kResidentGenericPrelude + entry.source;
    static const ShaderResourceVariableDesc filterVariables[] = {
        {SHADER_TYPE_COMPUTE, "ResidentGenericParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        // Optional second input for temporal effects.  A shader that does not
        // declare g_HistoryTexture simply leaves the binding unbound.
        {SHADER_TYPE_COMPUTE, "g_HistoryTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_LookupTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    static const ShaderResourceVariableDesc generatorVariables[] = {
        {SHADER_TYPE_COMPUTE, "ResidentGenericParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Generic Resident PSO";
    desc.shaderSource = entry.fullSource.c_str();
    desc.entryPoint = entry.entryPoint.c_str();
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    if (needsInput) {
     desc.variables = filterVariables;
     desc.variableCount = static_cast<Uint32>(sizeof(filterVariables) / sizeof(filterVariables[0]));
    } else {
     desc.variables = generatorVariables;
     desc.variableCount = static_cast<Uint32>(sizeof(generatorVariables) / sizeof(generatorVariables[0]));
    }
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!entry.params || !entry.executor->build(desc) ||
        !entry.executor->createShaderResourceBinding(true) ||
        !entry.executor->setBuffer("ResidentGenericParams", entry.params)) {
     impl_->genericEntries_.erase(node.genericKey);
     return false;
    }
   }
   if (record.usesLookupTable) {
    if (!entry.lookupTexture) {
     TextureDesc lutDesc;
     lutDesc.Name = "Composition Generic Resident LUT";
     lutDesc.Type = RESOURCE_DIM_TEX_2D;
     lutDesc.Width = 256; lutDesc.Height = 1;
     lutDesc.MipLevels = 1; lutDesc.ArraySize = 1; lutDesc.SampleCount = 1;
     lutDesc.Format = TEX_FORMAT_RGBA32_FLOAT;
     lutDesc.Usage = USAGE_DEFAULT;
     lutDesc.BindFlags = BIND_SHADER_RESOURCE;
     impl_->device_->CreateTexture(lutDesc, nullptr, &entry.lookupTexture);
     if (!entry.lookupTexture) return false;
    }
    if (entry.lookupSnapshot.get() != node.lookupTable.get()) {
     TextureSubResData lutData{};
     lutData.pData = node.lookupTable->rgba.data();
     lutData.Stride = 256u * 4u * sizeof(float);
     ctx->UpdateTexture(entry.lookupTexture, 0, 0, Box(0, 256, 0, 1, 0, 1), lutData,
                        RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                        RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
     entry.lookupSnapshot = node.lookupTable;
    }
    if (!entry.executor->setTextureView("g_LookupTexture",
          entry.lookupTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE))) return false;
   }
   void* mapped = nullptr;
   ctx->MapBuffer(entry.params, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   ResidentGenericParams params;
   for (std::size_t i = 0; i < node.parameters.size(); ++i) params.p[i] = node.parameters[i];
    params.width = static_cast<float>(impl_->width_);
    params.height = static_cast<float>(impl_->height_);
    params.time = 0.0f;
    params.frame = 0.0f;
    params.historyValid = historyValid ? 1.0f : 0.0f;
    std::memcpy(mapped, &params, sizeof(params));
    ctx->UnmapBuffer(entry.params, MAP_WRITE);
    if (needsInput &&
        !entry.executor->setTextureView("g_InputTexture", inputSRV)) {
     return false;
    }
    if (needsInput && node.historyFrameOffset != 0) {
     // Temporal node: bind the neighbour.  When the caller has no valid frame
     // to offer, bind the current input instead so the texture slot is never
     // null; g_HistoryValid then tells the shader the sample is meaningless.
      ITextureView* neighbour =
          (historyValid && historySRV) ? historySRV : inputSRV;
     if (!entry.executor->setTextureView("g_HistoryTexture", neighbour)) {
      return false;
     }
    }
    // Filters still need separate input/output surfaces. Registered generators
    // have no input/history binding and can write directly to the final UAV.
    auto* dispatchUAV = needsInput ? scratchUAV : outputUAV;
    if (!entry.executor->setTextureView("g_OutputTexture", dispatchUAV)) {
     return false;
    }
   entry.executor->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    if (needsInput) {
     CopyTextureAttribs copy;
     copy.pSrcTexture = scratchUAV->GetTexture();
     copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
     copy.pDstTexture = outputUAV->GetTexture();
     copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
     ctx->CopyTexture(copy);
    }
    return true;
  }
  if (node.kind == GpuSpatialEffectKind::Stripes) {
   if (!impl_->stripesExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->stripesExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Stripes Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(StripesParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->stripesParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "StripesParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Stripes PSO";
    desc.shaderSource = kStripesShader;
    desc.entryPoint = "StripesCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->stripesParams_ || !impl_->stripesExecutor_->build(desc) ||
        !impl_->stripesExecutor_->createShaderResourceBinding(true) ||
        !impl_->stripesExecutor_->setBuffer("StripesParams", impl_->stripesParams_)) {
     impl_->stripesExecutor_.reset();
     impl_->stripesParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->stripesParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   StripesParams params;
   params.frequency = std::clamp(node.parameters[0], 0.5f, 512.0f);
   params.angle = std::isfinite(node.parameters[1]) ? node.parameters[1] : 0.0f;
   params.thickness = std::clamp(node.parameters[2], 0.0f, 1.0f);
   params.offset = std::isfinite(node.parameters[3]) ? node.parameters[3] : 0.0f;
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->stripesParams_, MAP_WRITE);
   if (!impl_->stripesExecutor_->setTextureView("g_OutputTexture", outputUAV)) {
    return false;
   }
   impl_->stripesExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Sharpen) {
   if (!impl_->sharpenExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->sharpenExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Sharpen Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(SharpenParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->sharpenParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "SharpenParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Sharpen PSO";
    desc.shaderSource = kSharpenShader;
    desc.entryPoint = "SharpenCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->sharpenParams_ || !impl_->sharpenExecutor_->build(desc) ||
        !impl_->sharpenExecutor_->createShaderResourceBinding(true) ||
        !impl_->sharpenExecutor_->setBuffer("SharpenParams", impl_->sharpenParams_)) {
     impl_->sharpenExecutor_.reset();
     impl_->sharpenParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->sharpenParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   SharpenParams params;
   params.amount = std::clamp(node.parameters[0], 0.0f, 10.0f);
   params.sigma = std::clamp(node.parameters[1], 0.0f, 10.0f);
   params.threshold = std::clamp(node.parameters[2], 0.0f, 1.0f);
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->sharpenParams_, MAP_WRITE);
   if (!impl_->sharpenExecutor_->setTextureView("g_InputTexture", inputSRV) ||
       !impl_->sharpenExecutor_->setTextureView("g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->sharpenExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::ChromaticAberration) {
   if (!impl_->chromaticAberrationExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->chromaticAberrationExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(
            *impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Chromatic Aberration Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(ChromaticAberrationParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr,
                                 &impl_->chromaticAberrationParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "ChromaticAberrationParams",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Chromatic Aberration PSO";
    desc.shaderSource = kChromaticAberrationShader;
    desc.entryPoint = "ChromaticAberrationCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->chromaticAberrationParams_ ||
        !impl_->chromaticAberrationExecutor_->build(desc) ||
        !impl_->chromaticAberrationExecutor_->createShaderResourceBinding(true) ||
        !impl_->chromaticAberrationExecutor_->setBuffer(
            "ChromaticAberrationParams",
            impl_->chromaticAberrationParams_)) {
     impl_->chromaticAberrationExecutor_.reset();
     impl_->chromaticAberrationParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->chromaticAberrationParams_, MAP_WRITE,
                  MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   ChromaticAberrationParams params;
   params.redShift = std::clamp(node.parameters[0], 0.0f, 50.0f);
   params.blueShift = std::clamp(node.parameters[1], 0.0f, 50.0f);
   params.centerX = std::clamp(node.parameters[2], 0.0f, 1.0f);
   params.centerY = std::clamp(node.parameters[3], 0.0f, 1.0f);
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->chromaticAberrationParams_, MAP_WRITE);
   if (!impl_->chromaticAberrationExecutor_->setTextureView(
           "g_InputTexture", inputSRV) ||
       !impl_->chromaticAberrationExecutor_->setTextureView(
           "g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->chromaticAberrationExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Reveal) {
   if (!impl_->revealExecutor_ || !impl_->revealParams_) return false;
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->revealParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   std::memcpy(mapped, node.parameters.data(), sizeof(float) * 16);
   ctx->UnmapBuffer(impl_->revealParams_, MAP_WRITE);
   if (!impl_->revealExecutor_->setTextureView("g_RevealMap", revealMap ? revealMap : inputSRV) ||
       !impl_->revealExecutor_->setTextureView("g_InputTexture", inputSRV) ||
       !impl_->revealExecutor_->setTextureView("g_OutputTexture", scratchUAV)) return false;
   impl_->revealExecutor_->dispatch(ctx,
       ArtifactCore::ComputeExecutor::makeDispatchAttribs(impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::Vignette) {
   if (!impl_->vignetteExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->vignetteExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Vignette Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(VignetteParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->vignetteParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "VignetteParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Vignette PSO";
    desc.shaderSource = kVignetteShader;
    desc.entryPoint = "VignetteCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->vignetteParams_ || !impl_->vignetteExecutor_->build(desc) ||
        !impl_->vignetteExecutor_->createShaderResourceBinding(true) ||
        !impl_->vignetteExecutor_->setBuffer(
            "VignetteParams", impl_->vignetteParams_)) {
     impl_->vignetteExecutor_.reset();
     impl_->vignetteParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->vignetteParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   VignetteParams params;
   params.amount = std::clamp(node.parameters[0], 0.0f, 1.0f);
   params.radius = std::clamp(node.parameters[1], 0.0f, 2.0f);
   params.feather = std::clamp(node.parameters[2], 0.01f, 2.0f);
   params.centerX = std::clamp(node.parameters[3], 0.0f, 1.0f);
   params.centerY = std::clamp(node.parameters[4], 0.0f, 1.0f);
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->vignetteParams_, MAP_WRITE);
   if (!impl_->vignetteExecutor_->setTextureView("g_InputTexture", inputSRV) ||
       !impl_->vignetteExecutor_->setTextureView("g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->vignetteExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::LensDistortion) {
   if (!impl_->lensDistortionExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->lensDistortionExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(
            *impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Lens Distortion Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(LensDistortionParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr,
                                 &impl_->lensDistortionParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "LensDistortionParams",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Lens Distortion PSO";
    desc.shaderSource = kLensDistortionShader;
    desc.entryPoint = "LensDistortionCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) /
                                             sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->lensDistortionParams_ ||
        !impl_->lensDistortionExecutor_->build(desc) ||
        !impl_->lensDistortionExecutor_->createShaderResourceBinding(true) ||
        !impl_->lensDistortionExecutor_->setBuffer(
            "LensDistortionParams", impl_->lensDistortionParams_)) {
     impl_->lensDistortionExecutor_.reset();
     impl_->lensDistortionParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->lensDistortionParams_, MAP_WRITE,
                  MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   LensDistortionParams params;
   params.distortion = std::isfinite(node.parameters[0])
                           ? std::clamp(node.parameters[0], -100.0f, 100.0f)
                           : 0.0f;
   params.radialQuadratic = std::isfinite(node.parameters[1])
                                ? std::clamp(node.parameters[1], -100.0f,
                                             100.0f)
                                : 0.0f;
   params.centerX = std::clamp(node.parameters[2], 0.0f, 1.0f);
   params.centerY = std::clamp(node.parameters[3], 0.0f, 1.0f);
   params.zoom = std::max(node.parameters[4], 0.01f);
   params.invert = node.parameters[5] > 0.5f ? 1.0f : 0.0f;
   params.tangentialX = std::clamp(node.parameters[6], -1.0f, 1.0f);
   params.tangentialY = std::clamp(node.parameters[7], -1.0f, 1.0f);
   params.transparentEdges = node.parameters[8] > 0.5f ? 1.0f : 0.0f;
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->lensDistortionParams_, MAP_WRITE);
   if (!impl_->lensDistortionExecutor_->setTextureView(
           "g_InputTexture", inputSRV) ||
       !impl_->lensDistortionExecutor_->setTextureView(
           "g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->lensDistortionExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind == GpuSpatialEffectKind::ChromaKey) {
   if (!impl_->chromaKeyExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->chromaKeyExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(
            *impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Chroma Key Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = sizeof(ChromaKeyParams);
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr,
                                 &impl_->chromaKeyParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "ChromaKeyParams",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture",
         SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
    };
    ArtifactCore::ComputePipelineDesc desc;
    desc.name = "Composition Chroma Key PSO";
    desc.shaderSource = kChromaKeyShader;
    desc.entryPoint = "ChromaKeyCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) /
                                             sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->chromaKeyParams_ ||
        !impl_->chromaKeyExecutor_->build(desc) ||
        !impl_->chromaKeyExecutor_->createShaderResourceBinding(true) ||
        !impl_->chromaKeyExecutor_->setBuffer(
            "ChromaKeyParams", impl_->chromaKeyParams_)) {
     impl_->chromaKeyExecutor_.reset();
     impl_->chromaKeyParams_.Release();
     return false;
    }
   }
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->chromaKeyParams_, MAP_WRITE, MAP_FLAG_DISCARD,
                  mapped);
   if (!mapped) return false;
   ChromaKeyParams params;
   params.keyR = std::clamp(node.parameters[0], 0.0f, 1.0f);
   params.keyG = std::clamp(node.parameters[1], 0.0f, 1.0f);
   params.keyB = std::clamp(node.parameters[2], 0.0f, 1.0f);
   params.hueTolerance = std::clamp(node.parameters[3], 0.0f, 1.0f);
   params.edgeSoftness = std::max(node.parameters[4], 0.0001f);
   params.clipBlack = std::clamp(node.parameters[5], 0.0f, 1.0f);
   params.clipWhite = std::max(node.parameters[6], params.clipBlack + 0.0001f);
   params.clipWhite = std::min(params.clipWhite, 1.0f);
   params.despillStrength = std::clamp(node.parameters[7], 0.0f, 1.0f);
   params.despillMode = std::clamp(node.parameters[8], 0.0f, 3.0f);
   params.viewMode = std::clamp(node.parameters[9], 0.0f, 3.0f);
   params.choke = std::clamp(node.parameters[10], -1.0f, 1.0f);
   params.matteBlur = std::clamp(node.parameters[11], 0.0f, 2.0f);
   params.detailRecovery = std::clamp(node.parameters[12], 0.0f, 1.0f);
   params.lightWrapIntensity = std::clamp(node.parameters[13], 0.0f, 1.0f);
   params.lightWrapWidth = std::clamp(node.parameters[14], 1.0f, 16.0f);
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->chromaKeyParams_, MAP_WRITE);
   if (!impl_->chromaKeyExecutor_->setTextureView("g_InputTexture", inputSRV) ||
       !impl_->chromaKeyExecutor_->setTextureView("g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->chromaKeyExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }
  if (node.kind != GpuSpatialEffectKind::SeparableGaussianBlur) return false;
  const float sigma = node.parameters[0];
  if (sigma <= 0.0f) return false;
  if (!impl_->gaussianBlurExecutor_) {
   impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
       ? impl_->screenSpaceGIContext_
       : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
   impl_->gaussianBlurExecutor_ =
       std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
   BufferDesc bufferDesc;
   bufferDesc.Name = "Composition Gaussian Blur Params";
   bufferDesc.Usage = USAGE_DYNAMIC;
   bufferDesc.Size = sizeof(GaussianBlurParams);
   bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
   bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
   impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->gaussianBlurParams_);
   static const ShaderResourceVariableDesc variables[] = {
       {SHADER_TYPE_COMPUTE, "GaussianBlurParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
       {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
       {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
   };
   ArtifactCore::ComputePipelineDesc desc;
   desc.name = "Composition Gaussian Blur PSO";
   desc.shaderSource = kGaussianBlurShader;
   desc.entryPoint = "GaussianBlurCS";
   desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
   desc.variables = variables;
   desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
   desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
   if (!impl_->gaussianBlurParams_ ||
       !impl_->gaussianBlurExecutor_->build(desc) ||
       !impl_->gaussianBlurExecutor_->createShaderResourceBinding(true) ||
       !impl_->gaussianBlurExecutor_->setBuffer(
           "GaussianBlurParams", impl_->gaussianBlurParams_)) {
    impl_->gaussianBlurExecutor_.reset();
    impl_->gaussianBlurParams_.Release();
    return false;
   }
  }
  GaussianBlurParams params{};
  params.sigma = std::clamp(sigma, 0.1f, 64.0f);
  const int radius = std::min(64, static_cast<int>(std::ceil(params.sigma * 3.0f)));
  float weightSum = 0.0f;
  for (int offset = -radius; offset <= radius; ++offset) {
   const float value = std::exp(-0.5f * static_cast<float>(offset * offset) /
                                (params.sigma * params.sigma));
   const auto weightIndex = static_cast<std::size_t>(offset + 64);
   params.weights[weightIndex] = value;
   weightSum += value;
  }
  for (int offset = -radius; offset <= radius; ++offset) {
   const auto weightIndex = static_cast<std::size_t>(offset + 64);
   params.weights[weightIndex] /= weightSum;
  }
  auto dispatchPass = [&](ITextureView* source, ITextureView* destination,
                          Uint32 horizontal) {
   params.horizontal = horizontal;
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->gaussianBlurParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   std::memcpy(mapped, &params, sizeof(params));
   ctx->UnmapBuffer(impl_->gaussianBlurParams_, MAP_WRITE);
   if (!impl_->gaussianBlurExecutor_->setTextureView("g_InputTexture", source) ||
       !impl_->gaussianBlurExecutor_->setTextureView("g_OutputTexture", destination)) {
    return false;
   }
   impl_->gaussianBlurExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   return true;
  };
  auto* scratchSRV = scratchUAV->GetTexture()->GetDefaultView(
      TEXTURE_VIEW_SHADER_RESOURCE);
  return scratchSRV && dispatchPass(inputSRV, scratchUAV, 1) &&
         dispatchPass(scratchSRV, outputUAV, 0);
 }

 bool RenderPipeline::applyPointwise(
    IDeviceContext* ctx,
    const ArtifactCore::PointwiseEffectStack& stack,
    ITextureView* backgroundSRV,
    ITextureView* lutSRV,
    ITextureView* historySRV,
    ITextureView* maskSRV)
 {
   if (!ctx || !ready() || stack.nodes().empty()) {
    return false;
   }
  if (!impl_->blendPipeline_) {
   impl_->blendContext_ = ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
   impl_->blendPipeline_ = std::make_unique<LayerBlendPipeline>(impl_->blendContext_);
   if (!impl_->blendPipeline_->initialize()) {
    impl_->blendPipeline_.reset();
    impl_->blendContext_.reset();
    return false;
   }
  }

  const auto baseSegments = stack.segments();
  if (baseSegments.empty()) {
   return false;
  }
  for (const auto& segment : baseSegments) {
   if (!ArtifactCore::PointwiseEffectFusion::validateSegment(
           stack.nodes(), segment).valid) {
    // A mixed stack must remain on the existing compositor path until its
    // non-pointwise boundary has a GPU implementation.  Do not apply only a
    // prefix, otherwise the visible result would silently lose effects.
    return false;
   }
  }
  if (!impl_->blendPipeline_->updatePointwiseParameters(ctx, stack)) {
   return false;
  }

  // Adjustment scoping: a mask or a non-unity opacity must restrict *where*
  // the effect applies rather than scale its result, so the shader lerps the
  // adjusted pixels against the untouched accumulation.  Without a mask the
  // lerp degenerates to a pure opacity fade, which is still the correct
  // semantic, so both cases take this path.
  const bool wantsMaskMix = maskSRV != nullptr;
  if (wantsMaskMix) {
   if (!impl_->adjustmentOriginal_.texture) {
    return false;
   }
   // Preserve the pre-adjustment accumulation for every segment: after the
   // ping-pong below, accum_ is overwritten, so a single copy taken up front
   // is the reference all segments lerp against.
   const Diligent::Box box(0, impl_->width_, 0, impl_->height_, 0, 1);
   Diligent::CopyTextureAttribs copyAttribs = {};
   copyAttribs.pSrcTexture = impl_->accum_.texture;
   copyAttribs.pSrcBox = &box;
   copyAttribs.SrcTextureTransitionMode =
       Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copyAttribs.pDstTexture = impl_->adjustmentOriginal_.texture;
   copyAttribs.DstTextureTransitionMode =
       Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copyAttribs);
  }

  bool applied = false;
  for (const auto& baseSegment : baseSegments) {
   auto segment = baseSegment;
   segment.requiresMaskMix = wantsMaskMix;
   if (segment.nodeCount == 0) {
    continue;
   }
   const auto plan = ArtifactCore::PointwiseEffectFusion::makeComputePlan(
       "diligent", "rgba16f", stack.nodes(), segment,
       impl_->width_, impl_->height_);
   if (!plan.valid() || !impl_->blendPipeline_->applyPointwise(
           ctx, impl_->accum_.srv, impl_->temp_.uav,
           impl_->blendPipeline_->createPointwiseParameterBuffer(), plan,
           backgroundSRV, lutSRV, historySRV,
           wantsMaskMix ? impl_->adjustmentOriginal_.srv : nullptr,
           wantsMaskMix ? maskSRV : nullptr)) {
    return false;
   }
    std::swap(impl_->accum_, impl_->temp_);
    applied = true;
  }
  return applied;
}

bool RenderPipeline::applyEffectMaskComposite(
    IDeviceContext* ctx,
    ITextureView* effectSRV, ITextureView* sourceSRV,
    ITextureView* scratchUAV, ITextureView* outputUAV,
    const EffectMaskCompositeParams& params)
  {
   if (!ctx || !impl_->device_ || !effectSRV || !sourceSRV || !scratchUAV ||
       !outputUAV || scratchUAV == outputUAV ||
       impl_->width_ == 0 || impl_->height_ == 0) {
    return false;
   }

   // Nothing to blend through when the effect is fully mixed and unregioned:
   // the caller can keep the effect result as-is without a dispatch.
   const bool hasPrimaryMask =
       params.primaryMaskData != nullptr && params.primaryMaskWidth > 0 &&
       params.primaryMaskHeight > 0;
   const bool hasAdditionalMasks = params.additionalMaskCount > 0;
   if (!hasPrimaryMask && !hasAdditionalMasks && !params.regionEnabled &&
       params.mix >= 1.0f) {
    CopyTextureAttribs identity;
    identity.pSrcTexture = effectSRV->GetTexture();
    identity.SrcTextureTransitionMode =
        RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    identity.pDstTexture = outputUAV->GetTexture();
    identity.DstTextureTransitionMode =
        RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    ctx->CopyTexture(identity);
    return true;
   }

   // The primary mask is uploaded untouched at its own authored resolution,
   // because the shader stretches it. With no primary mask a 1x1 opaque white
   // texel stands in to keep the sample in bounds; the cbuffer then zeroes the
   // opacity so that sample cannot affect the result.
   Uint32 primaryWidth = hasPrimaryMask ? params.primaryMaskWidth : 1u;
   Uint32 primaryHeight = hasPrimaryMask ? params.primaryMaskHeight : 1u;
   if (primaryWidth == 0 || primaryHeight == 0) {
    return false;
   }

   // The additional masks are a SEPARATE upload: their product lives at the
   // surface resolution (they are authored 1:1 against it) and must never be
   // inverted along with an inverted primary. Allocated only when the effect
   // actually stacks several masks.
   auto& additionalCoverage = impl_->effectAdditionalMaskCoverage_;
   if (hasAdditionalMasks) {
    const std::size_t texelCount =
        static_cast<std::size_t>(impl_->width_) * impl_->height_;
    additionalCoverage.resize(texelCount * 4u);
    // Initialise RGB=0 / alpha=1 in one pass; the previous fill(0) plus a
    // second alpha-only pass walked the whole RGBA buffer twice per dispatch.
    for (std::size_t texel = 0; texel < texelCount; ++texel) {
     float* texelData = &additionalCoverage[texel * 4u];
     texelData[0] = 0.0f;
     texelData[1] = 0.0f;
     texelData[2] = 0.0f;
     texelData[3] = 1.0f;
    }
    for (Uint32 index = 0; index < params.additionalMaskCount; ++index) {
     const float* data = params.additionalMaskData[index];
     if (!data) {
      continue;
     }
     for (std::size_t texel = 0; texel < texelCount; ++texel) {
      additionalCoverage[texel * 4u + 3u] *= data[texel * 4u + 3u];
     }
    }
   }

   // The mask slot is allocated at the primary mask's own resolution rather
   // than at the surface size, because a mask may legitimately be a different
   // resolution and the shader stretches it. Reallocating on every dispatch
   // would be a per-frame cost, so only a real size change reallocates.
   if (impl_->effectMask_.texture) {
    const Diligent::TextureDesc maskDesc = impl_->effectMask_.texture->GetDesc();
    if (maskDesc.Width != primaryWidth || maskDesc.Height != primaryHeight) {
     impl_->effectMask_ = {};
    }
   }
   if (!impl_->effectMask_.texture) {
    if (!createTextureBundle(impl_->device_, primaryWidth, primaryHeight,
                                    TEX_FORMAT_RGBA32_FLOAT,
                                    BIND_SHADER_RESOURCE,
                                    "RenderPipeline.EffectMask",
                                    impl_->effectMask_)) {
     return false;
    }
   }
   if (!impl_->effectMask_.texture || !impl_->effectMask_.srv) {
    return false;
   }
   // The additional-mask product always matches the surface, so its slot is a
   // fixed bundle created once rather than a per-dispatch decision.
   if (hasAdditionalMasks && !impl_->effectAdditionalMask_.texture) {
    if (!createTextureBundle(impl_->device_, impl_->width_,
                                    impl_->height_, TEX_FORMAT_RGBA32_FLOAT,
                                    BIND_SHADER_RESOURCE,
                                    "RenderPipeline.EffectAdditionalMask",
                                    impl_->effectAdditionalMask_)) {
     return false;
    }
   }
   if (hasAdditionalMasks &&
       (!impl_->effectAdditionalMask_.texture ||
        !impl_->effectAdditionalMask_.srv)) {
    return false;
   }
   if (!impl_->effectMaskExecutor_) {
    impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
        ? impl_->screenSpaceGIContext_
        : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
    impl_->effectMaskExecutor_ =
        std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
    BufferDesc bufferDesc;
    bufferDesc.Name = "Composition Effect Mask Params";
    bufferDesc.Usage = USAGE_DYNAMIC;
    bufferDesc.Size = 48;
    bufferDesc.BindFlags = BIND_UNIFORM_BUFFER;
    bufferDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
    impl_->device_->CreateBuffer(bufferDesc, nullptr, &impl_->effectMaskParams_);
    static const ShaderResourceVariableDesc variables[] = {
        {SHADER_TYPE_COMPUTE, "EffectMaskParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_InputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_SourceTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_MaskTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_AdditionalMaskTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        {SHADER_TYPE_COMPUTE, "g_OutputTexture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
    ComputePipelineDesc desc;
    desc.name = "Composition Effect Mask Composite PSO";
    desc.shaderSource = kEffectMaskCompositeShader;
    desc.entryPoint = "EffectMaskCompositeCS";
    desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    desc.variables = variables;
    desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
    desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
    if (!impl_->effectMaskExecutor_->build(desc) ||
        !impl_->effectMaskExecutor_->createShaderResourceBinding(true) ||
        !impl_->effectMaskExecutor_->setBuffer("EffectMaskParams",
                                               impl_->effectMaskParams_)) {
     qWarning() << "[EffectMask] GPU shader/resource preparation failed";
     impl_->effectMaskExecutor_.reset();
     impl_->effectMaskParams_.Release();
     return false;
    }
   }
   // Upload the primary mask. The effect owns an ImageF32x4_RGBA whose data is
   // tightly packed RGBA32F, so the row stride is four floats. When there is no
   // primary mask (region or mix only) a 1x1 opaque white texel stands in, so
   // the shader's `alpha * opacity` term evaluates to 1 and leaves the coverage
   // governed by mix and region alone.
   static constexpr float kOpaqueWhite[4] = {1.0f, 1.0f, 1.0f, 1.0f};
   TextureSubResData subData{};
   subData.pData = hasPrimaryMask ? params.primaryMaskData : kOpaqueWhite;
   subData.Stride = static_cast<Uint64>(primaryWidth) * sizeof(float) * 4ull;
   const Box box(0, primaryWidth, 0, primaryHeight, 0, 1);
   ctx->UpdateTexture(impl_->effectMask_.texture, 0, 0, box, subData,
                      RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                      RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   if (hasAdditionalMasks) {
    TextureSubResData additionalData{};
    additionalData.pData = additionalCoverage.data();
    additionalData.Stride =
        static_cast<Uint64>(impl_->width_) * sizeof(float) * 4ull;
    const Box additionalBox(0, impl_->width_, 0, impl_->height_, 0, 1);
    ctx->UpdateTexture(impl_->effectAdditionalMask_.texture, 0, 0,
                       additionalBox, additionalData,
                       RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   }
   struct alignas(16) EffectMaskParams
   {
    float maskOpacity;
    float maskInverted;
    float mix;
    float regionEnabled;
    float hasAdditionalMask;
    float pad0;
    float pad1;
    float region[4];
   };
   void* mapped = nullptr;
   ctx->MapBuffer(impl_->effectMaskParams_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
   if (!mapped) return false;
   EffectMaskParams effectMask{};
   effectMask.maskOpacity =
       hasPrimaryMask ? std::clamp(params.maskOpacity, 0.0f, 1.0f) : 1.0f;
   effectMask.maskInverted = (hasPrimaryMask && params.maskInverted) ? 1.0f : 0.0f;
   effectMask.mix = std::clamp(params.mix, 0.0f, 1.0f);
   effectMask.regionEnabled = params.regionEnabled ? 1.0f : 0.0f;
   effectMask.hasAdditionalMask = hasAdditionalMasks ? 1.0f : 0.0f;
   effectMask.region[0] = params.regionX;
   effectMask.region[1] = params.regionY;
   effectMask.region[2] = params.regionWidth;
   effectMask.region[3] = params.regionHeight;
   std::memcpy(mapped, &effectMask, sizeof(effectMask));
   ctx->UnmapBuffer(impl_->effectMaskParams_, MAP_WRITE);
   if (!impl_->effectMaskExecutor_->setTextureView("g_InputTexture", effectSRV) ||
       !impl_->effectMaskExecutor_->setTextureView("g_SourceTexture", sourceSRV) ||
       !impl_->effectMaskExecutor_->setTextureView("g_MaskTexture",
                                                  impl_->effectMask_.srv) ||
       // With no additional masks the primary view is bound here as a neutral
       // placeholder; g_HasAdditionalMask keeps the shader from reading it.
       !impl_->effectMaskExecutor_->setTextureView(
           "g_AdditionalMaskTexture",
           hasAdditionalMasks ? impl_->effectAdditionalMask_.srv
                              : impl_->effectMask_.srv) ||
       !impl_->effectMaskExecutor_->setTextureView("g_OutputTexture", scratchUAV)) {
    return false;
   }
   impl_->effectMaskExecutor_->dispatch(
       ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
                impl_->width_, impl_->height_, 1, 8, 8, 1),
       RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
   CopyTextureAttribs copy;
   copy.pSrcTexture = scratchUAV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = outputUAV->GetTexture();
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return true;
  }

  ITextureView* RenderPipeline::snapshotForEffectMask(
    IDeviceContext* ctx, ITextureView* sourceSRV)
  {
   if (!ctx || !sourceSRV || !impl_->effectMaskSource_.texture ||
       !impl_->effectMaskSource_.uav || !impl_->effectMaskSource_.srv) {
    return nullptr;
   }
   CopyTextureAttribs copy;
   copy.pSrcTexture = sourceSRV->GetTexture();
   copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   copy.pDstTexture = impl_->effectMaskSource_.texture;
   copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
   ctx->CopyTexture(copy);
   return impl_->effectMaskSource_.srv;
  }

  bool RenderPipeline::foldAdjustmentBlend(
    IDeviceContext* ctx,
    ArtifactCore::LayerBlendPipeline* blendPipeline,
    ArtifactCore::BlendMode mode)
  {
  if (!ctx || !blendPipeline || mode == ArtifactCore::BlendMode::Normal) {
   // Nothing to fold: a Normal adjustment is already fully represented by the
   // pointwise result.
   return true;
  }
  if (!impl_->adjustmentOriginal_.texture || !impl_->adjustmentOriginal_.srv ||
      !impl_->adjustmentBlend_.texture || !impl_->adjustmentBlend_.uav) {
   return false;
  }

  // The blend reads the adjusted accumulation as the foreground and the
  // snapshotted original as the backdrop, so both must be live at dispatch.
  // adjustmentBlend_ is the dedicated output because accum_ and temp_ are
  // still needed by the caller afterwards.
  if (!blendPipeline->blend(ctx, impl_->accum_.srv,
                            impl_->adjustmentOriginal_.srv,
                            impl_->adjustmentBlend_.uav, mode, 1.0f)) {
   return false;
  }
  // Promote the fold result into the accumulation without disturbing temp_,
  // whose identity the surrounding layer loop still tracks.
  const Diligent::Box box(0, impl_->width_, 0, impl_->height_, 0, 1);
  Diligent::CopyTextureAttribs copyAttribs = {};
  copyAttribs.pSrcTexture = impl_->adjustmentBlend_.texture;
  copyAttribs.pSrcBox = &box;
  copyAttribs.SrcTextureTransitionMode =
      Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  copyAttribs.pDstTexture = impl_->accum_.texture;
  copyAttribs.DstTextureTransitionMode =
      Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
  ctx->CopyTexture(copyAttribs);
  return true;
 }

 bool RenderPipeline::ready() const
 {
 return impl_->device_ != nullptr && impl_->width_ > 0 && impl_->height_ > 0 &&
         impl_->accum_.texture && impl_->temp_.texture && impl_->layer_.texture &&
         impl_->layerFloat_.texture && impl_->matteAccum_.texture &&
         impl_->matteSources_[0].texture &&
         impl_->matteSources_[1].texture && impl_->matteSources_[2].texture &&
         impl_->accum_.srv && impl_->accum_.uav && impl_->accum_.rtv &&
         impl_->temp_.srv && impl_->temp_.uav && impl_->temp_.rtv &&
         impl_->layer_.srv && impl_->layer_.rtv &&
         impl_->layerFloat_.srv && impl_->layerFloat_.uav &&
         impl_->matteAccum_.srv && impl_->matteAccum_.uav &&
         impl_->matteSources_[0].srv &&
         impl_->matteSources_[1].srv &&
         impl_->matteSources_[2].srv &&
        (!impl_->auxiliaryRequest_.emission ||
         (impl_->emission_.texture && impl_->emission_.srv &&
          impl_->emission_.rtv)) &&
        (!impl_->auxiliaryRequest_.normal ||
         (impl_->normal_.texture && impl_->normal_.srv &&
          impl_->normal_.rtv)) &&
        (!impl_->auxiliaryRequest_.velocity ||
         (impl_->velocity_.texture && impl_->velocity_.srv &&
          impl_->velocity_.rtv)) &&
        (!impl_->auxiliaryRequest_.motionBlurScratch ||
         (impl_->auxiliaryRequest_.velocity &&
          impl_->motionBlurScratch_[0].texture &&
          impl_->motionBlurScratch_[0].srv &&
          impl_->motionBlurScratch_[0].uav &&
          impl_->motionBlurScratch_[1].texture &&
          impl_->motionBlurScratch_[1].srv &&
          impl_->motionBlurScratch_[1].uav)) &&
        (!impl_->auxiliaryRequest_.objectId ||
         (impl_->objectId_.texture && impl_->objectId_.srv &&
          impl_->objectId_.rtv)) &&
        (!impl_->auxiliaryRequest_.materialId ||
         (impl_->materialId_.texture && impl_->materialId_.srv &&
          impl_->materialId_.rtv)) &&
        (!impl_->auxiliaryRequest_.albedo ||
         (impl_->albedo_.texture && impl_->albedo_.srv &&
          impl_->albedo_.rtv)) &&
        (!impl_->auxiliaryRequest_.position ||
         (impl_->position_.texture && impl_->position_.srv &&
          impl_->position_.rtv)) &&
        (!impl_->auxiliaryRequest_.uv ||
         (impl_->uv_.texture && impl_->uv_.srv &&
          impl_->uv_.rtv));
 }

 bool RenderPipeline::renderComposition(
  IDeviceContext* ctx,
  const std::vector<ArtifactAbstractLayerPtr>& layers,
  int64_t currentFrame,
  ITextureView* outputRTV,
  const RenderROI& renderROI)
 {
  if (!ctx || !outputRTV || !ready())
  {
   return false;
  }

  // The controller currently owns the actual layer draw/blend loop.
  // Keep this entry point available for future consolidation.
  (void)layers;
  (void)currentFrame;
  const float clearColor[] = {0.0f, 0.0f, 0.0f, 0.0f};
  ctx->SetRenderTargets(1, &outputRTV, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  ctx->ClearRenderTarget(outputRTV, clearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  // P0-3b.2: when the controller passes a non-empty RenderROI, propagate
  // it as a hardware scissor so subsequent draw calls are clipped to the
  // region. Empty ROI = full-frame (no scissor override). The render
  // target dimensions come from impl_->width_/height_ which the
  // controller keeps in sync with the active viewport.
  if (!renderROI.isEmpty() && impl_->width_ > 0 && impl_->height_ > 0) {
    const Rect scissor{
        static_cast<Int32>(std::lround(renderROI.x())),
        static_cast<Int32>(std::lround(renderROI.y())),
        static_cast<Int32>(std::lround(renderROI.x() + renderROI.width())),
        static_cast<Int32>(std::lround(renderROI.y() + renderROI.height()))};
    ctx->SetScissorRects(1, &scissor, impl_->width_, impl_->height_);
  }
  return true;
 }

 ITextureView* RenderPipeline::accumSRV() const { return impl_->accum_.srv; }
 ITextureView* RenderPipeline::accumUAV() const { return impl_->accum_.uav; }
 ITextureView* RenderPipeline::accumRTV() const { return impl_->accum_.rtv; }
 ITextureView* RenderPipeline::tempSRV() const { return impl_->temp_.srv; }
 ITextureView* RenderPipeline::tempUAV() const { return impl_->temp_.uav; }
 ITextureView* RenderPipeline::tempRTV() const { return impl_->temp_.rtv; }
 ITextureView* RenderPipeline::layerSRV() const { return impl_->layer_.srv; }
 ITextureView* RenderPipeline::layerUAV() const { return impl_->layer_.uav; }
 ITextureView* RenderPipeline::layerRTV() const { return impl_->layer_.rtv; }
ITextureView* RenderPipeline::layerFloatSRV() const { return impl_->layerFloat_.srv; }
ITextureView* RenderPipeline::layerFloatUAV() const { return impl_->layerFloat_.uav; }
ITextureView* RenderPipeline::matteAccumSRV() const { return impl_->matteAccum_.srv; }
ITextureView* RenderPipeline::matteAccumUAV() const { return impl_->matteAccum_.uav; }
ITextureView* RenderPipeline::matteSourceSRV() const {
 return impl_->matteSources_[0].srv;
}
ITextureView* RenderPipeline::matteSourceSRV(int index) const {
 if (index < 0 || index >= static_cast<int>(impl_->matteSources_.size())) {
  return nullptr;
 }
 return impl_->matteSources_[static_cast<size_t>(index)].srv;
}
ITextureView* RenderPipeline::emissionSRV() const { return impl_->emission_.srv; }
ITextureView* RenderPipeline::emissionRTV() const { return impl_->emission_.rtv; }
bool RenderPipeline::hasEmissionTarget() const { return impl_->auxiliaryRequest_.emission && impl_->emission_.texture; }
ITextureView* RenderPipeline::normalSRV() const { return impl_->normal_.srv; }
ITextureView* RenderPipeline::normalRTV() const { return impl_->normal_.rtv; }
bool RenderPipeline::hasNormalTarget() const { return impl_->auxiliaryRequest_.normal && impl_->normal_.texture; }
ITextureView* RenderPipeline::velocitySRV() const { return impl_->velocity_.srv; }
ITextureView* RenderPipeline::velocityRTV() const { return impl_->velocity_.rtv; }
bool RenderPipeline::hasVelocityTarget() const { return impl_->auxiliaryRequest_.velocity && impl_->velocity_.texture; }
ITextureView* RenderPipeline::motionBlurScratchSRV(unsigned index) const {
  return impl_->auxiliaryRequest_.motionBlurScratch && index < 2
      ? impl_->motionBlurScratch_[index].srv : nullptr;
}
ITextureView* RenderPipeline::motionBlurScratchUAV(unsigned index) const {
  return impl_->auxiliaryRequest_.motionBlurScratch && index < 2
      ? impl_->motionBlurScratch_[index].uav : nullptr;
}
bool RenderPipeline::hasMotionBlurScratch() const {
  return impl_->auxiliaryRequest_.motionBlurScratch &&
      impl_->motionBlurScratch_[0].texture &&
      impl_->motionBlurScratch_[1].texture;
}
ITextureView* RenderPipeline::objectIdSRV() const { return impl_->objectId_.srv; }
ITextureView* RenderPipeline::objectIdRTV() const { return impl_->objectId_.rtv; }
bool RenderPipeline::hasObjectIdTarget() const { return impl_->auxiliaryRequest_.objectId && impl_->objectId_.texture; }
ITextureView* RenderPipeline::materialIdSRV() const { return impl_->materialId_.srv; }
ITextureView* RenderPipeline::materialIdRTV() const { return impl_->materialId_.rtv; }
bool RenderPipeline::hasMaterialIdTarget() const { return impl_->auxiliaryRequest_.materialId && impl_->materialId_.texture; }
 ITextureView* RenderPipeline::albedoSRV() const { return impl_->albedo_.srv; }
 ITextureView* RenderPipeline::albedoRTV() const { return impl_->albedo_.rtv; }
 bool RenderPipeline::hasAlbedoTarget() const { return impl_->auxiliaryRequest_.albedo && impl_->albedo_.texture; }
 ITextureView* RenderPipeline::positionSRV() const { return impl_->position_.srv; }
 ITextureView* RenderPipeline::positionRTV() const { return impl_->position_.rtv; }
 bool RenderPipeline::hasPositionTarget() const { return impl_->auxiliaryRequest_.position && impl_->position_.texture; }
 ITextureView* RenderPipeline::uvSRV() const { return impl_->uv_.srv; }
 ITextureView* RenderPipeline::uvRTV() const { return impl_->uv_.rtv; }
 bool RenderPipeline::hasUvTarget() const { return impl_->auxiliaryRequest_.uv && impl_->uv_.texture; }
ITextureView* RenderPipeline::transitionLeftSRV() const {
 return impl_->timelineTransitionTargets_[0].srv;
}
ITextureView* RenderPipeline::transitionLeftUAV() const {
 return impl_->timelineTransitionTargets_[0].uav;
}
ITextureView* RenderPipeline::transitionLeftRTV() const {
 return impl_->timelineTransitionTargets_[0].rtv;
}
ITextureView* RenderPipeline::transitionRightSRV() const {
 return impl_->timelineTransitionTargets_[1].srv;
}
ITextureView* RenderPipeline::transitionRightUAV() const {
 return impl_->timelineTransitionTargets_[1].uav;
}
ITextureView* RenderPipeline::transitionRightRTV() const {
 return impl_->timelineTransitionTargets_[1].rtv;
}
ITextureView* RenderPipeline::transitionOutputSRV() const {
 return impl_->timelineTransitionTargets_[2].srv;
}
ITextureView* RenderPipeline::transitionOutputUAV() const {
 return impl_->timelineTransitionTargets_[2].uav;
}
ITextureView* RenderPipeline::transitionOutputRTV() const {
 return impl_->timelineTransitionTargets_[2].rtv;
}
bool RenderPipeline::hasTimelineTransitionTargets() const {
 return impl_->auxiliaryRequest_.timelineTransition &&
        impl_->timelineTransitionTargets_[0].texture &&
        impl_->timelineTransitionTargets_[1].texture &&
        impl_->timelineTransitionTargets_[2].texture;
}
GlobalIlluminationInputs RenderPipeline::globalIlluminationInputs(
    ITextureView* depthSRV) const
{
 GlobalIlluminationInputs inputs;
 inputs.depth = depthSRV;
 inputs.normal = normalSRV();
 inputs.albedo = albedoSRV();
 inputs.velocity = velocitySRV();
 inputs.emission = emissionSRV();
 return inputs;
}
bool RenderPipeline::dispatchScreenSpaceGlobalIllumination(
    IDeviceContext* ctx,
    const GlobalIlluminationInputs& inputs,
    float resolutionScale,
    Uint32 raySteps,
    float intensity,
    float depthThickness,
    bool temporalAccumulation,
    bool denoise)
{
 if (!ctx || !impl_->device_ || !inputs.validForScreenSpace() ||
     impl_->width_ == 0 || impl_->height_ == 0) {
  return false;
 }

 const float safeScale = std::clamp(resolutionScale, 0.25f, 1.0f);
 const Uint32 outputWidth = std::max(
     1u, static_cast<Uint32>(std::ceil(impl_->width_ * safeScale)));
 const Uint32 outputHeight = std::max(
     1u, static_cast<Uint32>(std::ceil(impl_->height_ * safeScale)));

 if (!impl_->screenSpaceGI_.texture ||
     impl_->screenSpaceGI_.texture->GetDesc().Width != outputWidth ||
     impl_->screenSpaceGI_.texture->GetDesc().Height != outputHeight) {
  if (!createTextureBundle(impl_->device_, outputWidth, outputHeight,
                           TEX_FORMAT_RGBA16_FLOAT,
                           BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.ScreenSpaceGI",
                           impl_->screenSpaceGI_)) {
   return false;
  }
  impl_->screenSpaceGIHistoryValid_ = false;
 }

 for (auto& history : impl_->screenSpaceGIHistory_) {
  if (!history.texture || history.texture->GetDesc().Width != outputWidth ||
      history.texture->GetDesc().Height != outputHeight) {
   if (!createTextureBundle(impl_->device_, outputWidth, outputHeight,
                            TEX_FORMAT_RGBA16_FLOAT,
                            BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                            "RenderPipeline.ScreenSpaceGIHistory",
                            history)) {
    return false;
   }
   impl_->screenSpaceGIHistoryValid_ = false;
  }
 }

 if (!impl_->screenSpaceGIExecutor_) {
  impl_->screenSpaceGIContext_ =
      ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
  impl_->screenSpaceGIExecutor_ =
      std::make_unique<ArtifactCore::ComputeExecutor>(
          *impl_->screenSpaceGIContext_);

  BufferDesc paramsDesc;
  paramsDesc.Name = "ScreenSpaceGI Params";
  paramsDesc.Usage = USAGE_DYNAMIC;
  paramsDesc.Size = sizeof(ScreenSpaceGlobalIlluminationParams);
  paramsDesc.BindFlags = BIND_UNIFORM_BUFFER;
  paramsDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
  impl_->device_->CreateBuffer(paramsDesc, nullptr,
                               &impl_->screenSpaceGIParams_);

  static const ShaderResourceVariableDesc variables[] = {
      {SHADER_TYPE_COMPUTE, "SSGIParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Depth", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Normal", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Albedo", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_Output", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
  };
  ArtifactCore::ComputePipelineDesc desc;
  desc.name = "ScreenSpaceGI PSO";
  desc.shaderSource = kScreenSpaceGlobalIlluminationShader;
  desc.entryPoint = "ScreenSpaceGICS";
  desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
  desc.variables = variables;
  desc.variableCount = static_cast<Uint32>(
      sizeof(variables) / sizeof(variables[0]));
  desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  if (!impl_->screenSpaceGIParams_ ||
      !impl_->screenSpaceGIExecutor_->build(desc) ||
      !impl_->screenSpaceGIExecutor_->createShaderResourceBinding(true)) {
   impl_->screenSpaceGIExecutor_.reset();
   impl_->screenSpaceGIContext_.reset();
   impl_->screenSpaceGIParams_.Release();
   return false;
  }

  impl_->screenSpaceGIResolveExecutor_ =
      std::make_unique<ArtifactCore::ComputeExecutor>(
          *impl_->screenSpaceGIContext_);
  BufferDesc resolveParamsDesc;
  resolveParamsDesc.Name = "ScreenSpaceGI Resolve Params";
  resolveParamsDesc.Usage = USAGE_DYNAMIC;
  resolveParamsDesc.Size =
      sizeof(ScreenSpaceGlobalIlluminationResolveParams);
  resolveParamsDesc.BindFlags = BIND_UNIFORM_BUFFER;
  resolveParamsDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
  impl_->device_->CreateBuffer(resolveParamsDesc, nullptr,
                               &impl_->screenSpaceGIResolveParams_);
  static const ShaderResourceVariableDesc resolveVariables[] = {
      {SHADER_TYPE_COMPUTE, "SSGIResolveParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_RawGI", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_HistoryGI", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_ResolveDepth", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_ResolveNormal", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_ResolveVelocity", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_ResolvedGI", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
  };
  ArtifactCore::ComputePipelineDesc resolveDesc;
  resolveDesc.name = "ScreenSpaceGI Resolve PSO";
  resolveDesc.shaderSource = kScreenSpaceGlobalIlluminationResolveShader;
  resolveDesc.entryPoint = "ScreenSpaceGIResolveCS";
  resolveDesc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
  resolveDesc.variables = resolveVariables;
  resolveDesc.variableCount = static_cast<Uint32>(
      sizeof(resolveVariables) / sizeof(resolveVariables[0]));
  resolveDesc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  if (!impl_->screenSpaceGIResolveParams_ ||
      !impl_->screenSpaceGIResolveExecutor_->build(resolveDesc) ||
      !impl_->screenSpaceGIResolveExecutor_->createShaderResourceBinding(true)) {
   impl_->screenSpaceGIResolveExecutor_.reset();
   impl_->screenSpaceGIResolveParams_.Release();
   impl_->screenSpaceGIExecutor_.reset();
   impl_->screenSpaceGIParams_.Release();
   impl_->screenSpaceGIContext_.reset();
   return false;
  }
 }

 ScreenSpaceGlobalIlluminationParams params;
 params.inputWidth = impl_->width_;
 params.inputHeight = impl_->height_;
 params.outputWidth = outputWidth;
 params.outputHeight = outputHeight;
 params.raySteps = std::clamp(raySteps, 1u, 24u);
 params.intensity = std::clamp(intensity, 0.0f, 8.0f);
 params.depthThickness = std::clamp(depthThickness, 0.0001f, 1.0f);
 params.radiusPixels = 32.0f * safeScale;

 void* mappedParams = nullptr;
 ctx->MapBuffer(impl_->screenSpaceGIParams_, MAP_WRITE,
                MAP_FLAG_DISCARD, mappedParams);
 if (!mappedParams) {
  return false;
 }
 std::memcpy(mappedParams, &params, sizeof(params));
 ctx->UnmapBuffer(impl_->screenSpaceGIParams_, MAP_WRITE);

 auto& executor = *impl_->screenSpaceGIExecutor_;
 if (!executor.setBuffer("SSGIParams", impl_->screenSpaceGIParams_) ||
     !executor.setTextureView("g_Depth", inputs.depth) ||
     !executor.setTextureView("g_Normal", inputs.normal) ||
     !executor.setTextureView("g_Albedo", inputs.albedo) ||
     !executor.setTextureView("g_Output", impl_->screenSpaceGI_.uav)) {
  return false;
 }

 const auto dispatch = ArtifactCore::ComputeExecutor::makeDispatchAttribs(
     outputWidth, outputHeight, 1, 8, 8, 1);
 executor.dispatch(ctx, dispatch,
                   RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

 const Uint32 writeIndex = impl_->screenSpaceGIHistoryWriteIndex_;
 const Uint32 readIndex = 1u - writeIndex;
 ScreenSpaceGlobalIlluminationResolveParams resolveParams;
 resolveParams.inputWidth = impl_->width_;
 resolveParams.inputHeight = impl_->height_;
 resolveParams.outputWidth = outputWidth;
 resolveParams.outputHeight = outputHeight;
 resolveParams.historyValid = impl_->screenSpaceGIHistoryValid_ ? 1u : 0u;
 resolveParams.temporalEnabled =
     temporalAccumulation && inputs.validForTemporalReuse() ? 1u : 0u;
 resolveParams.denoiseEnabled = denoise ? 1u : 0u;
 resolveParams.historyWeight = 0.9f;
 resolveParams.depthSigma = params.depthThickness;
 resolveParams.normalSigma = 16.0f;
 resolveParams.velocityScale = 1.0f;

 void* mappedResolveParams = nullptr;
 ctx->MapBuffer(impl_->screenSpaceGIResolveParams_, MAP_WRITE,
                MAP_FLAG_DISCARD, mappedResolveParams);
 if (!mappedResolveParams) {
  return false;
 }
 std::memcpy(mappedResolveParams, &resolveParams, sizeof(resolveParams));
 ctx->UnmapBuffer(impl_->screenSpaceGIResolveParams_, MAP_WRITE);

 auto& resolveExecutor = *impl_->screenSpaceGIResolveExecutor_;
 if (!resolveExecutor.setBuffer("SSGIResolveParams",
                                impl_->screenSpaceGIResolveParams_) ||
     !resolveExecutor.setTextureView("g_RawGI", impl_->screenSpaceGI_.srv) ||
     !resolveExecutor.setTextureView(
         "g_HistoryGI", impl_->screenSpaceGIHistory_[readIndex].srv) ||
     !resolveExecutor.setTextureView("g_ResolveDepth", inputs.depth) ||
     !resolveExecutor.setTextureView("g_ResolveNormal", inputs.normal) ||
     !resolveExecutor.setTextureView(
         "g_ResolveVelocity",
         inputs.velocity ? inputs.velocity : inputs.normal) ||
     !resolveExecutor.setTextureView(
         "g_ResolvedGI", impl_->screenSpaceGIHistory_[writeIndex].uav)) {
  return false;
 }
 resolveExecutor.dispatch(ctx, dispatch,
                          RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 impl_->screenSpaceGIHistoryWriteIndex_ = readIndex;
 impl_->screenSpaceGIHistoryValid_ = true;
 return true;
}
bool RenderPipeline::applyScreenSpaceAmbientOcclusion(
    IDeviceContext* ctx, ITextureView* sourceColor,
    ITextureView* destinationColor, ITextureView* aoMask)
{
 if (!ctx || !impl_->device_ || !sourceColor || !destinationColor || !aoMask ||
     sourceColor == destinationColor || impl_->width_ == 0 || impl_->height_ == 0) {
  return false;
 }
 if (!impl_->screenSpaceAOCompositeExecutor_) {
  impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
      ? impl_->screenSpaceGIContext_
      : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
  impl_->screenSpaceAOCompositeExecutor_ =
      std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
  static const ShaderResourceVariableDesc variables[] = {
      {SHADER_TYPE_COMPUTE, "g_SourceColor", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_AOMask", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_DestinationColor", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
  };
  ArtifactCore::ComputePipelineDesc desc;
  desc.name = "ScreenSpace AO Composite PSO";
  desc.shaderSource = kScreenSpaceAOCompositeShader;
  desc.entryPoint = "ScreenSpaceAOCompositeCS";
  desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
  desc.variables = variables;
  desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
  desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  if (!impl_->screenSpaceAOCompositeExecutor_->build(desc) ||
      !impl_->screenSpaceAOCompositeExecutor_->createShaderResourceBinding(true)) {
   impl_->screenSpaceAOCompositeExecutor_.reset();
   return false;
  }
 }
 auto& executor = *impl_->screenSpaceAOCompositeExecutor_;
 if (!executor.setTextureView("g_SourceColor", sourceColor) ||
     !executor.setTextureView("g_AOMask", aoMask) ||
     !executor.setTextureView("g_DestinationColor", destinationColor)) {
  return false;
 }
 executor.dispatch(ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
     impl_->width_, impl_->height_, 1, 8, 8, 1),
     RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 return true;
}
bool RenderPipeline::prepareFastApproximateAntiAliasing(IDeviceContext* ctx)
{
 if (!ctx || !impl_->device_ || impl_->width_ == 0 || impl_->height_ == 0) {
  return false;
 }
 if (!impl_->fastApproximateAntiAliasingExecutor_) {
  impl_->screenSpaceGIContext_ = impl_->screenSpaceGIContext_
      ? impl_->screenSpaceGIContext_
      : ArtifactCore::makeShared<GpuContext>(impl_->device_, ctx);
  impl_->fastApproximateAntiAliasingExecutor_ =
      std::make_unique<ArtifactCore::ComputeExecutor>(*impl_->screenSpaceGIContext_);
  static const ShaderResourceVariableDesc variables[] = {
      {SHADER_TYPE_COMPUTE, "g_SourceColor", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
      {SHADER_TYPE_COMPUTE, "g_DestinationColor", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
  };
  ArtifactCore::ComputePipelineDesc desc;
  desc.name = "Composition FXAA PSO";
  desc.shaderSource = kFastApproximateAntiAliasingShader;
  desc.entryPoint = "FastApproximateAntiAliasingCS";
  desc.sourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
  desc.variables = variables;
  desc.variableCount = static_cast<Uint32>(sizeof(variables) / sizeof(variables[0]));
  desc.defaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC;
  if (!impl_->fastApproximateAntiAliasingExecutor_->build(desc) ||
      !impl_->fastApproximateAntiAliasingExecutor_->createShaderResourceBinding(true)) {
   impl_->fastApproximateAntiAliasingExecutor_.reset();
   return false;
  }
 }
 return impl_->fastApproximateAntiAliasingExecutor_ != nullptr;
}

bool RenderPipeline::applyFastApproximateAntiAliasing(
    IDeviceContext* ctx, ITextureView* sourceColor,
    ITextureView* destinationColor)
{
 if (!ctx || !sourceColor || !destinationColor || sourceColor == destinationColor ||
     !prepareFastApproximateAntiAliasing(ctx)) {
  return false;
 }
 auto& executor = *impl_->fastApproximateAntiAliasingExecutor_;
 if (!executor.setTextureView("g_SourceColor", sourceColor) ||
     !executor.setTextureView("g_DestinationColor", destinationColor)) {
  return false;
 }
 executor.dispatch(ctx, ArtifactCore::ComputeExecutor::makeDispatchAttribs(
     impl_->width_, impl_->height_, 1, 8, 8, 1),
     RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
 return true;
}
ITextureView* RenderPipeline::screenSpaceGlobalIlluminationSRV() const
{
 if (impl_->screenSpaceGIHistoryValid_) {
  const Uint32 latestIndex = 1u - impl_->screenSpaceGIHistoryWriteIndex_;
  return impl_->screenSpaceGIHistory_[latestIndex].srv;
 }
 return impl_->screenSpaceGI_.srv;
}
void RenderPipeline::resetScreenSpaceGlobalIlluminationHistory()
{
 impl_->screenSpaceGIHistoryValid_ = false;
 impl_->screenSpaceGIHistoryWriteIndex_ = 0;
}

// ---------------------------------------------------------------------------
// GPU-resident temporal effect history
// ---------------------------------------------------------------------------

// Stable per-layer key from a layer id, used to index the fixed slot pool.
std::uint32_t RenderPipeline::temporalLayerKey(const QString& layerId)
{
 std::uint32_t seed = 2166136261u;
 for (const QChar c : layerId) {
  seed ^= static_cast<std::uint32_t>(c.unicode());
  seed *= 16777619u;
 }
 // 0 marks "free" in the pool, so never hand it out as a real key.
 return seed == 0u ? 1u : seed;
}

bool RenderPipeline::ensureLayerHistoryStorage()
{
 for (auto& slot : impl_->layerHistory_) {
  if (slot.used) continue;
  for (Uint32 i = 0; i < 2; ++i) {
   if (!createTextureBundle(impl_->device_, impl_->width_, impl_->height_,
                            TEX_FORMAT_RGBA16_FLOAT,
                            BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                            "RenderPipeline.LayerTemporalHistory",
                            slot.frame[i])) {
    return false;
   }
  }
  slot.valid = false;
  slot.writeIndex = 0;
  slot.lastRenderedFrame = 0;
 }
 return true;
}

bool RenderPipeline::recordLayerFrame(IDeviceContext* ctx,
                                      std::uint32_t layerKey,
                                      std::int64_t frame,
                                      ITextureView* sourceSRV)
{
  if (!ctx || layerKey == 0 || !sourceSRV || impl_->width_ == 0 ||
      impl_->height_ == 0) {
    return false;
 }
 if (!ensureLayerHistoryStorage()) {
  return false;
 }

 // Fixed pool: find this layer's slot, else take a free one.  A full pool is
 // a bounded backpressure condition and is reported as failure so the caller
 // falls back to the CPU history path; it never grows the allocation.
  Impl::LayerHistorySlot* target = nullptr;
 for (auto& slot : impl_->layerHistory_) {
  if (slot.used && slot.key == layerKey) {
   target = &slot;
   break;
  }
 }
 if (!target) {
  for (auto& slot : impl_->layerHistory_) {
   if (!slot.used) {
    // A free slot keeps its key clear so a lookup by key can never match it.
    slot.used = true;
    slot.key = layerKey;
    target = &slot;
    break;
   }
  }
 }
 if (!target) {
  // Pool exhausted: bounded backpressure. Report it so the caller falls back
  // to the CPU history path instead of allocating a slot on demand.
  return false;
 }

 // A discontinuous jump (seek, reverse, edit) means the retained frame is not
 // a neighbour of `frame`; drop it instead of letting a later effect blend
 // against an unrelated image.
 if (target->valid && frame != target->lastRenderedFrame + 1) {
  target->valid = false;
 }

 // Write into the slot that is NOT the one being read this frame, so a
 // temporal effect can sample the previous frame while we record this one.
 const Uint32 writeIndex = 1u - target->writeIndex;
 CopyTextureAttribs copy;
 copy.pSrcTexture = sourceSRV->GetTexture();
 copy.SrcTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
 copy.pDstTexture = target->frame[writeIndex].texture;
 copy.DstTextureTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
 ctx->CopyTexture(copy);

 target->writeIndex = writeIndex;
 target->lastRenderedFrame = frame;
 target->valid = true;
 return true;
}

bool RenderPipeline::layerHistoryView(std::uint32_t layerKey,
                                      std::int64_t currentFrame,
                                      ITextureView** outSRV)
{
 if (outSRV) {
  *outSRV = nullptr;
 }
 if (layerKey == 0 || !outSRV) {
  return false;
 }

 for (const auto& slot : impl_->layerHistory_) {
  if (!slot.used || slot.key != layerKey) {
   continue;
  }
  // Only the immediately preceding frame is a valid neighbour.  Anything else
  // (cold start, seek, a multi-frame jump) is reported invalid so the effect
  // degrades instead of blending a distant frame.
  if (!slot.valid || slot.lastRenderedFrame != currentFrame - 1) {
   return false;
  }
  const Uint32 readIndex = 1u - slot.writeIndex;
  const auto& bundle = slot.frame[readIndex];
  if (!bundle.srv) {
   return false;
  }
  *outSRV = bundle.srv;
  return true;
 }

 return false;
}

void RenderPipeline::invalidateLayerHistory(std::uint32_t layerKey)
{
 for (auto& slot : impl_->layerHistory_) {
  if (slot.used && slot.key == layerKey) {
   // Release the slot so the pool is not permanently consumed by a layer that
   // no longer needs history; its textures stay allocated for reuse.
   slot.valid = false;
   slot.used = false;
   slot.key = 0;
   return;
  }
 }
}

void RenderPipeline::invalidateAllLayerHistory()
{
 for (auto& slot : impl_->layerHistory_) {
  slot.valid = false;
  slot.used = false;
  slot.key = 0;
 }
}

Uint32 RenderPipeline::screenSpaceGlobalIlluminationWidth() const
{
 return impl_->screenSpaceGI_.texture
            ? impl_->screenSpaceGI_.texture->GetDesc().Width
            : 0;
}
Uint32 RenderPipeline::screenSpaceGlobalIlluminationHeight() const
{
 return impl_->screenSpaceGI_.texture
            ? impl_->screenSpaceGI_.texture->GetDesc().Height
            : 0;
}
bool RenderPipeline::updateMatteSourceFromData(IDeviceContext* ctx,
                                               const void* data,
                                               Uint32 width,
                                               Uint32 height,
                                               Uint32 rowStride)
{
 return updateMatteSourceFromData(ctx, 0, data, width, height, rowStride);
}

bool RenderPipeline::updateMatteSourceFromData(IDeviceContext* ctx,
                                               int index,
                                               const void* data,
                                               Uint32 width,
                                               Uint32 height,
                                               Uint32 rowStride)
 {
  if (!ctx || !data || index < 0 ||
      index >= static_cast<int>(impl_->matteSources_.size())) return false;
  auto& matteSource = impl_->matteSources_[static_cast<size_t>(index)];
  if (!matteSource.texture) return false;
  if (width == 0 || height == 0) return false;

  const auto& texDesc = matteSource.texture->GetDesc();
  if (texDesc.Width != width || texDesc.Height != height) {
   if (!createTextureBundle(impl_->device_, width, height,
                            TEX_FORMAT_RGBA8_UNORM,
                            BIND_SHADER_RESOURCE,
                            "RenderPipeline.MatteSource", matteSource))
   {
    qWarning() << "[RenderPipeline] Matte source reallocation failed";
    return false;
   }
  }

  Box dstBox = {};
  dstBox.MinX = 0; dstBox.MaxX = width;
  dstBox.MinY = 0; dstBox.MaxY = height;
  dstBox.MinZ = 0; dstBox.MaxZ = 1;

  TextureSubResData subRes = {};
  subRes.pData = data;
  subRes.Stride = rowStride;

  ctx->UpdateTexture(matteSource.texture, 0, 0, dstBox, subRes,
                     RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                     RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
  return true;
 }
 Uint32 RenderPipeline::width() const { return impl_->width_; }
 Uint32 RenderPipeline::height() const { return impl_->height_; }

 void RenderPipeline::swapAccumAndTemp()
 {
  std::swap(impl_->accum_, impl_->temp_);
 }

bool RenderPipeline::createTextures(IRenderDevice* device,
                                    Uint32 width,
                                    Uint32 height,
                                    TEXTURE_FORMAT format,
                                    AuxiliaryTargetRequest request)
 {
  if (!createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.Accum", impl_->accum_))
  {
   return false;
  }
  if (!createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.Temp", impl_->temp_))
  {
   return false;
  }
  BIND_FLAGS layerBindFlags = BIND_RENDER_TARGET | BIND_SHADER_RESOURCE;
  if (request.hdrLayerRaster) {
   layerBindFlags |= BIND_UNORDERED_ACCESS;
  }
  if (!createTextureBundle(device, width, height,
                           request.hdrLayerRaster ? format : RenderConfig::MainRTVFormat,
                           layerBindFlags,
                           "RenderPipeline.Layer", impl_->layer_))
  {
   return false;
  }
  // Adjustment-layer reference copy. Allocated unconditionally: it is a single
  // composition-sized RGBA16F target, and allocating it lazily would introduce
  // a per-frame resource check on the adjustment path.
  if (!createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.AdjustmentOriginal", impl_->adjustmentOriginal_))
  {
   return false;
  }
  if (!createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.AdjustmentBlend", impl_->adjustmentBlend_))
  {
   return false;
  }
  if (!createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.EffectMaskSource", impl_->effectMaskSource_))
  {
   return false;
  }
  if (!createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.LayerFloat", impl_->layerFloat_))
  {
   return false;
  }
  if (request.timelineTransition) {
   constexpr const char* targetNames[] = {
       "RenderPipeline.TimelineTransitionLeft",
       "RenderPipeline.TimelineTransitionRight",
       "RenderPipeline.TimelineTransitionOutput"};
   for (size_t index = 0;
        index < impl_->timelineTransitionTargets_.size(); ++index) {
    if (!createTextureBundle(
            device, width, height, format,
            BIND_RENDER_TARGET | BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
            targetNames[index], impl_->timelineTransitionTargets_[index])) {
     return false;
    }
   }
  }
  if (!createTextureBundle(device, width, height, format,
                           BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                           "RenderPipeline.MatteAccum", impl_->matteAccum_))
  {
   return false;
  }

  // Matte source: 8-bit RGBA (non-sRGB) for CPU-uploaded matte source layer content.
  // Non-sRGB format preserves QImage byte values as-is for correct luma calculation.
  for (size_t matteIndex = 0; matteIndex < impl_->matteSources_.size();
       ++matteIndex) {
   if (!createTextureBundle(device, width, height, TEX_FORMAT_RGBA8_UNORM,
                            BIND_SHADER_RESOURCE,
                            "RenderPipeline.MatteSource",
                            impl_->matteSources_[matteIndex])) {
    return false;
   }
  }

  if (request.emission &&
      !createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.Emission", impl_->emission_))
  {
   return false;
  }
  if (request.normal &&
      !createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.Normal", impl_->normal_))
  {
   return false;
  }
  if (request.velocity &&
      !createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.Velocity", impl_->velocity_))
  {
   return false;
  }
  if (request.motionBlurScratch) {
   for (size_t index = 0; index < impl_->motionBlurScratch_.size(); ++index) {
    const char* name = index == 0
        ? "RenderPipeline.MotionBlurCandidateA"
        : "RenderPipeline.MotionBlurCandidateB";
    constexpr Uint32 candidateTileSize = 8;
    const Uint32 candidateWidth = width / candidateTileSize +
        (width % candidateTileSize != 0 ? 1u : 0u);
    const Uint32 candidateHeight = height / candidateTileSize +
        (height % candidateTileSize != 0 ? 1u : 0u);
    if (!createTextureBundle(device, candidateWidth, candidateHeight,
                             TEX_FORMAT_RGBA32_UINT,
                             BIND_SHADER_RESOURCE | BIND_UNORDERED_ACCESS,
                             name, impl_->motionBlurScratch_[index])) {
     return false;
    }
   }
  }
  // Cryptomatte IDs are encoded as full uint32 payloads in float bits.
  // RGBA16F would quantize those payloads, so keep these AOVs at 32-bit
  // precision on every Diligent backend.
  if (request.objectId &&
      !createTextureBundle(device, width, height, TEX_FORMAT_RGBA32_FLOAT,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.ObjectId", impl_->objectId_))
  {
   return false;
  }
  if (request.materialId &&
      !createTextureBundle(device, width, height, TEX_FORMAT_RGBA32_FLOAT,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.MaterialId", impl_->materialId_))
  {
   return false;
  }
  if (request.albedo &&
      !createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.Albedo", impl_->albedo_))
  {
   return false;
  }
  // Position/UV hold raw (unencoded) values; keep the same float format as
  // the other color-like AOV targets.
  if (request.position &&
      !createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.Position", impl_->position_))
  {
   return false;
  }
  if (request.uv &&
      !createTextureBundle(device, width, height, format,
                           BIND_RENDER_TARGET | BIND_SHADER_RESOURCE,
                           "RenderPipeline.UV", impl_->uv_))
  {
   return false;
  }

  return true;
}
}
