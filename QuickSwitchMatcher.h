#pragma once
#ifndef _QUICKSWITCHMATCHER_H_
#define _QUICKSWITCHMATCHER_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct QuickSwitchCandidate {
    int pathId = 0;
    std::string title;
    std::string breadcrumb;
    int recentRank = -1; // >= 0: recent access rank (0 = most recent), < 0: not in recent list
};

struct QuickSwitchMatch {
    size_t index = 0;
    int score = 0;
};

namespace QuickSwitchMatcher {

inline char32_t FoldCodePoint(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') {
        return cp + (U'a' - U'A');
    }
    // Fullwidth ASCII A-Z -> ASCII a-z
    if (cp >= 0xFF21 && cp <= 0xFF3A) {
        return (cp - 0xFF21) + U'a';
    }
    // Fullwidth ASCII a-z -> ASCII a-z
    if (cp >= 0xFF41 && cp <= 0xFF5A) {
        return (cp - 0xFF41) + U'a';
    }
    // Latin-1 Supplement uppercase
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
        return cp + 0x20;
    }
    // Greek uppercase
    if (cp >= 0x0391 && cp <= 0x03A9 && cp != 0x03A2) {
        return cp + 0x20;
    }
    // Cyrillic uppercase
    if (cp >= 0x0410 && cp <= 0x042F) {
        return cp + 0x20;
    }
    return cp;
}

inline std::u32string DecodeUtf8AndFold(std::string_view utf8, std::u32string* rawOut = nullptr) {
    std::u32string folded;
    folded.reserve(utf8.size());
    if (rawOut) {
        rawOut->clear();
        rawOut->reserve(utf8.size());
    }

    size_t i = 0;
    const size_t n = utf8.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        char32_t cp = 0;
        if (c < 0x80) {
            cp = c;
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            cp = ((c & 0x0F) << 12)
                | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 6)
                | (static_cast<unsigned char>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            cp = ((c & 0x07) << 18)
                | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 12)
                | ((static_cast<unsigned char>(utf8[i + 2]) & 0x3F) << 6)
                | (static_cast<unsigned char>(utf8[i + 3]) & 0x3F);
            i += 4;
        } else {
            cp = c;
            ++i;
        }
        if (rawOut) {
            rawOut->push_back(cp);
        }
        folded.push_back(FoldCodePoint(cp));
    }
    return folded;
}

inline bool IsSpaceCodePoint(char32_t cp) {
    return cp == U' ' || cp == U'\t' || cp == U'\r' || cp == U'\n' || cp == 0x3000;
}

inline std::u32string TrimCodePoints(const std::u32string& s) {
    size_t start = 0;
    while (start < s.size() && IsSpaceCodePoint(s[start])) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && IsSpaceCodePoint(s[end - 1])) {
        --end;
    }
    return s.substr(start, end - start);
}

inline bool IsSeparatorCodePoint(char32_t cp) {
    return IsSpaceCodePoint(cp) || cp == U'/' || cp == U'\\' || cp == U'-' || cp == U'_'
        || cp == U'.' || cp == U':' || cp == U'(' || cp == U'[' || cp == U'{';
}

inline bool IsWordBoundary(const std::u32string& raw, size_t pos) {
    if (pos == 0) {
        return true;
    }
    char32_t prev = raw[pos - 1];
    char32_t cur = raw[pos];
    if (IsSeparatorCodePoint(prev)) {
        return true;
    }
    // camelCase boundary: lowercase followed by uppercase
    if (prev >= U'a' && prev <= U'z' && cur >= U'A' && cur <= U'Z') {
        return true;
    }
    return false;
}

