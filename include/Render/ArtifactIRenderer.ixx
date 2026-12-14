module;
#include "LocalFogConstants.hpp"
#include "MpmSurfaceVertex.hpp"
#include <QVector3D>
#include <utility>
// ArtifactIRenderer maintenance rule:
// Do not rewrite the existing D3D12-specific path by guesswork.
// Do not replace this renderer with a Qt-only implementation.
// Extend backends carefully while preserving the current Diligent/D3D12
// architecture.
#include <DeviceContext.h>
#include <cstddef>
#include <cstdint>
#include <Buffer.h>
#include <QFont>
#include <QImage>
#include <QMatrix4x4>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTransform>
#include <QUuid>
#include <QWidget>
#include <windows.h>
#include <QtGlobal>
#include <RefCntAutoPtr.hpp>
#include <RenderDevice.h>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <vector>
#include <Graphics/InstanceData.h>

struct ArtifactRendererFloat2 {
  float x = 0.0f;
  float y = 0.0f;
  ArtifactRendererFloat2() = default;
  ArtifactRendererFloat2(float x_, float y_) : x(x_), y(y_) {}
};

struct ArtifactRendererFloat3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  ArtifactRendererFloat3() = default;
  ArtifactRendererFloat3(float x_, float y_, float z_)
      : x(x_), y(y_), z(z_) {}
};

export module Artifact.Render.IRenderer;

import Color.Float;
export import Graphics.SurfaceColorContract;
import Text.LayoutContract;
import Text.Style;
import Utils.String.UniString;
import Mesh;
import Material.Material;
import Image.ImageF32x4_RGBA;
import Image.UploadConversion;
import Memory.SharedPtr;
export import Image.MultiChannelImage;
import Frame.Debug;
import Graphics.RayTracingManager;
import Graphics.LayerBlendPipeline;
import Layer.Blend;
import Graphics.ParticleData;
export import Artifact.Render.RenderCommandBuffer;
import Core.Light;
import Artifact.LOD.Manager;
import Core.ArtifactArray;

export namespace Artifact {
using namespace ArtifactCore;

enum class PolylineCap { Flat = 0, Round = 1, Square = 2 };
enum class PolylineJoin { Miter = 0, Round = 1, Bevel = 2 };
struct PolylineStyle {
  float thickness = 1.0f;
  PolylineCap cap = PolylineCap::Flat;
  PolylineJoin join = PolylineJoin::Miter;
  bool closed = false;
  std::vector<float> dashPattern;
  // Dash pattern phase shift in local units (animated marching ants).
  float dashOffset = 0.0f;
  // Along-path gradient: per-segment color lerp from gradientStart (t=0)
  // to gradientEnd (t=1). Disabled = solid color.
  bool gradientEnabled = false;
  FloatColor gradientStart = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
  FloatColor gradientEnd = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
};

namespace Detail {
struct RenderShaderPair {
  void *VS = nullptr;
  void *PS = nullptr;
};

struct PSOAndSRB {
  void *pPSO = nullptr;
  void *pSRB = nullptr;
};

using float2 = ::ArtifactRendererFloat2;
using float3 = ::ArtifactRendererFloat3;
} // namespace Detail

enum class GlobalIlluminationMode {
  Off,
  Auto,
  SSGI,
  DDGI,
  Hybrid
};

enum class GlobalIlluminationQuality {
  Performance,
  Balanced,
  Quality
};

struct GlobalIlluminationSettings {
  // AO remains opt-in until the full 3D AOV path has runtime acceptance
  // coverage. This prevents auxiliary-target state from affecting the normal
  // viewport when no explicit lighting-quality mode has been selected.
  bool enabled = false;
  GlobalIlluminationMode mode = GlobalIlluminationMode::Auto;
  GlobalIlluminationQuality quality = GlobalIlluminationQuality::Balanced;
  bool temporalAccumulation = true;
  bool denoise = true;
  bool adaptiveBudget = true;
  float targetGpuTimeMs = 3.0f;
  float ssgiResolutionScale = 0.5f;
  unsigned int ssgiRaySteps = 10;
  unsigned int ddgiRaysPerProbe = 48;
  unsigned int ddgiProbeUpdateBudget = 128;
};

struct GlobalIlluminationState {
  GlobalIlluminationMode requestedMode = GlobalIlluminationMode::Off;
  GlobalIlluminationMode selectedMode = GlobalIlluminationMode::Off;
  GlobalIlluminationQuality quality = GlobalIlluminationQuality::Balanced;
  bool rayTracingSupported = false;
  bool usingFallback = false;
};

// View-only controls for the 2.5D smoke volume. Defaults preserve the
// existing output and never modify the simulated fields.
struct SmokeVolumeLook {
  FloatColor denseColor = FloatColor(0.42f, 0.72f, 1.0f, 1.0f);
  float densityRampStart = 0.12f;
  float densityRampEnd = 0.45f;
  float densityRampStrength = 0.0f;
  float scatteringBrightness = 1.0f;
  float shadowDensity = 0.8f;
  float detailFrequency = 0.42f;
  float detailContrast = 0.55f;
};

// GPU Cloner placement ABI consumed by the sprite vertex shader. A group
// contains slot 0 for the base clone followed by stable generator-order slots.
struct ClonerGridPlacementRecord {
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  float offsetZ = 0.0f;
  std::uint32_t cloneIndex = 0;
  std::uint32_t valid = 0;
  float rotationDegrees = 0.0f;
  float localScaleX = 1.0f;
  float localScaleY = 1.0f;
};
static_assert(sizeof(ClonerGridPlacementRecord) == 32);
static_assert(offsetof(ClonerGridPlacementRecord, cloneIndex) == 12);
static_assert(offsetof(ClonerGridPlacementRecord, valid) == 16);
static_assert(offsetof(ClonerGridPlacementRecord, rotationDegrees) == 20);
static_assert(offsetof(ClonerGridPlacementRecord, localScaleX) == 24);
static_assert(offsetof(ClonerGridPlacementRecord, localScaleY) == 28);

struct ClonerGridPlacementRange {
  Diligent::IBuffer *buffer = nullptr;
  std::uint32_t firstIndex = 0;
  std::uint32_t count = 0;
  std::size_t dispatchPacketIndex = static_cast<std::size_t>(-1);
  // Invalidated whenever the renderer submits the batch that owns this range.
  std::uint64_t batchGeneration = 0;
  // The vertex shader applies each placement record's local rotation and scale.
  bool rotationAware = false;
};

class ArtifactIRenderer {
public:
  enum class HeadlessOutputPrecision {
    Sdr8,
    LinearFloat32
  };

