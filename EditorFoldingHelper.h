#pragma once
#ifndef _EDITORFOLDINGHELPER_H_
#define _EDITORFOLDINGHELPER_H_

#include <cstddef>
#include <cstring>
#include <string_view>
#include <vector>

namespace EditorFoldingHelper {

struct FoldHeaderInfo {
    int line = 0;
    int depth = 0;
};

constexpr int kDefaultFoldLevelBase = 0x0400;
constexpr int kDefaultFoldLevelHeaderFlag = 0x2000;

namespace detail {

inline const char* AdvanceToNextLine(const char* p, const char* end) {
    if (p < end && *p != '\n' && *p != '\r') {
        const char* nl = static_cast<const char*>(std::memchr(p, '\n', static_cast<size_t>(end - p)));
        size_t crSpan = nl ? static_cast<size_t>(nl - p) : static_cast<size_t>(end - p);
        const char* cr = static_cast<const char*>(std::memchr(p, '\r', crSpan));
        if (cr) {
            p = cr;
        } else if (nl) {
            p = nl;
        } else {
            p = end;
        }
    }
    if (p < end) {
        if (*p == '\r') {
            ++p;
            if (p < end && *p == '\n') {
                ++p;
            }
        } else if (*p == '\n') {
            ++p;
        }
    }
    return p;
}

} // namespace detail

// Zero-copy O(N) fast-path scan: returns true iff any line starts with zero or more ASCII spaces followed by '>'.
inline bool HasAnyCustomFoldTitle(std::string_view buffer) {
    const char* p = buffer.data();
    const char* const end = p + buffer.size();
    while (p < end) {
        while (p < end && *p == ' ') {
            ++p;
        }
        if (p < end && *p == '>') {
            return true;
        }
        p = detail::AdvanceToNextLine(p, end);
    }
    return false;
}

// Computes Scintilla fold levels for '>' title hierarchy using caller-owned scratch vectors.
inline void ComputeCustomFoldLevels(
    std::string_view buffer,
    int lineCount,
    int baseFoldLevel,
    int headerFlag,
    std::vector<FoldHeaderInfo>& headerStack,
    std::vector<int>& pendingEmptyLines,
    std::vector<int>& outLevels) {
    if (lineCount <= 0) {
        outLevels.clear();
        return;
    }

    outLevels.assign(static_cast<size_t>(lineCount), baseFoldLevel);
    headerStack.clear();
    pendingEmptyLines.clear();

    const char* p = buffer.data();
    const char* const end = p + buffer.size();

    for (int i = 0; i < lineCount; ++i) {
        int spaceCount = 0;
        bool isEmpty = true;
        bool curIsTitle = false;

        while (p < end && *p == ' ') {
            ++spaceCount;
            ++p;
        }
        if (p < end && *p != '\r' && *p != '\n') {
            isEmpty = false;
            if (*p == '>') {
                curIsTitle = true;
            }
        }
        p = detail::AdvanceToNextLine(p, end);

        if (isEmpty) {
            pendingEmptyLines.push_back(i);
            continue;
        }

        while (!headerStack.empty() && headerStack.back().depth >= spaceCount) {
            headerStack.pop_back();
        }

        int curLogicDepth = headerStack.empty() ? 0 : (headerStack.back().depth + 1);

        if (!headerStack.empty() && curLogicDepth > headerStack.back().depth) {
            int topRow = headerStack.back().line;
            outLevels[static_cast<size_t>(topRow)] |= headerFlag;
        }
        for (int lineIdx : pendingEmptyLines) {
            outLevels[static_cast<size_t>(lineIdx)] = baseFoldLevel + curLogicDepth;
        }
        pendingEmptyLines.clear();

        outLevels[static_cast<size_t>(i)] = baseFoldLevel + curLogicDepth;
        if (curIsTitle) {
            headerStack.push_back({ i, spaceCount });
        }
    }
}

// Convenience overload for standalone callers and unit tests.
inline std::vector<int> ComputeCustomFoldLevels(
    std::string_view buffer,
    int lineCount,
    int baseFoldLevel = kDefaultFoldLevelBase,
    int headerFlag = kDefaultFoldLevelHeaderFlag) {
    std::vector<FoldHeaderInfo> headerStack;
    std::vector<int> pendingEmptyLines;
    std::vector<int> levels;
    ComputeCustomFoldLevels(buffer, lineCount, baseFoldLevel, headerFlag, headerStack, pendingEmptyLines, levels);
    return levels;
}

} // namespace EditorFoldingHelper

#endif // _EDITORFOLDINGHELPER_H_
