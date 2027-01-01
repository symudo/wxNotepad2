#pragma once

#include "CardViewHelpers.h"
#include "HelperCore.h"
#include "SearchAndVersionHelper.h"
#include "SqliteGuard.h"

#include <sqlite3.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TreeSearchHelper {

// UTF-8 bytes for "（标题匹配）" (charset-independent fallback for empty title-matched notes).
inline constexpr const char* kTitleMatchFallbackPreviewUtf8 =
    "\xEF\xBC\x88\xE6\xA0\x87\xE9\xA2\x98\xE5\x8C\xB9\xE9\x85\x8D\xEF\xBC\x89";

inline constexpr size_t kTitlePreviewBatchSize = 500;

struct ActiveNoteInfo {
    int pathId = 0;
    int noteId = -1;
    std::string titleUtf8;
};

struct SearchDiagnostics {
    std::string ftsError;
    std::string titlePreviewError;
};

inline std::string TrimWhitespaceUtf8(std::string_view input) {
    size_t start = 0;
    while (start < input.size() &&
           (input[start] == ' ' || input[start] == '\t' || input[start] == '\r' || input[start] == '\n')) {
        ++start;
    }
    size_t end = input.size();
    while (end > start &&
           (input[end - 1] == ' ' || input[end - 1] == '\t' || input[end - 1] == '\r' || input[end - 1] == '\n')) {
        --end;
    }
    return std::string(input.substr(start, end - start));
}

inline char32_t LowerUnicodeCodePoint(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') {
        return cp + (U'a' - U'A');
    }
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
        return cp + 0x20;
    }
    if (cp >= 0x0391 && cp <= 0x03A9 && cp != 0x03A2) {
        return cp + 0x20;
    }
    if (cp >= 0x0410 && cp <= 0x042F) {
        return cp + 0x20;
    }
    return cp;
}

inline std::u32string DecodeUtf8Lower(std::string_view utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        char32_t cp = 0;
        if (c < 0x80) {
            cp = c;
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            cp = (static_cast<char32_t>(c & 0x1F) << 6) |
                 static_cast<char32_t>(static_cast<unsigned char>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            cp = (static_cast<char32_t>(c & 0x0F) << 12) |
                 (static_cast<char32_t>(static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 6) |
                 static_cast<char32_t>(static_cast<unsigned char>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            cp = (static_cast<char32_t>(c & 0x07) << 18) |
                 (static_cast<char32_t>(static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 12) |
                 (static_cast<char32_t>(static_cast<unsigned char>(utf8[i + 2]) & 0x3F) << 6) |
                 static_cast<char32_t>(static_cast<unsigned char>(utf8[i + 3]) & 0x3F);
            i += 4;
        } else {
            cp = c;
            ++i;
        }
        out.push_back(LowerUnicodeCodePoint(cp));
    }
    return out;
}

inline bool ContainsCaseInsensitiveUtf8(std::string_view haystackUtf8, const std::u32string& lowerNeedle) {
    if (lowerNeedle.empty()) {
        return false;
    }
    const std::u32string lowerHaystack = DecodeUtf8Lower(haystackUtf8);
    return lowerHaystack.find(lowerNeedle) != std::u32string::npos;
}

inline std::string TruncateUtf8Preview(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    // Count UTF-8 code points to match HelperCore::CutStringForPreview semantics without wxWidgets.
    std::vector<size_t> cpOffsets;
    cpOffsets.reserve(std::min<size_t>(utf8.size(), MAX_PREVIEW_LEN + 1));
    size_t i = 0;
    while (i < utf8.size()) {
        cpOffsets.push_back(i);
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            i += 4;
        } else {
            i += 1;
        }
    }
    if (cpOffsets.size() <= MAX_PREVIEW_LEN) {
        return std::string(utf8);
    }

    constexpr size_t kLimit = MAX_PREVIEW_LEN - 3;
    std::string result;
    result.reserve(std::min<size_t>(utf8.size(), MAX_PREVIEW_LEN * 3));

    size_t lineCount = 0;
    size_t charCount = 0;
    for (size_t idx = 0; idx < cpOffsets.size(); ++idx) {
        const size_t start = cpOffsets[idx];
        const size_t next = (idx + 1 < cpOffsets.size()) ? cpOffsets[idx + 1] : utf8.size();
        const bool isNl = (next - start == 1 && utf8[start] == '\n');
        if (isNl) {
            ++lineCount;
            if (lineCount >= MAX_PREVIEW_LINES) {
                result.append("...");
                return result;
            }
        }
        if (charCount >= kLimit) {
            result.append("...");
            return result;
        }
        result.append(utf8.data() + start, next - start);
        ++charCount;
    }
    return result;
}

inline bool ExecuteFts5Search(
    sqlite3* db,
    std::string_view rawQueryUtf8,
    const std::unordered_map<int, ActiveNoteInfo>& activeNotes,
    std::vector<CardViewHelpers::SearchResultEntry>& outFtsHits,
    std::unordered_set<int>& outFtsPathIds,
    std::string* outError = nullptr) {
    outFtsHits.clear();
    outFtsPathIds.clear();

    const std::string ftsQuery = BuildFts5QueryUtf8(rawQueryUtf8);
    if (ftsQuery.empty() || !db) {
        return true;
    }

    static constexpr const char* kSql =
        "SELECT p.ID, snippet(NOTES_FTS, 0, char(30), char(31), '...', 24) AS preview, n.MODIFY_TIME, bm25(NOTES_FTS) AS rank "
        "FROM NOTES_FTS "
        "JOIN NOTES n ON NOTES_FTS.rowid = n.ID "
        "JOIN PATHS p ON n.PATH_ID = p.ID "
        "WHERE p.TRASHED = 0 AND NOTES_FTS MATCH ? "
        "ORDER BY bm25(NOTES_FTS) ASC, p.ID ASC;";

    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return false;
    }
    if (stmt.bindText(1, ftsQuery.c_str(), static_cast<int>(ftsQuery.size()), SQLITE_TRANSIENT) != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return false;
    }

    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const int pathID = sqlite3_column_int(stmt.get(), 0);
        auto noteIt = activeNotes.find(pathID);
        if (noteIt == activeNotes.end()) {
            continue;
        }

        const unsigned char* previewCol = sqlite3_column_text(stmt.get(), 1);
        const int previewLen = previewCol ? sqlite3_column_bytes(stmt.get(), 1) : 0;
        const unsigned char* timeCol = sqlite3_column_text(stmt.get(), 2);
        const int timeLen = timeCol ? sqlite3_column_bytes(stmt.get(), 2) : 0;
        const double bm25Rank = sqlite3_column_double(stmt.get(), 3);

        CardViewHelpers::SearchResultEntry entry;
        entry.pathId = pathID;
        entry.noteId = noteIt->second.noteId;
        entry.title = noteIt->second.titleUtf8;
        if (previewCol && previewLen > 0) {
            entry.preview.assign(reinterpret_cast<const char*>(previewCol), static_cast<size_t>(previewLen));
        }
        if (timeCol && timeLen > 0) {
            entry.modifyTime.assign(reinterpret_cast<const char*>(timeCol), static_cast<size_t>(timeLen));
        }
        entry.fromFts = true;
        entry.bm25Score = bm25Rank;

        outFtsPathIds.insert(pathID);
        outFtsHits.push_back(std::move(entry));
    }

    if (rc != SQLITE_DONE) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return false;
    }
    return true;
}

