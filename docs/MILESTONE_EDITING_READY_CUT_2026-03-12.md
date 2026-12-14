# Editing Ready Cut Milestone (M-RC-1)

**最終更新:** 2026-03-12

## Goal

Create a stable "editing-ready" baseline where a user can:

1. Create a project and composition
2. Import and organize assets
3. Build a simple cut in timeline
4. Preview playback reliably
5. Save and reopen with consistent state

This milestone is focused on perceived product completeness rather than adding many isolated features.

## Definition of Done

1. The following flow works end-to-end without crash:
   - new project -> import assets -> create/open composition -> add layers -> play/seek -> save -> reopen
2. Project View and Timeline selection/current-composition behavior stay consistent.
3. Import, rename, delete, and basic organization actions are available from Project View.
4. Save/Load preserves composition, layer, and project item structure with no major mismatch.
5. Manual regression checklist for this flow passes (P0 = 0, P1 <= 2).

## Workstreams

### RC-1 Project View / Asset Ingestion

1. External drag & drop import in Project View
2. Folder-drop recursive import for supported asset types
3. Missing/unused visibility consistency with Asset Browser

### RC-2 Composition / Timeline Bridge

1. Double-click/open from Project View to active composition/timeline
2. Current composition and selection synchronization
3. Basic layer operations stability (add/reorder/remove/rename)

### RC-3 Playback Reliability

1. Play/stop/seek behavior bound to current composition frame range/rate
2. No desync between timeline state and playback state

### RC-4 Save/Load Integrity

1. Persist/restore composition metadata (size, frame range, frame rate)
2. Persist/restore project tree and asset links
3. Clear missing-asset indication after reopen

### RC-5 Validation Gate

1. Manual regression checklist dedicated to Editing Ready Cut
2. Crash/diagnostic checkpoints on import/delete/reopen paths
3. Checklist: `Artifact/docs/RC5_EDITING_READY_REGRESSION_CHECKLIST_2026-03-12.md`
4. Save/Load cases: `Artifact/docs/SAVE_LOAD_PROJECT_TREE_VERIFICATION_2026-03-12.md`

## Initial Slice Completed on 2026-03-12

1. Project View drop import supports:
   - image/video/audio/font files
   - directory drop with recursive scan
2. Duplicate paths are removed before batch import.
3. Import handling logic is aligned between context menu import and direct drop paths.
4. Project View context menu supports "Move to Folder" for project items.
5. Reparent safety guards are enabled (no self/descendant move, root fixed).
6. Project View internal drag-and-drop supports moving items into folders.
7. RC-5 regression checklist document added.
8. Save/Load project tree verification case document added.
9. Project tree integrity validation added before serialization (`ArtifactProject::toJson` path).

## Next Slice

1. Execute checklist run and publish first result report (with P0/P1 counts).
2. Add targeted fixes for any P1 found in Save/Load or move/reparent paths.
3. Add lightweight automated smoke checks for project tree serialization stability.
