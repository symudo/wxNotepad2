#pragma once
#include <cstddef>
#include <random>
#include <string>
#include <vector>
#include <wx/app.h>
#include <wx/fileconf.h>
#include <wx/font.h>
#include <wx/string.h>
#include "App.h"
#include "CustomLinkHelper.h"
#include "HelperCore.h"
#include "ThemeColours.h"
#include "WxStringHelper.h"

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

    HelperCore::EditorColorInput input;
    input.isDark = isDark;
    input.hasUseCustom = hasUseCustom;
    input.useCustomValue = useCustom;
    input.hasValidFg = fgOk;
    if (fgOk) {
        input.parsedFg = { parsedFg.Red(), parsedFg.Green(), parsedFg.Blue() };
    }
    input.hasValidBg = bgOk;
    if (bgOk) {
        input.parsedBg = { parsedBg.Red(), parsedBg.Green(), parsedBg.Blue() };
    }

    const HelperCore::ResolvedEditorColors resolved = HelperCore::ResolveEditorColors(input);
    result.useCustom = resolved.useCustom;
    result.foreground = wxColour(resolved.foreground.r, resolved.foreground.g, resolved.foreground.b);
    result.background = wxColour(resolved.background.r, resolved.background.g, resolved.background.b);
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

inline bool IsValidNetToken(const wxString& token) {
    return HelperCore::IsValidNetToken(std::wstring_view(token.wc_str(), token.length()));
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
