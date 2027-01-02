#include "pch.h"

#include "MySTC.h"
#include "StyleCodec.h"
#include "mainFrame.h"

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
            const int nextPosition = DecompressStyleInfo(styles[i + 1]).second;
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
    const size_t MAX_OUTLINE_LENGTH = 80; // 大纲标题的最大长度
    int docLength = GetTextLength();
    if (ranges.empty() || docLength == 0) return;
    for (size_t i = 0; i < ranges.size(); i++) {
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
        if (startPos >= endPos) continue;

        wxString rawText = GetTextRange(startPos, endPos);
        wxArrayString lines = wxStringTokenize(rawText, '\n', wxTOKEN_RET_EMPTY_ALL);
        // 跟踪当前行在原始大纲块中的字节偏移量，用于重新计算文档位置
        int currentByteOffset = 0;

        // 遍历每一行文本
        for (wxString& line : lines) {
            // 计算当前行文本（包含尾部空白）的字节长度（用于更新偏移量）
            int lineByteLength = static_cast<int>(line.ToUTF8().length());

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
    if (length <= 0) return;
    m_styleModified = true;
    if (styleId == STYLE_BOLD - 1) styleId = 0;
    ApplyStyle(startPos, styleId, length);
    if (!m_isInitializing) {
        MarkCurrentNoteModified();
    }
}
