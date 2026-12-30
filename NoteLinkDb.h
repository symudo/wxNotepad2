#pragma once
#ifndef _NOTELINKDB_H_
#define _NOTELINKDB_H_

#include "NoteLinkHelper.h"
#include "SQLdefs.h"

#include <sqlite3.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace NoteLinkDb {

struct BacklinkItem {
    int sourcePathId = 0;
    std::string sourceTitle;
    std::string breadcrumb;
    std::string snippet;
    std::string rawText;
};

inline bool TableExists(sqlite3* db, const char* tableName) {
    if (!db || !tableName) {
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, tableName, -1, SQLITE_TRANSIENT);
    bool exists = (sqlite3_step(stmt) == SQLITE_ROW);
    sqlite3_finalize(stmt);
    return exists;
}

inline int LookupPathIdForNoteId(sqlite3* db, int noteId) {
    if (!db || noteId <= 0) {
        return -1;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT PATH_ID FROM NOTES WHERE ID = ?;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, noteId);
    int pathId = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        pathId = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return pathId;
}

inline bool PathExistsInDb(sqlite3* db, int pathId) {
    if (!db || pathId <= 0) {
        return false;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT 1 FROM PATHS WHERE ID = ? AND NOTE_ID != -1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, pathId);
    bool exists = (sqlite3_step(stmt) == SQLITE_ROW);
    sqlite3_finalize(stmt);
    return exists;
}

// Resolves a wikilink target title to a unique active (non-trashed) note PATHS.ID.
// Returns > 0 if uniquely matched, or 0 if missing or ambiguous (multiple notes share the title).
inline int ResolveUniqueActiveNoteIdByTitle(sqlite3* db, std::string_view titleUtf8) {
    if (!db || titleUtf8.empty()) {
        return 0;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT ID FROM PATHS "
        "WHERE NAME = ? AND NOTE_ID != -1 AND TRASHED = 0 "
        "LIMIT 2;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_text(stmt, 1, titleUtf8.data(), static_cast<int>(titleUtf8.size()), SQLITE_TRANSIENT);
    int firstId = 0;
    int count = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ++count;
        if (count == 1) {
            firstId = sqlite3_column_int(stmt, 0);
        }
    }
    sqlite3_finalize(stmt);
    return (count == 1) ? firstId : 0;
}

