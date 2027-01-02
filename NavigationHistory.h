#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

// Bounded multi-step back/forward navigation history stack.
// Header-only and wxWidgets-free so it can be unit-tested directly.
template <typename T>
class NavigationHistory {
public:
    static constexpr size_t kDefaultMaxEntries = 100;
    static constexpr size_t kNoCursor = std::numeric_limits<size_t>::max();

    explicit NavigationHistory(size_t maxEntries = kDefaultMaxEntries)
        : m_maxEntries(std::max<size_t>(1, maxEntries)) {}

    void Clear() {
        m_entries.clear();
        m_cursor = kNoCursor;
        ++m_version;
    }

    bool Empty() const noexcept {
        return m_entries.empty();
    }

    size_t Size() const noexcept {
        return m_entries.size();
    }

    size_t Cursor() const noexcept {
        return m_cursor;
    }

    size_t MaxEntries() const noexcept {
        return m_maxEntries;
    }

    std::optional<T> Current() const {
        if (m_entries.empty() || m_cursor >= m_entries.size()) {
            return std::nullopt;
        }
        return m_entries[m_cursor];
    }

    // Records a newly visited entry:
    // - Ignores consecutive duplicates at the current cursor.
    // - Truncates any forward branch after the current cursor.
    // - Evicts the oldest entry when exceeding m_maxEntries.
    void Record(const T& entry) {
        if (!m_entries.empty() && m_cursor < m_entries.size()) {
            if (m_entries[m_cursor] == entry) {
                return;
            }
            if (m_cursor + 1 < m_entries.size()) {
                m_entries.erase(
                    m_entries.begin() + static_cast<std::ptrdiff_t>(m_cursor + 1),
                    m_entries.end());
            }
        }
        m_entries.push_back(entry);
        m_cursor = m_entries.size() - 1;

        if (m_entries.size() > m_maxEntries) {
            const size_t overflow = m_entries.size() - m_maxEntries;
            m_entries.erase(
                m_entries.begin(),
                m_entries.begin() + static_cast<std::ptrdiff_t>(overflow));
            m_cursor = (m_cursor >= overflow) ? (m_cursor - overflow) : 0;
        }
        ++m_version;
    }

    // Removes all entries matching pred, collapses any adjacent duplicates created
    // by removal, and keeps m_cursor valid. Returns the number of matching entries removed.
    template <typename Pred>
    size_t RemoveIf(Pred&& pred) {
        if (m_entries.empty()) {
            return 0;
        }
        std::vector<T> kept;
        kept.reserve(m_entries.size());
        size_t newCursor = kNoCursor;
        size_t removedCount = 0;

        for (size_t i = 0; i < m_entries.size(); ++i) {
            if (pred(m_entries[i])) {
                ++removedCount;
                continue;
            }
            const bool isOldCursor = (i == m_cursor);
            if (!kept.empty() && kept.back() == m_entries[i]) {
                if (isOldCursor) {
                    newCursor = kept.size() - 1;
                }
                continue;
            }
            if (isOldCursor) {
                newCursor = kept.size();
            } else if (newCursor == kNoCursor && m_cursor != kNoCursor && i > m_cursor) {
                newCursor = kept.empty() ? 0 : (kept.size() - 1);
            }
            kept.push_back(m_entries[i]);
        }

        if (removedCount == 0 && kept.size() == m_entries.size()) {
            return 0;
        }

        if (kept.empty()) {
            m_entries.clear();
            m_cursor = kNoCursor;
        } else {
            if (newCursor == kNoCursor || newCursor >= kept.size()) {
                newCursor = kept.size() - 1;
            }
            m_entries = std::move(kept);
            m_cursor = newCursor;
        }
        ++m_version;
        return removedCount;
    }

    size_t Remove(const T& entry) {
        return RemoveIf([&entry](const T& item) { return item == entry; });
    }

    template <typename IsAliveFn>
    bool CanGoBack(IsAliveFn&& isAlive) {
        return FindPreviousAlive(isAlive).has_value();
    }

    template <typename IsAliveFn>
    bool CanGoForward(IsAliveFn&& isAlive) {
        return FindNextAlive(isAlive).has_value();
    }

    template <typename IsAliveFn>
    std::optional<T> PeekBack(IsAliveFn&& isAlive) {
        const auto candidate = FindPreviousAlive(isAlive);
        if (!candidate.has_value()) {
            return std::nullopt;
        }
        return m_entries[candidate->index];
    }

    template <typename IsAliveFn>
    std::optional<T> PeekForward(IsAliveFn&& isAlive) {
        const auto candidate = FindNextAlive(isAlive);
        if (!candidate.has_value()) {
            return std::nullopt;
        }
        return m_entries[candidate->index];
    }

