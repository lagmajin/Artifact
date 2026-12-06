#pragma once
#include <cstdint>

#include <QImage>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QTransform>

namespace cv { class Mat; }

namespace Artifact {

QImage renderParticleSurfaceGPU(void* renderer, void* layer,
                                int64_t targetFrame, const QSize& surfaceSize,
                                const QTransform& surfaceMap);
bool isCompositionViewPrecompLayer(void* layer);
bool renderCompositionLayerSurface(void* renderer, void* layer, int64_t cacheFrameNumber,
                                   bool offlineRender, QImage& image);

bool isCompositionViewMpmLayer(void* layer);
void renderCompositionViewMpmLayer(void* layerHandle, void* rendererHandle, int64_t cacheFrameNumber,
                                   float opacityOverride, bool hasRasterizer, const QRectF& localRect,
                                   double lodOutputScale, QImage& surface, QRectF& surfaceBounds);

bool isCompositionViewFormParticleLayer(void* layer);
bool drawCompositionViewFormParticleLayer(void* layer, void* renderer, bool* outLayerDrawHandlesOverlay);

cv::Mat makeCompositionViewFloatEffectMat(const QImage& image);

} // namespace Artifact
