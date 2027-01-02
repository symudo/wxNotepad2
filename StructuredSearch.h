#pragma once

#include "CardViewHelpers.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include <optional>
#include <sqlite3.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace StructuredSearch {

enum class DateFilterOp {
    ExactDay,
    GreaterOrEqual,
    LessOrEqual,
    GreaterThan,
    LessThan,
    Range
};

struct CalendarDate {
    int year = 0;
    int month = 0;
    int day = 0;

    bool operator==(const CalendarDate&) const = default;
    auto operator<=>(const CalendarDate&) const = default;
};

struct DateFilter {
    DateFilterOp op = DateFilterOp::ExactDay;
    CalendarDate startDate;
    CalendarDate endDate;
    // Half-open UTC bounds formatted as "YYYY-MM-DD HH:MM:SS":
    //   utcMinInclusive: col >= utcMinInclusive
    //   utcMaxExclusive: col < utcMaxExclusive
    std::optional<std::string> utcMinInclusive;
    std::optional<std::string> utcMaxExclusive;
};

struct ParsedSearchQuery {
    std::vector<std::string> freeTerms;
    std::vector<std::string> includeTags;
    std::vector<std::string> excludeTags;
    std::vector<std::string> folders;
    std::vector<DateFilter> createdFilters;
    std::vector<DateFilter> updatedFilters;
    std::vector<std::string> titleTerms;
    std::vector<std::string> excludeTerms;
    bool hasOperators = false;
    bool hasQuotedFreeTerms = false;
    std::string rawTrimmed;

    bool HasAnyFilter() const {
        return !includeTags.empty()
            || !excludeTags.empty()
            || !folders.empty()
            || !createdFilters.empty()
            || !updatedFilters.empty()
            || !titleTerms.empty()
            || !excludeTerms.empty();
    }

    bool HasFreeTerms() const {
        return !freeTerms.empty();
    }

    bool IsFilterOnly() const {
        return freeTerms.empty() && HasAnyFilter();
    }

    std::string BuildFts5QueryUtf8() const {
        std::string result;
        for (const auto& term : freeTerms) {
            if (term.empty()) {
                continue;
            }
            if (!result.empty()) {
                result.push_back(' ');
            }
            result.push_back('"');
            for (char c : term) {
                if (c == '"') {
                    result.append("\"\"");
                } else {
                    result.push_back(c);
                }
            }
            result.push_back('"');
        }
        return result;
    }

    std::string JoinedFreeTerms() const {
        std::string joined;
        for (size_t i = 0; i < freeTerms.size(); ++i) {
            if (i > 0) {
                joined.push_back(' ');
            }
            joined.append(freeTerms[i]);
        }
        return joined;
    }

    // Returns the text that should be passed to the editor's in-note search jump / highlight bar:
    // preserves rawTrimmed for plain queries, strips operators to free terms for structured queries,
    // and returns empty for filter-only queries (e.g. "tag:work").
    std::string JumpHighlightQueryUtf8() const {
        if (!hasOperators && !hasQuotedFreeTerms) {
            return rawTrimmed;
        }
        return JoinedFreeTerms();
    }
};

namespace detail {

inline bool IsAsciiSpace(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

inline std::string TrimAsciiWhitespace(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && IsAsciiSpace(s[start])) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && IsAsciiSpace(s[end - 1])) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

inline std::string AsciiLower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc >= 'A' && uc <= 'Z') {
            out.push_back(static_cast<char>(uc + ('a' - 'A')));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

inline char32_t LowerCodePoint(char32_t cp) {
    if (cp >= U'A' && cp <= U'Z') {
        return cp + (U'a' - U'A');
    }
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) {
        return cp + 0x20;
    }
    if (cp >= 0x0391 && cp <= 0x03A9 && cp != 0x03A2) {
        return cp + 0x20;
    }
    if (cp >= 0x0410 && cp <= 0x042F) {
        return cp + 0x20;
    }
    return cp;
}

