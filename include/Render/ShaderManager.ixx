module;
#include <cstdint>
#include <RenderDevice.h>
#include <PipelineStateCache.h>
#include <Sampler.h>
#include <RefCntAutoPtr.hpp>
#include <QString>

export module Artifact.Render.ShaderManager;

import Graphics.Shader.Set;
import Graphics.Resource.PSOAndSRB;

export namespace Artifact {

using namespace Diligent;
using namespace ArtifactCore;

class ShaderManager {
public:
    ShaderManager();
    explicit ShaderManager(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat);
    ~ShaderManager();

    void initialize(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat);
    void createShaders();
    void createPSOs();
    // Select optional Cloner pipeline creation before createPSOs().
    void setClonerGpuPlacementEnabled(bool enabled) noexcept;
    void destroy();
    void abandonDeviceResources();

    RenderShaderPair lineShaders() const;
    RenderShaderPair outlineShaders() const;
    RenderShaderPair solidShaders() const;
    RenderShaderPair spriteShaders() const;
    RenderShaderPair thickLineShaders() const;
    RenderShaderPair dotLineShaders() const;
    RenderShaderPair solidTriangleShaders() const;
    RenderShaderPair checkerboardShaders() const;
    RenderShaderPair gridShaders() const;
    RenderShaderPair maskedSpriteShaders() const;

    PSOAndSRB linePsoAndSrb() const;
    PSOAndSRB outlinePsoAndSrb() const;
    PSOAndSRB solidRectPsoAndSrb() const;
    PSOAndSRB solidRectTransformPsoAndSrb() const;
    PSOAndSRB gradientRectPsoAndSrb() const;
    PSOAndSRB spritePsoAndSrb() const;
    PSOAndSRB thickLinePsoAndSrb() const;
    PSOAndSRB dotLinePsoAndSrb() const;
    PSOAndSRB solidTrianglePsoAndSrb() const;
    PSOAndSRB checkerboardPsoAndSrb() const;
    PSOAndSRB gridPsoAndSrb() const;
    PSOAndSRB spriteTransformPsoAndSrb() const;
    PSOAndSRB clonerSpriteTransformPsoAndSrb() const;
    bool hasClonerSpriteTransformPipeline() const noexcept;
    PSOAndSRB maskedSpritePsoAndSrb() const;
    PSOAndSRB glyphQuadPsoAndSrb() const;
    PSOAndSRB glyphQuadTransformPsoAndSrb() const;
    PSOAndSRB gizmo3DPsoAndSrb() const;
    PSOAndSRB gizmo3DTrianglePsoAndSrb() const;
    PSOAndSRB batchSolidRectPsoAndSrb() const;
    PSOAndSRB batchSolidRectAAPsoAndSrb() const;

    /// Skybox rendering PSO (fullscreen triangle with cubemap sampling)
    PSOAndSRB skyboxPsoAndSrb() const;
    RenderShaderPair skyboxShaders() const;
    void drawSkybox(Diligent::IDeviceContext *context,
                    Diligent::ITextureView *environmentMap,
                    const float *inverseViewProjection,
                    float intensity,
                    float rotationRadians);

    /// Glyph quad PSO for GPU text rendering
    RefCntAutoPtr<ISampler> spriteSampler() const;
    RefCntAutoPtr<ISampler> glyphAtlasSampler() const;
    IPipelineStateCache* pipelineStateCache() const;
    /// Diagnostic state for the persistent PSO cache (no hit/miss counters).
    QString pipelineStateCacheDebugState() const;

    bool isInitialized() const;

    // ─── Graphics shader hot reload (Phase 2 pilot: DrawSprite) ───────
    // Bumped (release) after a successful sprite pipeline rebuild; cheap
    // for consumers (e.g. DiligentImmediateSubmitter) to poll at coarse
    // boundaries instead of holding callbacks.
    std::uint64_t pipelineGeneration() const;
    // Re-reads SpriteVS.hlsl/SpritePS.hlsl from the shader hot-reload
    // directory (see ArtifactCore shaderHotReloadDirectory) and, when
    // their content changed, recompiles the sprite shaders and rebuilds
    // the DrawSprite PSO. On any failure the current pipeline stays in
    // place and false is returned. Only the DrawSprite PSO participates
    // in this phase; other PSOs sharing sprite shader objects keep the
    // previously compiled shaders.
    bool reloadSpriteShadersFromDisk();
    // Thick-line/gizmo counterpart: re-reads ThickLineVS.hlsl,
    // ThickLinePS.hlsl and GizmoVS.hlsl and rebuilds the Line, ThickLine,
    // SolidTriangle, Gizmo3D and Gizmo3DTriangle PSOs (all-or-nothing).
    bool reloadThickLineAndGizmoShadersFromDisk();
    // DotLine counterpart: DotLineVS.hlsl/DotLinePS.hlsl overrides and
    // DrawDotLine PSO rebuild.
    bool reloadDotLineShadersFromDisk();
    // Remaining families (Solid/Outline/Gradient/Checker/Grid/Batch/
    // Skybox): re-reads their override files and rebuilds the nine PSOs
    // all-or-nothing via saved create-infos.
    bool reloadRemainingGraphicsShadersFromDisk();

private:
    class Impl;
    Impl* impl_;
};

}


