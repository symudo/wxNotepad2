#include "pch.h"

#include "MySTC.h"
#include "FileUrlValidator.h"
#include "NoteLinkHelper.h"
#include "OperationFeedback.h"
#include "QuickSwitchMatcher.h"
#include "MainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "Helper.h"
#include "SVG_ICON.h"
#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <algorithm>
#include <functional>
#include <thread>

class WikiLinkPopup : public wxPopupWindow {
public:
    WikiLinkPopup(wxWindow* parent, std::function<void(const wxString&)> onAccept)
        : wxPopupWindow(parent, wxBORDER_SIMPLE), m_onAccept(std::move(onAccept)) {
        m_panel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxFULL_REPAINT_ON_RESIZE);
        m_panel->SetBackgroundStyle(wxBG_STYLE_PAINT);

        wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(m_panel, 1, wxEXPAND);
        SetSizer(sizer);

        m_titleFont = m_panel->GetFont().Bold();
        m_pathFont = m_panel->GetFont();
        int lineH = std::max(m_panel->GetCharHeight(), FromDIP(16));
        m_rowHeight = std::max(FromDIP(40), lineH * 2 + FromDIP(10));

        m_panel->Bind(wxEVT_PAINT, &WikiLinkPopup::OnPaint, this);
        m_panel->Bind(wxEVT_LEFT_DOWN, &WikiLinkPopup::OnLeftDown, this);
        m_panel->Bind(wxEVT_MOTION, &WikiLinkPopup::OnMouseMotion, this);
        m_panel->Bind(wxEVT_MOUSEWHEEL, &WikiLinkPopup::OnMouseWheel, this);

        ApplyTheme(GetMyAppInstance()->GetDarkMode());
    }

    void ApplyTheme(bool isDark) {
        m_isDark = isDark;
        wxColour bg = m_isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgBase;
        SetBackgroundColour(bg);
        if (m_panel) {
            m_panel->SetBackgroundColour(bg);
            m_panel->Refresh();
        }
    }

    void SetEntries(std::vector<QuickSwitchEntry> entries) {
        m_entries = std::move(entries);
        std::vector<QuickSwitchCandidate> candidates;
        candidates.reserve(m_entries.size());
        for (const auto& entry : m_entries) {
            QuickSwitchCandidate cand;
            cand.pathId = entry.pathId;
            cand.title = WxStringToUtf8StdString(entry.title);
            cand.breadcrumb = WxStringToUtf8StdString(entry.breadcrumb);
            cand.recentRank = entry.recentRank;
            candidates.push_back(std::move(cand));
        }
        m_preparedIndex = QuickSwitchMatcher::PrepareQuickSwitchCandidates(candidates);
    }

    bool UpdateFilter(const std::string& queryUtf8) {
        auto matches = QuickSwitchMatcher::FilterQuickSwitchCandidates(m_preparedIndex, queryUtf8);
        m_filteredIndices.clear();
        m_filteredIndices.reserve(matches.size());
        for (const auto& m : matches) {
            if (m.index < m_entries.size()) {
                m_filteredIndices.push_back(m.index);
            }
        }
        m_selected = m_filteredIndices.empty() ? -1 : 0;
        m_scrollOffset = 0;

        if (m_filteredIndices.empty()) {
            Hide();
            return false;
        }

        const int visibleRows = std::min<int>(static_cast<int>(m_filteredIndices.size()), kMaxVisibleRows);
        const int popupWidth = FromDIP(340);
        const int popupHeight = visibleRows * m_rowHeight + FromDIP(4);
        SetClientSize(wxSize(popupWidth, popupHeight));
        if (m_panel) {
            m_panel->SetSize(GetClientSize());
            m_panel->Refresh();
        }
        return true;
    }

    void MoveSelection(int delta) {
        if (m_filteredIndices.empty()) {
            return;
        }
        int count = static_cast<int>(m_filteredIndices.size());
        if (m_selected < 0) {
            m_selected = 0;
        } else {
            m_selected = std::clamp(m_selected + delta, 0, count - 1);
        }
        EnsureSelectedVisible();
        if (m_panel) {
            m_panel->Refresh();
        }
    }

    bool HasSelection() const {
        return m_selected >= 0 && static_cast<size_t>(m_selected) < m_filteredIndices.size();
    }

    wxString GetSelectedTitle() const {
        if (!HasSelection()) {
            return wxEmptyString;
        }
        size_t idx = m_filteredIndices[static_cast<size_t>(m_selected)];
        return (idx < m_entries.size()) ? m_entries[idx].title : wxString();
    }

    bool ContainsScreenPoint(const wxPoint& screenPt) const {
        return IsShown() && GetScreenRect().Contains(screenPt);
    }

private:
    static constexpr int kMaxVisibleRows = 7;

    void EnsureSelectedVisible() {
        if (m_selected < 0) {
            return;
        }
        const int visibleRows = std::min<int>(static_cast<int>(m_filteredIndices.size()), kMaxVisibleRows);
        if (m_selected < m_scrollOffset) {
            m_scrollOffset = m_selected;
        } else if (m_selected >= m_scrollOffset + visibleRows) {
            m_scrollOffset = m_selected - visibleRows + 1;
        }
        int maxScroll = std::max(0, static_cast<int>(m_filteredIndices.size()) - visibleRows);
        m_scrollOffset = std::clamp(m_scrollOffset, 0, maxScroll);
    }

    void OnPaint(wxPaintEvent&) {
        wxAutoBufferedPaintDC dc(m_panel);
        const wxSize sz = m_panel->GetClientSize();
        const wxColour baseBg = m_isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgBase;
        const wxColour selBg = m_isDark ? ThemeColours::DarkSelection : ThemeColours::LightSelection;
        const wxColour sepCol = m_isDark ? wxColour(0x33, 0x33, 0x38) : wxColour(0xEC, 0xEC, 0xEC);

        dc.SetBrush(wxBrush(baseBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.x, sz.y);

        const int visibleRows = std::min<int>(static_cast<int>(m_filteredIndices.size()) - m_scrollOffset, kMaxVisibleRows);
        const int padX = FromDIP(8);
        const int padY = FromDIP(4);
        const int availW = std::max(0, sz.x - padX * 2);

        for (int row = 0; row < visibleRows; ++row) {
            int itemIdx = m_scrollOffset + row;
            if (itemIdx < 0 || static_cast<size_t>(itemIdx) >= m_filteredIndices.size()) {
                break;
            }
            const QuickSwitchEntry& entry = m_entries[m_filteredIndices[static_cast<size_t>(itemIdx)]];
            wxRect rect(0, row * m_rowHeight, sz.x, m_rowHeight);
            bool selected = (itemIdx == m_selected);

            dc.SetBrush(wxBrush(selected ? selBg : baseBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRectangle(rect);

            dc.SetPen(wxPen(sepCol, 1));
            dc.DrawLine(rect.GetLeft(), rect.GetBottom(), rect.GetRight(), rect.GetBottom());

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
                dc.DrawText(pathText, rect.x + padX, rect.y + padY + titleH + FromDIP(2));
            }
        }
    }

    void OnMouseMotion(wxMouseEvent& event) {
        if (m_rowHeight <= 0 || m_filteredIndices.empty()) {
            return;
        }
        int row = event.GetPosition().y / m_rowHeight;
        int idx = m_scrollOffset + row;
        if (idx >= 0 && static_cast<size_t>(idx) < m_filteredIndices.size() && idx != m_selected) {
            m_selected = idx;
            m_panel->Refresh();
        }
    }

    void OnLeftDown(wxMouseEvent& event) {
        if (m_rowHeight <= 0 || m_filteredIndices.empty()) {
            return;
        }
        int row = event.GetPosition().y / m_rowHeight;
        int idx = m_scrollOffset + row;
        if (idx >= 0 && static_cast<size_t>(idx) < m_filteredIndices.size()) {
            m_selected = idx;
            wxString chosen = GetSelectedTitle();
            Hide();
            if (m_onAccept && !chosen.IsEmpty()) {
                m_onAccept(chosen);
            }
        }
    }

    void OnMouseWheel(wxMouseEvent& event) {
        if (m_filteredIndices.size() <= static_cast<size_t>(kMaxVisibleRows)) {
            return;
        }
        int delta = (event.GetWheelRotation() > 0) ? -1 : 1;
        int maxScroll = static_cast<int>(m_filteredIndices.size()) - kMaxVisibleRows;
        m_scrollOffset = std::clamp(m_scrollOffset + delta, 0, std::max(0, maxScroll));
        m_panel->Refresh();
    }

    wxPanel* m_panel = nullptr;
    std::function<void(const wxString&)> m_onAccept;
    std::vector<QuickSwitchEntry> m_entries;
    QuickSwitchMatcher::PreparedIndex m_preparedIndex;
    std::vector<size_t> m_filteredIndices;
    wxFont m_titleFont;
    wxFont m_pathFont;
    int m_rowHeight = 40;
    int m_selected = -1;
    int m_scrollOffset = 0;
    bool m_isDark = false;
};
MySTC::MySTC(wxWindow* parent, MainFrame* mainFrame, wxWindowID id) : wxStyledTextCtrl(parent, id), m_mainFrame(mainFrame) {
    wxConfigBase* config = wxConfigBase::Get();
    SetCodePage(wxSTC_CP_UTF8);
    SetTechnology(wxSTC_TECHNOLOGY_DIRECTWRITE);
    StyleClearAll();
    //stc的默认样式
    SetWrapMode(2 * m_mainFrame->m_autoLineBreak);
    SetScrollWidth(10);
    SetScrollWidthTracking(true);

    SetMarginType(0, wxSTC_MARGIN_NUMBER);

    /*SetEdgeMode(wxSTC_EDGE_LINE);
    SetEdgeColumn(80);*/
    SetTabWidth(4);
    SetUseTabs(false);
    SetTabIndents(true);
    SetBackSpaceUnIndents(true);

    //初始化命令和链接
    InitHotLinks();
    // 初始化指示器和正则表达式
    InitRegExprAndIndicators();

    initBind();
    SetDropTarget(new CompositeDropTarget(this));
    m_imagePreview = new ImagePreviewPopup(this);
    m_imagePreview->Hide();
    //多重编辑
    SetMultipleSelection(true);
    SetMultiPaste(wxSTC_MULTIPASTE_EACH);
    SetAdditionalSelectionTyping(true);

    SetVirtualSpaceOptions(wxSTC_VS_RECTANGULARSELECTION);

    SetAdditionalCaretsBlink(true);
    SetAdditionalCaretsVisible(true);
    //设置换行和缩进模式
    SetWrapVisualFlags(wxSTC_WRAPVISUALFLAG_END);
    SetWrapIndentMode(wxSTC_WRAPINDENT_DEEPINDENT);
    //设置折叠标识
    SetMarginType(2, wxSTC_MARGIN_SYMBOL);
    SetMarginWidth(2, FromDIP(16));
    SetMarginMask(2, wxSTC_MASK_FOLDERS);
    SetMarginSensitive(2, true);
    SetProperty("fold", "1");
    SetFoldFlags(wxSTC_FOLDFLAG_LINEAFTER_CONTRACTED);

    // 显式将未使用的 Margins 与左右边缘置零，防止中间漏出 1px 白色边缘线
    SetMarginWidth(1, 0);
    SetMarginWidth(3, 0);
    SetMarginWidth(4, 0);
    SetMarginLeft(0);
    SetMarginRight(0);
    SetEdgeMode(wxSTC_EDGE_NONE);

    m_updatingTimer = new wxTimer(this);
    m_headerStack.reserve(16);
    m_pendingEmptyLines.reserve(32);

    ApplyTheme(GetMyAppInstance()->GetDarkMode());
}

void MySTC::initBind() {
    Bind(wxEVT_STC_MODIFIED, &MySTC::OnStcModified, this);
    Bind(wxEVT_STC_ZOOM, &MySTC::OnStcZoom, this);
    Bind(wxEVT_STC_PAINTED, &MySTC::OnStcPainted, this);
    Bind(wxEVT_STC_DWELLSTART, &MySTC::OnStcDwellStart, this);
    // Bind(wxEVT_STC_DWELLEND, &MySTC::OnStcDwellEnd, this);
    Bind(wxEVT_STC_INDICATOR_RELEASE, &MySTC::OnStcIndicatorReleased, this);
    Bind(wxEVT_STC_CHARADDED, &MySTC::OnStcCharAdded, this);
    Bind(wxEVT_SIZE, &MySTC::OnSizeNew, this);
    Bind(wxEVT_CONTEXT_MENU, &MySTC::OnContextMenu, this);

    Bind(wxEVT_MENU, &MySTC::CustomLink, this, MainFrame::MENU_CUSTOM_LINK_BASE, MainFrame::MENU_CUSTOM_LINK_TOP);
    Bind(wxEVT_MOTION, &MySTC::OnMouseMotion, this);
    Bind(wxEVT_LEAVE_WINDOW, &MySTC::OnMouseLeave, this);
    Bind(wxEVT_KEY_DOWN, &MySTC::OnKeyDown2, this);
    Bind(wxEVT_KEY_UP, &MySTC::OnKeyUp, this);
    Bind(wxEVT_KILL_FOCUS, &MySTC::OnKillFocus, this);
    Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& event) {
        HideWikiLinkPopup();
        event.Skip();
    });
    Bind(wxEVT_SHOW, [this](wxShowEvent& event) {
        if (!event.IsShown()) {
            HideWikiLinkPopup();
        }
        event.Skip();
    });
    Bind(wxEVT_STC_MARGINCLICK, &MySTC::OnMarginClicked, this);
    Bind(wxEVT_TIMER, &MySTC::OnUpdatingTimer, this);
}

void MySTC::InitHotLinks() {
    static_assert(std::size(m_customLinks) == kCustomLinkCount);
    auto App = GetMyAppInstance();
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
    wxString linkValue;
    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        m_customLinks[i] = { 0 };
        if (!config.Read(wxString::Format("Scintilla/Link%d", static_cast<int>(i + 1)), &linkValue)) {
            continue;
        }
        const CustomLinkConfig parsed = ParseCustomLinkConfig(linkValue);
        if (parsed.id == 0) {
            continue;
        }
        m_customLinks[i].id = parsed.id;
        m_customLinks[i].name = parsed.name;
        m_customLinks[i].command = parsed.content;
    }
}

