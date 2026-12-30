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
#include <wx/statline.h>
#include "Helper.h"
#include "SVG_ICON.h"
#include "ExportImport.h"
#include <wx/radiobox.h>
#include <wx/filedlg.h>
#include <wx/dirdlg.h>
#include <wx/msgdlg.h>

class MainFrame;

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
        wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);
        mainSizer->Add(new wxStaticText(this, wxID_ANY, L"查找所有笔记（同时搜索标题与正文）："), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        m_searchCtrl = new wxTextCtrl(this, wxID_ANY, initialText, wxDefaultPosition, wxSize(FromDIP(360), -1), wxTE_PROCESS_ENTER);
        mainSizer->Add(m_searchCtrl, 0, wxEXPAND | wxALL, FromDIP(12));

        wxBoxSizer* btnSizer = new wxBoxSizer(wxHORIZONTAL);
        btnSizer->AddStretchSpacer();
        wxButton* okBtn = new wxButton(this, wxID_OK, L"查找");
        okBtn->SetDefault();
        wxButton* cancelBtn = new wxButton(this, wxID_CANCEL, L"取消");
        btnSizer->Add(okBtn, 0, wxRIGHT, FromDIP(8));
        btnSizer->Add(cancelBtn, 0);
        mainSizer->Add(btnSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

        SetSizerAndFit(mainSizer);
        ApplyDialogTheme(this, GetMyAppInstance()->GetDarkMode());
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
    ExportDialog(wxWindow* parent, const wxString& itemName, bool isFolder)
        : wxDialog(parent, wxID_ANY, L"导出笔记", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE),
          m_itemName(itemName),
          m_isFolder(isFolder) {
        wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

        wxString targetDesc = wxString::Format(L"导出对象：%s（%s）", itemName, isFolder ? L"文件夹" : L"笔记");
        mainSizer->Add(new wxStaticText(this, wxID_ANY, targetDesc), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        wxArrayString formatChoices;
        formatChoices.Add(L"纯文本 (.txt) — 仅保留纯文本内容");
        formatChoices.Add(L"Markdown (.md) — 保留样式与 YAML 元数据");
        formatChoices.Add(L"独立 HTML (.html) — 保留样式、元数据与目录索引");
        formatChoices.Add(L"无损归档 (.wxnp.json) — 完整保留树结构、样式、标签、图标与时间戳");

        m_formatRadio = new wxRadioBox(
            this,
            wxID_ANY,
            L"导出格式",
            wxDefaultPosition,
            wxDefaultSize,
            formatChoices,
            1,
            wxRA_SPECIFY_COLS
        );
        m_formatRadio->SetSelection(0);
        mainSizer->Add(m_formatRadio, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        m_pathLabel = new wxStaticText(this, wxID_ANY, L"导出目标目录：");
        mainSizer->Add(m_pathLabel, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        wxBoxSizer* pathSizer = new wxBoxSizer(wxHORIZONTAL);
        m_pathCtrl = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(360), -1));
        wxButton* browseBtn = new wxButton(this, wxID_ANY, L"浏览...");
        pathSizer->Add(m_pathCtrl, 1, wxEXPAND | wxRIGHT, FromDIP(8));
        pathSizer->Add(browseBtn, 0);
        mainSizer->Add(pathSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        wxBoxSizer* btnSizer = new wxBoxSizer(wxHORIZONTAL);
        btnSizer->AddStretchSpacer();
        wxButton* okBtn = new wxButton(this, wxID_OK, L"导出");
        okBtn->SetDefault();
        wxButton* cancelBtn = new wxButton(this, wxID_CANCEL, L"取消");
        btnSizer->Add(okBtn, 0, wxRIGHT, FromDIP(8));
        btnSizer->Add(cancelBtn, 0);
        mainSizer->Add(btnSizer, 0, wxEXPAND | wxALL, FromDIP(12));

        SetSizerAndFit(mainSizer);
        ApplyDialogTheme(this, GetMyAppInstance()->GetDarkMode());
        CenterOnParent();

        m_formatRadio->Bind(wxEVT_RADIOBOX, [this](wxCommandEvent&) {
            UpdatePathModeUI();
        });

        browseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            OnBrowse();
        });

        okBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxString path = GetOutputPath();
            if (path.IsEmpty()) {
                wxMessageBox(L"请先选择导出位置。", L"提示", wxOK | wxICON_WARNING, this);
                return;
            }
            if (GetFormat() == wxnp::ExportFormat::JsonArchive) {
                if (!path.Lower().EndsWith(L".wxnp.json")) {
                    if (wxFileName::DirExists(path)) {
                        wxString safe = SanitizeAndGetUniqueName(path, m_itemName, false, L"wxnp.json");
                        wxFileName fn(path, safe + L".wxnp.json");
                        m_pathCtrl->SetValue(fn.GetFullPath());
                    } else {
                        m_pathCtrl->SetValue(path + L".wxnp.json");
                    }
                }
            }
            EndModal(wxID_OK);
        });
    }

    wxnp::ExportFormat GetFormat() const {
        int sel = m_formatRadio ? m_formatRadio->GetSelection() : 0;
        switch (sel) {
        case 1: return wxnp::ExportFormat::Markdown;
        case 2: return wxnp::ExportFormat::Html;
        case 3: return wxnp::ExportFormat::JsonArchive;
        default: return wxnp::ExportFormat::PlainText;
        }
    }

    wxString GetOutputPath() const {
        return m_pathCtrl ? m_pathCtrl->GetValue().Trim(true).Trim(false) : wxString();
    }

