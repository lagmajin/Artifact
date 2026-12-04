module;
#include <QString>
export module Artifact.Project.Exporter;




import Artifact.Project;
export import Artifact.Project.Result;
import Utils.String.Like;


export namespace Artifact
{
 using namespace ArtifactCore;


 class ArtifactProjectExporter {
 private:
  class Impl;
  Impl* impl_;
 public:
  ArtifactProjectExporter();
  ~ArtifactProjectExporter();
  void setProject(ArtifactProjectPtr& ptr);
  ArtifactProjectExporterResult exportProject();
  void exportProject2();
  template <StringLike T>
  void setOutputPath(const T& name);
  void setOutputPath(const QString& path);
  void setFormat();
  // ...
 };

 template <StringLike T>
 void ArtifactProjectExporter::setOutputPath(const T& name)
 {
  setOutputPath(toQString(name));
 }
};