  class Impl;
  using DeferredContextWorkRecorder = bool (*)(
      void *userData, Diligent::IDeviceContext *deferredContext);

  ArtifactIRenderer();
  explicit ArtifactIRenderer(
      Diligent::RefCntAutoPtr<Diligent::IRenderDevice> pDevice,
      Diligent::RefCntAutoPtr<Diligent::IDeviceContext> pContext,
      QWidget *widget);
  ~ArtifactIRenderer();

  void initialize(QWidget *widget);
  // GUI creates and owns the native render HWND, then passes its handle and
  // physical size; this path acquires the app's shared device/context.
  void initializeOnRenderThread(HWND renderHwnd, int physicalWidth,
                                int physicalHeight);
  // Creates a separate device/context for a dedicated drawing owner. GPU
  // resources from the app's shared device must not be passed to this renderer.
  void initializeIndependentOnRenderThread(HWND renderHwnd, int physicalWidth,
                                          int physicalHeight,
                                          int adapterId = -1);
  void initializeHeadless(int width, int height);
  void initializeHeadless(int width, int height,
                          HeadlessOutputPrecision outputPrecision);
  // Opt in to the production Cloner GPU placement and sprite pipelines for
  // headless renderer contract tests. The existing overload remains disabled.
  void initializeHeadless(int width, int height,
                          bool enableGpuClonerPlacement);
  void initializeHeadless(int width, int height,
                          bool enableGpuClonerPlacement,
                          HeadlessOutputPrecision outputPrecision);
  void initializeHeadlessWithAdapter(int width, int height, int adapterId);
  void initializeHeadlessWithAdapter(
      int width, int height, int adapterId,
      HeadlessOutputPrecision outputPrecision);
  void createSwapChain(QWidget *widget);
  void recreateSwapChain(QWidget *widget);

  void clear();
  void flush();
  // Composition display transforms go through the renderer so UI-side code
  // does not retain or pass the shared immediate context into a GPU pass.
  void updateViewportDisplayLut(const float *data, int edge,
                                float inputMin, float inputMax);
  void clearViewportDisplayLut();
  Diligent::ITextureView *applyViewportDisplayTransform(
      Diligent::ITextureView *source,
      Diligent::ITextureView *destination, int width, int height);
  // Flush queued packets after recording them on the bounded deferred worker.
  // The next immediate-render barrier or present executes the recorded batch;
  // unsupported packet mixes fall back to the synchronous flush path.
  bool flushDeferredPacketsAsync();
  // userData must remain alive until executeDeferredContextWork returns.
  // Referenced resources must remain alive and unchanged until that call ends.
  bool startDeferredContextWork(void *userData,
                               DeferredContextWorkRecorder recorder);
  bool executeDeferredContextWork();
  void flushAndWait(bool restoreRenderTarget = true);
  // Reserve total packet capacity on the renderer owner thread before worker
  // recording. Completed worker buffers merge in slot order without growth.
  void reserveRenderCommandPackets(std::size_t totalCapacity);
  // Call after every worker lease has been released. Failure leaves both the
  // renderer queue and pool buffers unchanged (including target/capacity errors).
  bool tryMergeCompletedWorkerBuffers(RenderCommandBufferPool &pool);
  // Synchronously record fixed-capacity worker partitions, then merge them
  // into the current 2D command stream in worker-index order. Before calling,
  // reserve each pool slot with beginFrame/reserveAll/reset and reserve the
  // renderer queue with reserveRenderCommandPackets. The recorder is shared
  // across workers, so synchronize any shared callback state. It must only
  // build CPU packets through its lease; it must not call back into the
  // renderer or submit GPU work.
  template <typename Recorder>
  bool recordParallelCommands(RenderCommandBufferPool &pool,
                              std::size_t workerCount,
                              std::size_t packetCapacityPerWorker,
                              std::size_t estimatedWorkItems,
                              Recorder &&recorder) {
    using RecorderType = std::remove_reference_t<Recorder>;
    auto *context = const_cast<void *>(
        static_cast<const void *>(std::addressof(recorder)));
    return recordParallelCommandsErased(
        pool, workerCount, packetCapacityPerWorker, estimatedWorkItems, context,
        [](void *opaque, std::size_t workerIndex, std::size_t workers,
           RenderCommandBufferPool::WorkerBufferLease &lease) {
          return (*static_cast<RecorderType *>(opaque))(
              workerIndex, workers, lease);
        });
  }
  quint64 flushCount() const;
  qint64 flushContextTimeUs() const;
  void destroy();
  void present();
  bool isInitialized() const;
  bool hasSwapChain() const;
  quint64 presentAttemptCount() const;
  quint64 presentSuccessCount() const;
  quint64 presentFailureCount() const;
  quint64 presentSkippedCount() const;
  quint64 deferredWorkerSubmitCount() const;
  quint64 deferredWorkerShadowMapOverlapCount() const;
  quintptr lastShadowMapExecutionThreadId() const noexcept;
  quint64 deferredContextWorkCount() const;
  QString deferredContextWorkDebugState() const;
  QString lastPresentStatus() const;
  void beginFrameCostCapture();
  void endFrameCostCapture();
  void beginFrameGpuProfiling(quint64 executionId);
  void endFrameGpuProfiling();
  ArtifactCore::RenderCostStats frameCostStats() const;
  std::vector<ArtifactCore::FrameDebugPassRecord> frameDebugPasses() const;
  double lastFrameGpuTimeMs() const;
  // Per-pass GPU timing. Brackets the GPU work recorded between the matching
  // begin/end calls; returns false (and records nothing) unless
  // ARTIFACT_ENABLE_GPU_PASS_TIMING is set. endGpuPassFrame() submits the
  // collected brackets for the frame and must be called once per frame.
  bool beginGpuPassTiming(const char *passName);
  void endGpuPassTiming();
  void endGpuPassFrame(quint64 executionId);
  QString gpuPassTimingDebugState() const;
  bool hasFrameGpuTiming() const;
  quint64 lastFrameGpuTimingExecutionId() const;
  QString particleDebugState() const;
  bool particleDrawQueued() const;
  QString glyphAtlasDebugState() const;
  QString gpuAdapterDebugState() const;
  QString gpuValidationDebugState() const;
  QString gpuAdapterRegistryDebugState() const;
  QString rayTracingDebugState() const;
  void setGlobalIlluminationSettings(const GlobalIlluminationSettings &settings);
  static GlobalIlluminationSettings recommendedGlobalIlluminationSettings(
      GlobalIlluminationQuality quality);
  GlobalIlluminationSettings globalIlluminationSettings() const;
  GlobalIlluminationState globalIlluminationState() const;
  QString globalIlluminationDebugState() const;
  QString pipelineStateCacheDebugState() const;
  QString shadowMapDebugState() const;

