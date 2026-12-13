module;
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <RenderDevice.h>
#include <DeviceContext.h>
#include <Buffer.h>
#include <Shader.h>
#include <PipelineState.h>
#include <PipelineStateCache.h>
#include <Sampler.h>
#include <RefCntAutoPtr.hpp>
#include <BasicMath.hpp>
#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QDebug>
#include <cmath>
#include <cstring>

module Artifact.Render.ShaderManager;

import Graphics.Compute;
import Graphics.Shader.Set;
import Graphics.Resource.PSOAndSRB;
import Graphics.Shader.Compile.Task;
import Graphics.Shader.HLSL.Basics.Vertex;
import Graphics.Shader.HLSL.Basics.Pixel;
import Graphics.PSO.Cache;
import Utils.String.UniString;
import Render.Shader.ThickLine;
import Render.Shader.ViewerHelpers;
import ArtifactCore.Utils.PerformanceProfiler;

// Phase 3: inline AA batch shaders (pass-through NDC, vertex color, fwidth edge AA)
namespace {

static const QByteArray k_batchSolidRectAAVS = R"(
struct VSInput {
    float2 pos   : ATTRIB0;
    float4 color : ATTRIB1;
    float2 uv    : ATTRIB2;
};
struct PSInput {
    float4 pos   : SV_POSITION;
    float4 color : COLOR0;
    float2 uv    : TEXCOORD0;
};
PSInput main(VSInput input)
{
    PSInput output;
    output.pos   = float4(input.pos, 0.0f, 1.0f);
    output.color = input.color;
    output.uv    = input.uv;
    return output;
}
)";

static const QByteArray k_batchSolidRectAAPS = R"(
struct PSInput {
    float4 pos   : SV_POSITION;
    float4 color : COLOR0;
    float2 uv    : TEXCOORD0;
};
float4 main(PSInput input) : SV_TARGET
{
    float dx = min(input.uv.x, 1.0 - input.uv.x);
    float dy = min(input.uv.y, 1.0 - input.uv.y);
    float d  = min(dx, dy);
    float2 fw = fwidth(input.uv);
    float edgeWidth = max(fw.x, fw.y);
    if (d < edgeWidth) {
        float alpha = d / edgeWidth;
        return float4(input.color.rgb * alpha, input.color.a * alpha);
    }
    return input.color;
}
)";

// Graphics hot-reload helpers (pilot: sprite shaders).
bool readShaderFileText(const QString& path, std::string& outSource)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QByteArray data = file.readAll();
    outSource.assign(data.constData(), static_cast<size_t>(data.size()));
    return true;
}

std::string shaderTextSha256(const std::string& source)
{
    const QByteArray hash = QCryptographicHash::hash(
        QByteArray(source.data(), static_cast<qsizetype>(source.size())),
        QCryptographicHash::Sha256);
    return QString::fromLatin1(hash.toHex()).toStdString();
}

} // namespace

namespace Artifact {

using namespace Diligent;
using namespace ArtifactCore;

class ShaderManager::Impl {
public:
    RefCntAutoPtr<IRenderDevice> device_;
    TEXTURE_FORMAT rtvFormat_ = TEX_FORMAT_RGBA8_UNORM_SRGB;
    RefCntAutoPtr<IPipelineStateCache> psoCache_;

    RenderShaderPair lineShaders_;
    RenderShaderPair outlineShaders_;
    RenderShaderPair solidShaders_;
    RenderShaderPair solidRectTransformShaders_;
    RenderShaderPair gradientShaders_;
    RenderShaderPair gradientTransformShaders_;
    RenderShaderPair spriteShaders_;
    RenderShaderPair thickLineShaders_;
    RenderShaderPair dotLineShaders_;
    RenderShaderPair solidTriangleShaders_;
    RenderShaderPair checkerboardShaders_;
    RenderShaderPair gridShaders_;
    RenderShaderPair spriteTransformShaders_;
    RenderShaderPair maskedSpriteShaders_;
    RenderShaderPair glyphQuadShaders_;
    RenderShaderPair glyphQuadTransformShaders_;
    RenderShaderPair gizmo3DShaders_;
    RenderShaderPair batchSolidRectShaders_;
    RenderShaderPair batchSolidRectAAShaders_;
    RenderShaderPair skyboxShaders_;

    PSOAndSRB linePsoAndSrb_;
    PSOAndSRB outlinePsoAndSrb_;
    PSOAndSRB solidRectPsoAndSrb_;
    PSOAndSRB solidRectTransformPsoAndSrb_;
    PSOAndSRB gradientRectPsoAndSrb_;
    PSOAndSRB spritePsoAndSrb_;
    PSOAndSRB thickLinePsoAndSrb_;
    PSOAndSRB dotLinePsoAndSrb_;
    PSOAndSRB solidTrianglePsoAndSrb_;
    PSOAndSRB checkerboardPsoAndSrb_;
    PSOAndSRB gridPsoAndSrb_;
    PSOAndSRB spriteTransformPsoAndSrb_;
    PSOAndSRB clonerSpriteTransformPsoAndSrb_;
    RefCntAutoPtr<IShader> clonerSpriteTransformVS_;
    PSOAndSRB maskedSpritePsoAndSrb_;
    PSOAndSRB glyphQuadPsoAndSrb_;
    PSOAndSRB glyphQuadTransformPsoAndSrb_;
    PSOAndSRB gizmo3DPsoAndSrb_;
    PSOAndSRB gizmo3DTrianglePsoAndSrb_;
    PSOAndSRB batchSolidRectPsoAndSrb_;
    PSOAndSRB batchSolidRectAAPsoAndSrb_;
    PSOAndSRB skyboxPsoAndSrb_;
    RefCntAutoPtr<IBuffer> skyboxConstantBuffer_;

    RefCntAutoPtr<ISampler> spriteSampler_;
    RefCntAutoPtr<ISampler> glyphAtlasSampler_;

    // Graphics hot reload (sprite pilot): effective sources/hashes of the
    // currently compiled sprite shaders. spriteMutex_ guards the swap of
    // spriteShaders_/spritePsoAndSrb_ against getters on other threads;
    // pipelineGeneration_ is bumped (release) after each successful swap
    // so consumers can poll cheaply at coarse boundaries.
    std::string spriteVsSource_;
    std::string spritePsSource_;
    std::string spriteVsHash_;
    std::string spritePsHash_;
    // Saved create-infos for the sprite-family PSOs sharing the sprite
    // shaders; hot reload reuses them verbatim (only pVS/pPS swapped).
    GraphicsPipelineStateCreateInfo spriteTransformInfo_;
    GraphicsPipelineStateCreateInfo maskedSpriteInfo_;
    GraphicsPipelineStateCreateInfo glyphInfo_;
    GraphicsPipelineStateCreateInfo clonerSpriteInfo_;
    bool hasClonerSpriteInfo_ = false;
    mutable std::mutex spriteMutex_;
    // Thick-line/gizmo hot reload (same pattern as the sprite pilot).
    std::string thickLineVsSource_;
    std::string thickLinePsSource_;
    std::string thickLineVsHash_;
    std::string thickLinePsHash_;
    std::string gizmoVsSource_;
    std::string gizmoVsHash_;
    GraphicsPipelineStateCreateInfo lineInfo_;
    GraphicsPipelineStateCreateInfo thickLineInfo_;
    GraphicsPipelineStateCreateInfo solidTriangleInfo_;
    GraphicsPipelineStateCreateInfo gizmoInfo_;
    GraphicsPipelineStateCreateInfo gizmoTriangleInfo_;
    mutable std::mutex thickMutex_;
    // Dot-line hot reload (same thickMutex_ family).
    std::string dotLineVsSource_;
    std::string dotLinePsSource_;
    std::string dotLineVsHash_;
    std::string dotLinePsHash_;
    GraphicsPipelineStateCreateInfo dotLineInfo_;
    // Remaining graphics families (same pattern, guarded by thickMutex_).
    std::string solidVsSource_;
    std::string solidPsSource_;
    std::string solidTransformVsSource_;
    std::string gradientPsSource_;
    std::string outlineVsSource_;
    std::string outlinePsSource_;
    std::string checkerPsSource_;
    std::string gridPsSource_;
    std::string batchVsSource_;
    std::string batchPsSource_;
    std::string batchAaVsSource_;
    std::string batchAaPsSource_;
    std::string skyboxVsSource_;
    std::string skyboxPsSource_;
    std::string solidVsHash_;
    std::string solidPsHash_;
    std::string solidTransformVsHash_;
    std::string gradientPsHash_;
    std::string outlineVsHash_;
    std::string outlinePsHash_;
    std::string checkerPsHash_;
    std::string gridPsHash_;
    std::string batchVsHash_;
    std::string batchPsHash_;
    std::string batchAaVsHash_;
    std::string batchAaPsHash_;
    std::string skyboxVsHash_;
    std::string skyboxPsHash_;
    GraphicsPipelineStateCreateInfo solidInfo_;
    GraphicsPipelineStateCreateInfo solidRectTransformInfo_;
    GraphicsPipelineStateCreateInfo gradientInfo_;
    GraphicsPipelineStateCreateInfo outlineInfo_;
    GraphicsPipelineStateCreateInfo checkerInfo_;
    GraphicsPipelineStateCreateInfo gridInfo_;
    GraphicsPipelineStateCreateInfo batchSolidRectInfo_;
    GraphicsPipelineStateCreateInfo batchAaInfo_;
    GraphicsPipelineStateCreateInfo skyboxInfo_;
    std::atomic<std::uint64_t> pipelineGeneration_{0};

    // Dev-only shader hot-reload watcher host (mirrors the Composition
    // script watcher): owns no signals of its own, rebuilds its whole
    // watch set from the ArtifactCore registry on every change.
    QFileSystemWatcher* shaderHotReloadWatcher_ = nullptr;

    ~Impl()
    {
        delete shaderHotReloadWatcher_;
        shaderHotReloadWatcher_ = nullptr;
    }

    bool initialized_ = false;
    bool clonerGpuPlacementEnabled_ = false;
    QString psoCacheDebugState_ = QStringLiteral("not-created");

    Impl() = default;

    Impl(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat)
        : device_(device), rtvFormat_(rtvFormat), initialized_(true)
    {
    }

    void createShaders();
    void createPSOs();
    void createPSOCache();
    QString psoCacheFilePath() const;
    void savePSOCache() const;
    void destroy(bool persistCache);

    void createLineFamilyPSOs();
    void createSkyboxPSO();
    bool createDrawSpritePipeline(IShader* vs, IShader* ps, PSOAndSRB& out,
                                  GraphicsPipelineStateCreateInfo& outInfo);
    bool reloadSpriteShaders();
    bool reloadThickLineAndGizmoShaders();
    bool reloadDotLineShaders();
    bool reloadRemainingGraphicsShaders();
    std::string spriteShaderOverrideSource(const char* fileName,
                                           const std::string& embeddedSource) const;
    void createSpriteFamilyPSOs();
    void createUtilityFamilyPSOs();

    void ensureShaderHotReloadWatcher();
    void syncShaderHotReloadWatcher();
    void onShaderHotReloadFileChanged(const QString& path);
    void onShaderHotReloadDirectoryChanged();
};

void ShaderManager::Impl::createShaders()
{
    if (!device_) {
        return;
    }
    ArtifactCore::ScopedStartupTimer shaderTimer(
        "ShaderManager::createShaders", ArtifactCore::StartupPhase::ShaderCompilation,
        /*threadCount=*/1, /*itemCount=*/20);

    // Thick-line/gizmo hot reload: ThickLineVS/PS.hlsl and GizmoVS.hlsl
    // in the hot-reload directory override the embedded sources.
    thickLineVsSource_ = spriteShaderOverrideSource(
        "ThickLineVS.hlsl", g_thickLineVS.toStdString());
    thickLinePsSource_ = spriteShaderOverrideSource(
        "ThickLinePS.hlsl", g_thickLinePS.toStdString());
    thickLineVsHash_ = shaderTextSha256(thickLineVsSource_);
    thickLinePsHash_ = shaderTextSha256(thickLinePsSource_);

    ShaderCreateInfo lineVsInfo;
    lineVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    lineVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    lineVsInfo.EntryPoint = "main";
    lineVsInfo.Desc.Name = "LayerEditorVertexShader";
    lineVsInfo.Source = thickLineVsSource_.c_str();
    lineVsInfo.SourceLength = static_cast<Uint32>(thickLineVsSource_.size());

    ShaderCreateInfo linePsInfo;
    linePsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    linePsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    linePsInfo.Desc.Name = "LayerEditorVertexMyPixelShader";
    linePsInfo.Source = thickLinePsSource_.c_str();
    linePsInfo.SourceLength = static_cast<Uint32>(thickLinePsSource_.size());

    // Remaining-graphics hot reload: resolve override files for the
    // solid/outline/checker/grid sources (gradient/skybox/batch are
    // resolved at their creation sites below).
    solidVsSource_ = spriteShaderOverrideSource(
        "SolidRectVS.hlsl", ArtifactCore::drawSolidRectVSSource.toStdString());
    solidPsSource_ = spriteShaderOverrideSource(
        "SolidRectPS.hlsl", g_qsSolidColorPSSource.toStdString());
    solidTransformVsSource_ = spriteShaderOverrideSource(
        "SolidRectTransformVS.hlsl", ArtifactCore::drawSolidRectTransformVSSource.toStdString());
    outlineVsSource_ = spriteShaderOverrideSource(
        "OutlineVS.hlsl", ArtifactCore::drawOutlineRectVSSource.toStdString());
    outlinePsSource_ = spriteShaderOverrideSource(
        "OutlinePS.hlsl", drawOutlineRectPSSource.toStdString());
    checkerPsSource_ = spriteShaderOverrideSource(
        "CheckerboardPS.hlsl", g_checkerboardPS.toStdString());
    gridPsSource_ = spriteShaderOverrideSource(
        "GridPS.hlsl", g_gridPS.toStdString());
    solidVsHash_ = shaderTextSha256(solidVsSource_);
    solidPsHash_ = shaderTextSha256(solidPsSource_);
    solidTransformVsHash_ = shaderTextSha256(solidTransformVsSource_);
    outlineVsHash_ = shaderTextSha256(outlineVsSource_);
    outlinePsHash_ = shaderTextSha256(outlinePsSource_);
    checkerPsHash_ = shaderTextSha256(checkerPsSource_);
    gridPsHash_ = shaderTextSha256(gridPsSource_);

    ShaderCreateInfo drawOutlineRectVsInfo;
    drawOutlineRectVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    drawOutlineRectVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    drawOutlineRectVsInfo.Desc.Name = "LayerEditorOutlineVertexShader";
    drawOutlineRectVsInfo.Source = outlineVsSource_.c_str();
    drawOutlineRectVsInfo.SourceLength = static_cast<Uint32>(outlineVsSource_.size());

    ShaderCreateInfo drawOutlineRectPsInfo;
    drawOutlineRectPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    drawOutlineRectPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    drawOutlineRectPsInfo.Desc.Name = "LayerEditorOutlinePixelShader";
    drawOutlineRectPsInfo.Source = outlinePsSource_.c_str();
    drawOutlineRectPsInfo.SourceLength = static_cast<Uint32>(outlinePsSource_.size());

    ShaderCreateInfo solidRectVsInfo;
    solidRectVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    solidRectVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    solidRectVsInfo.Desc.Name = "IRenderSolidRectVertexShader";
    solidRectVsInfo.Source = solidVsSource_.c_str();
    solidRectVsInfo.SourceLength = static_cast<Uint32>(solidVsSource_.size());

    ShaderCreateInfo solidPsInfo;
    solidPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    solidPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    solidPsInfo.Desc.Name = "IRenderSolidRectPixelShader";
    solidPsInfo.Source = solidPsSource_.c_str();
    solidPsInfo.SourceLength = static_cast<Uint32>(solidPsSource_.size());

    // Graphics hot reload (pilot): SpriteVS.hlsl/SpritePS.hlsl in the
    // hot-reload directory override the embedded sprite shaders when the
    // mechanism is enabled; the effective sources are kept for reloads.
    spriteVsSource_ = spriteShaderOverrideSource(
        "SpriteVS.hlsl", g_2DSpriteVS.toStdString());
    spritePsSource_ = spriteShaderOverrideSource(
        "SpritePS.hlsl", g_qsBasicSprite2DImagePS.toStdString());
    spriteVsHash_ = shaderTextSha256(spriteVsSource_);
    spritePsHash_ = shaderTextSha256(spritePsSource_);

    ShaderCreateInfo sprite2DVsInfo;
    sprite2DVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    sprite2DVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    sprite2DVsInfo.Desc.Name = "SpriteVertexShader";
    sprite2DVsInfo.Source = spriteVsSource_.c_str();
    sprite2DVsInfo.SourceLength = static_cast<Uint32>(spriteVsSource_.size());

    ShaderCreateInfo sprite2DPsInfo;
    sprite2DPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    sprite2DPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    sprite2DPsInfo.Desc.Name = "SpritePixelShader";
    sprite2DPsInfo.Source = spritePsSource_.c_str();
    sprite2DPsInfo.SourceLength = static_cast<Uint32>(spritePsSource_.size());

    ShaderCreateInfo solidRectVsInfo2;
    solidRectVsInfo2.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    solidRectVsInfo2.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    solidRectVsInfo2.Desc.Name = "SolidRectVertexShader";
    solidRectVsInfo2.Source = solidVsSource_.c_str();
    solidRectVsInfo2.SourceLength = static_cast<Uint32>(solidVsSource_.size());

    ShaderCreateInfo solidRectTransformVsInfo;
    solidRectTransformVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    solidRectTransformVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    solidRectTransformVsInfo.Desc.Name = "SolidRectTransformVertexShader";
    solidRectTransformVsInfo.Source = solidTransformVsSource_.c_str();
    solidRectTransformVsInfo.SourceLength = static_cast<Uint32>(solidTransformVsSource_.size());

    ShaderCreateInfo spriteTransformVsInfo;
    spriteTransformVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    spriteTransformVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    spriteTransformVsInfo.Desc.Name = "SpriteTransformVertexShader";
    static const char spriteTransformVSSource[] = R"hlsl(
cbuffer TransformCB : register(b0)
{
    float4 row0;
    float4 row1;
    float4 row2;
    float4 row3;
};
struct VSInput
{
    float2 pos : ATTRIB0;
    float2 texCoord : ATTRIB1;
    float4 color : ATTRIB2;
};
struct PSInput
{
    float4 pos : SV_POSITION;
    float2 texCoord : TEXCOORD0;
    float4 color : COLOR0;
};
PSInput main(VSInput input)
{
    PSInput output;
    float4 localPos = float4(input.pos.xy, 0.0f, 1.0f);
    output.pos = float4(dot(localPos, row0), dot(localPos, row1),
                        dot(localPos, row2), dot(localPos, row3));
    output.texCoord = input.texCoord;
    output.color = input.color;
    return output;
}
)hlsl";
    spriteTransformVsInfo.Source = spriteTransformVSSource;
    spriteTransformVsInfo.SourceLength = sizeof(spriteTransformVSSource) - 1;

