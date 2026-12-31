#pragma once
#include "MyTreeCtrl.h"
#include "wx/filename.h"
#include <array>
#include <set>
#include <wx/convauto.h>
#include <wx/dir.h>
#include <wx/file.h>
#include <wx/mstream.h>
#include <wx/string.h>
#include <Windows.h>
#include <ole2.h>
#include <ShlObj.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>
#include <wx/settings.h>
#include <wx/fileconf.h>
#include <wx/app.h>
#include "App.h"
#include "CustomLinkHelper.h"
#include <wx/iconbndl.h>

inline wxIconBundle LoadAppIconBundle() {
    wxIconBundle bundle;
    HINSTANCE hInst = wxGetInstance();
    for (int sz : { 16, 24, 32, 48, 64, 128, 256 }) {
        HICON hIcon = static_cast<HICON>(::LoadImageW(
            hInst, L"MAINICON", IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR));
        if (hIcon) {
            wxIcon ic;
            ic.CreateFromHICON(hIcon);
            if (ic.IsOk()) {
                bundle.AddIcon(ic);
            } else {
                ::DestroyIcon(hIcon);
            }
        }
    }
    return bundle;
}

inline bool IsWindowsSystemDarkMode() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    LSTATUS status = ::RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size
    );
    if (status == ERROR_SUCCESS) {
        return value == 0;
    }
    return wxSystemSettings::GetAppearance().IsDark();
}

inline void SetWindowDarkMode(HWND hwnd, bool isDark) {
    if (!hwnd) return;

    // 1. 设置 Windows 10/11 uxtheme 内部暗色支持与刷新
    enum PreferredAppMode {
        Default = 0,
        AllowDark = 1,
        ForceDark = 2,
        ForceLight = 3,
        Max = 4
    };
    HMODULE hUxtheme = ::GetModuleHandleW(L"uxtheme.dll");
    if (!hUxtheme) hUxtheme = ::LoadLibraryW(L"uxtheme.dll");
    if (hUxtheme) {
        // ordinal 135: SetPreferredAppMode (Win10 1903+)
        auto fnSetPreferredAppMode = reinterpret_cast<PreferredAppMode(WINAPI*)(PreferredAppMode)>(
            ::GetProcAddress(hUxtheme, MAKEINTRESOURCEA(135)));
        if (fnSetPreferredAppMode) {
            fnSetPreferredAppMode(isDark ? ForceDark : ForceLight);
        }
        // ordinal 133: AllowDarkModeForWindow (Win10 1809+)
        auto fnAllowDarkModeForWindow = reinterpret_cast<BOOL(WINAPI*)(HWND, BOOL)>(
            ::GetProcAddress(hUxtheme, MAKEINTRESOURCEA(133)));
        if (fnAllowDarkModeForWindow) {
            fnAllowDarkModeForWindow(hwnd, isDark ? TRUE : FALSE);
        }
        // ordinal 136: FlushMenuThemes
        auto fnFlushMenuThemes = reinterpret_cast<void(WINAPI*)()>(
            ::GetProcAddress(hUxtheme, MAKEINTRESOURCEA(136)));
        if (fnFlushMenuThemes) {
            fnFlushMenuThemes();
        }
    }

    // 2. 设置窗口主题为 DarkMode_Explorer
    ::SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);

    // 3. 设置 DWM 沉浸式暗色属性 (20: Win10 2004+ / Win11, 19: Win10 1903/1909)
    BOOL useDarkMode = isDark ? TRUE : FALSE;
    if (FAILED(::DwmSetWindowAttribute(hwnd, 20, &useDarkMode, sizeof(useDarkMode)))) {
        ::DwmSetWindowAttribute(hwnd, 19, &useDarkMode, sizeof(useDarkMode));
    }

    // 4. Windows 11 DWM 标题栏、文字及边框色彩直接设定，彻底消除文字黑块或白底残留
    constexpr DWORD DWMWA_BORDER_COLOR_ID = 34;
    constexpr DWORD DWMWA_CAPTION_COLOR_ID = 35;
    constexpr DWORD DWMWA_TEXT_COLOR_ID = 36;
    constexpr COLORREF DWM_COLOR_DEFAULT = 0xFFFFFFFE;

    if (isDark) {
        COLORREF captionColor = RGB(0x1E, 0x1E, 0x1E); // #1E1E1E 标题栏背景完全涂黑
        COLORREF textColor = RGB(0xD4, 0xD4, 0xD4);    // #D4D4D4 标题栏文字浅灰
        COLORREF borderColor = RGB(0x3E, 0x3E, 0x42);  // #3E3E42 窗口边框暗色
        ::DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR_ID, &captionColor, sizeof(captionColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR_ID, &textColor, sizeof(textColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR_ID, &borderColor, sizeof(borderColor));
    } else {
        COLORREF defaultColor = DWM_COLOR_DEFAULT;
        ::DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR_ID, &defaultColor, sizeof(defaultColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR_ID, &defaultColor, sizeof(defaultColor));
        ::DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR_ID, &defaultColor, sizeof(defaultColor));
    }

    // 5. 触发非客户区与系统主题完全重绘
    ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ::SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);
    ::SendMessageW(hwnd, WM_NCPAINT, 1, 0);
    ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

namespace ThemeColours {
    inline const wxColour DarkBgBase(0x1E, 0x1E, 0x1E);          // #1E1E1E 主背景
    inline const wxColour DarkBgSecondary(0x25, 0x25, 0x26);     // #252526 工具栏/状态栏/行号背景
    inline const wxColour DarkTextPrimary(0xD4, 0xD4, 0xD4);     // #D4D4D4 主要文字
    inline const wxColour DarkTextSecondary(0x85, 0x85, 0x85);   // #858585 次要文字/行号文字
    inline const wxColour DarkSelection(0x26, 0x4F, 0x78);       // #264F78 编辑器选中底色
    inline const wxColour DarkCaret(0xFF, 0xFF, 0xFF);           // 白色光标

