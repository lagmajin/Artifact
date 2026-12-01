module;
#include <QString>
export module Artifact.Project.Exporter;




import Artifact.Project;
import Utils.String.Like;
import Utils.String.UniString;


export namespace Artifact
{
 using namespace ArtifactCore;

 struct ArtifactProjectExporterResult
 {
  bool success = false;
  QString errorStage;
  QString errorMessage;
 };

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
