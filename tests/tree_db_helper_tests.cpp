#include "SQLdefs.h"
#include "StyleCodec.h"
#include "TreeDbHelper.h"

#include <sqlite3.h>

#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

struct ScopedDb {
    sqlite3* db = nullptr;
    ~ScopedDb() {
        if (db) {
            sqlite3_close(db);
        }
    }
};

void ExecSql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQLite error: " << (err ? err : sqlite3_errmsg(db)) << "\n";
        sqlite3_free(err);
        assert(false);
    }
    sqlite3_free(err);
}

void InitSchema(ScopedDb& holder) {
    assert(sqlite3_open(":memory:", &holder.db) == SQLITE_OK);
    ExecSql(holder.db, "PRAGMA foreign_keys = ON;");
    ExecSql(holder.db, SQLITE_CREATE_TABLE_PATHS);
    ExecSql(holder.db, SQLITE_CREATE_TABLE_NOTES);
    ExecSql(holder.db, SQLITE_NOTES_ADD_URL);
    ExecSql(holder.db, SQLITE_CREATE_TABLE_TAGS);
    ExecSql(holder.db, SQLITE_CREATE_TABLE_PATHS_TAGS);
}

int QueryInt(sqlite3* db, const char* sql, int arg) {
    SqliteStmt stmt(db, sql);
    assert(stmt.ok());
    assert(stmt.bindInt(1, arg) == SQLITE_OK);
    assert(stmt.step() == SQLITE_ROW);
    return sqlite3_column_int(stmt.get(), 0);
}

void TestPathAndNoteCrud() {
    ScopedDb holder;
    InitSchema(holder);
    sqlite3* db = holder.db;

    std::string err;
    const long long folderId = TreeDbHelper::AppendNewRecordToPaths(db, "Work", -2, 1, 0, 1, -1, 0, &err);
    assert(folderId > 0);
    assert(err.empty());

    const long long pathId = TreeDbHelper::AppendNewRecordToPaths(db, "Design Doc", static_cast<int>(folderId), 0, 0, 0, -1, 0, &err);
    assert(pathId > 0);

    const long long noteId = TreeDbHelper::AppendNewRecordToNotes(db, "Hello UTF-8 笔记", static_cast<int>(pathId), "https://example.com/doc", &err);
    assert(noteId > 0);
    assert(TreeDbHelper::UpdatePathNoteId(db, static_cast<int>(pathId), static_cast<int>(noteId), &err));
    assert(QueryInt(db, "SELECT NOTE_ID FROM PATHS WHERE ID = ?;", static_cast<int>(pathId)) == static_cast<int>(noteId));

    // UpdateStateIcon
    assert(TreeDbHelper::UpdateStateIcon(db, static_cast<int>(pathId), 0x80 | (2 << 4) | 5, &err));
    assert(QueryInt(db, "SELECT STATEICON FROM PATHS WHERE ID = ?;", static_cast<int>(pathId)) == (0x80 | (2 << 4) | 5));

    // GetWebNoteUrl
    bool foundUrl = false;
    const std::string url = TreeDbHelper::GetWebNoteUrl(db, static_cast<int>(noteId), &foundUrl, &err);
    assert(foundUrl);
    assert(url == "https://example.com/doc");

    // GetWebNoteUrl for missing note
    bool foundMissing = true;
    const std::string missingUrl = TreeDbHelper::GetWebNoteUrl(db, 99999, &foundMissing, &err);
    assert(!foundMissing);
    assert(missingUrl.empty());

    // GetNoteContent with V2 style blob
    const std::vector<uint32_t> expectedStyles = {
        CompressStyleInfo(40, 0),
        CompressStyleInfo(0, 5),
        CompressStyleInfo(41, 10)
    };
    const auto styleBlob = EncodeStyleBlobV2(expectedStyles);
    {
        SqliteStmt stmt(db, "UPDATE NOTES SET STYLEDATA = ? WHERE ID = ?;");
        assert(stmt.ok());
        assert(stmt.bindBlob(1, styleBlob.data(), static_cast<int>(styleBlob.size())) == SQLITE_OK);
        assert(stmt.bindInt(2, static_cast<int>(noteId)) == SQLITE_OK);
        assert(stmt.step() == SQLITE_DONE);
    }

    auto contentRes = TreeDbHelper::GetNoteContent(db, static_cast<int>(noteId), &err);
    assert(contentRes.found);
    assert(contentRes.contentUtf8 == "Hello UTF-8 笔记");
    assert(contentRes.styleData == expectedStyles);

    // GetNoteContent for missing note
    auto missingContent = TreeDbHelper::GetNoteContent(db, 99999, &err);
    assert(!missingContent.found);
    assert(missingContent.contentUtf8.empty());
    assert(missingContent.styleData.empty());

    // GetNoteTimestampUtc
    ExecSql(db, "UPDATE NOTES SET CREATE_TIME='2025-01-01 01:02:03', MODIFY_TIME='2025-02-02 04:05:06', ACCESS_TIME='2025-03-03 07:08:09';");
    assert(TreeDbHelper::GetNoteTimestampUtc(db, static_cast<int>(noteId), 0) == "2025-01-01 01:02:03");
    assert(TreeDbHelper::GetNoteTimestampUtc(db, static_cast<int>(noteId), 1) == "2025-02-02 04:05:06");
    assert(TreeDbHelper::GetNoteTimestampUtc(db, static_cast<int>(noteId), 2) == "2025-03-03 07:08:09");
    assert(TreeDbHelper::GetNoteTimestampUtc(db, static_cast<int>(noteId), 3).empty());
    assert(TreeDbHelper::GetNoteTimestampUtc(db, 0, 0).empty());
}