    ShaderCreateInfo glyphTransformVsInfo;
    glyphTransformVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    glyphTransformVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    glyphTransformVsInfo.Desc.Name = "GlyphTransformVertexShader";
    glyphTransformVsInfo.Source = g_2DSpriteTransformColorVS.constData();
    glyphTransformVsInfo.SourceLength = g_2DSpriteTransformColorVS.length();

    const QByteArray maskedSpritePsSource = R"(
struct PS_INPUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color    : COLOR0;
};

Texture2D g_scene : register(t0);
Texture2D g_mask  : register(t1);
SamplerState g_sampler : register(s0);

float4 main(PS_INPUT input) : SV_TARGET
{
    float4 scene = g_scene.Sample(g_sampler, input.TexCoord);
    float maskAlpha = g_mask.Sample(g_sampler, input.TexCoord).a;
    float4 color = scene * input.Color;
    color.rgb *= maskAlpha;
    color.a *= maskAlpha;
    return color;
}
)";
    ShaderCreateInfo maskedSpritePsInfo;
    maskedSpritePsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    maskedSpritePsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    maskedSpritePsInfo.Desc.Name = "MaskedSpritePixelShader";
    maskedSpritePsInfo.Source = maskedSpritePsSource.constData();
    maskedSpritePsInfo.SourceLength = maskedSpritePsSource.length();

    const QByteArray glyphQuadPsSource = R"(
struct PS_INPUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color    : COLOR0;
};

Texture2D g_texture : register(t0);
SamplerState g_sampler : register(s0);

float4 main(PS_INPUT input) : SV_TARGET
{
    const float4 sampled = g_texture.Sample(g_sampler, input.TexCoord);
    // Negative alpha is an internal glyph-atlas contract for a color-preserved
    // glyph.  Monochrome coverage keeps the normal tint*coverage path.
    if (input.Color.a < 0.0f)
        return float4(sampled.rgb, sampled.a * -input.Color.a);
    const float alpha = sampled.a;
    return float4(input.Color.rgb * alpha, input.Color.a * alpha);
}
)";

    const QByteArray gradientPsSource = R"(
cbuffer GradientCB {
    float4 StartColor;
    float4 EndColor;
    float4 Mode;          // x=type, y=angle degrees, z=reverse, w=scale
    float4 CenterOffset;  // xy=center, z=offset, w=aspect ratio
    float4 ColorContract; // x=linear interpolation of decoded endpoints
};
struct PS_INPUT {
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};
float gradientT(float2 uv)
{
    const float pi = 3.14159265359;
    float type = Mode.x;
    float t = 0.0;
    if (type < 1.5 || type > 3.5) {
        float radians = Mode.y * pi / 180.0;
        float2 dir = float2(cos(radians), -sin(radians));
        float aspect = max(CenterOffset.w, 0.0001);
        float2 local = (uv - CenterOffset.xy) * float2(aspect, 1.0);
        float halfSpan = max(0.0001, 0.5 * sqrt(aspect * aspect + 1.0) * Mode.w);
        t = dot(local, dir) / (2.0 * halfSpan) + 0.5 + CenterOffset.z;
        if (type > 4.5) {
            float period = t - floor(t * 0.5) * 2.0;
            t = period <= 1.0 ? period : 2.0 - period;
        } else if (type > 3.5) {
            t = t - floor(t);
        } else {
            t = saturate(t);
        }
    } else if (type < 2.5) {
        float2 center = CenterOffset.xy;
        float aspect = max(CenterOffset.w, 0.0001);
        float2 local = (uv - center) * float2(aspect, 1.0);
        float radius = max(0.0001, 0.5 * sqrt(aspect * aspect + 1.0) * Mode.w);
        t = length(local) / radius;
    } else {
        float2 center = CenterOffset.xy;
        float2 d = uv - center;
        t = atan2(d.y, d.x) / (2.0 * pi) + 0.5 + Mode.y / 360.0;
    }
    if (type >= 1.5 && type < 3.5) {
        t = saturate(t);
    }
    return Mode.z > 0.5 ? 1.0 - t : t;
}
float srgbToLinearChannel(float encoded)
{
    encoded = max(encoded, 0.0);
    return encoded <= 0.04045
        ? encoded / 12.92
        : pow((encoded + 0.055) / 1.055, 2.4);
}
float4 main(PS_INPUT input) : SV_TARGET
{
    // Serialized/UI gradient colors are sRGB-encoded straight colors. The
    // target is sRGB, so the shader must provide linear RGB and let the render
    // target perform the single display encoding. This also matches the
    // QImage/effect path, where sampling the sRGB texture performs the decode.
    float t = gradientT(input.TexCoord);
    float alpha = lerp(StartColor.a, EndColor.a, t);
    if (ColorContract.x > 0.5) {
        float3 linearStart = StartColor.a <= 0.000001 ? float3(0.0, 0.0, 0.0) : float3(
            srgbToLinearChannel(StartColor.r),
            srgbToLinearChannel(StartColor.g),
            srgbToLinearChannel(StartColor.b));
        float3 linearEnd = EndColor.a <= 0.000001 ? float3(0.0, 0.0, 0.0) : float3(
            srgbToLinearChannel(EndColor.r),
            srgbToLinearChannel(EndColor.g),
            srgbToLinearChannel(EndColor.b));
        return float4(lerp(linearStart, linearEnd, t), alpha);
    }
    float3 encodedColor = lerp(StartColor.rgb, EndColor.rgb, t);
    return float4(
        srgbToLinearChannel(encodedColor.r),
        srgbToLinearChannel(encodedColor.g),
        srgbToLinearChannel(encodedColor.b), alpha);
}
)";
    gradientPsSource_ = spriteShaderOverrideSource(
        "GradientPS.hlsl", gradientPsSource.toStdString());
    gradientPsHash_ = shaderTextSha256(gradientPsSource_);
    ShaderCreateInfo gradientPsInfo;
    gradientPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    gradientPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    gradientPsInfo.Desc.Name = "GradientRectPixelShader";
    gradientPsInfo.Source = gradientPsSource_.c_str();
    gradientPsInfo.SourceLength = static_cast<Uint32>(gradientPsSource_.size());
    ShaderCreateInfo glyphQuadPsInfo;
    glyphQuadPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    glyphQuadPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    glyphQuadPsInfo.Desc.Name = "GlyphQuadPixelShader";
    glyphQuadPsInfo.Source = glyphQuadPsSource.constData();
    glyphQuadPsInfo.SourceLength = glyphQuadPsSource.length();

    ShaderCreateInfo solidRectPsInfo2;
    solidRectPsInfo2.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    solidRectPsInfo2.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    solidRectPsInfo2.Desc.Name = "SolidRectPixelShader";
    solidRectPsInfo2.Source = solidPsSource_.c_str();
    solidRectPsInfo2.SourceLength = static_cast<Uint32>(solidPsSource_.size());

    ShaderCreateInfo checkerboardPsInfo;
    checkerboardPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    checkerboardPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    checkerboardPsInfo.Desc.Name = "CheckerboardPixelShader";
    checkerboardPsInfo.Source = checkerPsSource_.c_str();
    checkerboardPsInfo.SourceLength = static_cast<Uint32>(checkerPsSource_.size());

    ShaderCreateInfo gridPsInfo;
    gridPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    gridPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    gridPsInfo.Desc.Name = "GridPixelShader";
    gridPsInfo.Source = gridPsSource_.c_str();
    gridPsInfo.SourceLength = static_cast<Uint32>(gridPsSource_.size());

    // Gizmo 3D VS source (hot-reload file GizmoVS.hlsl overrides it).
    static const std::string kEmbeddedGizmoVs = R"(
        cbuffer TransformCB {
            float4x4 g_WorldViewProj;
        };
        struct VSInput {
            float3 Pos   : ATTRIB0;
            float4 Color : ATTRIB1;
        };
        struct PSInput {
            float4 Pos   : SV_POSITION;
            float4 Color : COLOR0;
        };
        void main(in VSInput VSIn, out PSInput PSIn) {
            PSIn.Pos   = mul(float4(VSIn.Pos, 1.0), g_WorldViewProj);
            PSIn.Color = VSIn.Color;
        }
    )";
    gizmoVsSource_ = spriteShaderOverrideSource("GizmoVS.hlsl", kEmbeddedGizmoVs);
    gizmoVsHash_ = shaderTextSha256(gizmoVsSource_);
    ShaderCreateInfo gizmo3DVsInfo;
    gizmo3DVsInfo.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    gizmo3DVsInfo.Desc.ShaderType = SHADER_TYPE_VERTEX;
    gizmo3DVsInfo.Desc.Name = "Gizmo3D VS";
    gizmo3DVsInfo.Source = gizmoVsSource_.c_str();
    gizmo3DVsInfo.SourceLength = static_cast<Uint32>(gizmoVsSource_.size());

    ShaderCreateInfo thickLineVsInfo;
    thickLineVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    thickLineVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    thickLineVsInfo.Desc.Name = "ThickLineVertexShader";
    thickLineVsInfo.Source = thickLineVsSource_.c_str();
    thickLineVsInfo.SourceLength = static_cast<Uint32>(thickLineVsSource_.size());

    ShaderCreateInfo thickLinePsInfo;
    thickLinePsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    thickLinePsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    thickLinePsInfo.Desc.Name = "ThickLinePixelShader";
    thickLinePsInfo.Source = thickLinePsSource_.c_str();
    thickLinePsInfo.SourceLength = static_cast<Uint32>(thickLinePsSource_.size());

    dotLineVsSource_ = spriteShaderOverrideSource(
        "DotLineVS.hlsl", g_dotLineVS.toStdString());
    dotLinePsSource_ = spriteShaderOverrideSource(
        "DotLinePS.hlsl", g_dotLinePS.toStdString());
    dotLineVsHash_ = shaderTextSha256(dotLineVsSource_);
    dotLinePsHash_ = shaderTextSha256(dotLinePsSource_);

    ShaderCreateInfo dotLineVsInfo;
    dotLineVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    dotLineVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    dotLineVsInfo.Desc.Name = "DotLineVertexShader";
    dotLineVsInfo.Source = dotLineVsSource_.c_str();
    dotLineVsInfo.SourceLength = static_cast<Uint32>(dotLineVsSource_.size());

    ShaderCreateInfo dotLinePsInfo;
    dotLinePsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    dotLinePsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    dotLinePsInfo.Desc.Name = "DotLinePixelShader";
    dotLinePsInfo.Source = dotLinePsSource_.c_str();
    dotLinePsInfo.SourceLength = static_cast<Uint32>(dotLinePsSource_.size());

    // Keep startup predictable: compile shaders on the current thread instead
    // of fanning out a large temporary task group on top of Diligent's own
    // async workers.
    const auto createShaderOrWarn = [this](const ShaderCreateInfo& info,
                                           IShader*& out) {
        IShader* shader = nullptr;
        device_->CreateShader(info, &shader);
        out = shader;
        if (!out) {
            qWarning() << "[ShaderManager] Failed to create shader:"
                       << info.Desc.Name;
        }
    };

    createShaderOrWarn(lineVsInfo,                lineShaders_.VS);
    createShaderOrWarn(linePsInfo,                lineShaders_.PS);
    createShaderOrWarn(sprite2DVsInfo,            spriteShaders_.VS);
    createShaderOrWarn(sprite2DPsInfo,            spriteShaders_.PS);
    createShaderOrWarn(solidRectVsInfo2,          solidShaders_.VS);
    createShaderOrWarn(solidRectPsInfo2,          solidShaders_.PS);
    createShaderOrWarn(solidRectTransformVsInfo,   solidRectTransformShaders_.VS);
    createShaderOrWarn(solidRectPsInfo2,          solidRectTransformShaders_.PS);
    createShaderOrWarn(gradientPsInfo,             gradientShaders_.PS);
    const auto retainShader = [](IShader* shader) {
        if (shader) shader->AddRef();
        return shader;
    };
    gradientShaders_.VS = retainShader(solidShaders_.VS);
    gradientTransformShaders_.VS = retainShader(solidRectTransformShaders_.VS);
    gradientTransformShaders_.PS = retainShader(gradientShaders_.PS);
    createShaderOrWarn(spriteTransformVsInfo,     spriteTransformShaders_.VS);
    createShaderOrWarn(sprite2DVsInfo,             maskedSpriteShaders_.VS);
    createShaderOrWarn(maskedSpritePsInfo,        maskedSpriteShaders_.PS);
    createShaderOrWarn(glyphQuadPsInfo,           glyphQuadShaders_.PS);
    createShaderOrWarn(checkerboardPsInfo,        checkerboardShaders_.PS);
    createShaderOrWarn(gridPsInfo,                gridShaders_.PS);
    createShaderOrWarn(drawOutlineRectVsInfo,     outlineShaders_.VS);
    createShaderOrWarn(drawOutlineRectPsInfo,     outlineShaders_.PS);
    createShaderOrWarn(thickLineVsInfo,           thickLineShaders_.VS);
    createShaderOrWarn(thickLinePsInfo,           thickLineShaders_.PS);
    createShaderOrWarn(dotLineVsInfo,             dotLineShaders_.VS);
    createShaderOrWarn(dotLinePsInfo,             dotLineShaders_.PS);
    createShaderOrWarn(gizmo3DVsInfo,             gizmo3DShaders_.VS);

    // Glyph transform VS: separate from glyphQuadShaders_.VS (matrix CB + per-vertex color)
    createShaderOrWarn(glyphTransformVsInfo, glyphQuadTransformShaders_.VS);
    glyphQuadTransformShaders_.PS =
        retainShader(glyphQuadShaders_.PS); // reuse the same glyph PS


    // Skybox VS: full-screen triangle via vertex ID (no vertex buffer needed)
    static const std::string kEmbeddedSkyboxVs = R"(
    struct VSOut
    {
        float4 pos : SV_POSITION;
        float3 dir : TEXCOORD0;
    };
    cbuffer SkyboxCB : register(b0)
    {
        float4x4 g_InvViewProj;
        float4 g_Settings;
    };
    VSOut main(uint vI : SV_VERTEXID)
    {
        VSOut Out;
        float2 pos = float2((vI == 2) ? 3.0 : -1.0, (vI == 1) ? 3.0 : -1.0);
        Out.pos = float4(pos, 0.0, 1.0);
        float4 unprojected = mul(g_InvViewProj, float4(pos, 0.0, 1.0));
        Out.dir = normalize(unprojected.xyz / unprojected.w);
        return Out;
    }
    )";
    skyboxVsSource_ = spriteShaderOverrideSource("SkyboxVS.hlsl", kEmbeddedSkyboxVs);
    skyboxVsHash_ = shaderTextSha256(skyboxVsSource_);
    ShaderCreateInfo skyboxVsInfo;
    skyboxVsInfo.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    skyboxVsInfo.Desc.ShaderType = SHADER_TYPE_VERTEX;
    skyboxVsInfo.Desc.Name = "Skybox VS";
    skyboxVsInfo.Source = skyboxVsSource_.c_str();
    skyboxVsInfo.SourceLength = static_cast<Uint32>(skyboxVsSource_.size());

    static const std::string kEmbeddedSkyboxPs = R"(
    struct PSIn
    {
        float4 pos : SV_POSITION;
        float3 dir : TEXCOORD0;
    };
    TextureCube g_envMap : register(t0);
    SamplerState g_sampler : register(s0);
    cbuffer SkyboxCB : register(b0)
    {
        float4x4 g_InvViewProj;
        float4 g_Settings;
    };
    float4 main(PSIn input) : SV_TARGET
    {
        float angle = g_Settings.y;
        float2 rotation = float2(cos(angle), sin(angle));
        float3 direction = normalize(input.dir);
        direction = float3(direction.x * rotation.x - direction.z * rotation.y,
                           direction.y,
                           direction.x * rotation.y + direction.z * rotation.x);
        return float4(g_envMap.SampleLevel(g_sampler, direction, 0.0).rgb *
                      max(g_Settings.x, 0.0), 1.0);
    }
    )";
    skyboxPsSource_ = spriteShaderOverrideSource("SkyboxPS.hlsl", kEmbeddedSkyboxPs);
    skyboxPsHash_ = shaderTextSha256(skyboxPsSource_);
    ShaderCreateInfo skyboxPsInfo;
    skyboxPsInfo.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    skyboxPsInfo.Desc.ShaderType = SHADER_TYPE_PIXEL;
    skyboxPsInfo.Desc.Name = "Skybox PS";
    skyboxPsInfo.Source = skyboxPsSource_.c_str();
    skyboxPsInfo.SourceLength = static_cast<Uint32>(skyboxPsSource_.size());

    createShaderOrWarn(skyboxVsInfo, skyboxShaders_.VS);
    createShaderOrWarn(skyboxPsInfo, skyboxShaders_.PS);
    // Post-parallel pointer assignments (no CreateShader needed, just sharing refs)
    solidTriangleShaders_              = solidShaders_;
    // Release the duplicate solid-rect PS created above before replacing
    // it with the shared one; overwriting without Release leaked a shader
    // reference (and with it the device) for the process lifetime.
    if (solidRectTransformShaders_.PS) solidRectTransformShaders_.PS->Release();
    solidRectTransformShaders_.PS      = retainShader(solidShaders_.PS);
    spriteTransformShaders_.PS         = retainShader(spriteShaders_.PS);
    checkerboardShaders_.VS            = retainShader(solidShaders_.VS);
    gridShaders_.VS                    = retainShader(solidShaders_.VS);
    glyphQuadShaders_.VS               = retainShader(spriteShaders_.VS);
    gizmo3DShaders_.PS                 = retainShader(lineShaders_.PS);
}

