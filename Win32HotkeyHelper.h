#pragma once
#include <Windows.h>
#include <wx/accel.h>
#include <wx/defs.h>

// 将 wxAcceleratorEntry 的标志转换为 WinAPI 的 MOD_XXX
inline int ConvertWxFlagsToWinMods(int wxFlags) {
    int winMods = 0;
    if (wxFlags & wxACCEL_ALT) {
        winMods |= MOD_ALT;
    }
    if (wxFlags & wxACCEL_CTRL) {
        winMods |= MOD_CONTROL;
    }
    if (wxFlags & wxACCEL_SHIFT) {
        winMods |= MOD_SHIFT;
    }
    // 注意：MOD_WIN (Windows键) 不在标准的 wxACCEL_XXX 中，但可以根据需要添加
    return winMods;
}

//将 wxAcceleratorEntry 的键码转换为 WinAPI 的 VK_XXX
inline int ConvertWxKeyToWinVK(int wxKey) {
    // 处理 Fn 键
    if (wxKey >= WXK_F1 && wxKey <= WXK_F12) {
        return VK_F1 + (wxKey - WXK_F1);
    }

    // 处理字母键 (VK_A..VK_Z 与大写 ASCII 相同)
    if (wxKey >= 'A' && wxKey <= 'Z') {
        return wxKey;
    }
    if (wxKey >= 'a' && wxKey <= 'z') {
        return wxKey - 'a' + 'A';
    }

    // 处理主键盘数字键 ('0'..'9' 与 VK 相同)
    if (wxKey >= '0' && wxKey <= '9') {
        return wxKey;
    }

    // 处理常用功能键
    if (wxKey == WXK_SPACE) return VK_SPACE;
    if (wxKey == WXK_TAB) return VK_TAB;
    if (wxKey == WXK_RETURN) return VK_RETURN;
    if (wxKey == WXK_ESCAPE) return VK_ESCAPE;

    return 0; // 无法识别的键码返回 0
}
