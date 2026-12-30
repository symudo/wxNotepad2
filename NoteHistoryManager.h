#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

struct sqlite3;

struct NoteRevision {
    int64_t id = 0;
    int noteId = -1;
    std::string content;
    std::vector<unsigned char> styleData;
    std::string createdAt; // UTC "YYYY-MM-DD HH:MM:SS"
};

struct NoteRevisionSettings {
    int snapshotIntervalMinutes = 5;
    int retentionDays = 30;
    int maxRevisionsPerNote = 50;
};

int NormalizeSnapshotIntervalMinutes(long value);
int NormalizeRevisionRetentionDays(long value);
int NormalizeMaxRevisionsPerNote(long value);

std::string FormatUtcTimestamp(std::time_t epochSeconds);

// Captures the existing NOTES row (before overwriting with newContent) into NOTE_REVISIONS
// if content changed, the previous content is non-empty, and either no revision exists yet
// or at least snapshotIntervalMinutes have elapsed since the latest revision (unless force=true).
// Must be called on an open DB (compatible with being called inside an active transaction).
// Returns true if a new revision row was inserted.
bool CaptureNoteRevisionIfNeeded(
    sqlite3* db,
    int noteId,
    const std::string& newContent,
    const NoteRevisionSettings& settings,
    bool force = false,
    std::time_t nowEpoch = 0);

// Prunes expired and excess NOTE_REVISIONS rows for a given noteId.
bool PruneNoteRevisions(
    sqlite3* db,
    int noteId,
    const NoteRevisionSettings& settings,
    std::time_t nowEpoch = 0);

// Lists all revisions for noteId ordered newest first (CREATED_AT DESC, ID DESC).
std::vector<NoteRevision> ListNoteRevisions(sqlite3* db, int noteId);

// Transactionally saves the current note as a safety snapshot, restores the chosen revision
// into NOTES (updating CONTENT, STYLEDATA, MODIFY_TIME, ACCESS_TIME so TRIGGER_NOTES_AU
// updates NOTES_FTS), and prunes old revisions.
bool RestoreNoteRevision(
    sqlite3* db,
    int noteId,
    int64_t revisionId,
    const NoteRevisionSettings& settings,
    std::string* errorOut = nullptr,
    std::time_t nowEpoch = 0);
