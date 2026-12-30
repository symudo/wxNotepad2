#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace CardViewHelpers {

// Control-character sentinels requested from SQLite FTS5 snippet(NOTES_FTS, 0, char(30), char(31), ...)
// so normal note text (including HTML/Markdown brackets) is never falsely highlighted.
inline constexpr char kFtsHighlightStart = '\x1E';
inline constexpr char kFtsHighlightEnd = '\x1F';

struct HighlightSegment {
    std::string text;
    bool highlighted = false;
};

inline std::vector<HighlightSegment> ParseHighlightedSnippet(std::string_view input) {
    std::vector<HighlightSegment> segments;
    if (input.empty()) {
        return segments;
    }

    auto appendSegment = [&segments](std::string_view piece, bool highlighted) {
        if (piece.empty()) {
            return;
        }
        if (!segments.empty() && segments.back().highlighted == highlighted) {
            segments.back().text.append(piece.data(), piece.size());
        } else {
            segments.push_back(HighlightSegment{ std::string(piece), highlighted });
        }
    };

    bool inHighlight = false;
    size_t runStart = 0;
    for (size_t i = 0; i < input.size(); ++i) {
        const char ch = input[i];
        if (ch == kFtsHighlightStart) {
            appendSegment(input.substr(runStart, i - runStart), inHighlight);
            inHighlight = true;
            runStart = i + 1;
        } else if (ch == kFtsHighlightEnd) {
            appendSegment(input.substr(runStart, i - runStart), inHighlight);
            inHighlight = false;
            runStart = i + 1;
        }
    }
    appendSegment(input.substr(runStart), inHighlight);
    return segments;
}

inline std::string StripHighlightMarkers(std::string_view input) {
    std::string result;
    result.reserve(input.size());
    for (char ch : input) {
        if (ch != kFtsHighlightStart && ch != kFtsHighlightEnd) {
            result.push_back(ch);
        }
    }
    return result;
}

inline bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca < 0x80 && cb < 0x80) {
            if (std::tolower(ca) != std::tolower(cb)) {
                return false;
            }
        } else if (ca != cb) {
            return false;
        }
    }
    return true;
}

struct SearchResultEntry {
    int pathId = 0;
    int noteId = -1;
    std::string title;
    std::string preview;
    std::string modifyTime;
    bool fromFts = false;
    bool exactTitleMatch = false;
    double bm25Score = 0.0; // SQLite FTS5 bm25(): more negative = more relevant
};

// Merges FTS5 body matches and title LIKE matches without duplicate pathId entries.
// Ordering:
//   Tier 0: exact title matches (ordered by bm25 if also matched FTS5, then pathId ASC)
//   Tier 1: FTS5 body matches ordered by bm25Score ASC, pathId ASC
//   Tier 2: remaining title-only substring matches ordered by pathId ASC
inline std::vector<SearchResultEntry> MergeAndRankSearchResults(
    const std::vector<SearchResultEntry>& ftsHits,
    const std::vector<SearchResultEntry>& titleHits,
    std::string_view trimmedQuery
) {
    std::vector<SearchResultEntry> merged;
    merged.reserve(ftsHits.size() + titleHits.size());
    std::unordered_map<int, size_t> pathIdToIndex;
    pathIdToIndex.reserve(ftsHits.size() + titleHits.size());

    for (const auto& hit : ftsHits) {
        if (pathIdToIndex.count(hit.pathId) > 0) {
            continue;
        }
        SearchResultEntry entry = hit;
        entry.fromFts = true;
        entry.exactTitleMatch = !trimmedQuery.empty() && EqualsIgnoreCaseAscii(entry.title, trimmedQuery);
        pathIdToIndex.emplace(entry.pathId, merged.size());
        merged.push_back(std::move(entry));
    }

    for (const auto& hit : titleHits) {
        auto it = pathIdToIndex.find(hit.pathId);
        if (it != pathIdToIndex.end()) {
            // Already matched in FTS5: keep the FTS5 highlighted snippet & bm25 score,
            // just ensure exactTitleMatch is flagged if applicable.
            if (!trimmedQuery.empty() && EqualsIgnoreCaseAscii(merged[it->second].title, trimmedQuery)) {
                merged[it->second].exactTitleMatch = true;
            }
            continue;
        }
        SearchResultEntry entry = hit;
        entry.fromFts = false;
        entry.exactTitleMatch = !trimmedQuery.empty() && EqualsIgnoreCaseAscii(entry.title, trimmedQuery);
        pathIdToIndex.emplace(entry.pathId, merged.size());
        merged.push_back(std::move(entry));
    }

    auto tierOf = [](const SearchResultEntry& e) -> int {
        if (e.exactTitleMatch) return 0;
        if (e.fromFts) return 1;
        return 2;
    };

    std::stable_sort(merged.begin(), merged.end(), [&](const SearchResultEntry& a, const SearchResultEntry& b) {
        const int ta = tierOf(a);
        const int tb = tierOf(b);
        if (ta != tb) {
            return ta < tb;
        }
        if (a.fromFts != b.fromFts) {
            return a.fromFts; // Within exact title tier, FTS-matched (with snippet) comes first
        }
        if (a.fromFts && a.bm25Score != b.bm25Score) {
            return a.bm25Score < b.bm25Score;
        }
        return a.pathId < b.pathId;
    });

    return merged;
}

enum class CardNavAction {
    Previous,
    Next,
    First,
    Last
};

inline int ComputeNextCardSelection(int currentIndex, int totalCount, CardNavAction action) {
    if (totalCount <= 0) {
        return -1;
    }
    switch (action) {
    case CardNavAction::First:
        return 0;
    case CardNavAction::Last:
        return totalCount - 1;
    case CardNavAction::Next:
        if (currentIndex < 0) {
            return 0;
        }
        return std::min(currentIndex + 1, totalCount - 1);
    case CardNavAction::Previous:
        if (currentIndex < 0) {
            return 0;
        }
        return std::max(currentIndex - 1, 0);
    }
    return std::clamp(currentIndex, 0, totalCount - 1);
}

inline bool ShouldRelayoutForWidth(int newWidth, int lastLayoutWidth) {
    return newWidth > 0 && newWidth != lastLayoutWidth;
}

inline std::vector<std::string> ExtractSearchJumpTokens(std::string_view query) {
    std::vector<std::string> tokens;
    size_t i = 0;
    while (i < query.size()) {
        while (i < query.size() && (query[i] == ' ' || query[i] == '\t' || query[i] == '\r' || query[i] == '\n')) {
            ++i;
        }
        const size_t start = i;
        while (i < query.size() && query[i] != ' ' && query[i] != '\t' && query[i] != '\r' && query[i] != '\n') {
            ++i;
        }
        if (i > start) {
            tokens.emplace_back(query.substr(start, i - start));
        }
    }
    return tokens;
}

} // namespace CardViewHelpers