  // Order-less readback retains the legacy RGBA source contract.
  QImage readbackToImage() const;
  QImage readbackToImage(ArtifactCore::SurfaceChannelOrder channelOrder) const;
  ArtifactCore::ImageF32x4_RGBA readbackToImageF32() const;
  // Order-less texture readback overloads retain the legacy RGBA contract.
  QImage readbackTextureViewToImage(
      Diligent::ITextureView *textureView) const;
  QImage readbackTextureViewToImage(
      Diligent::ITextureView *textureView,
      ArtifactCore::SurfaceChannelOrder channelOrder) const;
  QImage readbackDepthToImage() const;
  Diligent::ITextureView *liveDepthStencilView() const;
  Diligent::ITextureView *liveDepthShaderResourceView() const;
  ArtifactCore::MultiChannelImage readbackToMultiChannelImage() const;
  // Async readback: returns whether a bounded readback slot was acquired.
  // A false result is transient backpressure; no callback is issued.
  using ReadbackCallback = std::function<void(const QImage &)>;
  bool readbackToImageAsync(ReadbackCallback callback) const;
  bool readbackTextureViewToImageAsync(
      Diligent::ITextureView *textureView,
      ReadbackCallback callback) const;
  bool readbackTextureViewToImageAsync(
      Diligent::ITextureView *textureView,
      ArtifactCore::SurfaceChannelOrder channelOrder,
      ReadbackCallback callback) const;

  // Native RGBA8 readback. A pool slot remains leased while the receiver
  // retains the payload; allocation is permitted only at cold boundaries.
  using ReadbackBufferCallback = std::function<void(
      ArtifactCore::SharedPtr<const ArtifactCore::ImageUploadBuffer>)>;
  bool readbackTextureViewToBufferAsync(
      Diligent::ITextureView *textureView,
      ReadbackBufferCallback callback, bool allowColdAllocation = false) const;
  bool readbackTextureViewToBufferAsync(
      Diligent::ITextureView *textureView,
      ArtifactCore::SurfaceChannelOrder channelOrder,
      ReadbackBufferCallback callback, bool allowColdAllocation = false) const;

  void setClearColor(const FloatColor &color);
  FloatColor getClearColor() const;
  void setViewportSize(float w, float h);
  void setViewportRect(float w, float h);
  // Select a sub-rectangle of the currently bound render target.  The logical
  // viewport remains local to the rectangle; Diligent applies the offset and
  // scissor when commands are submitted.
  void setViewportRect(float x, float y, float w, float h,
                       float renderTargetW, float renderTargetH);
  void unbindColorTargetsForCompute();
  // Prepare outside the frame loop. The pass consumes matching, single-sample
  // linear HDR color and device depth from the same perspective draw.
  bool prepareHeightFog();
  bool prepareLocalFog();
  // colorChannelOrder describes the value order shared by colorSRV and
  // outputUAV. tint is always logical RGB and is adapted to that order.
  bool applySceneLocalFog(Diligent::ITextureView* colorSRV, Diligent::ITextureView* depthSRV,
                          Diligent::ITextureView* outputUAV, const QMatrix4x4& view,
                          const QMatrix4x4& projection, const QVector3D& minimum,
                          const QVector3D& maximum, const QVector3D& tint,
                          float density, float windSpeed, float timeSeconds, bool useSceneLight,
                          ArtifactCore::SurfaceChannelOrder colorChannelOrder,
                          bool outputStraightRgba = false);
  bool applyLocalFog(Diligent::ITextureView* colorSRV, Diligent::ITextureView* depthSRV,
                     Diligent::ITextureView* outputUAV, Diligent::ITextureView* lightDepthSRV,
                     const LocalFogConstants& params);
  bool applyHeightFog(Diligent::ITextureView* colorSRV, Diligent::ITextureView* depthSRV,
                      Diligent::ITextureView* outputUAV, const QMatrix4x4& view,
                      const QMatrix4x4& projection, const QVector3D& fogColor,
                      float extinctionAtGround, float heightFalloff, float groundHeight,
                      float clearDepth, bool premultiplied);
  void setDevicePixelRatio(float dpr);

  // ==== マルチチャンネルレンダリング ====
  void setMultiChannelEnabled(bool enabled);
  bool isMultiChannelEnabled() const;

  enum class ChannelType {
    Red,
    Green,
    Blue,
    Alpha,
    Depth,
    NormalX,
    NormalY,
    NormalZ,
    VelocityX,
    VelocityY,
    ObjectId,
    MaterialId,
    AlbedoR,
    AlbedoG,
    AlbedoB,
    Emission,
    PositionX,
    PositionY,
    PositionZ,
    U,
    V,
    Custom
  };

