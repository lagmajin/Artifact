module;
#include <QStringList>

module Artifact.Widgets.Render.QueueManager;

import Artifact.Layer.Abstract;
import Artifact.Layers.Selection.Manager;
import Utils.Id;

namespace Artifact::RenderQueueManagerSupport {

QStringList selectedLayerIdsInOrder() {
  QStringList result;
  auto* selectionManager = ArtifactLayerSelectionManager::instance();
  if (!selectionManager) return result;

  const auto selectedLayers = selectionManager->selectedLayersInOrder();
  result.reserve(selectedLayers.size());
  for (const auto& layer : selectedLayers) {
    if (layer) result.append(layer->id().toString());
  }
  return result;
}

} // namespace Artifact::RenderQueueManagerSupport
