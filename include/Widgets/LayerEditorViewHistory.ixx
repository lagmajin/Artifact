module;

#include <vector>

export module Artifact.Widgets.LayerEditor.ViewHistory;

export namespace Artifact {

/// View-only pan/zoom state. Deliberately small and value-typed so the stack
/// can live in the widget Impl without a PImpl or heap churn.
struct LayerEditorViewState {
 float panX = 0.0f;
 float panY = 0.0f;
 float zoom = 1.0f;
 float rotation = 0.0f;
};

/// Bounded undo/redo stack for viewport navigation (pan / zoom / fit / reset).
/// Mirrors the composition viewport's hidden view history: it is separate from
/// the document UndoManager because navigation must never mark the project
/// dirty, and it is capped so long interactive sessions cannot grow it.
class LayerEditorViewHistory {
public:
 void push(const LayerEditorViewState& state);
 bool canUndo() const noexcept;
 bool canRedo() const noexcept;
 /// Pops the undo stack into `out` and returns true. The caller is responsible
 /// for pushing the CURRENT state onto the redo stack via pushRedo().
 bool undo(LayerEditorViewState& out);
 /// Pops the redo stack into `out` and returns true. The caller is responsible
 /// for pushing the CURRENT state onto the undo stack via pushUndo().
 bool redo(LayerEditorViewState& out);
 void pushUndo(const LayerEditorViewState& state);
 void pushRedo(const LayerEditorViewState& state);
 void clear();

 static constexpr std::size_t kMaxEntries = 32;

private:
 void trim(std::vector<LayerEditorViewState>& stack);
 std::vector<LayerEditorViewState> undoStack_;
 std::vector<LayerEditorViewState> redoStack_;
};

}