  void setChannelEnabled(ChannelType channel, bool enabled);
  bool isChannelEnabled(ChannelType channel) const;
  QImage readbackChannelToImage(ChannelType channel) const;
  void setAuxiliaryChannelSource(ChannelType channel,
                                 Diligent::ITextureView *textureView);
  void setMeshEmissionOnlyPass(bool enabled);
  bool isMeshEmissionOnlyPass() const;
  void setMeshIdPass(ChannelType channel, float encodedId);
  void setMeshNormalOnlyPass(bool enabled);
  bool isMeshNormalOnlyPass() const;
  void setMeshVelocityOnlyPass(bool enabled);
  bool isMeshVelocityOnlyPass() const;
  void setMeshAlbedoOnlyPass(bool enabled);
  bool isMeshAlbedoOnlyPass() const;
  void setMeshPositionOnlyPass(bool enabled);
  bool isMeshPositionOnlyPass() const;
  void setMeshUvOnlyPass(bool enabled);
  bool isMeshUvOnlyPass() const;
  // P1-4: viewport-wide mesh shading mode for 3D model layer draws.
  // 0 = Shaded (the layer's own shading request applies), 1 = Wireframe,
  // 2 = Wireframe on Shaded. Auxiliary mesh passes (emission / id / normal /
  // velocity / albedo / position / uv) always resolve to 0 so AOV semantics
  // are unchanged. Viewport-only display state: the Render Queue owns its
  // own ArtifactIRenderer instances and never sees this value.
  void setMeshViewportShadingMode(int mode);
  int meshViewportShadingMode() const;
  // P1-4: viewport-only backface culling. Applied to the mesh renderer used
  // for viewport draws; Render Queue uses its own renderer instance and is
  // not affected.
  void setMeshBackfaceCulling(bool enabled);
  bool isMeshBackfaceCulling() const;
  void setCanvasSize(float w, float h);
  void setPan(float x, float y);
  void getPan(float &x, float &y) const;
  void setZoom(float zoom);
  void setRotation(float degrees);
  float getRotation() const;
  float getZoom() const;
  void panBy(float dx, float dy);
  void resetView();
  void fitToViewport(float margin = 50.0f);
  void fillToViewport(float margin = 0.0f);
  void setViewMatrix(const QMatrix4x4 &view);
  void setProjectionMatrix(const QMatrix4x4 &proj);
  void setUseExternalMatrices(bool use);
  void setGizmoCameraMatrices(const QMatrix4x4 &view, const QMatrix4x4 &proj);
  void resetGizmoCameraMatrices();
  void set3DCameraMatrices(const QMatrix4x4 &view, const QMatrix4x4 &proj);
  void setPrevious3DCameraMatrices(const QMatrix4x4 &view,
                                   const QMatrix4x4 &proj);
  void reset3DCameraMatrices();
  void setStereoCameraMatrices(const QMatrix4x4 &leftView,
                               const QMatrix4x4 &rightView,
                               const QMatrix4x4 &proj);
  void resetStereoCameraMatrices();
  QMatrix4x4 getViewMatrix() const;
  QMatrix4x4 getProjectionMatrix() const;
  void zoomAroundViewportPoint(Detail::float2 viewportPos, float newZoom);

  Detail::float2 canvasToViewport(Detail::float2 pos) const;
  Detail::float2 viewportToCanvas(Detail::float2 pos) const;

  // LOD (Level of Detail)
  void setDetailLevel(LODManager::DetailLevel lod);
  LODManager::DetailLevel detailLevel() const;