void TestTagsCrud() {
    ScopedDb holder;
    InitSchema(holder);
    sqlite3* db = holder.db;

    const int pathId = static_cast<int>(TreeDbHelper::AppendNewRecordToPaths(db, "Tagged Note", -2, 0, 0, 0, -1));
    assert(pathId > 0);

    // Empty tags fallback
    assert(TreeDbHelper::GetNoteTags(db, pathId) == TreeDbHelper::kNoTagsFallbackUtf8);
    assert(TreeDbHelper::GetNoteTagNames(db, pathId).empty());
    assert(TreeDbHelper::GetNoteTagList(db, pathId).empty());

    const int tag1 = TreeDbHelper::AddNewTag(db, "C++");
    const int tag2 = TreeDbHelper::AddNewTag(db, "SQLite");
    assert(tag1 > 0 && tag2 > 0);

    // Duplicate tag fails due to UNIQUE constraint
    std::string dupErr;
    assert(TreeDbHelper::AddNewTag(db, "C++", &dupErr) == -1);
    assert(!dupErr.empty());

    assert(TreeDbHelper::AddTagForNote(db, pathId, tag1));
    assert(TreeDbHelper::AddTagForNote(db, pathId, tag2));
    // Re-adding is idempotent (INSERT OR IGNORE)
    assert(TreeDbHelper::AddTagForNote(db, pathId, tag1));

    const auto tagList = TreeDbHelper::GetNoteTagList(db, pathId);
    assert(tagList.size() == 2);
    assert(tagList.count(tag1) == 1);
    assert(tagList.count(tag2) == 1);

    const auto tagNames = TreeDbHelper::GetNoteTagNames(db, pathId);
    assert(tagNames.size() == 2);
    assert(tagNames[0] == "C++");
    assert(tagNames[1] == "SQLite");

    const std::string joined = TreeDbHelper::GetNoteTags(db, pathId);
    assert(joined == "C++, SQLite" || joined == "SQLite, C++");

    // Remove one tag from note
    assert(TreeDbHelper::RemoveTagForNote(db, pathId, tag1));
    assert(TreeDbHelper::GetNoteTagList(db, pathId) == std::unordered_set<int>({ tag2 }));
    assert(TreeDbHelper::GetNoteTags(db, pathId) == "SQLite");

    // Remove tag globally (cascades PATHS_TAGS)
    assert(TreeDbHelper::RemoveTagFromTags(db, tag2));
    assert(TreeDbHelper::GetNoteTagList(db, pathId).empty());
    assert(TreeDbHelper::GetNoteTags(db, pathId) == TreeDbHelper::kNoTagsFallbackUtf8);
}

