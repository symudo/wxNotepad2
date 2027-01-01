#pragma once

namespace TreeSaveGate {

// Returns true iff the tree item represents an editable note (in Folder or WebCollection)
// backed by a valid NOTES row ID.
inline constexpr bool IsEditableNote(
    int itemType,
    int noteId,
    int folderItemId,
    int webCollectionItemId
) noexcept {
    return (itemType == folderItemId || itemType == webCollectionItemId) && noteId != -1;
}

// Centralized save gate for tree mutations (reordering, selection switching, drag/drop moves,
// trash moves, and read-only locking).
// - Non-editable items (folders, trash, tags, roots, etc.) pass through without saving.
// - Editable notes invoke saveFn(noteId); on failure, onAbortFn() is invoked and false is returned
//   so the caller aborts or vetoes the tree mutation without stripping the dirty marker.
template <typename SaveFn, typename OnAbortFn>
inline bool EnsureSavedBeforeMutation(
    int itemType,
    int noteId,
    int folderItemId,
    int webCollectionItemId,
    SaveFn&& saveFn,
    OnAbortFn&& onAbortFn
) {
    if (!IsEditableNote(itemType, noteId, folderItemId, webCollectionItemId)) {
        return true;
    }
    if (saveFn(noteId)) {
        return true;
    }
    onAbortFn();
    return false;
}

} // namespace TreeSaveGate
