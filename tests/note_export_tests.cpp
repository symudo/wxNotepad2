#include "../NoteExportHelper.h"
#include "../ExportSerializer.h"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

#define REQUIRE(cond)                                                                           \
    do {                                                                                        \
        if (!(cond)) {                                                                          \
            std::cerr << "Assertion failed: " #cond " at " << __FILE__ << ":" << __LINE__      \
                      << std::endl;                                                             \
            std::exit(1);                                                                       \
        }                                                                                       \
    } while (false)

#define REQUIRE_EQ(actual, expected)                                                            \
    do {                                                                                        \
        const auto actualVal_ = (actual);                                                       \
        const auto expectedVal_ = (expected);                                                   \
        if (!(actualVal_ == expectedVal_)) {                                                    \
            std::cerr << "Assertion failed: " #actual " == " #expected " (actual="              \
                      << actualVal_ << ", expected=" << expectedVal_ << ") at " << __FILE__     \
                      << ":" << __LINE__ << std::endl;                                          \
            std::exit(1);                                                                       \
        }                                                                                       \
    } while (false)

namespace fs = std::filesystem;

namespace {

struct AuthorizerStats {
    int selectPrepareCount = 0;
    int contentColumnPrepareCount = 0;
    int styleDataColumnPrepareCount = 0;
    int urlColumnPrepareCount = 0;
    int createTimeColumnPrepareCount = 0;
    int modifyTimeColumnPrepareCount = 0;
    int tagNameColumnPrepareCount = 0;
    int transactionBeginCount = 0;
    int transactionEndCount = 0;
};

int ExportAuthorizer(
    void* userData,
    int actionCode,
    const char* arg1,
    const char* arg2,
    const char* /*dbName*/,
    const char* /*triggerName*/)
{
    auto* stats = static_cast<AuthorizerStats*>(userData);
    if (!stats) {
        return SQLITE_OK;
    }
    if (actionCode == SQLITE_SELECT) {
        ++stats->selectPrepareCount;
    } else if (actionCode == SQLITE_READ && arg1 && arg2) {
        if (std::strcmp(arg1, "NOTES") == 0) {
            if (std::strcmp(arg2, "CONTENT") == 0) {
                ++stats->contentColumnPrepareCount;
            } else if (std::strcmp(arg2, "STYLEDATA") == 0) {
                ++stats->styleDataColumnPrepareCount;
            } else if (std::strcmp(arg2, "URL") == 0) {
                ++stats->urlColumnPrepareCount;
            } else if (std::strcmp(arg2, "CREATE_TIME") == 0) {
                ++stats->createTimeColumnPrepareCount;
            } else if (std::strcmp(arg2, "MODIFY_TIME") == 0) {
                ++stats->modifyTimeColumnPrepareCount;
            }
        } else if (std::strcmp(arg1, "TAGS") == 0 && std::strcmp(arg2, "TAG_NAME") == 0) {
            ++stats->tagNameColumnPrepareCount;
        }
    } else if (actionCode == SQLITE_TRANSACTION && arg1) {
        if (std::strcmp(arg1, "BEGIN") == 0) {
            ++stats->transactionBeginCount;
        } else if (std::strcmp(arg1, "COMMIT") == 0 || std::strcmp(arg1, "ROLLBACK") == 0) {
            ++stats->transactionEndCount;
        }
    }
    return SQLITE_OK;
}

struct TreeNode {
    std::wstring name;
    bool isFolder = false;
    int noteID = -1;
    std::vector<TreeNode> children;
};

std::string ReadAllBytes(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    REQUIRE(ifs.is_open());
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool WriteAllBytes(const fs::path& path, const char* data, size_t len) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    if (data != nullptr && len > 0) {
        ofs.write(data, static_cast<std::streamsize>(len));
        if (!ofs.good()) {
            return false;
        }
    }
    return true;
}

bool PathExistsOnDisk(
    const fs::path& baseDir,
    const std::wstring& candidateName,
    bool isFolder,
    std::wstring_view ext = L"txt")
{
    std::wstring fileName = candidateName;
    if (!isFolder && !ext.empty()) {
        fileName.push_back(L'.');
        fileName.append(ext);
    }
    fs::path candidate = baseDir / fileName;
    std::error_code ec;
    return fs::exists(candidate, ec);
}

// Baseline deduplication mirroring the original SanitizeAndGetUniqueName filesystem loop.
std::wstring BaselineSanitizeAndGetUniqueName(
    const fs::path& baseDir,
    std::wstring_view originalName,
    bool isFolder,
    size_t* probeCount = nullptr)
{
    const std::wstring cleanedName = SanitizeExportFileName(originalName);
    std::wstring finalName = cleanedName;
    int counter = 1;
    while (true) {
        if (probeCount) {
            ++(*probeCount);
        }
        if (!PathExistsOnDisk(baseDir, finalName, isFolder)) {
            return finalName;
        }
        finalName = cleanedName + L"(" + std::to_wstring(counter++) + L")";
    }
}

// Baseline export mirroring original MyTreeCtrl::RecursiveExportNode + ExportNode + GetNoteContent.
void BaselineExportTree(
    sqlite3* db,
    const fs::path& currentBaseDir,
    const TreeNode& node,
    size_t* diskProbeCount = nullptr)
{
    if (node.isFolder) {
        const std::wstring uniqueDirName =
            BaselineSanitizeAndGetUniqueName(currentBaseDir, node.name, true, diskProbeCount);
        const fs::path currentFullPath = currentBaseDir / uniqueDirName;
        fs::create_directories(currentFullPath);
        for (const auto& child : node.children) {
            BaselineExportTree(db, currentFullPath, child, diskProbeCount);
        }
        return;
    }

    std::string content;
    std::vector<uint32_t> discardedStyleData;
    if (node.noteID != -1) {
        sqlite3_stmt* stmt = nullptr;
        const char* sql = "SELECT CONTENT, STYLEDATA FROM NOTES WHERE ID = ?;";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_bind_int(stmt, 1, node.noteID) == SQLITE_OK &&
                sqlite3_step(stmt) == SQLITE_ROW) {
                const unsigned char* columnText = sqlite3_column_text(stmt, 0);
                if (columnText) {
                    content.assign(reinterpret_cast<const char*>(columnText));
                }
                const void* blobData = sqlite3_column_blob(stmt, 1);
                const int totalBytes = sqlite3_column_bytes(stmt, 1);
                if (blobData && totalBytes >= static_cast<int>(sizeof(int32_t) * 2)) {
                    const auto* bytes = static_cast<const unsigned char*>(blobData);
                    int32_t header = 0;
                    int32_t elementCount = 0;
                    std::memcpy(&header, bytes, sizeof(int32_t));
                    std::memcpy(&elementCount, bytes + sizeof(int32_t), sizeof(int32_t));
                    const size_t payloadBytes = static_cast<size_t>(totalBytes) - sizeof(int32_t) * 2;
                    if (elementCount > 0 && static_cast<size_t>(elementCount) * sizeof(uint32_t) <= payloadBytes) {
                        discardedStyleData.resize(static_cast<size_t>(elementCount));
                        std::memcpy(
                            discardedStyleData.data(),
                            bytes + sizeof(int32_t) * 2,
                            static_cast<size_t>(elementCount) * sizeof(uint32_t));
                    }
                }
            }
            sqlite3_finalize(stmt);
        }
    }

    const std::wstring safeName =
        BaselineSanitizeAndGetUniqueName(currentBaseDir, node.name, false, diskProbeCount);
    const fs::path fullFilePath = currentBaseDir / (safeName + L".txt");
    const size_t len = content.empty() ? 0 : std::strlen(content.c_str());
    WriteAllBytes(fullFilePath, content.c_str(), len);
}

