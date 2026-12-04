module;

#include <functional>
#include <vector>

export module Artifact.Widgets.LayerEditor.EventSubscriptions;

import Event.Bus;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;

export namespace Artifact {

struct LayerEditorEventCallbacks {
 std::function<void(const LayerSelectionChangedEvent&)> layerSelectionChanged;
 std::function<void(const LayerChangedEvent&)> layerChanged;
 std::function<void(const FrameChangedEvent&)> frameChanged;
 std::function<void(const PlaybackStateChangedEvent&)> playbackStateChanged;
 std::function<void(const ProjectChangedEvent&)> projectChanged;
 std::function<void(const CurrentCompositionChangedEvent&)> currentCompositionChanged;
};

std::vector<ArtifactCore::EventBus::Subscription>
subscribeLayerEditorEvents(ArtifactCore::EventBus& eventBus,
                           LayerEditorEventCallbacks callbacks);

}
