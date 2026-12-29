#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

enum class CustomLinkError {
    None = 0,
    EmptyTemplate,
    UnbalancedQuotes,
    EmptySelection,
    ControlCharactersInSelection,
    InvalidUrlScheme,
    ControlCharactersInUrl,
};

inline bool HasControlCharacters(std::string_view text) {
    for (unsigned char ch : text) {
        if (ch < 0x20 || ch == 0x7F) {
            return true;
        }
    }
    return false;
}

inline std::string ToLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char ch : text) {
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

inline std::string_view TrimAsciiWhitespace(std::string_view text) {
    size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) {
        ++start;
    }
    size_t end = text.size();
    while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
        --end;
    }
    return text.substr(start, end - start);
}

// Splits a Windows command-line template into argv tokens using CommandLineToArgvW-compatible rules.
inline bool SplitCommandLineWindows(
    std::string_view commandLine,
    std::vector<std::string>& outArgs,
    CustomLinkError& outError
) {
    outArgs.clear();
    outError = CustomLinkError::None;

    const size_t n = commandLine.size();
    size_t i = 0;

    // Skip leading spaces/tabs
    while (i < n && (commandLine[i] == ' ' || commandLine[i] == '\t')) {
        ++i;
    }
    if (i >= n) {
        outError = CustomLinkError::EmptyTemplate;
        return false;
    }

    // Parse argv[0]: per Windows CommandLineToArgvW, backslashes are literal in argv[0]
    // and double quotes toggle quote state.
    {
        std::string exe;
        bool inQuotes = false;
        while (i < n) {
            char ch = commandLine[i];
            if (ch == '"') {
                inQuotes = !inQuotes;
                ++i;
            } else if (!inQuotes && (ch == ' ' || ch == '\t')) {
                break;
            } else {
                exe.push_back(ch);
                ++i;
            }
        }
        if (inQuotes) {
            outError = CustomLinkError::UnbalancedQuotes;
            return false;
        }
        if (exe.empty()) {
            outError = CustomLinkError::EmptyTemplate;
            return false;
        }
        outArgs.push_back(std::move(exe));
    }

    // Parse argv[1..]: standard MSVC / CommandLineToArgvW quoting & backslash rules
    while (i < n) {
        while (i < n && (commandLine[i] == ' ' || commandLine[i] == '\t')) {
            ++i;
        }
        if (i >= n) {
            break;
        }

        std::string arg;
        bool inQuotes = false;
        while (i < n) {
            char ch = commandLine[i];
            if (!inQuotes && (ch == ' ' || ch == '\t')) {
                break;
            }
            if (ch == '\\') {
                size_t backslashes = 0;
                while (i < n && commandLine[i] == '\\') {
                    ++backslashes;
                    ++i;
                }
                if (i < n && commandLine[i] == '"') {
                    // 2N backslashes + " -> N backslashes + quote toggle
                    // 2N+1 backslashes + " -> N backslashes + literal "
                    arg.append(backslashes / 2, '\\');
                    if (backslashes % 2 == 1) {
                        arg.push_back('"');
                    } else {
                        if (inQuotes && i + 1 < n && commandLine[i + 1] == '"') {
                            // Doubled quote inside quotes produces a literal quote
                            arg.push_back('"');
                            ++i;
                        } else {
                            inQuotes = !inQuotes;
                        }
                    }
                    ++i;
                } else {
                    arg.append(backslashes, '\\');
                }
            } else if (ch == '"') {
                if (inQuotes && i + 1 < n && commandLine[i + 1] == '"') {
                    arg.push_back('"');
                    i += 2;
                } else {
                    inQuotes = !inQuotes;
                    ++i;
                }
            } else {
                arg.push_back(ch);
                ++i;
            }
        }

        if (inQuotes) {
            outArgs.clear();
            outError = CustomLinkError::UnbalancedQuotes;
            return false;
        }
        outArgs.push_back(std::move(arg));
    }

    return true;
}

