#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FileUrlValidator {

enum class ExtensionPolicy {
    SafeOpen,
    ImagePreview,
};

namespace detail {

constexpr wchar_t AsciiToLower(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

constexpr bool IsAsciiAlpha(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

constexpr bool IsSlash(wchar_t ch) noexcept {
    return ch == L'/' || ch == L'\\';
}

inline int HexValue(wchar_t ch) noexcept {
    if (ch >= L'0' && ch <= L'9') return ch - L'0';
    if (ch >= L'a' && ch <= L'f') return 10 + (ch - L'a');
    if (ch >= L'A' && ch <= L'F') return 10 + (ch - L'A');
    return -1;
}

inline bool EqualsIgnoreCaseAscii(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (AsciiToLower(a[i]) != AsciiToLower(b[i])) return false;
    }
    return true;
}

inline bool StartsWithIgnoreCaseAscii(std::wstring_view str, std::wstring_view prefix) noexcept {
    if (str.size() < prefix.size()) return false;
    return EqualsIgnoreCaseAscii(str.substr(0, prefix.size()), prefix);
}

inline bool HasControlCharOrIllegalWindowsChar(std::wstring_view s, bool allowColonAtDrivePos) noexcept {
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch < 0x20 || ch == 0x7F) return true;
        if (ch == L'?' || ch == L'*' || ch == L'<' || ch == L'>' || ch == L'"' || ch == L'|') {
            return true;
        }
        if (ch == L':' && !(allowColonAtDrivePos && i == 1)) {
            return true;
        }
    }
    return false;
}

inline bool IsReservedWindowsDeviceName(std::wstring_view component) noexcept {
    // Strip extension (everything from first '.') to match Windows DOS device name rules.
    size_t dotPos = component.find(L'.');
    std::wstring_view stem = (dotPos == std::wstring_view::npos) ? component : component.substr(0, dotPos);
    if (stem.empty()) return false;

    static constexpr std::array<std::wstring_view, 22> kReserved = {
        L"con", L"prn", L"aux", L"nul",
        L"com1", L"com2", L"com3", L"com4", L"com5", L"com6", L"com7", L"com8", L"com9",
        L"lpt1", L"lpt2", L"lpt3", L"lpt4", L"lpt5", L"lpt6", L"lpt7", L"lpt8", L"lpt9"
    };
    for (std::wstring_view r : kReserved) {
        if (EqualsIgnoreCaseAscii(stem, r)) return true;
    }
    return false;
}

inline bool HasTrailingDotOrSpace(std::wstring_view component) noexcept {
    return !component.empty() && (component.back() == L'.' || component.back() == L' ');
}

inline bool IsDrivePrefix(std::wstring_view s) noexcept {
    return s.size() >= 3 && IsAsciiAlpha(s[0]) && s[1] == L':' && IsSlash(s[2]);
}

inline void AppendCodePoint(std::wstring& out, uint32_t cp) {
    if constexpr (sizeof(wchar_t) == 2) {
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<wchar_t>(cp));
        } else {
            uint32_t v = cp - 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800u | (v >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00u | (v & 0x3FFu)));
        }
    } else {
        out.push_back(static_cast<wchar_t>(cp));
    }
}

// Normalize a local Windows directory path (must be a local drive path like C:\dir\sub).
inline std::optional<std::wstring> NormalizeLocalDriveDir(std::wstring_view dir) {
    if (dir.empty()) return std::nullopt;
    // Reject UNC and device prefixes immediately.
    if (dir.size() >= 2 && IsSlash(dir[0]) && IsSlash(dir[1])) return std::nullopt;
    if (!IsDrivePrefix(dir)) return std::nullopt;
    if (HasControlCharOrIllegalWindowsChar(dir, /*allowColonAtDrivePos=*/true)) return std::nullopt;

    wchar_t drive = static_cast<wchar_t>(
        (dir[0] >= L'a' && dir[0] <= L'z') ? (dir[0] - L'a' + L'A') : dir[0]);

    std::vector<std::wstring> segments;
    size_t pos = 3;
    while (pos < dir.size()) {
        while (pos < dir.size() && IsSlash(dir[pos])) ++pos;
        if (pos >= dir.size()) break;
        size_t next = pos;
        while (next < dir.size() && !IsSlash(dir[next])) ++next;
        std::wstring_view seg = dir.substr(pos, next - pos);
        pos = next;

        if (seg == L".") {
            continue;
        }
        if (seg == L"..") {
            if (segments.empty()) return std::nullopt;
            segments.pop_back();
            continue;
        }
        if (HasTrailingDotOrSpace(seg) || IsReservedWindowsDeviceName(seg)) {
            return std::nullopt;
        }
        segments.emplace_back(seg);
    }

    std::wstring result;
    result.push_back(drive);
    result.push_back(L':');
    for (const auto& seg : segments) {
        result.push_back(L'\\');
        result.append(seg);
    }
    if (segments.empty()) {
        result.push_back(L'\\');
    }
    return result;
}

} // namespace detail

