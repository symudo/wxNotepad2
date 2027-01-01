#pragma once

#include "HelperCore.h"
#include "NoteReadHelper.h"
#include "SqliteGuard.h"
#include "StyleCodec.h"

#include <sqlite3.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TreeDbHelper {

inline constexpr const char* kNoTagsFallbackUtf8 = NoteReadHelper::kNoTagsFallbackUtf8;

struct FolderNoteCardRow {
    std::string contentUtf8;
    std::string modifyTimeUtc;
    std::string tagsUtf8 = kNoTagsFallbackUtf8;
};

struct NoteContentResult {
    std::string contentUtf8;
    std::vector<uint32_t> styleData;
    bool found = false;
};

struct NodeOrderItem {
    int pathId = 0;
    int order = 0;
};

inline void SetErrorFromDb(sqlite3* db, std::string* outError) {
    if (!outError) {
        return;
    }
    if (!db) {
        *outError = "Null sqlite3 database handle";
        return;
    }
    const char* msg = sqlite3_errmsg(db);
    *outError = msg ? msg : "";
}

inline int BindUtf8Text(const SqliteStmt& stmt, int index, std::string_view text) {
    const char* ptr = text.empty() ? "" : text.data();
    return stmt.bindText(index, ptr, static_cast<int>(text.size()), SQLITE_TRANSIENT);
}

inline long long AppendNewRecordToPaths(
    sqlite3* db,
    std::string_view nameUtf8,
    int parentID,
    int type,
    int order,
    int stateIcon,
    int noteID,
    int trashed = 0,
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    static constexpr const char* kSql =
        "INSERT INTO PATHS (NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
        "VALUES (?,?,?,?,?,?,?);";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    if (BindUtf8Text(stmt, 1, nameUtf8) != SQLITE_OK ||
        stmt.bindInt(2, parentID) != SQLITE_OK ||
        stmt.bindInt(3, type) != SQLITE_OK ||
        stmt.bindInt(4, order) != SQLITE_OK ||
        stmt.bindInt(5, stateIcon) != SQLITE_OK ||
        stmt.bindInt(6, noteID) != SQLITE_OK ||
        stmt.bindInt(7, trashed) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    return static_cast<long long>(sqlite3_last_insert_rowid(db));
}

inline long long AppendNewRecordToNotes(
    sqlite3* db,
    std::string_view contentUtf8,
    int pathId,
    std::string_view urlUtf8 = {},
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    static constexpr const char* kSql = "INSERT INTO NOTES (PATH_ID, CONTENT, URL) VALUES (?,?,?);";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    if (stmt.bindInt(1, pathId) != SQLITE_OK ||
        BindUtf8Text(stmt, 2, contentUtf8) != SQLITE_OK ||
        BindUtf8Text(stmt, 3, urlUtf8) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    return static_cast<long long>(sqlite3_last_insert_rowid(db));
}

inline bool UpdatePathNoteId(
    sqlite3* db,
    int pathId,
    int noteId,
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return false;
    }
    static constexpr const char* kSql = "UPDATE PATHS SET NOTE_ID = ? WHERE ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() ||
        stmt.bindInt(1, noteId) != SQLITE_OK ||
        stmt.bindInt(2, pathId) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return false;
    }
    return true;
}

inline bool UpdateStateIcon(
    sqlite3* db,
    int recordID,
    int stateIcon,
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return false;
    }
    static constexpr const char* kSql = "UPDATE PATHS SET STATEICON = ? WHERE ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() ||
        stmt.bindInt(1, stateIcon) != SQLITE_OK ||
        stmt.bindInt(2, recordID) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return false;
    }
    return true;
}

inline bool AddTagForNote(
    sqlite3* db,
    int pathID,
    int tagID,
    std::string* outError = nullptr) {
    if (!db || pathID <= 0 || tagID <= 0) {
        if (!db) {
            SetErrorFromDb(db, outError);
        }
        return false;
    }
    static constexpr const char* kSql = "INSERT OR IGNORE INTO PATHS_TAGS (PATH_ID, TAG_ID) VALUES (?, ?);";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() ||
        stmt.bindInt(1, pathID) != SQLITE_OK ||
        stmt.bindInt(2, tagID) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return false;
    }
    return true;
}

