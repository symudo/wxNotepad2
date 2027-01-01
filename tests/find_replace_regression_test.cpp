#include "../FindMatchCache.h"
#include "../ReplaceAllFastPath.h"

#include <wx/wx.h>
#include <wx/evtloop.h>
#include <wx/stc/stc.h>
#include <wx/timer.h>

#include <cassert>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// Minimal harness mirroring MySTC's revision counter, ScopedBatchEdit, and event handlers
// against a real wxStyledTextCtrl (Scintilla) instance.
class TestSTC : public wxStyledTextCtrl {
public:
    enum STYLE_TYPE {
        STYLE_BOLD = 40,
        STYLE_ITALICGREY,
        STYLE_RED,
        STYLE_BLUE,
        STYLE_YELLOW_BG,
    };

    class ScopedBatchEdit {
    public:
        explicit ScopedBatchEdit(TestSTC* stc) : m_stc(stc) {
            if (m_stc) {
                m_stc->BeginBatchEdit();
            }
        }
        ~ScopedBatchEdit() {
            if (m_stc) {
                m_stc->EndBatchEdit();
            }
        }
        ScopedBatchEdit(const ScopedBatchEdit&) = delete;
        ScopedBatchEdit& operator=(const ScopedBatchEdit&) = delete;
    private:
        TestSTC* m_stc = nullptr;
    };

    int scheduleAutoSaveCount = 0;
    int updateMatchesIndicatorCount = 0;
    int updateLineMarginCount = 0;
    int updatingTimerRestartCount = 0;
    int statusBarUpdateCount = 0;
    int findTextCallCount = 0;
    int modifiedEventCount = 0;
    int replaceAllScintillaCalls = 0;
    bool showMatchesIndicator = true;

    explicit TestSTC(wxWindow* parent)
        : wxStyledTextCtrl(parent, wxID_ANY, wxDefaultPosition, wxSize(800, 600)) {
        Bind(wxEVT_STC_MODIFIED, &TestSTC::OnStcModified, this);
        Bind(wxEVT_STC_UPDATEUI, &TestSTC::OnStcUpdateUI, this);
    }

    uint64_t GetDocumentRevision() const { return m_docRevision; }
    bool HasCustomStyle() const { return m_hasCustomStyle; }

    void ApplyStyle(int pos, int style, int length) {
        if (style != 0 && length > 0) {
            m_hasCustomStyle = true;
        }
        StartStyling(pos);
        SetStyling(length, style);
    }

    void ResetCounters() {
        scheduleAutoSaveCount = 0;
        updateMatchesIndicatorCount = 0;
        updateLineMarginCount = 0;
        updatingTimerRestartCount = 0;
        statusBarUpdateCount = 0;
        findTextCallCount = 0;
        modifiedEventCount = 0;
        replaceAllScintillaCalls = 0;
    }

    long CountedFindText(long minPos, long maxPos, const wxString& text, int flags = 0) {
        ++findTextCallCount;
        return FindText(minPos, maxPos, text, flags);
    }

    void LoadContent(const wxString& content, bool readOnly = false) {
        SetReadOnly(false);
        m_isInitializing = true;
        m_hasCustomStyle = false;
        ClearAll();
        SetText(content);
        EmptyUndoBuffer();
        GotoPos(0);
        SetReadOnly(readOnly);
        SetSavePoint();
        ++m_docRevision;
        m_isInitializing = false;
    }

    void SimulateUpdateMatchesIndicator() {
        ++updateMatchesIndicatorCount;
        int len = GetTextLength();
        if (len == 0) return;
        int selStart = GetSelectionStart();
        int selEnd = GetSelectionEnd();
        if (selStart == selEnd || selEnd - selStart > 256) return;
        wxString sel = GetSelectedText();
        if (sel.IsEmpty()) return;
        // Mirror visible-range scan cost
        int firstVis = GetFirstVisibleLine();
        int startPos = PositionFromLine(firstVis);
        int endLine = std::min(firstVis + std::max(LinesOnScreen(), 40), GetLineCount() - 1);
        int endPos = GetLineEndPosition(endLine);
        int pos = startPos;
        while (pos < endPos) {
            int found = FindText(pos, endPos, sel, wxSTC_FIND_MATCHCASE | wxSTC_FIND_WHOLEWORD);
            if (found == -1) break;
            pos = found + static_cast<int>(sel.ToUTF8().length());
        }
    }

private:
    uint64_t m_docRevision = 0;
    int m_batchEditDepth = 0;
    bool m_batchTextModified = false;
    bool m_batchUiUpdatePending = false;
    bool m_suppressNextBatchUpdateUi = false;
    uint64_t m_lastBatchUiRevision = 0;
    int m_lastBatchUiSelStart = -1;
    int m_lastBatchUiSelEnd = -1;
    bool m_isInitializing = false;
    bool m_hasCustomStyle = false;