void TestRecentNotesAndOrderAndFolderCards() {
    ScopedDb holder;
    InitSchema(holder);
    sqlite3* db = holder.db;

    const int folderId = static_cast<int>(TreeDbHelper::AppendNewRecordToPaths(db, "Folder", -2, 1, 0, 1, -1));
    const int subFolderId = static_cast<int>(TreeDbHelper::AppendNewRecordToPaths(db, "SubFolder", folderId, 1, 0, 1, -1));
    assert(folderId > 0 && subFolderId > 0);

    std::vector<int> activePathIds;
    for (int i = 1; i <= 6; ++i) {
        const int pId = static_cast<int>(TreeDbHelper::AppendNewRecordToPaths(
            db, "Note " + std::to_string(i), folderId, 0, i, 0, -1, 0));
        const int nId = static_cast<int>(TreeDbHelper::AppendNewRecordToNotes(
            db, "Content " + std::to_string(i), pId, ""));
        assert(TreeDbHelper::UpdatePathNoteId(db, pId, nId));
        activePathIds.push_back(pId);

        SqliteStmt ts(db, "UPDATE NOTES SET CREATE_TIME=?, MODIFY_TIME=?, ACCESS_TIME=? WHERE ID=?;");
        assert(ts.ok());
        const std::string cTime = "2025-01-0" + std::to_string(i) + " 10:00:00";
        const std::string mTime = "2025-02-0" + std::to_string(7 - i) + " 10:00:00";
        const std::string aTime = "2025-03-0" + std::to_string(i) + " 10:00:00";
        assert(ts.bindText(1, cTime.c_str()) == SQLITE_OK);
        assert(ts.bindText(2, mTime.c_str()) == SQLITE_OK);
        assert(ts.bindText(3, aTime.c_str()) == SQLITE_OK);
        assert(ts.bindInt(4, nId) == SQLITE_OK);
        assert(ts.step() == SQLITE_DONE);
    }

    // Add a trashed note with newest timestamp; must be excluded from GetRecentNotes
    const int trashedPathId = static_cast<int>(TreeDbHelper::AppendNewRecordToPaths(db, "Trashed", -3, 0, 0, 0, -1, 1));
    const int trashedNoteId = static_cast<int>(TreeDbHelper::AppendNewRecordToNotes(db, "Trash body", trashedPathId, ""));
    assert(TreeDbHelper::UpdatePathNoteId(db, trashedPathId, trashedNoteId));
    {
        SqliteStmt ts(db, "UPDATE NOTES SET CREATE_TIME='2026-12-31 23:59:59', MODIFY_TIME='2026-12-31 23:59:59', ACCESS_TIME='2026-12-31 23:59:59' WHERE ID=?;");
        assert(ts.ok() && ts.bindInt(1, trashedNoteId) == SQLITE_OK && ts.step() == SQLITE_DONE);
    }

    // maxCount < 5 clamps to 5
    const auto recentCreated = TreeDbHelper::GetRecentNotes(db, 0, 2);
    assert(recentCreated.size() == 5);
    assert(recentCreated[0] == activePathIds[5]);
    assert(recentCreated[4] == activePathIds[1]);

    const auto recentModified = TreeDbHelper::GetRecentNotes(db, 1, 6);
    assert(recentModified.size() == 6);
    assert(recentModified[0] == activePathIds[0]);
    assert(recentModified[5] == activePathIds[5]);

    const auto recentAccessed = TreeDbHelper::GetRecentNotes(db, 2, 5);
    assert(recentAccessed.size() == 5);
    assert(recentAccessed[0] == activePathIds[5]);

    // UpdateNodeOrderForParent
    std::vector<TreeDbHelper::NodeOrderItem> orders = {
        { activePathIds[2], 0 },
        { activePathIds[0], 1 },
        { activePathIds[1], 2 }
    };
    assert(TreeDbHelper::UpdateNodeOrderForParent(db, orders));
    assert(QueryInt(db, "SELECT NODE_ORDER FROM PATHS WHERE ID = ?;", activePathIds[2]) == 0);
    assert(QueryInt(db, "SELECT NODE_ORDER FROM PATHS WHERE ID = ?;", activePathIds[0]) == 1);
    assert(QueryInt(db, "SELECT NODE_ORDER FROM PATHS WHERE ID = ?;", activePathIds[1]) == 2);

    // LoadFolderNoteCards
    const int tagId = TreeDbHelper::AddNewTag(db, "Pinned");
    assert(TreeDbHelper::AddTagForNote(db, activePathIds[0], tagId));

    std::unordered_map<int, TreeDbHelper::FolderNoteCardRow> rows;
    assert(TreeDbHelper::LoadFolderNoteCards(db, folderId, rows));
    // Must include all 6 notes and exclude subFolderId (NOTE_ID == -1)
    assert(rows.size() == 6);
    assert(rows.count(subFolderId) == 0);
    assert(rows[activePathIds[0]].contentUtf8 == "Content 1");
    assert(rows[activePathIds[0]].tagsUtf8 == "Pinned");
    assert(rows[activePathIds[0]].modifyTimeUtc == "2025-02-06 10:00:00");
    assert(rows[activePathIds[1]].tagsUtf8 == TreeDbHelper::kNoTagsFallbackUtf8);
}

