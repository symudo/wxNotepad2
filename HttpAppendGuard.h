#pragma once

namespace HttpAppendGuard {

struct AppendEligibilityState {
    bool isExiting = false;
    bool isBeingDeleted = false;
    bool hasEditor = false;
    bool isEditorPageActive = false;
    bool isEditorReadOnly = false;
    int targetNoteId = -1;
    int activeNoteId = -1;
};

constexpr bool IsValidTargetNoteId(int noteId) noexcept {
    return noteId > 0;
}

constexpr bool CanScheduleAppend(bool hasTree, int targetNoteId) noexcept {
    return hasTree && IsValidTargetNoteId(targetNoteId);
}

constexpr bool CanAppendToActiveNote(const AppendEligibilityState& state) noexcept {
    return !state.isExiting &&
           !state.isBeingDeleted &&
           state.hasEditor &&
           state.isEditorPageActive &&
           !state.isEditorReadOnly &&
           IsValidTargetNoteId(state.targetNoteId) &&
           state.activeNoteId == state.targetNoteId;
}

} // namespace HttpAppendGuard
