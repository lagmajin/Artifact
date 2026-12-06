module;
#include <QJsonObject>
export module Artifact.Layer.Factory;
import Memory.SharedPtr;






import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Result;

namespace Artifact {
ArtifactAbstractLayerPtr createLayerFactoryVisualTypes(
    const ArtifactLayerInitParams& params) noexcept;
ArtifactAbstractLayerPtr createLayerFactoryParticleTypes(
    const ArtifactLayerInitParams& params) noexcept;
ArtifactAbstractLayerPtr createLayerFactoryMediaTypes(
    const ArtifactLayerInitParams& params) noexcept;
ArtifactAbstractLayerPtr createLayerFactoryCompositionTypes(
    const ArtifactLayerInitParams& params) noexcept;
ArtifactAbstractLayerPtr createLayerFactorySimulationTypes(
    const ArtifactLayerInitParams& params) noexcept;
ArtifactAbstractLayerPtr createLayerFactoryAdvancedTypes(
    const ArtifactLayerInitParams& params) noexcept;
}

export namespace Artifact {
 
 
 class ArtifactLayerFactory {
 private:
  class Impl;
  Impl* impl_;
 public:
  ArtifactLayerFactory();
  ~ArtifactLayerFactory();
  ArtifactAbstractLayerPtr createNewLayer(const ArtifactLayerInitParams& params) noexcept;
  ArtifactLayerResult createLayer(const ArtifactLayerInitParams& params) noexcept;
  static ArtifactAbstractLayerPtr createFromJson(const QJsonObject& json) noexcept;
 };

 ArtifactCore::SharedPtr<ArtifactAbstractLayer> createArtifactLayerFromJson(const QJsonObject& json);



};
