#include "NavigationHistory.h"

#include <cstdlib>
#include <iostream>
#include <unordered_set>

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

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_FALSE(x) ExpectFalse((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

void TestEmptyAndSingleEntry() {
    auto alwaysAlive = [](int) { return true; };

    NavigationHistory<int> history;
    EXPECT_TRUE(history.Empty());
    EXPECT_EQ(history.Size(), 0u);
    EXPECT_FALSE(history.Current().has_value());
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));
    EXPECT_FALSE(history.GoBack(alwaysAlive).has_value());
    EXPECT_FALSE(history.GoForward(alwaysAlive).has_value());

    history.Record(10);
    EXPECT_FALSE(history.Empty());
    EXPECT_EQ(history.Size(), 1u);
    EXPECT_EQ(history.Cursor(), 0u);
    EXPECT_TRUE(history.Current().has_value());
    EXPECT_EQ(*history.Current(), 10);
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));
    EXPECT_FALSE(history.GoBack(alwaysAlive).has_value());
    EXPECT_FALSE(history.GoForward(alwaysAlive).has_value());
}

void TestMultiStepBackAndForward() {
    auto alwaysAlive = [](int) { return true; };

    NavigationHistory<int> history;
    history.Record(1); // A
    history.Record(2); // B
    history.Record(3); // C
    history.Record(4); // D

    EXPECT_EQ(history.Size(), 4u);
    EXPECT_EQ(*history.Current(), 4);
    EXPECT_TRUE(history.CanGoBack(alwaysAlive));
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));

    // Step backward D -> C -> B -> A without ping-ponging
    auto step = history.GoBack(alwaysAlive);
    EXPECT_TRUE(step.has_value());
    EXPECT_EQ(*step, 3);
    EXPECT_TRUE(history.CanGoBack(alwaysAlive));
    EXPECT_TRUE(history.CanGoForward(alwaysAlive));

    step = history.GoBack(alwaysAlive);
    EXPECT_TRUE(step.has_value());
    EXPECT_EQ(*step, 2);

    step = history.GoBack(alwaysAlive);
    EXPECT_TRUE(step.has_value());
    EXPECT_EQ(*step, 1);
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));
    EXPECT_TRUE(history.CanGoForward(alwaysAlive));
    EXPECT_FALSE(history.GoBack(alwaysAlive).has_value());

    // Step forward A -> B -> C -> D
    step = history.GoForward(alwaysAlive);
    EXPECT_TRUE(step.has_value());
    EXPECT_EQ(*step, 2);

    step = history.GoForward(alwaysAlive);
    EXPECT_TRUE(step.has_value());
    EXPECT_EQ(*step, 3);

    step = history.GoForward(alwaysAlive);
    EXPECT_TRUE(step.has_value());
    EXPECT_EQ(*step, 4);
    EXPECT_TRUE(history.CanGoBack(alwaysAlive));
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));
    EXPECT_FALSE(history.GoForward(alwaysAlive).has_value());
}

void TestBranchTruncationOnNewVisit() {
    auto alwaysAlive = [](int) { return true; };

    NavigationHistory<int> history;
    history.Record(1);
    history.Record(2);
    history.Record(3);
    history.Record(4);

    // Go back twice to 2
    EXPECT_EQ(*history.GoBack(alwaysAlive), 3);
    EXPECT_EQ(*history.GoBack(alwaysAlive), 2);
    EXPECT_TRUE(history.CanGoForward(alwaysAlive));

    // Visit a new branch 5: forward entries (3, 4) must be truncated
    history.Record(5);
    EXPECT_EQ(history.Size(), 3u);
    EXPECT_EQ(*history.Current(), 5);
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));
    EXPECT_TRUE(history.CanGoBack(alwaysAlive));

    EXPECT_EQ(*history.GoBack(alwaysAlive), 2);
    EXPECT_EQ(*history.GoBack(alwaysAlive), 1);
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));
    EXPECT_EQ(*history.GoForward(alwaysAlive), 2);
    EXPECT_EQ(*history.GoForward(alwaysAlive), 5);
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));
}

