#include "../ReplaceAllFastPath.h"

#include <wx/wx.h>
#include <wx/stc/stc.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

// Always-active check macro (never compiled out under Release / NDEBUG in CI).
#define CHECK(cond, msg)                                                                  \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " << (msg) << "\n"; \
            std::exit(1);                                                                 \
        }                                                                                 \
    } while (0)

class FastPathTestSTC : public wxStyledTextCtrl {
public:
    class ScopedBatchEdit {
    public:
        explicit ScopedBatchEdit(FastPathTestSTC* stc) : m_stc(stc) {
            if (m_stc) {
                m_stc->Freeze();
                m_stc->BeginUndoAction();
            }
        }
        ~ScopedBatchEdit() {
            if (m_stc) {
                m_stc->EndUndoAction();
                m_stc->Thaw();
            }
        }
        ScopedBatchEdit(const ScopedBatchEdit&) = delete;
        ScopedBatchEdit& operator=(const ScopedBatchEdit&) = delete;
    private:
        FastPathTestSTC* m_stc = nullptr;
    };

    int modifiedEventCount = 0;
    bool hasCustomStyle = false;

    explicit FastPathTestSTC(wxWindow* parent)
        : wxStyledTextCtrl(parent, wxID_ANY, wxDefaultPosition, wxSize(800, 600)) {
        Bind(wxEVT_STC_MODIFIED, &FastPathTestSTC::OnStcModified, this);
    }

    void LoadUtf8(const std::string& utf8) {
        SetReadOnly(false);
        hasCustomStyle = false;
        ClearAll();
        SetText(wxString::FromUTF8(utf8.data(), utf8.size()));
        EmptyUndoBuffer();
        GotoPos(0);
        SetSavePoint();
        modifiedEventCount = 0;
    }

    std::string GetUtf8() const {
        const wxString text = GetText();
        const wxScopedCharBuffer buf = text.ToUTF8();
        return std::string(buf.data() ? buf.data() : "", buf.length());
    }

private:
    void OnStcModified(wxStyledTextEvent& event) {
        const int modType = event.GetModificationType();
        if ((modType & (wxSTC_MOD_INSERTTEXT | wxSTC_MOD_DELETETEXT)) != 0) {
            ++modifiedEventCount;
        }
        event.Skip();
    }
};

int RunIncrementalScintillaReplace(
    FastPathTestSTC* stc,
    const std::string& findUtf8,
    const std::string& replaceUtf8,
    int flags,
    int* scintillaCallCounter = nullptr) {

    const wxString findStr = wxString::FromUTF8(findUtf8.data(), findUtf8.size());
    const wxString replStr = wxString::FromUTF8(replaceUtf8.data(), replaceUtf8.size());
    const long findByteLen = static_cast<long>(findUtf8.size());
    const long replByteLen = static_cast<long>(replaceUtf8.size());
    if (findByteLen <= 0) {
        return 0;
    }

    auto countCall = [&]() {
        if (scintillaCallCounter) {
            ++(*scintillaCallCounter);
        }
    };

    int replaceCount = 0;
    FastPathTestSTC::ScopedBatchEdit batchGuard(stc);
    countCall();
    long currentPos = 0;
    long endPos = stc->GetLength();
    while (currentPos < endPos) {
        countCall();
        const long foundPos = stc->FindText(currentPos, endPos, findStr, flags);
        if (foundPos == -1) {
            break;
        }
        countCall();
        stc->SetTargetStart(static_cast<int>(foundPos));
        countCall();
        stc->SetTargetEnd(static_cast<int>(foundPos + findByteLen));
        countCall();
        stc->ReplaceTarget(replStr);
        currentPos = foundPos + replByteLen;
        countCall();
        endPos = stc->GetLength();
        ++replaceCount;
    }
    return replaceCount;
}

