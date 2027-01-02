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

// Headless 1:1 Unicode simple-lowercasing fallback used when no caller-provided
// lowercaser (e.g. wxString::Lower) is supplied. Covers ASCII, Latin-1 Supplement,
// Latin Extended-A/B, Greek & Coptic, Cyrillic, Latin Extended Additional (including
// U+1E9E 'ẞ' -> 'ß'), and Fullwidth Latin 'Ａ'-'Ｚ'. Locale-specific or multi-code-point
// expansions (e.g. Turkish dotted/dotless I rules) are handled by injecting a caller
// lowercasing callback into RunGlobalSearchQuery.
inline char32_t LowerUnicodeCodePoint(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') {
        return cp + (U'a' - U'A');
    }
    // Latin-1 Supplement
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
        return cp + 0x20;
    }
    // Latin Extended-A
    if (cp >= 0x0100 && cp <= 0x012E && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp == 0x0130) { // 'İ' -> 'i'
        return U'i';
    }
    if (cp >= 0x0132 && cp <= 0x0136 && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp >= 0x0139 && cp <= 0x0147 && (cp % 2 == 1)) {
        return cp + 1;
    }
    if (cp >= 0x014A && cp <= 0x0176 && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp == 0x0178) { // 'Ÿ' -> 'ÿ'
        return 0x00FF;
    }
    if (cp >= 0x0179 && cp <= 0x017D && (cp % 2 == 1)) {
        return cp + 1;
    }
    // Latin Extended-B
    if (cp >= 0x01CD && cp <= 0x01DB && (cp % 2 == 1)) {
        return cp + 1;
    }
    if (cp >= 0x01DE && cp <= 0x01EE && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp == 0x01F1 || cp == 0x01F2) {
        return 0x01F3;
    }
    if (cp == 0x01F4) {
        return 0x01F5;
    }
    if (cp >= 0x01F8 && cp <= 0x021E && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp >= 0x0222 && cp <= 0x0232 && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp >= 0x0246 && cp <= 0x024E && (cp % 2 == 0)) {
        return cp + 1;
    }
    switch (cp) {
    case 0x0182: case 0x0184: case 0x0187: case 0x018B: case 0x0191: case 0x0198:
    case 0x01A0: case 0x01A2: case 0x01A4: case 0x01A7: case 0x01AC: case 0x01AF:
    case 0x01B3: case 0x01B5: case 0x01B8: case 0x01BC: case 0x023B: case 0x0241:
        return cp + 1;
    case 0x01C4: case 0x01C5:
        return 0x01C6;
    case 0x01C7: case 0x01C8:
        return 0x01C9;
    case 0x01CA: case 0x01CB:
        return 0x01CC;
    default:
        break;
    }
    // Greek and Coptic
    if (cp == 0x0386) {
        return 0x03AC;
    }
    if (cp >= 0x0388 && cp <= 0x038A) {
        return cp + 0x25;
    }
    if (cp == 0x038C) {
        return 0x03CC;
    }
    if (cp >= 0x038E && cp <= 0x038F) {
        return cp + 0x3F;
    }
    if ((cp >= 0x0391 && cp <= 0x03A1) || (cp >= 0x03A3 && cp <= 0x03AB)) {
        return cp + 0x20;
    }
    // Cyrillic
    if (cp >= 0x0400 && cp <= 0x040F) {
        return cp + 0x50;
    }
    if (cp >= 0x0410 && cp <= 0x042F) {
        return cp + 0x20;
    }
    if (cp >= 0x0460 && cp <= 0x0480 && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp >= 0x048A && cp <= 0x04BE && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp >= 0x04C1 && cp <= 0x04CD && (cp % 2 == 1)) {
        return cp + 1;
    }
    if (cp >= 0x04D0 && cp <= 0x04FE && (cp % 2 == 0)) {
        return cp + 1;
    }
    // Latin Extended Additional (including U+1E9E 'ẞ' -> U+00DF 'ß')
    if (cp >= 0x1E00 && cp <= 0x1E94 && (cp % 2 == 0)) {
        return cp + 1;
    }
    if (cp == 0x1E9E) {
        return 0x00DF;
    }
    if (cp >= 0x1EA0 && cp <= 0x1EFE && (cp % 2 == 0)) {
        return cp + 1;
    }
    // Fullwidth Latin 'Ａ'-'Ｚ' -> 'ａ'-'ｚ'
    if (cp >= 0xFF21 && cp <= 0xFF3A) {
        return cp + 0x20;
    }
    return cp;
}