QString ShaderManager::Impl::psoCacheFilePath() const
{
    if (!device_) {
        return {};
    }

    const auto& adapterInfo = device_->GetAdapterInfo();
    const auto& deviceInfo = device_->GetDeviceInfo();

    const QString vendorKey = QStringLiteral("%1_%2")
                                  .arg(adapterInfo.VendorId, 8, 16, QLatin1Char('0'))
                                  .arg(QString::fromLatin1(adapterInfo.Description).trimmed());
    const QString deviceKey = QStringLiteral("%1_%2_api_%3_%4_backend_%5")
                                  .arg(QString::fromLatin1(adapterInfo.Description).trimmed())
                                  .arg(adapterInfo.DeviceId, 8, 16, QLatin1Char('0'))
                                  .arg(deviceInfo.APIVersion.Major)
                                  .arg(deviceInfo.APIVersion.Minor)
                                  .arg(static_cast<int>(deviceInfo.Type));

    // Bump the schema whenever shader interfaces or input-layout contracts
    // change so an old backend PSO blob cannot mask the new contract.
    constexpr int kPsoCacheSchema = 5;
    const QString signature = QStringLiteral("schema=%1|backend=%2|rtv=%3|vendorId=%4|deviceId=%5|api=%6.%7")
                                  .arg(kPsoCacheSchema)
                                  .arg(static_cast<int>(deviceInfo.Type))
                                  .arg(static_cast<int>(rtvFormat_))
                                  .arg(adapterInfo.VendorId)
                                  .arg(adapterInfo.DeviceId)
                                  .arg(deviceInfo.APIVersion.Major)
                                  .arg(deviceInfo.APIVersion.Minor);

    const QByteArray hash = QCryptographicHash::hash(signature.toUtf8(), QCryptographicHash::Sha1);
    const QString fileName = QStringLiteral("pso_%1.bin").arg(QString::fromLatin1(hash.toHex()));

    const UniString cacheDir = getPSOCacheDirectory(
        UniString(vendorKey.toStdString()),
        UniString(deviceKey.toStdString()),
        true);

    return QDir(cacheDir.toQString()).filePath(fileName);
}

void ShaderManager::Impl::createPSOCache()
{
    ArtifactCore::ScopedStartupTimer cacheTimer(
        "ShaderManager::loadPSOCache", ArtifactCore::StartupPhase::PSOCacheLoad);
    psoCache_ = nullptr;
    psoCacheDebugState_ = QStringLiteral("not-created");
    if (!device_) {
        return;
    }

    PipelineStateCacheCreateInfo cacheCI{};
    cacheCI.Desc.Name = "Artifact ShaderManager PSO Cache";
    cacheCI.Desc.Mode = PSO_CACHE_MODE_LOAD_STORE;

    const QString filePath = psoCacheFilePath();
    QByteArray cacheData;
    if (!filePath.isEmpty()) {
        constexpr qint64 kMaxPsoCacheBytes = 512LL * 1024LL * 1024LL;
        QFile file(filePath);
        if (file.size() > 0 && file.size() <= kMaxPsoCacheBytes &&
            file.open(QIODevice::ReadOnly)) {
            cacheData = file.readAll();
        }
    }

    if (!cacheData.isEmpty()) {
        cacheCI.pCacheData = cacheData.constData();
        cacheCI.CacheDataSize = static_cast<Uint32>(cacheData.size());
    }

    device_->CreatePipelineStateCache(cacheCI, &psoCache_);
    if (!psoCache_) {
        psoCacheDebugState_ = QStringLiteral("unavailable");
        qInfo() << "[ShaderManager] PSO cache unavailable for this device";
        return;
    }

    psoCacheDebugState_ = cacheData.isEmpty()
        ? QStringLiteral("cold-start")
        : QStringLiteral("loaded");
    qInfo() << "[ShaderManager] PSO cache ready"
            << (cacheData.isEmpty() ? "(cold start)" : "(loaded)")
            << filePath;
}

void ShaderManager::Impl::savePSOCache() const
{
    if (!psoCache_) {
        return;
    }

    RefCntAutoPtr<IDataBlob> pBlob;
    psoCache_->GetData(&pBlob);
    if (!pBlob || pBlob->GetSize() == 0) {
        return;
    }

    const QString filePath = psoCacheFilePath();
    if (filePath.isEmpty()) {
        return;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning() << "[ShaderManager] Failed to save PSO cache:" << filePath;
        return;
    }

    file.write(static_cast<const char*>(pBlob->GetConstDataPtr()), static_cast<qint64>(pBlob->GetSize()));
}

void ShaderManager::Impl::ensureShaderHotReloadWatcher()
{
    if (shaderHotReloadWatcher_ != nullptr || !ArtifactCore::shaderHotReloadEnabled())
    {
        return;
    }
    QCoreApplication* app = QCoreApplication::instance();
    if (app == nullptr)
    {
        return; // headless/test contexts have no event loop to deliver changes
    }
    shaderHotReloadWatcher_ = new QFileSystemWatcher(app);
    QObject::connect(shaderHotReloadWatcher_, &QFileSystemWatcher::fileChanged, app,
                     [this](const QString& path) { onShaderHotReloadFileChanged(path); });
    QObject::connect(shaderHotReloadWatcher_, &QFileSystemWatcher::directoryChanged, app,
                     [this](const QString&) { onShaderHotReloadDirectoryChanged(); });
    syncShaderHotReloadWatcher();
}

void ShaderManager::Impl::syncShaderHotReloadWatcher()
{
    if (shaderHotReloadWatcher_ == nullptr)
    {
        return;
    }
    // Rebuild the whole set from the registry (same rationale as the
    // Composition script watcher: replace-saves drop paths, and removed
    // registrations must stop raising notifications).
    const QStringList oldFiles = shaderHotReloadWatcher_->files();
    if (!oldFiles.isEmpty())
    {
        shaderHotReloadWatcher_->removePaths(oldFiles);
    }
    const QStringList oldDirs = shaderHotReloadWatcher_->directories();
    if (!oldDirs.isEmpty())
    {
        shaderHotReloadWatcher_->removePaths(oldDirs);
    }
    const QString dir = QString::fromStdString(ArtifactCore::shaderHotReloadDirectory());
    if (!dir.isEmpty() && QFileInfo(dir).isDir())
    {
        shaderHotReloadWatcher_->addPath(dir);
        // External command channel (req-*.json dropped by a driver such
        // as an AI desktop app); created on demand by the driver script.
        const QString commandsDir = QDir(dir).filePath(QStringLiteral("commands"));
        if (QFileInfo(commandsDir).isDir())
        {
            shaderHotReloadWatcher_->addPath(commandsDir);
        }
    }
    QStringList desired;
    for (const std::string& file : ArtifactCore::shaderHotReloadWatchedFiles())
    {
        const QString path = QString::fromStdString(file);
        if (QFileInfo(path).exists())
        {
            desired.push_back(path);
        }
    }
    // Graphics pilot files are ShaderManager-local (not in the Core
    // compute registry), so watch them explicitly.
    for (const char* pilot : {"SpriteVS.hlsl", "SpritePS.hlsl", "ThickLineVS.hlsl",
                              "ThickLinePS.hlsl", "GizmoVS.hlsl", "DotLineVS.hlsl",
                              "DotLinePS.hlsl", "SolidRectVS.hlsl", "SolidRectPS.hlsl",
                              "SolidRectTransformVS.hlsl", "GradientPS.hlsl",
                              "OutlineVS.hlsl", "OutlinePS.hlsl", "CheckerboardPS.hlsl",
                              "GridPS.hlsl", "BatchSolidRectVS.hlsl", "BatchSolidRectPS.hlsl",
                              "BatchSolidRectAAVS.hlsl", "BatchSolidRectAAPS.hlsl",
                              "SkyboxVS.hlsl", "SkyboxPS.hlsl"}) {
        const QString path = QDir(dir).filePath(QString::fromLatin1(pilot));
        if (QFileInfo(path).exists() && !desired.contains(path))
        {
            desired.push_back(path);
        }
    }
    if (!desired.isEmpty())
    {
        shaderHotReloadWatcher_->addPaths(desired);
    }
}

void ShaderManager::Impl::onShaderHotReloadFileChanged(const QString& path)
{
    reloadSpriteShaders();
    reloadThickLineAndGizmoShaders();
    reloadDotLineShaders();
    reloadRemainingGraphicsShaders();
    ArtifactCore::reloadShaderFromFile(path.toStdString());
    ArtifactCore::processShaderHotReloadCommands({});
    syncShaderHotReloadWatcher();
}

void ShaderManager::Impl::onShaderHotReloadDirectoryChanged()
{
    syncShaderHotReloadWatcher();
    reloadSpriteShaders();
    reloadThickLineAndGizmoShaders();
    reloadDotLineShaders();
    reloadRemainingGraphicsShaders();
    // An executor may have registered after the watcher was synced, so the
    // edit that triggered this may not be in the file watch set yet. The
    // registry hash check makes this a no-op for unchanged files.
    for (const std::string& file : ArtifactCore::shaderHotReloadWatchedFiles())
    {
        ArtifactCore::reloadShaderFromFile(file);
    }
    // External drivers (e.g. an AI desktop app) drop req-*.json files
    // into <hotReloadDir>/commands; executing them here also covers the
    // case where the commands dir was created after the last sync.
    if (ArtifactCore::processShaderHotReloadCommands({}))
    {
        syncShaderHotReloadWatcher();
    }
}