inline bool FetchTitleOnlyPreviews(
    sqlite3* db,
    std::vector<ActiveNoteInfo>& titleOnlyMatches,
    std::vector<CardViewHelpers::SearchResultEntry>& outTitleHits,
    const std::function<std::string(std::string_view)>& previewFormatter = {},
    std::string* outError = nullptr) {
    if (titleOnlyMatches.empty() || !db) {
        return true;
    }

    std::sort(titleOnlyMatches.begin(), titleOnlyMatches.end(),
        [](const ActiveNoteInfo& a, const ActiveNoteInfo& b) {
            return a.pathId < b.pathId;
        });

    struct TitlePreviewRow {
        std::string previewUtf8;
        std::string modifyTimeUtf8;
    };

    bool allOk = true;
    for (size_t batchStart = 0; batchStart < titleOnlyMatches.size(); batchStart += kTitlePreviewBatchSize) {
        const size_t batchEnd = std::min(batchStart + kTitlePreviewBatchSize, titleOnlyMatches.size());
        std::string sqlTitle =
            "SELECT n.PATH_ID, substr(n.CONTENT, 1, " MAX_PREVIEW_FETCH_LEN_STR "), n.MODIFY_TIME "
            "FROM NOTES n WHERE n.ID IN (";
        for (size_t i = batchStart; i < batchEnd; ++i) {
            if (i > batchStart) {
                sqlTitle += ',';
            }
            sqlTitle += '?';
        }
        sqlTitle += ");";

        SqliteStmt stmtTitle(db, sqlTitle.c_str());
        if (!stmtTitle.ok()) {
            allOk = false;
            if (outError && outError->empty()) {
                *outError = sqlite3_errmsg(db);
            }
            continue;
        }

        bool bindOk = true;
        for (size_t i = batchStart; i < batchEnd; ++i) {
            if (stmtTitle.bindInt(static_cast<int>(i - batchStart + 1), titleOnlyMatches[i].noteId) != SQLITE_OK) {
                allOk = false;
                if (outError && outError->empty()) {
                    *outError = sqlite3_errmsg(db);
                }
                bindOk = false;
                break;
            }
        }

        std::unordered_map<int, TitlePreviewRow> batchPreviews;
        if (bindOk) {
            batchPreviews.reserve(batchEnd - batchStart);
            int rc = SQLITE_OK;
            while ((rc = stmtTitle.step()) == SQLITE_ROW) {
                const int pathID = sqlite3_column_int(stmtTitle.get(), 0);
                const unsigned char* contentCol = sqlite3_column_text(stmtTitle.get(), 1);
                const int contentLen = contentCol ? sqlite3_column_bytes(stmtTitle.get(), 1) : 0;
                const std::string_view contentView = (contentCol && contentLen > 0)
                    ? std::string_view(reinterpret_cast<const char*>(contentCol), static_cast<size_t>(contentLen))
                    : std::string_view{};

                std::string preview = previewFormatter
                    ? previewFormatter(contentView)
                    : TruncateUtf8Preview(contentView);
                if (preview.empty()) {
                    preview = kTitleMatchFallbackPreviewUtf8;
                }

                const unsigned char* timeCol = sqlite3_column_text(stmtTitle.get(), 2);
                const int timeLen = timeCol ? sqlite3_column_bytes(stmtTitle.get(), 2) : 0;
                std::string modifyTime;
                if (timeCol && timeLen > 0) {
                    modifyTime.assign(reinterpret_cast<const char*>(timeCol), static_cast<size_t>(timeLen));
                }

                batchPreviews.emplace(pathID, TitlePreviewRow{ std::move(preview), std::move(modifyTime) });
            }
            if (rc != SQLITE_DONE) {
                allOk = false;
                if (outError && outError->empty()) {
                    *outError = sqlite3_errmsg(db);
                }
            }
        }

        for (size_t i = batchStart; i < batchEnd; ++i) {
            const auto& candidate = titleOnlyMatches[i];
            auto previewIt = batchPreviews.find(candidate.pathId);
            if (previewIt == batchPreviews.end()) {
                continue;
            }
            CardViewHelpers::SearchResultEntry entry;
            entry.pathId = candidate.pathId;
            entry.noteId = candidate.noteId;
            entry.title = candidate.titleUtf8;
            entry.preview = std::move(previewIt->second.previewUtf8);
            entry.modifyTime = std::move(previewIt->second.modifyTimeUtf8);
            entry.fromFts = false;
            outTitleHits.push_back(std::move(entry));
        }
    }
    return allOk;
}

