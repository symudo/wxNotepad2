#pragma once

#include <algorithm>
#include <cstddef>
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
        return m_entries[m_cursor];
    }

    template <typename IsAliveFn>
    std::optional<T> GoForward(IsAliveFn&& isAlive) {
        const auto candidate = FindNextAlive(isAlive);
        if (!candidate.has_value()) {
            return std::nullopt;
        }
        CommitForward(*candidate);
        return m_entries[m_cursor];
    }

    // Attempts to navigate backward by invoking selectFn(target).
    // Only moves the cursor if selectFn returns true (e.g. not vetoed).
    template <typename IsAliveFn, typename SelectFn>
    bool NavigateBack(IsAliveFn&& isAlive, SelectFn&& selectFn) {
        const auto candidate = FindPreviousAlive(isAlive);
        if (!candidate.has_value()) {
            return false;
        }
        const T target = m_entries[candidate->index];
        if (!selectFn(target)) {
            return false;
        }
        CommitBack(*candidate);
        return true;
    }

    // Attempts to navigate forward by invoking selectFn(target).
    // Only moves the cursor if selectFn returns true (e.g. not vetoed).
    template <typename IsAliveFn, typename SelectFn>
    bool NavigateForward(IsAliveFn&& isAlive, SelectFn&& selectFn) {
        const auto candidate = FindNextAlive(isAlive);
        if (!candidate.has_value()) {
            return false;
        }
        const T target = m_entries[candidate->index];
        if (!selectFn(target)) {
            return false;
        }
        CommitForward(*candidate);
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
                continue;
            }
            return Candidate{ idx, cursorAlive };
        }
        return std::nullopt;
    }

    void CommitBack(const Candidate& candidate) {
        if (!candidate.cursorAlive) {
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(m_cursor));
        }
        m_cursor = candidate.index;
    }

    void CommitForward(const Candidate& candidate) {
        if (!candidate.cursorAlive) {
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(m_cursor));
            // candidate.index was m_cursor + 1, which shifted down to m_cursor.
        } else {
            m_cursor = candidate.index;
        }
    }

    std::vector<T> m_entries;
    size_t m_cursor = kNoCursor;
    size_t m_maxEntries = kDefaultMaxEntries;
};
