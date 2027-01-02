#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#define MAX_PREVIEW_LEN 250 //预览最大长度;
#define MAX_PREVIEW_LINES 10 //预览最大行数;
#define MAX_PREVIEW_FETCH_LEN 1024 //数据库预览查询最大抓取字符数;
#define PREVIEW_STR_HELPER(x) #x
#define PREVIEW_STR(x) PREVIEW_STR_HELPER(x)
#define MAX_PREVIEW_FETCH_LEN_STR PREVIEW_STR(MAX_PREVIEW_FETCH_LEN)

static_assert(MAX_PREVIEW_FETCH_LEN >= MAX_PREVIEW_LEN + 1,
              "MAX_PREVIEW_FETCH_LEN must be at least MAX_PREVIEW_LEN + 1");

namespace HelperCore {

inline std::wstring CutStringForPreview(std::wstring_view str) {
    if (str.empty()) {
        return {};
    }
    if (str.size() <= MAX_PREVIEW_LEN) {
        return std::wstring(str);
    }

    constexpr size_t limit = MAX_PREVIEW_LEN - 3;
    std::wstring result;
    result.reserve(MAX_PREVIEW_LEN);

    const size_t totalLen = str.size();
    size_t pos = 0;
    size_t currentLen = 0;
    size_t lineCount = 0;
    bool hasMoreLines = false;

    while (pos <= totalLen && lineCount < MAX_PREVIEW_LINES) {
        const size_t nlPos = str.find(L'\n', pos);
        const bool foundNl = (nlPos != std::wstring_view::npos);
        const size_t lineLen = foundNl ? (nlPos - pos) : (totalLen - pos);

        const size_t sep = (lineCount > 0 ? 1 : 0);
        if (currentLen + lineLen + sep > limit) {
            if (currentLen + sep < limit) {
                const size_t remaining = limit - currentLen - sep;
                if (sep > 0) {
                    result.push_back(L'\n');
                }
                result.append(str.substr(pos, remaining));
            }
            result.append(L"...");
            return result;
        }

        if (sep > 0) {
            result.push_back(L'\n');
            currentLen++;
        }
        if (lineLen > 0) {
            result.append(str.substr(pos, lineLen));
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
        result.append(L"...");
    }

    return result;
}

inline std::wstring SanitizeFileName(std::wstring_view originalName) {
    // 1. 清理文件名中的控制字符与 Windows 非法字符：\ / : * ? " < > |
    std::wstring cleanedName;
    cleanedName.reserve(originalName.size());
    for (wchar_t ch : originalName) {
        const uint32_t code = static_cast<uint32_t>(ch);
        if (code < 0x20u || code == 0x7Fu) {
            continue;
        }
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
            ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') {
            cleanedName.push_back(L'_');
        } else {
            cleanedName.push_back(ch);
        }
    }

    // 清理文件名首尾空白及末尾的点
    size_t lead = 0;
    while (lead < cleanedName.size() && (cleanedName[lead] == L' ' || cleanedName[lead] == L'\t')) {
        ++lead;
    }
    if (lead > 0) {
        cleanedName.erase(0, lead);
    }
    while (!cleanedName.empty()) {
        const wchar_t last = cleanedName.back();
        if (last == L' ' || last == L'\t' || last == L'.') {
            cleanedName.pop_back();
        } else {
            break;
        }
    }

    // 如果清理后文件名为空，给一个默认名
    if (cleanedName.empty()) {
        cleanedName = L"\u672A\u547D\u540D"; // 未命名
    }

    // 规避 Windows 保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9，含带扩展前缀如 CON.txt）
    std::wstring_view baseStem = cleanedName;
    const size_t dotPos = baseStem.find(L'.');
    if (dotPos != std::wstring_view::npos) {
        baseStem = baseStem.substr(0, dotPos);
    }

    std::wstring upperStem;
    upperStem.reserve(baseStem.size());
    for (wchar_t ch : baseStem) {
        if (ch >= L'a' && ch <= L'z') {
            upperStem.push_back(static_cast<wchar_t>(ch - L'a' + L'A'));
        } else {
            upperStem.push_back(ch);
        }
    }

    if (upperStem == L"CON" || upperStem == L"PRN" || upperStem == L"AUX" || upperStem == L"NUL" ||
        (upperStem.size() == 4 &&
         (upperStem.starts_with(L"COM") || upperStem.starts_with(L"LPT")) &&
         upperStem[3] >= L'1' && upperStem[3] <= L'9')) {
        cleanedName.push_back(L'_');
    }

    return cleanedName;
}

inline bool ComparePathInfoLess(
    std::wstring_view lhsFullpath,
    bool lhsIsDir,
    std::wstring_view rhsFullpath,
    bool rhsIsDir) noexcept {
    if (lhsFullpath != rhsFullpath) {
        // 按路径组件逐段比较：将路径分隔符视为最小序数，保证 dir 及其子孙严格连续排在 dir1/dir-2 之前
        const size_t n1 = lhsFullpath.size();
        const size_t n2 = rhsFullpath.size();
        const size_t minLen = std::min(n1, n2);
        for (size_t i = 0; i < minLen; ++i) {
            const wchar_t c1 = lhsFullpath[i];
            const wchar_t c2 = rhsFullpath[i];
            const int64_t k1 = (c1 == L'\\' || c1 == L'/') ? -1 : static_cast<int64_t>(static_cast<uint32_t>(c1));
            const int64_t k2 = (c2 == L'\\' || c2 == L'/') ? -1 : static_cast<int64_t>(static_cast<uint32_t>(c2));
            if (k1 != k2) {
                return k1 < k2;
            }
        }
        return n1 < n2;
    }
    return lhsIsDir > rhsIsDir;
}

struct RgbColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    constexpr bool operator==(const RgbColor&) const noexcept = default;
};