    template <typename IsAliveFn>
    std::optional<T> GoBack(IsAliveFn&& isAlive) {
        const auto candidate = FindPreviousAlive(isAlive);
        if (!candidate.has_value()) {
            return std::nullopt;
        }
        CommitBack(*candidate);
        return Current();
    }

    template <typename IsAliveFn>
    std::optional<T> GoForward(IsAliveFn&& isAlive) {
        const auto candidate = FindNextAlive(isAlive);
        if (!candidate.has_value()) {
            return std::nullopt;
        }
        CommitForward(*candidate);
        return Current();
    }

    // Attempts to navigate backward by invoking selectFn(target).
    // Only moves the cursor if selectFn returns true (e.g. not vetoed) and no
    // re-entrant mutation invalidated the pre-computed candidate during selectFn.
    template <typename IsAliveFn, typename SelectFn>
    bool NavigateBack(IsAliveFn&& isAlive, SelectFn&& selectFn) {
        const auto candidate = FindPreviousAlive(isAlive);
        if (!candidate.has_value()) {
            return false;
        }
        const T target = m_entries[candidate->index];
        const uint64_t versionBeforeSelect = m_version;
        if (!selectFn(target)) {
            return false;
        }
        if (m_version == versionBeforeSelect) {
            CommitBack(*candidate);
        }
        return true;
    }

    // Attempts to navigate forward by invoking selectFn(target).
    // Only moves the cursor if selectFn returns true (e.g. not vetoed) and no
    // re-entrant mutation invalidated the pre-computed candidate during selectFn.
    template <typename IsAliveFn, typename SelectFn>
    bool NavigateForward(IsAliveFn&& isAlive, SelectFn&& selectFn) {
        const auto candidate = FindNextAlive(isAlive);
        if (!candidate.has_value()) {
            return false;
        }
        const T target = m_entries[candidate->index];
        const uint64_t versionBeforeSelect = m_version;
        if (!selectFn(target)) {
            return false;
        }
        if (m_version == versionBeforeSelect) {
            CommitForward(*candidate);
        }
        return true;
    }

private:
    struct Candidate {
        size_t index = 0;
        bool cursorAlive = false;
    };

    template <typename IsAliveFn>
    std::optional<Candidate> FindPreviousAlive(IsAliveFn& isAlive) {
        if (m_entries.empty() || m_cursor >= m_entries.size() || m_cursor == 0) {
            return std::nullopt;
        }
        const bool cursorAlive = isAlive(m_entries[m_cursor]);
        while (m_cursor > 0) {
            const size_t idx = m_cursor - 1;
            if (!isAlive(m_entries[idx]) || (cursorAlive && m_entries[idx] == m_entries[m_cursor])) {
                m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(idx));
                --m_cursor;
                ++m_version;
                continue;
            }
            return Candidate{ idx, cursorAlive };
        }
        return std::nullopt;
    }

    template <typename IsAliveFn>
    std::optional<Candidate> FindNextAlive(IsAliveFn& isAlive) {
        if (m_entries.empty() || m_cursor >= m_entries.size() || m_cursor + 1 >= m_entries.size()) {
            return std::nullopt;
        }
        const bool cursorAlive = isAlive(m_entries[m_cursor]);
        while (m_cursor + 1 < m_entries.size()) {
            const size_t idx = m_cursor + 1;
            if (!isAlive(m_entries[idx]) || (cursorAlive && m_entries[idx] == m_entries[m_cursor])) {
                m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(idx));
                ++m_version;
                continue;
            }
            return Candidate{ idx, cursorAlive };
        }
        return std::nullopt;
    }

    void CommitBack(const Candidate& candidate) {
        if (m_entries.empty() || m_cursor >= m_entries.size() || candidate.index >= m_entries.size()) {
            return;
        }
        if (!candidate.cursorAlive) {
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(m_cursor));
        }
        if (candidate.index < m_entries.size()) {
            m_cursor = candidate.index;
        } else if (!m_entries.empty()) {
            m_cursor = m_entries.size() - 1;
        } else {
            m_cursor = kNoCursor;
        }
        ++m_version;
    }

    void CommitForward(const Candidate& candidate) {
        if (m_entries.empty() || m_cursor >= m_entries.size() || candidate.index >= m_entries.size()) {
            return;
        }
        if (!candidate.cursorAlive) {
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(m_cursor));
            // candidate.index was m_cursor + 1, which shifted down to m_cursor.
            if (m_cursor >= m_entries.size()) {
                m_cursor = m_entries.empty() ? kNoCursor : (m_entries.size() - 1);
            }
        } else {
            m_cursor = candidate.index;
        }
        ++m_version;
    }

    std::vector<T> m_entries;
    size_t m_cursor = kNoCursor;
    size_t m_maxEntries = kDefaultMaxEntries;
    uint64_t m_version = 0;
};