    inline const wxColour LightBgBase(0xFF, 0xFF, 0xFF);         // #FFFFFF 主背景
    inline const wxColour LightBgSecondary(0xF0, 0xF0, 0xF0);    // #F0F0F0 工具栏/状态栏/行号背景
    inline const wxColour LightTextPrimary(0x00, 0x00, 0x00);    // #000000 主要文字
    inline const wxColour LightTextSecondary(0x66, 0x66, 0x66);  // #666666 次要文字
    inline const wxColour LightLineNumberFg(0x00, 0x80, 0x80);   // #008080 经典青绿行号文字
    inline const wxColour LightSelection(0xAD, 0xD6, 0xFF);      // 浅蓝选中底色
    inline const wxColour LightCaret(0x00, 0x00, 0x00);          // 黑色光标
}

#define MAX_PREVIEW_LEN 250 //预览最大长度;
#define MAX_PREVIEW_LINES 10 //预览最大行数;
#define MAX_PREVIEW_FETCH_LEN 1024 //数据库预览查询最大抓取字符数;
#define PREVIEW_STR_HELPER(x) #x
#define PREVIEW_STR(x) PREVIEW_STR_HELPER(x)
#define MAX_PREVIEW_FETCH_LEN_STR PREVIEW_STR(MAX_PREVIEW_FETCH_LEN)

static_assert(MAX_PREVIEW_FETCH_LEN >= MAX_PREVIEW_LEN + 1,
              "MAX_PREVIEW_FETCH_LEN must be at least MAX_PREVIEW_LEN + 1");

inline wxString CutStringForPreview(const wxString& str) {
    if (str.IsEmpty()) {
        return wxEmptyString;
    }
    if (str.Length() <= MAX_PREVIEW_LEN) {
        return str;
    }

    constexpr size_t limit = MAX_PREVIEW_LEN - 3;
    wxString result;
    result.reserve(MAX_PREVIEW_LEN);

    const size_t totalLen = str.Length();
    size_t pos = 0;
    size_t currentLen = 0;
    size_t lineCount = 0;
    bool hasMoreLines = false;

    while (pos <= totalLen && lineCount < MAX_PREVIEW_LINES) {
        const size_t nlPos = str.find('\n', pos);
        const bool foundNl = (nlPos != wxString::npos);
        const size_t lineLen = foundNl ? (nlPos - pos) : (totalLen - pos);

        const size_t sep = (lineCount > 0 ? 1 : 0);
        if (currentLen + lineLen + sep > limit) {
            if (currentLen + sep < limit) {
                const size_t remaining = limit - currentLen - sep;
                if (sep > 0) {
                    result += "\n";
                }
                result += str.Mid(pos, remaining);
            }
            result += "...";
            return result;
        }

        if (sep > 0) {
            result += "\n";
            currentLen++;
        }
        if (lineLen > 0) {
            result += str.Mid(pos, lineLen);
            currentLen += lineLen;
        }
        lineCount++;

        if (!foundNl) {
            break;
        }
        pos = nlPos + 1;
        if (lineCount == MAX_PREVIEW_LINES) {
            hasMoreLines = true;
        }
    }

    if (hasMoreLines) {
        result += "...";
    }

    return result;
}

inline bool IsDarkColour(const wxColour& colour) {
    double luminance = 0.299 * colour.Red() + 0.587 * colour.Green() + 0.114 * colour.Blue();
    return luminance < 128.0;
}

inline wxColour GetInvertedColour(const wxColour& colour) {
    // 根据亮度选择前景色
    if (IsDarkColour(colour)) {
        return wxColour(255, 255, 255); // 白色前景色
    } else {
        return wxColour(0, 0, 0); // 黑色前景色
    }
}

struct EditorColorConfig {
    bool useCustom = false;
    wxColour foreground;
    wxColour background;
};

inline EditorColorConfig ReadEditorColorsFromConfig(bool isDark) {
    EditorColorConfig result;
    const wxColour defaultFg = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;
    const wxColour defaultBg = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    result.foreground = defaultFg;
    result.background = defaultBg;

    auto App = static_cast<MyApp*>(wxTheApp);
    if (!App) {
        return result;
    }

    wxFileConfig config{ wxEmptyString, wxEmptyString, App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };

    bool useCustom = false;
    const bool hasUseCustom = config.Read("Scintilla/Colours/UseCustom", &useCustom);

    wxString fgStr;
    wxString bgStr;
    const bool hasFg = config.Read("Scintilla/Colours/Foreground", &fgStr);
    const bool hasBg = config.Read("Scintilla/Colours/Background", &bgStr);

    wxColour parsedFg;
    wxColour parsedBg;
    const bool fgOk = hasFg && parsedFg.Set(fgStr);
    const bool bgOk = hasBg && parsedBg.Set(bgStr);

    if (!hasUseCustom) {
        // 兼容旧配置：旧版在深色模式下也会写入默认的 #000000 / #FFFFFF，
        // 若缺少 UseCustom 且保存的颜色等于默认黑白，则视为未启用自定义颜色。
        const bool isLegacyDefaultFg = !fgOk || parsedFg == ThemeColours::LightTextPrimary;
        const bool isLegacyDefaultBg = !bgOk || parsedBg == ThemeColours::LightBgBase;
        useCustom = (fgOk || bgOk) && !(isLegacyDefaultFg && isLegacyDefaultBg);
    }

    result.useCustom = useCustom;
    if (useCustom) {
        result.foreground = fgOk ? parsedFg : defaultFg;
        result.background = bgOk ? parsedBg : defaultBg;
    }
    return result;
}
inline wxFont ReadFontFromConfig() {
    auto App = static_cast<MyApp*>(wxTheApp);
    wxFileConfig config{ wxEmptyString,wxEmptyString,App->GetConfigFilePath(), wxEmptyString, wxCONFIG_USE_LOCAL_FILE };
   
    config.SetPath("/Scintilla/Font");
    long pointSize = 10;
    config.Read("PointSize", &pointSize);
    if (pointSize <= 0) {
        pointSize = 10;
    }
    wxString faceName = wxEmptyString;
    config.Read("FaceName", &faceName);
    config.SetPath("/");

    wxFont font(pointSize, wxFONTFAMILY_DEFAULT, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL, false, faceName);
    if (!font.IsOk()) {
        font = wxFont(wxFontInfo(pointSize));
    }
    return font;
}

