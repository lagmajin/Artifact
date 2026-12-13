module;
#include <array>
#include <cstdint>
#include <vector>
#include <RenderDevice.h>
#include <DeviceContext.h>
#include <CommandList.h>
#include <Texture.h>
#include <Sampler.h>
#include <RefCntAutoPtr.hpp>
#include <BasicMath.hpp>
#include <QFont>
#include <QPointF>
export module Artifact.Render.DiligentImmediateSubmitter;

import Graphics.CBuffer.Constants.VertexShader;
import Artifact.Render.IRenderSubmitter;
import Artifact.Render.RenderCommandBuffer;
import Artifact.Render.PrimitiveRenderer3D;
import Core.ArtifactArray;
import Color.Float;
import Artifact.Render.ShaderManager;
import Frame.Debug;
import Text.GlyphAtlas;
import Text.GlyphLayout;
import Font.FreeFont;
import Graphics.Resource.PSOAndSRB;
import Graphics.ParticleRenderer;
import VertexBuffer;

export namespace Artifact {

using namespace Diligent;
using namespace ArtifactCore;

class DiligentImmediateSubmitter final : public IRenderSubmitter {
public:
    DiligentImmediateSubmitter() = default;
    ~DiligentImmediateSubmitter() override = default;

    void createBuffers(RefCntAutoPtr<IRenderDevice> device, TEXTURE_FORMAT rtvFormat);
    void setPSOs(ShaderManager& shaderManager);
    void destroy();
    void setFrameCostStats(ArtifactCore::RenderCostStats* stats);
    void setDeferredContext(RefCntAutoPtr<IDeviceContext> deferred);
    void setViewportState(const RenderViewportState& state);
    void setPrimitiveRenderer3D(PrimitiveRenderer3D* renderer,
                                bool recorderOwnsState = false);
    void setParticleRenderer(ArtifactCore::ParticleRenderer* renderer);
    bool clonerSpriteGpuReady() const noexcept;
    // Resolves text and atlas changes on the owner before a batch is handed to
    // the recorder. False leaves glyph packets on the synchronous path.
    bool prepareDeferredGlyphPackets(RenderCommandBuffer& buffer,
                                     IDeviceContext* immediateContext);
    void beginFrameDebugCapture();
    void endFrameDebugCapture();
    void setFrameDebugCaptureEnabled(bool enabled);
    std::vector<ArtifactCore::FrameDebugPassRecord> frameDebugPasses() const;

    // This submitter owns mutable PSO, batch, glyph, and deferred-context
    // state. Call submit() from one owner thread per instance; worker-local
    // command buffers do not make a shared submitter safe for concurrent use.
    void submit(RenderCommandBuffer& buf, IDeviceContext* ctx) override;
    bool canRecordDeferred(const RenderCommandBuffer& buf,
                           Uint32 additionalGizmoVertexCount = 0,
                           Uint32 minimumWorkUnits = 16) const noexcept;
    // Records an eligible packet buffer on this instance's dedicated deferred
    // context. Call this and finishDeferredFrame() on the same recorder thread;
    // retain buf until the immediate owner executes outCommandList. This API
    // does not make submitter state safe for concurrent calls.
    bool recordDeferred(RenderCommandBuffer& buf, Uint32 immediateContextId,
                        RefCntAutoPtr<ICommandList>& outCommandList,
                        Uint32 minimumWorkUnits = 16);
    void finishDeferredFrame();

private:
    bool submitImpl(RenderCommandBuffer& buf, IDeviceContext* immediateCtx,
                    Uint32 immediateContextId, bool recordOnly,
                    RefCntAutoPtr<ICommandList>* outCommandList);
    RefCntAutoPtr<IRenderDevice> m_device;

    // ---- Vertex Buffers ----
    RefCntAutoPtr<IBuffer> m_draw_sprite_vertex_buffer;
    RefCntAutoPtr<IBuffer> m_draw_solid_rect_vertex_buffer;
    RefCntAutoPtr<IBuffer> m_draw_solid_triangle_vertex_buffer;
    RefCntAutoPtr<IBuffer> m_draw_solid_circle_vertex_buffer;
    RefCntAutoPtr<IBuffer> m_draw_thick_line_vertex_buffer;
    RefCntAutoPtr<IBuffer> m_draw_dot_line_vertex_buffer;

