#include "pch.h"

#include "MySTC.h"
#include "EditorFoldingHelper.h"
#include "NoteLinkHelper.h"
#include "mainFrame.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"
#include "SVG_ICON.h"
#include <algorithm>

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

void MySTC::UpdateUrlIndicators() {
    if (!s_urlRegex) {
        _wxLogError("URL regex not initialized");
        return;
    }
    int length = GetTextLength();
    if (length == 0) return;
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
    if (length == 0) return;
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
    const std::string_view docView(buf, static_cast<size_t>(docLen));

    // 快路径预检：零拷贝线性扫描每行首个非空格字符，若整篇文档不存在 '>' 标题行，直接跳过数十万次窗口消息
    if (!EditorFoldingHelper::HasAnyCustomFoldTitle(docView)) {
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
    std::vector<int> targetLevels;
    EditorFoldingHelper::ComputeCustomFoldLevels(
        docView,
        lineCount,
        wxSTC_FOLDLEVELBASE,
        wxSTC_FOLDLEVELHEADERFLAG,
        m_headerStack,
        m_pendingEmptyLines,
        targetLevels);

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
    if (length == 0) return;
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

    if (selectedText.IsEmpty() || selectedText.Find('\n') != wxNOT_FOUND || selectedText.Find('\r') != wxNOT_FOUND || selectedText.Find(' ') != wxNOT_FOUND) return;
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

void MySTC::OnMarginClicked(wxStyledTextEvent& event) {
    if (event.GetMargin() == 2) {
        int lineClick = LineFromPosition(event.GetPosition());
        int levelClick = GetFoldLevel(lineClick);
        if ((levelClick & wxSTC_FOLDLEVELHEADERFLAG) > 0) {
            ToggleFold(lineClick);
        }
    }
}
