#include "Fts5CharTokenizer.h"
#include "SQLdefs.h"
#include "SearchAndVersionHelper.h"
#include "StyleCodec.h"

#include <sqlite3.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

void ExpectTrue(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": expected true: " << expr << "\n";
        ++g_failures;
    }
}

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* expr, int line) {
    if (!(actual == expected)) {
        std::cerr << "[FAIL] line " << line << ": mismatch for " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) ExpectTrue((x), #x, __LINE__)
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b, __LINE__)

struct ScopedSqliteDb {
    sqlite3* db = nullptr;
    ~ScopedSqliteDb() {
        if (db) {
            sqlite3_close(db);
        }
    }
};

int ExecSql(sqlite3* db, const char* sql) {
    char* errMsg = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK && errMsg) {
        std::cerr << "[SQLITE ERROR] " << errMsg << "\n";
    }
    sqlite3_free(errMsg);
    return rc;
}

bool InitInMemorySchema(ScopedSqliteDb& holder) {
    if (sqlite3_open(":memory:", &holder.db) != SQLITE_OK) {
        return false;
    }
    if (ExecSql(holder.db, "PRAGMA foreign_keys = ON;") != SQLITE_OK) {
        return false;
    }
    char* errMsg = nullptr;
    int rc = register_char_tokenizer(holder.db, &errMsg);
    if (rc != SQLITE_OK) {
        if (errMsg) {
            std::cerr << "[TOKENIZER ERROR] " << errMsg << "\n";
            sqlite3_free(errMsg);
        }
        return false;
    }
    sqlite3_free(errMsg);

    const char* ddl[] = {
        SQLITE_CREATE_TABLE_PATHS,
        SQLITE_CREATE_TABLE_NOTES,
        SQLITE_CREATE_VIRTUAL_TABLE_NOTES_FTS,
        SQLITE_CREATE_TRIGGER_NOTES_AI,
        SQLITE_CREATE_TRIGGER_NOTES_AU,
        SQLITE_CREATE_TRIGGER_NOTES_AD,
    };
    for (const char* stmt : ddl) {
        if (ExecSql(holder.db, stmt) != SQLITE_OK) {
            return false;
        }
    }
    return true;
}

std::vector<int64_t> QueryFtsRowIds(sqlite3* db, const std::string& matchQuery, int* outStepRc = nullptr) {
    std::vector<int64_t> rowIds;
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(
        db,
        "SELECT rowid FROM NOTES_FTS WHERE NOTES_FTS MATCH ? ORDER BY rowid;",
        -1,
        &stmt,
        nullptr
    );
    if (rc != SQLITE_OK) {
        if (outStepRc) *outStepRc = rc;
        return rowIds;
    }
    rc = sqlite3_bind_text(stmt, 1, matchQuery.c_str(), static_cast<int>(matchQuery.size()), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        if (outStepRc) *outStepRc = rc;
        sqlite3_finalize(stmt);
        return rowIds;
    }
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        rowIds.push_back(sqlite3_column_int64(stmt, 0));
    }
    if (outStepRc) {
        *outStepRc = (rc == SQLITE_DONE) ? SQLITE_OK : rc;
    }
    sqlite3_finalize(stmt);
    return rowIds;
}