  void drawRectOutline(float x, float y, float w, float h,
                       const FloatColor &color);
  void drawRectOutline(Detail::float2 pos, Detail::float2 size,
                       const FloatColor &color);
  void drawDashedRectOutline(float x, float y, float w, float h,
                             const FloatColor &color, float thickness = 1.0f,
                             float dashLength = 8.0f,
                             float gapLength = 4.0f);
  void drawDashedRectOutline(Detail::float2 pos, Detail::float2 size,
                             const FloatColor &color, float thickness = 1.0f,
                             float dashLength = 8.0f,
                             float gapLength = 4.0f);
  void drawOverlayPanel(float x, float y, float w, float h,
                        const FloatColor &fillColor,
                        const FloatColor &outlineColor,
                        float opacity = 1.0f);
  void drawOverlayPanel(Detail::float2 pos, Detail::float2 size,
                        const FloatColor &fillColor,
                        const FloatColor &outlineColor,
                        float opacity = 1.0f);
  void drawRoundedPanel(float x, float y, float w, float h, float radius,
                        const FloatColor &fillColor,
                        const FloatColor &outlineColor,
                        float opacity = 1.0f,
                        float outlineThickness = 1.0f);
  void drawRoundedPanel(Detail::float2 pos, Detail::float2 size, float radius,
                        const FloatColor &fillColor,
                        const FloatColor &outlineColor,
                        float opacity = 1.0f,
                        float outlineThickness = 1.0f);
  void drawSolidLine(Detail::float2 start, Detail::float2 end,
                     const FloatColor &color, float thickness);
  void drawArcLocal(Detail::float2 center, float radius, float startAngleDeg,
                    float endAngleDeg, float thickness,
                    const FloatColor &color);
  void drawPolyline(const std::vector<Detail::float2> &points,
                    const FloatColor &color, float thickness);
  void drawStyledPolyline(const std::vector<Detail::float2> &points,
                          const PolylineStyle &style,
                          const FloatColor &color);
  void drawQuadLocal(Detail::float2 p0, Detail::float2 p1, Detail::float2 p2,
                     Detail::float2 p3, const FloatColor &color);
  void drawSolidRect(float x, float y, float w, float h);
  void drawSolidRect(float x, float y, float w, float h,
                     const FloatColor &color, float opacity = 1.0f);
  void drawSolidRect(Detail::float2 pos, Detail::float2 size,
                     const FloatColor &color, float opacity = 1.0f);
  void drawPoint(float x, float y, float size, const FloatColor &color);
  void drawParticles(const ArtifactCore::ParticleRenderData &data);
  // Accepted rvalue packets take ownership; rejected draws leave data intact.
  void drawParticles(ArtifactCore::ParticleRenderData &&data);
  // Register a straight-alpha RGBA8 image atlas for GPU particle sampling.
  // Returns an opaque id to store in ParticleRenderData::textureId, or 0 when
  // the GPU particle renderer is unavailable. The pixel data is copied during
  // this call. Call from the render/GUI thread.
  ArtifactCore::ParticleTextureId registerParticleTexture(
      const ArtifactCore::ParticleTextureUpload &upload);
  // Drops a registered atlas. Draws queued before the call keep their own
  // texture reference; later draws that still carry the id render procedurally.
  void releaseParticleTexture(ArtifactCore::ParticleTextureId id);
  // Changes whenever the underlying particle renderer is recreated, so callers
  // know their cached ids must be re-registered.
  std::uint64_t particleTextureGeneration() const;
  // Queue one bounded solid mesh using reusable triangle-batch storage.
  // Vertices are composition-space coordinates and remain caller-owned if rejected.
  bool acquireMpmSurfaceBuffer(ArtifactCore::ArtifactArray<MpmSurfaceVertex> &vertices,
                               std::size_t minimumCapacity);
  bool drawMpmSurface(ArtifactCore::ArtifactArray<MpmSurfaceVertex> &vertices,
                      const FloatColor &color);
  void drawSprite(float x, float y, float w, float h);
  void drawSprite(Detail::float2 pos, Detail::float2 size);
  void drawSprite(float x, float y, float w, float h,
                  Diligent::ITextureView *pSRV, float opacity = 1.0f);
  void drawSprite(float x, float y, float w, float h, const QImage &image,
                  float opacity = 1.0f);
  void drawText(const QRectF &rect, const QString &text, const QFont &font,
                const FloatColor &color,
                Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignTop,
                float opacity = 1.0f,
                const FloatColor &outlineColor = FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                float outlineThickness = 0.0f);
  void drawTextTransformed(const QRectF &rect, const QString &text,
                           const QFont &font, const FloatColor &color,
                           const QMatrix4x4 &transform,
                           Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignTop,
                           float opacity = 1.0f,
                           const FloatColor &outlineColor = FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
                           float outlineThickness = 0.0f);
  void drawGlyphText(float x, float y, const ArtifactCore::UniString &text,
                     const ArtifactCore::TextStyle &style,
                     const FloatColor &color, float opacity = 1.0f);
  void drawGlyphs(std::span<const ArtifactCore::GlyphItem> glyphs,
                  const ArtifactCore::TextStyle &style,
                  const FloatColor &color, float opacity = 1.0f);
  void drawGlyphsTransformed(
      std::span<const ArtifactCore::GlyphItem> glyphs,
      const ArtifactCore::TextStyle &style,
      const FloatColor &color,
      const QMatrix4x4 &transform,
      const QPointF &origin,
      float opacity = 1.0f,
      const FloatColor &outlineColor = FloatColor{0.0f, 0.0f, 0.0f, 0.0f},
      float outlineThickness = 0.0f,
      float blurRadius = 0.0f,
      bool useGlyphColorOverrides = true,
      bool useTwoPointFiveD = false,
      float twoPointFiveDCameraDistance = 1000.0f,
      bool useTwoPointFiveDDepthOfField = false,
      float twoPointFiveDFocusDepth = 0.0f,
      float twoPointFiveDFocusRange = 250.0f,
      float twoPointFiveDMaxBlur = 12.0f);
  void drawSpriteTransformed(float x, float y, float w, float h,
                             const QTransform &transform, const QImage &image,
                             float opacity = 1.0f);
  void drawSpriteRotated(float x, float y, float w, float h, float angleDegrees,
                         const QImage &image, float opacity = 1.0f);
  void drawSpriteTransformed(float x, float y, float w, float h,
                             const QMatrix4x4 &transform, const QImage &image,
                             float opacity = 1.0f,
                             const QRectF &uvRect = QRectF(0.0, 0.0, 1.0, 1.0));
  void drawSpriteTransformed(float x, float y, float w, float h,
                             const QMatrix4x4 &transform,
                             const ArtifactCore::ImageF32x4_RGBA &image,
                             float opacity = 1.0f,
                             const QRectF &uvRect = QRectF(0.0, 0.0, 1.0, 1.0));
  void drawSpriteTransformed(float x, float y, float w, float h,
                             const QMatrix4x4 &transform,
                             Diligent::ITextureView *texture,
                             float opacity = 1.0f);
  void drawSpriteTransformed(float x, float y, float w, float h,
                             const QMatrix4x4 &transform,
                             Diligent::ITextureView *texture, float opacity,
                             const QRectF &uvRect);
  // Draw authoritative 2D smoke/flame fields through the bounded Diligent
  // volume path. Field pointers are read only during this call; false means
  // the caller should use its existing renderer fallback.
  bool drawSmokeVolumeField(const float *densityField,
                            const float *flameLifetimeField,
                            int fieldWidth, int fieldHeight,
                            const QRectF &localBounds,
                            const QMatrix4x4 &transform,
                            const FloatColor &smokeColor,
                            float opacity,
                            float temporalPhaseSeconds,
                            float detailStrength,
                            const SmokeVolumeLook& look = {});
  bool drawSpriteTransformedClonerGrid(
      float x, float y, float w, float h, const QMatrix4x4 &baseTransform,
      const QMatrix4x4 &cpuFallbackTransform,
      Diligent::ITextureView *texture, float opacity,
      const ClonerGridPlacementRange &placementRange,
      std::uint32_t placementIndex);
  void drawMaskedTextureLocal(float x, float y, float w, float h,
                              Diligent::ITextureView *sceneTexture,
                              const QImage &maskImage, float opacity = 1.0f);
  void drawRectLocal(float x, float y, float w, float h,
                     const FloatColor &color, float opacity = 1.0f);
  void drawSolidRectTransformed(float x, float y, float w, float h,
                                const QTransform &transform,
                                const FloatColor &color, float opacity = 1.0f);
  void drawSolidRectTransformed(float x, float y, float w, float h,
                                const QMatrix4x4 &transform,
                                const FloatColor &color, float opacity = 1.0f);
  void drawGradientRectTransformed(float x, float y, float w, float h,
                                  const QMatrix4x4 &transform,
                                  const FloatColor &startColor,
                                  const FloatColor &endColor,
                                  int fillType,
                                  float angleDegrees,
                                  bool reverse = false,
                                  float centerX = 0.5f,
                                  float centerY = 0.5f,
                                  float scale = 1.0f,
                                  float offset = 0.0f,
                                  float opacity = 1.0f,
                                  bool linearColorInterpolation = false);
  void drawRectOutlineLocal(float x, float y, float w, float h,
                            const FloatColor &color);
  void drawThickLineLocal(Detail::float2 p1, Detail::float2 p2, float thickness,
                          const FloatColor &color);
  void drawDotLineLocal(Detail::float2 p1, Detail::float2 p2, float thickness,
                        float spacing, const FloatColor &color);
  void drawDashedLineLocal(Detail::float2 p1, Detail::float2 p2,
                           float thickness, float dashLength, float gapLength,
                           const FloatColor &color);
  void drawBezierLocal(Detail::float2 p0, Detail::float2 p1, Detail::float2 p2,
                       float thickness, const FloatColor &color);
  void drawBezierLocal(Detail::float2 p0, Detail::float2 p1, Detail::float2 p2,
                       Detail::float2 p3, float thickness,
                       const FloatColor &color);
  void drawSolidTriangleLocal(Detail::float2 p0, Detail::float2 p1,
                              Detail::float2 p2, const FloatColor &color);
  void drawGradientTriangleLocal(Detail::float2 p0, Detail::float2 p1,
                                 Detail::float2 p2,
                                 const FloatColor &color0,
                                 const FloatColor &color1,
                                 const FloatColor &color2);
  void drawSolidPolygonLocal(const std::vector<Detail::float2> &points,
                             const FloatColor &color);
  void drawTexturedTriangleTransformed(Detail::float2 p0, Detail::float2 p1,
                                       Detail::float2 p2, Detail::float2 uv0,
                                       Detail::float2 uv1, Detail::float2 uv2,
                                       const QMatrix4x4 &transform,
                                       Diligent::ITextureView *texture,
                                       float opacity = 1.0f);
  Diligent::ITextureView* textureForImage(
      const ArtifactCore::ImageF32x4_RGBA& image);
  Diligent::ITextureView* textureForImage(
      const ArtifactCore::ImageF32x4_RGBA& image,
      const QUuid& sourceIdentityId, quint64 sourceVersion,
      qint64 sourceFrameContentKey);
  Diligent::ITextureView* textureForVideoFrame(
      const ArtifactCore::ImageF32x4_RGBA& image,
      const QUuid& videoLayerId, qint64 frameContentKey,
      const ArtifactCore::ImageUploadBuffer* preparedUpload = nullptr);
  Diligent::ITextureView* textureForVideoFrame(
      const ArtifactCore::ImageF32x4_RGBA& image,
      const QUuid& videoLayerId, qint64 frameContentKey,
      const ArtifactCore::ImageUploadBuffer* preparedUpload,
        bool residentOnly);
  // Resolve a prepared frame from plain dimensions and immutable upload data.
  // This path does not access the QObject-backed CPU image cache.
  Diligent::ITextureView* textureForVideoFrame(
      int width, int height, const QUuid& videoLayerId,
      qint64 frameContentKey, quint64 contentRevision,
      const ArtifactCore::ImageUploadBuffer& preparedUpload,
      bool residentOnly);
  Diligent::ITextureView* textureForImage(const QImage& image);

