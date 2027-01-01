#pragma once

#include <string>
#include <string_view>

namespace HttpActionContract {

enum class HttpActionKind {
    GetByUrl,
    SaveByUrl,
    AppendToNote,
    Unknown,
};

enum class SaveNoteOutcome {
    TreeUnavailable,
    Saved,
    DatabaseError,
};

enum class AppendNoteOutcome {
    TargetNoteUnavailable,
    Appended,
    TargetNoteMismatch,
    EditorUnavailable,
};

struct HttpActionResponse {
    int statusCode = 200;
    std::string jsonBody;
};

inline HttpActionKind ParseAction(std::string_view action) noexcept {
    if (action == "get_by_url") {
        return HttpActionKind::GetByUrl;
    }
    if (action == "save_by_url") {
        return HttpActionKind::SaveByUrl;
    }
    if (action == "append_to_note") {
        return HttpActionKind::AppendToNote;
    }
    return HttpActionKind::Unknown;
}

inline std::string EscapeJsonString(std::string_view input) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
        case '"':
            out.append("\\\"");
            break;
        case '\\':
            out.append("\\\\");
            break;
        case '\b':
            out.append("\\b");
            break;
        case '\f':
            out.append("\\f");
            break;
        case '\n':
            out.append("\\n");
            break;
        case '\r':
            out.append("\\r");
            break;
        case '\t':
            out.append("\\t");
            break;
        default:
            if (ch < 0x20u) {
                out.append("\\u00");
                out.push_back(kHex[(ch >> 4) & 0x0Fu]);
                out.push_back(kHex[ch & 0x0Fu]);
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

inline HttpActionResponse FormatGetByUrlResponse(
    bool found,
    bool error,
    std::string_view title,
    std::string_view content,
    std::string_view message) {
    if (found) {
        std::string json = "{\"status\":\"ok\",\"title\":\"";
        json.append(EscapeJsonString(title));
        json.append("\",\"content\":\"");
        json.append(EscapeJsonString(content));
        json.append("\"}");
        return HttpActionResponse{ 200, std::move(json) };
    }

    std::string json = "{\"status\":\"error\",\"content\":\"\",\"message\":\"";
    json.append(EscapeJsonString(message));
    json.append("\"}");
    return HttpActionResponse{ error ? 500 : 404, std::move(json) };
}

inline HttpActionResponse FormatSaveByUrlResponse(SaveNoteOutcome outcome) {
    switch (outcome) {
    case SaveNoteOutcome::TreeUnavailable:
        return HttpActionResponse{
            503,
            "{\"status\":\"error\",\"message\":\"Tree control unavailable\"}",
        };
    case SaveNoteOutcome::Saved:
        return HttpActionResponse{
            200,
            "{\"status\":\"success\"}",
        };
    case SaveNoteOutcome::DatabaseError:
        return HttpActionResponse{
            500,
            "{\"status\":\"error\",\"message\":\"Failed to save note to database\"}",
        };
    }
    return HttpActionResponse{
        500,
        "{\"status\":\"error\",\"message\":\"Failed to save note to database\"}",
    };
}

inline HttpActionResponse FormatAppendToNoteResponse(AppendNoteOutcome outcome) {
    switch (outcome) {
    case AppendNoteOutcome::TargetNoteUnavailable:
        return HttpActionResponse{
            503,
            "{\"status\":\"error\",\"message\":\"target note unavailable\"}",
        };
    case AppendNoteOutcome::Appended:
        return HttpActionResponse{
            200,
            "{\"status\":\"success\"}",
        };
    case AppendNoteOutcome::TargetNoteMismatch:
        return HttpActionResponse{
            409,
            "{\"status\":\"error\",\"message\":\"target note mismatch\"}",
        };
    case AppendNoteOutcome::EditorUnavailable:
        return HttpActionResponse{
            503,
            "{\"status\":\"error\",\"message\":\"editor unavailable\"}",
        };
    }
    return HttpActionResponse{
        503,
        "{\"status\":\"error\",\"message\":\"editor unavailable\"}",
    };
}

inline HttpActionResponse FormatUnknownActionResponse() {
    return HttpActionResponse{
        400,
        "{\"status\":\"error\",\"message\":\"unknown action\"}",
    };
}

} // namespace HttpActionContract
