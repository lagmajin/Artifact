module;
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

#include <QColor>
#include <QHash>
#include <QImage>
#include <QMatrix4x4>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QTransform>

namespace Diligent {
class ITextureView;
}

export module Artifact.Widgets.CompositionRenderController:LayerDrawingHelpers;

import Artifact.Layer.Abstract;
import Artifact.Layer.Light;
import Artifact.Layer.Shape;
import Artifact.Layer.Video;
import Artifact.Layers.Model3D;
import Artifact.Render.CompositionViewDrawing;
import Artifact.Render.GPUTextureCacheManager;
import Artifact.Widgets.CompositionRenderController;
import Color.Float;
import Core.Light;
import Artifact.Render.IRenderer;
import Image.ImageF32x4_RGBA;
import Time.Rational;
import Utils.Id;
import :PointwisePreviewCache;

export namespace Artifact {

struct DirectShape3DCard {
  std::vector<Detail::float2> fillPoints;
  std::vector<Detail::float2> strokePoints;
  FloatColor fillColor;
  FloatColor strokeColor;
  float strokeWidth = 0.0f;
  bool strokeClosed = false;
};

struct SceneLightEntry {

  ArtifactCore::Light light;

  const ArtifactLightLayer* source = nullptr;

};

constexpr size_t kMaxForwardSceneLights = 8;

struct ModelLayerFrustumCullingDecision {
  bool tested = false;
  bool culled = false;
};

enum class BoxFrustumClass { Intersects, Outside, Unknown };

bool layerHasRasterizerEffectsOrMasks(ArtifactAbstractLayer* targetLayer);
bool layerHasEnabledMatteReferences(ArtifactAbstractLayer* targetLayer);
int layerActiveMatteReferenceCount(ArtifactAbstractLayer* targetLayer);
bool solid3DCardColor(ArtifactAbstractLayer* layer, FloatColor& color);
bool isOpaqueSolid3DCard(ArtifactAbstractLayer* layer);
bool directShape3DCard(ArtifactAbstractLayer* layer, DirectShape3DCard& card);
const ArtifactCore::ImageF32x4_RGBA* textured3DCardBuffer(ArtifactAbstractLayer* layer, QString* sourceKind = nullptr);
std::vector<Detail::float2> makeDirectShapeStrokeQuad(const Detail::float2& start, const Detail::float2& end, float width);
ArtifactVideoLayer* readyVideo3DCardLayer(ArtifactAbstractLayer* layer, int64_t timelineFrame);
QColor toQColor(const FloatColor &color);
ArtifactCore::Light makeSceneLightFromLayer(const ArtifactLightLayer* layer, const ArtifactCore::RationalTime& time);
void reportSceneLightOverflow(size_t lightCount, size_t maxLights);
bool lightAppliesToLayer(const ArtifactLightLayer* light, const ArtifactAbstractLayer* targetLayer);
std::vector<ArtifactCore::Light> filterSceneLightsForLayer(const ArtifactAbstractLayer* targetLayer, const std::vector<SceneLightEntry>& sceneLights);
QString buildLayerSurfaceCacheKey(ArtifactAbstractLayer *layer, const QImage &surface, int64_t frameNumber, quint64 surfaceGeneration);
ModelLayerFrustumCullingDecision classifyModelLayerFrustum(const Artifact3DLayer& layer, const QMatrix4x4& view, const QMatrix4x4& proj);

// Parameters of drawLayerForCompositionView, bundled so per-layer drawing
// blocks can move to their own translation units without changing call sites.
struct LayerDrawingParams {
  ArtifactAbstractLayer* layer = nullptr;
  ArtifactIRenderer* renderer = nullptr;
  float opacityOverride = -1.0f;
  QString* videoDebugOut = nullptr;
  QHash<QString, LayerSurfaceCacheEntry>* surfaceCache = nullptr;
  bool* surfaceCacheDiagnosticsEnabled = nullptr;
  QHash<QString, quint64>* surfaceCacheHitCounts = nullptr;
  QHash<QString, quint64>* surfaceCacheMissCounts = nullptr;
  QHash<QString, quint64>* surfaceCacheBuildCounts = nullptr;
  GPUTextureCacheManager* gpuTextureCacheManager = nullptr;
  int64_t cacheFrameNumber = std::numeric_limits<int64_t>::min();
  bool useGpuPath = false;
  DetailLevel lod = DetailLevel::High;
  const QMatrix4x4* cameraView = nullptr;
  const QMatrix4x4* cameraProj = nullptr;
  const QMatrix4x4* previousCameraView = nullptr;
  const QMatrix4x4* previousCameraProj = nullptr;
  const std::function<QImage(const ArtifactCore::Id&)>* matteSourceResolver = nullptr;
  const std::vector<SceneLightEntry>* sceneLights = nullptr;
  bool interactiveDraft = false;
  bool applyViewportCameraTo2D = false;
  quint64 surfaceGeneration = 1;
  const std::function<Diligent::ITextureView*(ArtifactAbstractLayer*, int64_t, const QSize&)>* precompGpuResolver = nullptr;
  bool deferRasterizerEffectsToGpu = false;
  SolidPointwisePreviewCache* solidPointwiseCache = nullptr;
  CompositionRenderController::ViewportCullingStats* cullingStats = nullptr;
  QRectF localRect;
  QTransform globalTransform;
  QMatrix4x4 globalTransform4x4;
};

bool applySurfaceAndDrawForLayer(LayerDrawingParams& params, QImage surface,
                                 const QRectF& rect, bool allowSurfaceCache);

bool drawSolidImageLayerBlock(LayerDrawingParams& params);
bool drawImageLayerBlock(LayerDrawingParams& params);
bool drawShapeLayerBlock(LayerDrawingParams& params);
bool drawSvgLayerBlock(LayerDrawingParams& params);
bool drawVideoLayerBlock(LayerDrawingParams& params);
bool drawTextLayerBlock(LayerDrawingParams& params);
bool drawCompositionLayerBlock(LayerDrawingParams& params);
bool drawMpmSandLayerBlock(LayerDrawingParams& params);

} // namespace Artifact
