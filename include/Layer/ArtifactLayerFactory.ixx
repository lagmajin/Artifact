module;
#include <QJsonObject>
export module Artifact.Layer.Factory;
import Memory.SharedPtr;






import Artifact.Layer.Abstract;
import Artifact.Layer.InitParams;
import Artifact.Layer.Result;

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
