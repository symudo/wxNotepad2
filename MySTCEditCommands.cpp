#include "pch.h"

#include "MySTC.h"
#include "EditorTextTransformHelper.h"
#include "WikiLinkPopup.h"
#include "HelperCore.h"
#include "WxStringHelper.h"
#include <algorithm>
#include <cmath>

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
            wxCharBuffer lineRaw = GetLineRaw(line);
            std::string_view lineView = lineRaw.data()
                ? std::string_view(lineRaw.data(), lineRaw.length())
                : std::string_view{};
            isEmpty = EditorTextTransformHelper::IsLineBlank(lineView);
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
    const std::string textUtf8 = WxStringToUtf8StdString(text);
    const std::string resultUtf8 = EditorTextTransformHelper::TrimLines(textUtf8);

    if (resultUtf8 == textUtf8) return;
    wxString result = wxString::FromUTF8(resultUtf8.data(), resultUtf8.size());
    BeginUndoAction();
    SetTargetRange(startPos, endPos);
    ReplaceTarget(result);
    if (hasSelection) {
        SetSelection(startPos, startPos + static_cast<int>(resultUtf8.size()));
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
    const std::string textUtf8 = WxStringToUtf8StdString(text);
    const std::string resultUtf8 = EditorTextTransformHelper::CollapseEmptyLines(textUtf8);

    if (resultUtf8 == textUtf8) return;
    wxString result = wxString::FromUTF8(resultUtf8.data(), resultUtf8.size());
    BeginUndoAction();
    SetTargetRange(startPos, endPos);
    ReplaceTarget(result);
    if (hasSelection) {
        SetSelection(startPos, startPos + static_cast<int>(resultUtf8.size()));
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
    const std::string textUtf8 = WxStringToUtf8StdString(text);
    const std::string resultUtf8 = EditorTextTransformHelper::JoinLines(textUtf8);

    if (resultUtf8 == textUtf8) return;
    wxString result = wxString::FromUTF8(resultUtf8.data(), resultUtf8.size());
    BeginUndoAction();
    SetTargetRange(startPos, endPos);
    ReplaceTarget(result);
    if (hasSelection) {
        SetSelection(startPos, startPos + static_cast<int>(resultUtf8.size()));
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
        char chBefore = static_cast<char>(GetCharAt(posBefore));
        for (; IsBlankChar(chBefore) && (posBefore > prevLineStartPos);) {
            posBefore = PositionBefore(posBefore);
            chBefore = static_cast<char>(GetCharAt(posBefore));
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