inline bool IsFileUrl(std::wstring_view url) noexcept {
    return detail::StartsWithIgnoreCaseAscii(url, L"file://");
}

inline bool IsSafeWebUrl(std::wstring_view url) noexcept {
    if (url.empty()) return false;
    for (wchar_t ch : url) {
        if (ch <= 0x20 || ch == 0x7F) return false;
    }

    static constexpr std::array<std::wstring_view, 4> kAllowedPrefixes = {
        L"https://",
        L"http://",
        L"www.",
        L"ftp://"
    };
    for (std::wstring_view prefix : kAllowedPrefixes) {
        if (detail::StartsWithIgnoreCaseAscii(url, prefix)) {
            return url.size() > prefix.size();
        }
    }
    return false;
}

inline std::optional<std::wstring> PercentDecode(std::wstring_view input) {
    std::wstring out;
    out.reserve(input.size());

    size_t i = 0;
    while (i < input.size()) {
        if (input[i] == L'%' && i + 2 < input.size()) {
            int hi = detail::HexValue(input[i + 1]);
            int lo = detail::HexValue(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                uint8_t b0 = static_cast<uint8_t>((hi << 4) | lo);
                if (b0 == 0x00 || b0 < 0x20 || b0 == 0x7F) {
                    return std::nullopt;
                }
                if (b0 < 0x80) {
                    out.push_back(static_cast<wchar_t>(b0));
                    i += 3;
                    continue;
                }

                // Attempt UTF-8 multi-byte percent-encoded sequence decoding.
                size_t expectedLen = 0;
                uint32_t cp = 0;
                uint32_t minCp = 0;
                if ((b0 & 0xE0) == 0xC0) {
                    expectedLen = 2;
                    cp = b0 & 0x1Fu;
                    minCp = 0x80u;
                } else if ((b0 & 0xF0) == 0xE0) {
                    expectedLen = 3;
                    cp = b0 & 0x0Fu;
                    minCp = 0x800u;
                } else if ((b0 & 0xF8) == 0xF0) {
                    expectedLen = 4;
                    cp = b0 & 0x07u;
                    minCp = 0x10000u;
                }

                bool decodedUtf8 = false;
                if (expectedLen >= 2 && i + expectedLen * 3 <= input.size()) {
                    bool ok = true;
                    for (size_t k = 1; k < expectedLen; ++k) {
                        size_t offset = i + k * 3;
                        if (input[offset] != L'%') {
                            ok = false;
                            break;
                        }
                        int kh = detail::HexValue(input[offset + 1]);
                        int kl = detail::HexValue(input[offset + 2]);
                        if (kh < 0 || kl < 0) {
                            ok = false;
                            break;
                        }
                        uint8_t bk = static_cast<uint8_t>((kh << 4) | kl);
                        if ((bk & 0xC0) != 0x80) {
                            ok = false;
                            break;
                        }
                        cp = (cp << 6) | (bk & 0x3Fu);
                    }
                    if (ok && cp >= minCp && cp <= 0x10FFFFu && !(cp >= 0xD800u && cp <= 0xDFFFu)) {
                        detail::AppendCodePoint(out, cp);
                        i += expectedLen * 3;
                        decodedUtf8 = true;
                    }
                }
                if (decodedUtf8) {
                    continue;
                }
            }
        }
        wchar_t ch = input[i];
        if (ch < 0x20 || ch == 0x7F) {
            return std::nullopt;
        }
        out.push_back(ch);
        ++i;
    }

    return out;
}

inline std::wstring ExtractLowerExtension(std::wstring_view path) {
    size_t lastSlash = path.find_last_of(L"/\\");
    std::wstring_view filename = (lastSlash == std::wstring_view::npos) ? path : path.substr(lastSlash + 1);

    // Strip any trailing dots or spaces defensively when computing extension.
    while (!filename.empty() && (filename.back() == L'.' || filename.back() == L' ')) {
        filename.remove_suffix(1);
    }

    size_t dotPos = filename.find_last_of(L'.');
    if (dotPos == std::wstring_view::npos || dotPos == 0 || dotPos + 1 >= filename.size()) {
        return {};
    }

    std::wstring ext;
    ext.reserve(filename.size() - dotPos);
    for (wchar_t ch : filename.substr(dotPos)) {
        ext.push_back(detail::AsciiToLower(ch));
    }
    return ext;
}

