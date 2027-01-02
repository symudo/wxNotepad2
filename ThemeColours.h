#pragma once
#include <wx/colour.h>
#include "HelperCore.h"

namespace ThemeColours {
    inline const wxColour DarkBgBase(0x1E, 0x1E, 0x1E);          // #1E1E1E 主背景
    inline const wxColour DarkBgSecondary(0x25, 0x25, 0x26);     // #252526 工具栏/状态栏/行号背景
    inline const wxColour DarkTextPrimary(0xD4, 0xD4, 0xD4);     // #D4D4D4 主要文字
    inline const wxColour DarkTextSecondary(0x85, 0x85, 0x85);   // #858585 次要文字/行号文字
    inline const wxColour DarkSelection(0x26, 0x4F, 0x78);       // #264F78 编辑器选中底色
    inline const wxColour DarkCardHoverBg(0x2A, 0x2D, 0x2E);     // #2A2D2E 卡片悬停背景
    inline const wxColour DarkCardSelectedBg(0x23, 0x35, 0x47);  // #233547 卡片选中背景
    inline const wxColour DarkCardTitleHoverBg(0x22, 0x4D, 0x4C);// #224D4C 卡片标题悬停背景
    inline const wxColour DarkCardFocusRing(0x37, 0x94, 0xFF);   // #3794FF 卡片选中焦点框
    inline const wxColour DarkHighlightBg(0x61, 0x4A, 0x19);     // #614A19 搜索片段高亮背景
    inline const wxColour DarkHighlightFg(0xFF, 0xE5, 0x8F);     // #FFE58F 搜索片段高亮文字

    inline const wxColour LightBgBase(0xFF, 0xFF, 0xFF);         // #FFFFFF 主背景
    inline const wxColour LightBgSecondary(0xF0, 0xF0, 0xF0);    // #F0F0F0 工具栏/状态栏/行号背景
    inline const wxColour LightTextPrimary(0x00, 0x00, 0x00);    // #000000 主要文字
    inline const wxColour LightTextSecondary(0x66, 0x66, 0x66);  // #666666 次要文字
    inline const wxColour LightLineNumberFg(0x00, 0x80, 0x80);   // #008080 经典青绿行号文字
    inline const wxColour LightSelection(0xAD, 0xD6, 0xFF);      // 浅蓝选中底色
    inline const wxColour LightCardHoverBg(0xF3, 0xF7, 0xFA);    // #F3F7FA 卡片悬停背景
    inline const wxColour LightCardSelectedBg(0xE8, 0xF2, 0xFC); // #E8F2FC 卡片选中背景
    inline const wxColour LightCardTitleHoverBg(0x95, 0xD3, 0xA8);// #95D3A8 卡片标题悬停背景
    inline const wxColour LightCardFocusRing(0x00, 0x66, 0xCC);  // #0066CC 卡片选中焦点框
    inline const wxColour LightHighlightBg(0xFF, 0xEB, 0x7F);    // #FFEB7F 搜索片段高亮背景
    inline const wxColour LightHighlightFg(0x00, 0x00, 0x00);    // #000000 搜索片段高亮文字
}

inline bool IsDarkColour(const wxColour& colour) {
    return HelperCore::IsDarkRgb(colour.Red(), colour.Green(), colour.Blue());
}

inline wxColour GetInvertedColour(const wxColour& colour) {
    // 根据亮度选择前景色
    const HelperCore::RgbColor inverted = HelperCore::GetInvertedRgb(colour.Red(), colour.Green(), colour.Blue());
    return wxColour(inverted.r, inverted.g, inverted.b);
}