void MySTC::InitRegExprAndIndicators() {
    //定义指示器样式
    //url高亮和下划线
    IndicatorSetStyle(INDIC_URL_HIGHLIGHT, wxSTC_INDIC_TEXTFORE);
    IndicatorSetForeground(INDIC_URL_HIGHLIGHT, URL_INDICATOR_COLOR);
    IndicatorSetHoverStyle(INDIC_URL_HIGHLIGHT, wxSTC_INDIC_TEXTFORE);
    IndicatorSetHoverForeground(INDIC_URL_HIGHLIGHT, *wxCYAN);

    IndicatorSetStyle(INDIC_URL_UNDERLINE, wxSTC_INDIC_PLAIN);
    IndicatorSetForeground(INDIC_URL_UNDERLINE, URL_INDICATOR_COLOR);
    IndicatorSetHoverStyle(INDIC_URL_UNDERLINE, wxSTC_INDIC_PLAIN);
    IndicatorSetHoverForeground(INDIC_URL_UNDERLINE, *wxCYAN);
    //颜色代码，下划线，悬停背景色，悬停前景色
    //IndicatorSetStyle(INDIC_COLOR_UNDERLINE, wxSTC_INDIC_PLAIN);
    //IndicatorSetForeground(INDIC_COLOR_UNDERLINE, *wxBLACK);

    IndicatorSetStyle(INDIC_COLOR_FULLBOX, wxSTC_INDIC_HIDDEN);
    IndicatorSetHoverStyle(INDIC_COLOR_FULLBOX, wxSTC_INDIC_FULLBOX);
    IndicatorSetUnder(INDIC_COLOR_FULLBOX, true);

    IndicatorSetStyle(INDIC_COLOR_TEXTFORE, wxSTC_INDIC_HIDDEN);
    IndicatorSetHoverStyle(INDIC_COLOR_TEXTFORE, wxSTC_INDIC_TEXTFORE);
    //选中高亮
    IndicatorSetStyle(INDIC_MATCHES_HIGHLIGHT, wxSTC_INDIC_ROUNDBOX);
    IndicatorSetForeground(INDIC_MATCHES_HIGHLIGHT, *wxYELLOW);
    IndicatorSetAlpha(INDIC_MATCHES_HIGHLIGHT, 60);
    IndicatorSetUnder(INDIC_MATCHES_HIGHLIGHT, true);

    // 内部笔记双链指示器（与外部 URL 颜色区分，随明暗主题自适应）
    IndicatorSetStyle(INDIC_NOTELINK_HIGHLIGHT, wxSTC_INDIC_TEXTFORE);
    IndicatorSetHoverStyle(INDIC_NOTELINK_HIGHLIGHT, wxSTC_INDIC_TEXTFORE);
    IndicatorSetStyle(INDIC_NOTELINK_UNDERLINE, wxSTC_INDIC_PLAIN);
    IndicatorSetHoverStyle(INDIC_NOTELINK_UNDERLINE, wxSTC_INDIC_PLAIN);

    SetMouseDwellTime(0);
    //准备 oniguruma 正则表达式
    OnigEncoding enc = ONIG_ENCODING_UTF8;
    onig_initialize(&enc, 1);

    const UChar* pattern = (const UChar*)s_pUrlRegEx;
    OnigErrorInfo einfo;
    int r = onig_new(&s_urlRegex, pattern, pattern + strlen(s_pUrlRegEx),
        ONIG_OPTION_DEFAULT, ONIG_ENCODING_UTF8, ONIG_SYNTAX_DEFAULT, &einfo);
    if (r != ONIG_NORMAL) {
        _wxLogError("Failed to compile regex s_pUrlRegEx: %d", r);
        s_urlRegex = nullptr;
    }

    pattern = (const UChar*)s_pColorRegEx;
    r = onig_new(&s_colorRegex, pattern, pattern + strlen(s_pColorRegEx),
        ONIG_OPTION_DEFAULT, ONIG_ENCODING_UTF8, ONIG_SYNTAX_DEFAULT, &einfo);
    if (r != ONIG_NORMAL) {
        _wxLogError("Failed to compile regex s_pColorRegEx: %d", r);
        s_colorRegex = nullptr;
    }
}

void MySTC::InitStyles() {
    const wxColour baseBg = StyleGetBackground(0);
    const wxColour baseFg = StyleGetForeground(0);
    const wxString baseFace = StyleGetFaceName(0);
    const int baseSize = StyleGetSize(0);
    const bool isDarkBg = IsDarkColour(baseBg);

    StyleSetForeground(STYLE_BOLD, baseFg);
    StyleSetBackground(STYLE_BOLD, baseBg);
    StyleSetFaceName(STYLE_BOLD, baseFace);
    StyleSetSize(STYLE_BOLD, baseSize);
    StyleSetBold(STYLE_BOLD, true);

    StyleSetBackground(STYLE_ITALICGREY, baseBg);
    StyleSetFaceName(STYLE_ITALICGREY, baseFace);
    StyleSetSize(STYLE_ITALICGREY, baseSize);
    StyleSetItalic(STYLE_ITALICGREY, true);
    StyleSetForeground(STYLE_ITALICGREY, *wxLIGHT_GREY);

    StyleSetBackground(STYLE_RED, baseBg);
    StyleSetFaceName(STYLE_RED, baseFace);
    StyleSetSize(STYLE_RED, baseSize);
    StyleSetForeground(STYLE_RED, *wxRED);

    StyleSetBackground(STYLE_BLUE, baseBg);
    StyleSetFaceName(STYLE_BLUE, baseFace);
    StyleSetSize(STYLE_BLUE, baseSize);
    StyleSetForeground(STYLE_BLUE, isDarkBg ? wxColour(0x6C, 0xB6, 0xFF) : *wxBLUE);

    const wxColour yellowBg = isDarkBg ? wxColour(0x5C, 0x4D, 0x14) : *wxYELLOW;
    StyleSetBackground(STYLE_YELLOW_BG, yellowBg);
    StyleSetForeground(STYLE_YELLOW_BG, GetInvertedColour(yellowBg));
    StyleSetFaceName(STYLE_YELLOW_BG, baseFace);
    StyleSetSize(STYLE_YELLOW_BG, baseSize);

    const wxColour pinkBg = isDarkBg ? wxColour(0x6B, 0x2D, 0x5C) : wxColour(255, 0, 255);
    StyleSetBackground(STYLE_PINK_BG, pinkBg);
    StyleSetForeground(STYLE_PINK_BG, isDarkBg ? GetInvertedColour(pinkBg) : *wxBLACK);
    StyleSetFaceName(STYLE_PINK_BG, baseFace);
    StyleSetSize(STYLE_PINK_BG, baseSize);

    const wxColour lightBlueBg = isDarkBg ? wxColour(0x1F, 0x53, 0x66) : wxColour(0, 255, 255);
    StyleSetBackground(STYLE_LIGHTBLUE_BG, lightBlueBg);
    StyleSetForeground(STYLE_LIGHTBLUE_BG, GetInvertedColour(lightBlueBg));
    StyleSetFaceName(STYLE_LIGHTBLUE_BG, baseFace);
    StyleSetSize(STYLE_LIGHTBLUE_BG, baseSize);

    StyleSetForeground(STYLE_TITLE, baseFg);
    StyleSetBackground(STYLE_TITLE, baseBg);
    //StyleSetBackground(STYLE_TITLE, *wxRED);
    StyleSetFaceName(STYLE_TITLE, baseFace);
    StyleSetSize(STYLE_TITLE, baseSize);
    StyleSetBold(STYLE_TITLE, true);
    //StyleSetEOLFilled(STYLE_TITLE, true);

    StyleSetForeground(STYLE_LEVEL1, baseFg);
    StyleSetBackground(STYLE_LEVEL1, baseBg);
    StyleSetFaceName(STYLE_LEVEL1, baseFace);
    StyleSetSize(STYLE_LEVEL1, baseSize);
    StyleSetBold(STYLE_LEVEL1, true);

    StyleSetForeground(STYLE_LEVEL2, baseFg);
    StyleSetBackground(STYLE_LEVEL2, baseBg);
    StyleSetFaceName(STYLE_LEVEL2, baseFace);
    StyleSetSize(STYLE_LEVEL2, baseSize);
    StyleSetBold(STYLE_LEVEL2, true);
}

void MySTC::UpdateUrlIndicators() {
    if (!s_urlRegex) {
        _wxLogError("URL regex not initialized");
        return;
    }
    int length = GetTextLength();
    if (length == 0)return;
    int totalLines = GetLineCount();
    int firstVis = GetFirstVisibleLine();
    int startLine = DocLineFromVisible(firstVis);

    int endLine = std::min(DocLineFromVisible(firstVis + LinesOnScreen()), totalLines - 1);
    // 获取可见区域的范围
    int startPos = PositionFromLine(startLine);
    int endPos = GetLineEndPosition(endLine);

    if (endPos > length) {
        endPos = length;
    }
    if (startPos < 0 || endPos <= startPos) {
        _wxLogDebug("Invalid text range from Url...: startPos=%d, endPos=%d", startPos, endPos);
        return;
    }
    // 清除可视区域内所有旧的URL指示器

    SetIndicatorCurrent(INDIC_URL_HIGHLIGHT);
    IndicatorClearRange(startPos, endPos - startPos);
    SetIndicatorCurrent(INDIC_URL_UNDERLINE);
    IndicatorClearRange(startPos, endPos - startPos);

    // 获取需要搜索的文本内容（使用wxSTC原生方法获取UTF-8文本）
    wxString text_wx = GetTextRange(startPos, endPos);
    std::string text_utf8{ text_wx.ToUTF8() };
    const UChar* search_target = (const UChar*)text_utf8.c_str();
    const UChar* search_target_end = search_target + text_utf8.length();

    int search_start = 0;
    OnigRegion* region = onig_region_new();

    while (search_start < text_utf8.length()) {
        int r = onig_search(s_urlRegex, search_target, search_target_end,
            search_target + search_start, search_target_end,
            region, ONIG_OPTION_NONE);

        if (r >= 0 && region->num_regs > 0) {
            int match_start_byte_offset = region->beg[0];
            int match_end_byte_offset = region->end[0];
            int indicator_length = match_end_byte_offset - match_start_byte_offset;

            // 确保匹配长度有效
            if (indicator_length <= 0) {
                _wxLogDebug("Zero-length match detected at offset %d", match_start_byte_offset);
                search_start = match_end_byte_offset + 1;
                continue;
            }
            int indicator_start = startPos + match_start_byte_offset;
            SetIndicatorCurrent(INDIC_URL_HIGHLIGHT);
            // 找到匹配，应用指示器
            IndicatorFillRange(indicator_start, indicator_length);
            SetIndicatorCurrent(INDIC_URL_UNDERLINE);
            IndicatorFillRange(indicator_start, indicator_length);

            // 下一次从匹配结束位置开始搜索
            search_start = match_end_byte_offset;
        } else {
            if (r != ONIG_MISMATCH) {
                _wxLogError("Oniguruma search error: %d", r);
            }
            break; // 无匹配或到达文本末尾
        }
    }

    onig_region_free(region, 1);
    //   m_updatingIndicators = false;
}

void MySTC::UpdateNoteLinkIndicators() {
    int length = GetTextLength();
    if (length == 0) return;
    int totalLines = GetLineCount();
    int firstVis = GetFirstVisibleLine();
    int startLine = DocLineFromVisible(firstVis);
    int endLine = std::min(DocLineFromVisible(firstVis + LinesOnScreen()), totalLines - 1);

    int startPos = PositionFromLine(startLine);
    int endPos = GetLineEndPosition(endLine);
    if (endPos > length) {
        endPos = length;
    }
    if (startPos < 0 || endPos <= startPos) {
        return;
    }

    SetIndicatorCurrent(INDIC_NOTELINK_HIGHLIGHT);
    IndicatorClearRange(startPos, endPos - startPos);
    SetIndicatorCurrent(INDIC_NOTELINK_UNDERLINE);
    IndicatorClearRange(startPos, endPos - startPos);

    wxString text_wx = GetTextRange(startPos, endPos);
    std::string text_utf8 = WxStringToUtf8StdString(text_wx);
    auto links = NoteLinkHelper::ParseNoteLinks(text_utf8);
    for (const auto& link : links) {
        if (link.byteLength == 0) continue;
        int indicatorStart = startPos + static_cast<int>(link.byteStart);
        int indicatorLen = static_cast<int>(link.byteLength);
        SetIndicatorCurrent(INDIC_NOTELINK_HIGHLIGHT);
        IndicatorFillRange(indicatorStart, indicatorLen);
        SetIndicatorCurrent(INDIC_NOTELINK_UNDERLINE);
        IndicatorFillRange(indicatorStart, indicatorLen);
    }
}