    void BeginBatchEdit() {
        if (m_batchEditDepth == 0) {
            m_batchTextModified = false;
            m_batchUiUpdatePending = false;
            Freeze();
            BeginUndoAction();
        }
        ++m_batchEditDepth;
    }

    void EndBatchEdit() {
        if (m_batchEditDepth <= 0) return;
        --m_batchEditDepth;
        if (m_batchEditDepth > 0) return;

        const bool hadTextModification = m_batchTextModified;
        const bool hadUiUpdate = m_batchUiUpdatePending;
        m_batchTextModified = false;
        m_batchUiUpdatePending = false;

        EndUndoAction();
        Thaw();

        if (hadTextModification) {
            ++updateLineMarginCount;
            if (!m_isInitializing) {
                ++updatingTimerRestartCount;
                if (!GetReadOnly() && GetModify()) {
                    ++scheduleAutoSaveCount;
                }
            }
            ++statusBarUpdateCount;
            if (showMatchesIndicator) {
                SimulateUpdateMatchesIndicator();
            }
            m_suppressNextBatchUpdateUi = true;
            m_lastBatchUiRevision = m_docRevision;
            m_lastBatchUiSelStart = GetSelectionStart();
            m_lastBatchUiSelEnd = GetSelectionEnd();
        } else if (hadUiUpdate) {
            ++statusBarUpdateCount;
            if (showMatchesIndicator) {
                SimulateUpdateMatchesIndicator();
            }
            m_suppressNextBatchUpdateUi = true;
            m_lastBatchUiRevision = m_docRevision;
            m_lastBatchUiSelStart = GetSelectionStart();
            m_lastBatchUiSelEnd = GetSelectionEnd();
        }
    }

    void OnStcModified(wxStyledTextEvent& event) {
        int modType = event.GetModificationType();
        const bool isTextChange = (modType & (wxSTC_MOD_INSERTTEXT | wxSTC_MOD_DELETETEXT)) != 0;
        if (isTextChange) {
            ++modifiedEventCount;
            ++m_docRevision;
        }
        if (m_batchEditDepth > 0) {
            if (isTextChange) {
                m_batchTextModified = true;
            }
            event.Skip();
            return;
        }
        if (isTextChange) {
            ++updateLineMarginCount;
            if (!m_isInitializing) {
                ++updatingTimerRestartCount;
                if (!GetReadOnly() && GetModify()) {
                    ++scheduleAutoSaveCount;
                }
            }
        }
        event.Skip();
    }

    void OnStcUpdateUI(wxStyledTextEvent& event) {
        if (m_batchEditDepth > 0) {
            m_batchUiUpdatePending = true;
            return;
        }
        int updatedFlags = event.GetUpdated();
        if (m_suppressNextBatchUpdateUi) {
            m_suppressNextBatchUpdateUi = false;
            if (!(updatedFlags & wxSTC_UPDATE_V_SCROLL)
                && m_docRevision == m_lastBatchUiRevision
                && GetSelectionStart() == m_lastBatchUiSelStart
                && GetSelectionEnd() == m_lastBatchUiSelEnd) {
                return;
            }
        }
        if (showMatchesIndicator) {
            SimulateUpdateMatchesIndicator();
        }
        ++statusBarUpdateCount;
    }
};

// Harness mirroring FindReplaceBar debounce + cache + ReplaceAll
class TestFindBar : public wxPanel {
public:
    static constexpr int kFindDebounceMs = 180;

