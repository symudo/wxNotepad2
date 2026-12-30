#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace wxnp {

enum class ExportFormat {
    PlainText = 0,
    Markdown = 1,
    Html = 2,
    JsonArchive = 3,
};

// Mirrors MySTC::STYLE_TYPE (MySTC.h:L87-L98) without requiring wxWidgets headers.
enum NoteStyleId : int {
    STYLE_DEFAULT = 0,
    STYLE_BOLD = 40,
    STYLE_ITALICGREY = 41,
    STYLE_RED = 42,
    STYLE_BLUE = 43,
    STYLE_YELLOW_BG = 44,
    STYLE_PINK_BG = 45,
    STYLE_LIGHTBLUE_BG = 46,
    STYLE_TITLE = 47,
    STYLE_LEVEL1 = 48,
    STYLE_LEVEL2 = 49,
};

constexpr int32_t kStyleBlobV2Magic = -2;
constexpr int kArchiveFormatVersion = 1;
constexpr const char* kArchiveFormatName = "wxnotepad2-archive";

struct StyleRun {
    int startPos = 0; // UTF-8 byte offset (inclusive)
    int endPos = 0;   // UTF-8 byte offset (exclusive)
    int styleId = STYLE_DEFAULT;
};

struct NoteData {
    std::string title;
    std::string content; // UTF-8 plain text
    std::vector<uint32_t> styleData; // V2 compressed transition entries
    std::vector<std::string> tags;
    std::string url;
    std::string created;  // SQLite UTC DATETIME ("YYYY-MM-DD HH:MM:SS") or empty
    std::string modified;
    std::string accessed;
};

struct ArchiveNode {
    std::string name;
    bool isFolder = false;
    int nodeOrder = 0;
    int stateIcon = 0;
    NoteData note;
    std::vector<ArchiveNode> children;
};

struct HtmlIndexEntry {
    std::string title;
    std::string relativeHref; // URL-encoded relative POSIX href (e.g. "sub/index.html" or "note.html")
    bool isFolder = false;
    std::vector<HtmlIndexEntry> children;
};

// --- Style encoding/decoding helpers (V2 32-bit + V1 16-bit compatibility) ---
uint32_t PackStyleEntry(int styleId, int bytePos);
std::pair<int, int> UnpackStyleEntry(uint32_t compressed);
std::vector<unsigned char> EncodeStyleBlobV2(const std::vector<uint32_t>& styleData);
std::vector<uint32_t> DecodeStyleBlob(const void* blobData, int totalBytes);

// Converts compressed transition entries into sorted non-overlapping byte ranges covering [0, contentLen).
std::vector<StyleRun> ExpandStyleRuns(const std::vector<uint32_t>& styleData, size_t contentByteLen);
// Converts style runs into compressed transition entries suitable for STYLEDATA.
std::vector<uint32_t> CompressStyleRuns(const std::vector<StyleRun>& runs);

// --- Sanitization & formatting helpers ---
std::string EscapeHtml(const std::string& input);
std::string EscapeYamlDoubleQuoted(const std::string& input);
std::string UrlEncodePathSegment(const std::string& segment);
bool IsSafeHttpUrl(const std::string& url);
std::string NormalizeTimestampToSqlite(const std::string& raw);
bool IsValidStyleId(int styleId);

// --- Exporters ---
std::string ExportNoteToMarkdown(const NoteData& note);
std::string ExportNoteToHtml(const NoteData& note, const std::string& backLinkHref = "");
std::string ExportFolderIndexToHtml(
    const std::string& folderTitle,
    const std::vector<HtmlIndexEntry>& entries,
    const std::string& parentIndexHref = ""
);
std::string SerializeArchiveToJson(const ArchiveNode& root, const std::string& exportedAt = "");

// --- Importers ---
NoteData ImportNoteFromMarkdown(const std::string& rawUtf8, const std::string& fallbackTitle);
NoteData ImportNoteFromHtml(const std::string& rawUtf8, const std::string& fallbackTitle);
bool DeserializeArchiveFromJson(const std::string& rawUtf8, ArchiveNode& outRoot, std::string& outError);

} // namespace wxnp