private:
    void UpdatePathModeUI() {
        bool isArchive = (GetFormat() == wxnp::ExportFormat::JsonArchive);
        if (m_pathLabel) {
            m_pathLabel->SetLabel(isArchive ? L"导出归档文件 (.wxnp.json)：" : L"导出目标目录：");
        }
        wxString cur = GetOutputPath();
        if (isArchive && !cur.IsEmpty() && wxFileName::DirExists(cur)) {
            wxString safe = SanitizeAndGetUniqueName(cur, m_itemName, false, L"wxnp.json");
            wxFileName fn(cur, safe + L".wxnp.json");
            m_pathCtrl->SetValue(fn.GetFullPath());
        } else if (!isArchive && cur.Lower().EndsWith(L".wxnp.json")) {
            wxFileName fn(cur);
            m_pathCtrl->SetValue(fn.GetPath());
        }
    }

    void OnBrowse() {
        wxString current = GetOutputPath();
        if (GetFormat() == wxnp::ExportFormat::JsonArchive) {
            wxString defaultDir = wxEmptyString;
            wxString defaultFile = m_itemName;
            if (!current.IsEmpty()) {
                wxFileName curFn(current);
                if (wxFileName::DirExists(current)) {
                    defaultDir = current;
                } else {
                    defaultDir = curFn.GetPath();
                    if (!curFn.GetFullName().IsEmpty()) {
                        defaultFile = curFn.GetFullName();
                    }
                }
            }
            if (!defaultFile.Lower().EndsWith(L".wxnp.json")) {
                wxString safeName = SanitizeAndGetUniqueName(defaultDir.IsEmpty() ? wxGetCwd() : defaultDir, defaultFile, false, L"wxnp.json");
                defaultFile = safeName + L".wxnp.json";
            }
            wxFileDialog saveDlg(
                this,
                L"保存无损归档文件",
                defaultDir,
                defaultFile,
                L"wxNotepad2 无损归档 (*.wxnp.json)|*.wxnp.json",
                wxFD_SAVE | wxFD_OVERWRITE_PROMPT
            );
            if (saveDlg.ShowModal() == wxID_OK) {
                m_pathCtrl->SetValue(saveDlg.GetPath());
            }
        } else {
            wxString defaultDir = (!current.IsEmpty() && wxFileName::DirExists(current)) ? current : wxEmptyString;
            wxDirDialog dirDlg(this, L"选择导出目录", defaultDir);
            if (dirDlg.ShowModal() == wxID_OK) {
                m_pathCtrl->SetValue(dirDlg.GetPath());
            }
        }
    }

    wxString m_itemName;
    bool m_isFolder = false;
    wxRadioBox* m_formatRadio = nullptr;
    wxStaticText* m_pathLabel = nullptr;
    wxTextCtrl* m_pathCtrl = nullptr;
};