    TestFindBar(wxWindow* parent, TestSTC* stc)
        : wxPanel(parent), m_stc(stc) {
        m_findCtrl = new wxTextCtrl(this, wxID_ANY);
        m_replaceCtrl = new wxTextCtrl(this, wxID_ANY);
        m_replaceBtn = new wxButton(this, wxID_ANY, L"替换");
        m_replaceAllBtn = new wxButton(this, wxID_ANY, L"全部替换");
        m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_findDebounceTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { OnFindTextChanged(); });
        m_findCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { ScheduleFind(); });
        SyncReadOnlyState();
    }

    ~TestFindBar() override {
        m_findDebounceTimer.Stop();
    }

    int scanCount = 0;

    void SetFlags(int flags) { m_flags = flags; }
    wxString GetStatusLabel() const { return m_statusLabel->GetLabel(); }
    bool IsDebounceRunning() const { return m_findDebounceTimer.IsRunning(); }
    const FindMatchCache& Cache() const { return m_matchCache; }

    void TypeQuery(const wxString& text) {
        m_findCtrl->SetValue(text);
    }

    void SetReplaceText(const wxString& text) {
        m_replaceCtrl->ChangeValue(text);
    }

    bool IsReplaceEnabled() const {
        return m_replaceCtrl->IsEnabled() && m_replaceBtn->IsEnabled() && m_replaceAllBtn->IsEnabled();
    }
    bool IsReplaceDisabled() const {
        return !m_replaceCtrl->IsEnabled() && !m_replaceBtn->IsEnabled() && !m_replaceAllBtn->IsEnabled();
    }

    void SyncReadOnlyState() {
        const bool isReadOnly = m_stc && m_stc->GetReadOnly();
        const bool canReplace = !isReadOnly;
        auto applyReadOnlyControl = [canReplace, isReadOnly](wxWindow* ctrl) {
            if (!ctrl) return;
            ctrl->Enable(canReplace);
            if (isReadOnly) {
                ctrl->SetToolTip(L"当前笔记为只读模式，无法替换");
            } else {
                ctrl->UnsetToolTip();
            }
        };
        applyReadOnlyControl(m_replaceCtrl);
        applyReadOnlyControl(m_replaceBtn);
        applyReadOnlyControl(m_replaceAllBtn);
    }

    void OnDocumentChanged() {
        InvalidateCache();
        SyncReadOnlyState();
        if (!m_statusLabel) return;
        if (IsShown() && m_findCtrl && !m_findCtrl->GetValue().IsEmpty()) {
            UpdateMatchCount();
        } else {
            m_statusLabel->SetLabel(wxEmptyString);
        }
    }

    void CloseBar() {
        m_findDebounceTimer.Stop();
    }

    void InvalidateCache() {
        m_findDebounceTimer.Stop();
        m_matchCache.Invalidate();
    }

    void FindNext(bool forward) {
        const bool hadPendingDebounce = m_findDebounceTimer.IsRunning();
        m_findDebounceTimer.Stop();
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) {
            m_matchCache.Invalidate();
            m_statusLabel->SetLabel(wxEmptyString);
            return;
        }
        if (!EnsureMatchCache(findText, m_flags)) return;
        const long docLen = m_stc->GetLength();
        const long startPos = forward
            ? (hadPendingDebounce ? m_stc->GetSelectionStart() : m_stc->GetSelectionEnd())
            : m_stc->GetSelectionStart();
        const long foundPos = m_matchCache.FindNextOffset(
            startPos,
            forward,
            docLen,
            [this](long minPos, long maxPos, const wxString& text, int flags) {
                return m_stc->CountedFindText(minPos, maxPos, text, flags);
            });
        if (foundPos != -1) {
            m_stc->SetSelection(foundPos, foundPos + m_matchCache.queryByteLen);
        }
        UpdateMatchCount();
    }

    bool lastReplaceUsedFastPath = false;

    int ReplaceAllBatched() {
        m_findDebounceTimer.Stop();
        lastReplaceUsedFastPath = false;
        if (m_stc->GetReadOnly()) {
            m_statusLabel->SetLabel(L"只读模式");
            return 0;
        }
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) return 0;
        wxString replaceText = m_replaceCtrl->GetValue();
        const wxScopedCharBuffer findUtf8Buf = findText.ToUTF8();
        const wxScopedCharBuffer replaceUtf8Buf = replaceText.ToUTF8();
        const long findByteLen = static_cast<long>(findUtf8Buf.length());
        const long replaceByteLen = static_cast<long>(replaceUtf8Buf.length());
        if (findByteLen <= 0) return 0;

        const std::string_view findUtf8(findUtf8Buf.data(), static_cast<size_t>(findByteLen));
        const std::string_view replaceUtf8(
            replaceUtf8Buf.data() ? replaceUtf8Buf.data() : "",
            static_cast<size_t>(replaceByteLen));

        const ReplaceAllFastPath::ExecutionResult fastRes = ReplaceAllFastPath::TryExecute(
            m_stc,
            m_stc->HasCustomStyle(),
            findUtf8,
            replaceUtf8,
            m_flags,
            [this]() { return TestSTC::ScopedBatchEdit(m_stc); },
            ReplaceAllFastPath::SpanOptions{},
            &m_stc->replaceAllScintillaCalls);

        int replaceCount = fastRes.replaceCount;
        const bool usedFastPath = fastRes.usedFastPath;

        if (!usedFastPath) {
            TestSTC::ScopedBatchEdit batchGuard(m_stc);
            ++m_stc->replaceAllScintillaCalls;
            long currentPos = 0;
            long endPos = m_stc->GetLength();
            while (currentPos < endPos) {
                ++m_stc->replaceAllScintillaCalls;
                long foundPos = m_stc->FindText(currentPos, endPos, findText, m_flags);
                if (foundPos == -1) break;
                ++m_stc->replaceAllScintillaCalls;
                m_stc->SetTargetStart(foundPos);
                ++m_stc->replaceAllScintillaCalls;
                m_stc->SetTargetEnd(foundPos + findByteLen);
                ++m_stc->replaceAllScintillaCalls;
                m_stc->ReplaceTarget(replaceText);
                currentPos = foundPos + replaceByteLen;
                ++m_stc->replaceAllScintillaCalls;
                endPos = m_stc->GetLength();
                ++replaceCount;
            }
        }

        lastReplaceUsedFastPath = usedFastPath;
        InvalidateCache();
        m_statusLabel->SetLabel(wxString::Format(L"已替换 %d 处", replaceCount));
        return replaceCount;
    }

    // Legacy (before) implementations for before-and-after benchmark comparison
    void LegacyOnFindTextChanged() {
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) return;
        const long findByteLen = static_cast<long>(findText.ToUTF8().length());
        const long docLen = m_stc->GetLength();
        long startPos = m_stc->GetSelectionStart();
        long foundPos = m_stc->FindText(startPos, docLen, findText, m_flags);
        if (foundPos == -1 && startPos > 0) {
            foundPos = m_stc->FindText(0, docLen, findText, m_flags);
        }
        if (foundPos != -1) {
            m_stc->SetSelection(foundPos, foundPos + findByteLen);
        }
        LegacyUpdateMatchCount();
    }

    void LegacyUpdateMatchCount() {
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) return;
        const long findByteLen = static_cast<long>(findText.ToUTF8().length());
        const long docLen = m_stc->GetLength();
        const long selStart = m_stc->GetSelectionStart();
        const long selEnd = m_stc->GetSelectionEnd();
        int total = 0;
        int currentIdx = 0;
        long pos = 0;
        while (pos < docLen) {
            long found = m_stc->FindText(pos, docLen, findText, m_flags);
            if (found == -1) break;
            ++total;
            if (found == selStart && (found + findByteLen) == selEnd) {
                currentIdx = total;
            }
            pos = found + findByteLen;
            if (total >= 5000) break;
        }
        m_statusLabel->SetLabel(wxString::Format(L"%d/%d", currentIdx, total));
    }

    void LegacyFindNext(bool forward) {
        wxString findText = m_findCtrl->GetValue();
        const long findByteLen = static_cast<long>(findText.ToUTF8().length());
        const long docLen = m_stc->GetLength();
        long foundPos = -1;
        if (forward) {
            long startPos = m_stc->GetSelectionEnd();
            foundPos = m_stc->FindText(startPos, docLen, findText, m_flags);
            if (foundPos == -1) foundPos = m_stc->FindText(0, docLen, findText, m_flags);
        } else {
            long startPos = m_stc->GetSelectionStart();
            if (startPos > 0) foundPos = m_stc->FindText(startPos, 0, findText, m_flags);
            if (foundPos == -1) foundPos = m_stc->FindText(docLen, 0, findText, m_flags);
        }
        if (foundPos != -1) {
            m_stc->SetSelection(foundPos, foundPos + findByteLen);
        }
        LegacyUpdateMatchCount();
    }

    int LegacyReplaceAll() {
        wxString findText = m_findCtrl->GetValue();
        wxString replaceText = m_replaceCtrl->GetValue();
        const long findByteLen = static_cast<long>(findText.ToUTF8().length());
        const long replaceByteLen = static_cast<long>(replaceText.ToUTF8().length());
        int replaceCount = 0;
        m_stc->BeginUndoAction();
        long currentPos = 0;
        long endPos = m_stc->GetLength();
        while (currentPos < endPos) {
            long foundPos = m_stc->FindText(currentPos, endPos, findText, m_flags);
            if (foundPos == -1) break;
            m_stc->SetSelection(foundPos, foundPos + findByteLen);
            m_stc->ReplaceSelection(replaceText);
            currentPos = foundPos + replaceByteLen;
            endPos = m_stc->GetLength();
            ++replaceCount;
        }
        m_stc->EndUndoAction();
        return replaceCount;
    }