  // Gizmo specialized APIs
  void drawCircle(float x, float y, float radius, const FloatColor &color,
                  float thickness = 1.0f, bool fill = false);
  void drawCrosshair(float x, float y, float size, const FloatColor &color);

  // 3D Gizmo APIs
  // These are viewport-manipulator primitives, not literal 3D mesh lines.
  void drawGizmoLine(Detail::float3 start, Detail::float3 end,
                     const FloatColor &color, float thickness = 1.0f);
  void drawGizmoArrow(Detail::float3 start, Detail::float3 end,
                      const FloatColor &color, float size = 1.0f);
  void drawGizmoRing(Detail::float3 center, Detail::float3 normal, float radius,
                     const FloatColor &color, float thickness = 1.0f);
  void drawGizmoTorus(Detail::float3 center, Detail::float3 normal,
                      float majorRadius, float minorRadius,
                      const FloatColor &color);
  void drawGizmoCube(Detail::float3 center, float halfExtent,
                     const FloatColor &color);
  // Submit all accumulated 3D gizmo geometry in one batch draw call.
  // Call once after all drawGizmo*/draw3D* calls for a frame.
  void flushGizmo3D();
  void draw3DLine(Detail::float3 start, Detail::float3 end,
                  const FloatColor &color, float thickness = 1.0f);
  void draw3DArrow(Detail::float3 start, Detail::float3 end,
                   const FloatColor &color, float size = 1.0f);
  void draw3DCircle(Detail::float3 center, Detail::float3 normal, float radius,
                    const FloatColor &color, float thickness = 1.0f);
  void draw3DQuad(Detail::float3 v0, Detail::float3 v1, Detail::float3 v2,
                  Detail::float3 v3, const FloatColor &color);
  void draw3DCard(const QRectF &localRect, const QMatrix4x4 &modelMatrix,
                  const FloatColor &color, float opacity = 1.0f,
                  bool writeDepth = true);
  void draw3DTexturedCard(const QRectF &localRect,
                          const QMatrix4x4 &modelMatrix,
                          Diligent::ITextureView *texture,
                          float opacity = 1.0f);
  // Queues a camera-facing billboard into the active render batch. The caller
  // resolves the texture; the packet retains its SRV through worker execution.
  void draw3DBillboardQuad(Detail::float3 center, Detail::float2 size,
                           Diligent::ITextureView *texture,
                           const FloatColor &tint, float opacity = 1.0f,
                           float rollDegrees = 0.0f);
  // Project3D-style camera projection for textured cards. Scoped per draw:
  // set source + matrices + enabled, draw, then resetProjector().
  void setProjectorSource(Diligent::ITextureView *textureView);
  void setProjectorMatrices(const QMatrix4x4 &view, const QMatrix4x4 &proj);
  void setProjectorEnabled(bool enabled);
  void resetProjector();
  void draw3DShape(const std::vector<Detail::float2> &points,
                   const QMatrix4x4 &modelMatrix, const FloatColor &color,
                   float opacity = 1.0f, bool writeDepth = true);
  void drawMesh(const QString &cacheKey, const ArtifactCore::Mesh &mesh,
                const ArtifactCore::Material &material,
                const QMatrix4x4 &modelMatrix, float opacity = 1.0f,
                int shadingMode = 3,
                const QMatrix4x4 *previousModelMatrix = nullptr,
                Diligent::ITextureView *baseColorTextureView = nullptr);
  // Instanced mesh draw for CloneLayer 3D sources. Instance transforms must
  // already be world-space; the mesh-shader LOD path, ray-tracing
  // registration, and debug shading-mode override stay single-instance only.
  void drawMeshInstanced(const QString &cacheKey,
                         const ArtifactCore::Mesh &mesh,
                         const ArtifactCore::Material &material,
                         const std::vector<ArtifactCore::InstanceData> &instances,
                         float opacity = 1.0f, int shadingMode = 3);
  // Multi-material mesh draw. The mesh holds every source primitive already
  // concatenated, and its material slots describe the contiguous index span
  // each of the supplied materials covers.  Hierarchy transforms coming from a
  // USD stage are applied per source mesh by passing one instance entry per
  // mesh; the slot spans then pick the matching material.  The single-material
  // drawMesh path above stays authoritative when slots are absent.
  void drawMeshMulti(const QString &cacheKey,
                     const ArtifactCore::Mesh &mesh,
                     const std::vector<ArtifactCore::Material> &materials,
                     const std::vector<ArtifactCore::InstanceData> &instances,
                     float opacity = 1.0f, int shadingMode = 3);