void OptimizedExportNodeRecursive(
    const fs::path& currentBaseDir,
    const TreeNode& node,
    NoteExportSession& session,
    std::unordered_set<std::wstring>& usedNames,
    size_t* diskProbeCount,
    std::vector<std::string>* errorLog)
{
    if (node.isFolder) {
        const std::wstring uniqueDirName = MakeUniqueExportName(
            node.name,
            true,
            usedNames,
            [&](const std::wstring& candidateName, bool isFolder) {
                if (diskProbeCount) {
                    ++(*diskProbeCount);
                }
                return PathExistsOnDisk(currentBaseDir, candidateName, isFolder);
            });
        const fs::path currentFullPath = currentBaseDir / uniqueDirName;
        fs::create_directories(currentFullPath);

        std::unordered_set<std::wstring> childUsedNames;
        for (const auto& child : node.children) {
            OptimizedExportNodeRecursive(
                currentFullPath, child, session, childUsedNames, diskProbeCount, errorLog);
        }
        return;
    }

    std::string errMsg;
    auto contentView = session.FetchNoteContent(node.noteID, &errMsg);
    if (contentView.Status() == NoteExportSession::FetchStatus::BindFailed ||
        contentView.Status() == NoteExportSession::FetchStatus::QueryFailed) {
        if (errorLog) {
            errorLog->push_back(errMsg);
        }
    }

    const std::wstring safeName = MakeUniqueExportName(
        node.name,
        false,
        usedNames,
        [&](const std::wstring& candidateName, bool isFolder) {
            if (diskProbeCount) {
                ++(*diskProbeCount);
            }
            return PathExistsOnDisk(currentBaseDir, candidateName, isFolder);
        });
    const fs::path fullFilePath = currentBaseDir / (safeName + L".txt");
    if (!WriteAllBytes(fullFilePath, contentView.Data(), contentView.Size())) {
        if (errorLog) {
            errorLog->push_back("Failed to open/write file");
        }
    }
}

