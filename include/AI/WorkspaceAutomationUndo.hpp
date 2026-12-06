#pragma once

#include <utility>

namespace Artifact {

template <typename UndoManagerType, typename Command, typename Predicate>
bool pushWorkspaceUndoCommandAndVerify(UndoManagerType* undo, Command command, Predicate&& predicate)
{
    if (!undo || !command || !command->canSerialize() ||
        command->estimatedMemoryBytes() > undo->budget().maxSingleEntryBytes) {
        return false;
    }
    const size_t undoCountBefore = undo->undoCount();
    if (!undo->push(std::move(command))) {
        return false;
    }
    const bool applied = predicate();
    if (!applied && undo->undoCount() == undoCountBefore + 1) {
        undo->undo();
    }
    return applied;
}

} // namespace Artifact
