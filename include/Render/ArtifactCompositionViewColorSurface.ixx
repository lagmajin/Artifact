module;
#include <QImage>
#include <QSize>

export module Artifact.Render.CompositionViewColorSurface;

import Color.Float;
import Graphics.SurfaceColorContract;

export namespace Artifact {

ArtifactCore::SurfaceColorDescriptor qImageCvMatSurfaceDescriptor(
    const QImage& image);

QImage normalizeQImageForCvEffectBoundary(const QImage& image);

QImage makeVersionedSolidGradientImage(
    const QSize& size, const ArtifactCore::FloatColor& startColor,
    const ArtifactCore::FloatColor& endColor, int fillType, float angleDegrees,
    bool reverse, float centerX, float centerY, float scale, float offset,
    int colorPipelineVersion);

} // namespace Artifact