/* invalid default char for conversion */
inline unsigned te_is_num(const char* const pch) { return (pch && (*pch > 47) && (*pch < 58)); }

/* check for operator or special character. */
inline int te_is_op(const char* const expr) {
    if (!expr)
        return !0;
    switch (*expr) {
    case '\0':
    case '+':
    case '-':
    case '*':
    case -41:
    case '/':
    case ':':
    case -9:
    case '^':
    case '%':
    case '!':
    case '<':
    case '>':
    case '(':
    case ')':
    case ',':
    case ' ':
    case '\t':
    case '\n':
    case '\r':
        return !0;
    case '=':
        if (expr[1] == '=')
            return !0;
        break;
    case '&':
        if (expr[1] == '&')
            return !0;
        break;
    case '|':
        if (expr[1] == '|')
            return !0;
        break;
    default:
        break;
    }
    return 0;
}

inline bool IsBlankChar(const char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}
inline int isDelimiter(const char* p, int nBytes) {
    if (nBytes < 1) return 0;
    unsigned char c = (unsigned char)p[0];
    return (c == ' ' || c == '\r' || c == '\t' || c == '\n');
}

// 检查是否为有效的 UTF-8 字符开头
inline int isUtf8StartByte(unsigned char c) {
    return (c & 0xC0) != 0x80;
}

// 获取 UTF-8 字符的字节数
inline int utf8CharLen(const char* p, int nBytes) {
    if (nBytes == 0) return 0;
    unsigned char c = (unsigned char)p[0];
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0 && nBytes >= 2) return 2;
    if ((c & 0xF0) == 0xE0 && nBytes >= 3) return 3;
    if ((c & 0xF8) == 0xF0 && nBytes >= 4) return 4;
    return 1;
}

//SQL返回的时间字符串转换
inline wxString CovertToLocalTime(const char* timestamp) {
    if (!timestamp || timestamp[0] == '\0') {
        return wxEmptyString;
    }
    wxString timeStr = wxString::FromUTF8(timestamp);
    wxDateTime dt;
    if (dt.ParseDateTime(timeStr)) {
        dt.MakeFromTimezone(wxDateTime::UTC);
        return dt.Format("%Y-%m-%d %H:%M:%S");
    } else {
        return wxEmptyString;
    }
}

inline wxString SanitizeName(wxString str) {
    str.Trim(true);
    const wxChar charsToTrim[] = { ' ', '*', '\t', '\n', '\r', '\0' };
    while (!str.IsEmpty()) {
        wxChar lastChar = str.Last();
        bool shouldTrim = false;
        for (const wxChar c : charsToTrim) {
            if (c == '\0') break;
            if (lastChar == c) {
                shouldTrim = true;
                break;
            }
        }
        if (shouldTrim) {
            str.RemoveLast();
        } else {
            break;
        }
    }
    wxString result;
    result.reserve(str.length());

    for (size_t i = 0; i < str.length(); ++i) {
        wxChar c = str[i];
        if (c == ' ') {
            result += '_';
        } else if (c == '\t' || c == '\r' || c == '\n') {
            continue;
        } else {
            result += c;
        }
    }
    return result;
}

inline wxString SanitizeAndGetUniqueName(const wxString& basePath, const wxString& originalName, bool isFolder) {
    // 1. 清理文件名中的控制字符与 Windows 非法字符：\ / : * ? " < > |
    wxString cleanedName;
    cleanedName.reserve(originalName.length());
    for (size_t i = 0; i < originalName.length(); ++i) {
        wxUniChar ch = originalName[i];
        unsigned int code = ch.GetValue();
        if (code < 0x20 || code == 0x7F) {
            continue;
        }
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
            ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') {
            cleanedName += L'_';
        } else {
            cleanedName += ch;
        }
    }

    // 清理文件名首尾空白及末尾的点
    cleanedName.Trim(false);
    while (!cleanedName.IsEmpty()) {
        wxUniChar last = cleanedName.Last();
        if (last == L' ' || last == L'\t' || last == L'.') {
            cleanedName.RemoveLast();
        } else {
            break;
        }
    }

    // 如果清理后文件名为空，给一个默认名
    if (cleanedName.IsEmpty()) {
        cleanedName = L"未命名";
    }

    // 规避 Windows 保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9，含带扩展前缀如 CON.txt）
    wxString baseStem = cleanedName;
    int dotPos = baseStem.Find(L'.');
    if (dotPos != wxNOT_FOUND) {
        baseStem = baseStem.Left(dotPos);
    }
    wxString upperStem = baseStem.Upper();
    if (upperStem == L"CON" || upperStem == L"PRN" || upperStem == L"AUX" || upperStem == L"NUL" ||
        (upperStem.length() == 4 && (upperStem.StartsWith(L"COM") || upperStem.StartsWith(L"LPT")) &&
         upperStem[3] >= L'1' && upperStem[3] <= L'9')) {
        cleanedName += L"_";
    }

    // 2. 文件名去重
    wxString finalName = cleanedName;
    int counter = 1;
    bool exists = true;

    // 假设导出文件后缀名为 ".txt"
    while (exists) {
        // 构建完整的待检查路径
        // 注意：wxFileName 构造函数可以处理目录和文件名
        wxFileName checkFile(basePath, finalName, isFolder ? "" : "txt");
        if (isFolder) {
            exists = wxFileName::DirExists(checkFile.GetFullPath()) || wxFileName::FileExists(checkFile.GetFullPath());
        } else {
            exists = wxFileName::FileExists(checkFile.GetFullPath()) || wxFileName::DirExists(checkFile.GetFullPath());
        }

        if (exists) {
            // 如果文件存在，则重命名： originalName(1), originalName(2)...
            finalName = wxString::Format(L"%s(%d)", cleanedName, counter++);
        }
    }

    return finalName; // 返回不含后缀的最终文件名
}