void TestFts5DeleteAndUpdateIntegrity() {
    ScopedSqliteDb holder;
    EXPECT_TRUE(InitInMemorySchema(holder));
    if (!holder.db) return;

    EXPECT_EQ(
        ExecSql(
            holder.db,
            "INSERT INTO PATHS(ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
            "VALUES(1, 'note1', -2, 0, 0, 0, 10, 0);"
        ),
        SQLITE_OK
    );
    EXPECT_EQ(
        ExecSql(
            holder.db,
            "INSERT INTO NOTES(ID, PATH_ID, CONTENT) VALUES(10, 1, 'hello world fts5');"
        ),
        SQLITE_OK
    );

    int queryRc = SQLITE_ERROR;
    auto hits = QueryFtsRowIds(holder.db, "\"hello\"", &queryRc);
    EXPECT_EQ(queryRc, SQLITE_OK);
    EXPECT_EQ(hits.size(), 1u);
    if (!hits.empty()) {
        EXPECT_EQ(hits[0], 10);
    }

    EXPECT_EQ(
        ExecSql(holder.db, "UPDATE NOTES SET CONTENT = 'updated content' WHERE ID = 10;"),
        SQLITE_OK
    );

    auto staleHits = QueryFtsRowIds(holder.db, "\"hello\"", &queryRc);
    EXPECT_EQ(queryRc, SQLITE_OK);
    EXPECT_TRUE(staleHits.empty());

    auto updatedHits = QueryFtsRowIds(holder.db, "\"updated\"", &queryRc);
    EXPECT_EQ(queryRc, SQLITE_OK);
    EXPECT_EQ(updatedHits.size(), 1u);
    if (!updatedHits.empty()) {
        EXPECT_EQ(updatedHits[0], 10);
    }

    // Cascade delete through PATHS -> NOTES -> TRIGGER_NOTES_AD
    EXPECT_EQ(ExecSql(holder.db, "DELETE FROM PATHS WHERE ID = 1;"), SQLITE_OK);

    auto postDeleteHits = QueryFtsRowIds(holder.db, "\"updated\"", &queryRc);
    EXPECT_EQ(queryRc, SQLITE_OK);
    EXPECT_TRUE(postDeleteHits.empty());

    EXPECT_EQ(
        ExecSql(holder.db, "INSERT INTO NOTES_FTS(NOTES_FTS) VALUES('integrity-check');"),
        SQLITE_OK
    );
}

void TestStyleV2RoundTripAndClamping() {
    const std::array<int, 6> styles = { 0, 40, 41, 42, 43, 44 };
    const std::array<int, 6> positions = { 0, 4095, 4096, 65536, 10000000, 0x0FFFFFFF };

    std::vector<uint32_t> encodedEntries;
    std::vector<std::pair<int, int>> expectedPairs;

    for (int style : styles) {
        for (int pos : positions) {
            uint32_t packed = CompressStyleInfo(style, pos);
            auto [decodedStyle, decodedPos] = DecompressStyleInfo(packed);
            EXPECT_EQ(decodedStyle, style);
            EXPECT_EQ(decodedPos, pos);
            encodedEntries.push_back(packed);
            expectedPairs.emplace_back(style, pos);
        }
    }

    // Negative positions clamp to 0
    for (int style : { 0, 40, 44 }) {
        uint32_t packedNeg = CompressStyleInfo(style, -5);
        auto [decodedStyle, decodedPos] = DecompressStyleInfo(packedNeg);
        EXPECT_EQ(decodedStyle, style);
        EXPECT_EQ(decodedPos, 0);
    }

    // Empty style list produces empty blob
    EXPECT_TRUE(EncodeStyleBlobV2({}).empty());

    // V2 blob serialization layout and round-trip decode
    std::vector<unsigned char> blob = EncodeStyleBlobV2(encodedEntries);
    EXPECT_EQ(blob.size(), sizeof(int32_t) * 2 + encodedEntries.size() * sizeof(uint32_t));

    int32_t headerMagic = 0;
    int32_t headerCount = 0;
    std::memcpy(&headerMagic, blob.data(), sizeof(int32_t));
    std::memcpy(&headerCount, blob.data() + sizeof(int32_t), sizeof(int32_t));
    EXPECT_EQ(headerMagic, STYLE_BLOB_V2_MAGIC);
    EXPECT_EQ(headerMagic, -2);
    EXPECT_EQ(headerCount, static_cast<int32_t>(encodedEntries.size()));

    std::vector<uint32_t> decoded = DecodeStyleBlob(blob.data(), static_cast<int>(blob.size()));
    EXPECT_EQ(decoded.size(), expectedPairs.size());
    for (size_t i = 0; i < decoded.size() && i < expectedPairs.size(); ++i) {
        auto [st, pos] = DecompressStyleInfo(decoded[i]);
        EXPECT_EQ(st, expectedPairs[i].first);
        EXPECT_EQ(pos, expectedPairs[i].second);
    }
}