inline std::u32string DecodeUtf8Lower(std::string_view utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    const auto isCont = [](unsigned char b) {
        return (b & 0xC0) == 0x80;
    };
    size_t i = 0;
    while (i < utf8.size()) {
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        char32_t cp = 0xFFFD;
        if (c < 0x80) {
            cp = c;
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            const unsigned char c1 = static_cast<unsigned char>(utf8[i + 1]);
            if (isCont(c1)) {
                const char32_t decoded = ((c & 0x1F) << 6) | (c1 & 0x3F);
                if (decoded >= 0x80) {
                    cp = decoded;
                    i += 2;
                } else {
                    ++i;
                }
            } else {
                ++i;
            }
        } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            const unsigned char c1 = static_cast<unsigned char>(utf8[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(utf8[i + 2]);
            if (isCont(c1) && isCont(c2)) {
                const char32_t decoded = ((c & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
                if (decoded >= 0x800 && !(decoded >= 0xD800 && decoded <= 0xDFFF)) {
                    cp = decoded;
                    i += 3;
                } else {
                    ++i;
                }
            } else {
                ++i;
            }
        } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            const unsigned char c1 = static_cast<unsigned char>(utf8[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(utf8[i + 2]);
            const unsigned char c3 = static_cast<unsigned char>(utf8[i + 3]);
            if (isCont(c1) && isCont(c2) && isCont(c3)) {
                const char32_t decoded =
                    ((c & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
                if (decoded >= 0x10000 && decoded <= 0x10FFFF) {
                    cp = decoded;
                    i += 4;
                } else {
                    ++i;
                }
            } else {
                ++i;
            }
        } else {
            ++i;
        }
        out.push_back(LowerCodePoint(cp));
    }
    return out;
}

inline bool HasNonAsciiBytes(std::string_view s) {
    for (char ch : s) {
        if (static_cast<unsigned char>(ch) >= 0x80) {
            return true;
        }
    }
    return false;
}

inline std::string_view ColumnTextView(sqlite3_stmt* stmt, int col) {
    const unsigned char* text = sqlite3_column_text(stmt, col);
    if (!text) {
        return {};
    }
    const int bytes = sqlite3_column_bytes(stmt, col);
    if (bytes <= 0) {
        return {};
    }
    return std::string_view(reinterpret_cast<const char*>(text), static_cast<size_t>(bytes));
}

inline std::string ColumnTextString(sqlite3_stmt* stmt, int col) {
    const std::string_view view = ColumnTextView(stmt, col);
    return std::string(view);
}

inline bool ContainsIgnoreCaseUtf8(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    return DecodeUtf8Lower(haystack).find(DecodeUtf8Lower(needle)) != std::u32string::npos;
}

inline std::string EscapeLikePattern(std::string_view raw) {
    std::string escaped;
    escaped.reserve(raw.size() + 4);
    escaped.push_back('%');
    for (char ch : raw) {
        if (ch == '\\' || ch == '%' || ch == '_') {
            escaped.push_back('\\');
        }
        escaped.push_back(ch);
    }
    escaped.push_back('%');
    return escaped;
}

inline std::optional<CalendarDate> ParseIsoDate(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') {
        return std::nullopt;
    }
    auto parseDigits = [&](size_t pos, size_t len) -> std::optional<int> {
        int val = 0;
        for (size_t i = 0; i < len; ++i) {
            char c = s[pos + i];
            if (c < '0' || c > '9') {
                return std::nullopt;
            }
            val = val * 10 + (c - '0');
        }
        return val;
    };

    auto y = parseDigits(0, 4);
    auto m = parseDigits(5, 2);
    auto d = parseDigits(8, 2);
    if (!y || !m || !d) {
        return std::nullopt;
    }
    if (*y < 1970 || *y > 9999) {
        return std::nullopt;
    }

    const std::chrono::year_month_day ymd{
        std::chrono::year{ *y },
        std::chrono::month{ static_cast<unsigned>(*m) },
        std::chrono::day{ static_cast<unsigned>(*d) }
    };
    if (!ymd.ok()) {
        return std::nullopt;
    }
    return CalendarDate{ *y, *m, *d };
}

inline CalendarDate NextCalendarDay(const CalendarDate& date) {
    const std::chrono::year_month_day ymd{
        std::chrono::year{ date.year },
        std::chrono::month{ static_cast<unsigned>(date.month) },
        std::chrono::day{ static_cast<unsigned>(date.day) }
    };
    const std::chrono::sys_days nextDays = std::chrono::sys_days{ ymd } + std::chrono::days{ 1 };
    const std::chrono::year_month_day nextYmd{ nextDays };
    return CalendarDate{
        static_cast<int>(nextYmd.year()),
        static_cast<int>(static_cast<unsigned>(nextYmd.month())),
        static_cast<int>(static_cast<unsigned>(nextYmd.day()))
    };
}

inline std::optional<std::string> FormatUtcEpochSeconds(std::int64_t epochSec) {
    const std::chrono::sys_seconds tp{ std::chrono::seconds{ epochSec } };
    const auto dp = std::chrono::floor<std::chrono::days>(tp);
    const std::chrono::year_month_day ymd{ dp };
    const std::chrono::hh_mm_ss hms{ tp - dp };
    const int year = static_cast<int>(ymd.year());
    if (year < 0 || year > 9999) {
        return std::nullopt;
    }
    char buf[32]{};
    const int n = std::snprintf(
        buf,
        sizeof(buf),
        "%04d-%02u-%02u %02d:%02d:%02d",
        year,
        static_cast<unsigned>(ymd.month()),
        static_cast<unsigned>(ymd.day()),
        static_cast<int>(hms.hours().count()),
        static_cast<int>(hms.minutes().count()),
        static_cast<int>(hms.seconds().count())
    );
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(buf)) {
        return std::nullopt;
    }
    return std::string(buf, static_cast<size_t>(n));
}

// Converts local midnight (YYYY-MM-DD 00:00:00) to a UTC "YYYY-MM-DD HH:MM:SS" string.
// When tzOffsetMinutes is provided (e.g. +480 for UTC+8, -480 for UTC-8), uses that fixed offset;
// otherwise uses std::chrono::current_zone() (DST- and pre-epoch-safe) with a std::mktime fallback.
inline std::optional<std::string> LocalDayStartToUtcString(
    const CalendarDate& date,
    std::optional<int> tzOffsetMinutes = std::nullopt
) {
    const std::chrono::year_month_day ymd{
        std::chrono::year{ date.year },
        std::chrono::month{ static_cast<unsigned>(date.month) },
        std::chrono::day{ static_cast<unsigned>(date.day) }
    };
    if (!ymd.ok()) {
        return std::nullopt;
    }

    if (tzOffsetMinutes.has_value()) {
        const auto localMidnightAsUtc = std::chrono::sys_days{ ymd }.time_since_epoch();
        const std::int64_t localSec = std::chrono::duration_cast<std::chrono::seconds>(localMidnightAsUtc).count();
        const std::int64_t utcSec = localSec - static_cast<std::int64_t>(*tzOffsetMinutes) * 60;
        return FormatUtcEpochSeconds(utcSec);
    }

    try {
        const std::chrono::time_zone* tz = std::chrono::current_zone();
        if (tz) {
            const std::chrono::local_seconds localMidnight{ std::chrono::local_days{ ymd } };
            const std::chrono::local_info info = tz->get_info(localMidnight);
            std::chrono::sys_seconds utcTp;
            if (info.result == std::chrono::local_info::nonexistent) {
                utcTp = info.first.end;
            } else {
                // For unique or ambiguous (fall-back) midnight, earliest occurrence starts the local day.
                utcTp = std::chrono::sys_seconds{ localMidnight.time_since_epoch() - info.first.offset };
            }
            return FormatUtcEpochSeconds(utcTp.time_since_epoch().count());
        }
    } catch (...) {
        // Fall back to C time API if the platform tzdb is unavailable.
    }

    std::tm localTm{};
    localTm.tm_year = date.year - 1900;
    localTm.tm_mon = date.month - 1;
    localTm.tm_mday = date.day;
    localTm.tm_hour = 0;
    localTm.tm_min = 0;
    localTm.tm_sec = 0;
    localTm.tm_isdst = -1;
    const std::time_t epoch = std::mktime(&localTm);
    if (epoch != static_cast<std::time_t>(-1)) {
        return FormatUtcEpochSeconds(static_cast<std::int64_t>(epoch));
    }

    // Fallback for pre-epoch local midnight (e.g. 1970-01-01 in positive UTC offsets on Windows _mktime64):
    // probe 1970-01-02 00:00:00 local (always >= 0 in every real timezone) to recover the offset.
    if (date.year == 1970 && date.month == 1 && date.day == 1) {
        std::tm nextDayTm{};
        nextDayTm.tm_year = 70;
        nextDayTm.tm_mon = 0;
        nextDayTm.tm_mday = 2;
        nextDayTm.tm_hour = 0;
        nextDayTm.tm_min = 0;
        nextDayTm.tm_sec = 0;
        nextDayTm.tm_isdst = -1;
        const std::time_t nextEpoch = std::mktime(&nextDayTm);
        if (nextEpoch != static_cast<std::time_t>(-1)) {
            return FormatUtcEpochSeconds(static_cast<std::int64_t>(nextEpoch) - 86400);
        }
    }
    return std::nullopt;
}

inline std::optional<DateFilter> ParseDateFilterValue(
    std::string_view value,
    std::optional<int> tzOffsetMinutes = std::nullopt
) {
    if (value.empty()) {
        return std::nullopt;
    }

    DateFilter filter;
    const size_t dotsPos = value.find("..");
    if (dotsPos != std::string_view::npos) {
        const auto startOpt = ParseIsoDate(value.substr(0, dotsPos));
        const auto endOpt = ParseIsoDate(value.substr(dotsPos + 2));
        if (!startOpt || !endOpt || *startOpt > *endOpt) {
            return std::nullopt;
        }
        filter.op = DateFilterOp::Range;
        filter.startDate = *startOpt;
        filter.endDate = *endOpt;
        filter.utcMinInclusive = LocalDayStartToUtcString(*startOpt, tzOffsetMinutes);
        filter.utcMaxExclusive = LocalDayStartToUtcString(NextCalendarDay(*endOpt), tzOffsetMinutes);
        if (!filter.utcMinInclusive || !filter.utcMaxExclusive) {
            return std::nullopt;
        }
        return filter;
    }

    std::string_view datePart = value;
    if (value.starts_with(">=")) {
        filter.op = DateFilterOp::GreaterOrEqual;
        datePart = value.substr(2);
    } else if (value.starts_with("<=")) {
        filter.op = DateFilterOp::LessOrEqual;
        datePart = value.substr(2);
    } else if (value.starts_with(">")) {
        filter.op = DateFilterOp::GreaterThan;
        datePart = value.substr(1);
    } else if (value.starts_with("<")) {
        filter.op = DateFilterOp::LessThan;
        datePart = value.substr(1);
    } else {
        filter.op = DateFilterOp::ExactDay;
    }

    const auto dateOpt = ParseIsoDate(datePart);
    if (!dateOpt) {
        return std::nullopt;
    }
    filter.startDate = *dateOpt;
    filter.endDate = *dateOpt;

    switch (filter.op) {
    case DateFilterOp::ExactDay:
        filter.utcMinInclusive = LocalDayStartToUtcString(*dateOpt, tzOffsetMinutes);
        filter.utcMaxExclusive = LocalDayStartToUtcString(NextCalendarDay(*dateOpt), tzOffsetMinutes);
        if (!filter.utcMinInclusive || !filter.utcMaxExclusive) {
            return std::nullopt;
        }
        break;
    case DateFilterOp::GreaterOrEqual:
        filter.utcMinInclusive = LocalDayStartToUtcString(*dateOpt, tzOffsetMinutes);
        if (!filter.utcMinInclusive) {
            return std::nullopt;
        }
        break;
    case DateFilterOp::GreaterThan:
        filter.utcMinInclusive = LocalDayStartToUtcString(NextCalendarDay(*dateOpt), tzOffsetMinutes);
        if (!filter.utcMinInclusive) {
            return std::nullopt;
        }
        break;
    case DateFilterOp::LessOrEqual:
        filter.utcMaxExclusive = LocalDayStartToUtcString(NextCalendarDay(*dateOpt), tzOffsetMinutes);
        if (!filter.utcMaxExclusive) {
            return std::nullopt;
        }
        break;
    case DateFilterOp::LessThan:
        filter.utcMaxExclusive = LocalDayStartToUtcString(*dateOpt, tzOffsetMinutes);
        if (!filter.utcMaxExclusive) {
            return std::nullopt;
        }
        break;
    case DateFilterOp::Range:
        break;
    }
    return filter;
}

struct RawToken {
    std::string raw;
    std::string unquoted;
    bool hadQuotes = false;
};

inline bool IsFolderTokenPrefix(std::string_view prefix) {
    if (!prefix.empty() && prefix.front() == '-') {
        prefix.remove_prefix(1);
    }
    return AsciiLower(prefix) == "folder:";
}

inline std::optional<size_t> FindClosingQuote(
    std::string_view input,
    size_t openQuotePos,
    bool treatTrailingBackslashAsLiteral) {
    const size_t n = input.size();
    size_t j = openQuotePos + 1;
    while (j < n) {
        if (input[j] == '\\' && j + 1 < n && input[j + 1] == '\\') {
            j += 2;
            continue;
        }
        if (input[j] == '\\' && j + 1 < n && input[j + 1] == '"') {
            // For folder: tokens, a trailing \" immediately before end-of-input or whitespace
            // (e.g. folder:"C:\Notes\" tag:work) closes the quote while preserving the backslash.
            if (treatTrailingBackslashAsLiteral && (j + 2 == n || IsAsciiSpace(input[j + 2]))) {
                return j + 1;
            }
            j += 2;
            continue;
        }
        if (input[j] == '"') {
            return j;
        }
        ++j;
    }
    return std::nullopt;
}

// Tokenizes input on ASCII whitespace while keeping quoted segments together,
// including operator values such as tag:"project alpha" or -"draft copy".
// Unclosed quotes are treated as literal characters so subsequent operators are not swallowed,
// and trailing Windows path backslashes in folder: tokens (e.g. folder:"C:\Notes\") close cleanly.
inline std::vector<RawToken> TokenizeSearchInput(std::string_view input) {
    std::vector<RawToken> tokens;
    size_t i = 0;
    const size_t n = input.size();
    while (i < n) {
        while (i < n && IsAsciiSpace(input[i])) {
            ++i;
        }
        if (i >= n) {
            break;
        }

        const size_t start = i;
        std::string unquoted;
        bool inQuotes = false;
        bool hadQuotes = false;
        bool treatTrailingBackslashAsLiteral = false;
        while (i < n) {
            char ch = input[i];
            if (inQuotes) {
                if (ch == '\\' && i + 1 < n && input[i + 1] == '\\') {
                    if (treatTrailingBackslashAsLiteral) {
                        unquoted.append("\\\\");
                    } else {
                        unquoted.push_back('\\');
                    }
                    i += 2;
                    continue;
                }
                if (ch == '\\' && i + 1 < n && input[i + 1] == '"') {
                    if (treatTrailingBackslashAsLiteral && (i + 2 == n || IsAsciiSpace(input[i + 2]))) {
                        unquoted.push_back('\\');
                        inQuotes = false;
                        i += 2;
                        continue;
                    }
                    unquoted.push_back('"');
                    i += 2;
                    continue;
                }
                if (ch == '"') {
                    inQuotes = false;
                    ++i;
                    continue;
                }
                unquoted.push_back(ch);
                ++i;
            } else {
                if (IsAsciiSpace(ch)) {
                    break;
                }
                if (ch == '"') {
                    const bool isFolderPrefix = IsFolderTokenPrefix(unquoted);
                    if (FindClosingQuote(input, i, isFolderPrefix).has_value()) {
                        inQuotes = true;
                        hadQuotes = true;
                        treatTrailingBackslashAsLiteral = isFolderPrefix;
                        ++i;
                        continue;
                    }
                }
                unquoted.push_back(ch);
                ++i;
            }
        }

        tokens.push_back(RawToken{
            std::string(input.substr(start, i - start)),
            std::move(unquoted),
            hadQuotes
        });
    }
    return tokens;
}

inline std::u32string NormalizeFolderPathLower(std::string_view raw) {
    std::string normalized;
    normalized.reserve(raw.size());
    bool prevSlash = false;
    for (char ch : raw) {
        char c = (ch == '\\') ? '/' : ch;
        if (c == '/') {
            if (!normalized.empty() && !prevSlash) {
                normalized.push_back('/');
            }
            prevSlash = true;
        } else {
            normalized.push_back(c);
            prevSlash = false;
        }
    }
    while (!normalized.empty() && normalized.back() == '/') {
        normalized.pop_back();
    }
    return DecodeUtf8Lower(normalized);
}

} // namespace detail

inline ParsedSearchQuery ParseStructuredSearchQuery(
    std::string_view rawInput,
    std::optional<int> tzOffsetMinutes = std::nullopt
) {
    ParsedSearchQuery parsed;
    parsed.rawTrimmed = detail::TrimAsciiWhitespace(rawInput);
    if (parsed.rawTrimmed.empty()) {
        return parsed;
    }

    const auto tokens = detail::TokenizeSearchInput(parsed.rawTrimmed);
    for (const auto& tok : tokens) {
        auto addLiteralFallback = [&]() {
            if (tok.hadQuotes && !tok.unquoted.empty() && tok.raw.size() >= 2 && tok.raw.front() == '"') {
                parsed.freeTerms.push_back(tok.unquoted);
                parsed.hasQuotedFreeTerms = true;
            } else if (!tok.raw.empty()) {
                parsed.freeTerms.push_back(tok.raw);
            }
        };

        // Check for recognized operator: <key>:<value> where key does not start with quotes
        const size_t colonPos = tok.raw.find(':');
        if (colonPos != std::string::npos && colonPos > 0 && tok.raw.front() != '"') {
            const std::string keyLower = detail::AsciiLower(std::string_view(tok.raw).substr(0, colonPos));
            const bool isKnownOp =
                keyLower == "tag" ||
                keyLower == "-tag" ||
                keyLower == "folder" ||
                keyLower == "created" ||
                keyLower == "updated" ||
                keyLower == "title";

            if (isKnownOp) {
                // Extract unquoted value after the colon from tok.unquoted.
                // Since key contains no quotes, colonPos is identical in tok.unquoted.
                std::string value = (colonPos + 1 <= tok.unquoted.size())
                    ? tok.unquoted.substr(colonPos + 1)
                    : std::string();

                if (value.empty()) {
                    addLiteralFallback();
                    continue;
                }

                if (keyLower == "tag") {
                    parsed.includeTags.push_back(std::move(value));
                    parsed.hasOperators = true;
                    continue;
                }
                if (keyLower == "-tag") {
                    parsed.excludeTags.push_back(std::move(value));
                    parsed.hasOperators = true;
                    continue;
                }
                if (keyLower == "folder") {
                    if (detail::NormalizeFolderPathLower(value).empty()) {
                        addLiteralFallback();
                        continue;
                    }
                    parsed.folders.push_back(std::move(value));
                    parsed.hasOperators = true;
                    continue;
                }
                if (keyLower == "title") {
                    parsed.titleTerms.push_back(std::move(value));
                    parsed.hasOperators = true;
                    continue;
                }
                if (keyLower == "created") {
                    auto df = detail::ParseDateFilterValue(value, tzOffsetMinutes);
                    if (!df) {
                        addLiteralFallback();
                        continue;
                    }
                    parsed.createdFilters.push_back(std::move(*df));
                    parsed.hasOperators = true;
                    continue;
                }
                if (keyLower == "updated") {
                    auto df = detail::ParseDateFilterValue(value, tzOffsetMinutes);
                    if (!df) {
                        addLiteralFallback();
                        continue;
                    }
                    parsed.updatedFilters.push_back(std::move(*df));
                    parsed.hasOperators = true;
                    continue;
                }
            }
        }

        // Check for excluded term: -<term> or -"<phrase>"
        if (tok.raw.size() > 1 && tok.raw.front() == '-') {
            std::string excluded = (tok.unquoted.size() > 1 && tok.unquoted.front() == '-')
                ? tok.unquoted.substr(1)
                : std::string();
            if (!excluded.empty()) {
                parsed.excludeTerms.push_back(std::move(excluded));
                parsed.hasOperators = true;
                continue;
            }
            addLiteralFallback();
            continue;
        }

        // Plain free-text term or quoted phrase
        if (tok.hadQuotes && tok.raw.front() == '"') {
            if (!tok.unquoted.empty()) {
                parsed.freeTerms.push_back(tok.unquoted);
                parsed.hasQuotedFreeTerms = true;
            } else {
                parsed.freeTerms.push_back(tok.raw);
            }
        } else if (!tok.raw.empty()) {
            parsed.freeTerms.push_back(tok.raw);
        }
    }

    return parsed;
}

// Resolves all active folder IDs matching every folder:<name> filter (logical AND),
// including nested subfolders of any matched folder.
// Returns std::nullopt if no folder filters are active; otherwise returns the allowed folder ID set.
inline std::optional<std::unordered_set<int>> ResolveMatchingFolderIds(
    sqlite3* db,
    const std::vector<std::string>& folderFilters,
    std::string* outError = nullptr
) {
    if (folderFilters.empty()) {
        return std::nullopt;
    }
    std::unordered_set<int> result;
    if (!db) {
        return result;
    }

    constexpr int kFolderRootId = -2;
    constexpr int kWebCollectionRootId = -11;

    struct FolderNode {
        int id = 0;
        int parentId = 0;
        std::string name;
    };
    std::unordered_map<int, FolderNode> foldersById;
    std::unordered_map<int, std::vector<int>> childrenByParent;

    // Seed virtual roots matching MyTreeCtrl (FolderRootID = -2 "全部", WebCollectionRootID = -11 "网络收集")
    // so identically named top-level folders under different roots can be disambiguated.
    foldersById.emplace(kFolderRootId, FolderNode{ kFolderRootId, 0, "全部" });
    foldersById.emplace(kWebCollectionRootId, FolderNode{ kWebCollectionRootId, 0, "网络收集" });

    const char* sql =
        "SELECT ID, PARENT_ID, NAME FROM PATHS "
        "WHERE (TYPE & 1) = 1 AND TRASHED = 0;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return result;
    }

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        FolderNode node;
        node.id = sqlite3_column_int(stmt, 0);
        node.parentId = sqlite3_column_int(stmt, 1);
        node.name = detail::ColumnTextString(stmt, 2);
        childrenByParent[node.parentId].push_back(node.id);
        foldersById.emplace(node.id, std::move(node));
    }
    if (rc != SQLITE_DONE && outError) {
        *outError = sqlite3_errmsg(db);
    }
    sqlite3_finalize(stmt);

    // Compute normalized lowercase full path for each active folder and virtual root (with cycle guard).
    std::unordered_map<int, std::u32string> fullPathById;
    fullPathById.reserve(foldersById.size());
    for (const auto& [id, node] : foldersById) {
        std::vector<std::string_view> parts;
        std::unordered_set<int> visited;
        int cur = id;
        bool validChain = true;
        while (cur != 0) {
            if (!visited.insert(cur).second) {
                validChain = false;
                break;
            }
            auto it = foldersById.find(cur);
            if (it == foldersById.end()) {
                validChain = false;
                break;
            }
            parts.push_back(it->second.name);
            cur = it->second.parentId;
        }
        if (!validChain) {
            continue;
        }
        std::string joined;
        for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
            if (!joined.empty()) {
                joined.push_back('/');
            }
            joined.append(it->data(), it->size());
        }
        fullPathById.emplace(id, detail::NormalizeFolderPathLower(joined));
    }

    auto collectSubtree = [&](int rootId, std::unordered_set<int>& outSet) {
        std::vector<int> stack{ rootId };
        while (!stack.empty()) {
            int cur = stack.back();
            stack.pop_back();
            if (!outSet.insert(cur).second) {
                continue;
            }
            auto childIt = childrenByParent.find(cur);
            if (childIt != childrenByParent.end()) {
                for (int childId : childIt->second) {
                    stack.push_back(childId);
                }
            }
        }
    };

    bool firstFilter = true;
    for (const auto& rawFilter : folderFilters) {
        const std::u32string target = detail::NormalizeFolderPathLower(rawFilter);
        if (target.empty()) {
            continue;
        }
        std::u32string suffix = U"/";
        suffix.append(target);

        std::unordered_set<int> matchedForFilter;
        for (const auto& [id, fullPath] : fullPathById) {
            bool matches = (fullPath == target);
            if (!matches && fullPath.size() > target.size()) {
                const size_t offset = fullPath.size() - suffix.size();
                if (fullPath.compare(offset, suffix.size(), suffix) == 0) {
                    matches = true;
                }
            }
            if (matches) {
                collectSubtree(id, matchedForFilter);
            }
        }

        if (firstFilter) {
            result = std::move(matchedForFilter);
            firstFilter = false;
        } else {
            for (auto it = result.begin(); it != result.end(); ) {
                if (matchedForFilter.count(*it) == 0) {
                    it = result.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (result.empty()) {
            break;
        }
    }

    return result;
}

struct ActiveNoteCandidate {
    int pathId = 0;
    int parentId = 0;
    int noteId = -1;
    std::string title;
};

struct SearchExecutionOptions {
    size_t maxPreviewFetchLen = 1024;
    std::function<std::string(std::string_view)> formatPreview;
    std::string emptyTitleMatchPreview = "（标题匹配）";
    // Optional filter to restrict results to valid in-memory tree nodes (e.g. m_idToItem / m_idToData).
    std::function<bool(int pathId)> isValidPathId;
    // Optional provider of active notes for the in-memory title pass (avoids scanning PATHS in UI).
    // If unset, active notes are queried from SQLite PATHS directly.
    std::function<std::vector<ActiveNoteCandidate>()> loadActiveNotes;
    std::function<void(const std::string&)> onError;
};

namespace detail {

struct BoundSqlFilter {
    std::string whereClause; // Leading " AND ..." clauses
    std::vector<std::string> textParams;
    std::vector<int> intParams;
    // Order of parameter types matching '?' placeholders in whereClause: true = text, false = int
    std::vector<bool> paramIsText;
};

inline BoundSqlFilter BuildSqlFilterClauses(
    const ParsedSearchQuery& parsed,
    const std::optional<std::unordered_set<int>>& allowedFolderIds
) {
    BoundSqlFilter filter;
    auto pushText = [&](std::string val) {
        filter.textParams.push_back(std::move(val));
        filter.paramIsText.push_back(true);
    };
    auto pushInt = [&](int val) {
        filter.intParams.push_back(val);
        filter.paramIsText.push_back(false);
    };

    for (const auto& tag : parsed.includeTags) {
        filter.whereClause +=
            " AND EXISTS ("
            "SELECT 1 FROM PATHS_TAGS pt "
            "JOIN TAGS t ON t.ID = pt.TAG_ID "
            "WHERE pt.PATH_ID = p.ID AND t.TAG_NAME = ? COLLATE NOCASE"
            ")";
        pushText(tag);
    }

    for (const auto& tag : parsed.excludeTags) {
        filter.whereClause +=
            " AND NOT EXISTS ("
            "SELECT 1 FROM PATHS_TAGS pt "
            "JOIN TAGS t ON t.ID = pt.TAG_ID "
            "WHERE pt.PATH_ID = p.ID AND t.TAG_NAME = ? COLLATE NOCASE"
            ")";
        pushText(tag);
    }

    for (const auto& df : parsed.createdFilters) {
        if (df.utcMinInclusive) {
            filter.whereClause += " AND n.CREATE_TIME >= ?";
            pushText(*df.utcMinInclusive);
        }
        if (df.utcMaxExclusive) {
            filter.whereClause += " AND n.CREATE_TIME < ?";
            pushText(*df.utcMaxExclusive);
        }
    }

    for (const auto& df : parsed.updatedFilters) {
        if (df.utcMinInclusive) {
            filter.whereClause += " AND n.MODIFY_TIME >= ?";
            pushText(*df.utcMinInclusive);
        }
        if (df.utcMaxExclusive) {
            filter.whereClause += " AND n.MODIFY_TIME < ?";
            pushText(*df.utcMaxExclusive);
        }
    }

    for (const auto& excluded : parsed.excludeTerms) {
        std::string pattern = EscapeLikePattern(excluded);
        filter.whereClause +=
            " AND COALESCE(n.CONTENT, '') NOT LIKE ? ESCAPE '\\'"
            " AND COALESCE(p.NAME, '') NOT LIKE ? ESCAPE '\\'";
        pushText(pattern);
        pushText(std::move(pattern));
    }

    // Add SQL-level folder pruning when the folder set is small enough to stay well below SQLite variable limits.
    constexpr size_t kMaxInlineFolderIds = 200;
    if (allowedFolderIds.has_value() && !allowedFolderIds->empty() && allowedFolderIds->size() <= kMaxInlineFolderIds) {
        std::vector<int> sortedIds(allowedFolderIds->begin(), allowedFolderIds->end());
        std::sort(sortedIds.begin(), sortedIds.end());
        filter.whereClause += " AND p.PARENT_ID IN (";
        for (size_t i = 0; i < sortedIds.size(); ++i) {
            if (i > 0) {
                filter.whereClause += ',';
            }
            filter.whereClause += '?';
            pushInt(sortedIds[i]);
        }
        filter.whereClause += ')';
    }

    return filter;
}

inline bool BindFilterParams(sqlite3_stmt* stmt, int startIndex, const BoundSqlFilter& filter) {
    size_t textIdx = 0;
    size_t intIdx = 0;
    int bindPos = startIndex;
    for (bool isText : filter.paramIsText) {
        int rc = SQLITE_OK;
        if (isText) {
            const auto& s = filter.textParams[textIdx++];
            rc = sqlite3_bind_text(stmt, bindPos++, s.c_str(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        } else {
            rc = sqlite3_bind_int(stmt, bindPos++, filter.intParams[intIdx++]);
        }
        if (rc != SQLITE_OK) {
            return false;
        }
    }
    return true;
}

inline bool HasNonAsciiExcludeTerm(const ParsedSearchQuery& parsed) {
    for (const auto& excluded : parsed.excludeTerms) {
        if (HasNonAsciiBytes(excluded)) {
            return true;
        }
    }
    return false;
}

inline bool PassesBodyExcludeFilters(
    const ParsedSearchQuery& parsed,
    std::string_view contentUtf8
) {
    if (contentUtf8.empty() || !HasNonAsciiExcludeTerm(parsed)) {
        return true;
    }
    const std::u32string contentLower = DecodeUtf8Lower(contentUtf8);
    for (const auto& excluded : parsed.excludeTerms) {
        if (HasNonAsciiBytes(excluded)) {
            const std::u32string needleLower = DecodeUtf8Lower(excluded);
            if (!needleLower.empty() && contentLower.find(needleLower) != std::u32string::npos) {
                return false;
            }
        }
    }
    return true;
}

inline bool PassesTitleAndExcludeFilters(
    const ParsedSearchQuery& parsed,
    std::string_view titleUtf8
) {
    for (const auto& titleTerm : parsed.titleTerms) {
        if (!ContainsIgnoreCaseUtf8(titleUtf8, titleTerm)) {
            return false;
        }
    }
    for (const auto& excluded : parsed.excludeTerms) {
        if (ContainsIgnoreCaseUtf8(titleUtf8, excluded)) {
            return false;
        }
    }
    return true;
}

inline bool MatchesFreeTextTitle(
    const ParsedSearchQuery& parsed,
    std::string_view titleUtf8
) {
    if (!parsed.HasFreeTerms()) {
        return false;
    }
    if (!parsed.hasOperators && !parsed.hasQuotedFreeTerms) {
        // Preserve exact existing behavior for plain-text queries with no operators.
        return ContainsIgnoreCaseUtf8(titleUtf8, parsed.rawTrimmed);
    }
    for (const auto& term : parsed.freeTerms) {
        if (!ContainsIgnoreCaseUtf8(titleUtf8, term)) {
            return false;
        }
    }
    return true;
}

inline std::vector<ActiveNoteCandidate> LoadActiveNotesFromDb(sqlite3* db, std::string* outError) {
    std::vector<ActiveNoteCandidate> notes;
    if (!db) {
        return notes;
    }
    const char* sql =
        "SELECT ID, PARENT_ID, NOTE_ID, NAME FROM PATHS "
        "WHERE (TYPE & 1) = 0 AND TRASHED = 0 AND NOTE_ID > 0;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        if (outError) {
            *outError = sqlite3_errmsg(db);
        }
        return notes;
    }
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        ActiveNoteCandidate c;
        c.pathId = sqlite3_column_int(stmt, 0);
        c.parentId = sqlite3_column_int(stmt, 1);
        c.noteId = sqlite3_column_int(stmt, 2);
        c.title = ColumnTextString(stmt, 3);
        notes.push_back(std::move(c));
    }
    if (rc != SQLITE_DONE && outError) {
        *outError = sqlite3_errmsg(db);
    }
    sqlite3_finalize(stmt);
    return notes;
}

} // namespace detail

inline std::vector<CardViewHelpers::SearchResultEntry> ExecuteStructuredGlobalSearch(
    sqlite3* db,
    const ParsedSearchQuery& parsed,
    const SearchExecutionOptions& options = {}
) {
    std::vector<CardViewHelpers::SearchResultEntry> results;
    if (!db || (!parsed.HasFreeTerms() && !parsed.HasAnyFilter())) {
        return results;
    }

    auto reportError = [&](const std::string& msg) {
        if (options.onError) {
            options.onError(msg);
        }
    };

    auto formatPreviewText = [&](std::string_view rawContent, bool useTitleFallback) -> std::string {
        std::string preview = options.formatPreview
            ? options.formatPreview(rawContent)
            : std::string(rawContent);
        if (preview.empty() && useTitleFallback) {
            return options.emptyTitleMatchPreview;
        }
        return preview;
    };

    std::string folderErr;
    const auto allowedFolderIds = ResolveMatchingFolderIds(db, parsed.folders, &folderErr);
    if (!folderErr.empty()) {
        reportError("Folder filter query failed: " + folderErr);
    }
    if (allowedFolderIds.has_value() && allowedFolderIds->empty()) {
        return results;
    }

    const detail::BoundSqlFilter sqlFilter = detail::BuildSqlFilterClauses(parsed, allowedFolderIds);
    const bool hasNonAsciiExclude = detail::HasNonAsciiExcludeTerm(parsed);
    const std::string previewLenStr = std::to_string(options.maxPreviewFetchLen);

    // Mode 1: Filter-only query (no free-text keywords) -> ordered by MODIFY_TIME DESC, p.ID ASC
    if (parsed.IsFilterOnly()) {
        // Fast path when title: filters are present: pre-filter titles in-memory (or from PATHS)
        // before touching NOTES so we avoid scanning all NOTES and reading previews for non-matching titles.
        if (!parsed.titleTerms.empty()) {
            std::string loadErr;
            std::vector<ActiveNoteCandidate> candidates = options.loadActiveNotes
                ? options.loadActiveNotes()
                : detail::LoadActiveNotesFromDb(db, &loadErr);
            if (!loadErr.empty()) {
                reportError("Active notes load failed: " + loadErr);
            }

            std::vector<ActiveNoteCandidate> matchedCandidates;
            for (auto& cand : candidates) {
                if (cand.pathId <= 0 || cand.noteId <= 0) {
                    continue;
                }
                if (options.isValidPathId && !options.isValidPathId(cand.pathId)) {
                    continue;
                }
                if (allowedFolderIds.has_value() && allowedFolderIds->count(cand.parentId) == 0) {
                    continue;
                }
                if (!detail::PassesTitleAndExcludeFilters(parsed, cand.title)) {
                    continue;
                }
                matchedCandidates.push_back(std::move(cand));
            }
            if (matchedCandidates.empty()) {
                return results;
            }

            std::sort(matchedCandidates.begin(), matchedCandidates.end(),
                [](const ActiveNoteCandidate& a, const ActiveNoteCandidate& b) {
                    return a.pathId < b.pathId;
                });

            struct FilterNoteRow {
                std::string previewUtf8;
                std::string modifyTimeUtf8;
            };

            const size_t filterParamCount = sqlFilter.paramIsText.size();
            const size_t maxBatch = (filterParamCount < 400)
                ? static_cast<size_t>(500)
                : (std::max)(static_cast<size_t>(1), static_cast<size_t>(900) - (std::min)(filterParamCount, static_cast<size_t>(899)));

            for (size_t batchStart = 0; batchStart < matchedCandidates.size(); batchStart += maxBatch) {
                const size_t batchEnd = (std::min)(batchStart + maxBatch, matchedCandidates.size());
                std::string sql =
                    "SELECT n.PATH_ID, substr(COALESCE(n.CONTENT, ''), 1, " + previewLenStr + "), n.MODIFY_TIME"
                    + std::string(hasNonAsciiExclude ? ", COALESCE(n.CONTENT, '')" : "") +
                    " FROM NOTES n "
                    "JOIN PATHS p ON n.PATH_ID = p.ID "
                    "WHERE p.TRASHED = 0 AND p.NOTE_ID != -1 AND n.ID IN (";
                for (size_t i = batchStart; i < batchEnd; ++i) {
                    if (i > batchStart) {
                        sql += ',';
                    }
                    sql += '?';
                }
                sql += ")" + sqlFilter.whereClause + ";";

                sqlite3_stmt* stmt = nullptr;
                int rc = sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr);
                if (rc != SQLITE_OK) {
                    reportError(std::string("Filter-only title search prepare failed: ") + sqlite3_errmsg(db));
                    continue;
                }

                bool bindOk = true;
                for (size_t i = batchStart; i < batchEnd; ++i) {
                    if (sqlite3_bind_int(stmt, static_cast<int>(i - batchStart + 1), matchedCandidates[i].noteId) != SQLITE_OK) {
                        reportError(std::string("Filter-only title search bind failed: ") + sqlite3_errmsg(db));
                        bindOk = false;
                        break;
                    }
                }
                if (bindOk && !detail::BindFilterParams(stmt, static_cast<int>(batchEnd - batchStart + 1), sqlFilter)) {
                    reportError(std::string("Filter-only title filter bind failed: ") + sqlite3_errmsg(db));
                    bindOk = false;
                }

                std::unordered_map<int, FilterNoteRow> batchRows;
                if (bindOk) {
                    batchRows.reserve(batchEnd - batchStart);
                    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
                        if (hasNonAsciiExclude && !detail::PassesBodyExcludeFilters(parsed, detail::ColumnTextView(stmt, 3))) {
                            continue;
                        }
                        const int pathId = sqlite3_column_int(stmt, 0);
                        const std::string_view contentView = detail::ColumnTextView(stmt, 1);
                        batchRows.emplace(pathId, FilterNoteRow{
                            formatPreviewText(contentView, true),
                            detail::ColumnTextString(stmt, 2)
                        });
                    }
                    if (rc != SQLITE_DONE) {
                        reportError(std::string("Filter-only title search step failed: ") + sqlite3_errmsg(db));
                    }
                }
                sqlite3_finalize(stmt);

                for (size_t i = batchStart; i < batchEnd; ++i) {
                    const auto& candidate = matchedCandidates[i];
                    auto rowIt = batchRows.find(candidate.pathId);
                    if (rowIt == batchRows.end()) {
                        continue;
                    }
                    CardViewHelpers::SearchResultEntry entry;
                    entry.pathId = candidate.pathId;
                    entry.noteId = candidate.noteId;
                    entry.title = candidate.title;
                    entry.preview = std::move(rowIt->second.previewUtf8);
                    entry.modifyTime = std::move(rowIt->second.modifyTimeUtf8);
                    entry.fromFts = false;
                    results.push_back(std::move(entry));
                }
            }

            std::sort(results.begin(), results.end(),
                [](const CardViewHelpers::SearchResultEntry& a, const CardViewHelpers::SearchResultEntry& b) {
                    if (a.modifyTime != b.modifyTime) {
                        return a.modifyTime > b.modifyTime;
                    }
                    return a.pathId < b.pathId;
                });
            return results;
        }

        std::string sql =
            "SELECT p.ID, p.PARENT_ID, n.ID, p.NAME, substr(COALESCE(n.CONTENT, ''), 1, " + previewLenStr + "), n.MODIFY_TIME"
            + std::string(hasNonAsciiExclude ? ", COALESCE(n.CONTENT, '')" : "") +
            " FROM NOTES n "
            "JOIN PATHS p ON n.PATH_ID = p.ID "
            "WHERE p.TRASHED = 0 AND p.NOTE_ID != -1"
            + sqlFilter.whereClause +
            " ORDER BY n.MODIFY_TIME DESC, p.ID ASC;";

        sqlite3_stmt* stmt = nullptr;
        int rc = sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr);
        if (rc != SQLITE_OK) {
            reportError(std::string("Filter-only search prepare failed: ") + sqlite3_errmsg(db));
            return results;
        }
        if (detail::BindFilterParams(stmt, 1, sqlFilter)) {
            while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
                const int pathId = sqlite3_column_int(stmt, 0);
                const int parentId = sqlite3_column_int(stmt, 1);
                const int noteId = sqlite3_column_int(stmt, 2);
                if (options.isValidPathId && !options.isValidPathId(pathId)) {
                    continue;
                }
                if (allowedFolderIds.has_value() && allowedFolderIds->count(parentId) == 0) {
                    continue;
                }
                std::string title = detail::ColumnTextString(stmt, 3);
                if (!detail::PassesTitleAndExcludeFilters(parsed, title)) {
                    continue;
                }
                if (hasNonAsciiExclude && !detail::PassesBodyExcludeFilters(parsed, detail::ColumnTextView(stmt, 6))) {
                    continue;
                }
                const std::string_view contentView = detail::ColumnTextView(stmt, 4);

                CardViewHelpers::SearchResultEntry entry;
                entry.pathId = pathId;
                entry.noteId = noteId;
                entry.title = std::move(title);
                entry.preview = formatPreviewText(contentView, false);
                entry.modifyTime = detail::ColumnTextString(stmt, 5);
                entry.fromFts = false;
                results.push_back(std::move(entry));
            }
            if (rc != SQLITE_DONE) {
                reportError(std::string("Filter-only search step failed: ") + sqlite3_errmsg(db));
            }
        } else {
            reportError(std::string("Filter-only search bind failed: ") + sqlite3_errmsg(db));
        }
        sqlite3_finalize(stmt);
        return results;
    }

    // Mode 2: Free-text keywords (with optional structured filters)
    std::vector<CardViewHelpers::SearchResultEntry> ftsHits;
    std::vector<CardViewHelpers::SearchResultEntry> titleHits;
    std::unordered_set<int> ftsPathIds;

    // 2a. FTS5 full-text body search with all active SQL filters
    const std::string ftsQuery = parsed.BuildFts5QueryUtf8();
    if (!ftsQuery.empty()) {
        std::string sql =
            "SELECT p.ID, p.PARENT_ID, n.ID, p.NAME, "
            "snippet(NOTES_FTS, 0, char(30), char(31), '...', 24) AS preview, "
            "n.MODIFY_TIME, bm25(NOTES_FTS) AS rank"
            + std::string(hasNonAsciiExclude ? ", COALESCE(n.CONTENT, '')" : "") +
            " FROM NOTES_FTS "
            "JOIN NOTES n ON NOTES_FTS.rowid = n.ID "
            "JOIN PATHS p ON n.PATH_ID = p.ID "
            "WHERE p.TRASHED = 0 AND NOTES_FTS MATCH ?"
            + sqlFilter.whereClause +
            " ORDER BY bm25(NOTES_FTS) ASC, p.ID ASC;";

        sqlite3_stmt* stmt = nullptr;
        int rc = sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr);
        if (rc == SQLITE_OK) {
            bool bindOk = sqlite3_bind_text(stmt, 1, ftsQuery.c_str(), static_cast<int>(ftsQuery.size()), SQLITE_TRANSIENT) == SQLITE_OK
                && detail::BindFilterParams(stmt, 2, sqlFilter);
            if (bindOk) {
                while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
                    const int pathId = sqlite3_column_int(stmt, 0);
                    const int parentId = sqlite3_column_int(stmt, 1);
                    const int noteId = sqlite3_column_int(stmt, 2);
                    if (options.isValidPathId && !options.isValidPathId(pathId)) {
                        continue;
                    }
                    if (allowedFolderIds.has_value() && allowedFolderIds->count(parentId) == 0) {
                        continue;
                    }
                    std::string title = detail::ColumnTextString(stmt, 3);
                    if (!detail::PassesTitleAndExcludeFilters(parsed, title)) {
                        continue;
                    }
                    if (hasNonAsciiExclude && !detail::PassesBodyExcludeFilters(parsed, detail::ColumnTextView(stmt, 7))) {
                        continue;
                    }
                    const double bm25Rank = sqlite3_column_double(stmt, 6);

                    CardViewHelpers::SearchResultEntry entry;
                    entry.pathId = pathId;
                    entry.noteId = noteId;
                    entry.title = std::move(title);
                    entry.preview = detail::ColumnTextString(stmt, 4);
                    entry.modifyTime = detail::ColumnTextString(stmt, 5);
                    entry.fromFts = true;
                    entry.bm25Score = bm25Rank;
                    ftsPathIds.insert(pathId);
                    ftsHits.push_back(std::move(entry));
                }
                if (rc != SQLITE_DONE) {
                    reportError(std::string("FTS search step failed: ") + sqlite3_errmsg(db));
                }
            } else {
                reportError(std::string("FTS search bind failed: ") + sqlite3_errmsg(db));
            }
            sqlite3_finalize(stmt);
        } else {
            reportError(std::string("FTS search prepare failed: ") + sqlite3_errmsg(db));
        }
    }

    // 2b. Title match pass (deduplicated against FTS5 hits, applying all active filters)
    std::string loadErr;
    std::vector<ActiveNoteCandidate> candidates = options.loadActiveNotes
        ? options.loadActiveNotes()
        : detail::LoadActiveNotesFromDb(db, &loadErr);
    if (!loadErr.empty()) {
        reportError("Active notes load failed: " + loadErr);
    }

    std::vector<ActiveNoteCandidate> titleOnlyMatches;
    for (auto& cand : candidates) {
        if (cand.pathId <= 0 || cand.noteId <= 0) {
            continue;
        }
        if (options.isValidPathId && !options.isValidPathId(cand.pathId)) {
            continue;
        }
        if (allowedFolderIds.has_value() && allowedFolderIds->count(cand.parentId) == 0) {
            continue;
        }
        if (!detail::PassesTitleAndExcludeFilters(parsed, cand.title)) {
            continue;
        }
        if (!detail::MatchesFreeTextTitle(parsed, cand.title)) {
            continue;
        }
        if (ftsPathIds.count(cand.pathId) > 0) {
            CardViewHelpers::SearchResultEntry entry;
            entry.pathId = cand.pathId;
            entry.noteId = cand.noteId;
            entry.title = std::move(cand.title);
            entry.fromFts = false;
            titleHits.push_back(std::move(entry));
            continue;
        }
        titleOnlyMatches.push_back(std::move(cand));
    }

    if (!titleOnlyMatches.empty()) {
        std::sort(titleOnlyMatches.begin(), titleOnlyMatches.end(),
            [](const ActiveNoteCandidate& a, const ActiveNoteCandidate& b) {
                return a.pathId < b.pathId;
            });

        struct TitlePreviewRow {
            std::string previewUtf8;
            std::string modifyTimeUtf8;
        };

        const size_t filterParamCount = sqlFilter.paramIsText.size();
        const size_t maxBatch = (filterParamCount < 400)
            ? static_cast<size_t>(500)
            : (std::max)(static_cast<size_t>(1), static_cast<size_t>(900) - (std::min)(filterParamCount, static_cast<size_t>(899)));

        for (size_t batchStart = 0; batchStart < titleOnlyMatches.size(); batchStart += maxBatch) {
            const size_t batchEnd = (std::min)(batchStart + maxBatch, titleOnlyMatches.size());
            std::string sqlTitle =
                "SELECT n.PATH_ID, substr(COALESCE(n.CONTENT, ''), 1, " + previewLenStr + "), n.MODIFY_TIME"
                + std::string(hasNonAsciiExclude ? ", COALESCE(n.CONTENT, '')" : "") +
                " FROM NOTES n "
                "JOIN PATHS p ON n.PATH_ID = p.ID "
                "WHERE p.TRASHED = 0 AND n.ID IN (";
            for (size_t i = batchStart; i < batchEnd; ++i) {
                if (i > batchStart) {
                    sqlTitle += ',';
                }
                sqlTitle += '?';
            }
            sqlTitle += ")" + sqlFilter.whereClause + ";";

            sqlite3_stmt* stmtTitle = nullptr;
            int rc = sqlite3_prepare_v2(db, sqlTitle.c_str(), -1, &stmtTitle, nullptr);
            if (rc != SQLITE_OK) {
                reportError(std::string("Title preview search prepare failed: ") + sqlite3_errmsg(db));
                continue;
            }

            bool bindOk = true;
            for (size_t i = batchStart; i < batchEnd; ++i) {
                if (sqlite3_bind_int(stmtTitle, static_cast<int>(i - batchStart + 1), titleOnlyMatches[i].noteId) != SQLITE_OK) {
                    reportError(std::string("Title preview search bind failed: ") + sqlite3_errmsg(db));
                    bindOk = false;
                    break;
                }
            }
            if (bindOk && !detail::BindFilterParams(stmtTitle, static_cast<int>(batchEnd - batchStart + 1), sqlFilter)) {
                reportError(std::string("Title preview filter bind failed: ") + sqlite3_errmsg(db));
                bindOk = false;
            }

            std::unordered_map<int, TitlePreviewRow> batchPreviews;
            if (bindOk) {
                batchPreviews.reserve(batchEnd - batchStart);
                while ((rc = sqlite3_step(stmtTitle)) == SQLITE_ROW) {
                    if (hasNonAsciiExclude && !detail::PassesBodyExcludeFilters(parsed, detail::ColumnTextView(stmtTitle, 3))) {
                        continue;
                    }
                    const int pathId = sqlite3_column_int(stmtTitle, 0);
                    const std::string_view contentView = detail::ColumnTextView(stmtTitle, 1);
                    batchPreviews.emplace(pathId, TitlePreviewRow{
                        formatPreviewText(contentView, true),
                        detail::ColumnTextString(stmtTitle, 2)
                    });
                }
                if (rc != SQLITE_DONE) {
                    reportError(std::string("Title preview search step failed: ") + sqlite3_errmsg(db));
                }
            }
            sqlite3_finalize(stmtTitle);

            for (size_t i = batchStart; i < batchEnd; ++i) {
                const auto& candidate = titleOnlyMatches[i];
                auto previewIt = batchPreviews.find(candidate.pathId);
                if (previewIt == batchPreviews.end()) {
                    continue;
                }
                CardViewHelpers::SearchResultEntry entry;
                entry.pathId = candidate.pathId;
                entry.noteId = candidate.noteId;
                entry.title = candidate.title;
                entry.preview = std::move(previewIt->second.previewUtf8);
                entry.modifyTime = std::move(previewIt->second.modifyTimeUtf8);
                entry.fromFts = false;
                titleHits.push_back(std::move(entry));
            }
        }
    }

    const std::string rankQuery = (!parsed.hasOperators && !parsed.hasQuotedFreeTerms)
        ? parsed.rawTrimmed
        : parsed.JoinedFreeTerms();

    return CardViewHelpers::MergeAndRankSearchResults(ftsHits, titleHits, rankQuery);
}

} // namespace StructuredSearch
