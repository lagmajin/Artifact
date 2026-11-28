module;
#include <cstdint>
#include <utility>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <DiligentCore/Graphics/GraphicsEngine/interface/Texture.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/DeviceContext.h>
#include <DiligentCore/Graphics/GraphicsEngine/interface/RenderDevice.h>
#include <QList>
#include "../../../ArtifactCore/include/Define/DllExportMacro.hpp"
#include <vector>

export module Artifact.Render.Pipeline;
import Layer.Blend;
import Artifact.Layer.Abstract;
import Artifact.Effect.Abstract;
import Artifact.Render.PointwiseEffectFusion;
import Artifact.Render.ROI;
import Graphics.LayerBlendPipeline;
import Graphics.GPUcomputeContext;

export namespace Artifact
{
 using namespace Diligent;
 using ArtifactCore::LayerBlendPipeline;
 using ArtifactCore::GpuContext;
 using ArtifactCore::BlendMode;

 struct GlobalIlluminationInputs
 {
  ITextureView* depth = nullptr;
  ITextureView* normal = nullptr;
  ITextureView* albedo = nullptr;
  ITextureView* velocity = nullptr;
  ITextureView* emission = nullptr;

  bool validForScreenSpace() const
  {
   return depth != nullptr && normal != nullptr && albedo != nullptr;
  }

  bool validForTemporalReuse() const
  {
   return validForScreenSpace() && velocity != nullptr;
  }
 };

 class LIBRARY_DLL_API RenderPipeline
 {
 public:
  RenderPipeline();
  ~RenderPipeline();

  // Per-target auxiliary (AOV) request. Targets are allocated on demand;
  // each has*Target() is request && texture, and every draw gate already
  // null-checks its RTV, so unrequested targets are simply skipped.
  struct AuxiliaryTargetRequest {
    bool emission = false;
    bool normal = false;
    bool velocity = false;
    // Two RGBA32_UINT ping/pong maps; each 8x8 tile carries one source ID per
    // screen-space velocity quadrant.
    // Requested only for beauty motion blur, not for a raw Velocity AOV export.
    bool motionBlurScratch = false;
    bool objectId = false;
    bool materialId = false;
    bool albedo = false;
    bool position = false;
    bool uv = false;
    bool hdrLayerRaster = false;
    // Three reusable RGBA16F targets for one transition composite at a time.
    // They are provisioned only for compositions that contain transitions.
    bool timelineTransition = false;
    bool operator==(const AuxiliaryTargetRequest&) const = default;
  };

  bool initialize(IRenderDevice* device, Uint32 width, Uint32 height,
                  TEXTURE_FORMAT format);
  bool initialize(IRenderDevice* device, Uint32 width, Uint32 height,
                  TEXTURE_FORMAT format,
                  AuxiliaryTargetRequest auxiliaryTargets);
  void resize(Uint32 width, Uint32 height);
  void destroy();

  bool ready() const;

  bool renderComposition(
   IDeviceContext* ctx,
   const std::vector<ArtifactAbstractLayerPtr>& layers,
   int64_t currentFrame,
   ITextureView* outputRTV,
   const RenderROI& renderROI = RenderROI()
  );

  // Apply a pointwise effect stack to the current accumulation entirely on GPU.
  // The result remains available through accumSRV().
  //
  // maskSRV is optional.  When supplied, the stack must have been marked with
  // PointwiseEffectStack::kMaskMixParameterSlot (layer opacity) and the segments
  // must carry requiresMaskMix, so the shader lerps the adjusted result against
  // the untouched accumulation instead of replacing it.  The mask view must be
  // a single-channel texture matching the accumulation resolution.
   bool applyPointwise(
    IDeviceContext* ctx,
    const ArtifactCore::PointwiseEffectStack& stack,
    ITextureView* backgroundSRV = nullptr,
    ITextureView* lutSRV = nullptr,
    ITextureView* historySRV = nullptr,
    ITextureView* maskSRV = nullptr
   );

   // Folds the current accumulation back over the pre-adjustment snapshot using
   // an external blend pipeline and the given blend mode.  Used by adjustment
   // layers whose pointwise pass rewrote the accumulation in place: the blend
   // function only exists in this fold, so Screen/Multiply/etc. are applied
   // here rather than by the pointwise pass itself.
   //
   // Requires a prior applyPointwise() call with a mask/opacity mix so that the
   // pre-adjustment backdrop is still snapshotted.  Returns false when the
   // pipeline is not ready or the blend could not be dispatched, leaving the
   // accumulation as the pointwise pass produced it.
   bool foldAdjustmentBlend(
    IDeviceContext* ctx,
    ArtifactCore::LayerBlendPipeline* blendPipeline,
    ArtifactCore::BlendMode mode);

