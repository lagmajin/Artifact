module Artifact.Service.ActiveContext;
import Artifact.Composition.Abstract;
import Artifact.Layer.Abstract;
import Artifact.Layers.Selection.Manager;
import Artifact.Service.Project;

namespace Artifact
{
 void ArtifactActiveContextService::splitLayerAtCurrentTime() {
  auto l = ArtifactLayerSelectionManager::instance()->currentLayer();
  auto comp = activeComposition();
  if (l && comp) {
   if (auto* svc = ArtifactProjectService::instance()) {
    svc->splitLayerWithUndo(comp->id(), l->id());
   }
  }
 }

};