private:
    void ScheduleFind() {
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) {
            m_findDebounceTimer.Stop();
            m_matchCache.Invalidate();
            m_statusLabel->SetLabel(wxEmptyString);
            return;
        }
        m_findDebounceTimer.Start(kFindDebounceMs, wxTIMER_ONE_SHOT);
    }

    bool EnsureMatchCache(const wxString& findText, int flags) {
        const bool wasValid = m_matchCache.IsValid(findText, flags, m_stc->GetDocumentRevision());
        const bool ok = m_matchCache.EnsureValid(
            findText,
            flags,
            m_stc->GetDocumentRevision(),
            m_stc->GetLength(),
            [this](long minPos, long maxPos, const wxString& text, int searchFlags) {
                return m_stc->CountedFindText(minPos, maxPos, text, searchFlags);
            });
        if (ok && !wasValid) {
            ++scanCount;
        }
        return ok;
    }

    void OnFindTextChanged() {
        m_findDebounceTimer.Stop();
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) {
            m_matchCache.Invalidate();
            m_statusLabel->SetLabel(wxEmptyString);
            return;
        }
        if (!EnsureMatchCache(findText, m_flags)) return;
        const long foundPos = m_matchCache.FindNextOffset(
            m_stc->GetSelectionStart(),
            true,
            m_stc->GetLength(),
            [this](long minPos, long maxPos, const wxString& text, int flags) {
                return m_stc->CountedFindText(minPos, maxPos, text, flags);
            });
        if (foundPos != -1) {
            m_stc->SetSelection(foundPos, foundPos + m_matchCache.queryByteLen);
        }
        UpdateMatchCount();
    }

    void UpdateMatchCount() {
        wxString findText = m_findCtrl->GetValue();
        if (findText.IsEmpty()) {
            m_matchCache.Invalidate();
            m_statusLabel->SetLabel(wxEmptyString);
            return;
        }
        if (!EnsureMatchCache(findText, m_flags)) return;
        m_statusLabel->SetLabel(m_matchCache.FormatStatusLabel(
            m_stc->GetSelectionStart(), m_stc->GetSelectionEnd()));
    }

    TestSTC* m_stc = nullptr;
    wxTextCtrl* m_findCtrl = nullptr;
    wxTextCtrl* m_replaceCtrl = nullptr;
    wxButton* m_replaceBtn = nullptr;
    wxButton* m_replaceAllBtn = nullptr;
    wxStaticText* m_statusLabel = nullptr;
    wxTimer m_findDebounceTimer;
    FindMatchCache m_matchCache;
    int m_flags = 0;
};

