module;
#include <QDebug>
#include <QString>

module Artifact.Layer.Factory;

import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Type;
import Memory.SharedPtr;
import Artifact.Layers.Model3D;
import Artifact.Layer.SandSim2D;
import Artifact.Layer.MpmSand2D;
import Artifact.Layers.Noise;
import Artifact.Layer.EnvironmentMap;
import Artifact.Layer.EnvironmentMapInitParams;
import Artifact.Layer.Accumulator;
import ImageProcessing.ProceduralTexture;

namespace Artifact {

ArtifactAbstractLayerPtr createLayerFactoryAdvancedTypes(
    const ArtifactLayerInitParams& params) noexcept {
  ArtifactAbstractLayerPtr ptr;
  switch (params.layerType()) {
 case LayerType::Model3D: {
    auto modelLayer = ArtifactCore::makeShared<Artifact3DLayer>();
   if (auto* fixedParams =
           dynamic_cast<const ArtifactFixedGeometry3DLayerInitParams*>(&params)) {
    modelLayer->setFixedGeometry(fixedParams->geometry());
   } else if (auto* modelParams =
           dynamic_cast<const ArtifactModel3DLayerInitParams*>(&params)) {
    const QString path = modelParams->modelPath();
    if (!path.isEmpty()) {
     modelLayer->loadFromFile(path);
    }
   }
    ptr = modelLayer;
   break;
  }
  case LayerType::SandSim2D:
     ptr = ArtifactCore::makeShared<ArtifactSandSim2DLayer>();
    break;
  case LayerType::MpmSand2D:
     ptr = ArtifactCore::makeShared<ArtifactMpmSand2DLayer>();
    break;
  case LayerType::Noise:
     ptr = ArtifactCore::makeShared<ArtifactNoiseLayer>();
    if (auto* noiseParams = dynamic_cast<const ArtifactNoiseLayerInitParams*>(&params)) {
      auto* noiseLayer = static_cast<ArtifactNoiseLayer*>(ptr.get());
      noiseLayer->setSize(noiseParams->width(), noiseParams->height());
      auto settings = noiseParams->hasPreset()
          ? ArtifactCore::ProceduralTextureGenerator::makePreset(noiseParams->preset(), noiseParams->seed())
          : noiseLayer->settings();
      settings.primary.seed = noiseParams->seed();
      if (!noiseParams->hasPreset()) {
        settings.primary.kind = noiseParams->kind();
      }
      noiseLayer->setSettings(settings);
    }
    break;
  case LayerType::EnvironmentMap:
     ptr = ArtifactCore::makeShared<ArtifactEnvironmentMapLayer>();
    if (auto* envParams = dynamic_cast<const ArtifactEnvironmentMapLayerInitParams*>(&params)) {
      auto* envLayer = static_cast<ArtifactEnvironmentMapLayer*>(ptr.get());
      envLayer->setHdriPath(envParams->hdriPath());
    }
    break;
  case LayerType::Accumulator:
    ptr = ArtifactCore::makeShared<ArtifactAccumulatorLayer>();
    break;
  default:
    break;
  }
  return ptr;
}

} // namespace Artifact
