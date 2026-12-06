#include "../../include/Render/ArtifactCompositionViewOffscreen.hpp"
#include <algorithm>
#include <opencv2/core.hpp>
#include <cstdint>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

#include <QDebug>
#include <QHash>
#include <QSet>
#include <QImage>
#include <QMutex>
#include <QSize>
#include <QString>
#include <QTransform>

import Artifact.Render.IRenderer;
import Artifact.Render.OffscreenComposition;
import Artifact.Layer.Particle;
import Artifact.Layer.Abstract;
import Artifact.Layer.MpmSand2D;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Composition;
import Artifact.Layer.ParametricComposition;
import Artifact.Composition.Setting;
import Artifact.Composition.Abstract;
import Frame.Position;
import Utils.Id;
import CvUtils;

namespace Artifact {

using namespace ArtifactCore;

// GPU particle surfaces for effect/mask pipelines: one persistent offscreen
// renderer per layer. Entries are only ever touched under the mutex below,
// so concurrent viewport/offline draw threads serialize on the (fast) GPU
// surface pass instead of racing on device resources.
struct ParticleGpuSurfaceHelper {
  const void* device = nullptr;
  std::shared_ptr<OffscreenCompositionRenderer> renderer;
};

QImage renderParticleSurfaceGPU(void* rendererHandle,
                                void* layerHandle,
                                int64_t targetFrame,
                                const QSize& surfaceSize,
                                const QTransform& surfaceMap)
{
  auto* renderer = static_cast<ArtifactIRenderer*>(rendererHandle);
  auto* layer = static_cast<ArtifactParticleLayer*>(layerHandle);
  if (!renderer || !layer || surfaceSize.width() <= 0 ||
      surfaceSize.height() <= 0) {
    return {};
  }
  const auto deviceHolder = renderer->device();
  const void* deviceKey = deviceHolder.RawPtr();
  if (!deviceKey) {
    return {};
  }
  static QMutex mutex;
  static QHash<QString, ParticleGpuSurfaceHelper> helpers;
  QMutexLocker lock(&mutex);
  const QString ownerKey = layer->id().toString();
  // Helpers own a renderer plus render-target textures. Evict one entry that is
  // not the current layer instead of clearing the table, which used to force a
  // full device-resource rebuild for every helper on the next frame.
  if (helpers.size() > 16) {
    for (auto evict = helpers.begin(); evict != helpers.end(); ++evict) {
      if (evict.key() != ownerKey) {
        helpers.erase(evict);
        break;
      }
    }
  }
  auto it = helpers.find(ownerKey);
  if (it == helpers.end() || it->device != deviceKey || !it->renderer) {
    // Construction compiles device resources once; reuse amortizes it.
    // Stale-device entries release their device reference here.
    ParticleGpuSurfaceHelper entry;
    entry.device = deviceKey;
    entry.renderer = std::make_shared<OffscreenCompositionRenderer>(
        deviceHolder, renderer->immediateContext(),
        static_cast<std::uint32_t>(surfaceSize.width()),
        static_cast<std::uint32_t>(surfaceSize.height()));
    it = helpers.insert(ownerKey, std::move(entry));
  }
  return it->renderer->renderParticleSurfaceToQImage(
      FramePosition(targetFrame), layer, surfaceSize, surfaceMap);
}

// Nested precomp compositions are rendered into their own target at the mapped
// child frame instead of reusing a frame-independent layer thumbnail (which has
// no transform and no time). One offscreen renderer is cached per precomp layer
// so the target survives across frames.
struct PrecompGpuRenderHelper {
  const void* device = nullptr;
  QSize size;
  std::shared_ptr<OffscreenCompositionRenderer> renderer;
};

static QImage renderPrecompCompositionGPU(void* rendererHandle,
                                   const QString& cacheKey,
                                   void* compositionHandle,
                                   int64_t frameNumber,
                                   const QSize& size)
{
  auto* renderer = static_cast<ArtifactIRenderer*>(rendererHandle);
  auto* composition = static_cast<ArtifactAbstractComposition*>(compositionHandle);
  if (!renderer || !composition || cacheKey.isEmpty() ||
      size.width() <= 0 || size.height() <= 0) {
    return {};
  }
  const auto deviceHolder = renderer->device();
  const void* deviceKey = deviceHolder.RawPtr();
  if (!deviceKey) {
    return {};
  }
  static QMutex mutex;
  static QHash<QString, PrecompGpuRenderHelper> helpers;
  QMutexLocker lock(&mutex);
  // Same eviction policy as the particle helpers: drop one entry that is not
  // the one being requested rather than tearing down every cached renderer.
  if (helpers.size() > 16) {
    for (auto evict = helpers.begin(); evict != helpers.end(); ++evict) {
      if (evict.key() != cacheKey) {
        helpers.erase(evict);
        break;
      }
    }
  }
  auto it = helpers.find(cacheKey);
  if (it == helpers.end() || it->device != deviceKey || it->size != size) {
    PrecompGpuRenderHelper entry;
    entry.device = deviceKey;
    entry.size = size;
    entry.renderer = std::make_shared<OffscreenCompositionRenderer>(
        deviceHolder, renderer->immediateContext(),
        static_cast<std::uint32_t>(size.width()),
        static_cast<std::uint32_t>(size.height()));
    it = helpers.insert(cacheKey, std::move(entry));
  }
  return it->renderer->renderToQImage(FramePosition(frameNumber), composition);
}

bool isCompositionViewPrecompLayer(void* layerHandle)
{
  return dynamic_cast<ArtifactCompositionLayer*>(
      static_cast<ArtifactAbstractLayer*>(layerHandle)) != nullptr;
}

bool renderCompositionLayerSurface(void* renderer, void* layerHandle,
                                   int64_t cacheFrameNumber, bool offlineRender,
                                   QImage& image)
{
  auto* layer = static_cast<ArtifactAbstractLayer*>(layerHandle);
  if (auto* parametricLayer = dynamic_cast<ArtifactParametricCompositionLayer*>(layer)) {
    if (auto childComp = parametricLayer->sourceComposition()) {
      const QSize childSize = childComp->settings().compositionSize();
      const int64_t parentFrame =
          (cacheFrameNumber != std::numeric_limits<int64_t>::min())
              ? cacheFrameNumber : layer->currentFrame();
      const int64_t childFrame = static_cast<int64_t>(std::llround(
          layer->getSourceFrameAtCompFrame(parentFrame)));
      const bool scopeStarted = parametricLayer->beginInputBindingScope();
      image = childComp->getThumbnailAtFrame(
          childFrame, childSize.width(), childSize.height());
      if (scopeStarted) {
        parametricLayer->endInputBindingScope();
      }
    }
    return true;
  }

  if (auto* compLayer = dynamic_cast<ArtifactCompositionLayer*>(layer)) {
    if (auto childComp = compLayer->sourceComposition()) {
      const QSize childSize = childComp->settings().compositionSize();
      // Map the parent timeline frame into the child composition's local time.
      // When time remap is enabled on the precomp layer this applies the remap
      // curve; otherwise it falls back to the layer's startTime/inPoint offset
      // so the child is sampled at the right moment rather than always frame 0.
      const int64_t parentFrame =
          (cacheFrameNumber != std::numeric_limits<int64_t>::min())
              ? cacheFrameNumber
              : layer->currentFrame();
      const double mappedFrameD =
          compLayer->getSourceFrameAtCompFrame(parentFrame);
      const int64_t childFrame = static_cast<int64_t>(std::llround(mappedFrameD));
      const QString precompId = layer->id().toString();
      if (offlineRender) {
        // Offline/queue rendering has a device, so draw the child composition
        // for real at the mapped frame (transforms, timeline and keyframes).
        image = renderPrecompCompositionGPU(
            renderer, precompId, childComp.get(), childFrame, childSize);
      }
      if (image.isNull()) {
        // Without a nested target (interactive thumbnail path) keep the
        // previous approximation, but say so once per layer.
        static QMutex precompThumbnailDiagnosticMutex;
        static QSet<QString> reportedPrecompThumbnails;
        bool reportPrecompThumbnail = false;
        {
          QMutexLocker lock(&precompThumbnailDiagnosticMutex);
          if (!reportedPrecompThumbnails.contains(precompId)) {
            if (reportedPrecompThumbnails.size() >= 512) {
              reportedPrecompThumbnails.clear();
            }
            reportedPrecompThumbnails.insert(precompId);
            reportPrecompThumbnail = true;
          }
        }
        if (reportPrecompThumbnail) {
          qWarning() << "[CompositionView][PrecompDiagnostics] child composition"
                     << "sampled through QImage thumbnail; layerId=" << precompId;
        }
        image = childComp->getThumbnailAtFrame(
            childFrame, childSize.width(), childSize.height());
      }

    }
    return true;
  }

  return false;
}

bool isCompositionViewMpmLayer(void* layerHandle)
{
  return dynamic_cast<ArtifactMpmSand2DLayer*>(
      static_cast<ArtifactAbstractLayer*>(layerHandle)) != nullptr;
}

void renderCompositionViewMpmLayer(void* layerHandle, void* rendererHandle, int64_t cacheFrameNumber,
                                   float opacityOverride, bool hasRasterizer, const QRectF& localRect,
                                   double lodOutputScale, QImage& surface, QRectF& surfaceBounds)
{
  auto* layer = static_cast<ArtifactAbstractLayer*>(layerHandle);
  auto* renderer = static_cast<ArtifactIRenderer*>(rendererHandle);
  auto* mpmSandLayer = static_cast<ArtifactMpmSand2DLayer*>(layer);
    const int64_t targetFrame =
        (cacheFrameNumber != std::numeric_limits<int64_t>::min())
            ? cacheFrameNumber
            : layer->currentFrame();
    mpmSandLayer->goToFrame(targetFrame);
    if (!hasRasterizer) {
      mpmSandLayer->draw(
          renderer, opacityOverride >= 0.0f ? opacityOverride
                                            : layer->opacity());
      return;
    }

    const QRectF renderBounds = mpmSandLayer->particleRenderBounds();
    if (!renderBounds.isValid() || renderBounds.isEmpty()) return;
    constexpr double kMaximumMpmSurfaceDimension = 4096.0;
    constexpr double kMaximumMpmSurfacePixels = 4.0 * 1024.0 * 1024.0;
    const double layerWidth = localRect.width();
    const double layerHeight = localRect.height();
    if (!std::isfinite(layerWidth) || !std::isfinite(layerHeight) ||
        layerWidth <= 0.0 || layerHeight <= 0.0) {
      return;
    }
    const double pixelScale = lodOutputScale * std::min(
        {kMaximumMpmSurfaceDimension / layerWidth,
         kMaximumMpmSurfaceDimension / layerHeight,
         std::sqrt(kMaximumMpmSurfacePixels / layerWidth / layerHeight)});
    if (!std::isfinite(pixelScale) || pixelScale <= 0.0) return;
    const QSize surfaceSize(
        static_cast<int>(std::clamp(
            std::floor(layerWidth * pixelScale), 1.0,
            kMaximumMpmSurfaceDimension)),
        static_cast<int>(std::clamp(
            std::floor(layerHeight * pixelScale), 1.0,
            kMaximumMpmSurfaceDimension)));
    surface = mpmSandLayer->getSoftwareRenderSurface(
        surfaceSize.width(), surfaceSize.height(), &surfaceBounds, true);
}

bool isCompositionViewFormParticleLayer(void* layerHandle)
{
  return dynamic_cast<ArtifactFormParticleLayer*>(
      static_cast<ArtifactAbstractLayer*>(layerHandle)) != nullptr;
}

bool drawCompositionViewFormParticleLayer(void* layerHandle, void* rendererHandle,
                                          bool* outLayerDrawHandlesOverlay)
{
  auto* layer = dynamic_cast<ArtifactFormParticleLayer*>(
      static_cast<ArtifactAbstractLayer*>(layerHandle));
  if (!layer) {
    return false;
  }
  auto* renderer = static_cast<ArtifactIRenderer*>(rendererHandle);
  if (renderer && renderer->isInitialized()) {
    if (outLayerDrawHandlesOverlay) *outLayerDrawHandlesOverlay = true;
    layer->draw(renderer);
  }
  return true;
}

cv::Mat makeCompositionViewFloatEffectMat(const QImage& image)
{
  cv::Mat mat = ArtifactCore::CvUtils::qImageToCvMat(image, true);
  if (mat.type() != CV_32FC4) {
    mat.convertTo(mat, CV_32FC4, 1.0 / 255.0);
  }
  return mat;
}

} // namespace Artifact