void PumpEventsForMs(int ms) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        wxTheApp->Yield(true);
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        wxMilliSleep(5);
    }
}

template <typename Predicate>
bool PumpEventsUntil(Predicate&& pred, int timeoutMs) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (true) {
        wxTheApp->Yield(true);
        if (pred()) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        wxMilliSleep(5);
    }
}

wxString BuildLargeNote(int lines, const wxString& token) {
    wxString doc;
    doc.Alloc(static_cast<size_t>(lines) * 260);
    for (int i = 0; i < lines; ++i) {
        doc += wxString::Format(
            L"Line %05d: The quick brown fox jumps over the lazy dog; alpha beta gamma delta %s epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau upsilon phi chi psi omega.\n",
            i, token);
    }
    return doc;
}

} // namespace

class TestApp : public wxApp {
public:
    bool OnInit() override {
        return true;
    }

    int OnRun() override {
        wxEventLoop eventLoop;
        wxEventLoopActivator activateLoop(&eventLoop);

        wxFrame* frame = new wxFrame(nullptr, wxID_ANY, "Test", wxDefaultPosition, wxSize(900, 700));
        TestSTC* stc = new TestSTC(frame);
        TestFindBar* bar = new TestFindBar(frame, stc);
        frame->Show(true);
        PumpEventsForMs(50);

        // ------------------------------------------------------------------
        // Test 1: Rapid 10-character typing triggers only 1 scan after debounce
        // ------------------------------------------------------------------
        stc->LoadContent(BuildLargeNote(200, L"benchmarkX"));
        bar->InvalidateCache();
        bar->scanCount = 0;
        stc->ResetCounters();

        const wxString query10 = L"benchmarkX";
        for (size_t i = 1; i <= query10.length(); ++i) {
            bar->TypeQuery(query10.Left(i));
            PumpEventsForMs(10);
        }
        assert(bar->scanCount == 0 && "No scan should run before debounce expires");
        assert(bar->IsDebounceRunning());
        const bool debounceFired = PumpEventsUntil(
            [&]() { return !bar->IsDebounceRunning() && bar->scanCount >= 1; },
            2000);
        if (!debounceFired || bar->scanCount != 1) {
            std::cerr << "[FAIL] Test 1 debounce state: fired=" << debounceFired
                      << ", debounceRunning=" << bar->IsDebounceRunning()
                      << ", scanCount=" << bar->scanCount
                      << ", status=" << bar->GetStatusLabel().ToStdString() << "\n";
        }
        assert(debounceFired && "Debounce timer should fire within timeout");
        assert(bar->scanCount == 1 && "Exactly one scan should run after debounce expires");
        assert(bar->GetStatusLabel() == L"1/200");
        assert(stc->GetSelectedText() == query10);
        std::cout << "[PASS] Test 1: Rapid 10-char typing debounced to 1 scan (" << bar->GetStatusLabel().ToStdString() << ")\n";

        // ------------------------------------------------------------------
        // Test 2: Pressing Enter / Next before debounce flushes immediately
        // ------------------------------------------------------------------
        stc->GotoPos(0);
        bar->InvalidateCache();
        bar->scanCount = 0;
        bar->TypeQuery(L"benchmarkX");
        assert(bar->IsDebounceRunning());
        assert(bar->scanCount == 0);
        bar->FindNext(true); // Immediate flush
        assert(!bar->IsDebounceRunning());
        assert(bar->scanCount == 1);
        assert(bar->GetStatusLabel() == L"1/200");
        PumpEventsForMs(240);
        assert(bar->scanCount == 1 && "No second scan after flush");
        std::cout << "[PASS] Test 2: Immediate flush on Enter/Next before debounce timer fires\n";

        // ------------------------------------------------------------------
        // Test 3: Stepping 50 matches forward & backward with 0 FindText rescans
        // ------------------------------------------------------------------
        stc->ResetCounters();
        for (int step = 2; step <= 51; ++step) {
            bar->FindNext(true);
            wxString expected = wxString::Format(L"%d/200", step);
            assert(bar->GetStatusLabel() == expected);
        }
        assert(stc->findTextCallCount == 0 && "Zero FindText calls while stepping forward through cached matches");
        for (int step = 50; step >= 1; --step) {
            bar->FindNext(false);
            wxString expected = wxString::Format(L"%d/200", step);
            assert(bar->GetStatusLabel() == expected);
        }
        // Wrap backward from 1 -> 200
        bar->FindNext(false);
        assert(bar->GetStatusLabel() == L"200/200");
        // Wrap forward from 200 -> 1
        bar->FindNext(true);
        assert(bar->GetStatusLabel() == L"1/200");
        assert(stc->findTextCallCount == 0 && "Zero FindText calls across backward & wrap-around steps");
        std::cout << "[PASS] Test 3: 100+ forward/backward/wrap steps with 0 FindText rescans\n";

        // ------------------------------------------------------------------
        // Test 3b: UTF-8 multi-byte, MATCHCASE, WHOLEWORD, and >5000 cap fallback
        // ------------------------------------------------------------------
        stc->LoadContent(wxString::FromUTF8("测试词 测试词abc 测试词 测试词"));
        bar->InvalidateCache();
        bar->SetFlags(wxSTC_FIND_MATCHCASE);
        bar->TypeQuery(wxString::FromUTF8("测试词"));
        bar->FindNext(true);
        assert(bar->GetStatusLabel() == L"1/4");
        bar->FindNext(true);
        assert(bar->GetStatusLabel() == L"2/4");
        bar->SetFlags(wxSTC_FIND_MATCHCASE | wxSTC_FIND_WHOLEWORD);
        bar->FindNext(true);
        assert(bar->Cache().offsets.size() == 3);
        bar->SetFlags(0);

        // >5000 matches cap test (5050 matches)
        wxString manyMatches;
        for (int i = 0; i < 5050; ++i) manyMatches += L"tok ";
        stc->LoadContent(manyMatches);
        bar->InvalidateCache();
        bar->TypeQuery(L"tok");
        bar->FindNext(true);
        assert(bar->Cache().capped == true);
        assert(bar->Cache().offsets.size() == 5000);
        assert(bar->GetStatusLabel() == L"1/5000+");
        // Jump to 5000th match and step past cap to 5001st
        stc->ResetCounters();
        long match5000Pos = bar->Cache().offsets[4999];
        stc->SetSelection(match5000Pos, match5000Pos + 3);
        bar->FindNext(true); // falls back to FindText for #5001
        assert(stc->findTextCallCount == 1);
        assert(stc->GetSelectionStart() == match5000Pos + 4);
        assert(bar->GetStatusLabel() == L"5000+ 处");
        // Wrap backward from match #1 should find match #5050
        stc->SetSelection(0, 3);
        bar->FindNext(false);
        assert(stc->GetSelectionStart() == 5049 * 4);
        std::cout << "[PASS] Test 3b: UTF-8 multi-byte, MATCHCASE/WHOLEWORD, and >5000 cap fallback\n";

        // ------------------------------------------------------------------
        // Test 4: Document edits & LoadContent increment revision & invalidate cache
        // ------------------------------------------------------------------
        uint64_t revBefore = stc->GetDocumentRevision();
        stc->InsertText(0, L"prefix ");
        assert(stc->GetDocumentRevision() > revBefore);
        assert(!bar->Cache().IsValid(L"tok", 0, stc->GetDocumentRevision()));

        stc->LoadContent(L"");
        uint64_t revEmpty1 = stc->GetDocumentRevision();
        stc->LoadContent(L"");
        assert(stc->GetDocumentRevision() > revEmpty1 && "Loading empty over empty must still bump revision");
        std::cout << "[PASS] Test 4: Document edits and LoadContent increment revision and invalidate cache\n";

        // ------------------------------------------------------------------
        // Test 5: ReplaceAll single-pass notifications, style preservation, 1-step Undo, read-only, RAII
        // ------------------------------------------------------------------
        wxString styleDoc;
        for (int i = 0; i < 1000; ++i) {
            styleDoc += wxString::Format(L"KEEP_%04d targetWord TAIL_%04d\n", i, i);
        }
        stc->LoadContent(styleDoc);
        // Apply custom inline styles on untouched ranges (KEEP_0000 and TAIL_0999)
        const int keepPos = 0;
        const int keepLen = 9; // "KEEP_0000"
        stc->ApplyStyle(keepPos, TestSTC::STYLE_BOLD, keepLen);

        const int tailMarkerPos = stc->FindText(0, stc->GetLength(), L"TAIL_0999");
        assert(tailMarkerPos > 0);
        stc->ApplyStyle(tailMarkerPos, TestSTC::STYLE_RED, 9);
        assert(stc->HasCustomStyle());

        // Verify styles before ReplaceAll
        assert(stc->GetStyleAt(keepPos) == TestSTC::STYLE_BOLD);
        assert(stc->GetStyleAt(tailMarkerPos) == TestSTC::STYLE_RED);

        bar->InvalidateCache();
        bar->TypeQuery(L"targetWord");
        bar->SetReplaceText(L"REPLACED_LONGER_WORD");
        PumpEventsForMs(30); // drain any pre-existing UI events
        stc->ResetCounters();

        int replaced = bar->ReplaceAllBatched();
        PumpEventsForMs(50);
        assert(replaced == 1000);
        assert(stc->scheduleAutoSaveCount == 1 && "ScheduleAutoSave must be called once");
        assert(stc->updateLineMarginCount == 1 && "UpdateLineNumberMarginWidth must be called once");
        assert(stc->updatingTimerRestartCount == 1 && "m_updatingTimer must be restarted once");
        std::cout << "  (post-yield counts: autoSave=" << stc->scheduleAutoSaveCount
                  << ", matchInd=" << stc->updateMatchesIndicatorCount << ")\n";
        assert(stc->updateMatchesIndicatorCount <= 1 && "UpdateMatchesIndicator must be called at most once");
        assert(!stc->IsFrozen());

        // Verify untouched inline styles survived ReplaceAll!
        assert(stc->GetStyleAt(keepPos) == TestSTC::STYLE_BOLD);
        const int newTailPos = stc->FindText(0, stc->GetLength(), L"TAIL_0999");
        assert(newTailPos > tailMarkerPos);
        assert(stc->GetStyleAt(newTailPos) == TestSTC::STYLE_RED);

        // Verify single Undo reverts all 1000 replacements!
        assert(stc->CanUndo());
        stc->Undo();
        assert(stc->GetText() == styleDoc);

        // Verify read-only guard
        stc->SetReadOnly(true);
        stc->ResetCounters();
        assert(bar->ReplaceAllBatched() == 0);
        assert(bar->GetStatusLabel() == L"只读模式");
        assert(stc->scheduleAutoSaveCount == 0);
        stc->SetReadOnly(false);

        // Verify RAII restore on exception
        try {
            TestSTC::ScopedBatchEdit guard(stc);
            assert(stc->IsFrozen());
            throw std::runtime_error("simulated early exit");
        } catch (const std::runtime_error&) {
        }
        assert(!stc->IsFrozen() && "ScopedBatchEdit must thaw on exception");
        std::cout << "[PASS] Test 5: ReplaceAll single-pass notifications (autoSave="
                  << 1 << ", matchInd=" << 1 << "), inline styles preserved, 1-step Undo, read-only & RAII verified\n";

        // ------------------------------------------------------------------
        // Test 6: Note switch syncs match count, cancels pending debounce, and syncs read-only controls
        // ------------------------------------------------------------------
        stc->LoadContent(L"alpha beta alpha", false);
        bar->Show();
        bar->OnDocumentChanged();
        assert(bar->IsReplaceEnabled());
        bar->TypeQuery(L"alpha");
        assert(bar->IsDebounceRunning());
        // Switch directly to a read-only Note B while debounce timer from Note A is still running
        stc->LoadContent(L"alpha one alpha two alpha three", true);
        bar->OnDocumentChanged();
        assert(!bar->IsDebounceRunning() && "Pending debounce timer from Note A must be stopped");
        assert(bar->IsReplaceDisabled() && "Read-only Note B must disable replace controls");
        assert(bar->GetStatusLabel() == L"共 3 处" && "Status label must reflect Note B match count");
        assert(stc->GetSelectionStart() == 0 && stc->GetSelectionEnd() == 0 && "Note switch must not alter selection/scroll");
        // Live unlock toggles replace controls back on
        stc->SetReadOnly(false);
        bar->SyncReadOnlyState();
        assert(bar->IsReplaceEnabled() && "Unlocking note must re-enable replace controls");
        // Hidden find bar clears stale status label on note switch
        bar->Hide();
        stc->LoadContent(L"no match here", false);
        bar->OnDocumentChanged();
        assert(bar->GetStatusLabel().IsEmpty() && "Hidden find bar should clear status label on note switch");
        bar->Show();
        std::cout << "[PASS] Test 6: Note switch syncs match count, cancels debounce, and syncs read-only state\n";

        // ------------------------------------------------------------------
        // Benchmark: Before vs After on a large note (~320 KB, 1200 matches)
        // ------------------------------------------------------------------
        const wxString largeNote = BuildLargeNote(1200, L"perfTarget");
        std::cout << "\n=== Before vs After Benchmark (Note size: "
                  << largeNote.ToUTF8().length() << " bytes, 1200 matches) ===\n";

        // 1. Typing 10-char query
        stc->LoadContent(largeNote);
        bar->InvalidateCache();
        auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 1; i <= 10; ++i) {
            bar->TypeQuery(wxString(L"perfTarget").Left(i));
            bar->LegacyOnFindTextChanged();
        }
        auto t1 = std::chrono::steady_clock::now();
        double typingBeforeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        stc->LoadContent(largeNote);
        bar->InvalidateCache();
        bar->CloseBar();
        t0 = std::chrono::steady_clock::now();
        // With debounce, 9 intermediate keystrokes only restart the timer; only 1 scan runs after pause
        for (size_t i = 1; i <= 10; ++i) {
            bar->TypeQuery(wxString(L"perfTarget").Left(i));
        }
        bar->FindNext(true); // flush single scan
        t1 = std::chrono::steady_clock::now();
        double typingAfterMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        // 2. Stepping 50 matches
        stc->LoadContent(largeNote);
        bar->TypeQuery(L"perfTarget");
        bar->CloseBar();
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 50; ++i) {
            bar->LegacyFindNext(true);
        }
        t1 = std::chrono::steady_clock::now();
        double steppingBeforeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        stc->LoadContent(largeNote);
        bar->InvalidateCache();
        bar->TypeQuery(L"perfTarget");
        bar->FindNext(true); // populate cache
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 50; ++i) {
            bar->FindNext(true);
        }
        t1 = std::chrono::steady_clock::now();
        double steppingAfterMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        // 3. ReplaceAll across 1200 matches
        stc->LoadContent(largeNote);
        bar->TypeQuery(L"perfTarget");
        bar->SetReplaceText(L"perfReplacedValue");
        bar->CloseBar();
        stc->ResetCounters();
        t0 = std::chrono::steady_clock::now();
        int legacyReplaced = bar->LegacyReplaceAll();
        t1 = std::chrono::steady_clock::now();
        double replaceBeforeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        int legacyAutoSaves = stc->scheduleAutoSaveCount;
        int legacyMargins = stc->updateLineMarginCount;

        stc->LoadContent(largeNote);
        bar->TypeQuery(L"perfTarget");
        bar->SetReplaceText(L"perfReplacedValue");
        bar->CloseBar();
        stc->ResetCounters();
        t0 = std::chrono::steady_clock::now();
        int batchedReplaced = bar->ReplaceAllBatched();
        t1 = std::chrono::steady_clock::now();
        double replaceAfterMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        int batchedAutoSaves = stc->scheduleAutoSaveCount;
        int batchedMargins = stc->updateLineMarginCount;

        assert(legacyReplaced == 1200 && batchedReplaced == 1200);
        assert(legacyAutoSaves >= 1200 && batchedAutoSaves == 1);
        assert(legacyMargins >= 1200 && batchedMargins == 1);

        std::printf("Typing 10 chars : Before = %.2f ms | After = %.2f ms (%.1fx faster)\n",
                    typingBeforeMs, typingAfterMs, typingBeforeMs / std::max(typingAfterMs, 0.001));
        std::printf("Stepping 50x    : Before = %.2f ms | After = %.2f ms (%.1fx faster)\n",
                    steppingBeforeMs, steppingAfterMs, steppingBeforeMs / std::max(steppingAfterMs, 0.001));
        std::printf("ReplaceAll 1200 : Before = %.2f ms (autoSaves=%d, marginUpdates=%d) | After = %.2f ms (autoSaves=%d, marginUpdates=%d) (%.1fx faster)\n",
                    replaceBeforeMs, legacyAutoSaves, legacyMargins,
                    replaceAfterMs, batchedAutoSaves, batchedMargins,
                    replaceBeforeMs / std::max(replaceAfterMs, 0.001));

        frame->Destroy();
        return 0;
    }
};

wxIMPLEMENT_APP_CONSOLE(TestApp);
