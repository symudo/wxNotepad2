#include "CardViewPagination.h"

#include <cassert>
#include <cstddef>
#include <iostream>
#include <stdexcept>

namespace {

void TestEmptyAndSmallCollections() {
    CardViewPaginator paginator;
    assert(paginator.PageSize() == CardViewPaginator::kDefaultPageSize);
    assert(paginator.TotalItems() == 0);
    assert(paginator.TotalPages() == 0);
    assert(paginator.CurrentPage() == 0);
    assert(!paginator.IsPaginated());
    assert(!paginator.CanGoPrev());
    assert(!paginator.CanGoNext());
    assert(paginator.CurrentRange().empty());
    assert(!paginator.NextPage());
    assert(!paginator.PrevPage());
    assert(!paginator.FirstPage());
    assert(!paginator.LastPage());

    // Single item
    paginator.Reset(1);
    assert(paginator.TotalPages() == 1);
    assert(!paginator.IsPaginated());
    assert(!paginator.CanGoPrev());
    assert(!paginator.CanGoNext());
    auto r = paginator.CurrentRange();
    assert(r.startIndex == 0 && r.endIndex == 1 && r.count() == 1);

    // Exact page boundary (50 items -> 1 page, no pagination bar)
    paginator.Reset(CardViewPaginator::kDefaultPageSize);
    assert(paginator.TotalPages() == 1);
    assert(!paginator.IsPaginated());
    r = paginator.CurrentRange();
    assert(r.startIndex == 0 && r.endIndex == 50 && r.count() == 50);

    // 51 items -> 2 pages
    paginator.Reset(CardViewPaginator::kDefaultPageSize + 1);
    assert(paginator.TotalPages() == 2);
    assert(paginator.IsPaginated());
    assert(!paginator.CanGoPrev());
    assert(paginator.CanGoNext());
    r = paginator.CurrentRange();
    assert(r.startIndex == 0 && r.endIndex == 50 && r.count() == 50);

    assert(paginator.NextPage());
    assert(paginator.CurrentPage() == 1);
    assert(paginator.CanGoPrev());
    assert(!paginator.CanGoNext());
    r = paginator.CurrentRange();
    assert(r.startIndex == 50 && r.endIndex == 51 && r.count() == 1);
    assert(!paginator.NextPage());
}

void TestLargeCollectionBoundsWin32Handles() {
    // 10,000 items would previously create 70,000 Win32 HWNDs (7x Windows' 10,000 handle limit).
    constexpr size_t kLargeItemCount = 10000;
    constexpr size_t kHandlesPerCard = 7;
    constexpr size_t kStaticPanelHandles = 14; // panel + empty text + 2x6 pagination bar controls
    constexpr size_t kWin32HandleLimit = 10000;

    CardViewPaginator paginator;
    paginator.Reset(kLargeItemCount);
    assert(paginator.TotalPages() == 200);
    assert(paginator.IsPaginated());

    size_t maxRenderedCards = 0;
    size_t totalItemsVisited = 0;
    size_t pageVisits = 0;

    do {
        const CardPageRange range = paginator.CurrentRange();
        assert(range.count() <= CardViewPaginator::kDefaultPageSize);
        if (range.count() > maxRenderedCards) {
            maxRenderedCards = range.count();
        }
        const size_t activeHandles = range.count() * kHandlesPerCard + kStaticPanelHandles;
        assert(activeHandles < 400);
        assert(activeHandles < kWin32HandleLimit);
        totalItemsVisited += range.count();
        ++pageVisits;
    } while (paginator.NextPage());

    assert(pageVisits == 200);
    assert(totalItemsVisited == kLargeItemCount);
    assert(maxRenderedCards == CardViewPaginator::kDefaultPageSize);

    // Jump to first, last, and out-of-range pages
    assert(paginator.FirstPage());
    assert(paginator.CurrentPage() == 0);
    assert(!paginator.FirstPage());

    assert(paginator.LastPage());
    assert(paginator.CurrentPage() == 199);
    assert(!paginator.LastPage());

    assert(paginator.GoToPage(42));
    assert(paginator.CurrentPage() == 42);
    assert(!paginator.GoToPage(42));
    assert(paginator.GoToPage(99999)); // Clamps to last page
    assert(paginator.CurrentPage() == 199);

    assert(paginator.PrevPage());
    assert(paginator.CurrentPage() == 198);
}

void TestPreservePageAndClear() {
    CardViewPaginator paginator(25);
    paginator.Reset(100); // 4 pages
    assert(paginator.GoToPage(2));
    assert(paginator.CurrentPage() == 2);

    // Reloading with same or larger count preserves page 2
    paginator.SetTotalItemsPreservePage(120);
    assert(paginator.CurrentPage() == 2);

    // Shrinking clamps page to last valid page
    paginator.SetTotalItemsPreservePage(30); // 2 pages (0, 1)
    assert(paginator.CurrentPage() == 1);
    auto r = paginator.CurrentRange();
    assert(r.startIndex == 25 && r.endIndex == 30 && r.count() == 5);

    // Clearing resets to empty
    paginator.Clear();
    assert(paginator.TotalItems() == 0);
    assert(paginator.TotalPages() == 0);
    assert(paginator.CurrentPage() == 0);
    assert(paginator.CurrentRange().empty());

    // Zero page size clamps safely to 1
    CardViewPaginator safeMin(0);
    assert(safeMin.PageSize() == 1);
    safeMin.Reset(3);
    assert(safeMin.TotalPages() == 3);
}

void TestResizeGuardBehavior() {
    CardViewResizeGuard guard;
    constexpr int kMinValidWidth = 20;

    // Empty card list should never reflow
    assert(!guard.ShouldReflow(800, kMinValidWidth, false));

    // Invalid / minimized width should never reflow
    assert(!guard.ShouldReflow(0, kMinValidWidth, true));
    assert(!guard.ShouldReflow(20, kMinValidWidth, true));
    assert(!guard.ShouldReflow(-5, kMinValidWidth, true));

    // First valid width triggers reflow
    assert(guard.ShouldReflow(800, kMinValidWidth, true));
    guard.RecordLayoutWidth(800);
    assert(guard.LastLayoutWidth() == 800);

    // Height-only resize (same width 800) must skip reflow
    assert(!guard.ShouldReflow(800, kMinValidWidth, true));

    // Width change triggers reflow
    assert(guard.ShouldReflow(783, kMinValidWidth, true));
    {
        CardViewResizeGuard::ScopedReflow reflow(guard);
        assert(guard.IsReflowing());
        // Nested resize event during FitInside()/Layout() must be blocked
        assert(!guard.ShouldReflow(760, kMinValidWidth, true));
        guard.RecordLayoutWidth(783);
    }
    assert(!guard.IsReflowing());
    assert(!guard.ShouldReflow(783, kMinValidWidth, true));
    assert(guard.ShouldReflow(760, kMinValidWidth, true));

    // RAII ScopedReflow restores state even on exception
    try {
        CardViewResizeGuard::ScopedReflow reflow(guard);
        assert(guard.IsReflowing());
        throw std::runtime_error("simulated layout exception");
    } catch (const std::runtime_error&) {
    }
    assert(!guard.IsReflowing());

    // Reset clears cached width so same width reflows after reloading cards
    guard.Reset();
    assert(guard.LastLayoutWidth() == -1);
    assert(guard.ShouldReflow(783, kMinValidWidth, true));
}

} // namespace

int main() {
    TestEmptyAndSmallCollections();
    TestLargeCollectionBoundsWin32Handles();
    TestPreservePageAndClear();
    TestResizeGuardBehavior();
    std::cout << "All card_view_pagination_tests passed!\n";
    return 0;
}