inline bool IsCommandInterpreter(std::string_view executable) {
    size_t slashPos = executable.find_last_of("\\/");
    std::string_view baseName = (slashPos == std::string_view::npos)
        ? executable
        : executable.substr(slashPos + 1);
    std::string lower = ToLowerAscii(baseName);
    return lower == "cmd" ||
           lower == "cmd.exe" ||
           lower == "powershell" ||
           lower == "powershell.exe" ||
           lower == "pwsh" ||
           lower == "pwsh.exe";
}

inline bool BuildCustomCommandArgv(
    std::string_view commandTemplate,
    std::string_view selectedUtf8,
    std::vector<std::string>& outArgv,
    bool& outRequiresConfirmation,
    CustomLinkError& outError
) {
    outArgv.clear();
    outRequiresConfirmation = false;
    outError = CustomLinkError::None;

    if (!SplitCommandLineWindows(commandTemplate, outArgv, outError)) {
        return false;
    }

    // Substitute only the first occurrence of "%s" inside its target argument token.
    bool foundPlaceholder = false;
    for (std::string& token : outArgv) {
        size_t pos = token.find("%s");
        if (pos != std::string::npos) {
            foundPlaceholder = true;
            if (selectedUtf8.empty()) {
                outArgv.clear();
                outError = CustomLinkError::EmptySelection;
                return false;
            }
            if (HasControlCharacters(selectedUtf8)) {
                outArgv.clear();
                outError = CustomLinkError::ControlCharactersInSelection;
                return false;
            }
            token.replace(pos, 2, selectedUtf8);
            break;
        }
    }
    (void)foundPlaceholder;

    outRequiresConfirmation = IsCommandInterpreter(outArgv[0]);
    return true;
}

inline std::string PercentEncodeUtf8(std::string_view input) {
    static constexpr char kHexDigits[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(input.size());
    for (unsigned char ch : input) {
        const bool isUnreserved =
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '.' || ch == '_' || ch == '~';
        if (isUnreserved) {
            encoded.push_back(static_cast<char>(ch));
        } else {
            encoded.push_back('%');
            encoded.push_back(kHexDigits[(ch >> 4) & 0x0F]);
            encoded.push_back(kHexDigits[ch & 0x0F]);
        }
    }
    return encoded;
}

inline bool IsAllowedHttpUrl(std::string_view url) {
    if (HasControlCharacters(url)) {
        return false;
    }
    size_t schemeLen = 0;
    if (url.size() >= 7 && ToLowerAscii(url.substr(0, 7)) == "http://") {
        schemeLen = 7;
    } else if (url.size() >= 8 && ToLowerAscii(url.substr(0, 8)) == "https://") {
        schemeLen = 8;
    } else {
        return false;
    }
    if (url.size() <= schemeLen) {
        return false;
    }
    unsigned char firstAuthorityChar = static_cast<unsigned char>(url[schemeLen]);
    if (firstAuthorityChar <= 0x20 || firstAuthorityChar == '/' || firstAuthorityChar == '\\') {
        return false;
    }
    return true;
}

inline bool BuildCustomLinkUrl(
    std::string_view urlTemplate,
    std::string_view selectedUtf8,
    std::string& outUrl,
    CustomLinkError& outError
) {
    outUrl.clear();
    outError = CustomLinkError::None;

    std::string_view trimmed = TrimAsciiWhitespace(urlTemplate);
    if (trimmed.empty()) {
        outError = CustomLinkError::EmptyTemplate;
        return false;
    }

    std::string candidate(trimmed);
    size_t pos = candidate.find("%s");
    if (pos != std::string::npos) {
        if (selectedUtf8.empty()) {
            outError = CustomLinkError::EmptySelection;
            return false;
        }
        if (HasControlCharacters(selectedUtf8)) {
            outError = CustomLinkError::ControlCharactersInSelection;
            return false;
        }
        std::string encoded = PercentEncodeUtf8(selectedUtf8);
        candidate.replace(pos, 2, encoded);
    }

    if (HasControlCharacters(candidate)) {
        outError = CustomLinkError::ControlCharactersInUrl;
        return false;
    }
    if (!IsAllowedHttpUrl(candidate)) {
        outError = CustomLinkError::InvalidUrlScheme;
        return false;
    }

    outUrl = std::move(candidate);
    return true;
}
