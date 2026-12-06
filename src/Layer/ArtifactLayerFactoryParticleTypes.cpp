module;
#include <QDebug>
#include <QString>

module Artifact.Layer.Factory;

import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Type;
import Memory.SharedPtr;
import Artifact.Layer.Particle;
import Artifact.Layer.FormParticle;
import Artifact.Layer.Procedural3D;

namespace Artifact {

ArtifactAbstractLayerPtr createLayerFactoryParticleTypes(
    const ArtifactLayerInitParams& params) noexcept {
  ArtifactAbstractLayerPtr ptr;
  switch (params.layerType()) {
  case LayerType::Particle:
   ptr = createParticleLayer(QStringLiteral("fire"));
   break;
  case LayerType::Particle3D:
   ptr = createParticle3DLayer(QStringLiteral("fire"));
   break;
  case LayerType::FormParticle:
   ptr = createFormParticleLayer(QStringLiteral("dotGrid"));
   break;
  case LayerType::Procedural3D:
   ptr = createTerrainLayer();
   break;
  default:
    break;
  }
  return ptr;
}

} // namespace Artifact