//获取指定路径下所有txt以及包含它们的目录层级
struct PathInfo {
    wxString name;
    wxString fullpath;
    bool isDir;
    int depth;
    bool operator<(const PathInfo& other) const {
        if (this->fullpath != other.fullpath) {
            // 按路径组件逐段比较：将路径分隔符视为最小序数，保证 dir 及其子孙严格连续排在 dir1/dir-2 之前
            const size_t n1 = this->fullpath.length();
            const size_t n2 = other.fullpath.length();
            const size_t minLen = std::min(n1, n2);
            for (size_t i = 0; i < minLen; ++i) {
                wxUniChar c1 = this->fullpath[i];
                wxUniChar c2 = other.fullpath[i];
                int k1 = (c1 == L'\\' || c1 == L'/') ? -1 : static_cast<int>(c1.GetValue());
                int k2 = (c2 == L'\\' || c2 == L'/') ? -1 : static_cast<int>(c2.GetValue());
                if (k1 != k2) {
                    return k1 < k2;
                }
            }
            return n1 < n2;
        }
        return this->isDir > other.isDir;
    }
};

inline std::set<PathInfo> GetTextFilesAndDirs(const wxString& path, int& maxDepth) {
    std::set<PathInfo> result;
    wxDir dir(path);
    maxDepth = 0;
    if (!dir.IsOpened()) return result;

    wxFileName basePath(path);
    basePath.MakeAbsolute();
    wxString basePathWithSep = basePath.GetPathWithSep();

    wxArrayString allFiles;
    dir.GetAllFiles(path, &allFiles, "*.txt", wxDIR_DEFAULT);
    dir.GetAllFiles(path, &allFiles, "*.md", wxDIR_DEFAULT);

    for (const wxString& fullFilePath : allFiles) {
        wxFileName file(fullFilePath);
        wxFileName relativeFile(file);
        relativeFile.MakeRelativeTo(basePathWithSep);
        wxString relativePathStr = relativeFile.GetFullPath();
        wxArrayString dirs = relativeFile.GetDirs();

        // --- 1. 提取并添加所有父文件夹信息 ---
        wxString currentRelativePath = wxEmptyString;

        for (size_t i = 0; i < dirs.GetCount(); ++i) {
            // 拼接文件夹的相对路径，不带末尾分隔符
            if (!currentRelativePath.IsEmpty()) {
                currentRelativePath += wxFileName::GetPathSeparator();
            }
            currentRelativePath += dirs[i]; // 示例: "a", 然后 "a/b"

            // 深度从 1 开始
            int dirDepth = i + 1;
            result.insert({ dirs[i], currentRelativePath, true, dirDepth });
        }

        // --- 2. 添加文件信息 ---
        // 文件深度等于其所在目录的深度 + 1 (例如 /a/b/c.txt 深度为 3)
        int fileDepth = dirs.GetCount() + 1;
        maxDepth = wxMax(maxDepth, fileDepth);

        // 文件 fullpath 是完整的相对路径 (不以分隔符结尾)
        result.insert({ file.GetFullName(), relativePathStr, false, fileDepth });
    }

    return result;
}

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

//字符串replace
inline wxString ReplaceFirstOccurrence(const wxString& input, const wxString& searchStr, const wxString& replaceStr) {
    wxString result = input;
    if (searchStr.IsEmpty() || replaceStr.IsEmpty())return result;
    size_t pos = result.find(searchStr);
    if (pos == wxString::npos)return result;
    result.Replace(searchStr, replaceStr, false);
    return result;
}

inline std::string WxStringToUtf8StdString(const wxString& input) {
    wxScopedCharBuffer utf8 = input.ToUTF8();
    if (!utf8.data() || utf8.length() == 0) {
        return {};
    }
    return std::string(utf8.data(), utf8.length());
}

inline wxString PercentEncodeUrlComponent(const wxString& input) {
    std::string encoded = PercentEncodeUtf8(WxStringToUtf8StdString(input));
    return wxString::FromUTF8(encoded.data(), encoded.size());
}

inline bool BuildCustomLinkUrlWx(
    const wxString& urlTemplate,
    const wxString& selected,
    wxString& outUrl,
    CustomLinkError& outError
) {
    std::string urlUtf8;
    if (!BuildCustomLinkUrl(
            WxStringToUtf8StdString(urlTemplate),
            WxStringToUtf8StdString(selected),
            urlUtf8,
            outError)) {
        outUrl.Clear();
        return false;
    }
    outUrl = wxString::FromUTF8(urlUtf8.data(), urlUtf8.size());
    return true;
}

inline bool BuildCustomCommandArgvWx(
    const wxString& commandTemplate,
    const wxString& selected,
    std::vector<wxString>& outArgv,
    bool& outRequiresConfirmation,
    CustomLinkError& outError
) {
    outArgv.clear();
    std::vector<std::string> argvUtf8;
    if (!BuildCustomCommandArgv(
            WxStringToUtf8StdString(commandTemplate),
            WxStringToUtf8StdString(selected),
            argvUtf8,
            outRequiresConfirmation,
            outError)) {
        return false;
    }
    outArgv.reserve(argvUtf8.size());
    for (const auto& arg : argvUtf8) {
        outArgv.push_back(wxString::FromUTF8(arg.data(), arg.size()));
    }
    return true;
}

#include <chrono>
#include <iomanip>
#include <sstream>

// 辅助函数：获取当前时间并格式化为 "HH:MM:SS.mmm" 字符串
//使用：_wxLogDebug(wxT("%s [开始] 待测函数运行。"), GetCurrentTimestampWithMs());
inline wxString GetCurrentTimestampWithMs() {
    // 1. 获取当前时间点
    auto now = std::chrono::high_resolution_clock::now();

    // 2. 将其转换为 std::time_t 以便格式化日期和秒
    // 注意：high_resolution_clock 不一定能直接转 time_t，这里我们通过 system_clock 来桥接，
    // 但精确的毫秒或微秒部分我们直接计算。
    auto time_point = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(time_point.time_since_epoch()) % 1000;

    auto timer = std::chrono::system_clock::to_time_t(time_point);
    std::tm bt = *std::localtime(&timer);

    // 3. 格式化并拼接
    std::ostringstream oss;
    oss << std::put_time(&bt, "%H:%M:%S") // 标准时分秒
        << '.'
        << std::setfill('0') << std::setw(3) << ms.count(); // 毫秒部分

    // 4. 返回 wxString
    return wxString::FromUTF8(oss.str().c_str());
}