void MySTC::UpdateColorIndicators() {
    if (!s_colorRegex) {
        _wxLogError("Color regex not initialized");
        return;
    }
    int length = GetTextLength();
    if (length == 0)return;
    int totalLines = GetLineCount();
    int firstVis = GetFirstVisibleLine();
    int startLine = DocLineFromVisible(firstVis);

    int endLine = std::min(DocLineFromVisible(firstVis + LinesOnScreen()), totalLines - 1);
    // 获取可见区域的范围
    int startPos = PositionFromLine(startLine);
    int endPos = GetLineEndPosition(endLine);

    if (endPos > length) {
        endPos = length;
    }
    if (startPos < 0 || endPos <= startPos) {
        _wxLogDebug("Invalid text range from Color: startPos=%d, endPos=%d", startPos, endPos);
        return;
    }
    // 清除可视区域内所有旧的URL指示器

    //SetIndicatorCurrent(INDIC_COLOR_UNDERLINE);
    //IndicatorClearRange(startPos, endPos - startPos);
    SetIndicatorCurrent(INDIC_COLOR_FULLBOX);
    IndicatorClearRange(startPos, endPos - startPos);
    SetIndicatorCurrent(INDIC_COLOR_TEXTFORE);
    IndicatorClearRange(startPos, endPos - startPos);

    // 获取需要搜索的文本内容（使用wxSTC原生方法获取UTF-8文本）
    wxString text_wx = GetTextRange(startPos, endPos);

    std::string text_utf8{ text_wx.ToUTF8() };
    const UChar* search_target = (const UChar*)text_utf8.c_str();
    const UChar* search_target_end = search_target + text_utf8.length();

    int search_start = 0;
    OnigRegion* region = onig_region_new();

    while (search_start < static_cast<int>(text_utf8.length())) {
        int r = onig_search(s_colorRegex, search_target, search_target_end, search_target + search_start, search_target_end, region, ONIG_OPTION_NONE);

        if (r >= 0 && region->num_regs > 0) {
            int match_start_byte = region->beg[0];
            int match_end_byte = region->end[0];
            int indicator_byte_len = match_end_byte - match_start_byte;
            if (indicator_byte_len <= 0) {
                _wxLogDebug("Zero-length match detected at byte offset %d", match_start_byte);
                search_start = match_end_byte + 1;
                continue;
            }
            int indicator_start = startPos + match_start_byte;
            if (indicator_start < startPos || indicator_start + indicator_byte_len > endPos) {
                wxLogWarning("Indicator range out of bounds: start=%d, length=%d", indicator_start, indicator_byte_len);
                search_start = match_end_byte + 1;
                continue;
            }
            wxString matchedColorCode = wxString::FromUTF8(text_utf8.data() + match_start_byte, indicator_byte_len);

            wxColour color;
            if (color.Set(matchedColorCode)) {
                auto colorValue = static_cast<int>(color.GetRGBA());
                // Scintilla 将 indicator value == 0 视为清除指示器，为 #00000000 赋予极低非零 Alpha 保活
                if (colorValue == 0) {
                    colorValue = 0x01000000;
                }

                SetIndicatorCurrent(INDIC_COLOR_FULLBOX);
                SetIndicatorValue(colorValue);
                IndicatorFillRange(indicator_start, indicator_byte_len);

                SetIndicatorCurrent(INDIC_COLOR_TEXTFORE);
                SetIndicatorValue(colorValue); // 设置不同的 value 可以防止同类型指示器粘连
                IndicatorFillRange(indicator_start, indicator_byte_len);
            }

            // 下一次从匹配结束位置开始搜索
            search_start = match_end_byte;
        } else {
            if (r != ONIG_MISMATCH) {
                _wxLogError("Oniguruma search error: %d", r);
            }
            break; // 无匹配或到达文本末尾
        }
    }

    onig_region_free(region, 1);
    //   m_updatingIndicators = false;
}

#define SCI_GETCHARACTERPOINTER 2520

void MySTC::UpdateCustomFolding() {
    int lineCount = GetLineCount();
    int docLen = GetTextLength();
    if (lineCount <= 0 || docLen <= 0) {
        m_hasCustomFolding = false;
        return;
    }

    const char* buf = reinterpret_cast<const char*>(SendMsg(SCI_GETCHARACTERPOINTER, 0, 0));
    if (!buf) {
        return;
    }
    const char* const end = buf + docLen;

    // 快路径预检：零拷贝线性扫描每行首个非空格字符，若整篇文档不存在 '>' 标题行，直接跳过数十万次窗口消息
    bool hasAnyTitle = false;
    {
        const char* p = buf;
        while (p < end) {
            while (p < end && *p == ' ') {
                ++p;
            }
            if (p < end && *p == '>') {
                hasAnyTitle = true;
                break;
            }
            // 快速跳至行尾（先定位 \n，再仅在当前行内查 \r，确保纯 \n 文件也是严格 O(N)）
            if (p < end && *p != '\n' && *p != '\r') {
                const char* nl = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
                size_t crSpan = nl ? static_cast<size_t>(nl - p) : static_cast<size_t>(end - p);
                const char* cr = static_cast<const char*>(memchr(p, '\r', crSpan));
                if (cr) {
                    p = cr;
                } else if (nl) {
                    p = nl;
                } else {
                    p = end;
                }
            }
            if (p < end) {
                if (*p == '\r') {
                    ++p;
                    if (p < end && *p == '\n') ++p;
                } else if (*p == '\n') {
                    ++p;
                }
            }
        }
    }

    if (!hasAnyTitle) {
        if (!m_hasCustomFolding) {
            return; // 文档原本就没有自定义折叠层级（如刚打开的纯文本大文件），0 次 SendMessage 直接返回
        }
        ShowLines(0, lineCount - 1);
        for (int i = 0; i < lineCount; ++i) {
            if (!GetFoldExpanded(i)) {
                SetFoldExpanded(i, true);
            }
            if (GetFoldLevel(i) != wxSTC_FOLDLEVELBASE) {
                SetFoldLevel(i, wxSTC_FOLDLEVELBASE);
            }
        }
        m_hasCustomFolding = false;
        return;
    }

    // 存在 '>' 标题行：在纯内存中一次性算完所有行的目标折叠级别，再最小化批量回写 Scintilla
    std::vector<int> targetLevels(static_cast<size_t>(lineCount), wxSTC_FOLDLEVELBASE);
    m_headerStack.clear();
    m_pendingEmptyLines.clear();

    const char* p = buf;
    for (int i = 0; i < lineCount; ++i) {
        int spaceCount = 0;
        bool isEmpty = true;
        bool curIsTitle = false;

        while (p < end && *p == ' ') {
            ++spaceCount;
            ++p;
        }
        if (p < end && *p != '\r' && *p != '\n') {
            isEmpty = false;
            if (*p == '>') {
                curIsTitle = true;
            }
        }
        // 推进到下一行起始位置（严格 O(N)）
        if (p < end && *p != '\n' && *p != '\r') {
            const char* nl = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
            size_t crSpan = nl ? static_cast<size_t>(nl - p) : static_cast<size_t>(end - p);
            const char* cr = static_cast<const char*>(memchr(p, '\r', crSpan));
            if (cr) {
                p = cr;
            } else if (nl) {
                p = nl;
            } else {
                p = end;
            }
        }
        if (p < end) {
            if (*p == '\r') {
                ++p;
                if (p < end && *p == '\n') ++p;
            } else if (*p == '\n') {
                ++p;
            }
        }

        if (isEmpty) {
            m_pendingEmptyLines.push_back(i);
            continue;
        }

        while (!m_headerStack.empty() && m_headerStack.back().depth >= spaceCount) {
            m_headerStack.pop_back();
        }

        int curLogicDepth = m_headerStack.empty() ? 0 : (m_headerStack.back().depth + 1);

        if (!m_headerStack.empty() && curLogicDepth > m_headerStack.back().depth) {
            int topRow = m_headerStack.back().line;
            targetLevels[static_cast<size_t>(topRow)] |= wxSTC_FOLDLEVELHEADERFLAG;
        }
        for (int lineIdx : m_pendingEmptyLines) {
            targetLevels[static_cast<size_t>(lineIdx)] = wxSTC_FOLDLEVELBASE + curLogicDepth;
        }
        m_pendingEmptyLines.clear();

        targetLevels[static_cast<size_t>(i)] = wxSTC_FOLDLEVELBASE + curLogicDepth;
        if (curIsTitle) {
            m_headerStack.push_back({ i, spaceCount });
        }
    }

    if (!m_hasCustomFolding) {
        // 初始状态全为 wxSTC_FOLDLEVELBASE，仅对有变化的少数行发 SetFoldLevel
        for (int i = 0; i < lineCount; ++i) {
            int lvl = targetLevels[static_cast<size_t>(i)];
            if (lvl != wxSTC_FOLDLEVELBASE) {
                SetFoldLevel(i, lvl);
            }
        }
    } else {
        for (int i = 0; i < lineCount; ++i) {
            int oldLvl = GetFoldLevel(i);
            int lvl = targetLevels[static_cast<size_t>(i)];
            if ((oldLvl & wxSTC_FOLDLEVELHEADERFLAG) && !(lvl & wxSTC_FOLDLEVELHEADERFLAG) && !GetFoldExpanded(i)) {
                ToggleFold(i);
            }
            if (oldLvl != lvl) {
                SetFoldLevel(i, lvl);
            }
        }
    }
    m_hasCustomFolding = true;
}

typedef struct {
    int cpMin; // 搜索的起始位置 (startPos)
    int cpMax; // 搜索的结束位置 (endPos)
} CharacterRange;

typedef struct {
    CharacterRange chrg;
    char* lpstrText;  // 要搜索的文本的 UTF-8 字节指针
    CharacterRange chrgFound; // 查找成功后，Scintilla 会将匹配项的范围填入这里
} TextToFind;

//#define SCI_SETMODEVENTMASK 2359
//#define SC_MOD_NONE 0
#define SCI_FINDTEXT 2150
#define SCI_INDICATORFILLRANGE 2504
#define SCI_POSITIONAFTER 2418
void MySTC::UpdateMatchesIndicator() {
    _wxLogDebug(L"%s [开始] 待测函数运行。", GetCurrentTimestampWithMs());
    _wxLogDebug(L"%s [开始] 待测函数运行。渲染技术%d", GetCurrentTimestampWithMs(), GetTechnology());
    //SendMsg(SCI_SETMODEVENTMASK, SC_MOD_NONE);
    int length = GetTextLength();
    if (length == 0)return;
    int totalLines = GetLineCount();
    int firstVis = GetFirstVisibleLine();
    int startLine = DocLineFromVisible(firstVis);
    int endLine = std::min(DocLineFromVisible(firstVis + LinesOnScreen()), totalLines - 1);
    // 获取可见区域的范围
    int startPos = PositionFromLine(startLine);
    int endPos = GetLineEndPosition(endLine);

    if (endPos > length) {
        endPos = length;
    }
    if (startPos < 0 || endPos <= startPos) {
        _wxLogDebug("Invalid text range from Matches: startPos=%d, endPos=%d", startPos, endPos);
        return;
    }
    // 清除可视区域内所有旧的指示器
    SetIndicatorCurrent(INDIC_MATCHES_HIGHLIGHT);
    IndicatorClearRange(startPos, endPos - startPos);

    int selStart = GetSelectionStart();
    int selEnd = GetSelectionEnd();
    if (selStart == selEnd || selEnd - selStart > 256 || LineFromPosition(selStart) != LineFromPosition(selEnd)) {
        return;
    }
    auto selectedText = GetSelectedText();

    if (selectedText.IsEmpty() || selectedText.Find('\n') != wxNOT_FOUND || selectedText.Find('\r') != wxNOT_FOUND || selectedText.Find(' ') != wxNOT_FOUND)return;
    wxScopedCharBuffer utf8Buffer = selectedText.ToUTF8();
    const char* searchBytes = utf8Buffer.data();
    int searchLen = utf8Buffer.length(); // 以字节计的长度

    int searchFlags = wxSTC_FIND_MATCHCASE | wxSTC_FIND_WHOLEWORD; //匹配大小写
    SetSearchFlags(searchFlags);
    int matchEnd = -1;

    TextToFind ttf = { 0 };
    ttf.chrg.cpMax = endPos; // 终点保持不变
    ttf.lpstrText = (char*)searchBytes;

    while (true) {
        ttf.chrg.cpMin = startPos;

        // SCI_FINDTEXT(wParam=flags, lParam=TextToFind* 结构体指针)
        int foundPos = SendMsg(SCI_FINDTEXT, searchFlags, (LPARAM)&ttf);

        if (foundPos == -1) {
            break;
        }

        int matchStart = ttf.chrgFound.cpMin;
        int matchEnd = ttf.chrgFound.cpMax;

        // 填充指示器
        SendMsg(SCI_INDICATORFILLRANGE, matchStart, matchEnd - matchStart);

        // 更新下一次搜索的起始位置
        startPos = matchEnd;

        if (matchStart == matchEnd) {
            startPos = SendMsg(SCI_POSITIONAFTER, matchEnd);
        }

        if (startPos >= endPos) {
            break;
        }
    }

    // HWND hwndSTC = (HWND)GetHandle();
    // // 使用 Win32 API 强制同步重绘
    // if (hwndSTC) {
    //     ::InvalidateRect(hwndSTC, NULL, TRUE);
    //     ::UpdateWindow(hwndSTC);
    // }
    _wxLogDebug(L"%s [结束] 待测函数运行。", GetCurrentTimestampWithMs());
}

void MySTC::ShowImagePreview(int x, int y, wxString& url) {
    const std::wstring urlWide = url.ToStdWstring();
    if (!FileUrlValidator::IsFileUrl(urlWide)) return;

    const auto& portableImagesFold = GetMyAppInstance()->GetPortableImageFold();
    const auto candidates = FileUrlValidator::ResolveLocalFileUrlCandidates(
        urlWide,
        portableImagesFold.ToStdWstring(),
        FileUrlValidator::ExtensionPolicy::ImagePreview);
    if (candidates.empty()) return;

    wxString finalPath;
    for (const auto& candidate : candidates) {
        wxString candidatePath(candidate);
        if (wxFileName::FileExists(candidatePath)) {
            finalPath = candidatePath;
            break;
        }
    }
    if (finalPath.IsEmpty()) return;

    if (!m_imagePreview) {
        m_imagePreview = new ImagePreviewPopup(this);
    }
    
    m_imagePreview->SetTarget(finalPath);
    _wxLogMessage(L"请求图片: %s", finalPath);
    m_imagePreview->RequestImage(finalPath);

    int screenX = x, screenY = y;
    ClientToScreen(&screenX, &screenY);
    m_imagePreview->SetPosition(wxPoint(screenX + 10, screenY + 10));
 }

void MySTC::UpdateRegionIndicators() {
    if (m_updatingCustomFolding) {
        UpdateCustomFolding();
        m_updatingCustomFolding = false;
    }
    UpdateUrlIndicators();
    UpdateNoteLinkIndicators();
    UpdateColorIndicators();
    if (m_mainFrame->m_showMatchesIndicator) UpdateMatchesIndicator();
    m_updatingIndicators = false;
    // UpdateExtensionIndicators(m_currentType);
}

