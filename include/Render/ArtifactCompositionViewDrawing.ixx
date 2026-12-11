module;
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include <QHash>
#include <QImage>
#include <QMatrix4x4>
#include <QString>

export module Artifact.Render.CompositionViewDrawing;

import Memory.SharedPtr;
import Artifact.Layer.Abstract;
import Artifact.Layer.Matte;
import Artifact.Composition.Abstract;
import Artifact.Render.IRenderer;
import Artifact.Render.GPUTextureCacheManager;
import Core.Light;
import Image.ImageF32x4_RGBA;
import Utils.Id;

export namespace Artifact {

struct LayerSurfaceCacheEntry {
  QString ownerId;
  QString cacheSignature;
  QImage processedSurface;
  ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> processedBuffer;
  GPUTextureCacheHandle gpuTextureHandle;
  std::int64_t frameNumber = std::numeric_limits<std::int64_t>::min();
};

struct StaticLayerGpuCacheEntry {
  QString ownerId;
  QString cacheSignature;
  QImage processedSurface;
  ArtifactCore::SharedPtr<ArtifactCore::ImageF32x4_RGBA> processedBuffer;
  // No manager-bound texture handle is stored here. This process-global cache
  // is shared by live viewport and offline renderers, so the texture binding
  // is resolved through the active manager each frame.
  std::int64_t lastFrameNumber = std::numeric_limits<std::int64_t>::min();
  std::size_t byteSize = 0;
};

struct StaticLayerGpuCacheDiagnostics {
  quint64 hitCount = 0;
  quint64 missCount = 0;
  int entryCount = 0;
  std::size_t totalBytes = 0;
};

StaticLayerGpuCacheDiagnostics staticLayerGpuCacheDiagnostics();
void clearStaticLayerGpuCache();
void clearStaticLayerGpuCache(GPUTextureCacheManager* gpuTextureCacheManager);

bool layerHasCpuRasterizerWork(ArtifactAbstractLayer* layer);
bool layerUsesSurfaceUploadForCompositionView(ArtifactAbstractLayer* layer);
bool layerUsesGpuTextureCacheForCompositionView(ArtifactAbstractLayer* layer);
bool layerUsesStaticLayerGpuCacheForCompositionView(ArtifactAbstractLayer* layer);
bool applyCompositionFinalEffectsToImage(
    ArtifactAbstractComposition* composition, QImage& image,
    DetailLevel lod = DetailLevel::High);
bool applyCompositionFinalEffectsToBuffer(
    ArtifactAbstractComposition* composition,
    ArtifactCore::ImageF32x4_RGBA& buffer);
void applyRasterizerEffectsAndMasksToSurface(
    ArtifactAbstractLayer* targetLayer, QImage& surface, DetailLevel lod);
void applyRasterizerEffectsAndMasksToSurface(
    ArtifactAbstractLayer* targetLayer,
    ArtifactCore::ImageF32x4_RGBA& surface, DetailLevel lod);
void drawLayerForCompositionView(
    ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
    float opacityOverride = -1.0f, QString* videoDebugOut = nullptr,
    QHash<QString, LayerSurfaceCacheEntry>* surfaceCache = nullptr,
    GPUTextureCacheManager* gpuTextureCacheManager = nullptr,
    std::int64_t cacheFrameNumber = std::numeric_limits<std::int64_t>::min(),
    bool offlineRender = false, DetailLevel lod = DetailLevel::High,
    const std::vector<ArtifactCore::Light>* sceneLights = nullptr,
    const QHash<ArtifactCore::Id, QImage>* matteSourceImages = nullptr);

using GpuClonerGridInstanceDrawCallback = void (*)(
    void*, const QMatrix4x4&, float, const ClonerGridPlacementRange&,
    std::uint32_t);
bool drawGpuClonerGridInstances(
    const ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
    const QMatrix4x4& baseTransform,
    GpuClonerGridInstanceDrawCallback drawCallback, void* drawContext);

QImage applyLayerMatteReferencesToSurface(
    const QImage& surface,
    const std::vector<LayerMatteReference>& references,
    const QHash<ArtifactCore::Id, QImage>& sourceImages,
    QString* diagnosticOut = nullptr);

} // namespace Artifact