inline bool RemoveTagForNote(
    sqlite3* db,
    int pathID,
    int tagID,
    std::string* outError = nullptr) {
    if (!db || pathID <= 0 || tagID <= 0) {
        if (!db) {
            SetErrorFromDb(db, outError);
        }
        return false;
    }
    static constexpr const char* kSql = "DELETE FROM PATHS_TAGS WHERE PATH_ID = ? AND TAG_ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() ||
        stmt.bindInt(1, pathID) != SQLITE_OK ||
        stmt.bindInt(2, tagID) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return false;
    }
    return true;
}

inline int AddNewTag(
    sqlite3* db,
    std::string_view nameUtf8,
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    static constexpr const char* kSql = "INSERT INTO TAGS (TAG_NAME) VALUES (?);";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() ||
        BindUtf8Text(stmt, 1, nameUtf8) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return -1;
    }
    return static_cast<int>(sqlite3_last_insert_rowid(db));
}

inline std::string GetNoteTags(
    sqlite3* db,
    int pathID,
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return kNoTagsFallbackUtf8;
    }
    static constexpr const char* kSql =
        "SELECT T.TAG_NAME "
        "FROM PATHS_TAGS PT "
        "JOIN TAGS T ON PT.TAG_ID = T.ID "
        "WHERE PT.PATH_ID = ?;";

    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return kNoTagsFallbackUtf8;
    }
    if (stmt.bindInt(1, pathID) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return kNoTagsFallbackUtf8;
    }

    std::vector<std::string> tags;
    tags.reserve(8);
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const unsigned char* tagName = sqlite3_column_text(stmt.get(), 0);
        const int byteLen = tagName ? sqlite3_column_bytes(stmt.get(), 0) : 0;
        if (tagName) {
            tags.emplace_back(reinterpret_cast<const char*>(tagName), static_cast<size_t>(byteLen));
        }
    }
    if (rc != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return kNoTagsFallbackUtf8;
    }

    if (tags.empty()) {
        return kNoTagsFallbackUtf8;
    }

    std::string result;
    for (size_t i = 0; i < tags.size(); ++i) {
        result += tags[i];
        if (i + 1 < tags.size()) {
            result += ", ";
        }
    }
    return result;
}

inline std::vector<std::string> GetNoteTagNames(
    sqlite3* db,
    int pathID,
    std::string* outError = nullptr) {
    std::vector<std::string> tags;
    if (!db || pathID < 1) {
        return tags;
    }
    static constexpr const char* kSql =
        "SELECT T.TAG_NAME "
        "FROM PATHS_TAGS PT "
        "JOIN TAGS T ON PT.TAG_ID = T.ID "
        "WHERE PT.PATH_ID = ? "
        "ORDER BY T.ID;";

    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return tags;
    }
    if (stmt.bindInt(1, pathID) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return tags;
    }
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const unsigned char* rawTag = sqlite3_column_text(stmt.get(), 0);
        const int byteLen = rawTag ? sqlite3_column_bytes(stmt.get(), 0) : 0;
        if (rawTag && byteLen > 0) {
            tags.emplace_back(reinterpret_cast<const char*>(rawTag), static_cast<size_t>(byteLen));
        }
    }
    if (rc != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
    }
    return tags;
}

inline std::unordered_set<int> GetNoteTagList(
    sqlite3* db,
    int pathID,
    std::string* outError = nullptr) {
    std::unordered_set<int> tagIDs;
    if (!db) {
        SetErrorFromDb(db, outError);
        return tagIDs;
    }
    static constexpr const char* kSql = "SELECT TAG_ID FROM PATHS_TAGS WHERE PATH_ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() || stmt.bindInt(1, pathID) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return tagIDs;
    }
    while (stmt.step() == SQLITE_ROW) {
        tagIDs.insert(sqlite3_column_int(stmt.get(), 0));
    }
    return tagIDs;
}

inline bool RemoveTagFromTags(
    sqlite3* db,
    int tagID,
    std::string* outError = nullptr) {
    if (!db || tagID <= 0) {
        if (!db) {
            SetErrorFromDb(db, outError);
        }
        return false;
    }
    static constexpr const char* kSql = "DELETE FROM TAGS WHERE ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok() ||
        stmt.bindInt(1, tagID) != SQLITE_OK ||
        stmt.step() != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return false;
    }
    return true;
}

