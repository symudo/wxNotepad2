#include "pch.h"
#include <algorithm>
#include <wx/control.h>
#include <wx/datetime.h>
#include <wx/dc.h>
#include <wx/msgdlg.h>
#include <wx/vlbox.h>
#include "Dialogs.h"
#include "AppConfigHelper.h"
#include "ThemeColours.h"
#include "Win32ClipboardHelper.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "events.h"


// 使用一个私有的枚举来定义控件 ID，避免与 wxID_ 冲突
enum {
    ID_TAG_PANEL = wxID_HIGHEST + 1,
    ID_TAG_TEXT_CTRL
    // 删除按钮的ID将使用动态生成的 wxID_ANY
};



// ----------------------------------------------------------------------
// 构造函数实现
// ----------------------------------------------------------------------
TagDialog::TagDialog(MainFrame* parent, const std::unordered_set<int>& existingTagIds, const std::unordered_map<int, wxString>& allTagsList) :
    wxDialog(parent, wxID_ANY, L"批量编辑标签", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE),
    m_parent(parent),
    m_allTagsList(allTagsList),
    m_initialTagIds(existingTagIds) { // 保存初始ID
    SetSize(wxSize(FromDIP(600), FromDIP(520)));
    // 1. 创建 UI 控件和布局
    CreateControls();

    // 2. 应用对话框整体深浅色主题（在创建自定义配色 Token 前调用，避免覆盖芯片配色）
    ApplyDialogTheme(this, GetMyAppInstance()->GetDarkMode());

    // 3. 先完成外层布局确立滚动面板宽度，再填充标签并计算 FitInside
    Layout();
    PopulateExistingTags();
    PopulateAvailableTags();
    Layout();
    CenterOnParent();

    Bind(wxEVT_BUTTON, &TagDialog::OnOK, this, wxID_OK);
    Bind(wxEVT_BUTTON, &TagDialog::OnCancel, this, wxID_CANCEL);
}


// ----------------------------------------------------------------------
// 核心方法实现
// ----------------------------------------------------------------------



void TagDialog::CreateControls() {
    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    // ===================================================================
    // 上半部分：当前笔记已有标签展示区域
    // ===================================================================

    mainSizer->Add(new wxStaticText(this, wxID_ANY, L"已有标签 (点击 'X' 移除):"), 0, wxALL, 5);

    m_tagPanel = new wxScrolledWindow(this, ID_TAG_PANEL, wxDefaultPosition, wxSize(-1, FromDIP(110)), wxVSCROLL | wxHSCROLL | wxBORDER_THEME);
    m_tagPanel->SetScrollRate(5, 5);

    // 使用 wxWrapSizer 实现自动换行的标签布局
    m_tagSizer = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    m_tagPanel->SetSizer(m_tagSizer);

    mainSizer->Add(m_tagPanel, 1, wxEXPAND | wxALL, 5);

    // ===================================================================
    // 中间部分：标签库快速复用区域
    // ===================================================================

    mainSizer->Add(new wxStaticText(this, wxID_ANY, L"已有标签库 (点击快速添加到下方输入框):"), 0, wxLEFT | wxRIGHT | wxTOP, 5);

    m_availableTagPanel = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(100)), wxVSCROLL | wxHSCROLL | wxBORDER_THEME);
    m_availableTagPanel->SetScrollRate(5, 5);
    m_availableTagSizer = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    m_availableTagPanel->SetSizer(m_availableTagSizer);

    mainSizer->Add(m_availableTagPanel, 1, wxEXPAND | wxALL, 5);

    // ===================================================================
    // 下半部分：新增标签输入区域
    // ===================================================================

    mainSizer->Add(new wxStaticText(this, wxID_ANY, L"输入新标签 (用空格分隔多个标签):"), 0, wxLEFT | wxRIGHT | wxTOP, 5);

    m_newTagsTextCtrl = new wxTextCtrl(this, ID_TAG_TEXT_CTRL, wxEmptyString, wxDefaultPosition, wxSize(-1, FromDIP(75)), wxTE_MULTILINE);
    mainSizer->Add(m_newTagsTextCtrl, 1, wxEXPAND | wxALL, 5);

    // ===================================================================
    // 底部：确定/取消按钮
    // ===================================================================
    wxStdDialogButtonSizer* buttonSizer = new wxStdDialogButtonSizer();
    buttonSizer->AddButton(new wxButton(this, wxID_OK, L"确定"));
    buttonSizer->AddButton(new wxButton(this, wxID_CANCEL, L"取消"));
    buttonSizer->Realize();

    mainSizer->Add(buttonSizer, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, 10);

    SetSizer(mainSizer);
}

void TagDialog::PopulateExistingTags() {
    // 根据初始标签ID，从所有标签列表中查找名称并创建 Token
    for (int tagId : m_initialTagIds) {
        auto it = m_allTagsList.find(tagId);
        if (it != m_allTagsList.end()) {
            AddTagToken(tagId, it->second);
        }
    }
    m_tagPanel->Layout();
    m_tagPanel->FitInside();
}

