#include "pch.h"

#include "CompositeDropTarget.h"
#include "MySTC.h"
#include "App.h"

CompositeDropTarget::CompositeDropTarget(MySTC* stc) : wxDropTarget(), m_stc(stc) {
    wxDataObjectComposite* data = new wxDataObjectComposite();
    data->Add(new wxTextDataObject(), true);
    data->Add(new wxFileDataObject());
    SetDataObject(data);
}

bool CompositeDropTarget::OnDrop(wxCoord, wxCoord) {
    if (m_stc && m_stc->GetReadOnly()) {
        return false;
    }
    if (GetDataObject()->IsSupported(wxDF_UNICODETEXT) || GetDataObject()->IsSupported(wxDF_FILENAME)) {
        return true;
    }
    return false;
}

wxDragResult CompositeDropTarget::OnData(wxCoord x, wxCoord y, wxDragResult) {
    if (!GetData()) return wxDragNone;

    wxDataObjectComposite* dataobjComp = static_cast<wxDataObjectComposite*>(GetDataObject());
    wxDataFormat format = dataobjComp->GetReceivedFormat();
    wxDataObject* dataobj = dataobjComp->GetObject(format);
    wxString textToInsert;

    bool isCtrlDown = wxGetKeyState(WXK_CONTROL);

    switch (format.GetType()) {
    case wxDF_TEXT:
    case wxDF_UNICODETEXT:
    {
        wxTextDataObject* textData = static_cast<wxTextDataObject*>(dataobj);
        textToInsert = textData->GetText();
        break;
    }
    case wxDF_FILENAME:
    {
        wxFileDataObject* fileData = static_cast<wxFileDataObject*>(dataobj);
        auto& files = fileData->GetFilenames();
        auto& portableImagesFold = GetMyAppInstance()->GetPortableImageFold();
        wxFileName targetDirFn;
        if (GetMyAppInstance()->GetPortableMode()) {
            targetDirFn = wxFileName::DirName(portableImagesFold);
        }
        textToInsert.Empty();

        for (const wxString& filePath : files) {
            wxFileName fn(filePath);
            wxString finalPath = filePath;

            if (GetMyAppInstance()->GetPortableMode()) {
                wxFileName currentDirFn;
                currentDirFn.AssignDir(fn.GetPath(wxPATH_GET_VOLUME));
                bool alreadyInTarget = (targetDirFn == currentDirFn);
                if (alreadyInTarget) {
                    finalPath = "./wxNotePadFiles/" + fn.GetFullName();
                } else if (isCtrlDown) {
                    if (!wxDirExists(portableImagesFold)) wxMkdir(portableImagesFold);
                    wxString nameOnly = fn.GetName();
                    wxFileName targetFn(portableImagesFold, fn.GetFullName());
                    int counter = 1;
                    //文件名冲突处理
                    while (targetFn.FileExists()) {
                        targetFn.SetName(wxString::Format("%s_%d", nameOnly, counter));
                        counter++;
                    }
                    if (wxCopyFile(filePath, targetFn.GetFullPath())) {
                        finalPath = L"./wxNotePadFiles/" + targetFn.GetFullName();
                    }
                }
            }
            wxString convertedPath = finalPath;
            convertedPath.Replace("\\", "/", true);
            convertedPath.Prepend("file://");
            convertedPath.Replace(" ", "%20", true);

            textToInsert += convertedPath;
            textToInsert += "\n";
        }
        break;
    }
    default:
        _wxLogMessage(L"拖放了不支持的格式 (%s)。", format.GetId());
        return wxDragNone;
    }

    // 4. 统一插入文本到 STC 控件
    if (!textToInsert.IsEmpty() && m_stc) {
        // 使用 OnDrop/OnData 传递进来的坐标 (x, y) 确定插入位置
        int position = m_stc->PositionFromPoint(wxPoint(x, y));
        int textLength = m_stc->GetTextLength();
        if (position < 0 || position > textLength) {
            position = textLength;
        }
        m_stc->InsertText(position, textToInsert);
        std::string text_utf8{ textToInsert.ToUTF8() };
        m_stc->GotoPos(position + static_cast<int>(text_utf8.length()));

        return wxDragCopy;
    }

    return wxDragNone;
}