  void drawCheckerboard(float x, float y, float w, float h, float tileSize,
                        const FloatColor &c1, const FloatColor &c2);

  // Offscreen rendering for group layers
  void *createOffscreenTexture(int width, int height);
  // Floating-point offscreen target intended for compute post-processing.
  void *createOffscreenComputeTexture(int width, int height);
  void *createOffscreenDepthTexture(int width, int height);
  void *createOffscreenMultisampleTexture(int width, int height,
                                          Diligent::TEXTURE_FORMAT format,
                                          Diligent::Uint32 sampleCount = 4);
  void *createOffscreenMultisampleDepthTexture(
      int width, int height, Diligent::Uint32 sampleCount = 4);
  bool resolveOffscreenMultisampleTexture(void *sourceTextureView,
                                          void *destinationTextureView);
  // Returns the shader-resource view owned by an offscreen color RTV. The
  // caller must keep the source RTV alive and must not Release this view.
  Diligent::ITextureView *offscreenTextureShaderResourceView(
      void *textureView) const;
  // Returns the unordered-access view owned by an offscreen color RTV.
  // The caller must keep the source RTV alive and must not Release this view.
  Diligent::ITextureView *offscreenTextureUnorderedAccessView(
      void *textureView) const;
  void destroyOffscreenTexture(void *textureView);
  void pushRenderTarget(void *textureView);
  void pushRenderTarget(void *textureView, void *depthTextureView);
  void popRenderTarget();
  void clearRenderTarget(const FloatColor &color);
  void clearRenderTarget(void *textureView, const FloatColor &color);
  void clearDepthRenderTarget(void *depthTextureView, float depth = 1.0f);
  void clearDepthRenderTargetForColor(void *colorTextureView,
                                      void *depthTextureView,
                                      float depth = 1.0f);
  void drawOffscreenTexture(void *textureView, const QRectF &bounds,
                            float opacity = 1.0f);
  void drawGrid(float x, float y, float w, float h, float spacing,
                float thickness, const FloatColor &color);
  void setUpscaleConfig(bool enable, float sharpness);
  std::unique_ptr<ArtifactCore::LayerBlendPipeline> createLayerBlendPipeline() const;
  bool blendLayers(ArtifactCore::LayerBlendPipeline *pipeline,
                   Diligent::ITextureView *srcSRV,
                   Diligent::ITextureView *dstSRV,
                   Diligent::ITextureView *outUAV,
                   ArtifactCore::BlendMode mode, float opacity) const;
  bool blendLayers(ArtifactCore::LayerBlendPipeline *pipeline,
                   Diligent::ITextureView *srcSRV,
                   Diligent::ITextureView *dstSRV,
                   Diligent::ITextureView *outUAV,
                   ArtifactCore::BlendMode mode, float opacity,
                   const ArtifactCore::ComputeRegion &region) const;
  bool crossfadeLayers(ArtifactCore::LayerBlendPipeline *pipeline,
                       Diligent::ITextureView *leftSRV,
                       Diligent::ITextureView *rightSRV,
                       Diligent::ITextureView *outUAV, float progress,
                       const ArtifactCore::ComputeRegion &region,
                       float leftOpacity = 1.0f,
                       float rightOpacity = 1.0f) const;
  bool convertBgraAccumulatorToStraightRgba(
      ArtifactCore::LayerBlendPipeline *pipeline,
      Diligent::ITextureView *sourceSRV,
      Diligent::ITextureView *destinationUAV,
      Diligent::Uint32 width, Diligent::Uint32 height) const;
  bool displayTextureComponent(
      ArtifactCore::LayerBlendPipeline *pipeline,
      Diligent::ITextureView *sourceSRV,
      Diligent::ITextureView *destinationUAV,
      Diligent::Uint32 component, Diligent::Uint32 width,
      Diligent::Uint32 height) const;
  bool displayCompositeChannel(
      ArtifactCore::LayerBlendPipeline *pipeline,
      Diligent::ITextureView *sourceSRV,
      Diligent::ITextureView *destinationUAV,
      Diligent::Uint32 mode, Diligent::Uint32 componentY,
      Diligent::Uint32 componentZ, Diligent::Uint32 width,
      Diligent::Uint32 height) const;
  bool copyTextureOutsideRegion(
      Diligent::ITextureView *sourceSRV,
      Diligent::ITextureView *destinationUAV,
      const ArtifactCore::ComputeRegion &region) const;
  bool clearTextureRegion(ArtifactCore::LayerBlendPipeline *pipeline,
                          Diligent::ITextureView *outUAV,
                          const ArtifactCore::ComputeRegion &region) const;
  bool convertLayerToFloat(ArtifactCore::LayerBlendPipeline *pipeline,
                           Diligent::ITextureView *srcSRV,
                           Diligent::ITextureView *outUAV,
                           Diligent::Uint32 width,
                           Diligent::Uint32 height) const;
  bool convertLayerToFloat(ArtifactCore::LayerBlendPipeline *pipeline,
                           Diligent::ITextureView *srcSRV,
                           Diligent::ITextureView *outUAV,
                           Diligent::Uint32 width,
                           Diligent::Uint32 height,
                           const ArtifactCore::ComputeRegion &region) const;
  bool applyTrackMatte(ArtifactCore::LayerBlendPipeline *pipeline,
                       Diligent::ITextureView *layerSRV,
                       Diligent::ITextureView *matteSrc0SRV,
                       Diligent::ITextureView *matteSrc1SRV,
                       Diligent::ITextureView *matteSrc2SRV,
                       Diligent::ITextureView *outUAV,
                       const ArtifactCore::MatteTrackParams &params,
                       Diligent::Uint32 width,
                       Diligent::Uint32 height,
                       Diligent::ITextureView *priorMaskSRV = nullptr,
                       bool outputMaskOnly = false) const;
   // Display-only viewport exposure and false-color clipping warnings. Writes
   // to dstUAV and never mutates srcSRV, so readback and output stay untouched.
   // gainStops is in stops; gamma/saturation and thresholds are dimensionless.
   bool applyViewportExposure(Diligent::ITextureView *srcSRV,
                              Diligent::ITextureView *dstUAV,
                              Diligent::Uint32 width,
                              Diligent::Uint32 height,
                              float gainStops,
                              float gamma,
                              float saturation,
                              bool clippingWarningsEnabled,
                              float underThreshold,
                              float overThreshold) const;