// Decodes one RFC 3629 UTF-8 code point starting at utf8[pos].
// Validates continuation bytes ((b & 0xC0) == 0x80), rejects overlong encodings,
// UTF-16 surrogates (U+D800..U+DFFF), and code points above U+10FFFF.
// On malformed input, sets outValid = false, outCp = raw lead byte, and returns 1
// so valid following bytes are never silently consumed.
inline size_t DecodeNextUtf8CodePoint(
    std::string_view utf8,
    size_t pos,
    char32_t& outCp,
    bool& outValid) {
    auto isContinuation = [](unsigned char b) noexcept {
        return (b & 0xC0u) == 0x80u;
    };

    const unsigned char c = static_cast<unsigned char>(utf8[pos]);
    if (c < 0x80u) {
        outCp = c;
        outValid = true;
        return 1;
    }
    // 2-byte sequence: 0xC2..0xDF (0xC0 and 0xC1 are always overlong)
    if (c >= 0xC2u && c <= 0xDFu && pos + 1 < utf8.size()) {
        const unsigned char b1 = static_cast<unsigned char>(utf8[pos + 1]);
        if (isContinuation(b1)) {
            outCp = (static_cast<char32_t>(c & 0x1Fu) << 6) |
                    static_cast<char32_t>(b1 & 0x3Fu);
            outValid = true;
            return 2;
        }
    }
    // 3-byte sequence: 0xE0..0xEF (reject overlong E0 80..9F and surrogates ED A0..BF)
    if (c >= 0xE0u && c <= 0xEFu && pos + 2 < utf8.size()) {
        const unsigned char b1 = static_cast<unsigned char>(utf8[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(utf8[pos + 2]);
        const bool validLead =
            !(c == 0xE0u && b1 < 0xA0u) &&
            !(c == 0xEDu && b1 > 0x9Fu);
        if (isContinuation(b1) && isContinuation(b2) && validLead) {
            outCp = (static_cast<char32_t>(c & 0x0Fu) << 12) |
                    (static_cast<char32_t>(b1 & 0x3Fu) << 6) |
                    static_cast<char32_t>(b2 & 0x3Fu);
            outValid = true;
            return 3;
        }
    }
    // 4-byte sequence: 0xF0..0xF4 (reject overlong F0 80..8F and > U+10FFFF F4 90..BF)
    if (c >= 0xF0u && c <= 0xF4u && pos + 3 < utf8.size()) {
        const unsigned char b1 = static_cast<unsigned char>(utf8[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(utf8[pos + 2]);
        const unsigned char b3 = static_cast<unsigned char>(utf8[pos + 3]);
        const bool validLead =
            !(c == 0xF0u && b1 < 0x90u) &&
            !(c == 0xF4u && b1 > 0x8Fu);
        if (isContinuation(b1) && isContinuation(b2) && isContinuation(b3) && validLead) {
            outCp = (static_cast<char32_t>(c & 0x07u) << 18) |
                    (static_cast<char32_t>(b1 & 0x3Fu) << 12) |
                    (static_cast<char32_t>(b2 & 0x3Fu) << 6) |
                    static_cast<char32_t>(b3 & 0x3Fu);
            outValid = true;
            return 4;
        }
    }

    // Malformed UTF-8 byte: fall back byte-by-byte without case-folding raw high bytes.
    outCp = c;
    outValid = false;
    return 1;
}

inline std::u32string DecodeUtf8Lower(std::string_view utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        char32_t cp = 0;
        bool valid = false;
        const size_t step = DecodeNextUtf8CodePoint(utf8, i, cp, valid);
        out.push_back(valid ? LowerUnicodeCodePoint(cp) : cp);
        i += step;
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
        char32_t cp = 0;
        bool valid = false;
        i += DecodeNextUtf8CodePoint(utf8, i, cp, valid);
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
    SearchDiagnostics* outDiagnostics = nullptr,
    const std::function<std::string(std::string_view)>& titleLowercaser = {}) {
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
        const std::string customLowerFind = titleLowercaser ? titleLowercaser(trimmedFind) : std::string{};
        const std::u32string fallbackLowerFind = titleLowercaser ? std::u32string{} : DecodeUtf8Lower(trimmedFind);
        std::vector<ActiveNoteInfo> titleOnlyMatches;

        for (const auto& [pathId, info] : activeNotes) {
            if (pathId <= 0 || info.noteId <= 0) {
                continue;
            }
            const bool titleMatches = titleLowercaser
                ? (!customLowerFind.empty() && titleLowercaser(info.titleUtf8).find(customLowerFind) != std::string::npos)
                : ContainsCaseInsensitiveUtf8(info.titleUtf8, fallbackLowerFind);
            if (!titleMatches) {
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
