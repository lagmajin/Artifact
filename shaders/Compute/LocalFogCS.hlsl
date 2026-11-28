#include "../../../ArtifactCore/include/Graphics/Shader/HLSL/Fog/LocalFogIntegration.hlsli"

Texture2D<float4> colorTexture : register(t0);
Texture2D<float> depthTexture : register(t1);
Texture2D<float> lightDepthTexture : register(t2);
RWTexture2D<float4> outputTexture : register(u0);

cbuffer LocalFogConstants : register(b0)
{
    uint2 imageSize;
    uint mode;
    float timeSeconds;
    column_major float4x4 worldToLightClip;
    float4 lightClipToTexture; // scale x, y, z; depth bias
    uint sampleCount;
    float3 cameraPosition;
    float3 volumeLow;
    float extinctionAtFullDensity;
    float3 volumeHigh;
    float windSpeed;
    float3 fogTint;
    float rayLimit;
    float3 beamTint;
    float tanHalfFov;
    float4 beamShape; // x origin, x slope, y origin, y slope
    column_major float4x4 inverseViewProjection;
    float4 cameraDepthToClip; // V scale, Z scale, Z bias, clear depth
    uint useDeviceDepth;
    uint premultiplied;
    uint outputStraightRgba;
    uint orthographic;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= imageSize))
        return;
    float4 source = colorTexture.Load(int3(id.xy, 0));
    float depth = depthTexture.Load(int3(id.xy, 0));
    // The fog pass is composited as a layer over the composition background.
    // Keep untouched pixels transparent even on backends that expose a cleared
    // depth attachment at either endpoint of the normalized depth range.
    const bool background = useDeviceDepth != 0 &&
        (abs(depth - cameraDepthToClip.w) <= 1e-6 || depth <= 1e-6);
    if (background)
    {
        outputTexture[id.xy] = float4(0, 0, 0, 0);
        return;
    }
    float distance = rayLimit * depth;
    float2 uv = (float2(id.xy) + 0.5) / float2(imageSize);
    float2 screen = float2(2.0 * uv.x - 1.0, 1.0 - 2.0 * uv.y);
    float3 ray = normalize(float3(screen * float2(float(imageSize.x) / imageSize.y, 1)
                                 * tanHalfFov, 1));
    float3 rayOrigin = cameraPosition;
    bool validRay = true;
    if (useDeviceDepth != 0)
    {
        float clipDepth = mad(background ? 0.5 : depth, cameraDepthToClip.y, cameraDepthToClip.z);
        float4 world = mul(inverseViewProjection,
            float4(screen.x, (uv.y - 0.5) * cameraDepthToClip.x, clipDepth, 1));
        if (!all(isfinite(world)) || abs(world.w) < 1e-8)
        {
            validRay = false;
        }
        else
        {
            if (orthographic != 0)
            {
                float4 origin = mul(inverseViewProjection,
                    float4(screen.x, (uv.y - 0.5) * cameraDepthToClip.x,
                           cameraDepthToClip.z, 1));
                if (!all(isfinite(origin)) || abs(origin.w) < 1e-8)
                {
                    validRay = false;
                }
                else
                {
                    rayOrigin = origin.xyz / origin.w;
                }
            }
            float3 delta = world.xyz / world.w - rayOrigin;
            float hitDistance = length(delta);
            validRay = validRay && isfinite(hitDistance) && hitDistance > 0;
            if (validRay)
            {
                ray = delta / hitDistance;
                distance = background ? rayLimit : min(hitDistance, rayLimit);
            }
        }
    }
    float alphaScale = premultiplied != 0 ? source.a : 1;
    float4 fogged = validRay ? IntegrateLocalFog(
        source, ray, distance, rayOrigin, volumeLow, volumeHigh,
        extinctionAtFullDensity, fogTint * alphaScale, windSpeed, timeSeconds, mode, sampleCount,
        beamShape, beamTint * alphaScale, worldToLightClip, lightClipToTexture, lightDepthTexture)
        : source;
    if (outputStraightRgba != 0)
    {
        float alpha = saturate(fogged.a);
        float3 straight = alpha > 1e-6 ? fogged.rgb / alpha : float3(0, 0, 0);
        fogged = float4(straight, alpha);
    }
    outputTexture[id.xy] = fogged;
}
