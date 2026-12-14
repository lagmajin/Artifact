module;

#include <functional>
#include <QKeyEvent>

export module Artifact.Widgets.LayerEditor.ViewKeyInputController;

import Core.ArtifactFunction;
import Artifact.Render.IRenderer;
import Math.Vec;
import Tool;
import UI.ShortcutBindings;
import Artifact.Widgets.LayerEditor.ViewportChrome;

export namespace Artifact {

struct LayerEditorViewKeyInputState {
 // The key event being handled. Bindings are resolved through
 // ArtifactCore::ShortcutBindings, so this is the single source of truth for
 // which physical key triggers which action. A null event means "nothing
 // matches", which lets the caller drive the controller without an event.
 const QKeyEvent* event = nullptr;
 bool autoRepeat = false;
 bool hasTargetLayer = false;
 ArtifactCore::Coordinates::ScreenPhysicalPoint2 viewportCenter;
 ArtifactCore::Units::ScaleFactor* zoomLevel = nullptr;
};

struct LayerEditorViewKeyInputCallbacks {
 ArtifactCore::ArtifactFunction<void(int)> toggleLayerState;
 ArtifactCore::ArtifactFunction<void(LayerEditorSurfaceMode)> setSurfaceMode;
 ArtifactCore::ArtifactFunction<void(DisplayMode)> setDisplayMode;
 // Invoked for discrete view navigation (fit / reset / 100% / zoom keys /
 // arrow pan) so the widget can push one history entry per action. Wheel and
 // drag navigation deliberately do not call this: they are continuous.
 ArtifactCore::ArtifactFunction<void()> recordViewStateBeforeNavigation;
};

struct LayerEditorViewKeyInputResult {
 bool consumed = false;
 bool requestRender = false;
};

class LayerEditorViewKeyInputController {
public:
 LayerEditorViewKeyInputResult handle(
     const LayerEditorViewKeyInputState& state,
     const LayerEditorViewKeyInputCallbacks& callbacks,
     ArtifactIRenderer& renderer) const;
};

}