    // ---- Index Buffers ----
    RefCntAutoPtr<IBuffer> m_draw_solid_rect_index_buffer;

    // ---- Constant Buffers ----
    RefCntAutoPtr<IBuffer> m_draw_sprite_cb;
    RefCntAutoPtr<IBuffer> m_draw_sprite_transform_matrix_cb;
    RefCntAutoPtr<IBuffer> m_draw_cloner_sprite_cb_;
    RefCntAutoPtr<IBuffer> m_draw_solid_rect_cb;
    RefCntAutoPtr<IBuffer> m_draw_solid_rect_trnsform_cb;
    RefCntAutoPtr<IBuffer> m_draw_solid_rect_transform_matrix_cb;
    RefCntAutoPtr<IBuffer> m_draw_gradient_cb;
    RefCntAutoPtr<IBuffer> m_draw_viewer_helper_cb;
    RefCntAutoPtr<IBuffer> m_draw_dot_line_cb;
    RefCntAutoPtr<IBuffer> m_draw_outline_params_cb;

    // ---- Sampler ----
    RefCntAutoPtr<ISampler> m_sprite_sampler;
    RefCntAutoPtr<ISampler> m_glyph_sampler;
    RefCntAutoPtr<ITexture> m_glyph_atlas_texture;
    RefCntAutoPtr<ITextureView> m_glyph_atlas_srv;
    GlyphAtlas m_glyph_atlas;
    struct GlyphSubmission {
        QPointF basePosition;
        QPointF offsetPosition;
        float offsetRotation = 0.0f;
        float offsetScale = 1.0f;
        float offsetOpacity = 1.0f;
        GlyphRect rect;
    };
    struct ResolvedGlyphFont {
        QFont sourceFont;
        char32_t codePoint = 0;
        GlyphRenderMode renderMode = GlyphRenderMode::MonochromeCoverage;
        // Part of the cache identity: two shaped glyphs can share one code
        // point, and a combining mark has no glyph of its own at all.
        uint32_t shapedGlyphIndex = 0;
        QString clusterText;
        QFont font;
        GlyphKey key;
    };
    ArtifactArray<ResolvedGlyphFont> m_resolvedGlyphFonts_;
    static constexpr size_t kResolvedGlyphFontSlotCount = 4096;
    static_assert((kResolvedGlyphFontSlotCount &
                   (kResolvedGlyphFontSlotCount - 1)) == 0);
    std::array<std::int16_t, kResolvedGlyphFontSlotCount>
        m_resolvedGlyphFontSlots_{};
    bool m_resolvedGlyphFontSlotsInitialized_ = false;
    const ResolvedGlyphFont& resolvedGlyphFont(
        const QFont& font, size_t fontHash, char32_t codePoint,
        GlyphRenderMode renderMode, uint32_t shapedGlyphIndex = 0,
        const QString& clusterText = QString(),
        bool isEmojiSequence = false);
    void applyViewportState(IDeviceContext* context) const;

    // Reused by both glyph submit paths.  Capacity is allocated during renderer
    // setup so ordinary text edits do not allocate in frame submission.
    std::vector<GlyphSubmission> m_glyph_submission_scratch_;
    ArtifactCore::RenderCostStats* m_frameCostStats_ = nullptr;
    PrimitiveRenderer3D* m_primitiveRenderer3D_ = nullptr;
    bool m_deferredPrimitiveRendererOwnsState_ = false;
    ArtifactCore::ParticleRenderer* m_particleRenderer_ = nullptr;
    std::vector<ArtifactCore::FrameDebugPassRecord> m_currentFrameDebugPasses_;
    std::vector<ArtifactCore::FrameDebugPassRecord> m_lastFrameDebugPasses_;
    // When false, the submit paths skip building FrameDebugPassRecord objects
    // and their QString bindings entirely.  The records are only read when a
    // diagnostics surface polls frameDebugSnapshot(), so collecting them every
    // frame costs QString formatting for data nobody consumes.
    bool m_frameDebugCaptureEnabled_ = false;

    // H3: Current PSO for per-submit deduplication
    IPipelineState* m_currentPSO_ = nullptr;

    // Graphics shader hot reload: generation observed at setPSOs() time;
    // refreshGraphicsPipelinesIfStale() re-clones the sprite-family
    // pipelines when ShaderManager rebuilds them. Submit boundaries only.
    ShaderManager* m_shaderManager_ = nullptr;
    std::uint64_t m_pipelineGeneration_ = 0;
    void refreshGraphicsPipelinesIfStale();