void MySTC::GetStyleData(std::vector<uint32_t>& styles) {
    styles.clear();
    int endPos = GetTextLength();
    if (!m_hasCustomStyle || endPos <= 0) {
        return;
    }
    wxMemoryBuffer styledBuf = GetStyledText(0, endPos);
    const size_t expectedLen = static_cast<size_t>(endPos) * 2;
    int currentStyle = 0;
    if (styledBuf.GetDataLen() >= expectedLen) {
        const unsigned char* raw = static_cast<const unsigned char*>(styledBuf.GetData());
        for (int i = 0; i < endPos; ++i) {
            int nextStyle = raw[static_cast<size_t>(i) * 2 + 1];
            if (nextStyle != currentStyle) {
                styles.push_back(CompressStyleInfo(nextStyle, i));
                currentStyle = nextStyle;
            }
        }
    } else {
        for (int i = 0; i < endPos; ++i) {
            int nextStyle = GetStyleAt(i);
            if (nextStyle != currentStyle) {
                styles.push_back(CompressStyleInfo(nextStyle, i));
                currentStyle = nextStyle;
            }
        }
    }
    if (styles.empty()) {
        m_hasCustomStyle = false;
    }
}

void MySTC::SetStyleData(std::vector<uint32_t>& styles) {
    if (styles.empty()) return;
    int docLen = GetTextLength();
    if (docLen <= 0) return;
    m_hasCustomStyle = true;
    for (size_t i = 0; i < styles.size(); i++) {
        auto [style, position] = DecompressStyleInfo(styles[i]);
        if (position < 0 || position >= docLen) continue;
        int endPos = docLen;
        if (i + 1 < styles.size()) {
            auto [nextStyle, nextPosition] = DecompressStyleInfo(styles[i + 1]);
            if (nextPosition > position && nextPosition < docLen) {
                endPos = nextPosition;
            } else if (nextPosition <= position) {
                continue;
            }
        }
        int length = endPos - position;
        if (length > 0) {
            ApplyStyle(position, style, length);
        }
    }
}

void MySTC::ApplyStyle(int pos, int style, int length) {
    if (style != 0 && length > 0) {
        m_hasCustomStyle = true;
    }
    StartStyling(pos);
    SetStyling(length, style);
}

void MySTC::FindOutlineRanges(std::vector<OutlineRange>& ranges) {
    ranges.clear();
    int docLength = GetTextLength();
    if (!m_hasCustomStyle || docLength <= 0) return;
    wxMemoryBuffer styledBuf = GetStyledText(0, docLength);
    const size_t expectedLen = static_cast<size_t>(docLength) * 2;
    int currentStyle = -1;
    if (styledBuf.GetDataLen() >= expectedLen) {
        const unsigned char* raw = static_cast<const unsigned char*>(styledBuf.GetData());
        for (int i = 0; i < docLength; ++i) {
            int nextStyle = raw[static_cast<size_t>(i) * 2 + 1];
            if (nextStyle != currentStyle) {
                ranges.emplace_back(i, nextStyle);
                currentStyle = nextStyle;
            }
        }
    } else {
        for (int i = 0; i < docLength; ++i) {
            int nextStyle = GetStyleAt(i);
            if (nextStyle != currentStyle) {
                ranges.emplace_back(i, nextStyle);
                currentStyle = nextStyle;
            }
        }
    }
}

void MySTC::ExtractOutlineItems(const std::vector<OutlineRange>& ranges, std::vector<OutlineItem>& items) {
    items.clear();
    const int MAX_OUTLINE_LENGTH = 80; // 大纲标题的最大长度
    int docLength = GetTextLength();
    if (ranges.empty() || docLength == 0)return;
    for (int i = 0; i < ranges.size(); i++) {
        const OutlineRange& currentRangeInfo = ranges[i];
        int currentStyle = currentRangeInfo.styleId;
        if (currentStyle != STYLE_TITLE && currentStyle != STYLE_LEVEL1 && currentStyle != STYLE_LEVEL2) { continue; }

        int startPos = currentRangeInfo.position;
        int endPos;
        if (i + 1 < ranges.size()) {
            endPos = ranges[i + 1].position;
        } else {
            endPos = docLength;
        }
        if (startPos >= endPos)continue;

        wxString rawText = GetTextRange(startPos, endPos);
        wxArrayString lines = wxStringTokenize(rawText, '\n', wxTOKEN_RET_EMPTY_ALL);
        // 跟踪当前行在原始大纲块中的字节偏移量，用于重新计算文档位置
        int currentByteOffset = 0;

        // 遍历每一行文本
        for (wxString& line : lines) {
            // 计算当前行文本（包含尾部空白）的字节长度（用于更新偏移量）
            int lineByteLength = line.ToUTF8().length();

            // 提取有效内容并修剪
            wxString trimmedLine = line.Trim(true).Trim(false);

            if (!trimmedLine.IsEmpty()) {
                // 5. 格式化、截断和修饰
                wxString outputText = trimmedLine;
                if (outputText.length() > MAX_OUTLINE_LENGTH) {
                    // wxString::Left 截断是安全的（按字符）
                    outputText = outputText.Left(MAX_OUTLINE_LENGTH) + "...";
                }

                // 6. 应用前缀
                wxString prefix = "";
                if (currentStyle == STYLE_LEVEL1) {
                    prefix = "* ";
                } else if (currentStyle == STYLE_LEVEL2) {
                    prefix = "** ";
                }

                items.emplace_back(prefix + outputText, startPos + currentByteOffset);
            }

            // 8. 更新下一个子项的起始位置
            currentByteOffset += lineByteLength;

            // 跳过换行符
            // 注意：GetTextRange 返回的文本中，换行符占位符可能不同 (1-2 字节)。
            // 简单处理：如果原始块中该行后面还有内容，说明有换行符，至少跳过 1 字节（\n）
            if (startPos + currentByteOffset < endPos) {
                // 如果当前位置是 \r，跳过 \r
                if (GetCharAt(startPos + currentByteOffset) == '\r') {
                    currentByteOffset++;
                }
                // 如果当前位置是 \n，跳过 \n
                if (GetCharAt(startPos + currentByteOffset) == '\n') {
                    currentByteOffset++;
                }
            }
        }
    }
}

