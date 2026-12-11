module;
#include <QRectF>

export module Artifact.Widgets.CompositionRenderController:PointwisePreviewCache;

import Artifact.Layer.Abstract;
import Artifact.Render.IRenderer;

export namespace Artifact {

class SolidPointwisePreviewCache final {
  class Impl;
  Impl* impl_ = nullptr;

public:
  SolidPointwisePreviewCache();
  SolidPointwisePreviewCache(const SolidPointwisePreviewCache&) = delete;
  SolidPointwisePreviewCache& operator=(
      const SolidPointwisePreviewCache&) = delete;
  SolidPointwisePreviewCache(SolidPointwisePreviewCache&&) = delete;
  SolidPointwisePreviewCache& operator=(
      SolidPointwisePreviewCache&&) = delete;
  ~SolidPointwisePreviewCache();

  void clear(ArtifactIRenderer* renderer = nullptr);
  void* resolve(ArtifactAbstractLayer* layer, ArtifactIRenderer* renderer,
                const QRectF& bounds);
};

} // namespace Artifact