  // Execute one backend-neutral spatial node over existing GPU-resident
  // RGBA16F targets. Scratch and output must be distinct UAVs.
  // Cold-path preparation; dispatch never allocates Reveal resources.
  bool prepareReveal(IDeviceContext* ctx);
  void prepareRevealMaps(IDeviceContext* ctx,
                         const QList<ArtifactAbstractLayerPtr>& layers);
  ITextureView* revealMapSRV(const ArtifactAbstractLayer* layer) const;

  // historySRV / historyValid let temporal nodes read a neighbouring frame.
  bool applySpatialEffect(
   IDeviceContext* ctx, ITextureView* inputSRV,
   ITextureView* scratchUAV, ITextureView* outputUAV,
   const GpuSpatialEffectNode& node,
   ITextureView* historySRV = nullptr,
   bool historyValid = false,
   ITextureView* revealMap = nullptr);

  // Per-effect mask post-composite.  Reproduces the CPU blend in
  // ArtifactAbstractEffect::applyConfigured: coverage starts at `mix`, is zeroed
  // outside `region` when `regionEnabled`, is scaled by the primary mask's
  // alpha (honouring `maskInverted` and `maskOpacity`), and is multiplied by
  // every additional mask image's alpha before lerping the processed result
  // against the unprocessed source.
  //
  // The primary mask and the additional masks are uploaded as TWO separate
  // textures rather than folded together on the CPU.  Folding would be wrong
  // when maskInverted is set: the CPU specification is
  // (1 - alpha) * opacity * product(additional), so inverting after the fold
  // would invert the additional masks as well.  Keeping them apart lets the
  // shader apply the inversion and opacity to the primary only, exactly as the
  // CPU path does.  It also avoids a CPU pass over the mask texels every frame.
  //
  // A mask whose resolution differs from the surface is stretched, matching the
  // CPU path.  `additionalMaskData` entries are each required to match the
  // surface resolution; a null entry is skipped, mirroring the CPU path.
  //
  // Returns false when the composite cannot run; the caller then rejects the
  // layer so the CPU path stays authoritative.
  struct EffectMaskCompositeParams
  {
   const float* primaryMaskData = nullptr;
   Uint32 primaryMaskWidth = 0;
   Uint32 primaryMaskHeight = 0;
   float maskOpacity = 1.0f;
   bool maskInverted = false;
   float mix = 1.0f;
   bool regionEnabled = false;
   float regionX = 0.0f;
   float regionY = 0.0f;
   float regionWidth = 0.0f;
   float regionHeight = 0.0f;
   // Additional mask images, each authored at the surface resolution.  A null
   // entry is skipped.
   const float* const* additionalMaskData = nullptr;
   Uint32 additionalMaskCount = 0;
  };

  bool applyEffectMaskComposite(
   IDeviceContext* ctx,
   ITextureView* effectSRV, ITextureView* sourceSRV,
   ITextureView* scratchUAV, ITextureView* outputUAV,
   const EffectMaskCompositeParams& params);

  // Snapshots a texture into the pipeline's effect-mask source slot and returns
  // its SRV for applyEffectMaskComposite, or nullptr when the slot is not
  // available.  The slot is a dedicated bundle because every spatial node uses
  // the caller-supplied scratch as its working target, so the untouched layer
  // has nowhere else to live while the effects run.
  ITextureView* snapshotForEffectMask(IDeviceContext* ctx, ITextureView* sourceSRV);