void ShaderManager::Impl::createLineFamilyPSOs()
{
    if (!device_) {
        return;
    }

    static const LayoutElement lineLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},
        LayoutElement{1, 0, 4, VT_FLOAT32, false}
    };
    static const ShaderResourceVariableDesc lineVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC }
    };

    GraphicsPipelineStateCreateInfo lineInfo;
    lineInfo.PSODesc.Name = "DrawLine PSO";
    lineInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    lineInfo.pPSOCache = psoCache_.RawPtr();
    lineInfo.pVS = lineShaders_.VS;
    lineInfo.pPS = lineShaders_.PS;
    auto& lineGP = lineInfo.GraphicsPipeline;
    lineGP.NumRenderTargets = 1;
    lineGP.RTVFormats[0] = rtvFormat_;
    lineGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_LINE_LIST;
    lineGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    lineGP.DepthStencilDesc.DepthEnable = False;
    lineGP.InputLayout.LayoutElements = lineLayoutElems;
    lineGP.InputLayout.NumElements = _countof(lineLayoutElems);
    lineInfo.PSODesc.ResourceLayout.Variables = lineVars;
    lineInfo.PSODesc.ResourceLayout.NumVariables = _countof(lineVars);
    lineInfo_ = lineInfo;
    device_->CreateGraphicsPipelineState(lineInfo, &linePsoAndSrb_.pPSO);
    if (linePsoAndSrb_.pPSO) {
        linePsoAndSrb_.pPSO->CreateShaderResourceBinding(&linePsoAndSrb_.pSRB, true);
    }

    static const LayoutElement solidLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false, 0, 6 * sizeof(float)}
    };
    static const ShaderResourceVariableDesc solidVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "ColorBuffer", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };

    GraphicsPipelineStateCreateInfo solidInfo;
    solidInfo.PSODesc.Name = "DrawSolidRect PSO";
    solidInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    solidInfo.pPSOCache = psoCache_.RawPtr();
    solidInfo.pVS = solidShaders_.VS;
    solidInfo.pPS = solidShaders_.PS;
    auto& solidGP = solidInfo.GraphicsPipeline;
    solidGP.NumRenderTargets = 1;
    solidGP.RTVFormats[0] = rtvFormat_;
    solidGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    solidGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    solidGP.DepthStencilDesc.DepthEnable = False;
    auto& solidBlend = solidGP.BlendDesc.RenderTargets[0];
    solidBlend.BlendEnable = True;
    solidBlend.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    solidBlend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    solidBlend.BlendOp = BLEND_OPERATION_ADD;
    solidBlend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    solidBlend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    solidBlend.BlendOpAlpha = BLEND_OPERATION_ADD;
    solidBlend.RenderTargetWriteMask = COLOR_MASK_ALL;
    solidGP.InputLayout.LayoutElements = solidLayoutElems;
    solidGP.InputLayout.NumElements = _countof(solidLayoutElems);
    solidInfo.PSODesc.ResourceLayout.Variables = solidVars;
    solidInfo.PSODesc.ResourceLayout.NumVariables = _countof(solidVars);
    solidInfo_ = solidInfo;
    device_->CreateGraphicsPipelineState(solidInfo, &solidRectPsoAndSrb_.pPSO);
    if (solidRectPsoAndSrb_.pPSO) {
        solidRectPsoAndSrb_.pPSO->CreateShaderResourceBinding(&solidRectPsoAndSrb_.pSRB, true);
    }

    GraphicsPipelineStateCreateInfo transformInfo = solidInfo;
    transformInfo.PSODesc.Name = "DrawSolidRectTransform PSO";
    transformInfo.pPSOCache = psoCache_.RawPtr();
    transformInfo.pVS = solidRectTransformShaders_.VS;
    transformInfo.pPS = solidRectTransformShaders_.PS;
    transformInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    solidRectTransformInfo_ = transformInfo;
    device_->CreateGraphicsPipelineState(transformInfo, &solidRectTransformPsoAndSrb_.pPSO);
    if (solidRectTransformPsoAndSrb_.pPSO) {
        solidRectTransformPsoAndSrb_.pPSO->CreateShaderResourceBinding(&solidRectTransformPsoAndSrb_.pSRB, true);
    }

    static const ShaderResourceVariableDesc gradientVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "GradientCB",  SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };
    GraphicsPipelineStateCreateInfo gradientInfo = transformInfo;
    gradientInfo.PSODesc.Name = "DrawGradientRect PSO";
    gradientInfo.pVS = gradientTransformShaders_.VS;
    gradientInfo.pPS = gradientTransformShaders_.PS;
    gradientInfo.PSODesc.ResourceLayout.Variables = gradientVars;
    gradientInfo.PSODesc.ResourceLayout.NumVariables = _countof(gradientVars);
    gradientInfo_ = gradientInfo;
    device_->CreateGraphicsPipelineState(gradientInfo, &gradientRectPsoAndSrb_.pPSO);
    if (gradientRectPsoAndSrb_.pPSO) {
        gradientRectPsoAndSrb_.pPSO->CreateShaderResourceBinding(&gradientRectPsoAndSrb_.pSRB, true);
    }

    // SolidTriangle PSO uses thickLine shaders (pos+color per vertex) so that canvas-space
    // vertex positions are not misinterpreted as UV [0,1] by the edge-antialias PS logic.
    static const ShaderResourceVariableDesc triVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC }
    };
    GraphicsPipelineStateCreateInfo triangleInfo = solidInfo;
    triangleInfo.PSODesc.Name = "DrawSolidTriangle PSO";
    triangleInfo.pPSOCache = psoCache_.RawPtr();
    triangleInfo.pVS = thickLineShaders_.VS;
    triangleInfo.pPS = thickLineShaders_.PS;
    triangleInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    triangleInfo.GraphicsPipeline.InputLayout.LayoutElements = lineLayoutElems;
    triangleInfo.GraphicsPipeline.InputLayout.NumElements = _countof(lineLayoutElems);
    triangleInfo.PSODesc.ResourceLayout.Variables    = triVars;
    triangleInfo.PSODesc.ResourceLayout.NumVariables = _countof(triVars);
    solidTriangleInfo_ = triangleInfo;
    device_->CreateGraphicsPipelineState(triangleInfo, &solidTrianglePsoAndSrb_.pPSO);
    if (solidTrianglePsoAndSrb_.pPSO) {
        solidTrianglePsoAndSrb_.pPSO->CreateShaderResourceBinding(&solidTrianglePsoAndSrb_.pSRB, true);
    }

    // Outline Rect PSO
    static const LayoutElement outlineLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},
        LayoutElement{1, 0, 4, VT_FLOAT32, false}
    };
    static const ShaderResourceVariableDesc outlineVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "ColorBuffer", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "OutlineParams", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };

    GraphicsPipelineStateCreateInfo outlineInfo;
    outlineInfo.PSODesc.Name = "DrawOutlineRect PSO";
    outlineInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    outlineInfo.pPSOCache = psoCache_.RawPtr();
    outlineInfo.pVS = outlineShaders_.VS;
    outlineInfo.pPS = outlineShaders_.PS;
    auto& outlineGP = outlineInfo.GraphicsPipeline;
    outlineGP.NumRenderTargets = 1;
    outlineGP.RTVFormats[0] = rtvFormat_;
    outlineGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    outlineGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    outlineGP.DepthStencilDesc.DepthEnable = False;
    auto& outlineBlend = outlineGP.BlendDesc.RenderTargets[0];
    outlineBlend.BlendEnable = True;
    outlineBlend.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    outlineBlend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    outlineBlend.BlendOp = BLEND_OPERATION_ADD;
    outlineBlend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    outlineBlend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    outlineBlend.BlendOpAlpha = BLEND_OPERATION_ADD;
    outlineBlend.RenderTargetWriteMask = COLOR_MASK_ALL;
    outlineGP.InputLayout.LayoutElements = outlineLayoutElems;
    outlineGP.InputLayout.NumElements = _countof(outlineLayoutElems);
    outlineInfo.PSODesc.ResourceLayout.Variables = outlineVars;
    outlineInfo.PSODesc.ResourceLayout.NumVariables = _countof(outlineVars);
    outlineInfo_ = outlineInfo;
    device_->CreateGraphicsPipelineState(outlineInfo, &outlinePsoAndSrb_.pPSO);
    if (outlinePsoAndSrb_.pPSO) {
        outlinePsoAndSrb_.pPSO->CreateShaderResourceBinding(&outlinePsoAndSrb_.pSRB, true);
    }

    // Batch Solid Rect PSO (pass-through VS, vertex color PS, no ColorBuffer)
    static const LayoutElement batchLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},
        LayoutElement{1, 0, 4, VT_FLOAT32, false}
    };

    batchVsSource_ = spriteShaderOverrideSource(
        "BatchSolidRectVS.hlsl", ArtifactCore::drawBatchSolidRectVSSource.toStdString());
    batchPsSource_ = spriteShaderOverrideSource(
        "BatchSolidRectPS.hlsl", g_qsBatchSolidColorPSSource.toStdString());
    batchVsHash_ = shaderTextSha256(batchVsSource_);
    batchPsHash_ = shaderTextSha256(batchPsSource_);

    ShaderCreateInfo batchVsInfo;
    batchVsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    batchVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    batchVsInfo.Desc.Name = "BatchSolidRectVertexShader";
    batchVsInfo.Source = batchVsSource_.c_str();
    batchVsInfo.SourceLength = static_cast<Uint32>(batchVsSource_.size());
    device_->CreateShader(batchVsInfo, &batchSolidRectShaders_.VS);

    ShaderCreateInfo batchPsInfo;
    batchPsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    batchPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    batchPsInfo.Desc.Name = "BatchSolidRectPixelShader";
    batchPsInfo.Source = batchPsSource_.c_str();
    batchPsInfo.SourceLength = static_cast<Uint32>(batchPsSource_.size());
    device_->CreateShader(batchPsInfo, &batchSolidRectShaders_.PS);

    GraphicsPipelineStateCreateInfo batchInfo;
    batchInfo.PSODesc.Name = "BatchSolidRect PSO";
    batchInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    batchInfo.pPSOCache = psoCache_.RawPtr();
    batchInfo.pVS = batchSolidRectShaders_.VS;
    batchInfo.pPS = batchSolidRectShaders_.PS;
    auto& batchGP = batchInfo.GraphicsPipeline;
    batchGP.NumRenderTargets = 1;
    batchGP.RTVFormats[0] = rtvFormat_;
    batchGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    batchGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    batchGP.DepthStencilDesc.DepthEnable = False;
    auto& batchBlend = batchGP.BlendDesc.RenderTargets[0];
    batchBlend.BlendEnable = True;
    batchBlend.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    batchBlend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    batchBlend.BlendOp = BLEND_OPERATION_ADD;
    batchBlend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    batchBlend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    batchBlend.BlendOpAlpha = BLEND_OPERATION_ADD;
    batchBlend.RenderTargetWriteMask = COLOR_MASK_ALL;
    batchGP.InputLayout.LayoutElements = batchLayoutElems;
    batchGP.InputLayout.NumElements = _countof(batchLayoutElems);
    batchInfo.PSODesc.ResourceLayout.Variables = nullptr;
    batchInfo.PSODesc.ResourceLayout.NumVariables = 0;
    batchSolidRectInfo_ = batchInfo;
    device_->CreateGraphicsPipelineState(batchInfo, &batchSolidRectPsoAndSrb_.pPSO);
    if (batchSolidRectPsoAndSrb_.pPSO) {
        batchSolidRectPsoAndSrb_.pPSO->CreateShaderResourceBinding(&batchSolidRectPsoAndSrb_.pSRB, true);
    }

    // AA Batch Solid Rect PSO: pass-through VS with UV, fwidth-AA PS, vertex color
    static const LayoutElement batchAALayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},  // pos (NDC)
        LayoutElement{1, 0, 4, VT_FLOAT32, false},  // color
        LayoutElement{2, 0, 2, VT_FLOAT32, false},  // uv (0-1 unit quad)
    };

    batchAaVsSource_ = spriteShaderOverrideSource(
        "BatchSolidRectAAVS.hlsl", k_batchSolidRectAAVS.toStdString());
    batchAaPsSource_ = spriteShaderOverrideSource(
        "BatchSolidRectAAPS.hlsl", k_batchSolidRectAAPS.toStdString());
    batchAaVsHash_ = shaderTextSha256(batchAaVsSource_);
    batchAaPsHash_ = shaderTextSha256(batchAaPsSource_);

    ShaderCreateInfo batchAAVsInfo;
    batchAAVsInfo.SourceLanguage  = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    batchAAVsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
    batchAAVsInfo.Desc.Name       = "BatchSolidRectAAVertexShader";
    batchAAVsInfo.Source          = batchAaVsSource_.c_str();
    batchAAVsInfo.SourceLength    = static_cast<Uint32>(batchAaVsSource_.size());
    device_->CreateShader(batchAAVsInfo, &batchSolidRectAAShaders_.VS);

    ShaderCreateInfo batchAAPsInfo;
    batchAAPsInfo.SourceLanguage  = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
    batchAAPsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
    batchAAPsInfo.Desc.Name       = "BatchSolidRectAAPixelShader";
    batchAAPsInfo.Source          = batchAaPsSource_.c_str();
    batchAAPsInfo.SourceLength    = static_cast<Uint32>(batchAaPsSource_.size());
    device_->CreateShader(batchAAPsInfo, &batchSolidRectAAShaders_.PS);

    GraphicsPipelineStateCreateInfo batchAAInfo;
    batchAAInfo.PSODesc.Name        = "BatchSolidRectAA PSO";
    batchAAInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    batchAAInfo.pPSOCache            = psoCache_.RawPtr();
    batchAAInfo.pVS                  = batchSolidRectAAShaders_.VS;
    batchAAInfo.pPS                  = batchSolidRectAAShaders_.PS;
    auto& batchAAGP                  = batchAAInfo.GraphicsPipeline;
    batchAAGP.NumRenderTargets       = 1;
    batchAAGP.RTVFormats[0]          = rtvFormat_;
    batchAAGP.PrimitiveTopology      = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    batchAAGP.RasterizerDesc.CullMode      = CULL_MODE_NONE;
    batchAAGP.DepthStencilDesc.DepthEnable = False;
    auto& batchAABlend = batchAAGP.BlendDesc.RenderTargets[0];
    batchAABlend.BlendEnable            = True;
    batchAABlend.SrcBlend               = BLEND_FACTOR_SRC_ALPHA;
    batchAABlend.DestBlend              = BLEND_FACTOR_INV_SRC_ALPHA;
    batchAABlend.BlendOp                = BLEND_OPERATION_ADD;
    batchAABlend.SrcBlendAlpha          = BLEND_FACTOR_ONE;
    batchAABlend.DestBlendAlpha         = BLEND_FACTOR_INV_SRC_ALPHA;
    batchAABlend.BlendOpAlpha           = BLEND_OPERATION_ADD;
    batchAABlend.RenderTargetWriteMask  = COLOR_MASK_ALL;
    batchAAGP.InputLayout.LayoutElements = batchAALayoutElems;
    batchAAGP.InputLayout.NumElements    = _countof(batchAALayoutElems);
    batchAAInfo.PSODesc.ResourceLayout.Variables    = nullptr;
    batchAAInfo.PSODesc.ResourceLayout.NumVariables = 0;
    batchAaInfo_ = batchAAInfo;
    device_->CreateGraphicsPipelineState(batchAAInfo, &batchSolidRectAAPsoAndSrb_.pPSO);
    if (batchSolidRectAAPsoAndSrb_.pPSO) {
        batchSolidRectAAPsoAndSrb_.pPSO->CreateShaderResourceBinding(&batchSolidRectAAPsoAndSrb_.pSRB, true);
    }
}

std::string ShaderManager::Impl::spriteShaderOverrideSource(
    const char* fileName, const std::string& embeddedSource) const
{
    if (!ArtifactCore::shaderHotReloadEnabled())
    {
        return embeddedSource;
    }
    const QString path = QDir(QString::fromStdString(ArtifactCore::shaderHotReloadDirectory()))
                             .filePath(QString::fromLatin1(fileName));
    std::string overrideSource;
    return readShaderFileText(path, overrideSource) ? overrideSource : embeddedSource;
}

bool ShaderManager::Impl::createDrawSpritePipeline(
    IShader* vs, IShader* ps, PSOAndSRB& out,
    GraphicsPipelineStateCreateInfo& outInfo)
{
    static const LayoutElement spriteLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},
        LayoutElement{1, 0, 2, VT_FLOAT32, false},
        LayoutElement{2, 0, 4, VT_FLOAT32, false}
    };
    static const ShaderResourceVariableDesc spriteVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_texture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_sampler", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };

    GraphicsPipelineStateCreateInfo spriteInfo;
    spriteInfo.PSODesc.Name = "DrawSprite PSO";
    spriteInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    spriteInfo.pPSOCache = psoCache_.RawPtr();
    spriteInfo.pVS = vs;
    spriteInfo.pPS = ps;
    auto& spriteGP = spriteInfo.GraphicsPipeline;
    spriteGP.NumRenderTargets = 1;
    spriteGP.RTVFormats[0] = rtvFormat_;
    spriteGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    spriteGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    spriteGP.DepthStencilDesc.DepthEnable = False;
    auto& spriteBlend = spriteGP.BlendDesc.RenderTargets[0];
    spriteBlend.BlendEnable = True;
    spriteBlend.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    spriteBlend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    spriteBlend.BlendOp = BLEND_OPERATION_ADD;
    spriteBlend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    spriteBlend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    spriteBlend.BlendOpAlpha = BLEND_OPERATION_ADD;
    spriteBlend.RenderTargetWriteMask = COLOR_MASK_ALL;
    spriteGP.InputLayout.LayoutElements = spriteLayoutElems;
    spriteGP.InputLayout.NumElements = _countof(spriteLayoutElems);
    spriteInfo.PSODesc.ResourceLayout.Variables = spriteVars;
    spriteInfo.PSODesc.ResourceLayout.NumVariables = _countof(spriteVars);
    const bool vrsEnabled = device_->GetDeviceInfo().Features.VariableRateShading != DEVICE_FEATURE_STATE_DISABLED;
    if (vrsEnabled && (device_->GetAdapterInfo().ShadingRate.CapFlags & SHADING_RATE_CAP_FLAG_PER_PRIMITIVE)) {
        spriteInfo.GraphicsPipeline.ShadingRateFlags = PIPELINE_SHADING_RATE_FLAG_PER_PRIMITIVE;
    } else {
        spriteInfo.GraphicsPipeline.ShadingRateFlags = PIPELINE_SHADING_RATE_FLAG_NONE;
        if (device_->GetAdapterInfo().ShadingRate.CapFlags & SHADING_RATE_CAP_FLAG_PER_PRIMITIVE) {
            qWarning() << "[ShaderManager] Per-primitive shading rate is supported by the adapter,"
                       << "but VariableRateShading is disabled for this device. PSOs will be created without ShadingRateFlags.";
        }
    }
    outInfo = spriteInfo;
    device_->CreateGraphicsPipelineState(spriteInfo, &out.pPSO);
    if (out.pPSO) {
        out.pPSO->CreateShaderResourceBinding(&out.pSRB, true);
    } else {
        qWarning() << "[ShaderManager] Failed to create PSO:" << "DrawSprite PSO";
        return false;
    }
    return true;
}