void MySTC::CustomLink(wxCommandEvent& event) {
    auto selected = GetSelectedText();
    int id = event.GetId() - MainFrame::MENU_CUSTOM_LINK_BASE;
    if (id < 0 || id >= static_cast<int>(kCustomLinkCount) || m_customLinks[id].id == 0) return;

    auto showCustomLinkError = [this](CustomLinkError err) {
        switch (err) {
        case CustomLinkError::EmptyTemplate:
            wxMessageBox(L"自定义链接模板不能为空。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::UnbalancedQuotes:
            wxMessageBox(L"自定义命令模板存在未闭合的引号，无法执行。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::EmptySelection:
            wxMessageBox(L"请先选中有效文本后再执行此自定义链接。", L"提示", wxOK | wxICON_INFORMATION, this);
            break;
        case CustomLinkError::ControlCharactersInSelection:
            wxMessageBox(L"选中文本包含换行符或控制字符，已阻止执行。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::ControlCharactersInUrl:
            wxMessageBox(L"生成的链接包含非法控制字符，已阻止打开。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::InvalidUrlScheme:
            wxMessageBox(L"仅允许打开 http:// 或 https:// 协议的链接。", L"安全提示", wxOK | wxICON_WARNING, this);
            break;
        case CustomLinkError::None:
        default:
            break;
        }
    };

    if (m_customLinks[id].id == 1) {
        wxString url;
        CustomLinkError err = CustomLinkError::None;
        if (!BuildCustomLinkUrlWx(m_customLinks[id].command, selected, url, err)) {
            showCustomLinkError(err);
            return;
        }
        wxLaunchDefaultBrowser(url);
    } else if (m_customLinks[id].id == 2) {
        std::vector<wxString> args;
        bool requiresConfirmation = false;
        CustomLinkError err = CustomLinkError::None;
        if (!BuildCustomCommandArgvWx(m_customLinks[id].command, selected, args, requiresConfirmation, err)) {
            showCustomLinkError(err);
            return;
        }
        if (requiresConfirmation) {
            int answer = wxMessageBox(
                wxString::Format(L"自定义命令将调用命令解释器 \"%s\"。\n请确认选中内容可信后再继续执行，是否继续？", args[0]),
                L"安全警告",
                wxYES_NO | wxNO_DEFAULT | wxICON_WARNING,
                this
            );
            if (answer != wxYES) {
                return;
            }
        }
        std::vector<std::wstring> wideArgs;
        wideArgs.reserve(args.size());
        for (const auto& arg : args) {
            wideArgs.push_back(arg.ToStdWstring());
        }
        std::vector<const wchar_t*> argv;
        argv.reserve(wideArgs.size() + 1);
        for (const auto& arg : wideArgs) {
            argv.push_back(arg.c_str());
        }
        argv.push_back(nullptr);
        wxExecute(argv.data());
    }
}

void MySTC::OnMouseMotion(wxMouseEvent& event) {
    event.Skip();
    wxPoint clientPt = event.GetPosition();
    int pos = PositionFromPoint(clientPt);
    bool ctrlPressed = event.ControlDown();
    // --- 1. 检查是否在有效的 URL 区域 ---
    if (IndicatorValueAt(INDIC_URL_HIGHLIGHT, pos) > 0) {
        if (pos >= GetTextLength()) {
            // 鼠标位置 pos 不在文件内容的末尾之后
            goto hide_preview;
        }
        int startPos = IndicatorStart(INDIC_URL_HIGHLIGHT, pos);
        // --- 2. 判断是否满足显示/切换条件 ---
        if (ctrlPressed) {
            if (m_lastHoverPos != startPos || (m_imagePreview && !m_imagePreview->IsShown())) {
                int endPos = IndicatorEnd(INDIC_URL_HIGHLIGHT, pos);
                wxString url = GetTextRange(startPos, endPos);

                m_lastHoverPos = startPos;
                ShowImagePreview(clientPt.x, clientPt.y, url);
                return;
            }
            return;
        } else {
            goto hide_preview;
        }
    }

    // --- 3. 隐藏预览的逻辑 ---
hide_preview:
    m_lastHoverPos = -1;
    if (m_imagePreview) {
        m_imagePreview->ClearTarget(); 
        if (m_imagePreview->IsShown()) {
            m_imagePreview->Hide();
        }
    }
}

void MySTC::OnMouseLeave(wxMouseEvent& event) {
    event.Skip();
    m_lastHoverPos = -1; 

    if (m_imagePreview) {
        m_imagePreview->ClearTarget(); 
        if (m_imagePreview->IsShown()) {
            m_imagePreview->Hide();
        }
    }
}

void MySTC::OnKeyDown2(wxKeyEvent& event) {
    if (m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
#ifdef __WXMSW__
        if (event.GetRawKeyCode() == VK_PROCESSKEY) {
            event.Skip();
            return;
        }
#endif
        int key = event.GetKeyCode();
        int mods = event.GetModifiers();
        if (mods == wxMOD_NONE) {
            if (key == WXK_DOWN) {
                m_wikiLinkPopup->MoveSelection(1);
                return;
            }
            if (key == WXK_UP) {
                m_wikiLinkPopup->MoveSelection(-1);
                return;
            }
            if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER || key == WXK_TAB) {
                wxString chosen = m_wikiLinkPopup->GetSelectedTitle();
                HideWikiLinkPopup();
                if (!chosen.IsEmpty()) {
                    AcceptWikiLinkSelection(chosen);
                }
                return;
            }
            if (key == WXK_ESCAPE) {
                HideWikiLinkPopup();
                return;
            }
        }
    }

    if (event.GetKeyCode() != WXK_CONTROL) {
        event.Skip(); // 不是 Ctrl 键，继续处理
        return;
    }

    wxPoint screenPt = wxGetMousePosition();
    wxPoint clientPt = ScreenToClient(screenPt);
    int pos = PositionFromPoint(clientPt);
    int x = clientPt.x;
    int y = clientPt.y;

    if (IndicatorValueAt(INDIC_URL_HIGHLIGHT, pos) > 0) {
        //鼠标位置 pos 不在文件内容的末尾之后
        if (pos >= GetTextLength()) {
            event.Skip();
            return;
        }
        int startPos = IndicatorStart(INDIC_URL_HIGHLIGHT, pos);
        if (m_lastHoverPos != startPos || (m_imagePreview && !m_imagePreview->IsShown())) {
            // 窗口已显示，但 URL 位置已变更，更新预览
            int endPos = IndicatorEnd(INDIC_URL_HIGHLIGHT, pos);
            wxString url = GetTextRange(startPos, endPos);
            m_lastHoverPos = startPos;
            ShowImagePreview(clientPt.x, clientPt.y, url);
        }
        event.Skip();
        return;
    }
    // 如果按下 Ctrl 但不在 URL 上，或者不是图片 URL，则不做任何事
    event.Skip();
}

void MySTC::OnKeyUp(wxKeyEvent& event) {
    //ctrl键抬起强制隐藏预览窗口
    if (event.GetKeyCode() == WXK_CONTROL) {
        if (m_imagePreview) {
            m_imagePreview->ClearTarget();
            if (m_imagePreview->IsShown()) {
                m_imagePreview->Hide();
            }
        }
        m_lastHoverPos = -1;
        event.Skip();
        return;
    }
    event.Skip();
}

void MySTC::OnKillFocus(wxFocusEvent& event) {
    if (m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
        wxPoint screenPt = wxGetMousePosition();
        if (!m_wikiLinkPopup->ContainsScreenPoint(screenPt)) {
            HideWikiLinkPopup();
        }
    }
    event.Skip();
}

void MySTC::HideWikiLinkPopup() {
    m_wikiLinkUpdatePending = false;
    if (m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
        m_wikiLinkPopup->Hide();
    }
}

void MySTC::ScheduleWikiLinkPopupUpdate() {
    if (m_wikiLinkUpdatePending || !m_wikiLinkPopup || !m_wikiLinkPopup->IsShown()) {
        return;
    }
    m_wikiLinkUpdatePending = true;
    CallAfter([this]() {
        m_wikiLinkUpdatePending = false;
        if (!IsBeingDeleted() && m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
            UpdateWikiLinkPopup(false);
        }
    });
}

bool MySTC::ApplyWikiLinkRenameInPlace(const wxString& oldTitle, const wxString& newTitle) {
    if (GetReadOnly() || oldTitle.IsEmpty() || newTitle.IsEmpty() || oldTitle == newTitle) {
        return false;
    }
    std::string oldTitleUtf8 = WxStringToUtf8StdString(oldTitle);
    std::string newTitleUtf8 = WxStringToUtf8StdString(newTitle);
    if (!NoteLinkHelper::IsSafeWikiLinkTitle(newTitleUtf8)) {
        return false;
    }

    wxString currentWx = GetValue();
    std::string currentUtf8 = WxStringToUtf8StdString(currentWx);
    auto rewritten = NoteLinkHelper::RewriteWikiLinksForRename(currentUtf8, oldTitleUtf8, newTitleUtf8);
    if (rewritten.replacementCount == 0 || rewritten.edits.empty()) {
        return false;
    }

    const bool wasModified = GetModify();
    const int savedPos = GetCurrentPos();
    const int savedAnchor = GetAnchor();
    const int savedFirstLine = GetFirstVisibleLine();

    std::vector<std::string> replacements;
    replacements.reserve(rewritten.edits.size());
    int64_t delta = 0;
    for (const auto& edit : rewritten.edits) {
        size_t newStart = static_cast<size_t>(static_cast<int64_t>(edit.byteStart) + delta);
        replacements.push_back(rewritten.content.substr(newStart, edit.newByteLen));
        delta += static_cast<int64_t>(edit.newByteLen) - static_cast<int64_t>(edit.oldByteLen);
    }

    HideWikiLinkPopup();
    if (!wasModified) {
        SetInitializingState(true);
    }
    BeginUndoAction();
    for (size_t idx = rewritten.edits.size(); idx > 0; --idx) {
        const auto& edit = rewritten.edits[idx - 1];
        const auto& replUtf8 = replacements[idx - 1];
        wxString replWx = wxString::FromUTF8(replUtf8.data(), replUtf8.size());
        SetTargetRange(static_cast<int>(edit.byteStart), static_cast<int>(edit.byteStart + edit.oldByteLen));
        ReplaceTarget(replWx);
    }
    EndUndoAction();

    if (!wasModified) {
        SetSavePoint();
        SetInitializingState(false);
    }

    int mappedPos = static_cast<int>(NoteLinkHelper::MapByteOffsetThroughEdits(
        static_cast<size_t>(std::max(0, savedPos)), rewritten.edits));
    int mappedAnchor = static_cast<int>(NoteLinkHelper::MapByteOffsetThroughEdits(
        static_cast<size_t>(std::max(0, savedAnchor)), rewritten.edits));
    SetSelection(mappedAnchor, mappedPos);
    SetFirstVisibleLine(savedFirstLine);
    UpdateNoteLinkIndicators();
    return true;
}

void MySTC::UpdateWikiLinkPopup(bool forceRefreshEntries) {
    if (GetReadOnly() || m_isInitializing || !m_mainFrame || !m_mainFrame->m_tree) {
        HideWikiLinkPopup();
        return;
    }

    int curPos = GetCurrentPos();
    int curLine = LineFromPosition(curPos);
    int lineStart = PositionFromLine(curLine);
    if (curPos < lineStart) {
        HideWikiLinkPopup();
        return;
    }

    wxString linePrefixWx = GetTextRange(lineStart, curPos);
    std::string linePrefixUtf8 = WxStringToUtf8StdString(linePrefixWx);
    auto trigger = NoteLinkHelper::FindWikiLinkAutocompleteQuery(linePrefixUtf8, linePrefixUtf8.size());
    if (!trigger.has_value()) {
        HideWikiLinkPopup();
        return;
    }

    if (!m_wikiLinkPopup) {
        m_wikiLinkPopup = new WikiLinkPopup(this, [this](const wxString& title) {
            AcceptWikiLinkSelection(title);
            SetFocus();
        });
    }

    if (forceRefreshEntries || !m_wikiLinkPopup->IsShown()) {
        auto entries = m_mainFrame->m_tree->CollectQuickSwitchEntries(50);
        m_wikiLinkPopup->SetEntries(std::move(entries));
    }

    if (!m_wikiLinkPopup->UpdateFilter(trigger->query)) {
        return;
    }

    wxPoint caretPt = PointFromPosition(curPos);
    int lineHeight = TextHeight(curLine);
    wxPoint screenPt = ClientToScreen(wxPoint(caretPt.x, caretPt.y + lineHeight + FromDIP(2)));

    wxSize popupSize = m_wikiLinkPopup->GetSize();
    int displayIdx = wxDisplay::GetFromWindow(this);
    wxRect displayRect = (displayIdx != wxNOT_FOUND)
        ? wxDisplay(displayIdx).GetClientArea()
        : wxGetClientDisplayRect();

    if (screenPt.y + popupSize.y > displayRect.GetBottom()) {
        wxPoint abovePt = ClientToScreen(wxPoint(caretPt.x, caretPt.y));
        screenPt.y = std::max(displayRect.GetTop(), abovePt.y - popupSize.y - FromDIP(2));
    }
    if (screenPt.x + popupSize.x > displayRect.GetRight()) {
        screenPt.x = std::max(displayRect.GetLeft(), displayRect.GetRight() - popupSize.x);
    }

    m_wikiLinkPopup->SetPosition(screenPt);
    if (!m_wikiLinkPopup->IsShown()) {
        m_wikiLinkPopup->Show();
    }
}

void MySTC::AcceptWikiLinkSelection(const wxString& noteTitle) {
    if (GetReadOnly() || noteTitle.IsEmpty()) {
        return;
    }

    int curPos = GetCurrentPos();
    int curLine = LineFromPosition(curPos);
    int lineStart = PositionFromLine(curLine);
    if (curPos < lineStart) {
        return;
    }

    wxString linePrefixWx = GetTextRange(lineStart, curPos);
    std::string linePrefixUtf8 = WxStringToUtf8StdString(linePrefixWx);
    auto trigger = NoteLinkHelper::FindWikiLinkAutocompleteQuery(linePrefixUtf8, linePrefixUtf8.size());
    if (!trigger.has_value()) {
        return;
    }

    int replaceStart = lineStart + static_cast<int>(trigger->openBracketOffset);
    int replaceEnd = curPos;
    // If closing "]]" already sits immediately after caret, consume it to avoid "[[Title]]]]"
    if (replaceEnd + 2 <= GetTextLength() &&
        GetCharAt(replaceEnd) == ']' && GetCharAt(replaceEnd + 1) == ']') {
        replaceEnd += 2;
    }

    wxString replacement = L"[[" + noteTitle + L"]]";
    std::string replUtf8 = WxStringToUtf8StdString(replacement);

    BeginUndoAction();
    SetTargetRange(replaceStart, replaceEnd);
    ReplaceTarget(replacement);
    GotoPos(replaceStart + static_cast<int>(replUtf8.size()));
    EndUndoAction();

    UpdateNoteLinkIndicators();
}

void MySTC::OnUpdatingTimer(wxTimerEvent& event) {
    m_updatingIndicators = true;
    m_updatingCustomFolding = true;
    UpdateRegionIndicators();
}

void MySTC::RemoveEmptyLines() {
    if (GetReadOnly()) return;
    int totalLines = GetLineCount();
    if (totalLines <= 0) {
        _wxLogDebug("Document is empty");
        return;
    }

    BeginUndoAction();
    // 从后向前遍历，避免行号偏移
    for (int line = totalLines - 1; line >= 0; line--) {
        int startPos = PositionFromLine(line);
        int endPos = GetLineEndPosition(line);
        int lineLength = GetLineLength(line); // 包含 EOL
        int contentLength = endPos - startPos; // 不含 EOL

        bool isEmpty = true;
        if (contentLength > 0) {
            wxString lineText = GetLine(line).Trim(true).Trim(false);
            isEmpty = lineText.IsEmpty();
        } else if (lineLength == 0 && line == totalLines - 1) {
            isEmpty = true;
        }

        if (isEmpty) {
            if (line == GetLineCount() - 1 && line > 0) {
                int prevEnd = GetLineEndPosition(line - 1);
                SetTargetStart(prevEnd);
                SetTargetEnd(endPos);
                ReplaceTarget(wxString());
            } else {
                GotoLine(line);
                LineDelete();
            }
        }
    }
    EndUndoAction();
}

void MySTC::TrimLines() {
    if (GetReadOnly()) return;
    const bool hasSelection = (GetSelectionStart() != GetSelectionEnd());
    const int startPos = hasSelection ? GetSelectionStart() : 0;
    const int endPos = hasSelection ? GetSelectionEnd() : GetTextLength();
    if (endPos <= startPos) return;

    wxString text = GetTextRange(startPos, endPos);
    const wxString eol = (text.Find("\r\n") != wxNOT_FOUND) ? L"\r\n" : L"\n";
    wxString normalized = text;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");

    wxArrayString lines = wxSplit(normalized, '\n', '\0');
    wxString result;
    result.Alloc(text.length());
    for (size_t i = 0; i < lines.GetCount(); ++i) {
        if (i > 0) result += eol;
        wxString line = lines[i];
        line.Trim(true).Trim(false);
        result += line;
    }

    if (result == text) return;
    BeginUndoAction();
    SetTargetRange(startPos, endPos);
    ReplaceTarget(result);
    if (hasSelection) {
        SetSelection(startPos, startPos + static_cast<int>(result.ToUTF8().length()));
    }
    EndUndoAction();
}

void MySTC::CollapseEmptyLines() {
    if (GetReadOnly()) return;
    const bool hasSelection = (GetSelectionStart() != GetSelectionEnd());
    const int startPos = hasSelection ? GetSelectionStart() : 0;
    const int endPos = hasSelection ? GetSelectionEnd() : GetTextLength();
    if (endPos <= startPos) return;

    wxString text = GetTextRange(startPos, endPos);
    const wxString eol = (text.Find("\r\n") != wxNOT_FOUND) ? L"\r\n" : L"\n";
    wxString normalized = text;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");

    wxArrayString lines = wxSplit(normalized, '\n', '\0');
    wxString result;
    result.Alloc(text.length());
    bool prevEmpty = false;
    bool firstOut = true;
    for (size_t i = 0; i < lines.GetCount(); ++i) {
        wxString check = lines[i];
        check.Trim(true).Trim(false);
        const bool isEmpty = check.IsEmpty();
        if (isEmpty && prevEmpty) {
            continue;
        }
        if (!firstOut) result += eol;
        result += isEmpty ? wxString() : lines[i];
        firstOut = false;
        prevEmpty = isEmpty;
    }

    if (result == text) return;
    BeginUndoAction();
    SetTargetRange(startPos, endPos);
    ReplaceTarget(result);
    if (hasSelection) {
        SetSelection(startPos, startPos + static_cast<int>(result.ToUTF8().length()));
    }
    EndUndoAction();
}

void MySTC::JoinLines() {
    if (GetReadOnly()) return;
    const bool hasSelection = (GetSelectionStart() != GetSelectionEnd());
    const int startPos = hasSelection ? GetSelectionStart() : 0;
    const int endPos = hasSelection ? GetSelectionEnd() : GetTextLength();
    if (endPos <= startPos) return;

    wxString text = GetTextRange(startPos, endPos);
    wxString normalized = text;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");

    auto isAsciiWord = [](wxUniChar c) -> bool {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    };

    wxArrayString lines = wxSplit(normalized, '\n', '\0');
    wxString result;
    result.Alloc(text.length());
    for (size_t i = 0; i < lines.GetCount(); ++i) {
        wxString line = lines[i];
        line.Trim(true).Trim(false);
        if (line.IsEmpty()) continue;
        if (!result.IsEmpty()) {
            wxUniChar lastCh = result.Last();
            wxUniChar firstCh = line[0];
            // 英文/数字衔接时自动补空格防粘连，中文直接无缝拼接
            if (isAsciiWord(lastCh) && isAsciiWord(firstCh)) {
                result += ' ';
            }
        }
        result += line;
    }

    if (result == text) return;
    BeginUndoAction();
    SetTargetRange(startPos, endPos);
    ReplaceTarget(result);
    if (hasSelection) {
        SetSelection(startPos, startPos + static_cast<int>(result.ToUTF8().length()));
    }
    EndUndoAction();
}

void MySTC::SwitchLine(bool up) {
    if (GetReadOnly()) return;
    int totalLines = GetLineCount();
    if (totalLines < 2) {
        return;
    }

    int currentLineNum = GetCurrentLine();
    int targetLineNum = up ? currentLineNum - 1 : currentLineNum + 1;

    if ((up && currentLineNum == 0) || (!up && currentLineNum == totalLines - 1)) {
        return;
    }
    int firstLine = up ? targetLineNum : currentLineNum;
    int secondLine = firstLine + 1;

    int firstStart = PositionFromLine(firstLine);
    int firstContentEnd = GetLineEndPosition(firstLine);
    int secondStart = PositionFromLine(secondLine);
    int secondContentEnd = GetLineEndPosition(secondLine);

    wxString firstText = GetTextRange(firstStart, firstContentEnd);
    wxString sep = GetTextRange(firstContentEnd, secondStart);
    wxString secondText = GetTextRange(secondStart, secondContentEnd);

    // 1. 记录光标在当前行内的字节偏移
    int cursorOffset = GetCurrentPos() - PositionFromLine(currentLineNum);
    int curContentLen = GetLineEndPosition(currentLineNum) - PositionFromLine(currentLineNum);
    if (cursorOffset > curContentLen) {
        cursorOffset = curContentLen;
    }

    // 2. 一次性交换两行正文并保留原始行分隔符（单步 Undo，不破坏 CRLF/LF）
    BeginUndoAction();
    SetTargetStart(firstStart);
    SetTargetEnd(secondContentEnd);
    ReplaceTarget(secondText + sep + firstText);
    EndUndoAction();

    // 3. 恢复光标位置
    int newCursorPos = PositionFromLine(targetLineNum) + cursorOffset;
    int newLineEnd = GetLineEndPosition(targetLineNum);
    if (newCursorPos > newLineEnd) {
        newCursorPos = newLineEnd;
    }
    GotoPos(newCursorPos);
}

void MySTC::InsertDateTime(int i) {
    if (GetReadOnly()) return;
    wxDateTime now = wxDateTime::Now();
    wxString str;
    if (i == 1) {
        str = now.Format("%y/%m/%d %H:%M");
    } else if (i == 2) {
        str = now.Format("%Y-%m-%d %H:%M:%S");
    } else {
        str = now.Format(L"%Y年%m月%d日 %H:%M:%S");
    }
    int curPos = GetCurrentPos();
    InsertText(curPos, str);
    GotoPos(curPos + static_cast<int>(str.ToUTF8().length()));
}

void MySTC::InsertSerials(wxArrayString& serials) {
    if (GetReadOnly() || serials.empty()) return;
    int selCount = GetSelections();
    if (selCount <= 0) return;
    struct CaretEntry {
        int pos;
        size_t serialIdx;
    };
    std::vector<CaretEntry> entries;
    entries.reserve(selCount);
    for (int i = 0; i < selCount; ++i) {
        entries.push_back({ GetSelectionNCaret(i), static_cast<size_t>(i) % serials.GetCount() });
    }
    std::stable_sort(entries.begin(), entries.end(), [](const CaretEntry& a, const CaretEntry& b) {
        return a.pos < b.pos;
    });
    BeginUndoAction();

    for (int i = selCount - 1; i >= 0; --i) {
        int pos = entries[i].pos;
        const wxString& textToInsert = serials.Item(entries[i].serialIdx);

        SetTargetStart(pos);
        SetTargetEnd(pos);
        ReplaceTarget(textToInsert);
    }
    ClearSelections();
    int currentTotalOffset = 0;

    // 计算新位置
    for (int i = 0; i < selCount; ++i) {
        const wxString& textToInsert = serials.Item(entries[i].serialIdx);
        int insertedByteLen = static_cast<int>(textToInsert.ToUTF8().length());
        int newPos = entries[i].pos + currentTotalOffset + insertedByteLen;
        if (i == 0) {
            SetSelection(newPos, newPos);
        } else {
            AddSelection(newPos, newPos);
        }
        currentTotalOffset += insertedByteLen;
    }

    EndUndoAction();
}

void MySTC::GetOutlineStyle(std::vector<OutlineItem>& items) {
    // 1. 查找大纲样式范围
    std::vector<OutlineRange> ranges;
    FindOutlineRanges(ranges);

    // 2. 根据范围提取并格式化大纲项目
    ExtractOutlineItems(ranges, items);
    m_mainFrame->m_outlineNeedUpdate = false;
}

void MySTC::SetStyleForSelected(wxCommandEvent& event) {
    if (GetReadOnly()) return;
    int styleId = event.GetId() - m_mainFrame->MENU_SET_STYLE_DEFAULT - 1 + STYLE_BOLD;
    int startPos = GetSelectionStart();
    int endPos = GetSelectionEnd();
    int length = endPos - startPos;
    if (length <= 0)return;
    m_styleModified = true;
    if (styleId == STYLE_BOLD - 1)styleId = 0;
    ApplyStyle(startPos, styleId, length);
    if (!m_isInitializing) {
        MarkCurrentNoteModified();
    }
}

void MySTC::UpdateSubStylesFont(const wxFont& contentFont, const wxString& englishFaceName) {
    int mainPointSize = contentFont.GetPointSize();
    int annotationPointSize = wxMax(1, (int)(mainPointSize * 0.75));
    // 行号字体与正文保持一致字号，贴近 Notepad++ 行号视觉效果
    StyleSetFont(wxSTC_STYLE_LINENUMBER, contentFont);
    if (!englishFaceName.IsEmpty()) {
        StyleSetFaceName(wxSTC_STYLE_LINENUMBER, englishFaceName);
    }
    wxFont subFont = contentFont;
    subFont.SetPointSize(annotationPointSize);
    StyleSetFont(wxSTC_EOLANNOTATION_BOXED, subFont);
    if (!englishFaceName.IsEmpty()) {
        StyleSetFaceName(wxSTC_EOLANNOTATION_BOXED, englishFaceName);
    }
}

void MySTC::UpdateLineNumberMarginWidth(bool force) {
    int lineCount = wxMax(1, GetLineCount());
    int digits = 1;
    for (int n = lineCount; n >= 10; n /= 10) {
        ++digits;
    }
    // 至少保留 2 位数字占位，并前置 "_" 留白，使宽度能随 DPI 和缩放比例同步自适应（Notepad++ 同款做法）
    int displayDigits = wxMax(digits, 2);
    if (!force && displayDigits == m_lastLineDigits) {
        return;
    }
    m_lastLineDigits = displayDigits;
    wxString sample = "_" + wxString(displayDigits, '9');
    SetMarginWidth(0, TextWidth(wxSTC_STYLE_LINENUMBER, sample));
}

void MySTC::ChangeEditorFont(const wxFont& rawFont) {
    if (!rawFont.IsOk()) {
        return;
    }
    wxFont cleanFont(wxFontInfo(rawFont.GetPointSize()).FaceName(rawFont.GetFaceName()));
    if (!cleanFont.IsOk()) {
        cleanFont = rawFont;
    }
    wxString englishFaceName = GetEnglishFontFaceName(rawFont);
    int fontPointSize = cleanFont.GetPointSize();
    wxString targetFaceName = englishFaceName.IsEmpty() ? cleanFont.GetFaceName() : englishFaceName;

    StyleSetFont(0, cleanFont);
    if (!targetFaceName.IsEmpty()) {
        StyleSetFaceName(0, targetFaceName);
    }
    ChangeAllStyleFont(fontPointSize, targetFaceName);
    UpdateSubStylesFont(cleanFont, targetFaceName);
    UpdateLineNumberMarginWidth(true);
}

void MySTC::MarkCurrentNoteModified() {
    if (GetReadOnly() || m_isInitializing || !m_mainFrame || !m_mainFrame->m_tree) {
        return;
    }
    auto item = m_mainFrame->m_tree->GetSelection();
    if (item.IsOk()) {
        auto name = m_mainFrame->m_tree->GetItemText(item);
        if (!name.EndsWith("*")) {
            name += "*";
            m_mainFrame->m_tree->SetItemText(item, name);
        }
    }
    m_mainFrame->ScheduleAutoSave();
}

void MySTC::ChangeAllStyleFont(int pointSize, const wxString& faceName) {
    for (int i = STYLE_BOLD; i < STYLE_LEVEL2 + 1; i++) {
        if (!faceName.IsEmpty()) {
            StyleSetFaceName(i, faceName);
        }
        StyleSetSize(i, pointSize);
    }
}

void MySTC::ChangeAllStyleForeground(wxColour& color) {
    for (int i : {STYLE_BOLD, STYLE_TITLE, STYLE_LEVEL1, STYLE_LEVEL2}) {
        StyleSetForeground(i, color);
    }
}

void MySTC::ChangeAllStyleBackground(wxColour& color) {
    for (int i : { STYLE_BOLD, STYLE_ITALICGREY, STYLE_RED, STYLE_BLUE, STYLE_TITLE, STYLE_LEVEL1, STYLE_LEVEL2}) {
        StyleSetBackground(i, color);
    }
}

void MySTC::ApplyTheme(bool isDark) {
    HWND hwndSTC = (HWND)GetHWND();
    if (hwndSTC) {
        ::SetWindowTheme(hwndSTC, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        ::SendMessageW(hwndSTC, WM_THEMECHANGED, 0, 0);
    }
    const EditorColorConfig editorColors = ReadEditorColorsFromConfig(isDark);
    wxColour bgColor = editorColors.background;
    wxColour fgColor = editorColors.foreground;
    wxColour marginBg = isDark ? ThemeColours::DarkBgSecondary : ThemeColours::LightBgSecondary;
    wxColour marginFg = isDark ? ThemeColours::DarkTextSecondary : ThemeColours::LightLineNumberFg;
    wxColour selBg = isDark ? ThemeColours::DarkSelection : ThemeColours::LightSelection;
    wxColour caretColor = GetInvertedColour(bgColor);

    SetBackgroundColour(bgColor);

    // 1. 设置默认样式并全量清空所有样式槽，确保没有任何槽位残留白色
    StyleSetBackground(wxSTC_STYLE_DEFAULT, bgColor);
    StyleSetForeground(wxSTC_STYLE_DEFAULT, fgColor);
    StyleClearAll();

    // 2. 遍历重设所有基础样式槽背景
    for (int i = 0; i <= wxSTC_STYLE_MAX; ++i) {
        StyleSetBackground(i, bgColor);
    }
    StyleSetBackground(0, bgColor);
    StyleSetForeground(0, fgColor);

    // 3. 显式清除任何闲置 Margin 与边缘间隙，彻底消灭行号与正文间的白线
    SetMarginWidth(1, 0);
    SetMarginWidth(3, 0);
    SetMarginWidth(4, 0);
    SetMarginLeft(0);
    SetMarginRight(0);
    SetEdgeMode(wxSTC_EDGE_NONE);
    SetEdgeColour(bgColor);

    // 4. 光标与选区
    SetCaretForeground(caretColor);
    SetSelBackground(true, selBg);
    SetCaretLineBackground(isDark ? wxColour(0x2A, 0x2D, 0x2E) : wxColour(0xE8, 0xF2, 0xFF));

    // 5. 行号边距 (Margin 0)
    StyleSetBackground(wxSTC_STYLE_LINENUMBER, marginBg);
    StyleSetForeground(wxSTC_STYLE_LINENUMBER, marginFg);

    // 6. 折叠边距 (Margin 2)：设置专用颜色，消除 Scintilla 默认灰白相间的斑驳点阵
    SetFoldMarginColour(true, marginBg);
    SetFoldMarginHiColour(true, marginBg);

    // 7. 折叠标记图标颜色
    wxColour foldMarkerColor = isDark ? wxColour(0x85, 0x85, 0x85) : wxColour(0x80, 0x80, 0x80);
    wxColour foldMarkerBorder = isDark ? wxColour(0x55, 0x55, 0x55) : wxColour(0xA0, 0xA0, 0xA0);
    MarkerDefine(wxSTC_MARKNUM_FOLDEROPEN, wxSTC_MARK_BOXMINUS, foldMarkerColor, foldMarkerBorder);
    MarkerDefine(wxSTC_MARKNUM_FOLDER, wxSTC_MARK_BOXPLUS, foldMarkerColor, foldMarkerBorder);
    MarkerDefine(wxSTC_MARKNUM_FOLDERSUB, wxSTC_MARK_VLINE, foldMarkerColor, foldMarkerBorder);
    MarkerDefine(wxSTC_MARKNUM_FOLDERTAIL, wxSTC_MARK_LCORNER, foldMarkerColor, foldMarkerBorder);
    MarkerDefine(wxSTC_MARKNUM_FOLDEREND, wxSTC_MARK_BOXPLUSCONNECTED, foldMarkerColor, foldMarkerBorder);
    MarkerDefine(wxSTC_MARKNUM_FOLDEROPENMID, wxSTC_MARK_BOXMINUSCONNECTED, foldMarkerColor, foldMarkerBorder);
    MarkerDefine(wxSTC_MARKNUM_FOLDERMIDTAIL, wxSTC_MARK_TCORNER, foldMarkerColor, foldMarkerBorder);

    // 8. 辅助样式（缩进导线与括号高亮）
    StyleSetForeground(wxSTC_STYLE_INDENTGUIDE, isDark ? wxColour(0x40, 0x40, 0x40) : wxColour(0xCC, 0xCC, 0xCC));
    StyleSetBackground(wxSTC_STYLE_INDENTGUIDE, bgColor);
    StyleSetForeground(wxSTC_STYLE_BRACELIGHT, isDark ? wxColour(0x00, 0xFF, 0x00) : wxColour(0x00, 0x00, 0xFF));
    StyleSetBackground(wxSTC_STYLE_BRACELIGHT, isDark ? wxColour(0x3E, 0x3E, 0x42) : wxColour(0xDF, 0xDF, 0xFF));

    // 9. 重新初始化自定义标记样式
    ChangeAllStyleBackground(bgColor);
    ChangeAllStyleForeground(fgColor);
    InitStyles();

    // 9.5 内部笔记链接指示器配色（与外部 URL 视觉区分并适配明暗主题）
    const wxColour noteLinkColor = isDark ? wxColour(0xB8, 0x92, 0xFF) : wxColour(0x6A, 0x3E, 0xA1);
    const wxColour noteLinkHover = isDark ? wxColour(0xD4, 0xBB, 0xFF) : wxColour(0x8A, 0x5C, 0xF5);
    IndicatorSetForeground(INDIC_NOTELINK_HIGHLIGHT, noteLinkColor);
    IndicatorSetHoverForeground(INDIC_NOTELINK_HIGHLIGHT, noteLinkHover);
    IndicatorSetForeground(INDIC_NOTELINK_UNDERLINE, noteLinkColor);
    IndicatorSetHoverForeground(INDIC_NOTELINK_UNDERLINE, noteLinkHover);
    if (m_wikiLinkPopup) {
        m_wikiLinkPopup->ApplyTheme(isDark);
    }

    // 9. 重新应用当前配置的字体
    wxFont contentFont = ReadFontFromConfig();
    ChangeEditorFont(contentFont);

    // 10. 计算行号宽度
    UpdateLineNumberMarginWidth(true);

    // 11. 若已加载文档，全文重着色并更新指示器
    if (GetTextLength() > 0) {
        Colourise(0, -1);
        UpdateRegionIndicators();
    }

    Refresh();
    Update();
}

MySTC::~MySTC() {
    if (m_updatingTimer) {
        if (m_updatingTimer->IsRunning()) {
            m_updatingTimer->Stop();
        }
        delete m_updatingTimer;
        m_updatingTimer = nullptr;
    }
    if (s_urlRegex) onig_free(s_urlRegex);
    if (s_colorRegex) onig_free(s_colorRegex);
    onig_end();
}

void MySTC::LoadContent(wxString& content, int state, std::vector<uint32_t>& styles) {
    bool readOnly = state & 1;
    int stateIcon = state >> 1;
    //根据图标判断
    if ((stateIcon & 0xF) == TREE_ICON_STYLE_LOCKED) readOnly = 1;
   
    SetReadOnly(0);
    SetInitializingState(true);
    HideWikiLinkPopup();
    //m_currentType = stateIcon;
    ClearAll();
    m_hasCustomStyle = false;
    m_hasCustomFolding = false;
    SetText(content);
    SetStyleData(styles);
    EmptyUndoBuffer();
    GotoPos(0);
    SetReadOnly(readOnly);
    SetSavePoint();
    m_styleModified = false;
    m_updatingCustomFolding = true;
    UpdateLineNumberMarginWidth(true);
    UpdateRegionIndicators();
    ++m_docRevision;
    SetInitializingState(false);
    initBind2();
}

void MySTC::initBind2() {
    if (m_updateUiBound) return;
    m_updateUiBound = true;
    Bind(wxEVT_STC_UPDATEUI, &MySTC::OnStcUpdateUI, this);
}

void MySTC::BeginBatchEdit() {
    if (m_batchEditDepth == 0) {
        m_batchTextModified = false;
        m_batchUiUpdatePending = false;
        Freeze();
        BeginUndoAction();
    }
    ++m_batchEditDepth;
}

void MySTC::EndBatchEdit() {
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
        if (m_mainFrame) {
            m_mainFrame->m_outlineNeedUpdate = true;
        }
        UpdateLineNumberMarginWidth(false);
        if (!m_isInitializing) {
            if (m_updatingTimer) {
                m_updatingTimer->Start(300, wxTIMER_ONE_SHOT);
            }
            if (!GetReadOnly() && GetModify()) {
                MarkCurrentNoteModified();
            }
        }
        UpdateStatusBarInfo();
        if (m_mainFrame && m_mainFrame->m_showMatchesIndicator) {
            UpdateMatchesIndicator();
        }
        m_suppressNextBatchUpdateUi = true;
        m_lastBatchUiRevision = m_docRevision;
        m_lastBatchUiSelStart = GetSelectionStart();
        m_lastBatchUiSelEnd = GetSelectionEnd();
    } else if (hadUiUpdate) {
        UpdateStatusBarInfo();
        if (m_mainFrame && m_mainFrame->m_showMatchesIndicator) {
            UpdateMatchesIndicator();
        }
        m_suppressNextBatchUpdateUi = true;
        m_lastBatchUiRevision = m_docRevision;
        m_lastBatchUiSelStart = GetSelectionStart();
        m_lastBatchUiSelEnd = GetSelectionEnd();
    }
}

void MySTC::UpdateStatusBarInfo() {
    if (!m_mainFrame) return;
    wxString statusText = wxString::Format(L"%d字节，%d行", GetTextLength(), GetLineCount());
    m_mainFrame->SetStatusText(statusText, 1);
    int selectionStart = GetSelectionStart();
    int selectionEnd = GetSelectionEnd();
    wxString statustext2 = wxString::Format(L"当前行：%d，列：%d", GetCurrentLine() + 1, GetColumn(GetCurrentPos()));
    if (selectionStart != selectionEnd) {
        int length = CountCharacters(selectionStart, selectionEnd);
        statustext2 += wxString::Format(L"，选中：%d字符", length);
    }
    m_mainFrame->SetStatusText(statustext2, 2);
}

void MySTC::OnStcUpdateUI(wxStyledTextEvent& event) {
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
    if (updatedFlags & (wxSTC_UPDATE_V_SCROLL | wxSTC_UPDATE_H_SCROLL)) {
        HideWikiLinkPopup();
    } else if ((updatedFlags & wxSTC_UPDATE_SELECTION) && m_wikiLinkPopup && m_wikiLinkPopup->IsShown()) {
        ScheduleWikiLinkPopupUpdate();
    }
    if (updatedFlags & wxSTC_UPDATE_V_SCROLL) {
        UpdateRegionIndicators();
    } else {
        if (m_mainFrame && m_mainFrame->m_showMatchesIndicator) UpdateMatchesIndicator();
    }
    UpdateStatusBarInfo();
    //UpdateMatchesIndicator();
    //event.Skip();
}

void MySTC::OnStcModified(wxStyledTextEvent& event) {
    int modType = event.GetModificationType();
    const bool isTextChange = (modType & (wxSTC_MOD_INSERTTEXT | wxSTC_MOD_DELETETEXT)) != 0;
    if (isTextChange) {
        ++m_docRevision;
    }
    if (m_batchEditDepth > 0) {
        if (isTextChange) {
            m_batchTextModified = true;
        }
        event.Skip();
        return;
    }
    if (m_mainFrame) {
        m_mainFrame->m_outlineNeedUpdate = true;
    }
    // 1. 只有文本内容发生变化时，才设置 m_updatingIndicators = true;
    //    SC_MOD_INSERTTEXT 和 SC_MOD_DELETETEXT 代表用户对文本的编辑。
    //    SC_MOD_CHANGESTYLE 和 SC_MOD_CHANGEINDICATOR 应该被忽略，因为它们是内部操作。
    if (isTextChange) {
        UpdateLineNumberMarginWidth(false);
        if (!m_isInitializing) {
            if (m_updatingTimer) {
                m_updatingTimer->Start(300, wxTIMER_ONE_SHOT);
            }
            // 只有在文本发生变化时才修改 TreeCtrl 节点名称并调度实时保存
            if (!GetReadOnly() && GetModify()) {
                MarkCurrentNoteModified();
            }
            ScheduleWikiLinkPopupUpdate();
        }
    }

    event.Skip();
}

void MySTC::OnStcPainted(wxStyledTextEvent& event) {
    if (m_updatingIndicators) {
        UpdateRegionIndicators();
    }
}

void MySTC::OnStcDwellStart(wxStyledTextEvent& event) {
    int pos = event.GetPosition();

    wxMouseState mouseState = wxGetMouseState();
    wxPoint clientPt(event.GetX(), event.GetY());

    if (pos == -1) {
        if (m_imagePreview && m_imagePreview->IsShown()) {
            m_imagePreview->Hide();
        }
        m_lastHoverPos = -1;
        return;
    }

    if (IndicatorValueAt(INDIC_COLOR_FULLBOX, pos) != 0) {
        auto colorValue = static_cast<unsigned int>(IndicatorValueAt(INDIC_COLOR_FULLBOX, pos));
        wxColour hoverColor;
        hoverColor.SetRGBA(colorValue);
        IndicatorSetAlpha(INDIC_COLOR_FULLBOX, hoverColor.Alpha());
        IndicatorSetHoverForeground(INDIC_COLOR_FULLBOX, hoverColor);
        wxColour foreground = GetInvertedColour(hoverColor);
        IndicatorSetHoverForeground(INDIC_COLOR_TEXTFORE, foreground);
    }
}

void MySTC::OnStcIndicatorReleased(wxStyledTextEvent& event) {
    int pos = event.GetPosition();
    wxMouseState mouseState = wxGetMouseState();
    //检查鼠标是否在 URL 指示器上，并且按下了 Ctrl 键
    if ((IndicatorValueAt(INDIC_URL_HIGHLIGHT, pos) > 0) && mouseState.ControlDown()) {
        int startPos = IndicatorStart(INDIC_URL_HIGHLIGHT, pos);
        int endPos = IndicatorEnd(INDIC_URL_HIGHLIGHT, pos);
        wxString url = GetTextRange(startPos, endPos);
        if (url.IsEmpty()) return;

        const std::wstring urlWide = url.ToStdWstring();
        if (FileUrlValidator::IsFileUrl(urlWide)) {
            const auto& portableImagesFold = GetMyAppInstance()->GetPortableImageFold();
            const auto candidates = FileUrlValidator::ResolveLocalFileUrlCandidates(
                urlWide,
                portableImagesFold.ToStdWstring(),
                FileUrlValidator::ExtensionPolicy::SafeOpen);

            wxString finalPath;
            for (const auto& candidate : candidates) {
                wxString candidatePath(candidate);
                if (wxFileName::FileExists(candidatePath)) {
                    finalPath = candidatePath;
                    break;
                }
            }

            if (!finalPath.IsEmpty()) {
                _wxLogMessage("打开本地文件: %s", finalPath);
                wxLaunchDefaultApplication(finalPath);
            } else {
                const auto reason = candidates.empty()
                    ? OperationFeedback::LinkFeedbackReason::FileBlocked
                    : OperationFeedback::LinkFeedbackReason::FileMissing;
                _wxLogMessage("已阻止或未找到本地文件链接: %s", url);
                if (m_mainFrame) {
                    m_mainFrame->SetStatusText(
                        wxString(OperationFeedback::FormatLinkFeedbackMessage(reason, urlWide)),
                        0);
                }
            }
            return;
        }

        if (FileUrlValidator::IsSafeWebUrl(urlWide)) {
            _wxLogMessage("URL clicked: %s", url);
            wxLaunchDefaultBrowser(url);
        } else {
            _wxLogMessage("已阻止不安全的链接协议: %s", url);
            if (m_mainFrame) {
                m_mainFrame->SetStatusText(
                    wxString(OperationFeedback::FormatLinkFeedbackMessage(
                        OperationFeedback::LinkFeedbackReason::UnsafeScheme, urlWide)),
                    0);
            }
        }
        return;
    }

    // 检查鼠标是否在内部笔记链接指示器上，并且按下了 Ctrl 键
    if ((IndicatorValueAt(INDIC_NOTELINK_HIGHLIGHT, pos) > 0) && mouseState.ControlDown()) {
        int startPos = IndicatorStart(INDIC_NOTELINK_HIGHLIGHT, pos);
        int endPos = IndicatorEnd(INDIC_NOTELINK_HIGHLIGHT, pos);
        wxString rawLink = GetTextRange(startPos, endPos);
        if (!rawLink.IsEmpty() && m_mainFrame) {
            m_mainFrame->NavigateToNoteLink(rawLink);
        }
    }
}

void MySTC::OnStcCharAdded(wxStyledTextEvent& event) {
    int const key = event.GetKey();
    /*_wxLogMessage("OnStcCharAdded: %d", key);
    _wxLogMessage("Current position: %d", GetStyleAt(GetCurrentPos()));*/
    switch (key) {
    case '\n':
    {
        int prevLine = GetCurrentLine() - 1;
        if (prevLine < 0) return;
        int prevLineStartPos = PositionFromLine(prevLine);
        int prevLineEndPos = GetLineEndPosition(prevLine);
        int posBefore = prevLineEndPos;
        char chBefore = GetCharAt(posBefore);
        for (; IsBlankChar(chBefore) && (posBefore > prevLineStartPos);) {
            posBefore = PositionBefore(posBefore);
            chBefore = GetCharAt(posBefore);
        }
        if (chBefore == '=') {
            wxCharBuffer line_utf8 = GetLineRaw(prevLine);
            char* p = line_utf8.data();
            char* end = p + strlen(p);
            for (; p < end && (*(end - 1) == '=' || IsBlankChar(*(end - 1))); --end) {}
            *end = '\0';
            auto isAsciiAlpha = [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
            };
            double dExprEval = 0.0;
            int exprErr = 1;
            while (p < end && exprErr) {
                // 跳过非 ASCII 字符（严格带 p < end 边界守卫）
                if ((*p & 0x80) != 0) {
                    while (p < end && (*p & 0x80) != 0) {
                        ++p;
                    }
                    continue;
                }
                dExprEval = te_interp(p, &exprErr);
                if (exprErr) {
                    // 求值失败时推进至下一个数字、运算符或函数名(ASCII 字母)起点
                    if (isAsciiAlpha(*p)) {
                        while (p < end && isAsciiAlpha(*p)) {
                            ++p;
                        }
                    } else {
                        ++p;
                    }
                    while (p < end && !(te_is_num(p) || te_is_op(p) || isAsciiAlpha(*p))) {
                        if ((*p & 0x80) != 0) {
                            while (p < end && (*p & 0x80) != 0) {
                                ++p;
                            }
                        } else {
                            ++p;
                        }
                    }
                }
            }
            if (!exprErr) {
                // 检查结果是否为整数
                double intpart = 0.0;
                double fracpart = modf(dExprEval, &intpart);
                wxString resultStr;
                if (fabs(fracpart) < 1.0e-15) { // 使用一个小的阈值来判断浮点数是否接近于整数(sin(pi)结果阈值范围）
                    resultStr.Printf("%.21G", intpart);
                } else {
                    resultStr.Printf("%.8G", dExprEval);
                }
                InsertText(posBefore + 1, resultStr);
            }
        }
        {//自动缩进
            int lineInd = GetLineIndentation(prevLine);
            if (lineInd > 0) {
                int currentLine = GetCurrentLine();
                SetLineIndentation(currentLine, lineInd);
                GotoPos(PositionFromLine(currentLine) + lineInd);
            }
        }
        return;
    }
    case '=':
    case '*':
    case '#':
    case '-':
    {
        char sepChar = static_cast<char>(key);
        int endPos = GetCurrentPos();
        if (endPos >= 4 && GetCharAt(endPos - 2) == sepChar && GetCharAt(endPos - 3) == sepChar && GetCharAt(endPos - 4) == sepChar && endPos - 4 == PositionFromLine(GetCurrentLine())) {
            CallAfter([this, endPos, sepChar] {
                if (GetReadOnly() || endPos > GetTextLength() || endPos < 4) return;
                if (GetCharAt(endPos - 1) != sepChar || GetCharAt(endPos - 2) != sepChar ||
                    GetCharAt(endPos - 3) != sepChar || GetCharAt(endPos - 4) != sepChar ||
                    endPos - 4 != PositionFromLine(LineFromPosition(endPos))) {
                    return;
                }
                const char* eol = (GetEOLMode() == wxSTC_EOL_CRLF) ? "\r\n" : ((GetEOLMode() == wxSTC_EOL_CR) ? "\r" : "\n");
                wxString fill = wxString(static_cast<size_t>(36), static_cast<wxUniChar>(sepChar)) + eol;
                BeginUndoAction();
                InsertText(endPos, fill);
                GotoPos(PositionFromLine(LineFromPosition(endPos) + 1));
                EndUndoAction();
            });
        }
        break;
    }
    case '[':
    {
        int curPos = GetCurrentPos();
        if (!GetReadOnly() && (!m_wikiLinkPopup || !m_wikiLinkPopup->IsShown()) &&
            curPos >= 2 && GetCharAt(curPos - 1) == '[' && GetCharAt(curPos - 2) == '[') {
            UpdateWikiLinkPopup(true);
        }
        return;
    }
    default:
        break;
    }
}

void MySTC::OnMarginClicked(wxStyledTextEvent& event) {
    if (event.GetMargin() == 2) {
        int lineClick = LineFromPosition(event.GetPosition());
        int levelClick = GetFoldLevel(lineClick);
        if ((levelClick & wxSTC_FOLDLEVELHEADERFLAG) > 0) {
            ToggleFold(lineClick);
        }
    }
}

void MySTC::OnSizeNew(wxSizeEvent& event) {
    HideWikiLinkPopup();
    OnSize(event);
    UpdateRegionIndicators();
}

void MySTC::OnStcZoom(wxStyledTextEvent& event) {
    // wxMessageBox("OnStcZoom事件");
    UpdateLineNumberMarginWidth(true);
    UpdateRegionIndicators();
    event.Skip();
}

void MySTC::OnContextMenu(wxCommandEvent& event) {
    wxMenu Menu;

    wxMenu* lineMenu = new wxMenu();
    wxMenu* insertMenu = new wxMenu();

    Menu.Append(MainFrame::MENU_UNDO, L"撤销\tCtrl-Z");
    Menu.Append(MainFrame::MENU_REDO, L"恢复\tCtrl-Y");
    Menu.AppendSeparator();
    Menu.Append(MainFrame::MENU_SELECTALL, L"全选\tCtrl-A");
    Menu.Append(MainFrame::MENU_CUT, L"剪切\tCtrl-X");
    Menu.Append(MainFrame::MENU_COPY, L"复制\tCtrl-C");
    Menu.Append(MainFrame::MENU_PASTE, L"粘贴\tCtrl-V");
    Menu.AppendSeparator();
    Menu.Append(MainFrame::MENU_COPY_ALL, L"复制全文\tCtrl-Shift-C");
    Menu.Append(MainFrame::MENU_REPLACE_PASTE, L"覆盖粘贴\tCtrl-Shift-V");
    Menu.Append(MainFrame::MENU_COPY_AS_TXT, L"复制为 TXT 文件\tCtrl-Shift-T");
    Menu.Append(MainFrame::MENU_COPY_AS_MD, L"复制为 MD 文件\tCtrl-Shift-M");
    Menu.Append(MainFrame::MENU_COPY_WIKILINK, L"复制双链 ([[标题]])");
    Menu.Append(MainFrame::MENU_COPY_NOTE_URI, L"复制笔记链接 (note://ID)");
    Menu.AppendSeparator();

    lineMenu->Append(MainFrame::MENU_LINE_UP, L"上移当前行\tCtrl-Shift-Up");
    lineMenu->Append(MainFrame::MENU_LINE_DOWN, L"下移当前行\tCtrl-Shift-Down");
    lineMenu->AppendSeparator();
    lineMenu->Append(MainFrame::MENU_REMOVE_EMPTYLINE, L"删除空行");
    lineMenu->Append(MainFrame::MENU_COLLAPSE_EMPTYLINE, L"合并连续空行");
    lineMenu->Append(MainFrame::MENU_TRIM_LINES, L"去除每行首尾空白");
    lineMenu->Append(MainFrame::MENU_JOIN_LINES, L"合并为单行");

    insertMenu->Append(MainFrame::MENU_INSERT_DATE_TIME1, L"日期和时间(短格式)");
    insertMenu->Append(MainFrame::MENU_INSERT_DATE_TIME2, L"日期和时间(长格式)");
    insertMenu->Append(MainFrame::MENU_INSERT_DATE_TIME3, L"日期和时间(中文日期)");
    //    insertMenu->Append(MainFrame::MENU_INSERT_SYMBOL, L"符号");
    Menu.AppendSubMenu(lineMenu, L"行操作");
    Menu.AppendSubMenu(insertMenu, L"插入");
    wxMenu* styleMenu = new wxMenu;
    styleMenu->Append(MainFrame::MENU_SET_STYLE_DEFAULT, L"清除格式", L"恢复默认格式");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_TITLE, L"标题", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_LEVEL1, L"大纲级别一", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_LEVEL2, L"大纲级别二", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_BOLD, L"粗体", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_ITALICGREY, L"不醒目标记", L"灰色斜体");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_RED, L"红色", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_BLUE, L"蓝色", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_YELLOW_BG, L"黄色背景", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_PINK_BG, L"洋红色背景", L"");
    styleMenu->Append(MainFrame::MENU_SET_STYLE_LIGHTBLUE_BG, L"浅蓝色背景", L"");
    Menu.AppendSubMenu(styleMenu, L"样式");

    for (size_t i = 0; i < kCustomLinkCount; ++i) {
        if (m_customLinks[i].id == 0) continue;
        Menu.Append(MainFrame::MENU_CUSTOM_LINK_BASE + static_cast<int>(i), m_customLinks[i].name);
    }

    PopupMenu(&Menu);

}

CompositeDropTarget::CompositeDropTarget(MySTC* stc) :wxDropTarget(), m_stc(stc) {
    wxDataObjectComposite* data = new wxDataObjectComposite();
    data->Add(new wxTextDataObject(), true);
    data->Add(new wxFileDataObject());
    SetDataObject(data);
}

bool CompositeDropTarget::OnDrop(wxCoord x, wxCoord y) {
    if (m_stc && m_stc->GetReadOnly()) {
        return false;
    }
    if (GetDataObject()->IsSupported(wxDF_UNICODETEXT) || GetDataObject()->IsSupported(wxDF_FILENAME)) {
        return true;
    }
    return false;
}

wxDragResult CompositeDropTarget::OnData(wxCoord x, wxCoord y, wxDragResult defResult) {
    if (!GetData()) return wxDragNone;

    wxDataObjectComposite* dataobjComp = static_cast<wxDataObjectComposite*>(GetDataObject());
    wxDataFormat format = dataobjComp->GetReceivedFormat();
    wxDataObject* dataobj = dataobjComp->GetObject(format);
    wxString textToInsert;

    bool isCtrlDown = wxGetKeyState(WXK_CONTROL);

    switch (format.GetType()) {
    case wxDF_TEXT:
    case wxDF_UNICODETEXT:
    {
        wxTextDataObject* textData = static_cast<wxTextDataObject*>(dataobj);
        textToInsert = textData->GetText();
        break;
    }
    case wxDF_FILENAME:
    {
        wxFileDataObject* fileData = static_cast<wxFileDataObject*>(dataobj);
        auto& files = fileData->GetFilenames();
        auto& portableImagesFold = GetMyAppInstance()->GetPortableImageFold();
        wxFileName targetDirFn;
        if (GetMyAppInstance()->GetPortableMode()) {
            targetDirFn = wxFileName::DirName(portableImagesFold);
        }
        textToInsert.Empty();

        for (const wxString& filePath : files) {
            wxFileName fn(filePath);
            wxString finalPath = filePath;

            if (GetMyAppInstance()->GetPortableMode()) {
                wxFileName currentDirFn;
                currentDirFn.AssignDir(fn.GetPath(wxPATH_GET_VOLUME));
                bool alreadyInTarget = (targetDirFn == currentDirFn);
                if (alreadyInTarget) {
                    finalPath = "./wxNotePadFiles/" + fn.GetFullName();
                } else if (isCtrlDown) {
                    if (!wxDirExists(portableImagesFold)) wxMkdir(portableImagesFold);
                    wxString nameOnly = fn.GetName();
                    wxFileName targetFn(portableImagesFold, fn.GetFullName());
                    int counter = 1;
                    //文件名冲突处理
                    while (targetFn.FileExists()) {
                        targetFn.SetName(wxString::Format("%s_%d", nameOnly, counter));
                        counter++;
                    }
                    if (wxCopyFile(filePath, targetFn.GetFullPath())) {
                        finalPath = L"./wxNotePadFiles/" + targetFn.GetFullName();
                    }
                }
            }
            wxString convertedPath = finalPath;
            convertedPath.Replace("\\", "/", true);
            convertedPath.Prepend("file://");
            convertedPath.Replace(" ", "%20", true);

            textToInsert += convertedPath;
            textToInsert += "\n";
        }
        break;
    }
    default:
        _wxLogMessage(L"拖放了不支持的格式 (%s)。", format.GetId());
        return wxDragNone;
    }

    // 4. 统一插入文本到 STC 控件
    if (!textToInsert.IsEmpty() && m_stc) {
        // 使用 OnDrop/OnData 传递进来的坐标 (x, y) 确定插入位置
        int position = m_stc->PositionFromPoint(wxPoint(x, y));
        int textLength = m_stc->GetTextLength();
        if (position < 0 || position > textLength) {
            position = textLength;
        }
        m_stc->InsertText(position, textToInsert);
        std::string text_utf8{ textToInsert.ToUTF8() };
        m_stc->GotoPos(position + text_utf8.length());

        return wxDragCopy;
    }

    return wxDragNone;
}

ImagePreviewPopup::ImagePreviewPopup(wxWindow* parent) : wxPopupWindow(parent, wxBORDER_SIMPLE) {
    wxConfigBase* config = wxConfigBase::Get();
    m_maxsize = config->ReadLong("Scintilla/ImagePreviewMaxSize", 500);
    if (m_maxsize < 50)m_maxsize = 50;
    m_bitmap = new wxStaticBitmap(this, wxID_ANY, wxNullBitmap);
    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_bitmap, 1, wxEXPAND | wxALL, 0); // 图片周围留一点边距
    SetSizerAndFit(sizer);
    m_expiryTimer.SetOwner(this);
    Bind(wxEVT_TIMER, &ImagePreviewPopup::OnTimer, this);
    Bind(wxEVT_THREAD, &ImagePreviewPopup::OnImageLoaded, this);
}

