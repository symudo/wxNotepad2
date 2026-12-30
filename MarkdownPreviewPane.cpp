#include "pch.h"

#include "MarkdownPreviewPane.h"
#include "MarkdownRenderer.h"
#include "App.h"
#include "Helper.h"

MarkdownPreviewPane::MarkdownPreviewPane(wxWindow* parent, wxWindowID id)
    : wxPanel(parent, id) {
    m_isDark = GetMyAppInstance() ? GetMyAppInstance()->GetDarkMode() : false;

    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

#if wxUSE_WEBVIEW
#if defined(wxUSE_WEBVIEW_EDGE) && wxUSE_WEBVIEW_EDGE
    if (wxWebView::IsBackendAvailable(wxWebViewBackendEdge)) {
        m_webView = wxWebView::New(this, wxID_ANY, wxWebViewDefaultURLStr,
                                   wxDefaultPosition, wxDefaultSize, wxWebViewBackendEdge);
    }
#endif
    if (m_webView) {
        m_webView->EnableAccessToDevTools(false);
        m_webView->Bind(wxEVT_WEBVIEW_NAVIGATING, &MarkdownPreviewPane::OnWebViewNavigating, this);
        m_webView->Bind(wxEVT_WEBVIEW_NEWWINDOW, &MarkdownPreviewPane::OnWebViewNewWindow, this);
        sizer->Add(m_webView, 1, wxEXPAND);
    }
#endif

    if (!IsUsingWebView()) {
        m_htmlWindow = new wxHtmlWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxHW_SCROLLBAR_AUTO | wxBORDER_NONE);
        m_htmlWindow->SetBorders(12);
        m_htmlWindow->Bind(wxEVT_HTML_LINK_CLICKED, &MarkdownPreviewPane::OnHtmlLinkClicked, this);
        sizer->Add(m_htmlWindow, 1, wxEXPAND);
    }

    SetSizer(sizer);
    ApplyTheme(m_isDark);
}

void MarkdownPreviewPane::SetMarkdownContent(const wxString& markdown, bool forceRender) {
    wxScopedCharBuffer utf8 = markdown.ToUTF8();
    std::string nextUtf8(utf8.data() ? utf8.data() : "", utf8.length());
    m_currentMarkdownUtf8 = std::move(nextUtf8);

    if (!forceRender && !IsShown()) {
        return;
    }
    if (!forceRender && m_hasRenderedOnce &&
        m_lastRenderedDark == m_isDark &&
        m_lastRenderedMarkdownUtf8 == m_currentMarkdownUtf8) {
        return;
    }
    RenderCurrentContent();
}

void MarkdownPreviewPane::ApplyTheme(bool isDark) {
    m_isDark = isDark;
    wxColour bgColor = isDark ? ThemeColours::DarkBgBase : ThemeColours::LightBgBase;
    wxColour fgColor = isDark ? ThemeColours::DarkTextPrimary : ThemeColours::LightTextPrimary;

    SetBackgroundColour(bgColor);
    SetForegroundColour(fgColor);

    if (m_htmlWindow) {
        HWND hwndHtml = (HWND)m_htmlWindow->GetHWND();
        if (hwndHtml) {
            ::SetWindowTheme(hwndHtml, isDark ? L"DarkMode_Explorer" : L"Explorer", NULL);
        }
        m_htmlWindow->SetBackgroundColour(bgColor);
        m_htmlWindow->SetForegroundColour(fgColor);
    }

    if (IsShown() || m_hasRenderedOnce) {
        RenderCurrentContent();
    }
    Refresh();
}

void MarkdownPreviewPane::Clear() {
    m_currentMarkdownUtf8.clear();
    m_lastRenderedMarkdownUtf8.clear();
    m_hasRenderedOnce = false;
    if (IsShown()) {
        RenderCurrentContent();
    }
}

void MarkdownPreviewPane::RenderCurrentContent() {
    m_lastRenderedMarkdownUtf8 = m_currentMarkdownUtf8;
    m_lastRenderedDark = m_isDark;
    m_hasRenderedOnce = true;

#if wxUSE_WEBVIEW
    if (m_webView) {
        std::string fontFamilyUtf8;
        int fontSizePt = 11;
        wxFont contentFont = ReadFontFromConfig();
        if (contentFont.IsOk()) {
            wxScopedCharBuffer faceUtf8 = contentFont.GetFaceName().ToUTF8();
            if (faceUtf8.data()) {
                fontFamilyUtf8.assign(faceUtf8.data(), faceUtf8.length());
            }
            if (contentFont.GetPointSize() > 0) {
                fontSizePt = contentFont.GetPointSize();
            }
        }

        std::string fullHtml = MarkdownRenderer::RenderToFullHtml(
            m_currentMarkdownUtf8, m_isDark, fontFamilyUtf8, fontSizePt);
        m_allowInternalLoad = true;
        m_webView->SetPage(wxString::FromUTF8(fullHtml.data(), fullHtml.size()), wxEmptyString);
        return;
    }
#endif

    if (m_htmlWindow) {
        std::string simpleHtml = MarkdownRenderer::RenderToSimpleHtml(m_currentMarkdownUtf8, m_isDark);
        m_htmlWindow->SetPage(wxString::FromUTF8(simpleHtml.data(), simpleHtml.size()));
    }
}

#if wxUSE_WEBVIEW
void MarkdownPreviewPane::OnWebViewNavigating(wxWebViewEvent& event) {
    wxString url = event.GetURL();
    if (m_allowInternalLoad) {
        if (url.IsEmpty() || url.CmpNoCase(L"about:blank") == 0 || url.StartsWith(L"data:text/html")) {
            m_allowInternalLoad = false;
            event.Skip();
            return;
        }
    }
    if (url.CmpNoCase(L"about:blank") == 0) {
        event.Skip();
        return;
    }

    event.Veto();
    wxScopedCharBuffer utf8 = url.ToUTF8();
    std::string urlUtf8(utf8.data() ? utf8.data() : "", utf8.length());
    if (MarkdownRenderer::IsSafeExternalUrl(urlUtf8)) {
        wxLaunchDefaultBrowser(url);
    }
}

void MarkdownPreviewPane::OnWebViewNewWindow(wxWebViewEvent& event) {
    event.Veto();
    wxString url = event.GetURL();
    wxScopedCharBuffer utf8 = url.ToUTF8();
    std::string urlUtf8(utf8.data() ? utf8.data() : "", utf8.length());
    if (MarkdownRenderer::IsSafeExternalUrl(urlUtf8)) {
        wxLaunchDefaultBrowser(url);
    }
}
#endif

void MarkdownPreviewPane::OnHtmlLinkClicked(wxHtmlLinkEvent& event) {
    wxString href = event.GetLinkInfo().GetHref();
    wxScopedCharBuffer utf8 = href.ToUTF8();
    std::string hrefUtf8(utf8.data() ? utf8.data() : "", utf8.length());
    if (MarkdownRenderer::IsSafeExternalUrl(hrefUtf8)) {
        wxLaunchDefaultBrowser(href);
    }
}