void TestNullDbSafety() {
    std::string err;
    assert(TreeDbHelper::AppendNewRecordToPaths(nullptr, "x", -2, 0, 0, 0, -1, 0, &err) == -1);
    assert(!err.empty());
    assert(TreeDbHelper::AppendNewRecordToNotes(nullptr, "x", 1, "", &err) == -1);
    assert(!TreeDbHelper::UpdatePathNoteId(nullptr, 1, 1, &err));
    assert(!TreeDbHelper::UpdateStateIcon(nullptr, 1, 0, &err));
    assert(!TreeDbHelper::AddTagForNote(nullptr, 1, 1, &err));
    assert(!TreeDbHelper::RemoveTagForNote(nullptr, 1, 1, &err));
    assert(TreeDbHelper::AddNewTag(nullptr, "x", &err) == -1);
    assert(TreeDbHelper::GetNoteTags(nullptr, 1, &err) == TreeDbHelper::kNoTagsFallbackUtf8);
    assert(TreeDbHelper::GetNoteTagNames(nullptr, 1, &err).empty());
    assert(TreeDbHelper::GetNoteTagList(nullptr, 1, &err).empty());
    assert(!TreeDbHelper::RemoveTagFromTags(nullptr, 1, &err));
    assert(TreeDbHelper::GetRecentNotes(nullptr, 0, 5, &err).empty());
    assert(TreeDbHelper::GetNoteTimestampUtc(nullptr, 1, 0, &err).empty());
    assert(!TreeDbHelper::GetNoteContent(nullptr, 1, &err).found);
    assert(TreeDbHelper::GetWebNoteUrl(nullptr, 1, nullptr, &err).empty());
    assert(!TreeDbHelper::UpdateNodeOrderForParent(nullptr, {}, &err));
    std::unordered_map<int, TreeDbHelper::FolderNoteCardRow> rows;
    assert(!TreeDbHelper::LoadFolderNoteCards(nullptr, -2, rows, &err));
}

} // namespace

int main() {
    TestPathAndNoteCrud();
    TestTagsCrud();
    TestRecentNotesAndOrderAndFolderCards();
    TestNullDbSafety();
    std::cout << "All TreeDbHelper tests passed.\n";
    return 0;
}