void OptimizedExportTree(
    sqlite3* db,
    const fs::path& currentBaseDir,
    const TreeNode& root,
    size_t* diskProbeCount = nullptr,
    std::vector<std::string>* errorLog = nullptr)
{
    NoteExportSession session;
    std::string errMsg;
    const auto status = session.Begin(db, &errMsg);
    REQUIRE(status == NoteExportSession::InitStatus::Ok);

    std::unordered_set<std::wstring> rootUsedNames;
    OptimizedExportNodeRecursive(currentBaseDir, root, session, rootUsedNames, diskProbeCount, errorLog);
}

std::map<std::wstring, std::string> SnapshotDirectoryTree(const fs::path& rootDir) {
    std::map<std::wstring, std::string> snapshot;
    for (const auto& entry : fs::recursive_directory_iterator(rootDir)) {
        const fs::path rel = fs::relative(entry.path(), rootDir);
        const std::wstring key = rel.generic_wstring();
        if (entry.is_directory()) {
            snapshot[key + L"/"] = "<DIR>";
        } else if (entry.is_regular_file()) {
            snapshot[key] = ReadAllBytes(entry.path());
        }
    }
    return snapshot;
}

std::vector<unsigned char> BuildV2StyleBlob(size_t elementCount) {
    constexpr int32_t kStyleBlobV2Magic = -2;
    const int32_t count = static_cast<int32_t>(elementCount);
    std::vector<unsigned char> blob(sizeof(int32_t) * 2 + elementCount * sizeof(uint32_t));
    std::memcpy(blob.data(), &kStyleBlobV2Magic, sizeof(int32_t));
    std::memcpy(blob.data() + sizeof(int32_t), &count, sizeof(int32_t));
    for (size_t i = 0; i < elementCount; ++i) {
        const uint32_t packed = static_cast<uint32_t>((i % 7) << 24) | static_cast<uint32_t>(i * 4);
        std::memcpy(blob.data() + sizeof(int32_t) * 2 + i * sizeof(uint32_t), &packed, sizeof(uint32_t));
    }
    return blob;
}

