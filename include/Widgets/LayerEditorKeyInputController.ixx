module;

#include <functional>
#include <vector>
#include <QKeyEvent>

export module Artifact.Widgets.LayerEditor.KeyInputController;

import Artifact.Layer.Abstract;
import Artifact.Widgets.LayerEditor.ModalTransformController;
import Artifact.Widgets.LayerEditor.ShapeEditSession;
import Artifact.Widgets.LayerEditor.ShapeInputController;
import UI.ShortcutBindings;

export namespace Artifact {

enum class LayerEditorKeyCursor {
 Unchanged,
 Unset,
 Move,
 Cross,
 HorizontalResize
};

struct LayerEditorKeyInputState {
 int key = 0;
 // Needed for bindings that are resolved through ShortcutBindings rather than
 // by comparing `key`. Keys that remain on `key` are text/number input and the
 // modal axis/confirm/cancel grammar, which the shortcut system must not own.
 const QKeyEvent* event = nullptr;
 bool maskEditing = false;
 bool shapeEditing = false;
 bool rendererAvailable = false;
 bool* proportionalEditingEnabled = nullptr;
 float* proportionalEditRadius = nullptr;
 ArtifactAbstractLayerPtr layer;
 std::vector<int>* selectedPolygonIndices = nullptr;
 std::vector<int>* selectedPathIndices = nullptr;
};

struct LayerEditorKeyInputCallbacks {
 std::function<bool(LayerEditorModalTransformMode)> beginModalTransform;
 std::function<void()> commitModalTransform;
 std::function<void()> cancelModalTransform;
 std::function<bool()> deleteMaskVertex;
 std::function<bool()> deleteShapeGeometry;
};

struct LayerEditorKeyInputResult {
 bool consumed = false;
 bool requestRender = false;
 LayerEditorKeyCursor cursor = LayerEditorKeyCursor::Unchanged;
};

class LayerEditorKeyInputController {
public:
 LayerEditorKeyInputResult handle(
     const LayerEditorKeyInputState& state,
     LayerEditorKeyInputCallbacks callbacks,
     LayerEditorModalTransformController& modalTransform,
     LayerEditorShapeInputController& shapeInput,
     LayerEditorShapeEditSession& shapeEditSession) const;
};

}
