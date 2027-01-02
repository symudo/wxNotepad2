#pragma once
#include "HelperCore.h"
#include "NoteExportHelper.h"
#include <set>
#include <string>
#include <unordered_set>
#include <wx/arrstr.h>
#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/string.h>
#include <wx/utils.h>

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

inline wxString SanitizeAndGetUniqueName(
    const wxString& basePath,
    const wxString& originalName,
    bool isFolder,
    std::unordered_set<std::wstring>& usedNames,
    const wxString& extension = _T("txt"))
{
    wxString normalizedExt = extension;
    while (normalizedExt.StartsWith(L".")) {
        normalizedExt = normalizedExt.Mid(1);
    }
    const std::wstring uniqueName = MakeUniqueExportName(
        originalName.ToStdWstring(),
        isFolder,
        usedNames,
        [&basePath, &normalizedExt](const std::wstring& candidateName, bool folder) {
            wxFileName checkFile(basePath, wxString(candidateName), folder ? wxString() : normalizedExt);
            const wxString fullPath = checkFile.GetFullPath();
            if (folder) {
                return wxFileName::DirExists(fullPath) || wxFileName::FileExists(fullPath);
            }
            return wxFileName::FileExists(fullPath) || wxFileName::DirExists(fullPath);
        },
        normalizedExt.ToStdWstring());
    return wxString(uniqueName);
}

inline wxString SanitizeAndGetUniqueName(
    const wxString& basePath,
    const wxString& originalName,
    bool isFolder,
    const wxString& extension = _T("txt"))
{
    std::unordered_set<std::wstring> usedNames;
    return SanitizeAndGetUniqueName(basePath, originalName, isFolder, usedNames, extension);
}

//获取指定路径下所有txt以及包含它们的目录层级
struct PathInfo {
    wxString name;
    wxString fullpath;
    bool isDir;
    int depth;
    bool operator<(const PathInfo& other) const {
        return HelperCore::ComparePathInfoLess(
            this->fullpath.ToStdWstring(), this->isDir,
            other.fullpath.ToStdWstring(), other.isDir);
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
            int dirDepth = static_cast<int>(i) + 1;
            result.insert({ dirs[i], currentRelativePath, true, dirDepth });
        }

        // --- 2. 添加文件信息 ---
        // 文件深度等于其所在目录的深度 + 1 (例如 /a/b/c.txt 深度为 3)
        int fileDepth = static_cast<int>(dirs.GetCount()) + 1;
        maxDepth = wxMax(maxDepth, fileDepth);

        // 文件 fullpath 是完整的相对路径 (不以分隔符结尾)
        result.insert({ file.GetFullName(), relativePathStr, false, fileDepth });
    }

    return result;
}
