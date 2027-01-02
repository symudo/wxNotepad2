#pragma once
#include "HelperCore.h"
#include "SearchAndVersionHelper.h"
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <wx/datetime.h>
#include <wx/string.h>

inline wxString CutStringForPreview(const wxString& str) {
    if (str.IsEmpty()) {
        return wxEmptyString;
    }
    if (str.Length() <= MAX_PREVIEW_LEN) {
        return str;
    }
    return wxString(HelperCore::CutStringForPreview(str.ToStdWstring()));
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

inline std::string WxStringToUtf8StdString(const wxString& input) {
    wxScopedCharBuffer utf8 = input.ToUTF8();
    if (!utf8.data() || utf8.length() == 0) {
        return {};
    }
    return std::string(utf8.data(), utf8.length());
}

// 辅助函数：获取当前时间并格式化为 "HH:MM:SS.mmm" 字符串
//使用：_wxLogDebug(L"%s [开始] 待测函数运行。", GetCurrentTimestampWithMs());
inline wxString GetCurrentTimestampWithMs() {
    auto time_point = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(time_point.time_since_epoch()) % 1000;

    auto timer = std::chrono::system_clock::to_time_t(time_point);
    std::tm bt{};
#if defined(_WIN32)
    if (localtime_s(&bt, &timer) != 0) {
        return wxEmptyString;
    }
#else
    if (localtime_r(&timer, &bt) == nullptr) {
        return wxEmptyString;
    }
#endif

    std::ostringstream oss;
    oss << std::put_time(&bt, "%H:%M:%S") // 标准时分秒
        << '.'
        << std::setfill('0') << std::setw(3) << ms.count(); // 毫秒部分

    return wxString::FromUTF8(oss.str().c_str());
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

inline int CompareSemVer(const wxString& latestRaw, const wxString& currentRaw) {
    wxScopedCharBuffer latestUtf8 = latestRaw.ToUTF8();
    wxScopedCharBuffer currentUtf8 = currentRaw.ToUTF8();
    std::string_view latestView(latestUtf8.data() ? latestUtf8.data() : "", latestUtf8.data() ? latestUtf8.length() : 0);
    std::string_view currentView(currentUtf8.data() ? currentUtf8.data() : "", currentUtf8.data() ? currentUtf8.length() : 0);
    return CompareSemVerUtf8(latestView, currentView);
}

inline wxString BuildFts5Query(const wxString& rawInput) {
    wxScopedCharBuffer utf8 = rawInput.ToUTF8();
    std::string_view view(utf8.data() ? utf8.data() : "", utf8.data() ? utf8.length() : 0);
    std::string query = BuildFts5QueryUtf8(view);
    return wxString::FromUTF8(query.data(), query.size());
}
