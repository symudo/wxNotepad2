#pragma once

#include "pch.h"
#include <wx/html/htmlwin.h>
#if wxUSE_WEBVIEW
#include <wx/webview.h>
#endif
#include <string>

class MarkdownPreviewPane : public wxPanel {
public:
    MarkdownPreviewPane(wxWindow* parent, wxWindowID id = wxID_ANY);
    ~MarkdownPreviewPane() override = default;

    void SetMarkdownContent(const wxString& markdown, bool forceRender = false);
    void ApplyTheme(bool isDark);
    void Clear();
    bool IsUsingWebView() const {
#if wxUSE_WEBVIEW
        return m_webView != nullptr;
#else
        return false;
#endif
    }

private:
    void RenderCurrentContent();
#if wxUSE_WEBVIEW
    void OnWebViewNavigating(wxWebViewEvent& event);
    void OnWebViewNewWindow(wxWebViewEvent& event);
#endif
    void OnHtmlLinkClicked(wxHtmlLinkEvent& event);

#if wxUSE_WEBVIEW
    wxWebView* m_webView = nullptr;
    bool m_allowInternalLoad = false;
#endif
    wxHtmlWindow* m_htmlWindow = nullptr;

    std::string m_currentMarkdownUtf8;
    std::string m_lastRenderedMarkdownUtf8;
    bool m_isDark = false;
    bool m_hasRenderedOnce = false;
    bool m_lastRenderedDark = false;
};
