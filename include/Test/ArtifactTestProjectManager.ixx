module;

export module Artifact.Test.ProjectManager;
import Memory.SharedPtr;






export namespace Artifact
{
 class ArtifactTestProjectManager;
	
 typedef ArtifactCore::SharedPtr<ArtifactTestProjectManager> ArtifactTestProjectManagerPtr;
	
 class ArtifactTestProjectManager
 {
 private:
  class Impl;
  Impl* impl_;
  ArtifactTestProjectManager& operator=(const ArtifactTestProjectManager&) = delete;
 	
 public:
  ArtifactTestProjectManager();
  ~ArtifactTestProjectManager();
 };





}