ImagePreviewPopup::~ImagePreviewPopup() {
    m_expiryTimer.Stop();
    if (m_aliveGuard) {
        std::unique_lock<std::mutex> lock(m_aliveGuard->mtx);
        m_aliveGuard->alive = false;
        m_aliveGuard->cv.wait(lock, [&]() { return m_aliveGuard->inFlight == 0; });
    }
}

void ImagePreviewPopup::RequestImage(const wxString& filePath) {
    if (!wxFileExists(filePath))return;
    m_targetPath = filePath;

    wxImage* cached = GetFromCache(filePath);
    if (cached && cached->IsOk() && cached->GetWidth() > 0) {
        _wxLogMessage(L"图片在缓存中: %s", filePath);
        m_bitmap->SetBitmap(wxBitmap(*cached));
        this->Layout();
        this->Fit();
        if (!this->IsShown()) this->Show();
        return;
    } else if (cached){
        _wxLogMessage(L"缓存图片失效了: %s", filePath);
        auto it = m_cacheMap.find(filePath);
        if (it != m_cacheMap.end()){
            m_cacheList.erase(it->second);
            m_cacheMap.erase(it);
        }
    }
    if (m_loadingPaths.count(filePath)) {
        _wxLogMessage(L"已经在请求缓存了，但尚未准备好: %s", filePath);
        return;
    }
    m_loadingPaths.insert(filePath);

    auto guard = m_aliveGuard;
    {
        std::lock_guard<std::mutex> lock(guard->mtx);
        if (!guard->alive) {
            m_loadingPaths.erase(filePath);
            return;
        }
        ++guard->inFlight;
    }
    int maxSize = m_maxsize;
    try {
        std::thread([this, guard, maxSize, filePath]() {
            wxImage image;
            wxThreadEvent* evt = nullptr;
            if (image.LoadFile(filePath)) {
                int w = image.GetWidth();
                int h = image.GetHeight();
                if (w > maxSize || h > maxSize) {
                    double scale = std::min((double)maxSize / w, (double)maxSize / h);
                    image.Rescale(wxMax(1, static_cast<int>(w * scale)), wxMax(1, static_cast<int>(h * scale)));
                }

                evt = new wxThreadEvent(wxEVT_THREAD, wxID_ANY);
                evt->SetPayload(image);
                evt->SetString(filePath);
            } else {
                evt = new wxThreadEvent(wxEVT_THREAD, wxID_ANY);
                evt->SetString(L"LOAD_FAILED:" + filePath);
            }
            std::lock_guard<std::mutex> lock(guard->mtx);
            if (guard->alive) {
                wxQueueEvent(this, evt);
            } else {
                delete evt;
            }
            if (--guard->inFlight == 0) {
                guard->cv.notify_all();
            }
        }).detach();
    } catch (...) {
        m_loadingPaths.erase(filePath);
        std::lock_guard<std::mutex> lock(guard->mtx);
        if (--guard->inFlight == 0) {
            guard->cv.notify_all();
        }
    }
}

