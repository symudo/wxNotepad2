#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <vector>
#include <wx/string.h>

struct FindMatchCache {
    static constexpr int kMaxCount = 5000;

    wxString query;
    int flags = 0;
    uint64_t revision = 0;
    long queryByteLen = 0;
    std::vector<long> offsets;
    bool capped = false;
    bool valid = false;

    void Invalidate() {
        query.clear();
        flags = 0;
        revision = 0;
        queryByteLen = 0;
        offsets.clear();
        capped = false;
        valid = false;
    }

    bool IsValid(const wxString& findText, int searchFlags, uint64_t docRevision) const {
        return valid
            && revision == docRevision
            && flags == searchFlags
            && query == findText;
    }

    template <typename FindTextFn>
    bool EnsureValid(const wxString& findText, int searchFlags, uint64_t docRevision, long docLen, FindTextFn&& findTextFn) {
        if (IsValid(findText, searchFlags, docRevision)) {
            return true;
        }

        Invalidate();
        if (findText.IsEmpty()) {
            return false;
        }

        const long findByteLen = static_cast<long>(findText.ToUTF8().length());
        if (findByteLen <= 0) {
            return false;
        }

        long pos = 0;
        while (pos < docLen) {
            const long found = findTextFn(pos, docLen, findText, searchFlags);
            if (found == -1) {
                break;
            }
            if (static_cast<int>(offsets.size()) >= kMaxCount) {
                capped = true;
                break;
            }
            offsets.push_back(found);
            pos = found + findByteLen;
        }

        query = findText;
        flags = searchFlags;
        revision = docRevision;
        queryByteLen = findByteLen;
        valid = true;
        return true;
    }

    int FindMatchIndex(long selStart, long selEnd) const {
        if (!valid || offsets.empty() || selEnd != selStart + queryByteLen) {
            return 0;
        }
        auto it = std::lower_bound(offsets.begin(), offsets.end(), selStart);
        if (it != offsets.end() && *it == selStart) {
            return static_cast<int>(std::distance(offsets.begin(), it)) + 1;
        }
        return 0;
    }

    template <typename FindTextFn>
    long FindNextOffset(long startPos, bool forward, long docLen, FindTextFn&& findTextFn) const {
        if (!valid || offsets.empty()) {
            return -1;
        }

        if (forward) {
            if (!capped || startPos <= offsets.back()) {
                auto it = std::lower_bound(offsets.begin(), offsets.end(), startPos);
                if (it != offsets.end()) {
                    return *it;
                }
                return offsets.front();
            }
            const long found = findTextFn(startPos, docLen, query, flags);
            if (found != -1) {
                return found;
            }
            return offsets.front();
        }

        if (!capped) {
            if (startPos >= queryByteLen) {
                auto it = std::upper_bound(offsets.begin(), offsets.end(), startPos - queryByteLen);
                if (it != offsets.begin()) {
                    --it;
                    return *it;
                }
            }
            return offsets.back();
        }

        if (startPos <= offsets.back() + queryByteLen) {
            if (startPos >= queryByteLen) {
                auto it = std::upper_bound(offsets.begin(), offsets.end(), startPos - queryByteLen);
                if (it != offsets.begin()) {
                    --it;
                    return *it;
                }
            }
            return findTextFn(docLen, 0, query, flags);
        }

        const long found = findTextFn(startPos, 0, query, flags);
        if (found != -1) {
            return found;
        }
        return findTextFn(docLen, 0, query, flags);
    }

    wxString FormatStatusLabel(long selStart, long selEnd) const {
        if (!valid) {
            return wxEmptyString;
        }
        if (offsets.empty()) {
            return L"无匹配";
        }
        const int currentIdx = FindMatchIndex(selStart, selEnd);
        if (capped) {
            return currentIdx > 0
                ? wxString::Format(L"%d/%d+", currentIdx, kMaxCount)
                : wxString::Format(L"%d+ 处", kMaxCount);
        }
        if (currentIdx > 0) {
            return wxString::Format(L"%d/%d", currentIdx, static_cast<int>(offsets.size()));
        }
        return wxString::Format(L"共 %d 处", static_cast<int>(offsets.size()));
    }
};
