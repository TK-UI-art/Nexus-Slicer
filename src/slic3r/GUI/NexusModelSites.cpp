#include "NexusModelSites.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "NexusTheme.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/StateColor.hpp"
#include "Widgets/WebView.hpp"

#include <wx/sizer.h>
#include <wx/panel.h>
#include <wx/webview.h>

#include <array>
#include <cstddef>

namespace Slic3r { namespace GUI {

NexusModelSites* NexusModelSites::s_instance = nullptr;

namespace {

struct SiteInfo
{
    const char* name;
    const char* url;
};

// Brand names, not translated.
constexpr std::array<SiteInfo, 3> SITES{{
    {"MakerWorld", "https://makerworld.com/"},
    {"Printables", "https://www.printables.com/"},
    {"Thingiverse", "https://www.thingiverse.com/"},
}};

const SiteInfo& info(NexusModelSites::Site site) { return SITES[static_cast<size_t>(site)]; }

} // namespace

void NexusModelSites::open(Site site)
{
    if (s_instance == nullptr)
        s_instance = new NexusModelSites(wxGetApp().mainframe);
    s_instance->load(site);
    s_instance->Show();
    s_instance->Raise();
}

void NexusModelSites::open_url(const wxString& url)
{
    if (s_instance == nullptr)
        s_instance = new NexusModelSites(wxGetApp().mainframe);
    if (s_instance->m_browser != nullptr)
        WebView::LoadUrl(s_instance->m_browser, url);
    s_instance->Show();
    s_instance->Raise();
}

NexusModelSites::NexusModelSites(wxWindow* parent)
    : DPIFrame(parent, wxID_ANY, _L("Models"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_FRAME_STYLE | wxFRAME_FLOAT_ON_PARENT)
{
    SetBackgroundColour(StateColor::darkModeColorFor(wxColour(NEXUS_SIDEBAR_BG)));

    // The sites as pills above the page, and a back button (the sites navigate within the page).
    auto* bar   = new wxBoxSizer(wxHORIZONTAL);
    auto* back  = new Button(this, _L_CONTEXT("Back", "Navigation"));
    back->SetCornerRadius(FromDIP(14));
    back->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_browser != nullptr && m_browser->CanGoBack())
            m_browser->GoBack();
    });
    bar->Add(back, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    for (size_t i = 0; i < SITES.size(); ++i) {
        auto* pill = new Button(this, wxString::FromUTF8(SITES[i].name));
        pill->SetCornerRadius(FromDIP(14));
        pill->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) { load(static_cast<Site>(i)); });
        bar->Add(pill, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    }

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(bar, 0, wxALL, FromDIP(8));
    m_browser = WebView::CreateWebView(this, wxString::FromUTF8(info(Site::MakerWorld).url));
    if (m_browser != nullptr) {
        m_browser->Bind(wxEVT_WEBVIEW_NAVIGATING, &NexusModelSites::on_navigating, this);
        m_browser->Bind(wxEVT_WEBVIEW_NEWWINDOW, &NexusModelSites::on_new_window, this);
        sizer->Add(m_browser, 1, wxEXPAND);
    }
    SetSizer(sizer);
    SetMinSize(wxSize(FromDIP(640), FromDIP(480)));
    SetSize(wxSize(FromDIP(1100), FromDIP(800)));
    CenterOnParent();

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& evt) {
        // Kept for the next site, with its logins and history.
        if (evt.CanVeto()) {
            evt.Veto();
            Hide();
        } else
            evt.Skip();
    });
}

NexusModelSites::~NexusModelSites()
{
    if (s_instance == this)
        s_instance = nullptr;
}

void NexusModelSites::on_dpi_changed(const wxRect& /*suggested_rect*/)
{
    Layout();
    Refresh();
}

void NexusModelSites::load(Site site)
{
    if (m_browser != nullptr)
        WebView::LoadUrl(m_browser, wxString::FromUTF8(info(site).url));
}

bool NexusModelSites::take_model_link(const wxString& url)
{
    const wxString lower = url.Lower();
    // The "Open in slicer" buttons: Printables opens PrusaSlicer, MakerWorld Bambu Studio and Thingiverse Cura
    // links, which the downloader understands (Downloader::start_download).
    for (const char* scheme : {"orcaslicer://", "prusaslicer://", "bambustudio://", "bambustudioopen://", "cura://"})
        if (lower.StartsWith(scheme)) {
            wxGetApp().start_download(into_u8(url));
            return true;
        }
    if (!lower.StartsWith("http://") && !lower.StartsWith("https://"))
        return false;
    // A link to a model file, or to Thingiverse's archive of a thing's files.
    wxString path = lower.BeforeFirst('?').BeforeFirst('#');
    bool     model = path.EndsWith("/zip");
    for (const char* ext : {".stl", ".3mf", ".step", ".stp", ".obj", ".amf", ".zip"})
        model = model || path.EndsWith(ext);
    if (!model)
        return false;
    wxGetApp().start_download("orcaslicer://open?file=" + into_u8(url));
    return true;
}

void NexusModelSites::on_navigating(wxWebViewEvent& evt)
{
    if (take_model_link(evt.GetURL())) {
        evt.Veto();
        // The model lands on the plate in the main window.
        if (MainFrame* frame = wxGetApp().mainframe)
            frame->Raise();
    }
}

void NexusModelSites::on_new_window(wxWebViewEvent& evt)
{
    // Pages opened in a new window stay in this one.
    evt.Veto();
    if (take_model_link(evt.GetURL())) {
        if (MainFrame* frame = wxGetApp().mainframe)
            frame->Raise();
    } else if (m_browser != nullptr)
        WebView::LoadUrl(m_browser, evt.GetURL());
}

}} // namespace Slic3r::GUI