// 样式与位置压缩/解压（V2：高 4bit 样式 + 低 28bit 位置，支持最大 256MB 笔记无截断；并向后兼容旧版 16bit V1 格式）
constexpr INT32 STYLE_BLOB_V2_MAGIC = -2;

inline uint32_t CompressStyleInfo(int style, int pos) {
    int mappedStyle = (style == 0) ? 0 : (style - 39);
    uint32_t highStyle = (static_cast<uint32_t>(mappedStyle) & 0x0Fu) << 28;
    uint32_t lowPos = static_cast<uint32_t>(pos < 0 ? 0 : pos) & 0x0FFFFFFFu;
    return highStyle | lowPos;
}

inline std::pair<int, int> DecompressStyleInfo(uint32_t compressed) {
    int pos = static_cast<int>(compressed & 0x0FFFFFFFu);
    int mappedStyle = static_cast<int>(compressed >> 28);
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

inline std::pair<int, int> DecompressStyleInfoV1(UINT16 compressed) {
    int pos = compressed & 0x0FFF;
    int mappedStyle = compressed >> 12;
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

inline std::vector<unsigned char> EncodeStyleBlob(const std::vector<uint32_t>& styleData) {
    const INT32 elementCount = static_cast<INT32>(styleData.size());
    if (elementCount == 0) {
        return {};
    }
    // V2 格式：[INT32 magic=-2][INT32 elementCount][uint32_t * elementCount]
    const INT32 magic = STYLE_BLOB_V2_MAGIC;
    const size_t totalBytes = sizeof(INT32) * 2 + styleData.size() * sizeof(uint32_t);
    std::vector<unsigned char> buffer(totalBytes);
    std::memcpy(buffer.data(), &magic, sizeof(INT32));
    std::memcpy(buffer.data() + sizeof(INT32), &elementCount, sizeof(INT32));
    std::memcpy(buffer.data() + sizeof(INT32) * 2, styleData.data(), styleData.size() * sizeof(uint32_t));
    return buffer;
}

inline void DecodeStyleBlob(const void* blobData, size_t totalBytes, std::vector<uint32_t>& styleData) {
    styleData.clear();
    if (!blobData || totalBytes < sizeof(INT32)) {
        return;
    }
    const unsigned char* bytes = static_cast<const unsigned char*>(blobData);
    INT32 header = 0;
    std::memcpy(&header, bytes, sizeof(INT32));
    if (header == STYLE_BLOB_V2_MAGIC && totalBytes >= sizeof(INT32) * 2) {
        INT32 elementCount = 0;
        std::memcpy(&elementCount, bytes + sizeof(INT32), sizeof(INT32));
        const size_t payloadBytes = totalBytes - sizeof(INT32) * 2;
        if (elementCount > 0 && static_cast<size_t>(elementCount) * sizeof(uint32_t) <= payloadBytes) {
            styleData.resize(static_cast<size_t>(elementCount));
            std::memcpy(styleData.data(), bytes + sizeof(INT32) * 2, static_cast<size_t>(elementCount) * sizeof(uint32_t));
        }
    } else if (header > 0) {
        // 向后兼容旧版 16-bit V1 STYLEDATA 格式
        const INT32 elementCount = header;
        const size_t payloadBytes = totalBytes - sizeof(INT32);
        if (static_cast<size_t>(elementCount) * sizeof(UINT16) <= payloadBytes) {
            std::vector<UINT16> legacyData(static_cast<size_t>(elementCount));
            std::memcpy(legacyData.data(), bytes + sizeof(INT32), static_cast<size_t>(elementCount) * sizeof(UINT16));
            styleData.reserve(static_cast<size_t>(elementCount));
            for (UINT16 entry : legacyData) {
                auto [st, pos] = DecompressStyleInfoV1(entry);
                styleData.push_back(CompressStyleInfo(st, pos));
            }
        }
    }
}

inline std::string ChangeSVGColor(const char* svgStr, const char* oldColor, const char* newColor) {
    if (!svgStr) return {};
    std::string result(svgStr);
    if (!oldColor || !newColor || *oldColor == '\0') return result;

    const size_t oldLen = std::strlen(oldColor);
    const size_t newLen = std::strlen(newColor);
    size_t pos = 0;
    while (pos + oldLen <= result.size()) {
        bool match = true;
        for (size_t i = 0; i < oldLen; ++i) {
            if (std::tolower(static_cast<unsigned char>(result[pos + i])) !=
                std::tolower(static_cast<unsigned char>(oldColor[i]))) {
                match = false;
                break;
            }
        }
        if (match) {
            result.replace(pos, oldLen, newColor, newLen);
            pos += newLen;
        } else {
            ++pos;
        }
    }
    return result;
}

inline const char* ChangeSVGColor(char* buff, const char* svgStr, const char* color, int index) {
    size_t svgStr_len = std::strlen(svgStr);
    std::memcpy(buff, svgStr, svgStr_len + 1);
    if (!color || std::strlen(color) < 6) {
        return (const char*)buff;
    }
    if (index > 0 && static_cast<size_t>(index) + 6 <= svgStr_len && buff[index - 1] == '#') {
        std::memcpy(buff + index, color, 6);
    } else {
        char* fillPos = std::strstr(buff, "fill=\"#");
        if (fillPos && static_cast<size_t>((fillPos - buff) + 7 + 6) <= svgStr_len) {
            std::memcpy(fillPos + 7, color, 6);
        }
    }
    return (const char*)buff;
}

inline wxString ValidateAndExtractColor(const wxString& full_color_str, const wxString& default_color){
    if (full_color_str.Length() == 7 && full_color_str.StartsWith("#")){
        auto color_code = full_color_str.Mid(1, 6);
        bool is_valid_hex = true;
        for (int i = 0; i < 6; i++){
            wxUniChar ch = color_code.GetChar(i);
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))){
                is_valid_hex = false;
                break;
            }
        }
        if (is_valid_hex){
            return color_code;
        }
    }
    return default_color;
}