bool ShaderManager::Impl::reloadSpriteShaders()
{
    if (!device_ || !ArtifactCore::shaderHotReloadEnabled())
    {
        return false;
    }
    const QString dir = QString::fromStdString(ArtifactCore::shaderHotReloadDirectory());
    std::string vsSource;
    std::string psSource;
    std::string currentVsHash;
    std::string currentPsHash;
    IShader* transformVs = nullptr;
    IShader* maskedPs = nullptr;
    IShader* glyphPs = nullptr;
    IShader* clonerVs = nullptr;
    bool hasTransform = false;
    bool hasMasked = false;
    bool hasGlyph = false;
    bool hasCloner = false;
    {
        std::lock_guard lock(spriteMutex_);
        vsSource = spriteVsSource_;
        psSource = spritePsSource_;
        currentVsHash = spriteVsHash_;
        currentPsHash = spritePsHash_;
        transformVs = spriteTransformShaders_.VS;
        maskedPs = maskedSpriteShaders_.PS;
        glyphPs = glyphQuadShaders_.PS;
        clonerVs = clonerSpriteTransformVS_.RawPtr();
        hasTransform = spriteTransformPsoAndSrb_.pPSO != nullptr;
        hasMasked = maskedSpritePsoAndSrb_.pPSO != nullptr;
        hasGlyph = glyphQuadPsoAndSrb_.pPSO != nullptr;
        hasCloner = hasClonerSpriteInfo_;
    }
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SpriteVS.hlsl")), vsSource);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SpritePS.hlsl")), psSource);
    const std::string vsHash = shaderTextSha256(vsSource);
    const std::string psHash = shaderTextSha256(psSource);
    if (vsHash == currentVsHash && psHash == currentPsHash)
    {
        return false;
    }

    IShader* newVs = nullptr;
    {
        ShaderCreateInfo vsInfo;
        vsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
        vsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
        vsInfo.Desc.Name = "SpriteVertexShader";
        vsInfo.Source = vsSource.c_str();
        vsInfo.SourceLength = static_cast<Uint32>(vsSource.size());
        device_->CreateShader(vsInfo, &newVs);
    }
    if (!newVs)
    {
        qWarning() << "[ShaderManager] sprite hot reload: VS compile failed, keeping current pipeline";
        return false;
    }
    IShader* newPs = nullptr;
    {
        ShaderCreateInfo psInfo;
        psInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
        psInfo.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
        psInfo.Desc.Name = "SpritePixelShader";
        psInfo.Source = psSource.c_str();
        psInfo.SourceLength = static_cast<Uint32>(psSource.size());
        device_->CreateShader(psInfo, &newPs);
    }
    if (!newPs)
    {
        qWarning() << "[ShaderManager] sprite hot reload: PS compile failed, keeping current pipeline";
        newVs->Release();
        return false;
    }
    // Masked sprite owns a separate VS object built from the same source
    // (mirrors createShaders); recreate it alongside the shared VS.
    IShader* newMaskedVs = nullptr;
    {
        ShaderCreateInfo vsInfo;
        vsInfo.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
        vsInfo.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
        vsInfo.Desc.Name = "SpriteVertexShader";
        vsInfo.Source = vsSource.c_str();
        vsInfo.SourceLength = static_cast<Uint32>(vsSource.size());
        device_->CreateShader(vsInfo, &newMaskedVs);
    }
    const auto releaseShaderTemps = [&]() {
        if (newVs) newVs->Release();
        if (newPs) newPs->Release();
        if (newMaskedVs) newMaskedVs->Release();
    };
    if (!newMaskedVs)
    {
        qWarning() << "[ShaderManager] sprite hot reload: masked VS compile failed, keeping current pipeline";
        releaseShaderTemps();
        return false;
    }

    PSOAndSRB newPair;
    GraphicsPipelineStateCreateInfo usedInfo;
    if (!createDrawSpritePipeline(newVs, newPs, newPair, usedInfo))
    {
        releaseShaderTemps();
        return false;
    }

    // Rebuild every PSO that shares the sprite shaders, reusing the
    // saved create-infos verbatim (only pVS/pPS swapped). All-or-nothing:
    // any failure keeps the current pipeline set untouched.
    const auto buildPso = [this](const GraphicsPipelineStateCreateInfo& saved,
                                 IShader* vs, IShader* ps, PSOAndSRB& out) {
        GraphicsPipelineStateCreateInfo info = saved;
        info.pVS = vs;
        info.pPS = ps;
        device_->CreateGraphicsPipelineState(info, &out.pPSO);
        if (!out.pPSO)
        {
            return false;
        }
        out.pPSO->CreateShaderResourceBinding(&out.pSRB, true);
        return out.pSRB != nullptr;
    };
    PSOAndSRB transformPair;
    PSOAndSRB maskedPair;
    PSOAndSRB glyphPair;
    PSOAndSRB clonerPair;
    bool built = true;
    if (hasTransform)
    {
        built = buildPso(spriteTransformInfo_, transformVs, newPs, transformPair);
    }
    if (built && hasMasked)
    {
        built = buildPso(maskedSpriteInfo_, newMaskedVs, maskedPs, maskedPair);
    }
    if (built && hasGlyph)
    {
        built = buildPso(glyphInfo_, newVs, glyphPs, glyphPair);
    }
    if (built && hasCloner)
    {
        built = buildPso(clonerSpriteInfo_, clonerVs, newPs, clonerPair);
    }
    if (!built)
    {
        qWarning() << "[ShaderManager] sprite hot reload: dependent PSO build failed, keeping current pipelines";
        releaseShaderTemps();
        return false;
    }

    {
        std::lock_guard lock(spriteMutex_);
        if (spriteShaders_.VS) spriteShaders_.VS->Release();
        if (spriteShaders_.PS) spriteShaders_.PS->Release();
        spriteShaders_.VS = newVs;
        spriteShaders_.PS = newPs;
        spritePsoAndSrb_ = std::move(newPair);
        if (hasTransform)
        {
            if (spriteTransformShaders_.PS) spriteTransformShaders_.PS->Release();
            newPs->AddRef();
            spriteTransformShaders_.PS = newPs;
            spriteTransformPsoAndSrb_ = std::move(transformPair);
        }
        if (maskedSpriteShaders_.VS) maskedSpriteShaders_.VS->Release();
        maskedSpriteShaders_.VS = newMaskedVs;
        if (hasMasked)
        {
            maskedSpritePsoAndSrb_ = std::move(maskedPair);
        }
        if (hasGlyph)
        {
            if (glyphQuadShaders_.VS) glyphQuadShaders_.VS->Release();
            newVs->AddRef();
            glyphQuadShaders_.VS = newVs;
            glyphQuadPsoAndSrb_ = std::move(glyphPair);
        }
        if (hasCloner)
        {
            clonerSpriteTransformPsoAndSrb_ = std::move(clonerPair);
        }
        spriteVsSource_ = vsSource;
        spritePsSource_ = psSource;
        spriteVsHash_ = vsHash;
        spritePsHash_ = psHash;
    }
    pipelineGeneration_.fetch_add(1, std::memory_order_release);
    qInfo() << "[ShaderManager] sprite shaders hot-reloaded";
    return true;
}

bool ShaderManager::Impl::reloadThickLineAndGizmoShaders()
{
    if (!device_ || !ArtifactCore::shaderHotReloadEnabled())
    {
        return false;
    }
    const QString dir = QString::fromStdString(ArtifactCore::shaderHotReloadDirectory());
    std::string vsSource;
    std::string psSource;
    std::string gizmoSource;
    std::string currentVsHash;
    std::string currentPsHash;
    std::string currentGizmoHash;
    bool hasLine = false;
    bool hasThick = false;
    bool hasTriangle = false;
    bool hasGizmo = false;
    bool hasGizmoTriangle = false;
    {
        std::lock_guard lock(thickMutex_);
        vsSource = thickLineVsSource_;
        psSource = thickLinePsSource_;
        gizmoSource = gizmoVsSource_;
        currentVsHash = thickLineVsHash_;
        currentPsHash = thickLinePsHash_;
        currentGizmoHash = gizmoVsHash_;
        hasLine = linePsoAndSrb_.pPSO != nullptr;
        hasThick = thickLinePsoAndSrb_.pPSO != nullptr;
        hasTriangle = solidTrianglePsoAndSrb_.pPSO != nullptr;
        hasGizmo = gizmo3DPsoAndSrb_.pPSO != nullptr;
        hasGizmoTriangle = gizmo3DTrianglePsoAndSrb_.pPSO != nullptr;
    }
    readShaderFileText(QDir(dir).filePath(QStringLiteral("ThickLineVS.hlsl")), vsSource);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("ThickLinePS.hlsl")), psSource);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("GizmoVS.hlsl")), gizmoSource);
    const std::string vsHash = shaderTextSha256(vsSource);
    const std::string psHash = shaderTextSha256(psSource);
    const std::string gizmoHash = shaderTextSha256(gizmoSource);
    if (vsHash == currentVsHash && psHash == currentPsHash && gizmoHash == currentGizmoHash)
    {
        return false;
    }

    const auto createShader = [this](const char* name, SHADER_TYPE type,
                                     const std::string& source) -> IShader* {
        ShaderCreateInfo info;
        info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
        info.Desc.ShaderType = type;
        info.Desc.Name = name;
        info.EntryPoint = "main";
        info.Source = source.c_str();
        info.SourceLength = static_cast<Uint32>(source.size());
        IShader* shader = nullptr;
        device_->CreateShader(info, &shader);
        return shader;
    };
    IShader* newLineVs = createShader("LayerEditorVertexShader", SHADER_TYPE_VERTEX, vsSource);
    IShader* newLinePs = newLineVs
        ? createShader("LayerEditorVertexMyPixelShader", SHADER_TYPE_PIXEL, psSource) : nullptr;
    IShader* newThickVs = newLinePs
        ? createShader("ThickLineVertexShader", SHADER_TYPE_VERTEX, vsSource) : nullptr;
    IShader* newThickPs = newThickVs
        ? createShader("ThickLinePixelShader", SHADER_TYPE_PIXEL, psSource) : nullptr;
    IShader* newGizmoVs = newThickPs
        ? createShader("Gizmo3D VS", SHADER_TYPE_VERTEX, gizmoSource) : nullptr;
    const auto releaseShaderTemps = [&]() {
        if (newLineVs) newLineVs->Release();
        if (newLinePs) newLinePs->Release();
        if (newThickVs) newThickVs->Release();
        if (newThickPs) newThickPs->Release();
        if (newGizmoVs) newGizmoVs->Release();
    };
    if (!newGizmoVs)
    {
        qWarning() << "[ShaderManager] thick-line/gizmo hot reload: shader compile failed, keeping current pipelines";
        releaseShaderTemps();
        return false;
    }

    const auto buildPso = [this](const GraphicsPipelineStateCreateInfo& saved,
                                 IShader* vs, IShader* ps, PSOAndSRB& out) {
        GraphicsPipelineStateCreateInfo info = saved;
        info.pVS = vs;
        info.pPS = ps;
        device_->CreateGraphicsPipelineState(info, &out.pPSO);
        if (!out.pPSO)
        {
            return false;
        }
        out.pPSO->CreateShaderResourceBinding(&out.pSRB, true);
        return out.pSRB != nullptr;
    };
    PSOAndSRB linePair;
    PSOAndSRB thickPair;
    PSOAndSRB trianglePair;
    PSOAndSRB gizmoPair;
    PSOAndSRB gizmoTrianglePair;
    bool built = true;
    if (hasLine)
    {
        built = buildPso(lineInfo_, newLineVs, newLinePs, linePair);
    }
    if (built && hasThick)
    {
        built = buildPso(thickLineInfo_, newThickVs, newThickPs, thickPair);
    }
    if (built && hasTriangle)
    {
        built = buildPso(solidTriangleInfo_, newThickVs, newThickPs, trianglePair);
    }
    if (built && hasGizmo)
    {
        built = buildPso(gizmoInfo_, newGizmoVs, newLinePs, gizmoPair);
    }
    if (built && hasGizmoTriangle)
    {
        built = buildPso(gizmoTriangleInfo_, newGizmoVs, newLinePs, gizmoTrianglePair);
    }
    if (!built)
    {
        qWarning() << "[ShaderManager] thick-line/gizmo hot reload: PSO build failed, keeping current pipelines";
        releaseShaderTemps();
        return false;
    }

    {
        std::lock_guard lock(thickMutex_);
        if (lineShaders_.VS) lineShaders_.VS->Release();
        if (lineShaders_.PS) lineShaders_.PS->Release();
        lineShaders_.VS = newLineVs;
        lineShaders_.PS = newLinePs;
        if (hasLine)
        {
            linePsoAndSrb_ = std::move(linePair);
        }
        if (thickLineShaders_.VS) thickLineShaders_.VS->Release();
        if (thickLineShaders_.PS) thickLineShaders_.PS->Release();
        thickLineShaders_.VS = newThickVs;
        thickLineShaders_.PS = newThickPs;
        if (hasThick)
        {
            thickLinePsoAndSrb_ = std::move(thickPair);
        }
        if (hasTriangle)
        {
            solidTrianglePsoAndSrb_ = std::move(trianglePair);
        }
        if (gizmo3DShaders_.VS) gizmo3DShaders_.VS->Release();
        if (gizmo3DShaders_.PS) gizmo3DShaders_.PS->Release();
        gizmo3DShaders_.VS = newGizmoVs;
        newLinePs->AddRef();
        gizmo3DShaders_.PS = newLinePs;
        if (hasGizmo)
        {
            gizmo3DPsoAndSrb_ = std::move(gizmoPair);
        }
        if (hasGizmoTriangle)
        {
            gizmo3DTrianglePsoAndSrb_ = std::move(gizmoTrianglePair);
        }
        thickLineVsSource_ = vsSource;
        thickLinePsSource_ = psSource;
        gizmoVsSource_ = gizmoSource;
        thickLineVsHash_ = vsHash;
        thickLinePsHash_ = psHash;
        gizmoVsHash_ = gizmoHash;
    }
    pipelineGeneration_.fetch_add(1, std::memory_order_release);
    qInfo() << "[ShaderManager] thick-line/gizmo shaders hot-reloaded";
    return true;
}

bool ShaderManager::Impl::reloadDotLineShaders()
{
    if (!device_ || !ArtifactCore::shaderHotReloadEnabled())
    {
        return false;
    }
    const QString dir = QString::fromStdString(ArtifactCore::shaderHotReloadDirectory());
    std::string vsSource;
    std::string psSource;
    std::string currentVsHash;
    std::string currentPsHash;
    bool hasDotLine = false;
    {
        std::lock_guard lock(thickMutex_);
        vsSource = dotLineVsSource_;
        psSource = dotLinePsSource_;
        currentVsHash = dotLineVsHash_;
        currentPsHash = dotLinePsHash_;
        hasDotLine = dotLinePsoAndSrb_.pPSO != nullptr;
    }
    readShaderFileText(QDir(dir).filePath(QStringLiteral("DotLineVS.hlsl")), vsSource);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("DotLinePS.hlsl")), psSource);
    const std::string vsHash = shaderTextSha256(vsSource);
    const std::string psHash = shaderTextSha256(psSource);
    if (vsHash == currentVsHash && psHash == currentPsHash)
    {
        return false;
    }

    const auto createShader = [this](const char* name, SHADER_TYPE type,
                                     const std::string& source) -> IShader* {
        ShaderCreateInfo info;
        info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
        info.Desc.ShaderType = type;
        info.Desc.Name = name;
        info.EntryPoint = "main";
        info.Source = source.c_str();
        info.SourceLength = static_cast<Uint32>(source.size());
        IShader* shader = nullptr;
        device_->CreateShader(info, &shader);
        return shader;
    };
    IShader* newVs = createShader("DotLineVertexShader", SHADER_TYPE_VERTEX, vsSource);
    IShader* newPs = newVs
        ? createShader("DotLinePixelShader", SHADER_TYPE_PIXEL, psSource) : nullptr;
    const auto releaseShaderTemps = [&]() {
        if (newVs) newVs->Release();
        if (newPs) newPs->Release();
    };
    if (!newPs)
    {
        qWarning() << "[ShaderManager] dot-line hot reload: shader compile failed, keeping current pipeline";
        releaseShaderTemps();
        return false;
    }

    PSOAndSRB newPair;
    if (hasDotLine)
    {
        GraphicsPipelineStateCreateInfo info = dotLineInfo_;
        info.pVS = newVs;
        info.pPS = newPs;
        device_->CreateGraphicsPipelineState(info, &newPair.pPSO);
        if (!newPair.pPSO)
        {
            qWarning() << "[ShaderManager] dot-line hot reload: PSO build failed, keeping current pipeline";
            releaseShaderTemps();
            return false;
        }
        newPair.pPSO->CreateShaderResourceBinding(&newPair.pSRB, true);
        if (!newPair.pSRB)
        {
            releaseShaderTemps();
            return false;
        }
    }

    {
        std::lock_guard lock(thickMutex_);
        if (dotLineShaders_.VS) dotLineShaders_.VS->Release();
        if (dotLineShaders_.PS) dotLineShaders_.PS->Release();
        dotLineShaders_.VS = newVs;
        dotLineShaders_.PS = newPs;
        if (hasDotLine)
        {
            dotLinePsoAndSrb_ = std::move(newPair);
        }
        dotLineVsSource_ = vsSource;
        dotLinePsSource_ = psSource;
        dotLineVsHash_ = vsHash;
        dotLinePsHash_ = psHash;
    }
    pipelineGeneration_.fetch_add(1, std::memory_order_release);
    qInfo() << "[ShaderManager] dot-line shaders hot-reloaded";
    return true;
}

