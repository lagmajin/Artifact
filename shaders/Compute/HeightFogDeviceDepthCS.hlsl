#include "../../../ArtifactCore/include/Graphics/Shader/HLSL/Fog/HeightFogMath.hlsli"

Texture2D<float4> colorTexture : register(t0);
Texture2D<float> depthTexture : register(t1);
RWTexture2D<float4> outputTexture : register(u0);

cbuffer HeightFogDeviceDepthConstants : register(b0)
{
    column_major float4x4 inverseViewProjection;
    float3 cameraPosition;
    float extinctionAtGround;
    float3 fogColor;
    float heightFalloff;
    uint2 imageSize;
    float groundHeight;
    float clearDepth;
    // Convert stored device depth to the clip Z convention of the supplied inverse.
    float depthToClipScale;
    float depthToClipBias;
    uint premultiplied;
    float vToClipScale;
    float backgroundDistance;
    float3 backgroundPadding;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= imageSize))
        return;

    float4 source = colorTexture.Load(int3(id.xy, 0));
    float depth = depthTexture.Load(int3(id.xy, 0));
    const bool background = depth == clearDepth;
    if (extinctionAtGround <= 0.0 || !isfinite(depth) ||
        (background && backgroundDistance <= 0.0))
    {
        outputTexture[id.xy] = source;
        return;
    }

    float2 uv = (float2(id.xy) + 0.5) / float2(imageSize);
    float2 clipXY = float2(2.0 * uv.x - 1.0, (uv.y - 0.5) * vToClipScale);
    // An interior clip depth locates a point on the perspective ray even
    // when the far plane is at infinity.
    float clipDepth = background ? mad(0.5, depthToClipScale, depthToClipBias)
                                 : mad(depth, depthToClipScale, depthToClipBias);
    float4 world = mul(inverseViewProjection, float4(clipXY, clipDepth, 1.0));
    if (!all(isfinite(world)) || abs(world.w) < 1e-8)
    {
        outputTexture[id.xy] = source;
        return;
    }
    float3 hit = world.xyz / world.w;
    float distance = length(hit - cameraPosition);
    if (!isfinite(distance) || distance == 0.0)
    {
        outputTexture[id.xy] = source;
        return;
    }
    if (background)
    {
        hit = cameraPosition + (hit - cameraPosition) * (backgroundDistance / distance);
        distance = backgroundDistance;
    }

    float integral = IntegratedDensity(cameraPosition.y - groundHeight, hit.y - groundHeight,
                                       distance, heightFalloff);
    outputTexture[id.xy] = ApplyHeightFog(source, fogColor, extinctionAtGround * integral,
                                         premultiplied != 0);
}