// Scores a single field (query and field already case-folded; rawField preserves case for camelCase boundary detection).
// Returns std::nullopt if query does not match field.
inline std::optional<int> ScoreField(
    const std::u32string& query,
    const std::u32string& field,
    const std::u32string& rawField) {
    if (query.empty()) {
        return 0;
    }
    if (field.empty() || query.size() > field.size()) {
        return std::nullopt;
    }

    // 1. Exact match
    if (query == field) {
        return 1000;
    }

    // 2. Prefix match
    if (field.compare(0, query.size(), query) == 0) {
        int lengthPenalty = static_cast<int>(std::min<size_t>(field.size() - query.size(), 200));
        return 800 - lengthPenalty;
    }

    // 3. Substring match (prefer word-boundary occurrence if multiple exist)
    size_t bestSubPos = std::u32string::npos;
    bool bestSubBoundary = false;
    size_t searchPos = 0;
    while (true) {
        size_t pos = field.find(query, searchPos);
        if (pos == std::u32string::npos) {
            break;
        }
        bool boundary = IsWordBoundary(rawField, pos);
        if (bestSubPos == std::u32string::npos || (boundary && !bestSubBoundary)) {
            bestSubPos = pos;
            bestSubBoundary = boundary;
            if (bestSubBoundary) {
                break;
            }
        }
        searchPos = pos + 1;
    }
    if (bestSubPos != std::u32string::npos) {
        int score = bestSubBoundary ? 620 : 500;
        score -= static_cast<int>(std::min<size_t>(bestSubPos, 150));
        score -= static_cast<int>(std::min<size_t>(field.size() - query.size(), 100)) / 4;
        return score;
    }

    // 4. Subsequence match (try up to 16 starting positions of query[0] for best alignment)
    int bestSeqScore = -1;
    bool matched = false;
    size_t startsTried = 0;
    size_t startSearch = 0;

    while (startsTried < 16) {
        size_t firstPos = field.find(query[0], startSearch);
        if (firstPos == std::u32string::npos) {
            break;
        }
        ++startsTried;
        startSearch = firstPos + 1;

        size_t qi = 1;
        size_t prevPos = firstPos;
        int score = 120;
        if (firstPos == 0) {
            score += 40;
        } else if (IsWordBoundary(rawField, firstPos)) {
            score += 30;
        }
        score -= static_cast<int>(std::min<size_t>(firstPos, 60));

        int consecutive = 0;
        for (size_t fi = firstPos + 1; fi < field.size() && qi < query.size(); ++fi) {
            if (field[fi] == query[qi]) {
                score += 12;
                if (fi == prevPos + 1) {
                    ++consecutive;
                    score += 16 + std::min(consecutive * 4, 24);
                } else {
                    consecutive = 0;
                    size_t gap = fi - prevPos - 1;
                    score -= static_cast<int>(std::min<size_t>(gap, 12));
                }
                if (IsWordBoundary(rawField, fi)) {
                    score += 24;
                }
                prevPos = fi;
                ++qi;
            }
        }

        if (qi == query.size()) {
            // Reward tighter overall match span
            size_t span = prevPos - firstPos + 1;
            score -= static_cast<int>(std::min<size_t>(span - query.size(), 80)) / 2;
            if (!matched || score > bestSeqScore) {
                bestSeqScore = score;
                matched = true;
            }
        }
    }

    if (!matched) {
        return std::nullopt;
    }
    return std::max(1, bestSeqScore);
}

inline std::optional<int> ScoreQuickSwitchCandidate(
    const std::u32string& trimmedFoldedQuery,
    const QuickSwitchCandidate& candidate) {
    if (trimmedFoldedQuery.empty()) {
        return 0;
    }

    std::u32string rawTitle;
    std::u32string foldedTitle = DecodeUtf8AndFold(candidate.title, &rawTitle);
    std::u32string rawBreadcrumb;
    std::u32string foldedBreadcrumb = DecodeUtf8AndFold(candidate.breadcrumb, &rawBreadcrumb);

    std::optional<int> titleScore = ScoreField(trimmedFoldedQuery, foldedTitle, rawTitle);
    std::optional<int> breadcrumbScore = ScoreField(trimmedFoldedQuery, foldedBreadcrumb, rawBreadcrumb);

    if (titleScore.has_value()) {
        // Title matches always outrank path-only matches
        int total = 2000 + *titleScore;
        if (breadcrumbScore.has_value()) {
            total += 40;
        }
        return total;
    }

    if (breadcrumbScore.has_value()) {
        return 500 + *breadcrumbScore;
    }

    // Fallback: combined "breadcrumb/title" so queries spanning folder + note title still match
    if (!foldedBreadcrumb.empty() && !foldedTitle.empty()) {
        std::u32string combined = foldedBreadcrumb + U"/" + foldedTitle;
        std::u32string rawCombined = rawBreadcrumb + U"/" + rawTitle;
        std::optional<int> combinedScore = ScoreField(trimmedFoldedQuery, combined, rawCombined);
        if (combinedScore.has_value()) {
            return *combinedScore;
        }
    }

    return std::nullopt;
}