  // Build the Cloner placement PSO and constants on a caller-selected cold
  // path. It is not initialized automatically, so existing renderer startup
  // keeps its current cost and behavior.
  bool initializeClonerGridPlacementGpu();
  bool clonerGridPlacementGpuReady() const;
  // Generate centered Grid/Matrix offsets when rows and depth are nonzero.
  // rows=depth=0 encodes Linear offsets with columns as count and spacingXYZ
  // as the per-clone offset. rows=0, depth=1 encodes Radial placement with
  // columns as count, spacingXYZ as radius/startAngle/endAngle, and
  // placementRotationStep as the per-clone rotation increment. A finite
  // modifierTranslation is applied after that placement rotation. Plain scale
  // is applied to sprite-local vertices. The returned
  // range is valid until its submitter batch is submitted. The renderer rejects
  // stale ranges afterward so callers can select their CPU fallback. No GPU
  // readback is done.
  bool dispatchClonerGridPlacement(
      std::uint32_t columns, std::uint32_t rows, std::uint32_t depth,
      float spacingX, float spacingY, float spacingZ,
      float placementRotationStep,
      float modifierTranslationX, float modifierTranslationY,
      float modifierTranslationZ,
      float modifierRotationDegrees,
      float modifierScaleX, float modifierScaleY,
      ClonerGridPlacementRange &outputRange) const;

  Diligent::RefCntAutoPtr<Diligent::IRenderDevice> device() const;
  Diligent::RefCntAutoPtr<Diligent::IDeviceContext> immediateContext() const;
  Diligent::ITextureView *layerTextureView() const;
  Diligent::ITextureView *layerRenderTargetView() const;
  Diligent::ITextureView *rayTracingOutputTextureView() const;
  ArtifactCore::IRayTracingManager *rayTracingManager() const;
  void setOverrideRTV(Diligent::ITextureView *rtv);
  void setOverrideDSV(Diligent::ITextureView *dsv);

  void setSceneLights(const std::vector<ArtifactCore::Light> &lights);
  // Builds (and caches) an IES photometric LUT for every distinct
  // Light::iesProfilePath() in the current scene lights and binds it to the
  // mesh renderers. Call after setSceneLights(); the viewport and the offline
  // render queue both use it so the exported cone matches the preview.
  // Missing or unparsable files clear the binding; the light keeps its
  // analytic cone falloff.
  void refreshIesLightProfiles();
  void setEnvironmentMap(const QString &path, float intensity = 1.0f);
  void setEnvironmentRotation(float degrees);
  void setEnvironmentBackgroundVisible(bool visible);
  Diligent::ITextureView *environmentMapView() const;
  void drawEnvironmentSkybox();
  const std::vector<ArtifactCore::Light> &getSceneLights() const;
  void beginShadowMapFrame(const QMatrix4x4 &lightViewProjection,
                           const ArtifactCore::Light *shadowLight,
                           bool collectFogCasters = false);
  void renderShadowMapFrame();
  // Borrow the current shadow SRV and the exact matrix used to render it.
  // Call after renderShadowMapFrame() and before starting the next shadow frame.
  Diligent::ITextureView* currentShadowMap(QMatrix4x4& lightViewProjection) const;

private:
  using ParallelCommandRecorder = bool (*)(
      void *, std::size_t, std::size_t,
      RenderCommandBufferPool::WorkerBufferLease &);
  bool recordParallelCommandsErased(RenderCommandBufferPool &pool,
                                    std::size_t workerCount,
                                    std::size_t packetCapacityPerWorker,
                                    std::size_t estimatedWorkItems,
                                    void *context,
                                    ParallelCommandRecorder recorder);
  std::unique_ptr<Impl> impl_;
};

} // namespace Artifact