void TagDialog::PopulateAvailableTags() {
    if (!m_availableTagPanel || !m_availableTagSizer) return;
    bool isDarkMode = GetMyAppInstance()->GetDarkMode();

    std::vector<std::pair<int, wxString>> candidates;
    for (const auto& [tagId, tagName] : m_allTagsList) {
        if (m_initialTagIds.count(tagId) == 0) {
            candidates.emplace_back(tagId, tagName);
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });

    if (candidates.empty()) {
        wxStaticText* emptyHint = new wxStaticText(m_availableTagPanel, wxID_ANY, L"暂无其他可复用标签");
        emptyHint->SetForegroundColour(isDarkMode ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);
        if (isDarkMode) {
            emptyHint->SetBackgroundColour(ThemeColours::DarkBgBase);
        }
        m_availableTagSizer->Add(emptyHint, 0, wxALL, 6);
    } else {
        for (const auto& entry : candidates) {
            const wxString& tagName = entry.second;
            wxButton* chipBtn = new wxButton(m_availableTagPanel, wxID_ANY, L"+ " + tagName, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
            chipBtn->SetToolTip(L"点击快速添加标签：" + tagName);
            if (isDarkMode) {
                HWND hwndBtn = (HWND)chipBtn->GetHWND();
                if (hwndBtn) ::SetWindowTheme(hwndBtn, L"DarkMode_Explorer", NULL);
                chipBtn->SetBackgroundColour(ThemeColours::DarkBgSecondary);
                chipBtn->SetForegroundColour(ThemeColours::DarkTextPrimary);
            }
            chipBtn->Bind(wxEVT_BUTTON, &TagDialog::OnQuickAddTag, this);
            m_availableTagSizer->Add(chipBtn, 0, wxALL, 3);
        }
    }

    m_availableTagPanel->Layout();
    m_availableTagPanel->FitInside();
}

void TagDialog::OnQuickAddTag(wxCommandEvent& event) {
    wxButton* btn = wxDynamicCast(event.GetEventObject(), wxButton);
    if (!btn || !m_newTagsTextCtrl) return;

    wxString label = btn->GetLabel();
    if (label.StartsWith(L"+ ")) {
        label = label.Mid(2);
    }
    if (label.IsEmpty()) return;

    wxString current = m_newTagsTextCtrl->GetValue();
    // 拆分检查是否已经存在于输入框中，避免重复添加
    wxString token;
    bool exists = false;
    auto checkToken = [&]() {
        if (!token.IsEmpty() && token == label) {
            exists = true;
        }
        token.Clear();
    };
    for (size_t i = 0; i < current.length(); ++i) {
        wxUniChar ch = current[i];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            checkToken();
        } else {
            token += ch;
        }
    }
    checkToken();

    if (!exists) {
        wxString trimmed = current;
        trimmed.Trim(true);
        if (!trimmed.IsEmpty()) {
            trimmed += L" ";
        }
        trimmed += label;
        m_newTagsTextCtrl->SetValue(trimmed);
        m_newTagsTextCtrl->SetInsertionPointEnd();
    }
}

// C++ 代码
void TagDialog::AddTagToken(int tagId, const wxString& tagName) {
    // --- 颜色定义 ---
    bool isDarkMode = GetMyAppInstance()->GetDarkMode();

    // 标签 Token 颜色
    wxColour tokenBgColor;
    wxColour tokenFgColor;
    // 删除按钮颜色
    wxColour btnBgColor;

    if (isDarkMode) {
        // 暗黑模式颜色：
        tokenBgColor = wxColour("#34495E"); // 柔和的深蓝色
        tokenFgColor = wxColour("#E0E0E0"); // 浅色文本
        btnBgColor = wxColour("#34495E");   // 按钮背景与Token一致
    } else {
        // 明亮模式颜色：
        tokenBgColor = wxColour(230, 230, 250); // 浅紫色背景
        tokenFgColor = *wxBLACK; // 默认黑色文本
        btnBgColor = *wxWHITE;     // 按钮使用白色或透明（这里保持原逻辑的白色）
    }

    // 1. 创建一个用于容纳文本和按钮的小面板（作为 Token）
    wxPanel* tagToken = new wxPanel(m_tagPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE);

    // 应用背景色
    tagToken->SetBackgroundColour(tokenBgColor);

    tagToken->SetToolTip(L"已有标签：点击 'X' 移除");

    wxBoxSizer* tokenSizer = new wxBoxSizer(wxHORIZONTAL);

    // 2. 标签文本
    wxStaticText* tagText = new wxStaticText(tagToken, wxID_ANY, tagName);
    tagText->SetFont(tagText->GetFont());

    // 应用文本颜色和背景色，确保文字在 Token 上正确显示
    tagText->SetForegroundColour(tokenFgColor);
    tagText->SetBackgroundColour(tokenBgColor); // 确保 StaticText 背景与 Panel 一致

    // 3. 删除按钮
    // 假设 wxArtProvider::GetBitmapBundle(wxART_CLOSE...) 返回的图标颜色能适应两种主题。
    // 在旧版 wxWidgets 中，可能需要手动更换为白色图标。
    wxBitmapButton* deleteBtn = new wxBitmapButton(
        tagToken,
        wxID_ANY,
        wxArtProvider::GetBitmapBundle(wxART_CLOSE, wxART_BUTTON, wxSize(12, 12))
    );

    // 应用按钮背景色
    deleteBtn->SetBackgroundColour(btnBgColor);

    // 4. 布局 Token
    tokenSizer->Add(tagText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 5);
    tokenSizer->Add(deleteBtn, 0, wxALIGN_CENTER_VERTICAL | wxALL, 2);
    tagToken->SetSizerAndFit(tokenSizer);

    // 5. 绑定删除事件
    m_tokenTagIdMap[deleteBtn->GetId()] = tagId;
    deleteBtn->Bind(wxEVT_BUTTON, &TagDialog::OnTagTokenDelete, this);

    // 6. 添加到 Sizer
    m_tagSizer->Add(tagToken, 0, wxALL, 3);
}