inline std::vector<CardViewHelpers::SearchResultEntry> RunGlobalSearchQuery(
    sqlite3* db,
    std::string_view rawQueryUtf8,
    const std::unordered_map<int, ActiveNoteInfo>& activeNotes,
    const std::function<std::string(std::string_view)>& previewFormatter = {},
    SearchDiagnostics* outDiagnostics = nullptr) {
    if (outDiagnostics) {
        outDiagnostics->ftsError.clear();
        outDiagnostics->titlePreviewError.clear();
    }

    std::vector<CardViewHelpers::SearchResultEntry> ftsHits;
    std::vector<CardViewHelpers::SearchResultEntry> titleHits;
    std::unordered_set<int> ftsPathIds;

    // 1. FTS5 body full-text search ordered by bm25 relevance
    std::string ftsErr;
    if (!ExecuteFts5Search(db, rawQueryUtf8, activeNotes, ftsHits, ftsPathIds, &ftsErr)) {
        if (outDiagnostics) {
            outDiagnostics->ftsError = std::move(ftsErr);
        }
    }

    // 2. Supplement with case-insensitive title matches and batched preview loading
    const std::string trimmedFind = TrimWhitespaceUtf8(rawQueryUtf8);
    if (!trimmedFind.empty()) {
        const std::u32string lowerFind = DecodeUtf8Lower(trimmedFind);
        std::vector<ActiveNoteInfo> titleOnlyMatches;

        for (const auto& [pathId, info] : activeNotes) {
            if (pathId <= 0 || info.noteId <= 0) {
                continue;
            }
            if (!ContainsCaseInsensitiveUtf8(info.titleUtf8, lowerFind)) {
                continue;
            }
            if (ftsPathIds.count(pathId) > 0) {
                CardViewHelpers::SearchResultEntry entry;
                entry.pathId = pathId;
                entry.noteId = info.noteId;
                entry.title = info.titleUtf8;
                entry.fromFts = false;
                titleHits.push_back(std::move(entry));
                continue;
            }
            titleOnlyMatches.push_back(info);
        }

        std::string titleErr;
        if (!FetchTitleOnlyPreviews(db, titleOnlyMatches, titleHits, previewFormatter, &titleErr)) {
            if (outDiagnostics) {
                outDiagnostics->titlePreviewError = std::move(titleErr);
            }
        }
    }

    return CardViewHelpers::MergeAndRankSearchResults(ftsHits, titleHits, trimmedFind);
}

} // namespace TreeSearchHelper