inline bool IsAllowedExtension(std::wstring_view path, ExtensionPolicy policy) {
    std::wstring ext = ExtractLowerExtension(path);
    if (ext.empty()) return false;

    static constexpr std::array<std::wstring_view, 5> kImagePreviewExts = {
        L".png", L".jpg", L".jpeg", L".bmp", L".webp"
    };

    if (policy == ExtensionPolicy::ImagePreview) {
        return std::find(kImagePreviewExts.begin(), kImagePreviewExts.end(), ext) != kImagePreviewExts.end();
    }

    static constexpr std::array<std::wstring_view, 43> kSafeOpenExts = {
        // Raster images
        L".png", L".jpg", L".jpeg", L".bmp", L".webp", L".gif", L".tif", L".tiff", L".ico",
        // Plain text and structured text/notes
        L".txt", L".md", L".markdown", L".log", L".csv", L".json", L".xml", L".yaml", L".yml",
        L".ini", L".toml", L".rtf",
        // Non-macro documents and e-books
        L".pdf", L".doc", L".docx", L".xls", L".xlsx", L".ppt", L".pptx",
        L".odt", L".ods", L".odp", L".epub",
        // Non-executable audio/video media
        L".mp3", L".wav", L".flac", L".ogg", L".m4a",
        L".mp4", L".mkv", L".avi", L".mov", L".webm"
    };

    return std::find(kSafeOpenExts.begin(), kSafeOpenExts.end(), ext) != kSafeOpenExts.end();
}

