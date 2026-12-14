module;

#include <functional>
#include <vector>

export module Artifact.Widgets.LayerEditor.EventSubscriptions;

import Core.ArtifactFunction;
import Event.Bus;
import Artifact.Event.Layer.Selection.Types;
import Artifact.Event.Layer.Change.Types;
import Artifact.Event.Playback.Types;
import Artifact.Event.Project.State.Types;
import Artifact.Event.Project.Composition.Types;

export namespace Artifact {

struct LayerEditorEventCallbacks {
 ArtifactCore::ArtifactFunction<void(const LayerSelectionChangedEvent&)> layerSelectionChanged;
 ArtifactCore::ArtifactFunction<void(const LayerChangedEvent&)> layerChanged;
 ArtifactCore::ArtifactFunction<void(const FrameChangedEvent&)> frameChanged;
 ArtifactCore::ArtifactFunction<void(const PlaybackStateChangedEvent&)> playbackStateChanged;
 ArtifactCore::ArtifactFunction<void(const ProjectChangedEvent&)> projectChanged;
 ArtifactCore::ArtifactFunction<void(const CurrentCompositionChangedEvent&)> currentCompositionChanged;
};

std::vector<ArtifactCore::EventBus::Subscription>
subscribeLayerEditorEvents(ArtifactCore::EventBus& eventBus,
                           LayerEditorEventCallbacks callbacks);

}