// Replaces all outgoing NOTE_LINKS rows for sourcePathId inside the caller's active transaction.
inline bool SyncOutgoingLinksInTxn(sqlite3* db, int sourcePathId, std::string_view contentUtf8) {
    if (!db || sourcePathId <= 0) {
        return false;
    }

    // 1. Delete existing outgoing links for this source note
    {
        sqlite3_stmt* delStmt = nullptr;
        const char* delSql = "DELETE FROM NOTE_LINKS WHERE SOURCE_PATH_ID = ?;";
        if (sqlite3_prepare_v2(db, delSql, -1, &delStmt, nullptr) != SQLITE_OK) {
            return false;
        }
        sqlite3_bind_int(delStmt, 1, sourcePathId);
        int rc = sqlite3_step(delStmt);
        sqlite3_finalize(delStmt);
        if (rc != SQLITE_DONE) {
            return false;
        }
    }

    // 2. Parse outgoing links from content
    auto links = NoteLinkHelper::ParseNoteLinks(contentUtf8);
    if (links.empty()) {
        return true;
    }

    sqlite3_stmt* insStmt = nullptr;
    const char* insSql =
        "INSERT INTO NOTE_LINKS (SOURCE_PATH_ID, TARGET_PATH_ID, TARGET_TITLE, RAW_TEXT) "
        "VALUES (?, ?, ?, ?);";
    if (sqlite3_prepare_v2(db, insSql, -1, &insStmt, nullptr) != SQLITE_OK) {
        return false;
    }

    std::unordered_map<std::string, int> titleResolveCache;
    std::unordered_map<int, bool> idExistsCache;

    for (const auto& link : links) {
        int resolvedTargetId = 0;
        if (link.kind == NoteLinkHelper::NoteLinkKind::NoteUri) {
            auto it = idExistsCache.find(link.targetPathId);
            bool exists = false;
            if (it != idExistsCache.end()) {
                exists = it->second;
            } else {
                exists = PathExistsInDb(db, link.targetPathId);
                idExistsCache.emplace(link.targetPathId, exists);
            }
            if (exists) {
                resolvedTargetId = link.targetPathId;
            }
        } else {
            auto it = titleResolveCache.find(link.targetTitle);
            if (it != titleResolveCache.end()) {
                resolvedTargetId = it->second;
            } else {
                resolvedTargetId = ResolveUniqueActiveNoteIdByTitle(db, link.targetTitle);
                titleResolveCache.emplace(link.targetTitle, resolvedTargetId);
            }
        }

        sqlite3_bind_int(insStmt, 1, sourcePathId);
        if (resolvedTargetId > 0) {
            sqlite3_bind_int(insStmt, 2, resolvedTargetId);
        } else {
            sqlite3_bind_null(insStmt, 2);
        }
        sqlite3_bind_text(insStmt, 3, link.targetTitle.data(), static_cast<int>(link.targetTitle.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(insStmt, 4, link.rawText.data(), static_cast<int>(link.rawText.size()), SQLITE_TRANSIENT);

        int rc = sqlite3_step(insStmt);
        if (rc != SQLITE_DONE) {
            sqlite3_finalize(insStmt);
            return false;
        }
        sqlite3_reset(insStmt);
        sqlite3_clear_bindings(insStmt);
    }

    sqlite3_finalize(insStmt);
    return true;
}

// Creates NOTE_LINKS table & indexes if missing, and runs a one-time backfill scan
// on existing notes when upgrading an existing database.
inline bool EnsureNoteLinksSchemaAndBackfill(sqlite3* db) {
    if (!db) {
        return false;
    }

    const bool existedBefore = TableExists(db, "NOTE_LINKS");

    const char* createSql =
        "BEGIN TRANSACTION;"
        SQLITE_CREATE_TABLE_NOTE_LINKS
        SQLITE_CREATE_NOTE_LINKS_INDEXES
        "COMMIT;";
    if (sqlite3_exec(db, createSql, nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    if (existedBefore) {
        return true;
    }

    // One-time backfill for all existing notes
    struct NoteRow {
        int pathId;
        std::string content;
    };
    std::vector<NoteRow> rows;

    sqlite3_stmt* selStmt = nullptr;
    const char* selSql =
        "SELECT n.PATH_ID, n.CONTENT "
        "FROM NOTES n "
        "JOIN PATHS p ON p.ID = n.PATH_ID "
        "WHERE n.CONTENT IS NOT NULL AND n.CONTENT != '';";
    if (sqlite3_prepare_v2(db, selSql, -1, &selStmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(selStmt) == SQLITE_ROW) {
            int pathId = sqlite3_column_int(selStmt, 0);
            const unsigned char* txt = sqlite3_column_text(selStmt, 1);
            int txtLen = sqlite3_column_bytes(selStmt, 1);
            if (pathId > 0 && txt && txtLen > 0) {
                rows.push_back(NoteRow{
                    pathId,
                    std::string(reinterpret_cast<const char*>(txt), static_cast<size_t>(txtLen))
                });
            }
        }
        sqlite3_finalize(selStmt);
    }

    if (rows.empty()) {
        return true;
    }

    if (sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return false;
    }
    for (const auto& row : rows) {
        if (!SyncOutgoingLinksInTxn(db, row.pathId, row.content)) {
            sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
            return false;
        }
    }
    if (sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }
    return true;
}

inline std::string BuildBreadcrumbFromDb(
    sqlite3* db,
    int startParentId,
    std::unordered_map<int, std::pair<std::string, int>>& parentCache) {
    std::vector<std::string> segments;
    int cur = startParentId;
    int guard = 0;
    while (cur > 0 && guard < 64) {
        ++guard;
        auto it = parentCache.find(cur);
        if (it == parentCache.end()) {
            sqlite3_stmt* stmt = nullptr;
            const char* sql = "SELECT NAME, PARENT_ID FROM PATHS WHERE ID = ?;";
            if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
                break;
            }
            sqlite3_bind_int(stmt, 1, cur);
            std::pair<std::string, int> info{ {}, -1 };
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                const unsigned char* nameTxt = sqlite3_column_text(stmt, 0);
                int nameLen = sqlite3_column_bytes(stmt, 0);
                if (nameTxt && nameLen > 0) {
                    info.first.assign(reinterpret_cast<const char*>(nameTxt), static_cast<size_t>(nameLen));
                }
                info.second = sqlite3_column_int(stmt, 1);
            }
            sqlite3_finalize(stmt);
            it = parentCache.emplace(cur, std::move(info)).first;
        }
        if (it->second.first.empty() && it->second.second <= 0) {
            break;
        }
        if (!it->second.first.empty()) {
            segments.push_back(it->second.first);
        }
        cur = it->second.second;
    }

    std::string breadcrumb;
    for (auto rit = segments.rbegin(); rit != segments.rend(); ++rit) {
        if (!breadcrumb.empty()) {
            breadcrumb.push_back('/');
        }
        breadcrumb.append(*rit);
    }
    return breadcrumb;
}

// Queries active (non-trashed) incoming backlinks for the given note.
inline std::vector<BacklinkItem> QueryBacklinksForNote(
    sqlite3* db,
    int targetPathId,
    std::string_view targetTitleUtf8) {
    std::vector<BacklinkItem> items;
    if (!db || targetPathId <= 0) {
        return items;
    }

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT nl.SOURCE_PATH_ID, p.NAME, p.PARENT_ID, nl.RAW_TEXT, n.CONTENT "
        "FROM NOTE_LINKS nl "
        "JOIN PATHS p ON p.ID = nl.SOURCE_PATH_ID "
        "LEFT JOIN NOTES n ON n.ID = p.NOTE_ID "
        "WHERE p.TRASHED = 0 AND p.NOTE_ID != -1 AND nl.SOURCE_PATH_ID != ?1 "
        "  AND (nl.TARGET_PATH_ID = ?1 OR (nl.TARGET_PATH_ID IS NULL AND nl.TARGET_TITLE = ?2)) "
        "ORDER BY n.MODIFY_TIME DESC, p.NAME ASC, nl.ID ASC;";

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return items;
    }
    sqlite3_bind_int(stmt, 1, targetPathId);
    sqlite3_bind_text(stmt, 2, targetTitleUtf8.data(), static_cast<int>(targetTitleUtf8.size()), SQLITE_TRANSIENT);

    std::unordered_set<int> seenSources;
    std::unordered_map<int, std::pair<std::string, int>> parentCache;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int sourcePathId = sqlite3_column_int(stmt, 0);
        if (!seenSources.insert(sourcePathId).second) {
            continue;
        }

        BacklinkItem item;
        item.sourcePathId = sourcePathId;

        const unsigned char* titleTxt = sqlite3_column_text(stmt, 1);
        int titleLen = sqlite3_column_bytes(stmt, 1);
        if (titleTxt && titleLen > 0) {
            item.sourceTitle.assign(reinterpret_cast<const char*>(titleTxt), static_cast<size_t>(titleLen));
        }

        int parentId = sqlite3_column_int(stmt, 2);
        item.breadcrumb = BuildBreadcrumbFromDb(db, parentId, parentCache);

        const unsigned char* rawTxt = sqlite3_column_text(stmt, 3);
        int rawLen = sqlite3_column_bytes(stmt, 3);
        if (rawTxt && rawLen > 0) {
            item.rawText.assign(reinterpret_cast<const char*>(rawTxt), static_cast<size_t>(rawLen));
        }

        const unsigned char* contentTxt = sqlite3_column_text(stmt, 4);
        int contentLen = sqlite3_column_bytes(stmt, 4);
        if (contentTxt && contentLen > 0) {
            std::string_view contentView(reinterpret_cast<const char*>(contentTxt), static_cast<size_t>(contentLen));
            item.snippet = NoteLinkHelper::ExtractLinkSnippet(contentView, item.rawText, 100);
        }

        items.push_back(std::move(item));
    }

    sqlite3_finalize(stmt);
    return items;
}