sqlite3* CreateFixtureDb(const fs::path& dbPath) {
    sqlite3* db = nullptr;
    const int rc = sqlite3_open(dbPath.string().c_str(), &db);
    REQUIRE(rc == SQLITE_OK && db != nullptr);

    REQUIRE(sqlite3_exec(db, "PRAGMA foreign_keys = ON;", nullptr, nullptr, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_exec(db, "PRAGMA journal_mode = WAL;", nullptr, nullptr, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_exec(db, "PRAGMA synchronous = NORMAL;", nullptr, nullptr, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_exec(db, "PRAGMA cache_size = -16384;", nullptr, nullptr, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_exec(db, "PRAGMA temp_store = MEMORY;", nullptr, nullptr, nullptr) == SQLITE_OK);

    const char* createSql =
        "CREATE TABLE IF NOT EXISTS NOTES ("
        "  ID INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  PATH_ID INTEGER NOT NULL,"
        "  CONTENT TEXT,"
        "  STYLEDATA BLOB DEFAULT NULL,"
        "  URL TEXT DEFAULT NULL,"
        "  CREATE_TIME DATETIME DEFAULT CURRENT_TIMESTAMP,"
        "  MODIFY_TIME DATETIME DEFAULT CURRENT_TIMESTAMP"
        ");"
        "CREATE TABLE IF NOT EXISTS TAGS ("
        "  ID INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  TAG_NAME TEXT NOT NULL UNIQUE"
        ");"
        "CREATE TABLE IF NOT EXISTS PATHS_TAGS ("
        "  PATH_ID INTEGER NOT NULL,"
        "  TAG_ID INTEGER NOT NULL,"
        "  PRIMARY KEY (PATH_ID, TAG_ID)"
        ");";
    REQUIRE(sqlite3_exec(db, createSql, nullptr, nullptr, nullptr) == SQLITE_OK);
    return db;
}

void InsertNote(
    sqlite3* db,
    int id,
    const char* contentUtf8,
    const std::vector<unsigned char>* styleBlob,
    const char* urlUtf8 = nullptr,
    const char* createTime = "2026-01-10 08:00:00",
    const char* modifyTime = "2026-01-11 09:30:00")
{
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO NOTES (ID, PATH_ID, CONTENT, STYLEDATA, URL, CREATE_TIME, MODIFY_TIME) "
        "VALUES (?, ?, ?, ?, ?, ?, ?);";
    REQUIRE(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_bind_int(stmt, 1, id) == SQLITE_OK);
    REQUIRE(sqlite3_bind_int(stmt, 2, id) == SQLITE_OK);
    if (contentUtf8 == nullptr) {
        REQUIRE(sqlite3_bind_null(stmt, 3) == SQLITE_OK);
    } else {
        REQUIRE(sqlite3_bind_text(stmt, 3, contentUtf8, -1, SQLITE_TRANSIENT) == SQLITE_OK);
    }
    if (styleBlob == nullptr || styleBlob->empty()) {
        REQUIRE(sqlite3_bind_null(stmt, 4) == SQLITE_OK);
    } else {
        REQUIRE(sqlite3_bind_blob(stmt, 4, styleBlob->data(), static_cast<int>(styleBlob->size()), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    if (urlUtf8 == nullptr) {
        REQUIRE(sqlite3_bind_null(stmt, 5) == SQLITE_OK);
    } else {
        REQUIRE(sqlite3_bind_text(stmt, 5, urlUtf8, -1, SQLITE_TRANSIENT) == SQLITE_OK);
    }
    if (createTime == nullptr) {
        REQUIRE(sqlite3_bind_null(stmt, 6) == SQLITE_OK);
    } else {
        REQUIRE(sqlite3_bind_text(stmt, 6, createTime, -1, SQLITE_TRANSIENT) == SQLITE_OK);
    }
    if (modifyTime == nullptr) {
        REQUIRE(sqlite3_bind_null(stmt, 7) == SQLITE_OK);
    } else {
        REQUIRE(sqlite3_bind_text(stmt, 7, modifyTime, -1, SQLITE_TRANSIENT) == SQLITE_OK);
    }
    REQUIRE(sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
}

void TestSanitizeExportFileName() {
    // Illegal characters and control chars
    REQUIRE(SanitizeExportFileName(L"a\\b/c:d*e?f\"g<h>i|j") == L"a_b_c_d_e_f_g_h_i_j");
    REQUIRE(SanitizeExportFileName(L"\x01\x1Fhello\x7Fworld") == L"helloworld");

    // Leading/trailing whitespace and trailing dots
    REQUIRE(SanitizeExportFileName(L"   note name...  \t ") == L"note name");
    REQUIRE(SanitizeExportFileName(L"   ...  ") == L"未命名");
    REQUIRE(SanitizeExportFileName(L"") == L"未命名");

    // Windows reserved device names (case-insensitive, with or without extension)
    REQUIRE(SanitizeExportFileName(L"CON") == L"CON_");
    REQUIRE(SanitizeExportFileName(L"con") == L"con_");
    REQUIRE(SanitizeExportFileName(L"PRN.txt") == L"PRN.txt_");
    REQUIRE(SanitizeExportFileName(L"Aux.backup") == L"Aux.backup_");
    REQUIRE(SanitizeExportFileName(L"NUL") == L"NUL_");
    REQUIRE(SanitizeExportFileName(L"COM1") == L"COM1_");
    REQUIRE(SanitizeExportFileName(L"com9.log") == L"com9.log_");
    REQUIRE(SanitizeExportFileName(L"LPT1") == L"LPT1_");
    REQUIRE(SanitizeExportFileName(L"lpt9") == L"lpt9_");

    // Non-reserved names remain untouched
    REQUIRE(SanitizeExportFileName(L"COM0") == L"COM0");
    REQUIRE(SanitizeExportFileName(L"COM10") == L"COM10");
    REQUIRE(SanitizeExportFileName(L"CONSOLE") == L"CONSOLE");
    REQUIRE(SanitizeExportFileName(L"工作计划") == L"工作计划");
}

void TestUniqueNameDeduplicationAndPreexistingCollisions() {
    const fs::path tempDir = fs::temp_directory_path() / "wxnotepad2_export_dedup_test";
    fs::remove_all(tempDir);
    fs::create_directories(tempDir);

    // Pre-existing entries on disk
    REQUIRE(WriteAllBytes(tempDir / "Note.txt", "preexisting0", 12));
    REQUIRE(WriteAllBytes(tempDir / "Note(1).txt", "preexisting1", 12));
    REQUIRE(WriteAllBytes(tempDir / "Report.html", "<html></html>", 13));
    fs::create_directories(tempDir / "FolderA");

    std::unordered_set<std::wstring> usedNames;
    size_t probes = 0;
    auto diskExists = [&](const std::wstring& candidate, bool isFolder) {
        ++probes;
        return PathExistsOnDisk(tempDir, candidate, isFolder);
    };

    // First "Note" discovers Note.txt and Note(1).txt on disk, picks Note(2)
    REQUIRE(MakeUniqueExportName(L"Note", false, usedNames, diskExists) == L"Note(2)");
    REQUIRE(probes == 3); // Note.txt (exists), Note(1).txt (exists), Note(2).txt (free)

    // Second "note" (case-insensitive collision) skips all 3 in-memory names and only probes Note(3).txt!
    probes = 0;
    REQUIRE(MakeUniqueExportName(L"note", false, usedNames, diskExists) == L"note(3)");
    REQUIRE(probes == 1);

    // Third "NOTE" only probes NOTE(4).txt!
    probes = 0;
    REQUIRE(MakeUniqueExportName(L"NOTE", false, usedNames, diskExists) == L"NOTE(4)");
    REQUIRE(probes == 1);

    // Folder "FolderA" collides with pre-existing directory -> FolderA(1)
    probes = 0;
    REQUIRE(MakeUniqueExportName(L"FolderA", true, usedNames, diskExists) == L"FolderA(1)");
    REQUIRE(probes == 2);

    // Note "FolderA" does NOT collide with FolderA directory because note has .txt extension
    probes = 0;
    REQUIRE(MakeUniqueExportName(L"FolderA", false, usedNames, diskExists) == L"FolderA");
    REQUIRE(probes == 1);

    // Folder "FolderA.txt" DOES collide with note "FolderA" (entry key "foldera.txt")
    probes = 0;
    REQUIRE(MakeUniqueExportName(L"FolderA.txt", true, usedNames, diskExists) == L"FolderA.txt(1)");
    REQUIRE(probes == 1);

    // Extension-aware deduplication for .html and .md (with or without leading dot)
    auto htmlDiskExists = [&](const std::wstring& candidate, bool isFolder) {
        ++probes;
        return PathExistsOnDisk(tempDir, candidate, isFolder, L"html");
    };
    probes = 0;
    REQUIRE(MakeUniqueExportName(L"Report", false, usedNames, htmlDiskExists, L".html") == L"Report(1)");
    REQUIRE(probes == 2); // Report.html (exists), Report(1).html (free)

    probes = 0;
    REQUIRE(MakeUniqueExportName(L"report", false, usedNames, htmlDiskExists, L"html") == L"report(2)");
    REQUIRE(probes == 1); // skips Report.html and Report(1).html via usedNames cache

    auto mdDiskExists = [&](const std::wstring& candidate, bool isFolder) {
        ++probes;
        return PathExistsOnDisk(tempDir, candidate, isFolder, L"md");
    };
    probes = 0;
    // Report.md does not collide with Report.html
    REQUIRE(MakeUniqueExportName(L"Report", false, usedNames, mdDiskExists, L"md") == L"Report");
    REQUIRE(probes == 1);

    fs::remove_all(tempDir);
}

void TestFullNoteExportSessionSingleQueryAndBinarySafeTags() {
    const fs::path workDir = fs::temp_directory_path() / "wxnotepad2_export_full_session_test";
    fs::remove_all(workDir);
    fs::create_directories(workDir);

    const fs::path dbPath = workDir / "full_fixture.db";
    sqlite3* db = CreateFixtureDb(dbPath);

    // Build a V2 style blob for "Title\nBold"
    const uint32_t entries[3] = {
        PackStyleRunV2(ExportStyle::Title, 0),
        PackStyleRunV2(ExportStyle::Default, 5),
        PackStyleRunV2(ExportStyle::Bold, 6),
    };
    std::vector<unsigned char> styleBlob(sizeof(int32_t) * 2 + sizeof(entries));
    const int32_t magic = ExportStyle::kBlobV2Magic;
    const int32_t count = 3;
    std::memcpy(styleBlob.data(), &magic, sizeof(int32_t));
    std::memcpy(styleBlob.data() + sizeof(int32_t), &count, sizeof(int32_t));
    std::memcpy(styleBlob.data() + sizeof(int32_t) * 2, entries, sizeof(entries));

    InsertNote(db, 1, "Title\nBold", &styleBlob, "https://example.com/1", "2026-01-10 08:00:00", "2026-01-12 09:00:00");
    InsertNote(db, 2, "Second note", nullptr, nullptr, "2026-01-13 10:00:00", "2026-01-14 11:00:00");
    InsertNote(db, 3, "Third note", nullptr, "https://example.com/3", "2026-01-15 12:00:00", "2026-01-16 13:00:00");

    // Insert tags including UTF-8 CJK and a tag with an embedded NUL byte to verify sqlite3_column_bytes binary safety.
    REQUIRE(sqlite3_exec(db, "INSERT INTO TAGS (ID, TAG_NAME) VALUES (1, 'work');", nullptr, nullptr, nullptr) == SQLITE_OK);
    {
        sqlite3_stmt* tagStmt = nullptr;
        REQUIRE(sqlite3_prepare_v2(db, "INSERT INTO TAGS (ID, TAG_NAME) VALUES (2, ?);", -1, &tagStmt, nullptr) == SQLITE_OK);
        const std::string tagWithNull("ab\0cd", 5);
        REQUIRE(sqlite3_bind_text(tagStmt, 1, tagWithNull.data(), static_cast<int>(tagWithNull.size()), SQLITE_TRANSIENT) == SQLITE_OK);
        REQUIRE(sqlite3_step(tagStmt) == SQLITE_DONE);
        sqlite3_finalize(tagStmt);
    }
    REQUIRE(sqlite3_exec(db, "INSERT INTO PATHS_TAGS (PATH_ID, TAG_ID) VALUES (1, 1), (1, 2), (3, 1);", nullptr, nullptr, nullptr) == SQLITE_OK);

    AuthorizerStats stats{};
    AuthorizerStats afterBeginStats{};
    AuthorizerStats afterFirstFetchStats{};
    sqlite3_set_authorizer(db, ExportAuthorizer, &stats);
    {
        NoteExportSession session;
        std::string err;
        REQUIRE(session.Begin(db, NoteExportSession::QueryMode::FullNote, true, &err) == NoteExportSession::InitStatus::Ok);
        afterBeginStats = stats;

        // Fetch note 1 and its tags
        {
            auto row1 = session.FetchNote(1, &err);
            REQUIRE(row1.Status() == NoteExportSession::FetchStatus::Ok);
            REQUIRE(row1.Content() == "Title\nBold");
            REQUIRE(row1.Url() == "https://example.com/1");
            REQUIRE(row1.CreateTime() == "2026-01-10 08:00:00");
            REQUIRE(row1.ModifyTime() == "2026-01-12 09:00:00");
            REQUIRE(row1.StyleBlobData() != nullptr);
            REQUIRE(row1.StyleBlobSize() == styleBlob.size());

            const auto decodedStyles = DecodeStyleBlob(row1.StyleBlobData(), row1.StyleBlobSize());
            REQUIRE(decodedStyles.size() == 3u);

            const auto tags1 = session.FetchNoteTags(1, &err);
            REQUIRE(tags1.size() == 2u);
            REQUIRE(tags1[0] == "work");
            REQUIRE(tags1[1].size() == 5u);
            REQUIRE(tags1[1] == std::string("ab\0cd", 5));

            // Serialize directly from raw UTF-8 view without wxString round-trips
            ExportNoteMetadata meta;
            meta.title = "Note One";
            meta.url = std::string(row1.Url());
            meta.createTime = std::string(row1.CreateTime());
            meta.modifyTime = std::string(row1.ModifyTime());
            meta.tags = tags1;
            const std::string md = SerializeNote(row1.Content(), decodedStyles, { ExportFormat::Markdown, true }, meta);
            REQUIRE(md.find("# Title\n**Bold**") != std::string::npos);
        }
        afterFirstFetchStats = stats;

        // Fetch notes 2, 3, and 1 again using the same prepared statements (6 additional query executions)
        {
            auto row2 = session.FetchNote(2, &err);
            REQUIRE(row2.Status() == NoteExportSession::FetchStatus::Ok);
            REQUIRE(row2.Content() == "Second note");
            REQUIRE(row2.StyleBlobData() == nullptr);
            REQUIRE(row2.StyleBlobSize() == 0u);
            REQUIRE(row2.Url().empty());
            REQUIRE(session.FetchNoteTags(2, &err).empty());
        }
        {
            auto row3 = session.FetchNote(3, &err);
            REQUIRE(row3.Status() == NoteExportSession::FetchStatus::Ok);
            REQUIRE(row3.Content() == "Third note");
            REQUIRE(row3.Url() == "https://example.com/3");
            const auto tags3 = session.FetchNoteTags(3, &err);
            REQUIRE(tags3.size() == 1u);
            REQUIRE(tags3[0] == "work");
        }
        {
            auto row1Again = session.FetchNote(1, &err);
            REQUIRE(row1Again.Status() == NoteExportSession::FetchStatus::Ok);
            REQUIRE(row1Again.Content() == "Title\nBold");
            const auto tags1Again = session.FetchNoteTags(1, &err);
            REQUIRE(tags1Again.size() == 2u);
        }
    }
    sqlite3_set_authorizer(db, nullptr, nullptr);

    // Must have used exactly 1 transaction and reused the prepared note + tag SELECTs with zero
    // additional statement prepares across all subsequent FetchNote / FetchNoteTags calls.
    REQUIRE(sqlite3_get_autocommit(db) != 0);
    REQUIRE_EQ(stats.transactionBeginCount, 1);
    REQUIRE_EQ(stats.transactionEndCount, 1);
    REQUIRE(afterBeginStats.selectPrepareCount >= 2);
    REQUIRE_EQ(stats.selectPrepareCount, afterFirstFetchStats.selectPrepareCount);
    REQUIRE(stats.selectPrepareCount <= 4);
    REQUIRE(afterBeginStats.contentColumnPrepareCount >= 1);
    REQUIRE(afterBeginStats.styleDataColumnPrepareCount >= 1);
    REQUIRE(afterBeginStats.urlColumnPrepareCount >= 1);
    REQUIRE(afterBeginStats.createTimeColumnPrepareCount >= 1);
    REQUIRE(afterBeginStats.modifyTimeColumnPrepareCount >= 1);
    REQUIRE(afterBeginStats.tagNameColumnPrepareCount >= 1);
    REQUIRE_EQ(stats.contentColumnPrepareCount, afterFirstFetchStats.contentColumnPrepareCount);
    REQUIRE_EQ(stats.styleDataColumnPrepareCount, afterFirstFetchStats.styleDataColumnPrepareCount);
    REQUIRE_EQ(stats.urlColumnPrepareCount, afterFirstFetchStats.urlColumnPrepareCount);
    REQUIRE_EQ(stats.createTimeColumnPrepareCount, afterFirstFetchStats.createTimeColumnPrepareCount);
    REQUIRE_EQ(stats.modifyTimeColumnPrepareCount, afterFirstFetchStats.modifyTimeColumnPrepareCount);
    REQUIRE_EQ(stats.tagNameColumnPrepareCount, afterFirstFetchStats.tagNameColumnPrepareCount);

    sqlite3_close(db);
    fs::remove_all(workDir);
}

void TestRegressionByteIdenticalAndNoStyleDataRead() {
    const fs::path workDir = fs::temp_directory_path() / "wxnotepad2_export_regression_test";
    fs::remove_all(workDir);
    fs::create_directories(workDir);

    const fs::path dbPath = workDir / "fixture.db";
    sqlite3* db = CreateFixtureDb(dbPath);

    const auto styleBlob = BuildV2StyleBlob(256);
    InsertNote(db, 1, "Hello, plain ASCII!\r\nSecond line.", &styleBlob);
    InsertNote(db, 2, "中文测试内容：多行文本\n第二行 🚀✨", &styleBlob);
    InsertNote(db, 3, "", &styleBlob);
    InsertNote(db, 4, nullptr, &styleBlob);
    InsertNote(db, 5, "Duplicate sibling content A", &styleBlob);
    InsertNote(db, 6, "Duplicate sibling content B", &styleBlob);
    InsertNote(db, 7, "Reserved name content", &styleBlob);

    TreeNode root{
        L"ExportRoot",
        true,
        -1,
        {
            TreeNode{ L"ASCII Note", false, 1, {} },
            TreeNode{ L"中文笔记", false, 2, {} },
            TreeNode{ L"Empty Note", false, 3, {} },
            TreeNode{ L"Null Note", false, 4, {} },
            TreeNode{ L"InvalidIdNote", false, -1, {} },
            TreeNode{ L"MissingRowNote", false, 999999, {} },
            TreeNode{ L"CON", false, 7, {} },
            TreeNode{
                L"Sub:Folder*",
                true,
                -1,
                {
                    TreeNode{ L"SameTitle", false, 5, {} },
                    TreeNode{ L"SameTitle", false, 6, {} },
                }
            },
        }
    };

    const fs::path baselineOut = workDir / "baseline_out";
    const fs::path optimizedOut = workDir / "optimized_out";
    fs::create_directories(baselineOut);
    fs::create_directories(optimizedOut);

    // Pre-populate identical existing files in both outputs to verify non-empty folder parity
    fs::create_directories(baselineOut / "ExportRoot");
    fs::create_directories(optimizedOut / "ExportRoot");

    // 1. Run baseline with authorizer
    AuthorizerStats baselineStats{};
    sqlite3_set_authorizer(db, ExportAuthorizer, &baselineStats);
    BaselineExportTree(db, baselineOut, root);
    sqlite3_set_authorizer(db, nullptr, nullptr);

    // 2. Run optimized with authorizer
    AuthorizerStats optimizedStats{};
    std::vector<std::string> errors;
    sqlite3_set_authorizer(db, ExportAuthorizer, &optimizedStats);
    OptimizedExportTree(db, optimizedOut, root, nullptr, &errors);
    sqlite3_set_authorizer(db, nullptr, nullptr);

    // Verify no leaked open transaction
    REQUIRE(sqlite3_get_autocommit(db) != 0);

    // Verify SQLite instrumentation
    REQUIRE(baselineStats.selectPrepareCount == 8); // 8 notes with noteID != -1
    REQUIRE(baselineStats.styleDataColumnPrepareCount == 8);

    REQUIRE(optimizedStats.transactionBeginCount == 1);
    REQUIRE(optimizedStats.transactionEndCount == 1);
    REQUIRE(optimizedStats.selectPrepareCount == 1);
    REQUIRE(optimizedStats.contentColumnPrepareCount == 1);
    REQUIRE(optimizedStats.styleDataColumnPrepareCount == 0);

    // Verify error handling: only MissingRowNote (999999) logged a query failure; InvalidIdNote (-1) logged nothing
    REQUIRE(errors.size() == 1);

    // Verify byte-for-byte identical output tree
    const auto baselineSnap = SnapshotDirectoryTree(baselineOut);
    const auto optimizedSnap = SnapshotDirectoryTree(optimizedOut);
    REQUIRE(baselineSnap == optimizedSnap);

    // Verify specific expected contents
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/ASCII Note.txt") == "Hello, plain ASCII!\r\nSecond line.");
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/中文笔记.txt") == "中文测试内容：多行文本\n第二行 🚀✨");
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/Empty Note.txt").empty());
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/Null Note.txt").empty());
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/InvalidIdNote.txt").empty());
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/MissingRowNote.txt").empty());
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/CON_.txt") == "Reserved name content");
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/Sub_Folder_/SameTitle.txt") == "Duplicate sibling content A");
    REQUIRE(optimizedSnap.at(L"ExportRoot(1)/Sub_Folder_/SameTitle(1).txt") == "Duplicate sibling content B");

    sqlite3_close(db);
    fs::remove_all(workDir);
}

void RunBenchmark1000StyledNotes() {
    constexpr int kNoteCount = 1000;
    const fs::path workDir = fs::temp_directory_path() / "wxnotepad2_export_benchmark";
    fs::remove_all(workDir);
    fs::create_directories(workDir);

    const fs::path dbPath = workDir / "bench_1000.db";
    sqlite3* db = CreateFixtureDb(dbPath);

    // Populate 1,000 styled notes with ~8 KB STYLEDATA BLOB each (2,048 uint32_t entries)
    const auto styleBlob = BuildV2StyleBlob(2048);
    REQUIRE(sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, nullptr) == SQLITE_OK);
    TreeNode root{ L"Notebook1000", true, -1, {} };
    for (int f = 0; f < 10; ++f) {
        TreeNode folder{ L"Folder_" + std::to_wstring(f), true, -1, {} };
        for (int i = 0; i < kNoteCount / 10; ++i) {
            const int id = f * (kNoteCount / 10) + i + 1;
            std::string body = "Note #" + std::to_string(id) + " - ";
            body.append(480, static_cast<char>('A' + (id % 26)));
            body += "\n中文基准测试内容";
            InsertNote(db, id, body.c_str(), &styleBlob);
            // Intentionally include repeated titles within each folder to exercise deduplication
            const std::wstring title = (i % 5 == 0)
                ? L"RepeatedNote"
                : (L"Note_" + std::to_wstring(id));
            folder.children.push_back(TreeNode{ title, false, id, {} });
        }
        root.children.push_back(std::move(folder));
    }
    REQUIRE(sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) == SQLITE_OK);

    const fs::path baselineOut = workDir / "baseline";
    const fs::path optimizedOut = workDir / "optimized";
    fs::create_directories(baselineOut);
    fs::create_directories(optimizedOut);

    AuthorizerStats baseStats{};
    size_t baseProbes = 0;
    sqlite3_set_authorizer(db, ExportAuthorizer, &baseStats);
    const auto baseStart = std::chrono::steady_clock::now();
    BaselineExportTree(db, baselineOut, root, &baseProbes);
    const auto baseEnd = std::chrono::steady_clock::now();
    sqlite3_set_authorizer(db, nullptr, nullptr);

    AuthorizerStats optStats{};
    size_t optProbes = 0;
    sqlite3_set_authorizer(db, ExportAuthorizer, &optStats);
    const auto optStart = std::chrono::steady_clock::now();
    OptimizedExportTree(db, optimizedOut, root, &optProbes);
    const auto optEnd = std::chrono::steady_clock::now();
    sqlite3_set_authorizer(db, nullptr, nullptr);

    const double baseMs = std::chrono::duration<double, std::milli>(baseEnd - baseStart).count();
    const double optMs = std::chrono::duration<double, std::milli>(optEnd - optStart).count();

    REQUIRE(baseStats.selectPrepareCount == kNoteCount);
    REQUIRE(baseStats.styleDataColumnPrepareCount == kNoteCount);
    REQUIRE(optStats.selectPrepareCount == 1);
    REQUIRE(optStats.styleDataColumnPrepareCount == 0);
    REQUIRE(optStats.transactionBeginCount == 1);
    REQUIRE(optStats.transactionEndCount == 1);
    REQUIRE(optProbes < baseProbes);

    const auto baseSnap = SnapshotDirectoryTree(baselineOut);
    const auto optSnap = SnapshotDirectoryTree(optimizedOut);
    REQUIRE(baseSnap == optSnap);

    std::cout << "[Benchmark 1,000 styled notes (~8KB STYLEDATA each)]\n"
              << "  Baseline : " << baseMs << " ms"
              << " (prepares=" << baseStats.selectPrepareCount
              << ", styleReads=" << baseStats.styleDataColumnPrepareCount
              << ", diskProbes=" << baseProbes << ")\n"
              << "  Optimized: " << optMs << " ms"
              << " (prepares=" << optStats.selectPrepareCount
              << ", styleReads=" << optStats.styleDataColumnPrepareCount
              << ", diskProbes=" << optProbes << ")\n"
              << "  Speedup  : " << (baseMs / std::max(optMs, 0.001)) << "x\n";

    sqlite3_close(db);
    fs::remove_all(workDir);
}

} // namespace

int main() {
    TestSanitizeExportFileName();
    TestUniqueNameDeduplicationAndPreexistingCollisions();
    TestFullNoteExportSessionSingleQueryAndBinarySafeTags();
    TestRegressionByteIdenticalAndNoStyleDataRead();
    RunBenchmark1000StyledNotes();
    std::cout << "All note export tests passed!" << std::endl;
    return 0;
}
