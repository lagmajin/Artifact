module;
#include <QDebug>
#include <QString>

module Artifact.Layer.Factory;

import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Type;
import Memory.SharedPtr;
import Artifact.Layer.SDF;
import Artifact.Layer.ParametricComposition;
import Artifact.Layer.Construction;
import Artifact.Layer.CompositionBackground;

namespace Artifact {

ArtifactAbstractLayerPtr createLayerFactorySimulationTypes(
    const ArtifactLayerInitParams& params) noexcept {
  ArtifactAbstractLayerPtr ptr;
  switch (params.layerType()) {
  case LayerType::SDF:
    ptr = ArtifactCore::makeShared<ArtifactSDFLayer>();
   break;
  case LayerType::ParametricComposition:
    ptr = ArtifactCore::makeShared<ArtifactParametricCompositionLayer>();
   break;
  case LayerType::Construction:
    ptr = ArtifactCore::makeShared<ArtifactConstructionLayer>();
   break;
  case LayerType::CompositionBackground:
    ptr = ArtifactCore::makeShared<ArtifactCompositionBackgroundLayer>();
   break;
  default:
    break;
  }
  return ptr;
}

} // namespace Artifact