bool ShaderManager::Impl::reloadRemainingGraphicsShaders()
{
    if (!device_ || !ArtifactCore::shaderHotReloadEnabled())
    {
        return false;
    }
    const QString dir = QString::fromStdString(ArtifactCore::shaderHotReloadDirectory());
    // Snapshot current effective sources/hashes and which PSOs exist.
    std::string solidVs = solidVsSource_;
    std::string solidPs = solidPsSource_;
    std::string solidTransformVs = solidTransformVsSource_;
    std::string gradientPs = gradientPsSource_;
    std::string outlineVs = outlineVsSource_;
    std::string outlinePs = outlinePsSource_;
    std::string checkerPs = checkerPsSource_;
    std::string gridPs = gridPsSource_;
    std::string batchVs = batchVsSource_;
    std::string batchPs = batchPsSource_;
    std::string batchAaVs = batchAaVsSource_;
    std::string batchAaPs = batchAaPsSource_;
    std::string skyboxVs = skyboxVsSource_;
    std::string skyboxPs = skyboxPsSource_;
    bool hasSolid = false;
    bool hasSolidTransform = false;
    bool hasGradient = false;
    bool hasOutline = false;
    bool hasChecker = false;
    bool hasGrid = false;
    bool hasBatch = false;
    bool hasBatchAa = false;
    bool hasSkybox = false;
    {
        std::lock_guard lock(thickMutex_);
        hasSolid = solidRectPsoAndSrb_.pPSO != nullptr;
        hasSolidTransform = solidRectTransformPsoAndSrb_.pPSO != nullptr;
        hasGradient = gradientRectPsoAndSrb_.pPSO != nullptr;
        hasOutline = outlinePsoAndSrb_.pPSO != nullptr;
        hasChecker = checkerboardPsoAndSrb_.pPSO != nullptr;
        hasGrid = gridPsoAndSrb_.pPSO != nullptr;
        hasBatch = batchSolidRectPsoAndSrb_.pPSO != nullptr;
        hasBatchAa = batchSolidRectAAPsoAndSrb_.pPSO != nullptr;
        hasSkybox = skyboxPsoAndSrb_.pPSO != nullptr;
    }
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SolidRectVS.hlsl")), solidVs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SolidRectPS.hlsl")), solidPs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SolidRectTransformVS.hlsl")), solidTransformVs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("GradientPS.hlsl")), gradientPs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("OutlineVS.hlsl")), outlineVs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("OutlinePS.hlsl")), outlinePs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("CheckerboardPS.hlsl")), checkerPs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("GridPS.hlsl")), gridPs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("BatchSolidRectVS.hlsl")), batchVs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("BatchSolidRectPS.hlsl")), batchPs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("BatchSolidRectAAVS.hlsl")), batchAaVs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("BatchSolidRectAAPS.hlsl")), batchAaPs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SkyboxVS.hlsl")), skyboxVs);
    readShaderFileText(QDir(dir).filePath(QStringLiteral("SkyboxPS.hlsl")), skyboxPs);
    const std::string solidVsHash = shaderTextSha256(solidVs);
    const std::string solidPsHash = shaderTextSha256(solidPs);
    const std::string solidTransformVsHash = shaderTextSha256(solidTransformVs);
    const std::string gradientPsHash = shaderTextSha256(gradientPs);
    const std::string outlineVsHash = shaderTextSha256(outlineVs);
    const std::string outlinePsHash = shaderTextSha256(outlinePs);
    const std::string checkerPsHash = shaderTextSha256(checkerPs);
    const std::string gridPsHash = shaderTextSha256(gridPs);
    const std::string batchVsHash = shaderTextSha256(batchVs);
    const std::string batchPsHash = shaderTextSha256(batchPs);
    const std::string batchAaVsHash = shaderTextSha256(batchAaVs);
    const std::string batchAaPsHash = shaderTextSha256(batchAaPs);
    const std::string skyboxVsHash = shaderTextSha256(skyboxVs);
    const std::string skyboxPsHash = shaderTextSha256(skyboxPs);
    {
        std::lock_guard lock(thickMutex_);
        if (solidVsHash == solidVsHash_ && solidPsHash == solidPsHash_ &&
            solidTransformVsHash == solidTransformVsHash_ && gradientPsHash == gradientPsHash_ &&
            outlineVsHash == outlineVsHash_ && outlinePsHash == outlinePsHash_ &&
            checkerPsHash == checkerPsHash_ && gridPsHash == gridPsHash_ &&
            batchVsHash == batchVsHash_ && batchPsHash == batchPsHash_ &&
            batchAaVsHash == batchAaVsHash_ && batchAaPsHash == batchAaPsHash_ &&
            skyboxVsHash == skyboxVsHash_ && skyboxPsHash == skyboxPsHash_)
        {
            return false;
        }
    }

    const auto createShader = [this](const char* name, SHADER_TYPE type,
                                     const std::string& source) -> IShader* {
        ShaderCreateInfo info;
        info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
        info.Desc.ShaderType = type;
        info.Desc.Name = name;
        info.EntryPoint = "main";
        info.Source = source.c_str();
        info.SourceLength = static_cast<Uint32>(source.size());
        IShader* shader = nullptr;
        device_->CreateShader(info, &shader);
        return shader;
    };
    // 0 solidVs, 1 solidPs, 2 solidTransformVs, 3 gradientPs, 4 outlineVs,
    // 5 outlinePs, 6 checkerPs, 7 gridPs, 8 batchVs, 9 batchPs,
    // 10 batchAaVs, 11 batchAaPs, 12 skyboxVs, 13 skyboxPs.
    std::array<IShader*, 14> temps{};
    temps[0] = createShader("IRenderSolidRectVertexShader", SHADER_TYPE_VERTEX, solidVs);
    temps[1] = createShader("IRenderSolidRectPixelShader", SHADER_TYPE_PIXEL, solidPs);
    temps[2] = createShader("SolidRectTransformVertexShader", SHADER_TYPE_VERTEX, solidTransformVs);
    temps[3] = createShader("GradientRectPixelShader", SHADER_TYPE_PIXEL, gradientPs);
    temps[4] = createShader("LayerEditorOutlineVertexShader", SHADER_TYPE_VERTEX, outlineVs);
    temps[5] = createShader("LayerEditorOutlinePixelShader", SHADER_TYPE_PIXEL, outlinePs);
    temps[6] = createShader("CheckerboardPixelShader", SHADER_TYPE_PIXEL, checkerPs);
    temps[7] = createShader("GridPixelShader", SHADER_TYPE_PIXEL, gridPs);
    temps[8] = createShader("BatchSolidRectVertexShader", SHADER_TYPE_VERTEX, batchVs);
    temps[9] = createShader("BatchSolidRectPixelShader", SHADER_TYPE_PIXEL, batchPs);
    temps[10] = createShader("BatchSolidRectAAVertexShader", SHADER_TYPE_VERTEX, batchAaVs);
    temps[11] = createShader("BatchSolidRectAAPixelShader", SHADER_TYPE_PIXEL, batchAaPs);
    temps[12] = createShader("Skybox VS", SHADER_TYPE_VERTEX, skyboxVs);
    temps[13] = createShader("Skybox PS", SHADER_TYPE_PIXEL, skyboxPs);
    const auto releaseShaderTemps = [&]() {
        for (IShader* shader : temps)
        {
            if (shader) shader->Release();
        }
    };
    for (IShader* shader : temps)
    {
        if (shader == nullptr)
        {
            qWarning() << "[ShaderManager] remaining-graphics hot reload: shader compile failed, keeping current pipelines";
            releaseShaderTemps();
            return false;
        }
    }

    const auto buildPso = [this](const GraphicsPipelineStateCreateInfo& saved,
                                 IShader* vs, IShader* ps, PSOAndSRB& out) {
        GraphicsPipelineStateCreateInfo info = saved;
        info.pVS = vs;
        info.pPS = ps;
        device_->CreateGraphicsPipelineState(info, &out.pPSO);
        if (!out.pPSO)
        {
            return false;
        }
        out.pPSO->CreateShaderResourceBinding(&out.pSRB, true);
        return out.pSRB != nullptr;
    };
    PSOAndSRB solidPair;
    PSOAndSRB solidTransformPair;
    PSOAndSRB gradientPair;
    PSOAndSRB outlinePair;
    PSOAndSRB checkerPair;
    PSOAndSRB gridPair;
    PSOAndSRB batchPair;
    PSOAndSRB batchAaPair;
    PSOAndSRB skyboxPair;
    bool built = true;
    if (hasSolid) built = buildPso(solidInfo_, temps[0], temps[1], solidPair);
    if (built && hasSolidTransform) built = buildPso(solidRectTransformInfo_, temps[2], temps[1], solidTransformPair);
    if (built && hasGradient) built = buildPso(gradientInfo_, temps[2], temps[3], gradientPair);
    if (built && hasOutline) built = buildPso(outlineInfo_, temps[4], temps[5], outlinePair);
    if (built && hasChecker) built = buildPso(checkerInfo_, temps[0], temps[6], checkerPair);
    if (built && hasGrid) built = buildPso(gridInfo_, temps[0], temps[7], gridPair);
    if (built && hasBatch) built = buildPso(batchSolidRectInfo_, temps[8], temps[9], batchPair);
    if (built && hasBatchAa) built = buildPso(batchAaInfo_, temps[10], temps[11], batchAaPair);
    if (built && hasSkybox) built = buildPso(skyboxInfo_, temps[12], temps[13], skyboxPair);
    if (!built)
    {
        qWarning() << "[ShaderManager] remaining-graphics hot reload: PSO build failed, keeping current pipelines";
        releaseShaderTemps();
        return false;
    }

    {
        std::lock_guard lock(thickMutex_);
        const auto swapOwn = [](IShader*& slot, IShader* fresh) {
            if (slot) slot->Release();
            slot = fresh;
        };
        const auto swapRetained = [](IShader*& slot, IShader* fresh) {
            if (slot) slot->Release();
            fresh->AddRef();
            slot = fresh;
        };
        swapOwn(solidShaders_.VS, temps[0]);
        swapOwn(solidShaders_.PS, temps[1]);
        if (hasSolid) solidRectPsoAndSrb_ = std::move(solidPair);
        swapOwn(solidRectTransformShaders_.VS, temps[2]);
        swapRetained(solidRectTransformShaders_.PS, temps[1]);
        if (hasSolidTransform) solidRectTransformPsoAndSrb_ = std::move(solidTransformPair);
        swapRetained(gradientShaders_.VS, temps[0]);
        swapOwn(gradientShaders_.PS, temps[3]);
        swapRetained(gradientTransformShaders_.VS, temps[2]);
        swapRetained(gradientTransformShaders_.PS, temps[3]);
        if (hasGradient) gradientRectPsoAndSrb_ = std::move(gradientPair);
        swapOwn(outlineShaders_.VS, temps[4]);
        swapOwn(outlineShaders_.PS, temps[5]);
        if (hasOutline) outlinePsoAndSrb_ = std::move(outlinePair);
        swapRetained(checkerboardShaders_.VS, temps[0]);
        swapOwn(checkerboardShaders_.PS, temps[6]);
        if (hasChecker) checkerboardPsoAndSrb_ = std::move(checkerPair);
        swapRetained(gridShaders_.VS, temps[0]);
        swapOwn(gridShaders_.PS, temps[7]);
        if (hasGrid) gridPsoAndSrb_ = std::move(gridPair);
        swapOwn(batchSolidRectShaders_.VS, temps[8]);
        swapOwn(batchSolidRectShaders_.PS, temps[9]);
        if (hasBatch) batchSolidRectPsoAndSrb_ = std::move(batchPair);
        swapOwn(batchSolidRectAAShaders_.VS, temps[10]);
        swapOwn(batchSolidRectAAShaders_.PS, temps[11]);
        if (hasBatchAa) batchSolidRectAAPsoAndSrb_ = std::move(batchAaPair);
        swapOwn(skyboxShaders_.VS, temps[12]);
        swapOwn(skyboxShaders_.PS, temps[13]);
        if (hasSkybox) skyboxPsoAndSrb_ = std::move(skyboxPair);
        solidVsSource_ = solidVs;
        solidPsSource_ = solidPs;
        solidTransformVsSource_ = solidTransformVs;
        gradientPsSource_ = gradientPs;
        outlineVsSource_ = outlineVs;
        outlinePsSource_ = outlinePs;
        checkerPsSource_ = checkerPs;
        gridPsSource_ = gridPs;
        batchVsSource_ = batchVs;
        batchPsSource_ = batchPs;
        batchAaVsSource_ = batchAaVs;
        batchAaPsSource_ = batchAaPs;
        skyboxVsSource_ = skyboxVs;
        skyboxPsSource_ = skyboxPs;
        solidVsHash_ = solidVsHash;
        solidPsHash_ = solidPsHash;
        solidTransformVsHash_ = solidTransformVsHash;
        gradientPsHash_ = gradientPsHash;
        outlineVsHash_ = outlineVsHash;
        outlinePsHash_ = outlinePsHash;
        checkerPsHash_ = checkerPsHash;
        gridPsHash_ = gridPsHash;
        batchVsHash_ = batchVsHash;
        batchPsHash_ = batchPsHash;
        batchAaVsHash_ = batchAaVsHash;
        batchAaPsHash_ = batchAaPsHash;
        skyboxVsHash_ = skyboxVsHash;
        skyboxPsHash_ = skyboxPsHash;
    }
    pipelineGeneration_.fetch_add(1, std::memory_order_release);
    qInfo() << "[ShaderManager] remaining graphics shaders hot-reloaded";
    return true;
}

