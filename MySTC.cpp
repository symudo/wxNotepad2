#include "pch.h"

#include "MySTC.h"
#include "CompositeDropTarget.h"
#include "WikiLinkPopup.h"
#include "mainFrame.h"
#include "MyTreeCtrl.h"
#include "App.h"
#include "AppConfigHelper.h"
#include "CustomLinkHelper.h"
#include "HelperCore.h"
#include "StyleCodec.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"
#include "SVG_ICON.h"
#include <uxtheme.h>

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

void MySTC::OnUpdatingTimer(wxTimerEvent& event) {
    m_updatingIndicators = true;
    m_updatingCustomFolding = true;
    UpdateRegionIndicators();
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
