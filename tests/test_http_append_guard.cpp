#include "HttpAppendGuard.h"

#include <cstdlib>
#include <iostream>

namespace {

int g_failures = 0;

void ExpectTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": expected true: " << expr << "\n";
        ++g_failures;
    }
}

void ExpectFalse(bool cond, const char* expr, int line) {
    if (cond) {
        std::cerr << "[FAIL] line " << line << ": expected false: " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)

HttpAppendGuard::AppendEligibilityState MakeValidState(int noteId = 42) {
    HttpAppendGuard::AppendEligibilityState state;
    state.isExiting = false;
    state.isBeingDeleted = false;
    state.hasEditor = true;
    state.isEditorPageActive = true;
    state.isEditorReadOnly = false;
    state.targetNoteId = noteId;
    state.activeNoteId = noteId;
    return state;
}

void TestScheduleAppendChecks() {
    // Null m_tree must fail fast even if a positive note ID were somehow provided.
    EXPECT_FALSE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/false, -1));
    EXPECT_FALSE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/false, 42));

    // Invalid target note IDs must fail fast even when m_tree is valid.
    EXPECT_FALSE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/true, -1));
    EXPECT_FALSE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/true, 0));
    EXPECT_FALSE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/true, -100));

    // Valid m_tree and positive target note ID allow scheduling CallAfter.
    EXPECT_TRUE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/true, 1));
    EXPECT_TRUE(HttpAppendGuard::CanScheduleAppend(/*hasTree=*/true, 42));
}

void TestInvalidTargetNoteId() {
    {
        auto state = MakeValidState(42);
        state.targetNoteId = -1;
        state.activeNoteId = -1;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
    {
        auto state = MakeValidState(42);
        state.targetNoteId = 0;
        state.activeNoteId = 0;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
    {
        auto state = MakeValidState(42);
        state.targetNoteId = -5;
        state.activeNoteId = -5;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
}

void TestMismatchedActiveNoteId() {
    // Intervening OnSelChanging reset m_currentNoteID to -1 before CallAfter ran.
    {
        auto state = MakeValidState(42);
        state.activeNoteId = -1;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }

    // User switched to another note before CallAfter ran.
    {
        auto state = MakeValidState(42);
        state.activeNoteId = 99;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
}

void TestEditorAndWindowGuards() {
    {
        auto state = MakeValidState(42);
        state.isExiting = true;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
    {
        auto state = MakeValidState(42);
        state.isBeingDeleted = true;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
    {
        auto state = MakeValidState(42);
        state.hasEditor = false;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
    {
        auto state = MakeValidState(42);
        state.isEditorPageActive = false;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
    {
        auto state = MakeValidState(42);
        state.isEditorReadOnly = true;
        EXPECT_FALSE(HttpAppendGuard::CanAppendToActiveNote(state));
    }
}

void TestValidMatch() {
    // Both newly-loaded and already-selected web collection notes satisfy activeNoteId == targetNoteId.
    EXPECT_TRUE(HttpAppendGuard::CanAppendToActiveNote(MakeValidState(1)));
    EXPECT_TRUE(HttpAppendGuard::CanAppendToActiveNote(MakeValidState(42)));
}

} // namespace

int main() {
    TestScheduleAppendChecks();
    TestInvalidTargetNoteId();
    TestMismatchedActiveNoteId();
    TestEditorAndWindowGuards();
    TestValidMatch();

    if (g_failures == 0) {
        std::cout << "All HttpAppendGuard tests passed!\n";
        return EXIT_SUCCESS;
    }
    std::cerr << g_failures << " test(s) failed.\n";
    return EXIT_FAILURE;
}
