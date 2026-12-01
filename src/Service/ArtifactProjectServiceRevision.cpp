module Artifact.Service.Project;
import Artifact.Project.RevisionService;

namespace Artifact {

void noteProjectRevisionChanged() {
  ArtifactRevisionService::instance()->noteProjectChanged();
}

} // namespace Artifact