inline std::vector<QuickSwitchMatch> FilterQuickSwitchCandidates(
    const std::vector<QuickSwitchCandidate>& candidates,
    std::string_view queryUtf8) {
    std::u32string query = TrimCodePoints(DecodeUtf8AndFold(queryUtf8));
    std::vector<QuickSwitchMatch> results;
    results.reserve(candidates.size());

    if (query.empty()) {
        for (size_t i = 0; i < candidates.size(); ++i) {
            results.push_back(QuickSwitchMatch{ i, 0 });
        }
        std::vector<std::u32string> foldedTitles(candidates.size());
        std::vector<std::u32string> foldedBreadcrumbs(candidates.size());
        for (size_t i = 0; i < candidates.size(); ++i) {
            foldedTitles[i] = DecodeUtf8AndFold(candidates[i].title);
            foldedBreadcrumbs[i] = DecodeUtf8AndFold(candidates[i].breadcrumb);
        }
        std::sort(results.begin(), results.end(), [&](const QuickSwitchMatch& a, const QuickSwitchMatch& b) {
            const auto& ca = candidates[a.index];
            const auto& cb = candidates[b.index];
            bool aRecent = ca.recentRank >= 0;
            bool bRecent = cb.recentRank >= 0;
            if (aRecent != bRecent) {
                return aRecent;
            }
            if (aRecent && ca.recentRank != cb.recentRank) {
                return ca.recentRank < cb.recentRank;
            }
            if (foldedTitles[a.index] != foldedTitles[b.index]) {
                return foldedTitles[a.index] < foldedTitles[b.index];
            }
            if (foldedBreadcrumbs[a.index] != foldedBreadcrumbs[b.index]) {
                return foldedBreadcrumbs[a.index] < foldedBreadcrumbs[b.index];
            }
            return ca.pathId < cb.pathId;
        });
        return results;
    }

    std::vector<std::u32string> foldedTitles(candidates.size());
    for (size_t i = 0; i < candidates.size(); ++i) {
        std::optional<int> score = ScoreQuickSwitchCandidate(query, candidates[i]);
        if (score.has_value()) {
            results.push_back(QuickSwitchMatch{ i, *score });
            foldedTitles[i] = DecodeUtf8AndFold(candidates[i].title);
        }
    }

    std::sort(results.begin(), results.end(), [&](const QuickSwitchMatch& a, const QuickSwitchMatch& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        const auto& ca = candidates[a.index];
        const auto& cb = candidates[b.index];
        bool aRecent = ca.recentRank >= 0;
        bool bRecent = cb.recentRank >= 0;
        if (aRecent != bRecent) {
            return aRecent;
        }
        if (aRecent && ca.recentRank != cb.recentRank) {
            return ca.recentRank < cb.recentRank;
        }
        if (foldedTitles[a.index].size() != foldedTitles[b.index].size()) {
            return foldedTitles[a.index].size() < foldedTitles[b.index].size();
        }
        if (foldedTitles[a.index] != foldedTitles[b.index]) {
            return foldedTitles[a.index] < foldedTitles[b.index];
        }
        return ca.pathId < cb.pathId;
    });

    return results;
}

} // namespace QuickSwitchMatcher

#endif // _QUICKSWITCHMATCHER_H_