// Validates a single path candidate (after stripping "file://") and returns the
// canonical local Windows path (X:\...) if and only if it is local, non-UNC,
// non-device, free of traversal/trailing-dot bypasses, and passes the extension policy.
inline std::optional<std::wstring> ValidateAndResolveLocalPathCandidate(
    std::wstring_view pathPart,
    std::wstring_view portableImagesFold,
    ExtensionPolicy policy) {
    if (pathPart.empty()) return std::nullopt;

    // 1. Immediately reject UNC paths (\\..., //..., /\..., \/...) and Windows device paths (\\?\, \\.\).
    if (pathPart.size() >= 2 && detail::IsSlash(pathPart[0]) && detail::IsSlash(pathPart[1])) {
        return std::nullopt;
    }

    // 2. Portable relative path: ./<filename> or ./wxNotePadFiles/<filename>
    if (pathPart.size() >= 2 && pathPart[0] == L'.' && detail::IsSlash(pathPart[1])) {
        if (detail::HasControlCharOrIllegalWindowsChar(pathPart, /*allowColonAtDrivePos=*/false)) {
            return std::nullopt;
        }
        auto normalizedBase = detail::NormalizeLocalDriveDir(portableImagesFold);
        if (!normalizedBase.has_value()) {
            return std::nullopt;
        }

        std::wstring_view rel = pathPart.substr(2);
        // Reject leading slash after "./" (e.g. ".//..." or "./\...")
        if (rel.empty() || detail::IsSlash(rel[0])) {
            return std::nullopt;
        }

        // Split relative segments and reject any traversal or unexpected nesting.
        std::vector<std::wstring_view> relSegments;
        size_t pos = 0;
        while (pos < rel.size()) {
            size_t next = pos;
            while (next < rel.size() && !detail::IsSlash(rel[next])) ++next;
            std::wstring_view seg = rel.substr(pos, next - pos);
            if (seg.empty() || seg == L"." || seg == L"..") {
                return std::nullopt;
            }
            if (detail::HasTrailingDotOrSpace(seg) || detail::IsReservedWindowsDeviceName(seg)) {
                return std::nullopt;
            }
            relSegments.push_back(seg);
            if (next == rel.size()) break;
            pos = next + 1;
            // Reject trailing slash (directory, not file)
            if (pos >= rel.size()) return std::nullopt;
        }

        std::wstring_view fileName;
        if (relSegments.size() == 1) {
            fileName = relSegments[0];
        } else if (relSegments.size() == 2 && detail::EqualsIgnoreCaseAscii(relSegments[0], L"wxNotePadFiles")) {
            fileName = relSegments[1];
        } else {
            return std::nullopt;
        }

        std::wstring resolved = *normalizedBase;
        if (!resolved.empty() && resolved.back() != L'\\') {
            resolved.push_back(L'\\');
        }
        resolved.append(fileName);

        // Verify canonical result remains strictly inside portableImagesFold and on a local drive.
        std::wstring expectedPrefix = *normalizedBase;
        if (!expectedPrefix.empty() && expectedPrefix.back() != L'\\') {
            expectedPrefix.push_back(L'\\');
        }
        if (!detail::IsDrivePrefix(resolved) || !detail::StartsWithIgnoreCaseAscii(resolved, expectedPrefix)) {
            return std::nullopt;
        }

        if (!IsAllowedExtension(resolved, policy)) {
            return std::nullopt;
        }
        return resolved;
    }

    // 3. Local absolute drive path:
    //    Accepts either "C:/path/file.ext" (drag-and-drop format) or "/C:/path/file.ext" (RFC 8089 file:///C:/...).
    //    Any other prefix (such as "host/share/file.ext", "localhost/C:/...", "\\server\share", "//server/share",
    //    "\\?\C:\...", "\\.\C:\...") is rejected here without touching the filesystem.
    std::wstring_view localPath = pathPart;
    if (localPath[0] == L'/') {
        localPath.remove_prefix(1);
    }

    if (!detail::IsDrivePrefix(localPath)) {
        return std::nullopt;
    }
    if (detail::HasControlCharOrIllegalWindowsChar(localPath, /*allowColonAtDrivePos=*/true)) {
        return std::nullopt;
    }

    wchar_t drive = static_cast<wchar_t>(
        (localPath[0] >= L'a' && localPath[0] <= L'z') ? (localPath[0] - L'a' + L'A') : localPath[0]);

    // Reject trailing slash (directory, not a file)
    if (detail::IsSlash(localPath.back())) {
        return std::nullopt;
    }

    std::vector<std::wstring> segments;
    size_t pos = 3;
    while (pos < localPath.size()) {
        while (pos < localPath.size() && detail::IsSlash(localPath[pos])) ++pos;
        if (pos >= localPath.size()) break;
        size_t next = pos;
        while (next < localPath.size() && !detail::IsSlash(localPath[next])) ++next;
        std::wstring_view seg = localPath.substr(pos, next - pos);
        pos = next;

        if (seg == L".") {
            continue;
        }
        if (seg == L"..") {
            if (segments.empty()) return std::nullopt;
            segments.pop_back();
            continue;
        }
        if (detail::HasTrailingDotOrSpace(seg) || detail::IsReservedWindowsDeviceName(seg)) {
            return std::nullopt;
        }
        segments.emplace_back(seg);
    }

    if (segments.empty()) {
        return std::nullopt;
    }

    std::wstring canonical;
    canonical.push_back(drive);
    canonical.push_back(L':');
    for (const auto& seg : segments) {
        canonical.push_back(L'\\');
        canonical.append(seg);
    }

    if (!detail::IsDrivePrefix(canonical)) {
        return std::nullopt;
    }
    if (!IsAllowedExtension(canonical, policy)) {
        return std::nullopt;
    }
    return canonical;
}

// Parses a file:// URL (case-insensitive scheme) and returns up to two validated
// local canonical path candidates (percent-decoded first, then raw fallback for
// filenames containing literal "%20"). Returns an empty vector if the URL is
// rejected, so callers never touch the filesystem for blocked paths.
inline std::vector<std::wstring> ResolveLocalFileUrlCandidates(
    std::wstring_view url,
    std::wstring_view portableImagesFold,
    ExtensionPolicy policy) {
    std::vector<std::wstring> candidates;
    if (!IsFileUrl(url)) {
        return candidates;
    }

    std::wstring_view rawPath = url.substr(7);
    if (rawPath.empty()) {
        return candidates;
    }

    // Reject if the raw path itself starts with UNC/device markers before decoding.
    if (rawPath.size() >= 2 && detail::IsSlash(rawPath[0]) && detail::IsSlash(rawPath[1])) {
        return candidates;
    }

    auto decoded = PercentDecode(rawPath);
    if (!decoded.has_value()) {
        return candidates;
    }

    auto resolved = ValidateAndResolveLocalPathCandidate(*decoded, portableImagesFold, policy);
    if (!resolved.has_value()) {
        return candidates;
    }
    candidates.push_back(std::move(*resolved));

    if (auto resolvedRaw = ValidateAndResolveLocalPathCandidate(rawPath, portableImagesFold, policy);
        resolvedRaw.has_value() && !detail::EqualsIgnoreCaseAscii(candidates[0], *resolvedRaw)) {
        candidates.push_back(std::move(*resolvedRaw));
    }

    return candidates;
}

} // namespace FileUrlValidator
