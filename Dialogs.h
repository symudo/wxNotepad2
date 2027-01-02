#pragma once
#include <wx/dialog.h>
#include <wx/arrstr.h>
#include <wx/textctrl.h>
#include <wx/wrapsizer.h> // 用于标签的流式布局
#include <wx/scrolwin.h>   // 用于容纳过多标签时提供滚动条
#include <unordered_map>
#include <vector>
#include <unordered_set>
#include <wx/hyperlink.h>
#include <wx/listbox.h>
#include <wx/splitter.h>
#include <wx/statline.h>
#include <wx/radiobut.h>
#include <wx/checkbox.h>
#include "App.h"
#include "MyTreeCtrl.h"
#include "Win32ThemeHelper.h"
#include "NoteRevisionManager.h"
#include "SVG_ICON.h"
#include "QuickSwitchMatcher.h"
#include "ExportSerializer.h"

class MainFrame;
class QuickSwitchListBox;

class TagDialog : public wxDialog {
public:
    TagDialog(MainFrame* parent, const std::unordered_set<int>& existingTagIds, const std::unordered_map<int, wxString>& allTagsList);
    virtual ~TagDialog() override { if (m_deletedTagIds != nullptr) delete m_deletedTagIds; }
    // 返回结果：获取用户标记为删除的标签ID列表与新标签输入文本
    const std::vector<int>* GetDeletedTagIds() const { return m_deletedTagIds; }
    wxString GetNewTagsString() const { return m_newTagsTextCtrl ? m_newTagsTextCtrl->GetValue() : wxString(); }

private:
    // UI 控件
    wxScrolledWindow* m_tagPanel = nullptr;          // 当前标签 Token 的滚动容器
    wxWrapSizer* m_tagSizer = nullptr;               // 当前标签 Token 的布局管理器
    wxScrolledWindow* m_availableTagPanel = nullptr; // 已有标签库滚动容器
    wxWrapSizer* m_availableTagSizer = nullptr;      // 已有标签库布局管理器
    wxTextCtrl* m_newTagsTextCtrl = nullptr;         // 用户输入新标签的文本框
    MainFrame* m_parent;
    // 输入数据：只读引用
    const std::unordered_map<int, wxString>& m_allTagsList;

    // 状态和输出数据
    std::vector<int>* m_deletedTagIds = new std::vector<int>();                   // 最终要返回的被删除标签ID
    std::unordered_set<int> m_initialTagIds;                   // 初始标签ID（用于清理和判断）
    std::unordered_map<wxWindowID, int> m_tokenTagIdMap; // 映射 Token 中删除按钮的ID到标签ID

    // 内部方法
    void CreateControls();
    void PopulateExistingTags();
    void PopulateAvailableTags();
    void AddTagToken(int tagId, const wxString& tagName);
    void OnTagTokenDelete(wxCommandEvent& event);
    void OnQuickAddTag(wxCommandEvent& event);
    void OnOK(wxCommandEvent& event);
    void OnCancel(wxCommandEvent& event);
};

class GlobalSearchDialog : public wxDialog {
public:
    GlobalSearchDialog(wxWindow* parent, const wxString& initialText = wxEmptyString)
        : wxDialog(parent, wxID_ANY, L"全局查找", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
        const bool isDark = GetMyAppInstance()->GetDarkMode();
        wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);
        mainSizer->Add(new wxStaticText(this, wxID_ANY, L"查找所有笔记（同时搜索标题与正文）："), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        m_searchCtrl = new wxTextCtrl(this, wxID_ANY, initialText, wxDefaultPosition, wxSize(FromDIP(400), -1), wxTE_PROCESS_ENTER);
        mainSizer->Add(m_searchCtrl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        wxStaticText* hintLabel = new wxStaticText(
            this,
            wxID_ANY,
            L"筛选语法：tag:标签  -tag:排除  folder:文件夹  title:标题\n"
            L"created:YYYY-MM-DD  updated:>=YYYY-MM-DD  -排除词  \"短语\""
        );
        wxFont hintFont = hintLabel->GetFont();
        if (hintFont.IsOk() && hintFont.GetPointSize() > 8) {
            hintFont.SetPointSize(hintFont.GetPointSize() - 1);
            hintLabel->SetFont(hintFont);
        }
        mainSizer->Add(hintLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));

        wxBoxSizer* btnSizer = new wxBoxSizer(wxHORIZONTAL);
        btnSizer->AddStretchSpacer();
        wxButton* okBtn = new wxButton(this, wxID_OK, L"查找");
        okBtn->SetDefault();
        wxButton* cancelBtn = new wxButton(this, wxID_CANCEL, L"取消");
        btnSizer->Add(okBtn, 0, wxRIGHT, FromDIP(8));
        btnSizer->Add(cancelBtn, 0);
        mainSizer->Add(btnSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

        SetSizerAndFit(mainSizer);
        ApplyDialogTheme(this, isDark);
        hintLabel->SetForegroundColour(isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);
        CenterOnParent();

        m_searchCtrl->SetFocus();
        if (!initialText.IsEmpty()) {
            m_searchCtrl->SelectAll();
        }
        m_searchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { EndModal(wxID_OK); });
    }

    wxString GetSearchText() const {
        return m_searchCtrl ? m_searchCtrl->GetValue().Trim(true).Trim(false) : wxString();
    }

private:
    wxTextCtrl* m_searchCtrl = nullptr;
};

class QuickSwitchDialog : public wxDialog {
public:
    QuickSwitchDialog(wxWindow* parent, std::vector<QuickSwitchEntry> entries);

