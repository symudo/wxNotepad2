#pragma once

#include <ctime>
#include <string>

struct sqlite3;

int NormalizeMaxBackupCount(long value);

// Returns the UTF-8 path to the "backups" subdirectory adjacent to dbFilePathUtf8.
std::string GetBackupDirectoryPathUtf8(const std::string& dbFilePathUtf8);

// Creates a consistent rolling SQLite backup in <db_dir>/backups/ using the SQLite
// online backup API (safe under WAL mode) and rotates old backups beyond maxBackups.
// If maxBackups <= 0, returns true without creating a backup.
// On failure, writes a human-readable error message into errorOut and returns false.
bool CreateRollingBackup(
    sqlite3* srcDb,
    const std::string& dbFilePathUtf8,
    int maxBackups,
    std::string& errorOut,
    std::string* createdPathUtf8Out = nullptr,
    std::time_t nowEpoch = 0);

// Rotates timestamped wxNotePad_*.db backups in backupDirUtf8, keeping at most maxBackups newest files.
void RotateBackups(const std::string& backupDirUtf8, int maxBackups);