inline std::vector<int> GetRecentNotes(
    sqlite3* db,
    int type,
    int maxCount,
    std::string* outError = nullptr) {
    std::vector<int> pathIDs;
    if (maxCount < 5) {
        maxCount = 5;
    }
    if (!db || type < 0 || type > 2) {
        return pathIDs;
    }

    const char* sql = nullptr;
    switch (type) {
    case 0:
        sql = "SELECT NOTES.PATH_ID FROM NOTES "
              "JOIN PATHS ON NOTES.PATH_ID = PATHS.ID "
              "WHERE PATHS.TRASHED = 0 "
              "ORDER BY CREATE_TIME DESC LIMIT ?;";
        break;
    case 1:
        sql = "SELECT NOTES.PATH_ID FROM NOTES "
              "JOIN PATHS ON NOTES.PATH_ID = PATHS.ID "
              "WHERE PATHS.TRASHED = 0 "
              "ORDER BY MODIFY_TIME DESC LIMIT ?;";
        break;
    case 2:
        sql = "SELECT NOTES.PATH_ID FROM NOTES "
              "JOIN PATHS ON NOTES.PATH_ID = PATHS.ID "
              "WHERE PATHS.TRASHED = 0 "
              "ORDER BY ACCESS_TIME DESC LIMIT ?;";
        break;
    default:
        return pathIDs;
    }

    SqliteStmt stmt(db, sql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return pathIDs;
    }
    if (stmt.bindInt(1, maxCount) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return pathIDs;
    }
    pathIDs.reserve(static_cast<size_t>(maxCount));
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        pathIDs.push_back(sqlite3_column_int(stmt.get(), 0));
    }
    if (rc != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
    }
    return pathIDs;
}

inline std::string GetNoteTimestampUtc(
    sqlite3* db,
    int noteID,
    int type,
    std::string* outError = nullptr) {
    if (!db || noteID < 1 || type < 0 || type > 2) {
        return {};
    }

    const char* sql = nullptr;
    switch (type) {
    case 0: sql = "SELECT CREATE_TIME FROM NOTES WHERE ID = ?;"; break;
    case 1: sql = "SELECT MODIFY_TIME FROM NOTES WHERE ID = ?;"; break;
    case 2: sql = "SELECT ACCESS_TIME FROM NOTES WHERE ID = ?;"; break;
    default: return {};
    }

    SqliteStmt stmt(db, sql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return {};
    }
    if (stmt.bindInt(1, noteID) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return {};
    }
    int rc = stmt.step();
    if (rc == SQLITE_ROW) {
        const unsigned char* ts = sqlite3_column_text(stmt.get(), 0);
        const int tsLen = ts ? sqlite3_column_bytes(stmt.get(), 0) : 0;
        if (ts && tsLen > 0) {
            return std::string(reinterpret_cast<const char*>(ts), static_cast<size_t>(tsLen));
        }
        return {};
    }
    if (rc != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
    }
    return {};
}

inline NoteContentResult GetNoteContent(
    sqlite3* db,
    int noteID,
    std::string* outError = nullptr) {
    NoteContentResult result;
    if (!db || noteID <= 0) {
        return result;
    }

    static constexpr const char* kSql = "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return result;
    }
    if (stmt.bindInt(1, noteID) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return result;
    }
    if (stmt.step() == SQLITE_ROW) {
        result.found = true;
        const unsigned char* columnText = sqlite3_column_text(stmt.get(), 0);
        const int textBytes = columnText ? sqlite3_column_bytes(stmt.get(), 0) : 0;
        if (columnText && textBytes > 0) {
            result.contentUtf8.assign(reinterpret_cast<const char*>(columnText), static_cast<size_t>(textBytes));
        }
        const void* blobData = sqlite3_column_blob(stmt.get(), 1);
        const int totalBytes = sqlite3_column_bytes(stmt.get(), 1);
        result.styleData = DecodeStyleBlob(blobData, totalBytes);
    } else {
        SetErrorFromDb(db, outError);
    }
    return result;
}