    int GetSelectedPathId() const { return m_selectedPathId; }

private:
    std::vector<QuickSwitchEntry> m_entries;
    QuickSwitchMatcher::PreparedIndex m_preparedIndex;
    std::vector<size_t> m_filteredIndices;
    wxTextCtrl* m_searchCtrl = nullptr;
    QuickSwitchListBox* m_listBox = nullptr;
    wxStaticText* m_statusLabel = nullptr;
    int m_selectedPathId = -1;

    void ApplyFilter(const wxString& query);
    void MoveSelection(int delta);
    void ConfirmSelection();
    void OnSearchText(wxCommandEvent& event);
    void OnCharHook(wxKeyEvent& event);
    void OnListDoubleClick(wxCommandEvent& event);
};

class NoteLinkDisambiguationDialog : public wxDialog {
public:
    NoteLinkDisambiguationDialog(wxWindow* parent, const wxString& targetTitle, std::vector<QuickSwitchEntry> candidates);

    int GetSelectedPathId() const { return m_selectedPathId; }

private:
    std::vector<QuickSwitchEntry> m_entries;
    std::vector<size_t> m_indices;
    QuickSwitchListBox* m_listBox = nullptr;
    int m_selectedPathId = -1;

    void ConfirmSelection();
    void OnCharHook(wxKeyEvent& event);
};

class NoteHistoryDialog : public wxDialog {
public:
    NoteHistoryDialog(
        wxWindow* parent,
        sqlite3* db,
        int noteId,
        const wxString& noteTitle,
        bool isReadOnly);

    int64_t GetSelectedRevisionId() const { return m_selectedRevisionId; }

private:
    sqlite3* m_db = nullptr;
    int m_noteId = -1;
    bool m_isReadOnly = false;
    int64_t m_selectedRevisionId = -1;
    std::vector<NoteRevision::NoteRevisionSummary> m_revisions;

    wxListBox* m_revisionList = nullptr;
    wxTextCtrl* m_previewCtrl = nullptr;
    wxStaticText* m_headerLabel = nullptr;
    wxStaticText* m_statusLabel = nullptr;
    wxButton* m_copyBtn = nullptr;
    wxButton* m_restoreBtn = nullptr;

    void LoadSelectedRevisionPreview();
    void OnRevisionSelected(wxCommandEvent& event);
    void OnCopyClicked(wxCommandEvent& event);
    void OnRestoreClicked(wxCommandEvent& event);
    void OnCharHook(wxKeyEvent& event);
};

class AboutDialog : public wxDialog {
public:
    AboutDialog(wxWindow* parent) : wxDialog(parent, wxID_ANY, L"关于", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
        wxIconBundle appIcons = LoadAppIconBundle();
        wxIcon appIcon = appIcons.GetIcon(wxSize(FromDIP(48), FromDIP(48)));
        wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);
        wxBoxSizer* IconSizer = new wxBoxSizer(wxHORIZONTAL);

        wxStaticBitmap* appIconBitmap = new wxStaticBitmap(this, wxID_ANY, appIcon);
        IconSizer->Add(appIconBitmap, 0, wxALL, FromDIP(7));

        wxString versionText = wxString::Format(
            L"wxNotepad2 v%d.%d.%d\n"
            L"Copyright © 2025-2026 六月的雨\n"
            , MAJOR_VERSION, MINOR_VERSION, RELEASE_NUMBER);

        IconSizer->Add(new wxStaticText(this, wxID_ANY, versionText), 0, wxALL, 0);

        wxBoxSizer* topSizer = new wxBoxSizer(wxVERTICAL);
        topSizer->Add(IconSizer, 0, wxALL, 0);

        topSizer->Add(new wxStaticText(this, wxID_ANY, L"项目主页："), 0, wxALL, 0);
        wxHyperlinkCtrl* link = new wxHyperlinkCtrl(this, wxID_ANY,
            L"https://github.com/symudo/wxNotepad2",
            L"https://github.com/symudo/wxNotepad2");
        topSizer->Add(link, 0, wxALL, 0);

        wxString dataInfo = L"\n本产品根据GNU GPLv3许可提供给您。";
        topSizer->Add(new wxStaticText(this, wxID_ANY, dataInfo), 0, wxALL, 0);

        mainSizer->Add(topSizer, 0, wxALL, FromDIP(25));

        wxButton* okButton = new wxButton(this, wxID_OK, L"确定");
        mainSizer->Add(okButton, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, FromDIP(15));

        SetSizerAndFit(mainSizer);
        ApplyDialogTheme(this, GetMyAppInstance()->GetDarkMode());
        CenterOnParent();
    }
};

class ExportDialog : public wxDialog {
public:
    ExportDialog(
        wxWindow* parent,
        const wxString& itemName,
        const wxString& initialDir = wxEmptyString,
        ExportFormat initialFormat = ExportFormat::Html,
        bool initialIncludeMetadata = false
    );

    ExportOptions GetExportOptions() const;
    wxString GetTargetDirectory() const;

private:
    wxRadioButton* m_htmlRadio = nullptr;
    wxRadioButton* m_markdownRadio = nullptr;
    wxRadioButton* m_plainTextRadio = nullptr;
    wxCheckBox* m_includeMetadataCheck = nullptr;
    wxTextCtrl* m_dirTextCtrl = nullptr;

    void OnBrowseDirectory(wxCommandEvent& event);
    void OnOK(wxCommandEvent& event);
};