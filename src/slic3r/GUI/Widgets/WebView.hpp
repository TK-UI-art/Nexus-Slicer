#ifndef slic3r_GUI_WebView_hpp_
#define slic3r_GUI_WebView_hpp_

#include <wx/string.h>
#include <wx/setup.h>
#include <wx/webview.h>
#include <wx/event.h>

class wxWebView;
class wxWindow;

wxDECLARE_EVENT(EVT_WEBVIEW_RECREATED, wxCommandEvent);

class WebView
{
public:
    static wxWebView *CreateWebView(wxWindow *parent, wxString const &url);
#if wxUSE_WEBVIEW_EDGE
    static bool CheckWebViewRuntime();
    static bool DownloadAndInstallWebViewRuntime();
#endif
    static void LoadUrl(wxWebView * webView, wxString const &url);

    // Returns the URL truncated at the first '?' or '#', so a query/fragment carrying secrets
    // (e.g. a session-handoff token) is never written to a log.
    static wxString RedactUrl(const wxString& url);

    static bool RunScript(wxWebView * webView, wxString const & msg);

    // Marks "wx" as registered so CreateWebView's deferred add skips the duplicate.
    static void MarkScriptMessageHandlerAdded(wxWebView * webView);

    // On Windows, a WebView2 backend created during a GUI rebuild (language switch) can come up
    // ignoring every navigation. A panel that gets true here recreates its view on first Show().
    static bool NeedsRecreateOnShow();

    // True when the linked WebKitGTK predates 2.42, where accelerated compositing
    // could fail silently on XWayland sessions, so it is forced off as a fallback.
    // False on every other platform. Safe to call before GTK initialises.
    static bool NeedsCompositingWorkaround();

    // True when the linked WebKitGTK is new enough (>= 2.44) to honour
    // WEBKIT_DMABUF_RENDERER_FORCE_SHM, the shared-memory transport switch.
    // False on every other platform. Safe to call before GTK initialises.
    static bool SupportsForceSharedMemory();

    // On Linux, draws the view without WebKitGTK's GPU compositing, for small pages embedded in a panel that
    // resizes: there the compositor can leave the part of the view that grew unpainted. No-op elsewhere.
    static void DisableHardwareAcceleration(wxWebView * webView);

    static void RecreateAll();
};

#endif // !slic3r_GUI_WebView_hpp_
