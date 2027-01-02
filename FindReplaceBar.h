#pragma once

#include "FindMatchCache.h"

#include <wx/event.h>
#include <wx/panel.h>
#include <wx/string.h>
#include <wx/timer.h>

class MySTC;
class wxButton;
class wxCheckBox;
class wxStaticText;
class wxTextCtrl;

class FindReplaceBar : public wxPanel {
public:
    FindReplaceBar(wxWindow* parent, MySTC* stc);
    ~FindReplaceBar() override;

    void InvalidateCache();
    void SyncReadOnlyState();
    void OnDocumentChanged();
    void Open(const wxString& initialText);
    void OpenAndJumpToFirstMatch(const wxString& initialText);
    void CloseBar();
    void ApplyTheme(bool isDark);
    void FindNext(bool forward);

private:
    int GetSearchFlags() const;
    void OnCharHook(wxKeyEvent& event);
    void ScheduleFind();
    bool EnsureMatchCache(const wxString& findText, int flags);
    void OnFindTextChanged();
    void UpdateMatchCount();
    void ReplaceCurrent();
    void ReplaceAll();

    static constexpr int kFindDebounceMs = 180;
    MySTC* m_stc = nullptr;
    wxTimer m_findDebounceTimer;
    FindMatchCache m_matchCache;
    wxStaticText* m_findLabel = nullptr;
    wxStaticText* m_replaceLabel = nullptr;
    wxStaticText* m_statusLabel = nullptr;
    wxTextCtrl* m_findCtrl = nullptr;
    wxTextCtrl* m_replaceCtrl = nullptr;
    wxButton* m_prevBtn = nullptr;
    wxButton* m_nextBtn = nullptr;
    wxButton* m_replaceBtn = nullptr;
    wxButton* m_replaceAllBtn = nullptr;
    wxButton* m_closeBtn = nullptr;
    wxCheckBox* m_caseCheck = nullptr;
    wxCheckBox* m_wholeCheck = nullptr;
};