void TestDuplicateSuppression() {
    auto alwaysAlive = [](int) { return true; };

    NavigationHistory<int> history;
    history.Record(1);
    history.Record(1);
    history.Record(1);
    EXPECT_EQ(history.Size(), 1u);
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));

    history.Record(2);
    history.Record(2);
    EXPECT_EQ(history.Size(), 2u);

    // Non-consecutive revisit is allowed (A -> B -> A)
    history.Record(1);
    EXPECT_EQ(history.Size(), 3u);
    EXPECT_EQ(*history.GoBack(alwaysAlive), 2);
    EXPECT_EQ(*history.GoBack(alwaysAlive), 1);
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));

    // Re-recording current item while in middle of history must NOT truncate forward branch
    history.Record(1);
    EXPECT_TRUE(history.CanGoForward(alwaysAlive));
    EXPECT_EQ(*history.GoForward(alwaysAlive), 2);
}

void TestMaxCapacityEviction() {
    auto alwaysAlive = [](int) { return true; };

    NavigationHistory<int> history(3);
    EXPECT_EQ(history.MaxEntries(), 3u);

    history.Record(1);
    history.Record(2);
    history.Record(3);
    history.Record(4); // evicts 1 -> [2, 3, 4]
    history.Record(5); // evicts 2 -> [3, 4, 5]

    EXPECT_EQ(history.Size(), 3u);
    EXPECT_EQ(history.Cursor(), 2u);
    EXPECT_EQ(*history.Current(), 5);

    EXPECT_EQ(*history.GoBack(alwaysAlive), 4);
    EXPECT_EQ(*history.GoBack(alwaysAlive), 3);
    EXPECT_FALSE(history.CanGoBack(alwaysAlive));
    EXPECT_EQ(*history.GoForward(alwaysAlive), 4);
    EXPECT_EQ(*history.GoForward(alwaysAlive), 5);

    // Capacity 0 clamps to 1
    NavigationHistory<int> tiny(0);
    EXPECT_EQ(tiny.MaxEntries(), 1u);
    tiny.Record(10);
    tiny.Record(20);
    EXPECT_EQ(tiny.Size(), 1u);
    EXPECT_EQ(*tiny.Current(), 20);
    EXPECT_FALSE(tiny.CanGoBack(alwaysAlive));
}

void TestDeadEntryPruningBackAndForward() {
    std::unordered_set<int> alive{ 1, 2, 3, 4, 5 };
    auto isAlive = [&alive](int id) { return alive.count(id) > 0; };

    NavigationHistory<int> history;
    history.Record(1);
    history.Record(2);
    history.Record(3);
    history.Record(4);
    history.Record(5);

    // Delete 3 and 4; stepping back from 5 should prune 4 & 3 and land on 2
    alive.erase(3);
    alive.erase(4);

    EXPECT_TRUE(history.CanGoBack(isAlive));
    auto prev = history.GoBack(isAlive);
    EXPECT_TRUE(prev.has_value());
    EXPECT_EQ(*prev, 2);
    EXPECT_EQ(history.Size(), 3u); // [1, 2, 5]

    // Now delete 5; CanGoForward must prune 5 and report false
    alive.erase(5);
    EXPECT_FALSE(history.CanGoForward(isAlive));
    EXPECT_FALSE(history.GoForward(isAlive).has_value());
    EXPECT_EQ(history.Size(), 2u); // [1, 2]

    // Delete 1; CanGoBack must prune 1 and report false
    alive.erase(1);
    EXPECT_FALSE(history.CanGoBack(isAlive));
    EXPECT_EQ(history.Size(), 1u); // [2]
}