void ImagePreviewPopup::OnImageLoaded(wxThreadEvent& event) {
    wxString loadedPath = event.GetString();
    if (loadedPath.StartsWith(L"LOAD_FAILED:")) {
        m_loadingPaths.erase(loadedPath.Mid(12));
        return;
    }
    m_loadingPaths.erase(loadedPath);

    wxImage img = event.GetPayload<wxImage>();
    
    if (img.IsOk()) {
        _wxLogMessage(L"图片读取完成并加入至缓存: %s", loadedPath);
        AddToCache(loadedPath, img);
    }
    if (img.IsOk() && loadedPath == m_targetPath && !m_targetPath.IsEmpty()) {
        wxBitmap bmp(img);
        m_bitmap->SetBitmap(bmp);
        this->Layout();
        this->Fit();
        if (!this->IsShown()) this->Show();
    }
}

void ImagePreviewPopup::AddToCache(const wxString& path, const wxImage& img) {
    if (!img.IsOk()){
        _wxLogMessage(L"bitmap无效: %s", path);
        return;
    }
    
    auto it = m_cacheMap.find(path);
    if (it != m_cacheMap.end()) {
        m_cacheList.erase(it->second);
        m_cacheMap.erase(it);
    }

    if (m_cacheList.size() >= MAX_CACHE_SIZE) {
        m_cacheMap.erase(m_cacheList.back().path);
        m_cacheList.pop_back();
    }

    m_cacheList.push_front({ path, img });
    m_cacheMap[path] = m_cacheList.begin();
    
    m_expiryTimer.Start(expiryTime, wxTIMER_ONE_SHOT);
}

wxImage* ImagePreviewPopup::GetFromCache(const wxString& path) {
    if (m_cacheMap.count(path)){
        auto it = m_cacheMap[path];
        if (it->bitmap.IsOk()){ 
            m_cacheList.splice(m_cacheList.begin(), m_cacheList, it);
            return &m_cacheList.front().bitmap;
        } else{
            _wxLogMessage(L"图片缓存失效: %s", path);
            m_cacheMap.erase(path);
            m_cacheList.erase(it);
        }
    }
    return nullptr;
}