    // H5: Immutable unit-quad VB for opacity==1.0f sprites (avoids mapWriteDiscard per draw)
    RefCntAutoPtr<IBuffer> m_sprite_unit_quad_vb_;

    // Immutable (0,0)-(1,1) quad shared by the submitters whose rectangle
    // geometry is constant.  The solid-rect input layout binds ATTRIB0 as a
    // float2 with the RectVertex stride, so the per-draw vertex color those
    // submitters used to upload was never read by the shader.
    RefCntAutoPtr<IBuffer> m_draw_solid_rect_unit_quad_vb_;

    // Phase 7a: deferred context for recording; nullptr = immediate fallback
    RefCntAutoPtr<IDeviceContext> m_deferredCtx_;
    RenderViewportState m_viewportState_;

    // Phase 8: run-batching for line/tri/quad micro-prims. Consecutive
    // packets sharing a bitwise-identical xform accumulate into fixed CPU
    // staging and flush as one Map + one Draw. Staging capacity is reserved
    // in createBuffers; no hot-path allocation afterwards. Quads ride the
    // existing triangle-strip PSO via degenerate verts (no new shaders).
    static constexpr Uint32 k_batch_prim_verts = 4096;
    std::vector<RectVertex> m_batchLineVerts_;
    std::vector<RectVertex> m_batchTriVerts_;
    std::vector<RectVertex> m_batchQuadVerts_;
    RenderSolidTransform2D m_batchLineXform_{};
    RenderSolidTransform2D m_batchTriXform_{};
    RenderSolidTransform2D m_batchQuadXform_{};
    bool m_batchLineActive_ = false;
    bool m_batchTriActive_ = false;
    bool m_batchQuadActive_ = false;
    RectVertex m_batchQuadLast_{};
    bool m_batchQuadHasLast_ = false;
    RefCntAutoPtr<IBuffer> m_batch_line_vb_;
    RefCntAutoPtr<IBuffer> m_batch_tri_vb_;
    RefCntAutoPtr<IBuffer> m_batch_quad_vb_;

    // AtlasSprite runs (glyph quads share one atlas texture): positions are
    // baked to pixels on CPU (bit-exact: unit * scale is exact for 0/1, then
    // the same NDC math runs on identical inputs) and drawn with the
    // EXISTING sprite PSO through a degenerate-linked static index buffer.
    // Run key is (texture, screenSize); per-sprite xform is baked away.
    static constexpr Uint32 k_batch_sprite_quads = 1024;
    std::vector<SpriteVertex> m_batchSpriteVerts_;
    ITextureView* m_batchSpriteSRV_ = nullptr;
    RenderSolidTransform2D m_batchSpriteXform_{};
    bool m_batchSpriteActive_ = false;
    RefCntAutoPtr<IBuffer> m_batch_sprite_vb_;
    RefCntAutoPtr<IBuffer> m_batch_sprite_ib_;

    // Phase 3: CPU staging + GPU buffers for solid-rect batching
    struct BatchRectVertexAA { float2 pos; float4 color; float2 uv; }; // 32 bytes
    static constexpr Uint32 k_batch_solid_rect_max = 512;
    std::vector<BatchRectVertexAA> m_batch_solid_rect_cpu_;
    int m_batchSolidRectCount_ = 0;
    RefCntAutoPtr<IBuffer> m_batch_solid_rect_vb_;
    RefCntAutoPtr<IBuffer> m_batch_solid_rect_ib_;
    RefCntAutoPtr<IBuffer> m_batch_solid_rect_indirect_args_;
    bool m_batch_solid_rect_indirect_supported_ = false;

    // H1: Cached SRB variable pointers for per-draw texture SRV updates
    // These point into per-PSO SRBs; nulled in destroy(), repopulated in setPSOs()
    IShaderResourceVariable* m_var_sprite_gTexture_      = nullptr;
    IShaderResourceVariable* m_var_spriteXform_gTexture_ = nullptr;
    IShaderResourceVariable* m_var_clonerGridOutput_      = nullptr;
    IShaderResourceVariable* m_var_clonerSprite_gTexture_ = nullptr;
    IShaderResourceVariable* m_var_maskedSprite_gScene_  = nullptr;
    IShaderResourceVariable* m_var_maskedSprite_gMask_   = nullptr;
    IShaderResourceVariable* m_var_glyph_gTexture_       = nullptr;
    IShaderResourceVariable* m_var_glyphXform_gTexture_  = nullptr;

