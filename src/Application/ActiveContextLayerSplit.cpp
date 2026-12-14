module Artifact.Service.ActiveContext;
import Artifact.Composition.Abstract;
import Artifact.Service.Project;

namespace Artifact
{
 void ArtifactActiveContextService::splitLayerAtCurrentTime() {
  auto comp = activeComposition();
  if (comp) {
   if (auto* svc = ArtifactProjectService::instance()) {
    svc->splitSelectedLayersWithUndo(comp->id());
   }
  }
 }

};