void ShaderManager::Impl::createSpriteFamilyPSOs()
{
    if (!device_) {
        return;
    }

    GraphicsPipelineStateCreateInfo spriteInfo;
    createDrawSpritePipeline(spriteShaders_.VS, spriteShaders_.PS, spritePsoAndSrb_, spriteInfo);

    GraphicsPipelineStateCreateInfo spriteTransformInfo = spriteInfo;
    static const LayoutElement spriteTransformLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false, 0, 8 * sizeof(float)},
        LayoutElement{1, 0, 2, VT_FLOAT32, false, 2 * sizeof(float),
                      8 * sizeof(float)},
        LayoutElement{2, 0, 4, VT_FLOAT32, false, 4 * sizeof(float),
                      8 * sizeof(float)}
    };
    spriteTransformInfo.PSODesc.Name = "DrawSpriteTransform PSO";
    spriteTransformInfo.pPSOCache = psoCache_.RawPtr();
    spriteTransformInfo.pVS = spriteTransformShaders_.VS;
    spriteTransformInfo.pPS = spriteTransformShaders_.PS;
    spriteTransformInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    spriteTransformInfo.GraphicsPipeline.InputLayout.LayoutElements = spriteTransformLayoutElems;
    spriteTransformInfo.GraphicsPipeline.InputLayout.NumElements = _countof(spriteTransformLayoutElems);
    spriteTransformInfo_ = spriteTransformInfo;
    device_->CreateGraphicsPipelineState(spriteTransformInfo, &spriteTransformPsoAndSrb_.pPSO);
    if (spriteTransformPsoAndSrb_.pPSO) {
        spriteTransformPsoAndSrb_.pPSO->CreateShaderResourceBinding(&spriteTransformPsoAndSrb_.pSRB, true);
    } else {
        qWarning() << "[ShaderManager] Failed to create PSO:" << "DrawSpriteTransform PSO";
    }

    if (clonerGpuPlacementEnabled_) {
    static const char clonerSpriteVS[] = R"hlsl(
cbuffer TransformCB : register(b0)
{
    float4 row0;
    float4 row1;
    float4 row2;
    float4 row3;
};
cbuffer ClonerSpriteCB : register(b1)
{
    uint FirstPlacement;
    float LocalWidth;
    float LocalHeight;
    float Opacity;
    float LocalX;
    float LocalY;
    float2 Padding;
};
struct CloneGridPlacementRecord
{
    float3 Offset;
    uint CloneIndex;
    uint Valid;
    float RotationDegrees;
    float2 LocalScale;
};
StructuredBuffer<CloneGridPlacementRecord> g_ClonerGridOutput;
struct VSInput
{
    float2 pos : ATTRIB0;
    float2 texCoord : ATTRIB1;
};
struct PSInput
{
    float4 pos : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;
};
PSInput main(VSInput input, uint instanceId : SV_InstanceID)
{
    PSInput output;
    CloneGridPlacementRecord placement =
        g_ClonerGridOutput[FirstPlacement + instanceId];
    if (placement.Valid == 0)
    {
        output.pos = float4(2.0, 2.0, 0.0, 1.0);
        output.TexCoord = input.texCoord;
        output.Color = float4(0.0, 0.0, 0.0, 0.0);
        return output;
    }
    float angleRadians = placement.RotationDegrees *
                         0.017453292519943295;
    float2 localPosition = float2(input.pos.x * LocalWidth,
                                  input.pos.y * LocalHeight);
    float2 rotatedPosition = localPosition * placement.LocalScale;
    if (placement.RotationDegrees != 0.0)
    {
        float sineAngle;
        float cosineAngle;
        sincos(angleRadians, sineAngle, cosineAngle);
        rotatedPosition = float2(
            rotatedPosition.x * cosineAngle - rotatedPosition.y * sineAngle,
            rotatedPosition.x * sineAngle + rotatedPosition.y * cosineAngle);
    }
    float4 localPos;
    if (placement.RotationDegrees == 0.0 && LocalX == 0.0 && LocalY == 0.0)
    {
        localPos = float4(
            input.pos.x * LocalWidth * placement.LocalScale.x +
                LocalX + placement.Offset.x,
            input.pos.y * LocalHeight * placement.LocalScale.y +
                LocalY + placement.Offset.y,
            placement.Offset.z, 1.0);
    }
    else
    {
        localPos = float4(
            LocalX + rotatedPosition.x + placement.Offset.x,
            LocalY + rotatedPosition.y + placement.Offset.y,
            placement.Offset.z, 1.0);
    }
    output.pos = float4(dot(localPos, row0), dot(localPos, row1),
                        dot(localPos, row2), dot(localPos, row3));
    output.TexCoord = input.texCoord;
    output.Color = float4(1.0, 1.0, 1.0, Opacity);
    return output;
}
)hlsl";
    ShaderCreateInfo clonerSpriteVSInfo;
    clonerSpriteVSInfo.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    clonerSpriteVSInfo.Desc.ShaderType = SHADER_TYPE_VERTEX;
    clonerSpriteVSInfo.Desc.Name = "ClonerSpriteTransformVertexShader";
    clonerSpriteVSInfo.Source = clonerSpriteVS;
    clonerSpriteVSInfo.SourceLength = sizeof(clonerSpriteVS) - 1;
    device_->CreateShader(clonerSpriteVSInfo, &clonerSpriteTransformVS_);
    if (!clonerSpriteTransformVS_) {
        qWarning() << "[ShaderManager] Failed to create shader:"
                   << clonerSpriteVSInfo.Desc.Name;
    }
    if (clonerSpriteTransformVS_) {
        static const ShaderResourceVariableDesc clonerSpriteVars[] = {
            { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
            { SHADER_TYPE_VERTEX, "ClonerSpriteCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
            { SHADER_TYPE_VERTEX, "g_ClonerGridOutput", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
            { SHADER_TYPE_PIXEL, "g_texture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
            { SHADER_TYPE_PIXEL, "g_sampler", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        };
        GraphicsPipelineStateCreateInfo clonerSpriteInfo = spriteTransformInfo;
        static const LayoutElement clonerSpriteLayoutElems[] = {
            LayoutElement{0, 0, 2, VT_FLOAT32, false, 0, 8 * sizeof(float)},
            LayoutElement{1, 0, 2, VT_FLOAT32, false, 2 * sizeof(float),
                          8 * sizeof(float)}
        };
        clonerSpriteInfo.GraphicsPipeline.InputLayout.LayoutElements =
            clonerSpriteLayoutElems;
        clonerSpriteInfo.GraphicsPipeline.InputLayout.NumElements =
            _countof(clonerSpriteLayoutElems);
        clonerSpriteInfo.PSODesc.Name = "DrawClonerSpriteTransform PSO";
        clonerSpriteInfo.pVS = clonerSpriteTransformVS_;
        clonerSpriteInfo.PSODesc.ResourceLayout.Variables = clonerSpriteVars;
        clonerSpriteInfo.PSODesc.ResourceLayout.NumVariables =
            _countof(clonerSpriteVars);
        clonerSpriteInfo_ = clonerSpriteInfo;
        hasClonerSpriteInfo_ = true;
        device_->CreateGraphicsPipelineState(
            clonerSpriteInfo, &clonerSpriteTransformPsoAndSrb_.pPSO);
        if (clonerSpriteTransformPsoAndSrb_.pPSO) {
            clonerSpriteTransformPsoAndSrb_.pPSO->CreateShaderResourceBinding(
                &clonerSpriteTransformPsoAndSrb_.pSRB, true);
        } else {
            qWarning() << "[ShaderManager] Failed to create PSO:"
                       << "DrawClonerSpriteTransform PSO";
        }
    }
    }

    static const ShaderResourceVariableDesc maskedSpriteVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_scene", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_mask", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_sampler", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };

    GraphicsPipelineStateCreateInfo maskedSpriteInfo = spriteInfo;
    maskedSpriteInfo.PSODesc.Name = "DrawMaskedSprite PSO";
    maskedSpriteInfo.pPSOCache = psoCache_.RawPtr();
    maskedSpriteInfo.pVS = maskedSpriteShaders_.VS;
    maskedSpriteInfo.pPS = maskedSpriteShaders_.PS;
    maskedSpriteInfo.GraphicsPipeline.InputLayout.LayoutElements = spriteTransformLayoutElems;
    maskedSpriteInfo.GraphicsPipeline.InputLayout.NumElements = _countof(spriteTransformLayoutElems);
    maskedSpriteInfo.PSODesc.ResourceLayout.Variables = maskedSpriteVars;
    maskedSpriteInfo.PSODesc.ResourceLayout.NumVariables = _countof(maskedSpriteVars);
    maskedSpriteInfo_ = maskedSpriteInfo;
    device_->CreateGraphicsPipelineState(maskedSpriteInfo, &maskedSpritePsoAndSrb_.pPSO);
    if (maskedSpritePsoAndSrb_.pPSO) {
        maskedSpritePsoAndSrb_.pPSO->CreateShaderResourceBinding(&maskedSpritePsoAndSrb_.pSRB, true);
    } else {
        qWarning() << "[ShaderManager] Failed to create PSO:" << "DrawMaskedSprite PSO";
    }

    static const ShaderResourceVariableDesc glyphSpriteVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_texture", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL, "g_sampler", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };
    GraphicsPipelineStateCreateInfo glyphInfo = spriteInfo;
    glyphInfo.PSODesc.Name = "GlyphQuad PSO";
    glyphInfo.pPSOCache = psoCache_.RawPtr();
    glyphInfo.pVS = glyphQuadShaders_.VS;
    glyphInfo.pPS = glyphQuadShaders_.PS;
    glyphInfo.PSODesc.ResourceLayout.Variables = glyphSpriteVars;
    glyphInfo.PSODesc.ResourceLayout.NumVariables = _countof(glyphSpriteVars);
    glyphInfo_ = glyphInfo;
    device_->CreateGraphicsPipelineState(glyphInfo, &glyphQuadPsoAndSrb_.pPSO);
    if (glyphQuadPsoAndSrb_.pPSO) {
        glyphQuadPsoAndSrb_.pPSO->CreateShaderResourceBinding(&glyphQuadPsoAndSrb_.pSRB, true);
    } else {
        qWarning() << "[ShaderManager] Failed to create PSO:" << "GlyphQuad PSO";
    }

    // Glyph transform PSO: matrix transform CB (64 bytes) + per-vertex color passthrough
    GraphicsPipelineStateCreateInfo glyphTransformInfo = glyphInfo;
    glyphTransformInfo.PSODesc.Name = "GlyphQuadTransform PSO";
    glyphTransformInfo.pVS = glyphQuadTransformShaders_.VS;
    glyphTransformInfo.pPS = glyphQuadTransformShaders_.PS;
    glyphTransformInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    device_->CreateGraphicsPipelineState(glyphTransformInfo, &glyphQuadTransformPsoAndSrb_.pPSO);
    if (glyphQuadTransformPsoAndSrb_.pPSO) {
        glyphQuadTransformPsoAndSrb_.pPSO->CreateShaderResourceBinding(&glyphQuadTransformPsoAndSrb_.pSRB, true);
    } else {
        qWarning() << "[ShaderManager] Failed to create PSO:" << "GlyphQuadTransform PSO";
    }
}



void ShaderManager::Impl::createSkyboxPSO()
{
    if (!device_) return;

    static const ShaderResourceVariableDesc skyboxVars[] =
    {
        { SHADER_TYPE_VERTEX, "SkyboxCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "g_envMap", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "g_sampler", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
    };

    GraphicsPipelineStateCreateInfo skyboxInfo;
    skyboxInfo.PSODesc.Name = "Skybox PSO";
    skyboxInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    skyboxInfo.pPSOCache = psoCache_.RawPtr();
    skyboxInfo.pVS = skyboxShaders_.VS;
    skyboxInfo.pPS = skyboxShaders_.PS;
    auto& skyboxGP = skyboxInfo.GraphicsPipeline;
    skyboxGP.NumRenderTargets = 1;
    skyboxGP.RTVFormats[0] = rtvFormat_;
    skyboxGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    skyboxGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    skyboxGP.DepthStencilDesc.DepthEnable = False;
    auto& skyboxBlend = skyboxGP.BlendDesc.RenderTargets[0];
    skyboxBlend.BlendEnable = True;
    skyboxBlend.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    skyboxBlend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    skyboxBlend.BlendOp = BLEND_OPERATION_ADD;
    skyboxBlend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    skyboxBlend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    skyboxBlend.BlendOpAlpha = BLEND_OPERATION_ADD;
    skyboxBlend.RenderTargetWriteMask = COLOR_MASK_ALL;
    skyboxGP.InputLayout.NumElements = 0;  // no vertex buffer
    skyboxInfo.PSODesc.ResourceLayout.Variables = skyboxVars;
    skyboxInfo.PSODesc.ResourceLayout.NumVariables = _countof(skyboxVars);
    skyboxInfo_ = skyboxInfo;
    device_->CreateGraphicsPipelineState(skyboxInfo, &skyboxPsoAndSrb_.pPSO);
    if (skyboxPsoAndSrb_.pPSO) {
        skyboxPsoAndSrb_.pPSO->CreateShaderResourceBinding(&skyboxPsoAndSrb_.pSRB, true);
        BufferDesc cbDesc;
        cbDesc.Name = "SkyboxCB";
        cbDesc.Size = sizeof(float) * 20;
        cbDesc.Usage = USAGE_DYNAMIC;
        cbDesc.BindFlags = BIND_UNIFORM_BUFFER;
        cbDesc.CPUAccessFlags = CPU_ACCESS_WRITE;
        device_->CreateBuffer(cbDesc, nullptr, &skyboxConstantBuffer_);
    } else {
        qWarning() << "[ShaderManager] Failed to create PSO: Skybox PSO";
    }
}

void ShaderManager::drawSkybox(IDeviceContext *context,
                               ITextureView *environmentMap,
                               const float *inverseViewProjection,
                               float intensity,
                               float rotationRadians)
{
    PSOAndSRB skyboxPair;
    {
        std::lock_guard lock(impl_->thickMutex_);
        skyboxPair = impl_->skyboxPsoAndSrb_;
    }
    if (!context || !environmentMap || !inverseViewProjection ||
        !skyboxPair.pPSO || !skyboxPair.pSRB ||
        !impl_->skyboxConstantBuffer_) {
        return;
    }
    void *mapped = nullptr;
    context->MapBuffer(impl_->skyboxConstantBuffer_, MAP_WRITE, MAP_FLAG_DISCARD, mapped);
    if (!mapped) {
        return;
    }
    std::memcpy(mapped, inverseViewProjection, sizeof(float) * 16);
    auto *settings = static_cast<float *>(mapped) + 16;
    settings[0] = std::isfinite(intensity) ? std::max(0.0f, intensity) : 0.0f;
    settings[1] = std::isfinite(rotationRadians) ? rotationRadians : 0.0f;
    settings[2] = 0.0f;
    settings[3] = 0.0f;
    context->UnmapBuffer(impl_->skyboxConstantBuffer_, MAP_WRITE);

    auto *srb = skyboxPair.pSRB;
    if (auto *cb = srb->GetVariableByName(SHADER_TYPE_VERTEX, "SkyboxCB")) {
        cb->Set(impl_->skyboxConstantBuffer_);
    }
    if (auto *env = srb->GetVariableByName(SHADER_TYPE_PIXEL, "g_envMap")) {
        env->Set(environmentMap);
    }
    if (auto *sampler = srb->GetVariableByName(SHADER_TYPE_PIXEL, "g_sampler")) {
        sampler->Set(impl_->spriteSampler_);
    }
    context->SetPipelineState(skyboxPair.pPSO);
    context->CommitShaderResources(skyboxPair.pSRB,
                                   RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    DrawAttribs drawAttrs;
    drawAttrs.NumVertices = 3;
    drawAttrs.Flags = DRAW_FLAG_VERIFY_ALL;
    context->Draw(drawAttrs);
}

void ShaderManager::Impl::createUtilityFamilyPSOs()
{
    if (!device_) {
        return;
    }

    static const LayoutElement thickLineLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},
        LayoutElement{1, 0, 4, VT_FLOAT32, false}
    };
    static const ShaderResourceVariableDesc thickLineVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC }
    };

    GraphicsPipelineStateCreateInfo thickLineInfo;
    thickLineInfo.PSODesc.Name = "DrawThickLine PSO";
    thickLineInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    thickLineInfo.pPSOCache = psoCache_.RawPtr();
    thickLineInfo.pVS = thickLineShaders_.VS;
    thickLineInfo.pPS = thickLineShaders_.PS;
    auto& thickGP = thickLineInfo.GraphicsPipeline;
    thickGP.NumRenderTargets = 1;
    thickGP.RTVFormats[0] = rtvFormat_;
    thickGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    thickGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    thickGP.DepthStencilDesc.DepthEnable = False;
    thickGP.InputLayout.LayoutElements = thickLineLayoutElems;
    thickGP.InputLayout.NumElements = _countof(thickLineLayoutElems);
    thickLineInfo.PSODesc.ResourceLayout.Variables = thickLineVars;
    thickLineInfo.PSODesc.ResourceLayout.NumVariables = _countof(thickLineVars);
    thickLineInfo_ = thickLineInfo;
    device_->CreateGraphicsPipelineState(thickLineInfo, &thickLinePsoAndSrb_.pPSO);
    if (thickLinePsoAndSrb_.pPSO) {
        thickLinePsoAndSrb_.pPSO->CreateShaderResourceBinding(&thickLinePsoAndSrb_.pSRB, true);
    }

    static const LayoutElement dotLineLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false},
        LayoutElement{1, 0, 4, VT_FLOAT32, false},
        LayoutElement{2, 0, 1, VT_FLOAT32, false}
    };
    static const ShaderResourceVariableDesc dotLineVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "DotLineCB",   SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC }
    };

    GraphicsPipelineStateCreateInfo dotLineInfo;
    dotLineInfo.PSODesc.Name = "DrawDotLine PSO";
    dotLineInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    dotLineInfo.pPSOCache = psoCache_.RawPtr();
    dotLineInfo.pVS = dotLineShaders_.VS;
    dotLineInfo.pPS = dotLineShaders_.PS;
    auto& dotGP = dotLineInfo.GraphicsPipeline;
    dotGP.NumRenderTargets = 1;
    dotGP.RTVFormats[0] = rtvFormat_;
    dotGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    dotGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    dotGP.DepthStencilDesc.DepthEnable = False;
    dotGP.InputLayout.LayoutElements = dotLineLayoutElems;
    dotGP.InputLayout.NumElements = _countof(dotLineLayoutElems);
    dotLineInfo.PSODesc.ResourceLayout.Variables = dotLineVars;
    dotLineInfo.PSODesc.ResourceLayout.NumVariables = _countof(dotLineVars);
    dotLineInfo_ = dotLineInfo;
    device_->CreateGraphicsPipelineState(dotLineInfo, &dotLinePsoAndSrb_.pPSO);
    if (dotLinePsoAndSrb_.pPSO) {
        dotLinePsoAndSrb_.pPSO->CreateShaderResourceBinding(&dotLinePsoAndSrb_.pSRB, true);
    }

    static const ShaderResourceVariableDesc checkerVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC },
        { SHADER_TYPE_PIXEL,  "ViewerHelperCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC }
    };
    static const LayoutElement checkerLayoutElems[] = {
        LayoutElement{0, 0, 2, VT_FLOAT32, false, 0, 6 * sizeof(float)}
    };

    GraphicsPipelineStateCreateInfo checkerInfo;
    checkerInfo.PSODesc.Name = "Checkerboard PSO";
    checkerInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    checkerInfo.pPSOCache = psoCache_.RawPtr();
    checkerInfo.pVS = solidShaders_.VS;
    checkerInfo.pPS = checkerboardShaders_.PS;
    auto& checkerGP = checkerInfo.GraphicsPipeline;
    checkerGP.NumRenderTargets = 1;
    checkerGP.RTVFormats[0] = rtvFormat_;
    checkerGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    checkerGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    checkerGP.DepthStencilDesc.DepthEnable = False;
    checkerGP.InputLayout.LayoutElements = checkerLayoutElems;
    checkerGP.InputLayout.NumElements = _countof(checkerLayoutElems);
    checkerInfo.PSODesc.ResourceLayout.Variables = checkerVars;
    checkerInfo.PSODesc.ResourceLayout.NumVariables = _countof(checkerVars);
    checkerInfo_ = checkerInfo;
    device_->CreateGraphicsPipelineState(checkerInfo, &checkerboardPsoAndSrb_.pPSO);
    if (checkerboardPsoAndSrb_.pPSO) {
        checkerboardPsoAndSrb_.pPSO->CreateShaderResourceBinding(&checkerboardPsoAndSrb_.pSRB, true);
    }

    GraphicsPipelineStateCreateInfo gridInfo = checkerInfo;
    gridInfo.PSODesc.Name = "Grid PSO";
    gridInfo.pPSOCache = psoCache_.RawPtr();
    gridInfo.pPS = gridShaders_.PS;
    auto& gridBlend = gridInfo.GraphicsPipeline.BlendDesc.RenderTargets[0];
    gridBlend.BlendEnable = True;
    gridBlend.SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    gridBlend.DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    gridBlend.BlendOp = BLEND_OPERATION_ADD;
    gridBlend.SrcBlendAlpha = BLEND_FACTOR_ONE;
    gridBlend.DestBlendAlpha = BLEND_FACTOR_INV_SRC_ALPHA;
    gridBlend.BlendOpAlpha = BLEND_OPERATION_ADD;
    gridBlend.RenderTargetWriteMask = COLOR_MASK_ALL;
    gridInfo_ = gridInfo;
    device_->CreateGraphicsPipelineState(gridInfo, &gridPsoAndSrb_.pPSO);
    if (gridPsoAndSrb_.pPSO) {
        gridPsoAndSrb_.pPSO->CreateShaderResourceBinding(&gridPsoAndSrb_.pSRB, true);
    }

    static const LayoutElement gizmoLayoutElems[] = {
        LayoutElement{0, 0, 3, VT_FLOAT32, false},
        LayoutElement{1, 0, 4, VT_FLOAT32, false}
    };
    static const ShaderResourceVariableDesc gizmoVars[] = {
        { SHADER_TYPE_VERTEX, "TransformCB", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC }
    };

    GraphicsPipelineStateCreateInfo gizmoInfo;
    gizmoInfo.PSODesc.Name = "Gizmo3D PSO";
    gizmoInfo.PSODesc.PipelineType = PIPELINE_TYPE_GRAPHICS;
    gizmoInfo.pPSOCache = psoCache_.RawPtr();
    gizmoInfo.pVS = gizmo3DShaders_.VS;
    gizmoInfo.pPS = gizmo3DShaders_.PS;
    auto& gizmoGP = gizmoInfo.GraphicsPipeline;
    gizmoGP.NumRenderTargets = 1;
    gizmoGP.RTVFormats[0] = rtvFormat_;
    // Gizmo depth is disabled, so keep the overlay pipeline compatible with
    // color-only composition targets as well as swapchain targets.
    gizmoGP.DSVFormat = TEX_FORMAT_UNKNOWN;
    gizmoGP.PrimitiveTopology = PRIMITIVE_TOPOLOGY_LINE_LIST;
    gizmoGP.RasterizerDesc.CullMode = CULL_MODE_NONE;
    // Gizmos are an editor overlay. They must neither be rejected by scene
    // depth nor alter the depth buffer used by subsequent overlays.
    gizmoGP.DepthStencilDesc.DepthEnable = False;
    gizmoGP.DepthStencilDesc.DepthWriteEnable = False;
    gizmoGP.BlendDesc.RenderTargets[0].BlendEnable = True;
    gizmoGP.BlendDesc.RenderTargets[0].SrcBlend = BLEND_FACTOR_SRC_ALPHA;
    gizmoGP.BlendDesc.RenderTargets[0].DestBlend = BLEND_FACTOR_INV_SRC_ALPHA;
    gizmoGP.InputLayout.LayoutElements = gizmoLayoutElems;
    gizmoGP.InputLayout.NumElements = _countof(gizmoLayoutElems);
    gizmoInfo.PSODesc.ResourceLayout.Variables = gizmoVars;
    gizmoInfo.PSODesc.ResourceLayout.NumVariables = _countof(gizmoVars);
    gizmoInfo_ = gizmoInfo;
    device_->CreateGraphicsPipelineState(gizmoInfo, &gizmo3DPsoAndSrb_.pPSO);
    if (gizmo3DPsoAndSrb_.pPSO) {
        gizmo3DPsoAndSrb_.pPSO->CreateShaderResourceBinding(&gizmo3DPsoAndSrb_.pSRB, true);
    }

    GraphicsPipelineStateCreateInfo gizmoTriangleInfo = gizmoInfo;
    gizmoTriangleInfo.PSODesc.Name = "Gizmo3D Triangle PSO";
    gizmoTriangleInfo.pPSOCache = psoCache_.RawPtr();
    gizmoTriangleInfo.GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    gizmoTriangleInfo_ = gizmoTriangleInfo;
    device_->CreateGraphicsPipelineState(gizmoTriangleInfo, &gizmo3DTrianglePsoAndSrb_.pPSO);
    if (gizmo3DTrianglePsoAndSrb_.pPSO) {
        gizmo3DTrianglePsoAndSrb_.pPSO->CreateShaderResourceBinding(&gizmo3DTrianglePsoAndSrb_.pSRB, true);
    }
}