    // ---- PSOs ----
    PSOAndSRB m_draw_sprite_pso_and_srb;
    PSOAndSRB m_draw_sprite_transform_pso_and_srb;
    PSOAndSRB m_draw_cloner_sprite_transform_pso_and_srb_;
    PSOAndSRB m_draw_masked_sprite_pso_and_srb;
    PSOAndSRB m_draw_glyph_pso_and_srb;
    PSOAndSRB m_draw_glyph_transform_pso_and_srb;
    PSOAndSRB m_draw_solid_rect_pso_and_srb;
    PSOAndSRB m_draw_solid_rect_transform_pso_and_srb;
    PSOAndSRB m_draw_gradient_rect_pso_and_srb;
    PSOAndSRB m_draw_line_pso_and_srb;
    PSOAndSRB m_draw_thick_line_pso_and_srb;
    PSOAndSRB m_draw_dot_line_pso_and_srb;
    PSOAndSRB m_draw_solid_triangle_pso_and_srb;
    PSOAndSRB m_draw_checkerboard_pso_and_srb;
    PSOAndSRB m_draw_grid_pso_and_srb;
    PSOAndSRB m_draw_rect_outline_pso_and_srb;
    PSOAndSRB m_draw_batch_solid_rect_pso_and_srb;

    // ---- Submit helpers (one per packet type) ----
    void submitSolidRect     (const SolidRectPkt&,      IDeviceContext*, ITextureView*);
    void submitSolidRectXform(const SolidRectXformPkt&, IDeviceContext*, ITextureView*);
    void submitGradientRect(const GradientRectPkt&, IDeviceContext*, ITextureView*);
    void submitLine          (const LinePkt&,           IDeviceContext*, ITextureView*);
    void submitQuad          (const QuadPkt&,           IDeviceContext*, ITextureView*);
    void submitDotLine       (const DotLinePkt&,        IDeviceContext*, ITextureView*);
    void submitSolidTri      (const SolidTriPkt&,       IDeviceContext*, ITextureView*);
    void submitSolidCircle   (const SolidCirclePkt&,    IDeviceContext*, ITextureView*);
    void submitCheckerboard  (const CheckerboardPkt&,   IDeviceContext*, ITextureView*);
    void submitGrid          (const GridPkt&,           IDeviceContext*, ITextureView*);
    void submitRectOutline   (const RectOutlinePkt&,    IDeviceContext*, ITextureView*);
    void submitSprite        (const SpritePkt&,         IDeviceContext*, ITextureView*);
    void submitSpriteXform   (const SpriteXformPkt&,    IDeviceContext*, ITextureView*);
    void submitClonerGridDispatch(ClonerGridDispatchPkt&, IDeviceContext*);
    void submitClonerSpriteXform(const ClonerSpriteXformPkt&, IDeviceContext*, ITextureView*,
                                 bool placementDispatchSucceeded);
    void submitAtlasSprite   (const AtlasSpritePkt&,    IDeviceContext*, ITextureView*);
    void submitAtlasSpriteXform(const AtlasSpriteXformPkt&, IDeviceContext*, ITextureView*);
    void submitTexturedTriangleXform(const TexturedTriangleXformPkt&, IDeviceContext*, ITextureView*);
    void submitMaskedSprite  (const MaskedSpritePkt&,   IDeviceContext*, ITextureView*);
    void submitBillboard     (const BillboardPkt&,      IDeviceContext*, ITextureView*);
    void submitBillboardImage(BillboardImagePkt&, IDeviceContext*, ITextureView*);
    void submitParticles     (const ParticlePkt&,       IDeviceContext*, ITextureView*, ITextureView*);
    void submitGlyphText(const GlyphTextPkt&, const RenderCommandBuffer&,
                         IDeviceContext*, ITextureView*);
    void submitGlyphTextTransformed(const GlyphTextXformPkt&,
                                    const RenderCommandBuffer&,
                                    IDeviceContext*, ITextureView*);
    void recordDebugPass(ArtifactCore::FrameDebugPassRecord&& pass);
};

} // namespace Artifact