void TestDeadEntryPruningCollapsesAdjacentDuplicates() {
    std::unordered_set<int> alive{ 1, 2, 3 };
    auto isAlive = [&alive](int id) { return alive.count(id) > 0; };

    // History: [3, 1, 2, 1] with cursor at 1 (index 3)
    NavigationHistory<int> history;
    history.Record(3);
    history.Record(1);
    history.Record(2);
    history.Record(1);

    // Delete 2 -> [3, 1, dead(2), 1]. Back from 1 should collapse duplicate 1 and jump straight to 3.
    alive.erase(2);
    EXPECT_TRUE(history.CanGoBack(isAlive));
    auto back = history.GoBack(isAlive);
    EXPECT_TRUE(back.has_value());
    EXPECT_EQ(*back, 3);
    EXPECT_FALSE(history.CanGoBack(isAlive));

    // Forward should go to 1
    auto fwd = history.GoForward(isAlive);
    EXPECT_TRUE(fwd.has_value());
    EXPECT_EQ(*fwd, 1);
    EXPECT_FALSE(history.CanGoForward(isAlive));

    // Single-pair collapse: [1, 2, 1] with 2 deleted -> CanGoBack must be false
    NavigationHistory<int> pairHistory;
    alive.insert(2);
    pairHistory.Record(1);
    pairHistory.Record(2);
    pairHistory.Record(1);
    alive.erase(2);
    EXPECT_FALSE(pairHistory.CanGoBack(isAlive));
    EXPECT_FALSE(pairHistory.GoBack(isAlive).has_value());
}

void TestDeadCursorEntryNavigation() {
    std::unordered_set<int> alive{ 1, 2, 3 };
    auto isAlive = [&alive](int id) { return alive.count(id) > 0; };

    NavigationHistory<int> history;
    history.Record(1);
    history.Record(2);
    history.Record(3);
    EXPECT_EQ(*history.GoBack(isAlive), 2);

    // Current entry (2) becomes dead while 1 (back) and 3 (forward) remain alive
    alive.erase(2);
    EXPECT_TRUE(history.CanGoBack(isAlive));
    EXPECT_TRUE(history.CanGoForward(isAlive));

    // Step forward: dead cursor 2 is removed, cursor lands on 3
    auto fwd = history.GoForward(isAlive);
    EXPECT_TRUE(fwd.has_value());
    EXPECT_EQ(*fwd, 3);
    EXPECT_EQ(history.Size(), 2u); // [1, 3]
    EXPECT_EQ(*history.GoBack(isAlive), 1);
}

void TestVetoedSelectionLeavesCursorUnchanged() {
    auto alwaysAlive = [](int) { return true; };

    NavigationHistory<int> history;
    history.Record(1);
    history.Record(2);
    history.Record(3);

    int currentSelection = 3;
    bool vetoSwitch = true;
    auto trySelect = [&](int target) {
        if (vetoSwitch) {
            return false;
        }
        currentSelection = target;
        return true;
    };

    // Vetoed back leaves cursor at 3
    EXPECT_FALSE(history.NavigateBack(alwaysAlive, trySelect));
    EXPECT_EQ(currentSelection, 3);
    EXPECT_EQ(*history.Current(), 3);
    EXPECT_FALSE(history.CanGoForward(alwaysAlive));

    // Allow switch: back moves to 2
    vetoSwitch = false;
    EXPECT_TRUE(history.NavigateBack(alwaysAlive, trySelect));
    EXPECT_EQ(currentSelection, 2);
    EXPECT_EQ(*history.Current(), 2);
    EXPECT_TRUE(history.CanGoForward(alwaysAlive));

    // Vetoed forward leaves cursor at 2
    vetoSwitch = true;
    EXPECT_FALSE(history.NavigateForward(alwaysAlive, trySelect));
    EXPECT_EQ(currentSelection, 2);
    EXPECT_EQ(*history.Current(), 2);

    // Allow forward: moves to 3
    vetoSwitch = false;
    EXPECT_TRUE(history.NavigateForward(alwaysAlive, trySelect));
    EXPECT_EQ(currentSelection, 3);
    EXPECT_EQ(*history.Current(), 3);
}

} // namespace

int main() {
    TestEmptyAndSingleEntry();
    TestMultiStepBackAndForward();
    TestBranchTruncationOnNewVisit();
    TestDuplicateSuppression();
    TestMaxCapacityEviction();
    TestDeadEntryPruningBackAndForward();
    TestDeadEntryPruningCollapsesAdjacentDuplicates();
    TestDeadCursorEntryNavigation();
    TestVetoedSelectionLeavesCursorUnchanged();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All navigation_history_tests passed!\n";
    return EXIT_SUCCESS;
}
