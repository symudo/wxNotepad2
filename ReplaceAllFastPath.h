#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>
#include <wx/stc/stc.h>

namespace ReplaceAllFastPath {

// Scintilla message IDs from Scintilla.h (not re-exported as wxSTC_* constants by <wx/stc/stc.h>).
// See: https://www.scintilla.org/ScintillaDoc.html
#ifdef SCI_REPLACETARGET
inline constexpr int kSciReplaceTarget = SCI_REPLACETARGET;
#else
inline constexpr int kSciReplaceTarget = 2194; // SCI_REPLACETARGET(Sci_Position length, const char *text)
#endif

#ifdef SCI_GETCHARACTERPOINTER
inline constexpr int kSciGetCharacterPointer = SCI_GETCHARACTERPOINTER;
#else
inline constexpr int kSciGetCharacterPointer = 2520; // SCI_GETCHARACTERPOINTER() -> const char *
#endif

#ifdef SCI_GETWORDCHARS
inline constexpr int kSciGetWordChars = SCI_GETWORDCHARS;
#else
inline constexpr int kSciGetWordChars = 2646; // SCI_GETWORDCHARS(<unused>, char *characters)
#endif

enum class CharClass : uint8_t {
    Space = 0,
    NewLine = 1,
    Word = 2,
    Punctuation = 3,
    Unknown = 4,
};

enum class WordBoundaryResult : uint8_t {
    NoMatch = 0,
    Match = 1,
    Uncertain = 2,
};

struct SpanOptions {
    // Maximum unchanged byte gap between two consecutive matches before falling back to
    // incremental per-match replace (avoids copying/rewriting multi-MB unchanged gaps and
    // disturbing folds/markers/undo across sparse matches).
    size_t maxGapBytes = 256 * 1024; // 256 KiB