void TagDialog::OnTagTokenDelete(wxCommandEvent& event) {
    // 1. 查找对应的标签 ID
    int tagId = m_tokenTagIdMap[event.GetId()];
    if (tagId == 0) return; // 未找到，安全退出

    // 2. 将此 ID 标记为待删除（即使重复点击也不影响）
    m_deletedTagIds->push_back(tagId);

    // 3. 移除映射，防止重复删除
    m_tokenTagIdMap.erase(event.GetId());

    // 4. 移除 UI 控件
    wxWindow* deleteBtn = wxDynamicCast(event.GetEventObject(), wxWindow);
    if (deleteBtn) {
        wxWindow* tagToken = deleteBtn->GetParent();
        m_tagSizer->Detach(tagToken);
        tagToken->Destroy();

        // 5. 更新布局
        m_tagSizer->Layout();
        m_tagPanel->FitInside();
    }
}

void TagDialog::OnOK(wxCommandEvent&) {
    // 结果由调用方在 ShowModal() == wxID_OK 后同步读取，避免异步事件裸指针泄漏
    EndModal(wxID_OK);
}

void TagDialog::OnCancel(wxCommandEvent&) {
    // 退出对话框
    EndModal(wxID_CANCEL);
}

// ----------------------------------------------------------------------
// QuickSwitchListBox & QuickSwitchDialog 实现
// ----------------------------------------------------------------------
namespace {

std::string WxToUtf8StdString(const wxString& text) {
    wxScopedCharBuffer buf = text.ToUTF8();
    if (!buf.data() || buf.length() == 0) {
        return {};
    }
    return std::string(buf.data(), buf.length());
}

} // namespace

