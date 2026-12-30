#pragma once

#include <algorithm>
#include <cstddef>

struct CardPageRange {
    size_t startIndex = 0; // 0-based inclusive
    size_t endIndex = 0;   // 0-based exclusive

    constexpr size_t count() const noexcept {
        return endIndex > startIndex ? (endIndex - startIndex) : 0;
    }

    constexpr bool empty() const noexcept {
        return count() == 0;
    }
};

class CardViewPaginator {
public:
    static constexpr size_t kDefaultPageSize = 50;

    explicit constexpr CardViewPaginator(size_t pageSize = kDefaultPageSize) noexcept
        : m_pageSize(pageSize > 0 ? pageSize : 1) {}

    void Reset(size_t totalItems) noexcept {
        m_totalItems = totalItems;
        m_currentPage = 0;
    }

    void SetTotalItemsPreservePage(size_t totalItems) noexcept {
        m_totalItems = totalItems;
        const size_t pages = TotalPages();
        if (pages == 0) {
            m_currentPage = 0;
        } else if (m_currentPage >= pages) {
            m_currentPage = pages - 1;
        }
    }

    void Clear() noexcept {
        m_totalItems = 0;
        m_currentPage = 0;
    }

    constexpr size_t TotalItems() const noexcept { return m_totalItems; }
    constexpr size_t PageSize() const noexcept { return m_pageSize; }
    constexpr size_t CurrentPage() const noexcept { return m_currentPage; }

    constexpr size_t TotalPages() const noexcept {
        return m_totalItems == 0 ? 0 : ((m_totalItems - 1) / m_pageSize) + 1;
    }

    constexpr bool IsPaginated() const noexcept {
        return TotalPages() > 1;
    }

    constexpr bool CanGoPrev() const noexcept {
        return m_currentPage > 0 && TotalPages() > 0;
    }

    constexpr bool CanGoNext() const noexcept {
        const size_t pages = TotalPages();
        return pages > 0 && (m_currentPage + 1) < pages;
    }

    bool GoToPage(size_t page) noexcept {
        const size_t pages = TotalPages();
        if (pages == 0) {
            const bool changed = (m_currentPage != 0);
            m_currentPage = 0;
            return changed;
        }
        const size_t clamped = std::min(page, pages - 1);
        if (clamped == m_currentPage) {
            return false;
        }
        m_currentPage = clamped;
        return true;
    }

    bool FirstPage() noexcept {
        return GoToPage(0);
    }

    bool PrevPage() noexcept {
        if (!CanGoPrev()) {
            return false;
        }
        --m_currentPage;
        return true;
    }

    bool NextPage() noexcept {
        if (!CanGoNext()) {
            return false;
        }
        ++m_currentPage;
        return true;
    }

    bool LastPage() noexcept {
        const size_t pages = TotalPages();
        if (pages == 0) {
            return false;
        }
        return GoToPage(pages - 1);
    }

    CardPageRange CurrentRange() const noexcept {
        if (m_totalItems == 0) {
            return { 0, 0 };
        }
        const size_t start = std::min(m_currentPage * m_pageSize, m_totalItems);
        const size_t end = std::min(start + m_pageSize, m_totalItems);
        return { start, end };
    }

private:
    size_t m_pageSize = kDefaultPageSize;
    size_t m_totalItems = 0;
    size_t m_currentPage = 0;
};

class CardViewResizeGuard {
public:
    class ScopedReflow {
    public:
        explicit ScopedReflow(CardViewResizeGuard& guard) noexcept
            : m_guard(guard) {
            m_guard.m_isReflowing = true;
        }
        ~ScopedReflow() noexcept {
            m_guard.m_isReflowing = false;
        }
        ScopedReflow(const ScopedReflow&) = delete;
        ScopedReflow& operator=(const ScopedReflow&) = delete;

    private:
        CardViewResizeGuard& m_guard;
    };

    bool ShouldReflow(int panelWidth, int minValidWidth, bool hasCards) const noexcept {
        if (m_isReflowing) {
            return false;
        }
        if (!hasCards) {
            return false;
        }
        if (panelWidth <= minValidWidth) {
            return false;
        }
        if (panelWidth == m_lastLayoutWidth) {
            return false;
        }
        return true;
    }

    void RecordLayoutWidth(int panelWidth) noexcept {
        m_lastLayoutWidth = panelWidth;
    }

    void Reset() noexcept {
        m_lastLayoutWidth = -1;
    }

    int LastLayoutWidth() const noexcept {
        return m_lastLayoutWidth;
    }

    bool IsReflowing() const noexcept {
        return m_isReflowing;
    }

private:
    int m_lastLayoutWidth = -1;
    bool m_isReflowing = false;
};