void TestStyleV1FallbackAndBounds() {
    // Legacy V1 blob: [int32_t(2), uint16_t((1<<12)|100), uint16_t((2<<12)|4095)]
    const int32_t v1Count = 2;
    const uint16_t v1Entry0 = static_cast<uint16_t>((1u << 12) | 100u);
    const uint16_t v1Entry1 = static_cast<uint16_t>((2u << 12) | 4095u);

    std::vector<unsigned char> v1Blob(sizeof(int32_t) + sizeof(uint16_t) * 2);
    std::memcpy(v1Blob.data(), &v1Count, sizeof(int32_t));
    std::memcpy(v1Blob.data() + sizeof(int32_t), &v1Entry0, sizeof(uint16_t));
    std::memcpy(v1Blob.data() + sizeof(int32_t) + sizeof(uint16_t), &v1Entry1, sizeof(uint16_t));

    std::vector<uint32_t> decodedV1 = DecodeStyleBlob(v1Blob.data(), static_cast<int>(v1Blob.size()));
    EXPECT_EQ(decodedV1.size(), 2u);
    if (decodedV1.size() == 2u) {
        auto p0 = DecompressStyleInfo(decodedV1[0]);
        auto p1 = DecompressStyleInfo(decodedV1[1]);
        EXPECT_EQ(p0.first, 40);
        EXPECT_EQ(p0.second, 100);
        EXPECT_EQ(p1.first, 41);
        EXPECT_EQ(p1.second, 4095);
    }

    // Null / empty / too-small blobs
    EXPECT_TRUE(DecodeStyleBlob(nullptr, 16).empty());
    EXPECT_TRUE(DecodeStyleBlob(v1Blob.data(), 0).empty());
    EXPECT_TRUE(DecodeStyleBlob(v1Blob.data(), 3).empty());

    // V2 blob with totalBytes < 8
    std::vector<unsigned char> shortV2(7, 0);
    std::memcpy(shortV2.data(), &STYLE_BLOB_V2_MAGIC, sizeof(int32_t));
    EXPECT_TRUE(DecodeStyleBlob(shortV2.data(), static_cast<int>(shortV2.size())).empty());

    // V2 blob with negative elementCount
    std::vector<unsigned char> negCountV2(sizeof(int32_t) * 2 + sizeof(uint32_t), 0);
    const int32_t negCount = -3;
    std::memcpy(negCountV2.data(), &STYLE_BLOB_V2_MAGIC, sizeof(int32_t));
    std::memcpy(negCountV2.data() + sizeof(int32_t), &negCount, sizeof(int32_t));
    EXPECT_TRUE(DecodeStyleBlob(negCountV2.data(), static_cast<int>(negCountV2.size())).empty());

    // V2 blob with zero elementCount
    std::vector<unsigned char> zeroCountV2(sizeof(int32_t) * 2, 0);
    const int32_t zeroCount = 0;
    std::memcpy(zeroCountV2.data(), &STYLE_BLOB_V2_MAGIC, sizeof(int32_t));
    std::memcpy(zeroCountV2.data() + sizeof(int32_t), &zeroCount, sizeof(int32_t));
    EXPECT_TRUE(DecodeStyleBlob(zeroCountV2.data(), static_cast<int>(zeroCountV2.size())).empty());

    // V2 blob with elementCount * 4 > payloadBytes
    std::vector<unsigned char> truncatedV2(sizeof(int32_t) * 2 + sizeof(uint32_t), 0);
    const int32_t hugeCount = 5;
    std::memcpy(truncatedV2.data(), &STYLE_BLOB_V2_MAGIC, sizeof(int32_t));
    std::memcpy(truncatedV2.data() + sizeof(int32_t), &hugeCount, sizeof(int32_t));
    EXPECT_TRUE(DecodeStyleBlob(truncatedV2.data(), static_cast<int>(truncatedV2.size())).empty());

    // V1 blob with elementCount * 2 > payloadBytes
    std::vector<unsigned char> truncatedV1(sizeof(int32_t) + sizeof(uint16_t), 0);
    const int32_t v1TooMany = 3;
    std::memcpy(truncatedV1.data(), &v1TooMany, sizeof(int32_t));
    EXPECT_TRUE(DecodeStyleBlob(truncatedV1.data(), static_cast<int>(truncatedV1.size())).empty());

    // Unknown negative magic header
    std::vector<unsigned char> unknownMagic(sizeof(int32_t) * 2, 0);
    const int32_t badMagic = -99;
    std::memcpy(unknownMagic.data(), &badMagic, sizeof(int32_t));
    EXPECT_TRUE(DecodeStyleBlob(unknownMagic.data(), static_cast<int>(unknownMagic.size())).empty());
}

