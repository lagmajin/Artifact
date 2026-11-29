module;

#include <vector>

module Artifact.Widgets.LayerEditor.ViewHistory;

namespace Artifact {

void LayerEditorViewHistory::trim(std::vector<LayerEditorViewState>& stack)
{
 if (stack.size() > kMaxEntries) {
  stack.erase(stack.begin(),
              stack.begin() + static_cast<std::ptrdiff_t>(
                                   stack.size() - kMaxEntries));
 }
}

void LayerEditorViewHistory::push(const LayerEditorViewState& state)
{
 undoStack_.push_back(state);
 trim(undoStack_);
 // A new navigation action invalidates the redo branch, same as the
 // composition viewport's pushViewHistory().
 redoStack_.clear();
}

bool LayerEditorViewHistory::canUndo() const noexcept { return !undoStack_.empty(); }

bool LayerEditorViewHistory::canRedo() const noexcept { return !redoStack_.empty(); }

bool LayerEditorViewHistory::undo(LayerEditorViewState& out)
{
 if (undoStack_.empty()) return false;
 out = undoStack_.back();
 undoStack_.pop_back();
 return true;
}

bool LayerEditorViewHistory::redo(LayerEditorViewState& out)
{
 if (redoStack_.empty()) return false;
 out = redoStack_.back();
 redoStack_.pop_back();
 return true;
}

void LayerEditorViewHistory::pushUndo(const LayerEditorViewState& state)
{
 undoStack_.push_back(state);
 trim(undoStack_);
}

void LayerEditorViewHistory::pushRedo(const LayerEditorViewState& state)
{
 redoStack_.push_back(state);
 trim(redoStack_);
}

void LayerEditorViewHistory::clear()
{
 undoStack_.clear();
 redoStack_.clear();
}

}