inline bool IsValidNetToken(const wxString& token) {
    if (token.IsEmpty() || token.length() > 128) {
        return false;
    }
    for (size_t i = 0; i < token.length(); ++i) {
        wxUniChar ch = token[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) {
            return false;
        }
    }
    return true;
}

inline wxString GenerateRandomToken(size_t len = 24) {
    if (len == 0) len = 24;
    static constexpr char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
    std::random_device rd;
    std::uniform_int_distribution<size_t> dist(0, sizeof(kChars) - 2);
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kChars[dist(rd)]);
    }
    return wxString::FromAscii(out.c_str());
}

inline int NormalizeAutoSaveDelayMs(long value){
    if (value <= 0){
        return 0;
    }
    if (value < 200){
        return 200;
    }
    if (value > 60000){
        return 60000;
    }
    return static_cast<int>(value);
}

inline constexpr size_t kCustomLinkCount = 5;

struct CustomLinkConfig {
    int id = 0;
    wxString name;
    wxString content;
};

inline CustomLinkConfig ParseCustomLinkConfig(const wxString& linkValue) {
    CustomLinkConfig result;

    int firstSeparatorPos = linkValue.Find(';');
    if (firstSeparatorPos == wxNOT_FOUND) {
        return result;
    }

    wxString idStr = linkValue.Left(static_cast<size_t>(firstSeparatorPos)).Trim(true).Trim(false);
    wxString remaining = linkValue.Mid(static_cast<size_t>(firstSeparatorPos + 1));

    long idLong = 0;
    if (idStr.ToLong(&idLong) && (idLong == 1 || idLong == 2)) {
        result.id = static_cast<int>(idLong);
    }

    int secondSeparatorPos = remaining.Find(';');
    if (secondSeparatorPos == wxNOT_FOUND) {
        result.id = 0;
        result.name = remaining.Trim(true).Trim(false);
        return result;
    }

    result.name = remaining.Left(static_cast<size_t>(secondSeparatorPos)).Trim(true).Trim(false);
    result.content = remaining.Mid(static_cast<size_t>(secondSeparatorPos + 1)).Trim(true).Trim(false);
    return result;
}

inline void ApplyControlThemeRecursive(wxWindow* win, bool isDark) {
    if (!win) return;
    wxString cls = win->GetClassInfo()->GetClassName();
    if (cls == "wxColourPickerCtrl" || cls == "wxFontPickerCtrl") {
        return;
    }

    HWND hwnd = (HWND)win->GetHWND();
    if (isDark) {
        if (cls == "wxCheckBox" || cls == "wxRadioButton" || cls == "wxStaticBox") {
            // 关闭系统浅色主题覆写，确保复选框/分组框在深色背景下正常绘制深底浅字
            if (hwnd) ::SetWindowTheme(hwnd, L"", L"");
            win->SetBackgroundColour(ThemeColours::DarkBgBase);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
        } else if (cls == "wxHyperlinkCtrl") {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgBase);
            win->SetForegroundColour(wxColour(0x4E, 0xA1, 0xFF));
        } else if (cls == "wxButton" || cls == "wxBitmapButton") {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgSecondary);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
        } else if (cls == "wxTextCtrl" || cls == "wxChoice" || cls == "wxComboBox" || cls == "wxSpinCtrl") {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgSecondary);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
        } else {
            if (hwnd) ::SetWindowTheme(hwnd, L"DarkMode_Explorer", NULL);
            win->SetBackgroundColour(ThemeColours::DarkBgBase);
            win->SetForegroundColour(ThemeColours::DarkTextPrimary);
            // 阻断 wxNotebook Tab 页、wxScrolledWindow 与 wxDialog 子类被 Windows 主题刷回纯白背景
            if (wxDynamicCast(win, wxPanel) != nullptr || wxDynamicCast(win, wxDialog) != nullptr) {
                win->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent& evt) {
                    wxDC* dc = evt.GetDC();
                    if (!dc) return;
                    wxWindow* target = wxDynamicCast(evt.GetEventObject(), wxWindow);
                    if (!target) return;
                    dc->SetBrush(wxBrush(ThemeColours::DarkBgBase));
                    dc->SetPen(*wxTRANSPARENT_PEN);
                    dc->DrawRectangle(target->GetClientRect());
                });
            }
        }
    } else if (hwnd) {
        ::SetWindowTheme(hwnd, L"Explorer", NULL);
    }

    for (wxWindow* child : win->GetChildren()) {
        ApplyControlThemeRecursive(child, isDark);
    }
}

inline void ApplyDialogTheme(wxWindow* dlg, bool isDark) {
    if (!dlg) return;
    SetWindowDarkMode((HWND)dlg->GetHWND(), isDark);
    if (isDark) {
        ApplyControlThemeRecursive(dlg, true);
        dlg->Refresh();
    }
}

inline int CompareSemVer(const wxString& latestRaw, const wxString& currentRaw) {
    auto parseVer = [](wxString s) -> std::array<int, 3> {
        s.Trim(true).Trim(false);
        if (s.StartsWith("v") || s.StartsWith("V")) {
            s = s.Mid(1);
        }
        std::array<int, 3> parts = { 0, 0, 0 };
        size_t idx = 0;
        long val = 0;
        bool inDigit = false;
        for (size_t i = 0; i < s.length() && idx < 3; ++i) {
            wxUniChar ch = s[i];
            if (ch >= '0' && ch <= '9') {
                val = val * 10 + (static_cast<int>(ch) - '0');
                inDigit = true;
            } else if (ch == '.') {
                parts[idx++] = static_cast<int>(val);
                val = 0;
                inDigit = false;
            } else {
                break;
            }
        }
        if (inDigit && idx < 3) {
            parts[idx] = static_cast<int>(val);
        }
        return parts;
    };

    auto vLatest = parseVer(latestRaw);
    auto vCurrent = parseVer(currentRaw);
    for (size_t i = 0; i < 3; ++i) {
        if (vLatest[i] != vCurrent[i]) {
            return vLatest[i] > vCurrent[i] ? 1 : -1;
        }
    }
    return 0;
}