  ITextureView* accumSRV() const;
  ITextureView* accumUAV() const;
  ITextureView* accumRTV() const;
  ITextureView* tempSRV() const;
  ITextureView* tempUAV() const;
  ITextureView* tempRTV() const;
  ITextureView* layerSRV() const;
  ITextureView* layerUAV() const;
  ITextureView* layerRTV() const;
  ITextureView* layerFloatSRV() const;
  ITextureView* layerFloatUAV() const;
  ITextureView* matteAccumSRV() const;
  ITextureView* matteAccumUAV() const;
  ITextureView* matteSourceSRV() const;
  ITextureView* matteSourceSRV(int index) const;
  ITextureView* emissionSRV() const;
  ITextureView* emissionRTV() const;
  bool hasEmissionTarget() const;
  ITextureView* normalSRV() const;
  ITextureView* normalRTV() const;
  bool hasNormalTarget() const;
  ITextureView* velocitySRV() const;
  ITextureView* velocityRTV() const;
  bool hasVelocityTarget() const;
  // Candidate source-pixel index maps. The caller alternates read/write index;
  // map dimensions are ceil(renderWidth/8) by ceil(renderHeight/8).
  ITextureView* motionBlurScratchSRV(unsigned index) const;
  ITextureView* motionBlurScratchUAV(unsigned index) const;
  bool hasMotionBlurScratch() const;
  ITextureView* objectIdSRV() const;
  ITextureView* objectIdRTV() const;
  bool hasObjectIdTarget() const;
  ITextureView* materialIdSRV() const;
  ITextureView* materialIdRTV() const;
  bool hasMaterialIdTarget() const;
  ITextureView* albedoSRV() const;
  ITextureView* albedoRTV() const;
  bool hasAlbedoTarget() const;
  ITextureView* positionSRV() const;
  ITextureView* positionRTV() const;
  bool hasPositionTarget() const;
  ITextureView* uvSRV() const;
  ITextureView* uvRTV() const;
  bool hasUvTarget() const;
  ITextureView* transitionLeftSRV() const;
  ITextureView* transitionLeftUAV() const;
  ITextureView* transitionLeftRTV() const;
  ITextureView* transitionRightSRV() const;
  ITextureView* transitionRightUAV() const;
  ITextureView* transitionRightRTV() const;
  ITextureView* transitionOutputSRV() const;
  ITextureView* transitionOutputUAV() const;
  ITextureView* transitionOutputRTV() const;
  bool hasTimelineTransitionTargets() const;
  GlobalIlluminationInputs globalIlluminationInputs(
      ITextureView* depthSRV) const;
  bool dispatchScreenSpaceGlobalIllumination(
      IDeviceContext* ctx,
      const GlobalIlluminationInputs& inputs,
      float resolutionScale,
      Uint32 raySteps,
      float intensity = 1.0f,
      float depthThickness = 0.01f,
      bool temporalAccumulation = true,
      bool denoise = true);
  // Multiplies the resolved screen-space AO mask into a full-resolution
  // composition color target. Source and destination must not alias.
  bool applyScreenSpaceAmbientOcclusion(
      IDeviceContext* ctx, ITextureView* sourceColor,
      ITextureView* destinationColor, ITextureView* aoMask);
  // Build the FXAA compute state on the owner context before a deferred
  // context records a frame. This keeps resource creation off the worker.
  bool prepareFastApproximateAntiAliasing(IDeviceContext* ctx);
  // Lightweight post-resolve anti-aliasing for geometry rendered into the
  // single-sample composition targets.
  bool applyFastApproximateAntiAliasing(
      IDeviceContext* ctx, ITextureView* sourceColor,
      ITextureView* destinationColor);
  void resetScreenSpaceGlobalIlluminationHistory();

  // ---- GPU-resident temporal effect history ----
  //
  // Stable per-layer key for the fixed history slot pool.  Callers pass the
  // layer id so the mapping stays identical for a layer across frames.
  static std::uint32_t temporalLayerKey(const QString& layerId);

  // A layer's rendered result is recorded here so a temporal effect can read
  // the previous frame as a second texture input without a CPU round trip.
  // Storage is a fixed pool of bounded ping-pong slots, pre-allocated on
  // initialize/resize; recordLayerFrame only copies between existing
  // textures and never allocates.
  //
  // layerKey must be stable for a layer across frames (its id is a natural
  // choice).  Returns false when the pool is exhausted, which tells the
  // caller to use the CPU history path instead — an explicit bounded
  // fallback rather than unbounded growth.
  bool recordLayerFrame(IDeviceContext* ctx, std::uint32_t layerKey,
                        std::int64_t frame,
                        ITextureView* sourceSRV);
  // Returns the retained frame for `frame` when it is exactly the previous
  // frame of `currentFrame`, and reports validity.  A seek, a reverse step, or
  // an explicit invalidateLayerHistory call makes this return false so the
  // effect degrades instead of blending against a distant frame.
  bool layerHistoryView(std::uint32_t layerKey, std::int64_t currentFrame,
                        ITextureView** outSRV);
  void invalidateLayerHistory(std::uint32_t layerKey);
  void invalidateAllLayerHistory();
  ITextureView* screenSpaceGlobalIlluminationSRV() const;
  Uint32 screenSpaceGlobalIlluminationWidth() const;
  Uint32 screenSpaceGlobalIlluminationHeight() const;
  bool updateMatteSourceFromData(IDeviceContext* ctx,
                                  const void* data,
                                  Uint32 width,
                                  Uint32 height,
                                  Uint32 rowStride);
  bool updateMatteSourceFromData(IDeviceContext* ctx,
                                  int index,
                                  const void* data,
                                  Uint32 width,
                                  Uint32 height,
                                  Uint32 rowStride);
  Uint32 width() const;
  Uint32 height() const;

  void swapAccumAndTemp();

 private:
  bool createTextures(IRenderDevice* device, Uint32 width, Uint32 height,
                      TEXTURE_FORMAT format, AuxiliaryTargetRequest request);

  // Pre-allocates the ping-pong textures for every slot in the fixed pool.
  // Called from recordLayerFrame; a no-op once the slots exist, so the
  // steady-state render path performs no allocation.
  bool ensureLayerHistoryStorage();

  struct Impl;
  Impl* impl_ = nullptr;
 };

}
