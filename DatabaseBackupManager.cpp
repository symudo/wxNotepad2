#include "DatabaseBackupManager.h"

#include <sqlite3.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

fs::path PathFromUtf8(const std::string& utf8) {
    return fs::path(std::u8string(
        reinterpret_cast<const char8_t*>(utf8.data()),
        reinterpret_cast<const char8_t*>(utf8.data() + utf8.size())));
}

std::string PathToUtf8(const fs::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool ToLocalTm(std::time_t epoch, std::tm& outTm) {
#if defined(_WIN32)
    return localtime_s(&outTm, &epoch) == 0;
#else
    return localtime_r(&epoch, &outTm) != nullptr;
#endif
}

std::string FormatBackupTimestamp(std::time_t epoch) {
    std::tm localTm{};
    if (!ToLocalTm(epoch, localTm)) {
        return "19700101_000000";
    }
    char buf[32] = { 0 };
    if (std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &localTm) == 0) {
        return "19700101_000000";
    }
    return std::string(buf);
}

bool IsManagedBackupFilename(const std::string& filename) {
    const std::string prefix = "wxNotePad_";
    const std::string suffix = ".db";
    if (filename.size() <= prefix.size() + suffix.size()) {
        return false;
    }
    return filename.compare(0, prefix.size(), prefix) == 0 &&
           filename.compare(filename.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

int NormalizeMaxBackupCount(long value) {
    if (value <= 0) return 0;
    if (value > 100) return 100;
    return static_cast<int>(value);
}

std::string GetBackupDirectoryPathUtf8(const std::string& dbFilePathUtf8) {
    if (dbFilePathUtf8.empty()) {
        return std::string();
    }
    fs::path dbPath = PathFromUtf8(dbFilePathUtf8);
    fs::path backupDir = dbPath.parent_path() / "backups";
    return PathToUtf8(backupDir);
}

void RotateBackups(const std::string& backupDirUtf8, int maxBackups) {
    if (backupDirUtf8.empty() || maxBackups <= 0) {
        return;
    }
    fs::path backupDir = PathFromUtf8(backupDirUtf8);
    std::error_code ec;
    if (!fs::exists(backupDir, ec) || !fs::is_directory(backupDir, ec)) {
        return;
    }

    struct BackupEntry {
        std::string filename;
        fs::path fullPath;
    };
    std::vector<BackupEntry> entries;

    for (const auto& entry : fs::directory_iterator(backupDir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        std::string name = PathToUtf8(entry.path().filename());
        if (IsManagedBackupFilename(name)) {
            entries.push_back(BackupEntry{ std::move(name), entry.path() });
        }
    }

    if (entries.size() <= static_cast<size_t>(maxBackups)) {
        return;
    }

    // Timestamped names (wxNotePad_YYYYMMDD_HHMMSS[_NN].db) sort chronologically descending
    std::sort(entries.begin(), entries.end(), [](const BackupEntry& a, const BackupEntry& b) {
        return a.filename > b.filename;
    });

    for (size_t i = static_cast<size_t>(maxBackups); i < entries.size(); ++i) {
        std::error_code rmEc;
        fs::remove(entries[i].fullPath, rmEc);
    }
}

bool CreateRollingBackup(
    sqlite3* srcDb,
    const std::string& dbFilePathUtf8,
    int maxBackups,
    std::string& errorOut,
    std::string* createdPathUtf8Out,
    std::time_t nowEpoch) {
    errorOut.clear();
    if (maxBackups <= 0) {
        return true;
    }
    if (!srcDb || dbFilePathUtf8.empty()) {
        errorOut = "Source database is not open.";
        return false;
    }

    const std::string backupDirUtf8 = GetBackupDirectoryPathUtf8(dbFilePathUtf8);
    fs::path backupDir = PathFromUtf8(backupDirUtf8);
    std::error_code ec;
    if (!fs::exists(backupDir, ec)) {
        if (!fs::create_directories(backupDir, ec) && ec) {
            errorOut = "Failed to create backup directory: " + ec.message();
            return false;
        }
    } else if (!fs::is_directory(backupDir, ec)) {
        errorOut = "Backup path exists but is not a directory.";
        return false;
    }

    const std::time_t effectiveNow = (nowEpoch > 0) ? nowEpoch : std::time(nullptr);
    const std::string stamp = FormatBackupTimestamp(effectiveNow);

    fs::path finalPath = backupDir / ("wxNotePad_" + stamp + ".db");
    for (int seq = 1; fs::exists(finalPath, ec) && seq < 1000; ++seq) {
        char seqBuf[16] = { 0 };
        std::snprintf(seqBuf, sizeof(seqBuf), "_%02d", seq);
        finalPath = backupDir / ("wxNotePad_" + stamp + seqBuf + ".db");
    }

    fs::path tmpPath = finalPath;
    tmpPath += ".tmp";
    const std::string tmpPathUtf8 = PathToUtf8(tmpPath);

    // Clean any stale .tmp file
    fs::remove(tmpPath, ec);

    sqlite3* dstDb = nullptr;
    int rc = sqlite3_open_v2(
        tmpPathUtf8.c_str(),
        &dstDb,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
        nullptr);
    if (rc != SQLITE_OK) {
        errorOut = dstDb ? sqlite3_errmsg(dstDb) : "Failed to open backup destination database.";
        if (dstDb) {
            sqlite3_close(dstDb);
        }
        fs::remove(tmpPath, ec);
        return false;
    }

    sqlite3_backup* backupHandle = sqlite3_backup_init(dstDb, "main", srcDb, "main");
    if (!backupHandle) {
        errorOut = sqlite3_errmsg(dstDb);
        sqlite3_close(dstDb);
        fs::remove(tmpPath, ec);
        return false;
    }

    constexpr int kPagesPerStep = 100;
    constexpr int kMaxBusyRetries = 200;
    int busyRetries = 0;
    do {
        rc = sqlite3_backup_step(backupHandle, kPagesPerStep);
        if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) {
            if (++busyRetries > kMaxBusyRetries) {
                break;
            }
            sqlite3_sleep(25);
        }
    } while (rc == SQLITE_OK || rc == SQLITE_BUSY || rc == SQLITE_LOCKED);

    int finishRc = sqlite3_backup_finish(backupHandle);
    int dstErrCode = sqlite3_errcode(dstDb);
    std::string dstErrMsg = sqlite3_errmsg(dstDb);
    sqlite3_close(dstDb);

    if (rc != SQLITE_DONE || finishRc != SQLITE_OK || dstErrCode != SQLITE_OK) {
        errorOut = dstErrMsg.empty() ? "SQLite online backup did not complete." : dstErrMsg;
        fs::remove(tmpPath, ec);
        return false;
    }

    fs::rename(tmpPath, finalPath, ec);
    if (ec) {
        errorOut = "Failed to finalize backup file: " + ec.message();
        fs::remove(tmpPath, ec);
        return false;
    }

    RotateBackups(backupDirUtf8, maxBackups);

    if (createdPathUtf8Out) {
        *createdPathUtf8Out = PathToUtf8(finalPath);
    }
    return true;
}