// Rewrites incoming [[Old Title]] references across saved notes and refreshes NOTE_LINKS
// inside the caller's active rename transaction (after PATHS.NAME has already been updated).
// Preserves valid NOTES.STYLEDATA byte offsets (or resets to NULL if corrupt/out of range).
inline bool SyncLinksOnNoteRenameInTxn(
    sqlite3* db,
    int renamedPathId,
    std::string_view oldTitleUtf8,
    std::string_view newTitleUtf8,
    std::vector<int>* outModifiedPathIds = nullptr) {
    if (!db || renamedPathId <= 0 || oldTitleUtf8.empty() || newTitleUtf8.empty() || oldTitleUtf8 == newTitleUtf8) {
        return true;
    }

    // Check whether another active note still owns oldTitleUtf8
    bool otherNoteHasOldTitle = false;
    {
        sqlite3_stmt* chkStmt = nullptr;
        const char* chkSql =
            "SELECT 1 FROM PATHS "
            "WHERE NAME = ? AND ID != ? AND NOTE_ID != -1 AND TRASHED = 0 "
            "LIMIT 1;";
        if (sqlite3_prepare_v2(db, chkSql, -1, &chkStmt, nullptr) != SQLITE_OK) {
            return false;
        }
        sqlite3_bind_text(chkStmt, 1, oldTitleUtf8.data(), static_cast<int>(oldTitleUtf8.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int(chkStmt, 2, renamedPathId);
        otherNoteHasOldTitle = (sqlite3_step(chkStmt) == SQLITE_ROW);
        sqlite3_finalize(chkStmt);
    }

    // Collect referencing notes to rewrite
    struct SourceNoteRow {
        int noteId = 0;
        int sourcePathId = 0;
        std::string content;
        std::vector<unsigned char> styleBlob;
    };
    std::vector<SourceNoteRow> candidates;

    {
        sqlite3_stmt* selStmt = nullptr;
        const char* selSql = otherNoteHasOldTitle
            ? "SELECT DISTINCT n.ID, n.PATH_ID, n.CONTENT, n.STYLEDATA "
              "FROM NOTE_LINKS nl "
              "JOIN NOTES n ON n.PATH_ID = nl.SOURCE_PATH_ID "
              "WHERE nl.TARGET_PATH_ID = ?1 AND nl.TARGET_TITLE = ?2;"
            : "SELECT DISTINCT n.ID, n.PATH_ID, n.CONTENT, n.STYLEDATA "
              "FROM NOTE_LINKS nl "
              "JOIN NOTES n ON n.PATH_ID = nl.SOURCE_PATH_ID "
              "WHERE (nl.TARGET_PATH_ID = ?1 OR (nl.TARGET_PATH_ID IS NULL AND nl.TARGET_TITLE = ?2)) "
              "  AND nl.TARGET_TITLE = ?2;";

        if (sqlite3_prepare_v2(db, selSql, -1, &selStmt, nullptr) != SQLITE_OK) {
            return false;
        }
        sqlite3_bind_int(selStmt, 1, renamedPathId);
        sqlite3_bind_text(selStmt, 2, oldTitleUtf8.data(), static_cast<int>(oldTitleUtf8.size()), SQLITE_TRANSIENT);

        while (sqlite3_step(selStmt) == SQLITE_ROW) {
            SourceNoteRow row;
            row.noteId = sqlite3_column_int(selStmt, 0);
            row.sourcePathId = sqlite3_column_int(selStmt, 1);
            const unsigned char* contentTxt = sqlite3_column_text(selStmt, 2);
            int contentLen = sqlite3_column_bytes(selStmt, 2);
            if (contentTxt && contentLen > 0) {
                row.content.assign(reinterpret_cast<const char*>(contentTxt), static_cast<size_t>(contentLen));
            }
            const void* blobPtr = sqlite3_column_blob(selStmt, 3);
            int blobLen = sqlite3_column_bytes(selStmt, 3);
            if (blobPtr && blobLen > 0) {
                const auto* b = static_cast<const unsigned char*>(blobPtr);
                row.styleBlob.assign(b, b + blobLen);
            }
            candidates.push_back(std::move(row));
        }
        sqlite3_finalize(selStmt);
    }

    sqlite3_stmt* updStmt = nullptr;
    const char* updSql = "UPDATE NOTES SET CONTENT = ?, STYLEDATA = ? WHERE ID = ?;";
    if (sqlite3_prepare_v2(db, updSql, -1, &updStmt, nullptr) != SQLITE_OK) {
        return false;
    }

    for (const auto& row : candidates) {
        auto rewritten = NoteLinkHelper::RewriteWikiLinksForRename(row.content, oldTitleUtf8, newTitleUtf8);
        if (rewritten.replacementCount == 0) {
            continue;
        }

        std::vector<unsigned char> newStyleBlob;
        if (!row.styleBlob.empty()) {
            std::vector<uint32_t> decodedStyles;
            if (NoteLinkHelper::DecodeStyleBlob(row.styleBlob.data(), row.styleBlob.size(), decodedStyles)) {
                auto adjustedStyles = NoteLinkHelper::AdjustStyleRunsForEdits(
                    decodedStyles,
                    row.content.size(),
                    rewritten.content.size(),
                    rewritten.edits);
                newStyleBlob = NoteLinkHelper::EncodeStyleBlobV2(adjustedStyles);
            }
        }

        sqlite3_bind_text(updStmt, 1, rewritten.content.data(), static_cast<int>(rewritten.content.size()), SQLITE_TRANSIENT);
        if (newStyleBlob.empty()) {
            sqlite3_bind_null(updStmt, 2);
        } else {
            sqlite3_bind_blob(updStmt, 2, newStyleBlob.data(), static_cast<int>(newStyleBlob.size()), SQLITE_TRANSIENT);
        }
        sqlite3_bind_int(updStmt, 3, row.noteId);

        int rc = sqlite3_step(updStmt);
        if (rc != SQLITE_DONE) {
            sqlite3_finalize(updStmt);
            return false;
        }
        sqlite3_reset(updStmt);
        sqlite3_clear_bindings(updStmt);

        if (!SyncOutgoingLinksInTxn(db, row.sourcePathId, rewritten.content)) {
            sqlite3_finalize(updStmt);
            return false;
        }
        if (outModifiedPathIds) {
            outModifiedPathIds->push_back(row.sourcePathId);
        }
    }

    sqlite3_finalize(updStmt);
    return true;
}

} // namespace NoteLinkDb

#endif // _NOTELINKDB_H_