inline std::string GetWebNoteUrl(
    sqlite3* db,
    int noteID,
    bool* outFound = nullptr,
    std::string* outError = nullptr) {
    if (outFound) {
        *outFound = false;
    }
    if (!db || noteID <= 0) {
        return {};
    }

    static constexpr const char* kSql = "SELECT URL FROM NOTES WHERE ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return {};
    }
    if (stmt.bindInt(1, noteID) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return {};
    }
    if (stmt.step() == SQLITE_ROW) {
        if (outFound) {
            *outFound = true;
        }
        const unsigned char* urlText = sqlite3_column_text(stmt.get(), 0);
        const int urlBytes = urlText ? sqlite3_column_bytes(stmt.get(), 0) : 0;
        if (urlText && urlBytes > 0) {
            return std::string(reinterpret_cast<const char*>(urlText), static_cast<size_t>(urlBytes));
        }
        return {};
    }
    SetErrorFromDb(db, outError);
    return {};
}

inline bool UpdateNodeOrderForParent(
    sqlite3* db,
    const std::vector<NodeOrderItem>& orders,
    std::string* outError = nullptr) {
    if (!db) {
        SetErrorFromDb(db, outError);
        return false;
    }
    static constexpr const char* kSql = "UPDATE PATHS SET NODE_ORDER = ? WHERE ID = ?;";
    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return false;
    }
    for (const auto& item : orders) {
        if (stmt.bindInt(1, item.order) != SQLITE_OK ||
            stmt.bindInt(2, item.pathId) != SQLITE_OK ||
            stmt.step() != SQLITE_DONE) {
            SetErrorFromDb(db, outError);
            return false;
        }
        stmt.reset();
    }
    return true;
}

inline bool LoadFolderNoteCards(
    sqlite3* db,
    int parentFolderId,
    std::unordered_map<int, FolderNoteCardRow>& outRows,
    std::string* outError = nullptr) {
    outRows.clear();
    if (!db) {
        SetErrorFromDb(db, outError);
        return false;
    }

    static constexpr const char* kSql =
        "SELECT p.ID, "
        "       substr(n.CONTENT, 1, " MAX_PREVIEW_FETCH_LEN_STR "), "
        "       n.MODIFY_TIME, "
        "       (SELECT GROUP_CONCAT(t.TAG_NAME, ', ') "
        "          FROM PATHS_TAGS pt "
        "          JOIN TAGS t ON pt.TAG_ID = t.ID "
        "         WHERE pt.PATH_ID = p.ID) AS TAGS "
        "FROM PATHS p "
        "LEFT JOIN NOTES n ON n.ID = p.NOTE_ID "
        "WHERE p.PARENT_ID = ? AND p.NOTE_ID != -1;";

    SqliteStmt stmt(db, kSql);
    if (!stmt.ok()) {
        SetErrorFromDb(db, outError);
        return false;
    }
    if (stmt.bindInt(1, parentFolderId) != SQLITE_OK) {
        SetErrorFromDb(db, outError);
        return false;
    }

    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const int pathID = sqlite3_column_int(stmt.get(), 0);
        const unsigned char* cCol = sqlite3_column_text(stmt.get(), 1);
        const int cLen = cCol ? sqlite3_column_bytes(stmt.get(), 1) : 0;
        const unsigned char* timeCol = sqlite3_column_text(stmt.get(), 2);
        const int timeLen = timeCol ? sqlite3_column_bytes(stmt.get(), 2) : 0;
        const unsigned char* tagsCol = sqlite3_column_text(stmt.get(), 3);
        const int tagsLen = tagsCol ? sqlite3_column_bytes(stmt.get(), 3) : 0;

        FolderNoteCardRow row;
        if (cCol && cLen > 0) {
            row.contentUtf8.assign(reinterpret_cast<const char*>(cCol), static_cast<size_t>(cLen));
        }
        if (timeCol && timeLen > 0) {
            row.modifyTimeUtc.assign(reinterpret_cast<const char*>(timeCol), static_cast<size_t>(timeLen));
        }
        if (tagsCol && tagsLen > 0 && tagsCol[0] != '\0') {
            row.tagsUtf8.assign(reinterpret_cast<const char*>(tagsCol), static_cast<size_t>(tagsLen));
        } else {
            row.tagsUtf8 = kNoTagsFallbackUtf8;
        }
        outRows.emplace(pathID, std::move(row));
    }

    if (rc != SQLITE_DONE) {
        SetErrorFromDb(db, outError);
        return false;
    }
    return true;
}

} // namespace TreeDbHelper