void ShaderManager::Impl::createPSOs()
{
    if (!device_) {
        return;
    }
    ArtifactCore::ScopedStartupTimer psoTimer(
        "ShaderManager::createPSOs", ArtifactCore::StartupPhase::PSOCreation,
        /*threadCount=*/1, /*itemCount=*/15);
    createPSOCache();
    // Serialize PSO family creation to avoid oversubscribing Diligent's own
    // async shader/pipeline workers during startup.
    createLineFamilyPSOs();
    createSpriteFamilyPSOs();
    createUtilityFamilyPSOs();

    SamplerDesc spriteSamplerDesc;
    spriteSamplerDesc.MinFilter = FILTER_TYPE_LINEAR;
    spriteSamplerDesc.MagFilter = FILTER_TYPE_LINEAR;
    spriteSamplerDesc.MipFilter = FILTER_TYPE_LINEAR;
    spriteSamplerDesc.AddressU = TEXTURE_ADDRESS_CLAMP;
    spriteSamplerDesc.AddressV = TEXTURE_ADDRESS_CLAMP;
    spriteSamplerDesc.AddressW = TEXTURE_ADDRESS_CLAMP;
    spriteSamplerDesc.ComparisonFunc = COMPARISON_FUNC_ALWAYS;
    spriteSamplerDesc.MaxAnisotropy = 1;
    spriteSamplerDesc.MipLODBias = 0.0f;
    spriteSamplerDesc.MinLOD = 0.0f;
    spriteSamplerDesc.MaxLOD = FLT_MAX;
    device_->CreateSampler(spriteSamplerDesc, &spriteSampler_);
    device_->CreateSampler(spriteSamplerDesc, &glyphAtlasSampler_);

    savePSOCache();
    ensureShaderHotReloadWatcher();
}

void ShaderManager::Impl::destroy(bool persistCache)
{
    // Persist PSOs created after startup as well (for example MeshRenderer PSOs
    // that join this shared cache lazily on the first 3D draw).
    if (persistCache) {
        savePSOCache();
    }
    // When persisting, the device is still alive: release references
    // properly so device objects (and the device itself) can be destroyed
    // by callers that create a fresh device afterwards. When abandoning
    // (device already gone), only null the pointers, as before.
    auto clearPso = [persistCache](auto& pair) {
        if (persistCache) {
            if (pair.pSRB) { pair.pSRB->Release(); pair.pSRB = nullptr; }
            if (pair.pPSO) { pair.pPSO->Release(); pair.pPSO = nullptr; }
        } else {
            pair.pPSO = nullptr;
            pair.pSRB = nullptr;
        }
    };
    auto clearShaderPair = [persistCache](auto& pair) {
        if (persistCache) {
            if (pair.MS) { pair.MS->Release(); pair.MS = nullptr; }
            if (pair.PS) { pair.PS->Release(); pair.PS = nullptr; }
            if (pair.VS) { pair.VS->Release(); pair.VS = nullptr; }
        } else {
            pair.VS = nullptr;
            pair.PS = nullptr;
            pair.MS = nullptr;
        }
    };

    clearPso(linePsoAndSrb_);
    clearPso(outlinePsoAndSrb_);
    clearPso(solidRectPsoAndSrb_);
    clearPso(solidRectTransformPsoAndSrb_);
    clearPso(gradientRectPsoAndSrb_);
    clearPso(spritePsoAndSrb_);
    clearPso(spriteTransformPsoAndSrb_);
    clearPso(clonerSpriteTransformPsoAndSrb_);
    clearPso(maskedSpritePsoAndSrb_);
    clearPso(glyphQuadPsoAndSrb_);
    clearPso(glyphQuadTransformPsoAndSrb_);
    clearPso(thickLinePsoAndSrb_);
    clearPso(dotLinePsoAndSrb_);
    clearPso(solidTrianglePsoAndSrb_);
    clearPso(checkerboardPsoAndSrb_);
    clearPso(gridPsoAndSrb_);
    clearPso(gizmo3DPsoAndSrb_);
    clearPso(gizmo3DTrianglePsoAndSrb_);
    clearPso(batchSolidRectPsoAndSrb_);
    clearPso(batchSolidRectAAPsoAndSrb_);
    clearPso(skyboxPsoAndSrb_);
    skyboxConstantBuffer_.Release();

    clearShaderPair(lineShaders_);
    clearShaderPair(outlineShaders_);
    clearShaderPair(solidShaders_);
    clearShaderPair(solidRectTransformShaders_);
    clearShaderPair(gradientShaders_);
    clearShaderPair(gradientTransformShaders_);
    clearShaderPair(spriteShaders_);
    clearShaderPair(spriteTransformShaders_);
    clonerSpriteTransformVS_ = nullptr;
    clearShaderPair(maskedSpriteShaders_);
    clearShaderPair(glyphQuadShaders_);
    clearShaderPair(glyphQuadTransformShaders_);
    clearShaderPair(thickLineShaders_);
    clearShaderPair(dotLineShaders_);
    clearShaderPair(solidTriangleShaders_);
    clearShaderPair(checkerboardShaders_);
    clearShaderPair(gridShaders_);
    clearShaderPair(gizmo3DShaders_);
    clearShaderPair(batchSolidRectShaders_);
    clearShaderPair(batchSolidRectAAShaders_);
    clearShaderPair(skyboxShaders_);

    spriteSampler_ = nullptr;
    glyphAtlasSampler_ = nullptr;
    psoCache_ = nullptr;

    delete shaderHotReloadWatcher_;
    shaderHotReloadWatcher_ = nullptr;

    initialized_ = false;
}

ShaderManager::ShaderManager()
    : impl_(new Impl())
{
}

ShaderManager::ShaderManager(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat)
    : impl_(new Impl(device, rtvFormat))
{
}

ShaderManager::~ShaderManager()
{
    delete impl_;
}

void ShaderManager::initialize(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat)
{
    impl_->device_ = device;
    impl_->rtvFormat_ = rtvFormat;
    impl_->initialized_ = true;
}

void ShaderManager::createShaders()
{
    impl_->createShaders();
}

void ShaderManager::createPSOs()
{
    impl_->createPSOs();
}

void ShaderManager::setClonerGpuPlacementEnabled(bool enabled) noexcept
{
    impl_->clonerGpuPlacementEnabled_ = enabled;
}

void ShaderManager::destroy()
{
    impl_->destroy(true);
}

void ShaderManager::abandonDeviceResources()
{
    impl_->destroy(false);
}

RenderShaderPair ShaderManager::lineShaders() const
{
    return impl_->lineShaders_;
}

RenderShaderPair ShaderManager::outlineShaders() const
{
    return impl_->outlineShaders_;
}

RenderShaderPair ShaderManager::solidShaders() const
{
    return impl_->solidShaders_;
}

RenderShaderPair ShaderManager::spriteShaders() const
{
    std::lock_guard lock(impl_->spriteMutex_);
    return impl_->spriteShaders_;
}

RenderShaderPair ShaderManager::thickLineShaders() const
{
    return impl_->thickLineShaders_;
}

RenderShaderPair ShaderManager::dotLineShaders() const
{
    return impl_->dotLineShaders_;
}

RenderShaderPair ShaderManager::solidTriangleShaders() const
{
    return impl_->solidTriangleShaders_;
}

RenderShaderPair ShaderManager::checkerboardShaders() const
{
    return impl_->checkerboardShaders_;
}

RenderShaderPair ShaderManager::gridShaders() const
{
    return impl_->gridShaders_;
}

RenderShaderPair ShaderManager::maskedSpriteShaders() const
{
    return impl_->maskedSpriteShaders_;
}

PSOAndSRB ShaderManager::linePsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->linePsoAndSrb_;
}

PSOAndSRB ShaderManager::outlinePsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->outlinePsoAndSrb_;
}

PSOAndSRB ShaderManager::solidRectPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->solidRectPsoAndSrb_;
}

PSOAndSRB ShaderManager::solidRectTransformPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->solidRectTransformPsoAndSrb_;
}

PSOAndSRB ShaderManager::gradientRectPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->gradientRectPsoAndSrb_;
}

PSOAndSRB ShaderManager::spritePsoAndSrb() const
{
    std::lock_guard lock(impl_->spriteMutex_);
    return impl_->spritePsoAndSrb_;
}

PSOAndSRB ShaderManager::thickLinePsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->thickLinePsoAndSrb_;
}

PSOAndSRB ShaderManager::dotLinePsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->dotLinePsoAndSrb_;
}

PSOAndSRB ShaderManager::solidTrianglePsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->solidTrianglePsoAndSrb_;
}

PSOAndSRB ShaderManager::checkerboardPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->checkerboardPsoAndSrb_;
}

PSOAndSRB ShaderManager::gridPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->gridPsoAndSrb_;
}

PSOAndSRB ShaderManager::spriteTransformPsoAndSrb() const
{
    std::lock_guard lock(impl_->spriteMutex_);
    return impl_->spriteTransformPsoAndSrb_;
}

PSOAndSRB ShaderManager::clonerSpriteTransformPsoAndSrb() const
{
    std::lock_guard lock(impl_->spriteMutex_);
    return impl_->clonerSpriteTransformPsoAndSrb_;
}

bool ShaderManager::hasClonerSpriteTransformPipeline() const noexcept
{
    return impl_->clonerSpriteTransformPsoAndSrb_.pPSO &&
           impl_->clonerSpriteTransformPsoAndSrb_.pSRB;
}

PSOAndSRB ShaderManager::maskedSpritePsoAndSrb() const
{
    std::lock_guard lock(impl_->spriteMutex_);
    return impl_->maskedSpritePsoAndSrb_;
}

PSOAndSRB ShaderManager::glyphQuadPsoAndSrb() const
{
    std::lock_guard lock(impl_->spriteMutex_);
    return impl_->glyphQuadPsoAndSrb_;
}

PSOAndSRB ShaderManager::glyphQuadTransformPsoAndSrb() const
{
    return impl_->glyphQuadTransformPsoAndSrb_;
}

PSOAndSRB ShaderManager::gizmo3DPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->gizmo3DPsoAndSrb_;
}

PSOAndSRB ShaderManager::gizmo3DTrianglePsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->gizmo3DTrianglePsoAndSrb_;
}

PSOAndSRB ShaderManager::batchSolidRectPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->batchSolidRectPsoAndSrb_;
}

PSOAndSRB ShaderManager::batchSolidRectAAPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->batchSolidRectAAPsoAndSrb_;
}

PSOAndSRB ShaderManager::skyboxPsoAndSrb() const
{
    std::lock_guard lock(impl_->thickMutex_);
    return impl_->skyboxPsoAndSrb_;
}

RenderShaderPair ShaderManager::skyboxShaders() const
{
    return impl_->skyboxShaders_;
}
RefCntAutoPtr<ISampler> ShaderManager::spriteSampler() const
{
    return impl_->spriteSampler_;
}

RefCntAutoPtr<ISampler> ShaderManager::glyphAtlasSampler() const
{
    return impl_->glyphAtlasSampler_;
}

IPipelineStateCache* ShaderManager::pipelineStateCache() const
{
 return impl_->psoCache_.RawPtr();
}

QString ShaderManager::pipelineStateCacheDebugState() const
{
 return impl_->psoCacheDebugState_;
}

bool ShaderManager::isInitialized() const
{
    return impl_->initialized_;
}

std::uint64_t ShaderManager::pipelineGeneration() const
{
    return impl_->pipelineGeneration_.load(std::memory_order_acquire);
}

bool ShaderManager::reloadSpriteShadersFromDisk()
{
    return impl_->reloadSpriteShaders();
}

bool ShaderManager::reloadThickLineAndGizmoShadersFromDisk()
{
    return impl_->reloadThickLineAndGizmoShaders();
}

bool ShaderManager::reloadDotLineShadersFromDisk()
{
    return impl_->reloadDotLineShaders();
}

bool ShaderManager::reloadRemainingGraphicsShadersFromDisk()
{
    return impl_->reloadRemainingGraphicsShaders();
}

}











