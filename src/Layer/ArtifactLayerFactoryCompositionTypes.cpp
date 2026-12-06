module;
#include <QDebug>
#include <QString>

module Artifact.Layer.Factory;

import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Type;
import Memory.SharedPtr;
import Artifact.Layer.Composition;
import Artifact.Layer.Camera;
import Artifact.Layer.Light;
import Artifact.Layer.Group;
import Artifact.Layer.MaterialContainer;
import Artifact.Layer.Switch;
import Artifact.Layer.Clone;

namespace Artifact {

ArtifactAbstractLayerPtr createLayerFactoryCompositionTypes(
    const ArtifactLayerInitParams& params) noexcept {
  ArtifactAbstractLayerPtr ptr;
  switch (params.layerType()) {
  case LayerType::Precomp:
   ptr = ArtifactCore::makeShared<ArtifactCompositionLayer>();
   break;
  case LayerType::Camera:
   ptr = ArtifactCore::makeShared<ArtifactCameraLayer>();
   break;
  case LayerType::Light:
   ptr = ArtifactCore::makeShared<ArtifactLightLayer>();
   break;
  case LayerType::Group:
     ptr = ArtifactCore::makeShared<ArtifactGroupLayer>();
    break;
  case LayerType::MaterialContainer:
     ptr = ArtifactCore::makeShared<ArtifactMaterialContainerLayer>();
    break;
  case LayerType::Switch:
     ptr = ArtifactCore::makeShared<ArtifactSwitchLayer>();
    break;
   case LayerType::Clone:
     ptr = ArtifactCore::makeShared<ArtifactCloneLayer>();
    break;
  default:
    break;
  }
  return ptr;
}

} // namespace Artifact