struct EditorColorInput {
    bool isDark = false;
    bool hasUseCustom = false;
    bool useCustomValue = false;
    bool hasValidFg = false;
    RgbColor parsedFg{};
    bool hasValidBg = false;
    RgbColor parsedBg{};
};

struct ResolvedEditorColors {
    bool useCustom = false;
    RgbColor foreground{};
    RgbColor background{};

    constexpr bool operator==(const ResolvedEditorColors&) const noexcept = default;
};

inline constexpr RgbColor kDarkDefaultFg{ 0xD4, 0xD4, 0xD4 };
inline constexpr RgbColor kDarkDefaultBg{ 0x1E, 0x1E, 0x1E };
inline constexpr RgbColor kLightDefaultFg{ 0x00, 0x00, 0x00 };
inline constexpr RgbColor kLightDefaultBg{ 0xFF, 0xFF, 0xFF };

inline constexpr bool IsDarkRgb(uint8_t r, uint8_t g, uint8_t b) noexcept {
    const double luminance = 0.299 * r + 0.587 * g + 0.114 * b;
    return luminance < 128.0;
}

inline constexpr bool IsDarkRgb(RgbColor color) noexcept {
    return IsDarkRgb(color.r, color.g, color.b);
}

inline constexpr RgbColor GetInvertedRgb(uint8_t r, uint8_t g, uint8_t b) noexcept {
    if (IsDarkRgb(r, g, b)) {
        return RgbColor{ 255, 255, 255 };
    }
    return RgbColor{ 0, 0, 0 };
}

inline constexpr RgbColor GetInvertedRgb(RgbColor color) noexcept {
    return GetInvertedRgb(color.r, color.g, color.b);
}

inline constexpr ResolvedEditorColors ResolveEditorColors(const EditorColorInput& input) noexcept {
    const RgbColor defaultFg = input.isDark ? kDarkDefaultFg : kLightDefaultFg;
    const RgbColor defaultBg = input.isDark ? kDarkDefaultBg : kLightDefaultBg;

    bool useCustom = input.useCustomValue;
    if (!input.hasUseCustom) {
        // 兼容旧配置：旧版在深色模式下也会写入默认的 #000000 / #FFFFFF，
        // 若缺少 UseCustom 且保存的颜色等于默认黑白，则视为未启用自定义颜色。
        const bool isLegacyDefaultFg = !input.hasValidFg || input.parsedFg == kLightDefaultFg;
        const bool isLegacyDefaultBg = !input.hasValidBg || input.parsedBg == kLightDefaultBg;
        useCustom = (input.hasValidFg || input.hasValidBg) && !(isLegacyDefaultFg && isLegacyDefaultBg);
    }

    ResolvedEditorColors result;
    result.useCustom = useCustom;
    result.foreground = (useCustom && input.hasValidFg) ? input.parsedFg : defaultFg;
    result.background = (useCustom && input.hasValidBg) ? input.parsedBg : defaultBg;
    return result;
}

template <typename CharT>
constexpr bool IsValidNetTokenView(std::basic_string_view<CharT> token) noexcept {
    if (token.empty() || token.size() > 128) {
        return false;
    }
    for (CharT ch : token) {
        if (!((ch >= static_cast<CharT>('A') && ch <= static_cast<CharT>('Z')) ||
              (ch >= static_cast<CharT>('a') && ch <= static_cast<CharT>('z')) ||
              (ch >= static_cast<CharT>('0') && ch <= static_cast<CharT>('9')) ||
              ch == static_cast<CharT>('_') || ch == static_cast<CharT>('-'))) {
            return false;
        }
    }
    return true;
}

constexpr bool IsValidNetToken(std::string_view token) noexcept {
    return IsValidNetTokenView(token);
}

constexpr bool IsValidNetToken(std::wstring_view token) noexcept {
    return IsValidNetTokenView(token);
}
}

} // namespace HelperCore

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