    // Maximum total rebuilt span size in bytes before falling back to incremental replace.
    size_t maxSpanBytes = 16 * 1024 * 1024; // 16 MiB
};

struct SpanResult {
    int replaceCount = 0;
    size_t firstMatchPos = 0;
    size_t lastMatchEnd = 0;
    std::string rebuiltSpan;
    bool fallbackRequired = false;
};

struct ExecutionResult {
    bool usedFastPath = false;
    int replaceCount = 0;
};

// Bounds-check positions and rebuilt length before casting to int for SetTargetStart/End
// and SCI_REPLACETARGET (where negative lengths trigger NUL-terminated behavior).
inline bool IsSpanBoundsSafe(size_t firstMatchPos, size_t lastMatchEnd, size_t rebuiltSpanSize) noexcept {
    constexpr size_t kMaxScintillaInt = static_cast<size_t>((std::numeric_limits<int>::max)());
    return firstMatchPos <= lastMatchEnd &&
           firstMatchPos <= kMaxScintillaInt &&
           lastMatchEnd <= kMaxScintillaInt &&
           rebuiltSpanSize <= kMaxScintillaInt;
}

namespace detail {

inline constexpr unsigned char AsciiToLower(unsigned char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch + ('a' - 'A')) : ch;
}

inline bool DecodeUtf8Forward(std::string_view text, size_t pos, uint32_t& codePoint, size_t& byteLen) noexcept {
    if (pos >= text.size()) {
        return false;
    }
    const unsigned char b0 = static_cast<unsigned char>(text[pos]);
    if (b0 < 0x80) {
        codePoint = b0;
        byteLen = 1;
        return true;
    }
    if ((b0 & 0xE0) == 0xC0) {
        if (pos + 1 >= text.size()) return false;
        const unsigned char b1 = static_cast<unsigned char>(text[pos + 1]);
        if ((b1 & 0xC0) != 0x80) return false;
        codePoint = ((static_cast<uint32_t>(b0 & 0x1F) << 6) | static_cast<uint32_t>(b1 & 0x3F));
        if (codePoint < 0x80) return false;
        byteLen = 2;
        return true;
    }
    if ((b0 & 0xF0) == 0xE0) {
        if (pos + 2 >= text.size()) return false;
        const unsigned char b1 = static_cast<unsigned char>(text[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(text[pos + 2]);
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return false;
        codePoint = ((static_cast<uint32_t>(b0 & 0x0F) << 12) |
                     (static_cast<uint32_t>(b1 & 0x3F) << 6) |
                     static_cast<uint32_t>(b2 & 0x3F));
        if (codePoint < 0x800 || (codePoint >= 0xD800 && codePoint <= 0xDFFF)) return false;
        byteLen = 3;
        return true;
    }
    if ((b0 & 0xF8) == 0xF0) {
        if (pos + 3 >= text.size()) return false;
        const unsigned char b1 = static_cast<unsigned char>(text[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(text[pos + 2]);
        const unsigned char b3 = static_cast<unsigned char>(text[pos + 3]);
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) return false;
        codePoint = ((static_cast<uint32_t>(b0 & 0x07) << 18) |
                     (static_cast<uint32_t>(b1 & 0x3F) << 12) |
                     (static_cast<uint32_t>(b2 & 0x3F) << 6) |
                     static_cast<uint32_t>(b3 & 0x3F));
        if (codePoint < 0x10000 || codePoint > 0x10FFFF) return false;
        byteLen = 4;
        return true;
    }
    return false;
}

inline bool DecodeUtf8Backward(std::string_view text, size_t endPos, uint32_t& codePoint) noexcept {
    if (endPos == 0 || endPos > text.size()) {
        return false;
    }
    size_t start = endPos - 1;
    const unsigned char last = static_cast<unsigned char>(text[start]);
    if (last < 0x80) {
        codePoint = last;
        return true;
    }
    size_t steps = 0;
    while (start > 0 && steps < 3 && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
        --start;
        ++steps;
    }
    size_t byteLen = 0;
    if (!DecodeUtf8Forward(text, start, codePoint, byteLen)) {
        return false;
    }
    return (start + byteLen) == endPos;
}

// Conservative locale-independent check for non-ASCII scripts guaranteed to have no case folding.
inline bool IsUncasedNonAsciiCodePoint(uint32_t cp) noexcept {
    if (cp >= 0x3000 && cp <= 0x30FF) return true;   // CJK Symbols & Punctuation, Hiragana, Katakana
    if (cp >= 0x3400 && cp <= 0x9FFF) return true;   // CJK Extension A & Unified Ideographs
    if (cp >= 0xAC00 && cp <= 0xD7AF) return true;   // Hangul Syllables
    if (cp >= 0xF900 && cp <= 0xFAFF) return true;   // CJK Compatibility Ideographs
    if (cp >= 0xFE30 && cp <= 0xFE4F) return true;   // CJK Compatibility Forms
    if ((cp >= 0xFF01 && cp <= 0xFF20) ||
        (cp >= 0xFF3B && cp <= 0xFF40) ||
        (cp >= 0xFF5B && cp <= 0xFF65)) return true; // Fullwidth ASCII punctuation/digits (excluding letters)
    if (cp >= 0x20000 && cp <= 0x3FFFF) return true; // Supplementary CJK Ideographs
    if (cp >= 0x1F000 && cp <= 0x1FAFF) return true; // Symbols & Emoji
    return false;
}

inline bool AsciiCaseInsensitiveEqual(const char* a, const char* bLower, size_t len) noexcept {
    for (size_t i = 0; i < len; ++i) {
        if (AsciiToLower(static_cast<unsigned char>(a[i])) != static_cast<unsigned char>(bLower[i])) {
            return false;
        }
    }
    return true;
}

} // namespace detail

inline bool IsEligibleForFastPath(std::string_view findUtf8, int flags) noexcept {
    if (findUtf8.empty()) {
        return false;
    }
    const int supportedFlags = wxSTC_FIND_MATCHCASE | wxSTC_FIND_WHOLEWORD;
    if ((flags & ~supportedFlags) != 0) {
        return false;
    }
    if ((flags & wxSTC_FIND_MATCHCASE) != 0) {
        return true;
    }

    // Case-insensitive search: allow pure ASCII and uncased non-ASCII (e.g. CJK);
    // fall back to Scintilla when non-ASCII potentially cased characters are present.
    size_t pos = 0;
    while (pos < findUtf8.size()) {
        const unsigned char b = static_cast<unsigned char>(findUtf8[pos]);
        if (b < 0x80) {
            ++pos;
            continue;
        }
        uint32_t cp = 0;
        size_t byteLen = 0;
        if (!detail::DecodeUtf8Forward(findUtf8, pos, cp, byteLen)) {
            return false;
        }
        if (!detail::IsUncasedNonAsciiCodePoint(cp)) {
            return false;
        }
        pos += byteLen;
    }
    return true;
}

class WordBoundaryClassifier {
public:
    WordBoundaryClassifier() {
        ResetDefaults();
    }

    void InitFromStc(const wxStyledTextCtrl* stc) {
        ResetDefaults();
        if (!stc) {
            return;
        }
        const wxIntPtr wordLen = stc->SendMsg(kSciGetWordChars, 0, 0);
        if (wordLen <= 0) {
            return;
        }
        std::vector<unsigned char> wordChars(static_cast<size_t>(wordLen) + 1, 0);
        stc->SendMsg(kSciGetWordChars, 0, reinterpret_cast<wxIntPtr>(wordChars.data()));

        // Reset all non-space/non-newline ASCII bytes to punctuation before applying Scintilla's word chars.
        for (int ch = 0; ch < 128; ++ch) {
            if (ch == '\r' || ch == '\n') {
                m_asciiClass[ch] = CharClass::NewLine;
            } else if (ch <= 0x20) {
                m_asciiClass[ch] = CharClass::Space;
            } else {
                m_asciiClass[ch] = CharClass::Punctuation;
            }
        }
        m_highBytesAreWord = false;
        for (size_t i = 0; i < static_cast<size_t>(wordLen); ++i) {
            const unsigned char ch = wordChars[i];
            if (ch < 128) {
                m_asciiClass[ch] = CharClass::Word;
            } else {
                m_highBytesAreWord = true;
            }
        }
    }

    WordBoundaryResult MatchesWholeWord(std::string_view doc, size_t matchPos, size_t matchLen) const noexcept {
        if (matchLen == 0 || matchPos + matchLen > doc.size()) {
            return WordBoundaryResult::NoMatch;
        }
        // Mirror Scintilla's Document::IsWordStartAt(matchPos):
        // when matchPos == 0 (for non-empty doc), Scintilla unconditionally returns true.
        if (matchPos > 0) {
            const CharClass startClass = ClassifyAt(doc, matchPos);
            if (startClass == CharClass::Unknown) {
                return WordBoundaryResult::Uncertain;
            }
            if (startClass == CharClass::Space || startClass == CharClass::NewLine) {
                return WordBoundaryResult::NoMatch;
            }
            const CharClass beforeStart = ClassifyBefore(doc, matchPos);
            if (beforeStart == CharClass::Unknown) {
                return WordBoundaryResult::Uncertain;
            }
            if (beforeStart == startClass) {
                return WordBoundaryResult::NoMatch;
            }
        }

        // Mirror Scintilla's Document::IsWordEndAt(matchEnd):
        // when matchEnd == doc.size() (for non-empty doc), Scintilla unconditionally returns true.
        const size_t matchEnd = matchPos + matchLen;
        if (matchEnd < doc.size()) {
            const CharClass endClass = ClassifyBefore(doc, matchEnd);
            if (endClass == CharClass::Unknown) {
                return WordBoundaryResult::Uncertain;
            }
            if (endClass == CharClass::Space || endClass == CharClass::NewLine) {
                return WordBoundaryResult::NoMatch;
            }
            const CharClass afterEnd = ClassifyAt(doc, matchEnd);
            if (afterEnd == CharClass::Unknown) {
                return WordBoundaryResult::Uncertain;
            }
            if (afterEnd == endClass) {
                return WordBoundaryResult::NoMatch;
            }
        }
        return WordBoundaryResult::Match;
    }

private:
    std::array<CharClass, 128> m_asciiClass{};
    bool m_highBytesAreWord = true;

    void ResetDefaults() noexcept {
        for (int ch = 0; ch < 128; ++ch) {
            if (ch == '\r' || ch == '\n') {
                m_asciiClass[ch] = CharClass::NewLine;
            } else if (ch <= 0x20) {
                m_asciiClass[ch] = CharClass::Space;
            } else if ((ch >= 'a' && ch <= 'z') ||
                       (ch >= 'A' && ch <= 'Z') ||
                       (ch >= '0' && ch <= '9') ||
                       ch == '_') {
                m_asciiClass[ch] = CharClass::Word;
            } else {
                m_asciiClass[ch] = CharClass::Punctuation;
            }
        }
        m_highBytesAreWord = true;
    }

    // Conservatively classify only stable, uniformly categorized Unicode ranges that match
    // Scintilla across Unicode versions. Any other non-ASCII code point returns CharClass::Unknown,
    // triggering a safe fallback to Scintilla.
    CharClass ClassifyUnicodeCodePoint(uint32_t cp) const noexcept {
        if (!m_highBytesAreWord) {
            return CharClass::Unknown;
        }
        // Unicode whitespace (Zs/Zl/Zp)
        if (cp == 0x00A0 || cp == 0x1680 ||
            (cp >= 0x2000 && cp <= 0x200A) ||
            cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
            cp == 0x205F || cp == 0x3000) {
            return CharClass::Space;
        }
        // Stable Unicode punctuation and symbols (verified against Scintilla; excludes
        // Latin-1 letters/numbers/soft-hyphen such as U+00AA, U+00AD, U+00B2..B3, U+00B5, U+00B9..BA, U+00BC..BE).
        if ((cp >= 0x00A1 && cp <= 0x00A9) ||
            cp == 0x00AB || cp == 0x00AC ||
            (cp >= 0x00AE && cp <= 0x00B1) ||
            cp == 0x00B4 ||
            (cp >= 0x00B6 && cp <= 0x00B8) ||
            cp == 0x00BB || cp == 0x00BF ||
            cp == 0x00D7 || cp == 0x00F7 ||
            (cp >= 0x2010 && cp <= 0x2027) ||
            (cp >= 0x2030 && cp <= 0x205E) ||
            (cp >= 0x2190 && cp <= 0x21FF) || // Arrows
            (cp >= 0x2200 && cp <= 0x22FF) || // Mathematical Operators
            (cp >= 0x3001 && cp <= 0x3004) || // CJK Symbols & Punctuation (excluding U+3005..3007)
            (cp >= 0x3008 && cp <= 0x3020) ||
            (cp >= 0xFF01 && cp <= 0xFF0F) || // Fullwidth ASCII punctuation
            (cp >= 0xFF1A && cp <= 0xFF20) ||
            (cp >= 0xFF3B && cp <= 0xFF40) ||
            (cp >= 0xFF5B && cp <= 0xFF65)) {
            return CharClass::Punctuation;
        }
        // Stable Unicode word scripts (100% assigned since Unicode 1.1/2.0)
        if ((cp >= 0x00C0 && cp <= 0x00D6) ||
            (cp >= 0x00D8 && cp <= 0x00F6) ||
            (cp >= 0x00F8 && cp <= 0x00FF) ||
            (cp >= 0x3041 && cp <= 0x3096) || // Hiragana
            (cp >= 0x30A1 && cp <= 0x30FA) || // Katakana
            (cp >= 0x4E00 && cp <= 0x9FA5) || // CJK Unified Ideographs (Unicode 1.1)
            (cp >= 0xAC00 && cp <= 0xD7A3)) { // Hangul Syllables (Unicode 2.0)
            return CharClass::Word;
        }
        // Unlisted/version-dependent code points (e.g., Emoji, Misc Technical, combining marks):
        // conservatively fall back to Scintilla.
        return CharClass::Unknown;
    }

    CharClass ClassifyAt(std::string_view doc, size_t pos) const noexcept {
        const unsigned char b = static_cast<unsigned char>(doc[pos]);
        if (b < 128) {
            return m_asciiClass[b];
        }
        uint32_t cp = 0;
        size_t byteLen = 0;
        if (detail::DecodeUtf8Forward(doc, pos, cp, byteLen)) {
            return ClassifyUnicodeCodePoint(cp);
        }
        return CharClass::Unknown;
    }

    CharClass ClassifyBefore(std::string_view doc, size_t endPos) const noexcept {
        const unsigned char b = static_cast<unsigned char>(doc[endPos - 1]);
        if (b < 128) {
            return m_asciiClass[b];
        }
        uint32_t cp = 0;
        if (detail::DecodeUtf8Backward(doc, endPos, cp)) {
            return ClassifyUnicodeCodePoint(cp);
        }
        return CharClass::Unknown;
    }
};

inline SpanResult BuildReplacementSpan(
    std::string_view doc,
    std::string_view needle,
    std::string_view replacement,
    int flags,
    const WordBoundaryClassifier* classifier = nullptr,
    const SpanOptions& options = SpanOptions{}) {

    SpanResult out;
    if (needle.empty() || doc.size() < needle.size()) {
        return out;
    }

    const bool matchCase = (flags & wxSTC_FIND_MATCHCASE) != 0;
    const bool wholeWord = (flags & wxSTC_FIND_WHOLEWORD) != 0;
    const size_t needleLen = needle.size();
    const size_t docLen = doc.size();

    auto abortFallback = [&]() {
        out.fallbackRequired = true;
        out.replaceCount = 0;
        out.rebuiltSpan.clear();
    };

    auto emitMatch = [&](size_t matchPos) -> bool {
        if (out.replaceCount == 0) {
            if (replacement.size() > options.maxSpanBytes) {
                abortFallback();
                return false;
            }
            out.firstMatchPos = matchPos;
        } else {
            const size_t gapLen = matchPos - out.lastMatchEnd;
            if (gapLen > options.maxGapBytes ||
                gapLen > options.maxSpanBytes ||
                replacement.size() > options.maxSpanBytes - gapLen ||
                out.rebuiltSpan.size() > options.maxSpanBytes - gapLen - replacement.size()) {
                abortFallback();
                return false;
            }
            out.rebuiltSpan.append(doc.data() + out.lastMatchEnd, gapLen);
        }
        out.rebuiltSpan.append(replacement);
        out.lastMatchEnd = matchPos + needleLen;
        ++out.replaceCount;
        return true;
    };

    if (matchCase) {
        size_t scanPos = 0;
        while (scanPos + needleLen <= docLen) {
            const size_t matchPos = doc.find(needle, scanPos);
            if (matchPos == std::string_view::npos) {
                break;
            }
            if (wholeWord && classifier) {
                const WordBoundaryResult wb = classifier->MatchesWholeWord(doc, matchPos, needleLen);
                if (wb == WordBoundaryResult::Uncertain) {
                    abortFallback();
                    return out;
                }
                if (wb == WordBoundaryResult::NoMatch) {
                    scanPos = matchPos + 1;
                    continue;
                }
            }
            if (!emitMatch(matchPos)) {
                return out;
            }
            scanPos = matchPos + needleLen;
        }
    } else {
        // Case-insensitive ASCII-folding single-pass scan
        std::string needleLower(needleLen, '\0');
        for (size_t i = 0; i < needleLen; ++i) {
            needleLower[i] = static_cast<char>(detail::AsciiToLower(static_cast<unsigned char>(needle[i])));
        }
        const unsigned char firstLower = static_cast<unsigned char>(needleLower[0]);
        const bool firstIsAsciiLetter = (firstLower >= 'a' && firstLower <= 'z');

        size_t scanPos = 0;
        const size_t maxStart = docLen - needleLen;
        while (scanPos <= maxStart) {
            size_t matchPos = std::string_view::npos;
            if (!firstIsAsciiLetter) {
                const void* found = std::memchr(doc.data() + scanPos, firstLower, (maxStart - scanPos) + 1);
                if (!found) {
                    break;
                }
                matchPos = static_cast<size_t>(static_cast<const char*>(found) - doc.data());
            } else {
                const char* p = doc.data() + scanPos;
                const char* const end = doc.data() + maxStart + 1;
                while (p < end) {
                    if ((static_cast<unsigned char>(*p) | 0x20u) == firstLower) {
                        matchPos = static_cast<size_t>(p - doc.data());
                        break;
                    }
                    ++p;
                }
                if (matchPos == std::string_view::npos) {
                    break;
                }
            }

            if (needleLen == 1 ||
                detail::AsciiCaseInsensitiveEqual(doc.data() + matchPos + 1, needleLower.data() + 1, needleLen - 1)) {
                if (wholeWord && classifier) {
                    const WordBoundaryResult wb = classifier->MatchesWholeWord(doc, matchPos, needleLen);
                    if (wb == WordBoundaryResult::Uncertain) {
                        abortFallback();
                        return out;
                    }
                    if (wb == WordBoundaryResult::NoMatch) {
                        scanPos = matchPos + 1;
                        continue;
                    }
                }
                if (!emitMatch(matchPos)) {
                    return out;
                }
                scanPos = matchPos + needleLen;
                continue;
            }
            scanPos = matchPos + 1;
        }
    }

    if (out.replaceCount > 0 && !IsSpanBoundsSafe(out.firstMatchPos, out.lastMatchEnd, out.rebuiltSpan.size())) {
        abortFallback();
    }
    return out;
}

template <typename BatchGuardFactory>
inline ExecutionResult TryExecute(
    wxStyledTextCtrl* stc,
    bool hasCustomStyle,
    std::string_view findUtf8,
    std::string_view replaceUtf8,
    int flags,
    BatchGuardFactory&& makeBatchGuard,
    const SpanOptions& options = SpanOptions{},
    int* scintillaCallCounter = nullptr) {

    ExecutionResult res;
    if (!stc || hasCustomStyle || !IsEligibleForFastPath(findUtf8, flags)) {
        return res;
    }

    auto countCall = [&]() {
        if (scintillaCallCounter) {
            ++(*scintillaCallCounter);
        }
    };

    countCall();
    const long docLen = stc->GetLength();
    if (docLen < 0) {
        return res;
    }
    if (docLen == 0) {
        res.usedFastPath = true;
        res.replaceCount = 0;
        return res;
    }
    constexpr uint64_t kMaxScintillaInt = static_cast<uint64_t>((std::numeric_limits<int>::max)());
    if (static_cast<uint64_t>(docLen) > kMaxScintillaInt) {
        return res;
    }

    countCall();
    const char* rawBuf = reinterpret_cast<const char*>(
        stc->SendMsg(kSciGetCharacterPointer, 0, 0));
    if (rawBuf == nullptr) {
        return res;
    }

    WordBoundaryClassifier classifier;
    const WordBoundaryClassifier* classifierPtr = nullptr;
    if ((flags & wxSTC_FIND_WHOLEWORD) != 0) {
        classifier.InitFromStc(stc);
        classifierPtr = &classifier;
    }

    // Build minimal [firstMatchPos, lastMatchEnd] span strictly before any mutation.
    const SpanResult span = BuildReplacementSpan(
        std::string_view(rawBuf, static_cast<size_t>(docLen)),
        findUtf8,
        replaceUtf8,
        flags,
        classifierPtr,
        options);

    if (span.fallbackRequired) {
        return res;
    }

    if (span.replaceCount > 0) {
        if (!IsSpanBoundsSafe(span.firstMatchPos, span.lastMatchEnd, span.rebuiltSpan.size())) {
            return res;
        }
        auto batchGuard = makeBatchGuard();
        (void)batchGuard;
        countCall();
        stc->SetTargetStart(static_cast<int>(span.firstMatchPos));
        countCall();
        stc->SetTargetEnd(static_cast<int>(span.lastMatchEnd));
        countCall();
        stc->SendMsg(
            kSciReplaceTarget,
            static_cast<wxUIntPtr>(span.rebuiltSpan.size()),
            reinterpret_cast<wxIntPtr>(span.rebuiltSpan.c_str()));
    }

    res.usedFastPath = true;
    res.replaceCount = span.replaceCount;
    return res;
}

} // namespace ReplaceAllFastPath