class QuickSwitchListBox : public wxVListBox {
public:
    QuickSwitchListBox(
        wxWindow* parent,
        const std::vector<QuickSwitchEntry>* entries,
        const std::vector<size_t>* filteredIndices,
        bool isDark)
        : wxVListBox(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_THEME),
          m_entries(entries),
          m_filteredIndices(filteredIndices),
          m_isDark(isDark) {
        m_titleFont = GetFont().Bold();
        m_pathFont = GetFont();
        int lineH = std::max(GetCharHeight(), FromDIP(16));
        m_rowHeight = std::max(FromDIP(46), lineH * 2 + FromDIP(14));
        SetBackgroundColour(m_isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase);
        SetForegroundColour(m_isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
    }

    void EnsureRowVisible(int row) {
        if (row < 0 || static_cast<size_t>(row) >= GetItemCount()) {
            return;
        }
        size_t r = static_cast<size_t>(row);
        size_t first = GetVisibleRowsBegin();
        size_t last = GetVisibleRowsEnd();
        if (r < first) {
            ScrollToRow(r);
        } else if (r >= last) {
            size_t visibleCount = (last > first) ? (last - first) : 1;
            size_t target = (r + 1 > visibleCount) ? (r + 1 - visibleCount) : 0;
            ScrollToRow(target);
        }
    }

    int GetPageStep() const {
        size_t first = GetVisibleRowsBegin();
        size_t last = GetVisibleRowsEnd();
        if (last > first + 1) {
            return static_cast<int>(last - first - 1);
        }
        return 8;
    }

protected:
    wxCoord OnMeasureItem(size_t) const override {
        return m_rowHeight;
    }

    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override {
        wxColour bg;
        if (IsSelected(n)) {
            bg = m_isDark ? ThemeColours::DarkSelection : ThemeColours::LightSelection;
        } else {
            bg = m_isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
        }
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(rect);

        wxColour sep = m_isDark ? wxColour(0x2D, 0x2D, 0x30) : wxColour(0xEC, 0xEC, 0xEC);
        dc.SetPen(wxPen(sep, 1));
        dc.DrawLine(rect.GetLeft(), rect.GetBottom(), rect.GetRight(), rect.GetBottom());
    }

    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override {
        if (!m_entries || !m_filteredIndices || n >= m_filteredIndices->size()) {
            return;
        }
        size_t entryIdx = (*m_filteredIndices)[n];
        if (entryIdx >= m_entries->size()) {
            return;
        }
        const QuickSwitchEntry& entry = (*m_entries)[entryIdx];
        wxDCClipper clipper(dc, rect);

        const int padX = FromDIP(10);
        const int padY = FromDIP(5);
        const int availW = std::max(0, rect.width - padX * 2);
        const bool selected = IsSelected(n);

        wxColour titleFg = (selected && m_isDark)
            ? *wxWHITE
            : (m_isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary);
        wxColour pathFg = (selected && m_isDark)
            ? wxColour(0xC8, 0xDC, 0xF0)
            : (m_isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);

        dc.SetFont(m_titleFont);
        dc.SetTextForeground(titleFg);
        wxString titleText = wxControl::Ellipsize(entry.title, dc, wxELLIPSIZE_END, availW);
        int titleH = dc.GetCharHeight();

        if (entry.breadcrumb.IsEmpty()) {
            int y = rect.y + std::max(0, (rect.height - titleH) / 2);
            dc.DrawText(titleText, rect.x + padX, y);
        } else {
            dc.DrawText(titleText, rect.x + padX, rect.y + padY);
            dc.SetFont(m_pathFont);
            dc.SetTextForeground(pathFg);
            wxString pathText = wxControl::Ellipsize(entry.breadcrumb, dc, wxELLIPSIZE_START, availW);
            dc.DrawText(pathText, rect.x + padX, rect.y + padY + titleH + FromDIP(3));
        }
    }

private:
    const std::vector<QuickSwitchEntry>* m_entries = nullptr;
    const std::vector<size_t>* m_filteredIndices = nullptr;
    bool m_isDark = false;
    wxFont m_titleFont;
    wxFont m_pathFont;
    int m_rowHeight = 46;
};

QuickSwitchDialog::QuickSwitchDialog(wxWindow* parent, std::vector<QuickSwitchEntry> entries)
    : wxDialog(parent, wxID_ANY, L"快速跳转笔记", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      m_entries(std::move(entries)) {
    const bool isDark = GetMyAppInstance()->GetDarkMode();

    std::vector<QuickSwitchCandidate> candidates;
    candidates.reserve(m_entries.size());
    for (const auto& entry : m_entries) {
        QuickSwitchCandidate cand;
        cand.pathId = entry.pathId;
        cand.title = WxToUtf8StdString(entry.title);
        cand.breadcrumb = WxToUtf8StdString(entry.breadcrumb);
        cand.recentRank = entry.recentRank;
        candidates.push_back(std::move(cand));
    }
    m_preparedIndex = QuickSwitchMatcher::PrepareQuickSwitchCandidates(candidates);

    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    m_searchCtrl = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
    m_searchCtrl->SetHint(L"输入笔记标题或路径关键词进行模糊匹配...");
    mainSizer->Add(m_searchCtrl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    m_listBox = new QuickSwitchListBox(this, &m_entries, &m_filteredIndices, isDark);
    mainSizer->Add(m_listBox, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
    mainSizer->Add(m_statusLabel, 0, wxEXPAND | wxALL, FromDIP(10));

    SetSizer(mainSizer);
    SetMinSize(FromDIP(wxSize(420, 320)));
    SetSize(FromDIP(wxSize(560, 440)));

    ApplyDialogTheme(this, isDark);
    m_statusLabel->SetForegroundColour(isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);
    CenterOnParent();

    m_searchCtrl->Bind(wxEVT_TEXT, &QuickSwitchDialog::OnSearchText, this);
    m_searchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { ConfirmSelection(); });
    m_listBox->Bind(wxEVT_LISTBOX_DCLICK, &QuickSwitchDialog::OnListDoubleClick, this);
    Bind(wxEVT_CHAR_HOOK, &QuickSwitchDialog::OnCharHook, this);

    ApplyFilter(wxEmptyString);
    m_searchCtrl->SetFocus();
}

void QuickSwitchDialog::ApplyFilter(const wxString& query) {
    std::string queryUtf8 = WxToUtf8StdString(query);
    auto matches = QuickSwitchMatcher::FilterQuickSwitchCandidates(m_preparedIndex, queryUtf8);

    m_filteredIndices.clear();
    m_filteredIndices.reserve(matches.size());
    for (const auto& match : matches) {
        m_filteredIndices.push_back(match.index);
    }

    if (m_listBox) {
        m_listBox->SetItemCount(m_filteredIndices.size());
        if (!m_filteredIndices.empty()) {
            m_listBox->SetSelection(0);
            m_listBox->ScrollToRow(0);
        } else {
            m_listBox->SetSelection(wxNOT_FOUND);
        }
        m_listBox->RefreshAll();
    }

    if (m_statusLabel) {
        if (m_entries.empty()) {
            m_statusLabel->SetLabel(L"当前没有可跳转的笔记  |  Esc 关闭");
        } else if (m_filteredIndices.empty()) {
            m_statusLabel->SetLabel(L"未找到匹配的笔记  |  Esc 关闭");
        } else {
            wxString trimmed = query;
            trimmed.Trim(true).Trim(false);
            if (trimmed.IsEmpty()) {
                m_statusLabel->SetLabel(wxString::Format(
                    L"最近访问优先，共 %zu 篇笔记  |  ↑↓ 选择  Enter 打开  Esc 取消",
                    m_filteredIndices.size()));
            } else {
                m_statusLabel->SetLabel(wxString::Format(
                    L"匹配 %zu / %zu 篇笔记  |  ↑↓ 选择  Enter 打开  Esc 取消",
                    m_filteredIndices.size(),
                    m_entries.size()));
            }
        }
    }
}

void QuickSwitchDialog::MoveSelection(int delta) {
    if (!m_listBox || m_filteredIndices.empty()) {
        return;
    }
    const int count = static_cast<int>(m_filteredIndices.size());
    int current = m_listBox->GetSelection();
    if (current == wxNOT_FOUND) {
        current = (delta >= 0) ? 0 : (count - 1);
    } else {
        current = std::clamp(current + delta, 0, count - 1);
    }
    m_listBox->SetSelection(current);
    m_listBox->EnsureRowVisible(current);
}

void QuickSwitchDialog::ConfirmSelection() {
    if (!m_listBox || m_filteredIndices.empty()) {
        return;
    }
    int sel = m_listBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_filteredIndices.size()) {
        sel = 0;
    }
    size_t entryIdx = m_filteredIndices[static_cast<size_t>(sel)];
    if (entryIdx >= m_entries.size()) {
        return;
    }
    m_selectedPathId = m_entries[entryIdx].pathId;
    if (IsModal()) {
        EndModal(wxID_OK);
    }
}

void QuickSwitchDialog::OnSearchText(wxCommandEvent& event) {
    ApplyFilter(event.GetString());
}

void QuickSwitchDialog::OnListDoubleClick(wxCommandEvent&) {
    ConfirmSelection();
}

void QuickSwitchDialog::OnCharHook(wxKeyEvent& event) {
    if (event.GetModifiers() == wxMOD_NONE) {
        switch (event.GetKeyCode()) {
        case WXK_UP:
            MoveSelection(-1);
            return;
        case WXK_DOWN:
            MoveSelection(1);
            return;
        case WXK_PAGEUP:
            MoveSelection(-(m_listBox ? m_listBox->GetPageStep() : 8));
            return;
        case WXK_PAGEDOWN:
            MoveSelection(m_listBox ? m_listBox->GetPageStep() : 8);
            return;
        case WXK_RETURN:
        case WXK_NUMPAD_ENTER:
            ConfirmSelection();
            return;
        case WXK_ESCAPE:
            if (IsModal()) {
                EndModal(wxID_CANCEL);
            }
            return;
        default:
            break;
        }
    }
    event.Skip();
}

// ============================================================================
// ExportDialog: 导出格式与目标目录选择对话框
// ============================================================================

ExportDialog::ExportDialog(
    wxWindow* parent,
    const wxString& itemName,
    const wxString& initialDir,
    ExportFormat initialFormat,
    bool initialIncludeMetadata
)
    : wxDialog(parent, wxID_ANY, L"导出选项", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    // 导出对象提示
    wxString targetLabelText = itemName.IsEmpty()
        ? wxString(L"选择导出格式和目标文件夹：")
        : wxString::Format(L"导出对象：%s", wxControl::EscapeMnemonics(itemName));
    mainSizer->Add(new wxStaticText(this, wxID_ANY, targetLabelText), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // 格式选择分组
    wxStaticBoxSizer* formatBox = new wxStaticBoxSizer(wxVERTICAL, this, L"导出格式");
    m_htmlRadio = new wxRadioButton(this, wxID_ANY, L"HTML 网页 (*.html) — 保留标题、粗斜体、颜色与高亮样式",
                                    wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
    m_markdownRadio = new wxRadioButton(this, wxID_ANY, L"Markdown 文档 (*.md) — 标题、强调与高亮标记");
    m_plainTextRadio = new wxRadioButton(this, wxID_ANY, L"纯文本 (*.txt) — 无格式 UTF-8 文本");

    switch (initialFormat) {
    case ExportFormat::Markdown:
        m_markdownRadio->SetValue(true);
        break;
    case ExportFormat::PlainText:
        m_plainTextRadio->SetValue(true);
        break;
    case ExportFormat::Html:
    default:
        m_htmlRadio->SetValue(true);
        break;
    }

    formatBox->Add(m_htmlRadio, 0, wxALL, FromDIP(5));
    formatBox->Add(m_markdownRadio, 0, wxALL, FromDIP(5));
    formatBox->Add(m_plainTextRadio, 0, wxALL, FromDIP(5));
    mainSizer->Add(formatBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // 元数据选项
    m_includeMetadataCheck = new wxCheckBox(this, wxID_ANY, L"包含笔记元数据（标题、时间、来源链接与标签）");
    m_includeMetadataCheck->SetValue(initialIncludeMetadata);
    mainSizer->Add(m_includeMetadataCheck, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // 目标文件夹选择
    mainSizer->Add(new wxStaticText(this, wxID_ANY, L"目标文件夹："), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));
    wxBoxSizer* dirSizer = new wxBoxSizer(wxHORIZONTAL);
    m_dirTextCtrl = new wxTextCtrl(this, wxID_ANY, initialDir, wxDefaultPosition, wxSize(FromDIP(340), -1));
    wxButton* browseBtn = new wxButton(this, wxID_ANY, L"浏览...");
    dirSizer->Add(m_dirTextCtrl, 1, wxEXPAND | wxRIGHT, FromDIP(8));
    dirSizer->Add(browseBtn, 0);
    mainSizer->Add(dirSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    // 确定 / 取消按钮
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

    browseBtn->Bind(wxEVT_BUTTON, &ExportDialog::OnBrowseDirectory, this);
    Bind(wxEVT_BUTTON, &ExportDialog::OnOK, this, wxID_OK);
}

ExportOptions ExportDialog::GetExportOptions() const {
    ExportOptions options;
    if (m_markdownRadio && m_markdownRadio->GetValue()) {
        options.format = ExportFormat::Markdown;
    } else if (m_plainTextRadio && m_plainTextRadio->GetValue()) {
        options.format = ExportFormat::PlainText;
    } else {
        options.format = ExportFormat::Html;
    }
    options.includeMetadata = m_includeMetadataCheck ? m_includeMetadataCheck->GetValue() : false;
    return options;
}

wxString ExportDialog::GetTargetDirectory() const {
    return m_dirTextCtrl ? m_dirTextCtrl->GetValue().Trim(true).Trim(false) : wxString();
}

void ExportDialog::OnBrowseDirectory(wxCommandEvent&) {
    wxString currentDir = GetTargetDirectory();
    wxDirDialog dirDialog(this, L"选择导出目标文件夹", currentDir);
    if (dirDialog.ShowModal() == wxID_OK && m_dirTextCtrl) {
        m_dirTextCtrl->SetValue(dirDialog.GetPath());
    }
}

void ExportDialog::OnOK(wxCommandEvent&) {
    wxString targetDir = GetTargetDirectory();
    if (targetDir.IsEmpty()) {
        wxDirDialog dirDialog(this, L"选择导出目标文件夹");
        if (dirDialog.ShowModal() != wxID_OK) {
            return;
        }
        targetDir = dirDialog.GetPath();
        if (m_dirTextCtrl) {
            m_dirTextCtrl->SetValue(targetDir);
        }
    }
    if (!wxFileName::DirExists(targetDir)) {
        wxMessageBox(L"所选目标文件夹不存在，请重新选择。", L"导出", wxOK | wxICON_WARNING, this);
        return;
    }
    EndModal(wxID_OK);
}

NoteLinkDisambiguationDialog::NoteLinkDisambiguationDialog(
    wxWindow* parent,
    const wxString& targetTitle,
    std::vector<QuickSwitchEntry> candidates)
    : wxDialog(parent, wxID_ANY, L"选择目标笔记", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      m_entries(std::move(candidates)) {
    const bool isDark = GetMyAppInstance()->GetDarkMode();

    m_indices.reserve(m_entries.size());
    for (size_t i = 0; i < m_entries.size(); ++i) {
        m_indices.push_back(i);
    }

    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    wxStaticText* header = new wxStaticText(
        this,
        wxID_ANY,
        wxString::Format(L"找到多个标题为 \"%s\" 的笔记，请选择要打开的笔记：", targetTitle));
    mainSizer->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    m_listBox = new QuickSwitchListBox(this, &m_entries, &m_indices, isDark);
    m_listBox->SetItemCount(m_indices.size());
    if (!m_indices.empty()) {
        m_listBox->SetSelection(0);
    }
    mainSizer->Add(m_listBox, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    wxBoxSizer* btnSizer = new wxBoxSizer(wxHORIZONTAL);
    btnSizer->AddStretchSpacer();
    wxButton* openBtn = new wxButton(this, wxID_OK, L"打开");
    openBtn->SetDefault();
    wxButton* cancelBtn = new wxButton(this, wxID_CANCEL, L"取消");
    btnSizer->Add(openBtn, 0, wxRIGHT, FromDIP(8));
    btnSizer->Add(cancelBtn, 0);
    mainSizer->Add(btnSizer, 0, wxEXPAND | wxALL, FromDIP(12));

    SetSizer(mainSizer);
    SetMinSize(FromDIP(wxSize(400, 260)));
    SetSize(FromDIP(wxSize(500, 340)));

    ApplyDialogTheme(this, isDark);
    CenterOnParent();

    openBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ConfirmSelection(); });
    m_listBox->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { ConfirmSelection(); });
    Bind(wxEVT_CHAR_HOOK, &NoteLinkDisambiguationDialog::OnCharHook, this);

    m_listBox->SetFocus();
}

void NoteLinkDisambiguationDialog::ConfirmSelection() {
    if (!m_listBox || m_indices.empty()) {
        return;
    }
    int sel = m_listBox->GetSelection();
    if (sel == wxNOT_FOUND || sel < 0 || static_cast<size_t>(sel) >= m_indices.size()) {
        sel = 0;
    }
    size_t entryIdx = m_indices[static_cast<size_t>(sel)];
    if (entryIdx < m_entries.size()) {
        m_selectedPathId = m_entries[entryIdx].pathId;
        if (IsModal()) {
            EndModal(wxID_OK);
        }
    }
}

void NoteLinkDisambiguationDialog::OnCharHook(wxKeyEvent& event) {
    if (event.GetModifiers() == wxMOD_NONE) {
        int key = event.GetKeyCode();
        if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER) {
            ConfirmSelection();
            return;
        }
        if (key == WXK_ESCAPE) {
            if (IsModal()) {
                EndModal(wxID_CANCEL);
            }
            return;
        }
        if ((key == WXK_UP || key == WXK_DOWN) && m_listBox && !m_indices.empty()) {
            int sel = m_listBox->GetSelection();
            if (sel == wxNOT_FOUND) sel = 0;
            int next = std::clamp(sel + (key == WXK_DOWN ? 1 : -1), 0, static_cast<int>(m_indices.size()) - 1);
            m_listBox->SetSelection(next);
            m_listBox->EnsureRowVisible(next);
            return;
        }
    }
    event.Skip();
}

// ----------------------------------------------------------------------
// NoteHistoryDialog 实现
// ----------------------------------------------------------------------
namespace {

wxString FormatRevisionTimestampLocal(const std::string& utcTimestamp) {
    wxString raw = wxString::FromUTF8(utcTimestamp.data(), utcTimestamp.size());
    wxDateTime dt;
    if (dt.ParseISOCombined(raw, ' ')) {
        dt.MakeFromTimezone(wxDateTime::UTC);
        return dt.Format(L"%Y-%m-%d %H:%M:%S");
    }
    return raw;
}

wxString FormatRevisionByteSize(size_t bytes) {
    if (bytes >= 1024 * 1024) {
        return wxString::Format(L"%.1f MB", bytes / (1024.0 * 1024.0));
    }
    if (bytes >= 1024) {
        return wxString::Format(L"%.1f KB", bytes / 1024.0);
    }
    return wxString::Format(L"%zu 字节", bytes);
}

} // namespace

NoteHistoryDialog::NoteHistoryDialog(
    wxWindow* parent,
    sqlite3* db,
    int noteId,
    const wxString& noteTitle,
    bool isReadOnly)
    : wxDialog(
          parent,
          wxID_ANY,
          noteTitle.IsEmpty() ? wxString(L"历史版本") : (L"历史版本 - " + noteTitle),
          wxDefaultPosition,
          wxDefaultSize,
          wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      m_db(db),
      m_noteId(noteId),
      m_isReadOnly(isReadOnly) {
    const bool isDark = GetMyAppInstance()->GetDarkMode();
    m_revisions = NoteRevision::ListRevisions(m_db, m_noteId);

    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    wxString headerText = m_revisions.empty()
        ? wxString(L"当前笔记暂无历史版本记录。")
        : wxString::Format(L"共 %zu 个历史版本（按时间从新到旧排序）：", m_revisions.size());
    m_headerLabel = new wxStaticText(this, wxID_ANY, headerText);
    mainSizer->Add(m_headerLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    wxSplitterWindow* splitter = new wxSplitterWindow(
        this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
    splitter->SetMinimumPaneSize(FromDIP(160));

    m_revisionList = new wxListBox(splitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0, nullptr, wxLB_SINGLE);
    for (const auto& rev : m_revisions) {
        wxString label = wxString::Format(
            L"%s  (%s)",
            FormatRevisionTimestampLocal(rev.createTime),
            FormatRevisionByteSize(rev.contentBytes));
        m_revisionList->Append(label);
    }

    m_previewCtrl = new wxTextCtrl(
        splitter,
        wxID_ANY,
        wxEmptyString,
        wxDefaultPosition,
        wxDefaultSize,
        wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2);
    m_previewCtrl->SetFont(ReadFontFromConfig());

    splitter->SplitVertically(m_revisionList, m_previewCtrl, FromDIP(240));
    mainSizer->Add(splitter, 1, wxEXPAND | wxALL, FromDIP(12));

    wxBoxSizer* bottomSizer = new wxBoxSizer(wxHORIZONTAL);
    m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
    bottomSizer->Add(m_statusLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    m_copyBtn = new wxButton(this, wxID_ANY, L"复制内容");
    m_restoreBtn = new wxButton(this, wxID_ANY, L"恢复此版本");
    wxButton* closeBtn = new wxButton(this, wxID_CANCEL, L"关闭");

    bottomSizer->Add(m_copyBtn, 0, wxRIGHT, FromDIP(8));
    bottomSizer->Add(m_restoreBtn, 0, wxRIGHT, FromDIP(8));
    bottomSizer->Add(closeBtn, 0);
    mainSizer->Add(bottomSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    SetSizer(mainSizer);
    SetMinSize(FromDIP(wxSize(600, 400)));
    SetSize(FromDIP(wxSize(780, 520)));

    ApplyDialogTheme(this, isDark);
    if (m_statusLabel) {
        m_statusLabel->SetForegroundColour(isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightTextSecondary);
    }
    CenterOnParent();

    m_revisionList->Bind(wxEVT_LISTBOX, &NoteHistoryDialog::OnRevisionSelected, this);
    m_copyBtn->Bind(wxEVT_BUTTON, &NoteHistoryDialog::OnCopyClicked, this);
    m_restoreBtn->Bind(wxEVT_BUTTON, &NoteHistoryDialog::OnRestoreClicked, this);
    Bind(wxEVT_CHAR_HOOK, &NoteHistoryDialog::OnCharHook, this);

    if (!m_revisions.empty()) {
        m_revisionList->SetSelection(0);
        LoadSelectedRevisionPreview();
        m_copyBtn->Enable(true);
        m_restoreBtn->Enable(!m_isReadOnly);
        if (m_isReadOnly) {
            m_statusLabel->SetLabel(L"当前笔记为只读，仅可预览或复制历史内容");
        }
    } else {
        m_previewCtrl->SetValue(L"暂无历史版本记录。\n编辑笔记并触发保存、切换笔记或关闭程序后，系统将自动保存历史快照。");
        m_copyBtn->Enable(false);
        m_restoreBtn->Enable(false);
    }
}

void NoteHistoryDialog::LoadSelectedRevisionPreview() {
    if (!m_revisionList || !m_previewCtrl) return;
    int sel = m_revisionList->GetSelection();
    if (sel == wxNOT_FOUND || static_cast<size_t>(sel) >= m_revisions.size()) {
        m_previewCtrl->Clear();
        return;
    }
    NoteRevision::NoteRevisionRecord rec;
    if (NoteRevision::GetRevisionById(m_db, m_revisions[static_cast<size_t>(sel)].id, rec)) {
        m_previewCtrl->SetValue(wxString::FromUTF8(rec.content.data(), rec.content.size()));
        m_previewCtrl->SetInsertionPoint(0);
    } else {
        m_previewCtrl->SetValue(L"无法读取该历史版本内容。");
    }
}

void NoteHistoryDialog::OnRevisionSelected(wxCommandEvent&) {
    LoadSelectedRevisionPreview();
}

void NoteHistoryDialog::OnCopyClicked(wxCommandEvent&) {
    if (!m_previewCtrl) return;
    wxString selected = m_previewCtrl->GetStringSelection();
    const bool hasSelection = !selected.IsEmpty();
    wxString textToCopy = hasSelection ? selected : m_previewCtrl->GetValue();
    if (textToCopy.IsEmpty()) {
        if (m_statusLabel) m_statusLabel->SetLabel(L"当前版本内容为空");
        return;
    }
    if (WriteClipboardUnicodeText(reinterpret_cast<HWND>(GetHWND()), textToCopy)) {
        if (m_statusLabel) {
            m_statusLabel->SetLabel(wxString::Format(
                hasSelection ? L"已复制选中内容 (%zu 字符)" : L"已复制完整预览内容 (%zu 字符)",
                textToCopy.length()));
        }
    } else {
        if (m_statusLabel) m_statusLabel->SetLabel(L"无法访问剪贴板");
    }
}

void NoteHistoryDialog::OnRestoreClicked(wxCommandEvent&) {
    if (m_isReadOnly || !m_revisionList) return;
    int sel = m_revisionList->GetSelection();
    if (sel == wxNOT_FOUND || static_cast<size_t>(sel) >= m_revisions.size()) {
        return;
    }
    if (wxMessageBox(
            L"确定要恢复到选中的历史版本吗？\n恢复前会自动将当前笔记内容保存为一条历史快照。",
            L"确认恢复历史版本",
            wxYES_NO | wxICON_QUESTION,
            this) != wxYES) {
        return;
    }
    m_selectedRevisionId = m_revisions[static_cast<size_t>(sel)].id;
    if (IsModal()) {
        EndModal(wxID_OK);
    }
}

void NoteHistoryDialog::OnCharHook(wxKeyEvent& event) {
    if (event.GetModifiers() == wxMOD_NONE && event.GetKeyCode() == WXK_ESCAPE) {
        if (IsModal()) {
            EndModal(wxID_CANCEL);
        }
        return;
    }
    event.Skip();
}