ReplaceAllFastPath::ExecutionResult RunProductionReplaceAll(
    FastPathTestSTC* stc,
    const std::string& findUtf8,
    const std::string& replaceUtf8,
    int flags,
    const ReplaceAllFastPath::SpanOptions& options = ReplaceAllFastPath::SpanOptions{},
    int* scintillaCallCounter = nullptr) {

    ReplaceAllFastPath::ExecutionResult res = ReplaceAllFastPath::TryExecute(
        stc,
        stc->hasCustomStyle,
        findUtf8,
        replaceUtf8,
        flags,
        [stc]() { return FastPathTestSTC::ScopedBatchEdit(stc); },
        options,
        scintillaCallCounter);

    if (!res.usedFastPath) {
        res.replaceCount = RunIncrementalScintillaReplace(stc, findUtf8, replaceUtf8, flags, scintillaCallCounter);
    }
    return res;
}

} // namespace

class ReplaceAllFastPathTestApp : public wxApp {
public:
    bool OnInit() override { return true; }

    int OnRun() override {
        wxFrame* frame = new wxFrame(nullptr, wxID_ANY, "ReplaceAllFastPathTest", wxDefaultPosition, wxSize(800, 600));
        FastPathTestSTC* stc = new FastPathTestSTC(frame);

        // ------------------------------------------------------------------
        // 1. Differential equivalence tests against real Scintilla
        //    (ASCII, CJK, CRLF, leading/trailing whitespace, Unicode symbols, Emoji fallback)
        // ------------------------------------------------------------------
        struct DiffCase {
            const char* name;
            const char* docUtf8;
            const char* findUtf8;
            const char* replaceUtf8;
            int flags;
            bool expectFastPath;
        };

        const std::vector<DiffCase> diffCases = {
            {"case-sensitive basic", "Foo foo FOO foo_bar foo", "foo", "BAR", wxSTC_FIND_MATCHCASE, true},
            {"case-insensitive ASCII", "Foo foo FOO fOo bar", "foo", "baz", 0, true},
            {"whole-word ASCII", "foo foobar _foo foo_ 1foo foo1 foo! !foo (foo)", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"whole-word + match-case", "Foo foo FOO foo_bar (Foo) foo!", "Foo", "Z", wxSTC_FIND_MATCHCASE | wxSTC_FIND_WHOLEWORD, true},
            {"whole-word punctuation", "foo! !foo !! ! a!b foo!bar", "!", "#", wxSTC_FIND_WHOLEWORD, true},
            {"whole-word mixed punct", "foo! !foo foo!! foo!bar", "foo!", "OK", wxSTC_FIND_WHOLEWORD, true},
            {"CRLF boundaries whole-word", "bar\r\nfoo\r\nbaz\r\nfoo", "foo", "OK", wxSTC_FIND_WHOLEWORD, true},
            {"CRLF internal needle whole-word", "foo\r\nbar baz foo\r\nbar", "foo\r\nbar", "LINE", wxSTC_FIND_WHOLEWORD, true},
            {"CRLF needle whole-word (no match)", "a\r\nb\r\nc", "\r\n", "X", wxSTC_FIND_WHOLEWORD, true},
            {"leading space needle whole-word", "a foo b foo", " foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"leading space at BOF whole-word", " foo b foo", " foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"trailing space needle whole-word", "a foo b foo ", "foo ", "X", wxSTC_FIND_WHOLEWORD, true},
            {"space-only needle whole-word", "a foo b", " ", "_", wxSTC_FIND_WHOLEWORD, true},
            {"space-only doc whole-word", " ", " ", "_", wxSTC_FIND_WHOLEWORD, true},
            {"leading tab needle whole-word", "a\tfoo\tb", "\tfoo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode U+00B7 middle dot boundary", "foo\xC2\xB7""bar \xC2\xB7""foo\xC2\xB7", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode pound sign boundary", "foo\xC2\xA3""bar \xC2\xA3""foo\xC2\xA3", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode guillemets boundary", "\xC2\xAB""foo\xC2\xBB bar\xC2\xAB""foo\xC2\xBB", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode arrows boundary", "foo\xE2\x86\x92""bar \xE2\x86\x92""foo\xE2\x86\x92", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode math symbol boundary", "foo\xE2\x88\x91""bar \xE2\x88\x91""foo\xE2\x88\x91", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode em-dash & copyright boundary", "foo\xE2\x80\x94""bar \xC2\xA9""foo\xC2\xA9", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode accented word adjacent (no match)", "foo\xC3\xA9""bar \xC3\xA9""foo\xC3\xA9", "foo", "X", wxSTC_FIND_WHOLEWORD, true},
            {"Unicode Emoji boundary -> conservative fallback", "foo\xF0\x9F\x98\x80""bar \xF0\x9F\x98\x80""foo\xF0\x9F\x98\x80", "foo", "X", wxSTC_FIND_WHOLEWORD, false},
            {"Unicode Emoji needle whole-word -> fallback", "a\xF0\x9F\x98\x80""b \xF0\x9F\x98\x80 \xF0\x9F\x98\x80\xF0\x9F\x98\x80", "\xF0\x9F\x98\x80", "E", wxSTC_FIND_WHOLEWORD, false},
            {"Unicode Dingbat U+2713 boundary -> fallback", "foo\xE2\x9C\x93""bar \xE2\x9C\x93""foo\xE2\x9C\x93", "foo", "X", wxSTC_FIND_WHOLEWORD, false},
            {"Unicode Emoji without whole-word -> fast path", "a\xF0\x9F\x98\x80""b \xF0\x9F\x98\x80", "\xF0\x9F\x98\x80", "E", 0, true},
            {"CJK UTF-8 case-sensitive", "测试词 测试词abc 测试词 测试词中 中测试词", "测试词", "替换后的新词", wxSTC_FIND_MATCHCASE, true},
            {"CJK UTF-8 case-insensitive", "测试词 测试词abc 测试词", "测试词", "词", 0, true},
            {"CJK UTF-8 whole-word + CJK punct", "测试词，测试词 测试词abc 测试词中 中测试词 测试词。", "测试词", "新词", wxSTC_FIND_WHOLEWORD, true},
            {"CJK self-containing replacement", "中文 中文 中文", "中文", "中文扩展中文", 0, true},
            {"overlapping needle aaaa/aa", "aaaa aaaaa aa", "aa", "B", wxSTC_FIND_MATCHCASE, true},
            {"overlapping needle abababa/aba", "abababa ababa aba", "aba", "X", wxSTC_FIND_MATCHCASE, true},
            {"overlapping with empty replacement", "aabb ababa aabb", "ab", "", wxSTC_FIND_MATCHCASE, true},
            {"empty replacement whole-word", "foo foo foo_bar foo", "foo", "", wxSTC_FIND_WHOLEWORD, true},
            {"zero matches", "alpha beta gamma", "delta", "EPSILON", 0, true},
            {"non-ASCII cased fallback", "caf\xC3\xA9 CAF\xC3\x89 Caf\xC3\xA9", "caf\xC3\xA9", "tea", 0, false},
            {"non-ASCII cased match-case fast", "caf\xC3\xA9 CAF\xC3\x89 Caf\xC3\xA9", "caf\xC3\xA9", "tea", wxSTC_FIND_MATCHCASE, true},
        };

        for (const auto& tc : diffCases) {
            stc->LoadUtf8(tc.docUtf8);
            const int legacyCount = RunIncrementalScintillaReplace(stc, tc.findUtf8, tc.replaceUtf8, tc.flags);
            const std::string legacyOut = stc->GetUtf8();

            stc->LoadUtf8(tc.docUtf8);
            const auto fastRes = RunProductionReplaceAll(stc, tc.findUtf8, tc.replaceUtf8, tc.flags);
            const std::string fastOut = stc->GetUtf8();

            if (fastRes.usedFastPath != tc.expectFastPath || fastRes.replaceCount != legacyCount || fastOut != legacyOut) {
                std::cerr << "[FAIL] DiffCase \"" << tc.name << "\": usedFastPath=" << fastRes.usedFastPath
                          << " (expected " << tc.expectFastPath << "), count=" << fastRes.replaceCount
                          << " (legacy=" << legacyCount << ")\n"
                          << "  legacy: [" << legacyOut << "]\n"
                          << "  fast  : [" << fastOut << "]\n";
                frame->Destroy();
                return 1;
            }
            if (tc.expectFastPath) {
                CHECK(stc->modifiedEventCount <= 2, "Fast path must fire <= 2 wxEVT_STC_MODIFIED events");
                if (fastRes.replaceCount == 0) {
                    CHECK(stc->modifiedEventCount == 0, "Zero-match ReplaceAll must fire 0 modification events");
                }
            }
            if (fastRes.replaceCount > 0) {
                CHECK(stc->CanUndo(), "CanUndo must be true after replacement");
                stc->Undo();
                CHECK(stc->GetUtf8() == tc.docUtf8, "Single-step Undo must restore exact original UTF-8");
            }
        }
        std::cout << "[PASS] Differential equivalence: " << diffCases.size()
                  << " cases (ASCII, CRLF, whitespace, Unicode symbols, Emoji fallback, CJK, overlaps)\n";

        // ------------------------------------------------------------------
        // 2. Minimal span, sparse giant-gap fallback, and maxSpanBytes fallback
        // ------------------------------------------------------------------
        {
            const std::string prefix(10000, 'A');
            const std::string suffix(10000, 'Z');
            const std::string doc = prefix + "NEEDLE" + suffix;
            const auto span = ReplaceAllFastPath::BuildReplacementSpan(doc, "NEEDLE", "OK", wxSTC_FIND_MATCHCASE);
            CHECK(!span.fallbackRequired, "Single match must not require fallback");
            CHECK(span.replaceCount == 1, "Single match count");
            CHECK(span.firstMatchPos == 10000, "Minimal span start");
            CHECK(span.lastMatchEnd == 10006, "Minimal span end");
            CHECK(span.rebuiltSpan == "OK", "Minimal span must not copy prefix/suffix");

            // Sparse giant gap (> default 256 KiB): two matches separated by 512 KiB of unchanged text
            const std::string giantGap(512 * 1024, 'x');
            const std::string sparseDoc = "MATCH_A " + giantGap + " MATCH_A";
            const auto sparseSpan = ReplaceAllFastPath::BuildReplacementSpan(
                sparseDoc, "MATCH_A", "REPLACED", wxSTC_FIND_MATCHCASE);
            CHECK(sparseSpan.fallbackRequired, "Sparse giant gap (>256 KiB) must trigger fallback");
            CHECK(sparseSpan.rebuiltSpan.empty(), "Aborted span must release rebuilt buffer");

            // End-to-end TryExecute on sparse doc must fall back and produce byte-identical result
            stc->LoadUtf8(sparseDoc);
            const int legacySparseCount = RunIncrementalScintillaReplace(stc, "MATCH_A", "REPLACED", wxSTC_FIND_MATCHCASE);
            const std::string legacySparseOut = stc->GetUtf8();

            stc->LoadUtf8(sparseDoc);
            const auto prodSparseRes = RunProductionReplaceAll(stc, "MATCH_A", "REPLACED", wxSTC_FIND_MATCHCASE);
            CHECK(!prodSparseRes.usedFastPath, "Sparse giant gap must fall back to incremental replace");
            CHECK(prodSparseRes.replaceCount == legacySparseCount && prodSparseRes.replaceCount == 2,
                  "Sparse fallback match count");
            CHECK(stc->GetUtf8() == legacySparseOut, "Sparse fallback output must be byte-identical");

            // maxSpanBytes cap fallback (using custom small SpanOptions)
            ReplaceAllFastPath::SpanOptions tinyOpts;
            tinyOpts.maxGapBytes = 1024;
            tinyOpts.maxSpanBytes = 32;
            const auto cappedSpan = ReplaceAllFastPath::BuildReplacementSpan(
                "aa bb aa bb aa bb aa bb", "aa", "LONGER_REPLACEMENT", wxSTC_FIND_MATCHCASE, nullptr, tinyOpts);
            CHECK(cappedSpan.fallbackRequired, "Exceeding maxSpanBytes must trigger fallback");
        }
        std::cout << "[PASS] Sparse giant-gap (>256 KiB) and maxSpanBytes fallback verified\n";

        // ------------------------------------------------------------------
        // 3. Bounds-check guard against int overflow for SCI_REPLACETARGET
        // ------------------------------------------------------------------
        {
            constexpr size_t kMaxInt = static_cast<size_t>((std::numeric_limits<int>::max)());
            CHECK(ReplaceAllFastPath::IsSpanBoundsSafe(0, 0, 0), "Zero span is safe");
            CHECK(ReplaceAllFastPath::IsSpanBoundsSafe(0, kMaxInt, kMaxInt), "INT_MAX boundary is safe");
            CHECK(!ReplaceAllFastPath::IsSpanBoundsSafe(10, 5, 5), "Inverted span must be rejected");
            if constexpr (sizeof(size_t) > sizeof(int)) {
                const size_t overMax = kMaxInt + 1;
                CHECK(!ReplaceAllFastPath::IsSpanBoundsSafe(overMax, overMax, 1), "firstMatchPos > INT_MAX rejected");
                CHECK(!ReplaceAllFastPath::IsSpanBoundsSafe(0, overMax, 1), "lastMatchEnd > INT_MAX rejected");
                CHECK(!ReplaceAllFastPath::IsSpanBoundsSafe(0, 10, overMax), "rebuiltSpan.size() > INT_MAX rejected");
            }
        }
        std::cout << "[PASS] SCI_REPLACETARGET int-overflow bounds checks verified\n";

        // ------------------------------------------------------------------
        // 4. 10,000-match unstyled note: <=5 Scintilla calls & <=2 modified events
        //    plus styled-note fallback verification
        // ------------------------------------------------------------------
        {
            std::string note10k;
            note10k.reserve(10000 * 64);
            for (int i = 0; i < 10000; ++i) {
                note10k += "Line ";
                note10k += std::to_string(i);
                note10k += ": alpha tok10k beta gamma delta\n";
            }

            // Styled note must fall back and preserve inline style
            stc->LoadUtf8(note10k);
            stc->hasCustomStyle = true;
            stc->StartStyling(0);
            stc->SetStyling(4, 40);
            const auto styledRes = RunProductionReplaceAll(stc, "tok10k", "TOK_REPLACED", wxSTC_FIND_MATCHCASE);
            CHECK(!styledRes.usedFastPath, "Styled note must fall back to incremental replace");
            CHECK(styledRes.replaceCount == 10000, "Styled note must replace all 10,000 matches");
            CHECK(stc->GetStyleAt(0) == 40, "Untouched inline style must survive styled-note fallback");

            // Unstyled note must use fast path with <= 5 Scintilla calls & <= 2 modified events
            stc->LoadUtf8(note10k);
            int fastCalls = 0;
            const auto fastRes = RunProductionReplaceAll(
                stc, "tok10k", "TOK_REPLACED", wxSTC_FIND_MATCHCASE, ReplaceAllFastPath::SpanOptions{}, &fastCalls);
            const int fastMods = stc->modifiedEventCount;
            CHECK(fastRes.usedFastPath, "Unstyled 10k note must use fast path");
            CHECK(fastRes.replaceCount == 10000, "Fast path must replace all 10,000 matches");
            CHECK(fastCalls <= 5, "Fast path must execute <= 5 Scintilla calls");
            CHECK(fastMods <= 2, "Fast path must fire <= 2 wxEVT_STC_MODIFIED events");
            const std::string fastOut = stc->GetUtf8();

            CHECK(stc->CanUndo(), "CanUndo after 10k fast-path ReplaceAll");
            stc->Undo();
            CHECK(stc->GetUtf8() == note10k, "Single-step Undo must restore 10k note");

            // Contrast with per-match incremental loop
            stc->LoadUtf8(note10k);
            int legacyCalls = 0;
            const int legacyCount = RunIncrementalScintillaReplace(
                stc, "tok10k", "TOK_REPLACED", wxSTC_FIND_MATCHCASE, &legacyCalls);
            CHECK(legacyCount == 10000, "Legacy count must match");
            CHECK(stc->GetUtf8() == fastOut, "10k output must be byte-identical");
            CHECK(stc->modifiedEventCount >= 20000, "Incremental loop fires >= 2*M modification events");
            CHECK(legacyCalls >= 50000, "Incremental loop executes >= 5*M Scintilla calls");

            std::cout << "[PASS] 10,000-match unstyled ReplaceAll: Scintilla calls "
                      << legacyCalls << " -> " << fastCalls
                      << ", modified events " << stc->modifiedEventCount << " -> " << fastMods << "\n";
        }

        // ------------------------------------------------------------------
        // 5. Large-note benchmark (~500 KB / 10k matches)
        // ------------------------------------------------------------------
        {
            std::string doc500k;
            doc500k.reserve(5000 * 110);
            for (int i = 0; i < 5000; ++i) {
                doc500k += "L00000: The quick brown fox jumps over the lazy dog; alpha perfTok beta alpha perfTok beta\n";
            }

            stc->LoadUtf8(doc500k);
            int beforeCalls = 0;
            const auto bt0 = std::chrono::steady_clock::now();
            const int beforeCount = RunIncrementalScintillaReplace(
                stc, "perfTok", "PERF_REPLACED", wxSTC_FIND_MATCHCASE, &beforeCalls);
            const auto bt1 = std::chrono::steady_clock::now();
            const double beforeMs = std::chrono::duration<double, std::milli>(bt1 - bt0).count();
            const int beforeMods = stc->modifiedEventCount;
            const std::string beforeOut = stc->GetUtf8();

            stc->LoadUtf8(doc500k);
            int afterCalls = 0;
            const auto at0 = std::chrono::steady_clock::now();
            const auto afterRes = RunProductionReplaceAll(
                stc, "perfTok", "PERF_REPLACED", wxSTC_FIND_MATCHCASE, ReplaceAllFastPath::SpanOptions{}, &afterCalls);
            const auto at1 = std::chrono::steady_clock::now();
            const double afterMs = std::chrono::duration<double, std::milli>(at1 - at0).count();
            const int afterMods = stc->modifiedEventCount;

            CHECK(beforeCount == 10000 && afterRes.replaceCount == 10000, "Benchmark match count");
            CHECK(afterRes.usedFastPath, "Benchmark must use fast path");
            CHECK(stc->GetUtf8() == beforeOut, "Benchmark output must be byte-identical");
            CHECK(afterCalls <= 5, "Benchmark fast path <= 5 Scintilla calls");
            CHECK(afterMods <= 2, "Benchmark fast path <= 2 modified events");

            std::printf("[BENCH] ReplaceAll 500KB (%zu KB, 10000 matches): Before = %.2f ms (calls=%d, mods=%d) | After = %.2f ms (calls=%d, mods=%d) (%.1fx faster)\n",
                        doc500k.size() / 1024, beforeMs, beforeCalls, beforeMods, afterMs, afterCalls, afterMods,
                        beforeMs / (std::max)(afterMs, 0.001));
        }

        frame->Destroy();
        return 0;
    }
};

wxIMPLEMENT_APP_CONSOLE(ReplaceAllFastPathTestApp);
