module;
#include <QDebug>
#include <QString>

module Artifact.Layer.Factory;

import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Type;
import Memory.SharedPtr;
import Artifact.Layer.SpatialAudio;
import Artifact.Layer.Audio;
import Artifact.Layer.Paint;
import Artifact.Layer.Video;

namespace Artifact {

ArtifactAbstractLayerPtr createLayerFactoryMediaTypes(
    const ArtifactLayerInitParams& params) noexcept {
  ArtifactAbstractLayerPtr ptr;
  switch (params.layerType()) {
  case LayerType::SpatialAudio: {
    auto audioLayer = ArtifactCore::makeShared<ArtifactSpatialAudioLayer>();
    if (auto* audioParams = dynamic_cast<const ArtifactAudioInitParams*>(&params)) {
      const QString path = audioParams->audioPath();
      if (!path.isEmpty() && !audioLayer->loadFromPath(path)) {
        qWarning() << "[ArtifactLayerFactory] Spatial audio requires a readable mono/stereo WAV:" << path;
        break;
      }
    }
    ptr = audioLayer;
    break;
  }
  case LayerType::Audio: {
    auto audioLayer = ArtifactCore::makeShared<ArtifactAudioLayer>();
   if (auto* audioParams = dynamic_cast<const ArtifactAudioInitParams*>(&params)) {
    const QString path = audioParams->audioPath();
    if (!path.isEmpty()) {
     audioLayer->loadFromPath(path);
    }
   }
    ptr = audioLayer;
   break;
  }
  case LayerType::Paint:
    ptr = ArtifactCore::makeShared<ArtifactPaintLayer>();
   break;
  case LayerType::Video:
    ptr = ArtifactCore::makeShared<ArtifactVideoLayer>();
   if (ptr) {
    if (auto* videoParams = dynamic_cast<const ArtifactVideoInitParams*>(&params)) {
     const QString path = videoParams->videoPath();
     if (!path.isEmpty()) {
      auto* videoLayer = static_cast<ArtifactVideoLayer*>(ptr.get());
      videoLayer->setSourceFile(path);
     }
    }
  }
   break;
  default:
    break;
  }
  return ptr;
}

} // namespace Artifact