inline wxString BuildFts5Query(const wxString& rawInput) {
    wxString result;
    wxString token;
    auto flushToken = [&]() {
        if (token.IsEmpty()) return;
        token.Replace("\"", "\"\"");
        if (!result.IsEmpty()) {
            result += " ";
        }
        result += "\"" + token + "\"";
        token.Clear();
    };

    for (size_t i = 0; i < rawInput.length(); ++i) {
        wxUniChar ch = rawInput[i];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            flushToken();
        } else {
            token += ch;
        }
    }
    flushToken();
    return result;
}

inline bool WriteClipboardUnicodeText(HWND owner, const wxString& text) {
    bool opened = false;
    for (int retry = 0; retry < 5; ++retry) {
        if (::OpenClipboard(owner)) {
            opened = true;
            break;
        }
        ::Sleep(10);
    }
    if (!opened) return false;

    std::wstring wstr = text.ToStdWstring();
    const size_t bytes = (wstr.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        ::CloseClipboard();
        return false;
    }
    void* ptr = ::GlobalLock(hMem);
    if (!ptr) {
        ::GlobalFree(hMem);
        ::CloseClipboard();
        return false;
    }
    memcpy(ptr, wstr.c_str(), bytes);
    ::GlobalUnlock(hMem);

    ::EmptyClipboard();
    if (!::SetClipboardData(CF_UNICODETEXT, hMem)) {
        ::GlobalFree(hMem);
        ::CloseClipboard();
        return false;
    }
    ::CloseClipboard();
    return true;
}

inline bool ReadClipboardUnicodeText(HWND owner, wxString& outText) {
    outText.Clear();
    bool opened = false;
    for (int retry = 0; retry < 5; ++retry) {
        if (::OpenClipboard(owner)) {
            opened = true;
            break;
        }
        ::Sleep(10);
    }
    if (!opened) return false;

    bool ok = false;
    if (::IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
        if (hData) {
            const wchar_t* ptr = static_cast<const wchar_t*>(::GlobalLock(hData));
            if (ptr) {
                outText = wxString(ptr);
                ok = true;
                ::GlobalUnlock(hData);
            }
        }
    }
    ::CloseClipboard();
    return ok;
}

inline wxString SanitizeExportFileStem(const wxString& rawName) {
    wxString s = rawName;
    s.Trim(true).Trim(false);
    // 剥离末尾已有的 .txt / .md 扩展名，避免拼出 xxx.md.md
    wxString lower = s.Lower();
    if (lower.EndsWith(L".txt")) {
        s = s.Left(s.length() - 4);
    } else if (lower.EndsWith(L".md")) {
        s = s.Left(s.length() - 3);
    }

    wxString cleaned;
    cleaned.reserve(s.length());
    for (size_t i = 0; i < s.length(); ++i) {
        wxUniChar ch = s[i];
        unsigned int code = ch.GetValue();
        if (code < 0x20 || code == 0x7F) {
            continue;
        }
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
            ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') {
            cleaned += L'_';
        } else {
            cleaned += ch;
        }
    }

    auto trimTrailingSpacesAndDots = [](wxString& str) {
        str.Trim(false);
        while (!str.IsEmpty()) {
            wxUniChar last = str.Last();
            if (last == L' ' || last == L'\t' || last == L'.') {
                str.RemoveLast();
            } else {
                break;
            }
        }
    };

    trimTrailingSpacesAndDots(cleaned);
    if (cleaned.length() > 80) {
        cleaned = cleaned.Left(80);
        trimTrailingSpacesAndDots(cleaned);
    }
    if (cleaned.IsEmpty()) {
        return wxEmptyString;
    }

    wxString upper = cleaned.Upper();
    if (upper == L"CON" || upper == L"PRN" || upper == L"AUX" || upper == L"NUL" ||
        (upper.length() == 4 && (upper.StartsWith(L"COM") || upper.StartsWith(L"LPT")) &&
         upper[3] >= L'1' && upper[3] <= L'9')) {
        cleaned += L"_";
    }
    return cleaned;
}

inline std::filesystem::path GetClipboardTempRootDir() {
    wchar_t tempBuf[MAX_PATH + 2] = { 0 };
    DWORD len = ::GetTempPathW(MAX_PATH + 1, tempBuf);
    std::filesystem::path base = (len > 0 && len <= MAX_PATH)
        ? std::filesystem::path(tempBuf)
        : std::filesystem::temp_directory_path();
    return base / L"wxNotepad2_Clip";
}

inline void CleanupClipboardTempFiles(int maxKeepCount = 3, int maxAgeSeconds = 600) {
    std::error_code ec;
    const auto root = GetClipboardTempRootDir();
    if (!std::filesystem::exists(root, ec)) {
        return;
    }

    struct EntryInfo {
        std::filesystem::path path;
        std::filesystem::file_time_type mtime;
    };
    std::vector<EntryInfo> entries;
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec) break;
        std::error_code tec;
        auto mtime = entry.last_write_time(tec);
        if (tec) {
            mtime = (std::filesystem::file_time_type::min)();
        }
        entries.push_back({ entry.path(), mtime });
    }

    std::sort(entries.begin(), entries.end(), [](const EntryInfo& a, const EntryInfo& b) {
        return a.mtime > b.mtime;
    });

    const auto now = std::filesystem::file_time_type::clock::now();
    for (size_t i = 0; i < entries.size(); ++i) {
        bool tooMany = static_cast<int>(i) >= maxKeepCount;
        bool tooOld = false;
        if (entries[i].mtime != (std::filesystem::file_time_type::min)()) {
            auto ageSec = std::chrono::duration_cast<std::chrono::seconds>(now - entries[i].mtime).count();
            tooOld = ageSec > maxAgeSeconds;
        }
        if (tooMany || tooOld) {
            std::error_code rec;
            std::filesystem::remove_all(entries[i].path, rec);
        }
    }
}

