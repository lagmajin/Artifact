module;
#include <QVector3D>
#include <QJsonObject>
export module Composition3D;






import Artifact.Composition.Abstract;
import Artifact.Composition.InitParams;
import Utils.Id;

export namespace Artifact {

 enum eCompositionType {
  OriginalComposition,
  PreCompose,
 };

 //class ArtifactCompositionPrivate;

 class ArtifactComposition3D :public ArtifactAbstractComposition{
 private: 
  class Impl;
	Impl* impl_ = nullptr;
 	
  //std::unique_ptr<ArtifactCompositionPrivate> pImpl_;
 public:
  explicit ArtifactComposition3D(const CompositionID& id,
                                 const ArtifactCompositionInitParams& params);
  ~ArtifactComposition3D();

  ArtifactComposition3D(const ArtifactComposition3D&) = delete;
  ArtifactComposition3D& operator=(const ArtifactComposition3D&) = delete;

  QVector3D cameraPosition() const;
  void setCameraPosition(const QVector3D& position);
  QVector3D cameraTarget() const;
  void setCameraTarget(const QVector3D& target);
  QVector3D cameraUp() const;
  void setCameraUp(const QVector3D& up);
  float cameraFieldOfView() const;
  void setCameraFieldOfView(float degrees);

 };

}