void TestFts5QueryEscapingAndExecution() {
    const std::string escaped = BuildFts5QueryUtf8("foo \"bar\" NOT baz-1");
    EXPECT_EQ(escaped, "\"foo\" \"\"\"bar\"\"\" \"NOT\" \"baz-1\"");
    EXPECT_EQ(BuildFts5QueryUtf8("   \t\r\n  "), "");

    // UTF-8 multibyte text preserved without splitting bytes
    const std::string utf8Query = BuildFts5QueryUtf8("\xE4\xB8\xAD\xE6\x96\x87 \xE6\xB5\x8B\xE8\xAF\x95");
    EXPECT_EQ(utf8Query, "\"\xE4\xB8\xAD\xE6\x96\x87\" \"\xE6\xB5\x8B\xE8\xAF\x95\"");

    ScopedSqliteDb holder;
    EXPECT_TRUE(InitInMemorySchema(holder));
    if (!holder.db) return;

    EXPECT_EQ(
        ExecSql(
            holder.db,
            "INSERT INTO PATHS(ID, NAME, PARENT_ID, TYPE, NODE_ORDER, STATEICON, NOTE_ID, TRASHED) "
            "VALUES(2, 'note2', -2, 0, 0, 0, 20, 0);"
        ),
        SQLITE_OK
    );
    EXPECT_EQ(
        ExecSql(
            holder.db,
            "INSERT INTO NOTES(ID, PATH_ID, CONTENT) "
            "VALUES(20, 2, 'foo \"bar\" NOT baz-1 \xE4\xB8\xAD\xE6\x96\x87 \xE6\xB5\x8B\xE8\xAF\x95');"
        ),
        SQLITE_OK
    );

    int rc = SQLITE_ERROR;
    auto specialHits = QueryFtsRowIds(holder.db, escaped, &rc);
    EXPECT_EQ(rc, SQLITE_OK);
    EXPECT_EQ(specialHits.size(), 1u);
    if (!specialHits.empty()) {
        EXPECT_EQ(specialHits[0], 20);
    }

    auto utf8Hits = QueryFtsRowIds(holder.db, utf8Query, &rc);
    EXPECT_EQ(rc, SQLITE_OK);
    EXPECT_EQ(utf8Hits.size(), 1u);
    if (!utf8Hits.empty()) {
        EXPECT_EQ(utf8Hits[0], 20);
    }
}

void TestCompareSemVer() {
    EXPECT_EQ(CompareSemVerUtf8("v2.0.10", "2.0.9"), 1);
    EXPECT_EQ(CompareSemVerUtf8("V2.0.21", "2.0.21"), 0);
    EXPECT_EQ(CompareSemVerUtf8("2.0.9", "2.0.19"), -1);
    EXPECT_EQ(CompareSemVerUtf8("2.1.0-beta", "2.0.99"), 1);
    EXPECT_EQ(CompareSemVerUtf8("  v2.0.10 \t\n", "2.0.10"), 0);
    EXPECT_EQ(CompareSemVerUtf8("2.0", "2.0.0"), 0);
}

} // namespace

int main() {
    TestFts5DeleteAndUpdateIntegrity();
    TestStyleV2RoundTripAndClamping();
    TestStyleV1FallbackAndBounds();
    TestFts5QueryEscapingAndExecution();
    TestCompareSemVer();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All FTS5 and Style V2 regression tests passed.\n";
    return EXIT_SUCCESS;
}