inline bool WriteClipboardFileDrop(HWND owner, const std::wstring& filePath) {
    if (filePath.empty()) return false;
    bool opened = false;
    for (int retry = 0; retry < 5; ++retry) {
        if (::OpenClipboard(owner)) {
            opened = true;
            break;
        }
        ::Sleep(10);
    }
    if (!opened) return false;

    const size_t dropBytes = sizeof(DROPFILES) + (filePath.size() + 2) * sizeof(wchar_t);
    HGLOBAL hDrop = ::GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, dropBytes);
    if (!hDrop) {
        ::CloseClipboard();
        return false;
    }
    void* dropPtr = ::GlobalLock(hDrop);
    if (!dropPtr) {
        ::GlobalFree(hDrop);
        ::CloseClipboard();
        return false;
    }
    auto* df = static_cast<DROPFILES*>(dropPtr);
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    memcpy(static_cast<char*>(dropPtr) + sizeof(DROPFILES), filePath.c_str(), (filePath.size() + 1) * sizeof(wchar_t));
    ::GlobalUnlock(hDrop);

    HGLOBAL hEffect = ::GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (hEffect) {
        DWORD* effPtr = static_cast<DWORD*>(::GlobalLock(hEffect));
        if (effPtr) {
            *effPtr = DROPEFFECT_COPY;
            ::GlobalUnlock(hEffect);
        } else {
            ::GlobalFree(hEffect);
            hEffect = nullptr;
        }
    }

    ::EmptyClipboard();
    if (!::SetClipboardData(CF_HDROP, hDrop)) {
        ::GlobalFree(hDrop);
        if (hEffect) ::GlobalFree(hEffect);
        ::CloseClipboard();
        return false;
    }

    if (hEffect) {
        UINT fmtEffect = ::RegisterClipboardFormatW(L"Preferred DropEffect");
        if (!fmtEffect || !::SetClipboardData(fmtEffect, hEffect)) {
            ::GlobalFree(hEffect);
        }
    }

    ::CloseClipboard();
    return true;
}

inline bool CopyTextAsFileToClipboard(HWND owner,
                                      const wxString& noteTitle,
                                      const wxString& ext,
                                      const wxString& content,
                                      wxString& outFileName,
                                      size_t& outBytes) {
    outFileName.Clear();
    outBytes = 0;

    wxString cleanExt = ext.Lower();
    cleanExt.Trim(true).Trim(false);
    if (cleanExt.StartsWith(L".")) {
        cleanExt = cleanExt.Mid(1);
    }
    if (cleanExt.IsEmpty()) {
        cleanExt = L"txt";
    }

    // 保留最近 2 个旧目录（本次新建后总数 <= 3），并清理 10 分钟前的历史目录
    CleanupClipboardTempFiles(2, 600);

    wxString stem = SanitizeExportFileStem(noteTitle);
    if (stem.IsEmpty()) {
        wxString normPreview = content;
        normPreview.Replace(L"\r\n", L"\n");
        normPreview.Replace(L"\r", L"\n");
        wxArrayString lines = wxSplit(normPreview, L'\n', L'\0');
        for (const auto& line : lines) {
            wxString trimmed = line;
            trimmed.Trim(true).Trim(false);
            if (!trimmed.IsEmpty()) {
                if (trimmed.length() > 30) {
                    trimmed = trimmed.Left(30);
                }
                stem = SanitizeExportFileStem(trimmed);
                if (!stem.IsEmpty()) break;
            }
        }
    }
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    if (stem.IsEmpty()) {
        wchar_t fallbackName[64];
        swprintf_s(fallbackName, L"note_%04u%02u%02u_%02u%02u%02u",
                   st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        stem = fallbackName;
    }

    outFileName = stem + L"." + cleanExt;

    // 规范换行为 Windows 友好的 \r\n，输出 UTF-8（无 BOM）
    wxString normalized = content;
    normalized.Replace(L"\r\n", L"\n");
    normalized.Replace(L"\r", L"\n");
    normalized.Replace(L"\n", L"\r\n");
    wxScopedCharBuffer utf8Buf = normalized.ToUTF8();
    const char* rawData = utf8Buf.data();
    const size_t rawLen = utf8Buf.length();

    static std::atomic<unsigned int> s_seq{ 0 };
    unsigned int seq = ++s_seq;
    wchar_t subDirName[64];
    swprintf_s(subDirName, L"%04u%02u%02u_%02u%02u%02u_%03u_%u",
               st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, seq);

    std::error_code ec;
    std::filesystem::path targetDir = GetClipboardTempRootDir() / subDirName;
    std::filesystem::create_directories(targetDir, ec);
    if (ec) {
        return false;
    }

    std::filesystem::path fullPath = targetDir / outFileName.ToStdWstring();
    HANDLE hFile = ::CreateFileW(fullPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                 nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool writeOk = true;
    size_t totalWritten = 0;
    while (totalWritten < rawLen) {
        const size_t remaining = rawLen - totalWritten;
        const DWORD chunk = static_cast<DWORD>(remaining < (1024u * 1024u) ? remaining : (1024u * 1024u));
        DWORD written = 0;
        if (!::WriteFile(hFile, rawData + totalWritten, chunk, &written, nullptr) || written == 0) {
            writeOk = false;
            break;
        }
        totalWritten += written;
    }
    ::CloseHandle(hFile);

    if (!writeOk) {
        std::filesystem::remove_all(targetDir, ec);
        return false;
    }

    if (!WriteClipboardFileDrop(owner, fullPath.wstring())) {
        std::filesystem::remove_all(targetDir, ec);
        return false;
    }

    outBytes = totalWritten;
    return true;
}

