#include "../ExportNoteReader.h"
#include "../SQLdefs.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct TraceStats {
    int beginCount = 0;
    int commitCount = 0;
    int selectCount = 0;
    bool sawStyleData = false;
};

int SqlTraceCallback(unsigned mask, void* ctx, void* p, void* x) {
    auto* stats = static_cast<TraceStats*>(ctx);
    if (mask == SQLITE_TRACE_STMT && x != nullptr) {
        const char* sql = static_cast<const char*>(x);
        std::string s(sql);
        if (s.find("BEGIN") != std::string::npos) {
            ++stats->beginCount;
        } else if (s.find("COMMIT") != std::string::npos) {
            ++stats->commitCount;
        } else if (s.find("SELECT") != std::string::npos) {
            ++stats->selectCount;
        }
        if (s.find("STYLEDATA") != std::string::npos) {
            stats->sawStyleData = true;
        }
    }
    (void)p;
    return 0;
}

sqlite3* CreateTestDatabase() {
    sqlite3* db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(sqlite3_exec(db, SQLITE_CREATE_TABLE_PATHS, nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(sqlite3_exec(db, SQLITE_CREATE_TABLE_NOTES, nullptr, nullptr, nullptr) == SQLITE_OK);

    const char* insertSql = "INSERT INTO NOTES (ID, PATH_ID, CONTENT, STYLEDATA) VALUES (?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    assert(sqlite3_prepare_v2(db, insertSql, -1, &stmt, nullptr) == SQLITE_OK);

    // Large dummy STYLEDATA blob (64 KB) to ensure it is present in DB but omitted during export
    std::vector<uint8_t> dummyStyle(65536, 0xAB);

    auto insertRow = [&](int id, const char* content) {
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
        assert(sqlite3_bind_int(stmt, 1, id) == SQLITE_OK);
        assert(sqlite3_bind_int(stmt, 2, id) == SQLITE_OK);
        if (content) {
            assert(sqlite3_bind_text(stmt, 3, content, -1, SQLITE_TRANSIENT) == SQLITE_OK);
        } else {
            assert(sqlite3_bind_null(stmt, 3) == SQLITE_OK);
        }
        assert(sqlite3_bind_blob(stmt, 4, dummyStyle.data(), static_cast<int>(dummyStyle.size()), SQLITE_STATIC) == SQLITE_OK);
        assert(sqlite3_step(stmt) == SQLITE_DONE);
    };

    insertRow(1, "Hello plain text export");
    insertRow(2, "中文测试内容\n第二行内容");
    insertRow(3, "");
    insertRow(4, nullptr);
    sqlite3_finalize(stmt);
    return db;
}

void TestPlainTextExportSessionBasicsAndTrace() {
    sqlite3* db = CreateTestDatabase();
    TraceStats stats;
    sqlite3_trace_v2(db, SQLITE_TRACE_STMT, SqlTraceCallback, &stats);

    assert(sqlite3_get_autocommit(db) != 0);
    {
        PlainTextExportSession session(db);
        assert(session.IsValid());
        assert(session.StartedTransaction());
        assert(sqlite3_get_autocommit(db) == 0);

        std::string content;
        assert(session.ReadNoteContentUtf8(1, content));
        assert(content == "Hello plain text export");

        assert(session.ReadNoteContentUtf8(2, content));
        assert(content == "中文测试内容\n第二行内容");

        assert(session.ReadNoteContentUtf8(3, content));
        assert(content.empty());

        assert(session.ReadNoteContentUtf8(4, content));
        assert(content.empty());

        // Missing ID returns false and clears output
        content = "stale";
        assert(!session.ReadNoteContentUtf8(999, content));
        assert(content.empty());

        // Invalid noteId (-1) returns false without querying
        content = "stale";
        assert(!session.ReadNoteContentUtf8(-1, content));
        assert(content.empty());
    }
    assert(sqlite3_get_autocommit(db) != 0);

    // Exactly one BEGIN and one COMMIT for the entire export session, and never queried STYLEDATA
    assert(stats.beginCount == 1);
    assert(stats.commitCount == 1);
    assert(stats.selectCount == 5); // IDs 1, 2, 3, 4, 999 (skipped -1)
    assert(!stats.sawStyleData);

    sqlite3_close(db);
}

void TestExistingTransactionAndNullDbSafety() {
    // Null DB is safe no-op
    {
        PlainTextExportSession nullSession(nullptr);
        assert(!nullSession.IsValid());
        assert(!nullSession.StartedTransaction());
        std::string content = "stale";
        assert(!nullSession.ReadNoteContentUtf8(1, content));
        assert(content.empty());
    }

    // Existing outer transaction is not prematurely committed
    sqlite3* db = CreateTestDatabase();
    assert(sqlite3_exec(db, "BEGIN DEFERRED;", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(sqlite3_get_autocommit(db) == 0);
    {
        PlainTextExportSession session(db);
        assert(session.IsValid());
        assert(!session.StartedTransaction());
        std::string content;
        assert(session.ReadNoteContentUtf8(1, content));
        assert(content == "Hello plain text export");
    }
    assert(sqlite3_get_autocommit(db) == 0);
    assert(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(sqlite3_get_autocommit(db) != 0);
    sqlite3_close(db);
}

} // namespace

int main() {
    TestPlainTextExportSessionBasicsAndTrace();
    TestExistingTransactionAndNullDbSafety();
    std::cout << "All PlainTextExportSession tests passed!\n";
    return 0;
}
