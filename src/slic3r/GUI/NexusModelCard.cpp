#include "NexusModelCard.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_Factories.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "NexusCard.hpp"
#include "NexusModelSites.hpp"
#include "NexusTheme.hpp"
#include "NexusTile.hpp"
#include "Plater.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StateColor.hpp"
#include "Widgets/StaticBox.hpp"
#include "Widgets/WebView.hpp"
#include "format.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Utils.hpp"
#include "wxExtensions.hpp"

#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include <wx/base64.h>
#include <wx/control.h>
#include <wx/cursor.h>
#include <wx/dcbuffer.h>
#include <wx/dcgraph.h>
#include <wx/filename.h>
#include <wx/mstream.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/utils.h>
#include <wx/webview.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <string>

namespace Slic3r { namespace GUI {

static Plater* plater() { return wxGetApp().plater(); }

static constexpr int TILE_GAP     = 6;  // DIP, between the tiles
static constexpr int GALLERY_ICON = 56; // DIP, pictures of the gallery tiles

NexusModelCard::NexusModelCard(wxWindow* parent, wxBoxSizer* sizer, int card_margin, int card_spacing)
    : m_parent(parent), m_sizer(sizer)
{
    m_title = new StaticBox(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE);
    m_title->SetBackgroundColor(wxColour(NEXUS_CARD));
    m_title->SetCornerRadius(0);

    m_icon = new ScalableButton(m_title, wxID_ANY, "nexus_card_model", wxEmptyString, wxDefaultSize, wxDefaultPosition,
                                wxBU_EXACTFIT | wxNO_BORDER, false, NEXUS_CARD_ICON);
    m_title_text = new Label(m_title, _L("Model"), LB_PROPAGATE_MOUSE_EVENT | wxST_ELLIPSIZE_END);
    m_title_text->SetFont(Label::Body_16);

    m_help_btn = new ScalableButton(m_title, wxID_ANY, "help", wxEmptyString, wxDefaultSize, wxDefaultPosition,
                                    wxBU_EXACTFIT | wxNO_BORDER, false, 18);
    m_help_btn->SetToolTip(_L("Wiki"));
    m_help_btn->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxLaunchDefaultBrowser("https://orcaslicer.com/wiki", wxBROWSER_NEW_WINDOW); });

    auto*     title = new wxBoxSizer(wxHORIZONTAL);
    title->Add(m_icon, 0, wxALIGN_CENTER | wxLEFT, m_parent->FromDIP(NEXUS_CARD_ICON_INSET));
    title->AddSpacer(m_parent->FromDIP(SidebarProps::ElementSpacing()));
    title->Add(nexus_card_title_text(m_title_text), 1, wxALIGN_CENTER | wxRIGHT, m_parent->FromDIP(SidebarProps::WideSpacing()));
    title->Add(m_help_btn, 0, wxALIGN_CENTER);
    // A green check while the plate holds a model; the card folds when the first model arrives (on_done).
    m_step = nexus_step_indicator(m_title);
    m_step->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle(); });
    title->Add(m_step, 0, wxALIGN_CENTER | wxLEFT, m_parent->FromDIP(SidebarProps::WideSpacing()));
    title->AddSpacer(m_parent->FromDIP(SidebarProps::TitlebarMargin()));
    title->SetMinSize(-1, m_parent->FromDIP(NEXUS_CARD_TITLE_H));
    m_title->SetSizer(title);
    m_title->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) { toggle(); });
    m_title->Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent&) { toggle(); });

    m_content = new wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL);
    m_content->SetBackgroundColour(nexus_card_colour());
    if (!build_web_content(m_content))
        build_content(m_content);
    if (wxGetApp().app_config->get_bool("nexus_model_card_folded"))
        m_content->Hide();

    sizer->Add(m_title, 0, wxEXPAND | wxLEFT | wxRIGHT, card_margin);
    sizer->Add(m_content, 0, wxEXPAND | wxLEFT | wxRIGHT, card_margin);
    sizer->AddSpacer(card_spacing);
}

void NexusModelCard::build_content(wxWindow* parent)
{
    auto* content = new wxBoxSizer(wxVERTICAL);
    const int gap = parent->FromDIP(TILE_GAP);

    auto add_tile = [&](wxWindow* tile_parent, wxSizer* row, const wxString& label, const std::string& icon, int icon_px,
                        std::function<void(NexusTile*)> on_click) {
        auto* tile = new NexusTile(tile_parent, label, icon, icon_px, std::move(on_click));
        m_tiles.push_back(tile);
        row->Add(tile, 1, wxEXPAND);
        return tile;
    };

    // Projects. One Open tile for projects and models: Plater::add_file() asks for a 3mf whether to open the
    // project or import its geometry, and imports the other formats into the current project.
    auto* projects = new wxGridSizer(2, gap, gap);
    add_tile(parent, projects, _L("New Project"), "nexus_tile_new", 34, [](NexusTile*) { plater()->new_project(); });
    add_tile(parent, projects, _L("Open"), "nexus_tile_open", 34, [](NexusTile*) { plater()->add_file(); })
        ->SetToolTip(_L("Open a project or import models"));
    content->Add(projects, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, gap);

    // The model sites, in the slicer's browser window: a model downloaded there lands on the plate.
    auto* sites = new wxGridSizer(3, gap, gap);
    add_tile(parent, sites, wxString::FromUTF8("MakerWorld"), "nexus_tile_web", 34,
             [](NexusTile*) { NexusModelSites::open(NexusModelSites::Site::MakerWorld); });
    add_tile(parent, sites, wxString::FromUTF8("Printables"), "nexus_tile_web", 34,
             [](NexusTile*) { NexusModelSites::open(NexusModelSites::Site::Printables); });
    add_tile(parent, sites, wxString::FromUTF8("Thingiverse"), "nexus_tile_web", 34,
             [](NexusTile*) { NexusModelSites::open(NexusModelSites::Site::Thingiverse); });
    content->Add(sites, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, gap);

    // A gallery of the recent projects, pictured by their thumbnails and newest first (update_recent()), then the
    // handy test models (Add Handy models in the plate's context menu). It shows two rows and scrolls; Show more
    // opens it to all tiles at once. The Home page (the account button in the workspace's top right corner) lists
    // all recent projects and can remove them; the built-in shapes stay in the plate's context menu (Add Primitive).
    m_gallery = new wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_gallery->SetBackgroundColour(nexus_card_colour());
    m_gallery->SetScrollRate(0, parent->FromDIP(10));
    m_gallery_grid = new wxGridSizer(3, gap, gap);
    m_gallery->SetSizer(m_gallery_grid);
    const auto& handy = MenuFactory::handy_models();
    for (size_t i = 0; i < handy.size(); ++i)
        add_tile(m_gallery, m_gallery_grid, _(handy[i].label), std::string("nexus_handy_") + handy[i].key, GALLERY_ICON,
                 [i](NexusTile*) { MenuFactory::load_handy_model(i); });
    content->Add(m_gallery, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, gap);

    m_more = new Label(parent, Label::Body_11, _L("Show more"));
    m_more->SetForegroundColour(StateColor::darkModeColorFor(wxColour(NEXUS_ACCENT_TEXT)));
    m_more->SetCursor(wxCursor(wxCURSOR_HAND));
    m_more->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent&) {
        m_gallery_open = !m_gallery_open;
        update_gallery_height();
    });
    content->Add(m_more, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP | wxBOTTOM, gap);

    parent->SetSizer(content);
    update_recent();
    update_gallery_height(); // update_recent() lays out only a changed list
    parent->Bind(wxEVT_IDLE, [this](wxIdleEvent& e) {
        e.Skip();
        update_recent();
        update_step();
    });
}

void NexusModelCard::update_gallery_height()
{
    static constexpr int CLOSED_ROWS = 2;
    const int gap    = m_parent->FromDIP(TILE_GAP);
    const int row_h  = m_parent->FromDIP(NexusTile::min_height(GALLERY_ICON));
    const int tiles  = int(m_gallery_grid->GetItemCount());
    const int all    = (tiles + 2) / 3;
    const int rows   = m_gallery_open ? all : std::min(all, CLOSED_ROWS);
    m_more->Show(all > CLOSED_ROWS);
    m_more->SetLabel(m_gallery_open ? _L("Show less") : _L("Show more"));
    m_gallery->SetMinSize(wxSize(-1, rows * row_h + std::max(0, rows - 1) * gap));
    m_gallery->FitInside();
    m_content->Layout();
    m_sizer->Layout();
    m_parent->Layout();
    m_parent->Refresh();
}

void NexusModelCard::update_recent()
{
    MainFrame* frame = wxGetApp().mainframe;
    if (frame == nullptr)
        return;
    const auto&           history = frame->recent_projects();
    std::vector<wxString> files;
    for (size_t i = 0; i < history.GetCount(); ++i)
        files.push_back(history.GetHistoryFile(i));
    if (files == m_recent_files && m_recent_thumbs == (history.GetCount() > 0 && !history.GetThumbnail(0).empty()))
        return;
    m_recent_files  = files;
    m_recent_thumbs = history.GetCount() > 0 && !history.GetThumbnail(0).empty(); // thumbnails load after startup
    if (m_web != nullptr) {
        push_web_state();
        return;
    }

    for (NexusTile* tile : m_recent_tiles) {
        m_tiles.erase(std::remove(m_tiles.begin(), m_tiles.end(), tile), m_tiles.end());
        m_gallery_grid->Detach(tile);
        tile->Destroy();
    }
    m_recent_tiles.clear();

    for (size_t i = 0; i < files.size(); ++i) {
        const std::string& png = history.GetThumbnail(i);
        wxImage            picture;
        if (!png.empty()) {
            wxMemoryInputStream stream(png.data(), png.size());
            picture.LoadFile(stream, wxBITMAP_TYPE_PNG);
        }
        const wxString path = files[i];
        auto on_click = [frame, i, path](NexusTile*) { frame->open_recent_project(i, path); };
        auto* tile = picture.IsOk() ? new NexusTile(m_gallery, wxFileName(path).GetName(), picture, GALLERY_ICON, on_click)
                                    : new NexusTile(m_gallery, wxFileName(path).GetName(), "nexus_tile_open", GALLERY_ICON, on_click);
        tile->SetToolTip(path);
        m_gallery_grid->Insert(i, tile, 1, wxEXPAND);
        m_recent_tiles.push_back(tile);
        m_tiles.push_back(tile);
    }
    update_gallery_height();
}

void NexusModelCard::update_step()
{
    Plater* p = plater();
    if (p == nullptr)
        return;
    const auto& objects   = p->model().objects;
    const bool  has_model = !objects.empty();
    // Web-Slicer: the title names the model, or counts the models, once there is one.
    const wxString title = !has_model ? _L("Model") :
                           objects.size() == 1 ? wxString::FromUTF8(objects.front()->name) :
                                                 format_wxstr(_L_PLURAL("%1% model", "%1% models", int(objects.size())), objects.size());
    if (title != m_title_text->GetLabel()) {
        m_title_text->SetLabel(title);
        m_title->Layout();
    }
    if (has_model == m_has_model)
        return;
    m_has_model = has_model;
    nexus_set_step_done(m_step, has_model);
    if (has_model && on_done)
        on_done();
}

bool NexusModelCard::is_open() const { return m_content->IsShown(); }

void NexusModelCard::set_open(bool open)
{
    if (open != m_content->IsShown())
        toggle();
}

void NexusModelCard::toggle()
{
    const bool show = !m_content->IsShown();
    wxGetApp().app_config->set_bool("nexus_model_card_folded", !show);
    NexusFoldAnimation::run(m_content, show, [this] {
        m_sizer->Layout();
        m_parent->Refresh();
    });
}

std::vector<wxWindow*> NexusModelCard::card_windows() const { return {m_title, m_content}; }

void NexusModelCard::msw_rescale()
{
    m_title->GetSizer()->SetMinSize(-1, m_parent->FromDIP(NEXUS_CARD_TITLE_H));
    for (ScalableButton* btn : {m_icon, m_help_btn, m_step})
        btn->msw_rescale();
    for (NexusTile* tile : m_tiles)
        tile->msw_rescale();
}

void NexusModelCard::sys_color_changed()
{
    m_content->SetBackgroundColour(nexus_card_colour());
    push_web_state();
    msw_rescale();
    m_content->Refresh();
}

// --- The web content ------------------------------------------------------------------------------------------

// The model card's content is a web page where the system has a web view. "nexus_web_cards" = 0 in the app config
// keeps the native tiles.
static bool web_cards_available()
{
    if (wxGetApp().app_config->get("nexus_web_cards") == "0")
        return false;
#if wxUSE_WEBVIEW_EDGE
    return WebView::CheckWebViewRuntime();
#else
    return wxWebView::IsBackendAvailable(wxWebViewBackendDefault);
#endif
}

// The markup of an icon of resources/images, put into the page as is so the page colours its strokes.
static std::string icon_svg(const std::string& name)
{
    boost::nowide::ifstream in((boost::filesystem::path(resources_dir()) / "images" / (name + ".svg")).string(), std::ios::binary);
    return in ? std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) : std::string();
}

static std::string utf8(const wxString& s) { return std::string(s.ToUTF8().data()); }

bool NexusModelCard::build_web_content(wxWindow* parent)
{
    if (!web_cards_available())
        return false;
    m_web = WebView::CreateWebView(parent, wxEmptyString);
    if (m_web == nullptr)
        return false;
    m_web->EnableContextMenu(false);
    // With GPU compositing, WebKitGTK left the top of the view unpainted after the card unfolded.
    WebView::DisableHardwareAcceleration(m_web);
    // About the closed card's height, until the page reports its own.
    m_web->SetMinSize(wxSize(-1, parent->FromDIP(354)));
    m_web->Bind(wxEVT_WEBVIEW_LOADED, [this](wxWebViewEvent&) {
        m_web_loaded = true;
        push_web_state();
    });
    m_web->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED, &NexusModelCard::on_web_message, this);
#ifdef __WXGTK__
    // The page never scrolls: the wheel scrolls the sidebar. WebKitGTK passes the wheel neither to the page nor
    // to wx, so it is taken from GTK before WebKit sees it. Elsewhere the page sends it (nexus_card_wheel).
    g_signal_connect(m_web->GetHandle(), "scroll-event", G_CALLBACK(on_gtk_scroll), this);
#endif

    // The page is local and opens nothing itself; links go to the system browser.
    m_web->Bind(wxEVT_WEBVIEW_NAVIGATING, [](wxWebViewEvent& evt) {
        const wxString url = evt.GetURL();
        if (url.StartsWith("http://") || url.StartsWith("https://")) {
            evt.Veto();
            wxLaunchDefaultBrowser(url);
        }
    });
    m_web->Bind(wxEVT_WEBVIEW_NEWWINDOW, [](wxWebViewEvent& evt) { wxLaunchDefaultBrowser(evt.GetURL()); });

    auto* content = new wxBoxSizer(wxVERTICAL);
    content->Add(m_web, 0, wxEXPAND);
    parent->SetSizer(content);
    WebView::LoadUrl(m_web, file_url_from_path(boost::filesystem::path(resources_dir()) / "web" / "nexus" / "model_card.html"));

    parent->Bind(wxEVT_IDLE, [this](wxIdleEvent& e) {
        e.Skip();
        update_recent();
        update_step();
    });
    return true;
}

// Sends the tiles, their strings and the theme to the page, which draws them anew.
void NexusModelCard::push_web_state()
{
    if (m_web == nullptr || !m_web_loaded)
        return;
    using json = nlohmann::json;
    const auto icon_tile = [](const std::string& id, const wxString& label, const std::string& icon, const wxString& tip = {}) {
        return json{{"id", id}, {"label", utf8(label)}, {"svg", icon_svg(icon)}, {"tip", utf8(tip.empty() ? label : tip)}};
    };

    json projects = json::array({icon_tile("new", _L("New Project"), "nexus_tile_new"),
                                 icon_tile("open", _L("Open"), "nexus_tile_open", _L("Open a project or import models"))});
    json sites    = json::array({icon_tile("site:0", wxString::FromUTF8("MakerWorld"), "nexus_tile_web"),
                                 icon_tile("site:1", wxString::FromUTF8("Printables"), "nexus_tile_web"),
                                 icon_tile("site:2", wxString::FromUTF8("Thingiverse"), "nexus_tile_web")});

    // The recent projects with their thumbnails, newest first, then the handy test models.
    json       gallery = json::array();
    MainFrame* frame   = wxGetApp().mainframe;
    for (size_t i = 0; i < m_recent_files.size(); ++i) {
        const wxString& path = m_recent_files[i];
        json tile = icon_tile("recent:" + std::to_string(i), wxFileName(path).GetName(), "nexus_tile_open", path);
        const std::string png = frame != nullptr && i < frame->recent_projects().GetCount() ? frame->recent_projects().GetThumbnail(i) :
                                                                                              std::string();
        if (!png.empty())
            tile["img"] = "data:image/png;base64," + utf8(wxBase64Encode(png.data(), png.size()));
        gallery.push_back(std::move(tile));
    }
    const auto& handy = MenuFactory::handy_models();
    for (size_t i = 0; i < handy.size(); ++i) {
        const auto picture = boost::filesystem::path(resources_dir()) / "images" / (std::string("nexus_handy_") + handy[i].key + ".png");
        gallery.push_back(json{{"id", "handy:" + std::to_string(i)},
                               {"label", utf8(_(handy[i].label))},
                               {"img", utf8(file_url_from_path(picture))}});
    }

    const json state = {
        {"dark", wxGetApp().dark_mode()},
        {"card", utf8(nexus_card_colour().GetAsString(wxC2S_HTML_SYNTAX))},
        {"more", utf8(_L("Show more"))},
        {"less", utf8(_L("Show less"))},
        {"sections", json::array({json{{"cols", 2}, {"tiles", projects}}, json{{"cols", 3}, {"tiles", sites}}})},
        {"gallery", gallery},
    };
    // ASCII only, so no character of a name can end the script.
    WebView::RunScript(m_web, wxString::FromUTF8("window.nexusCard && window.nexusCard.render(" + state.dump(-1, ' ', true) + ");"));
}

void NexusModelCard::on_web_message(wxWebViewEvent& evt)
{
    const nlohmann::json msg = nlohmann::json::parse(utf8(evt.GetString()), nullptr, false);
    if (!msg.is_object() || !msg.contains("command") || !msg["command"].is_string())
        return;
    const std::string command = msg["command"].get<std::string>();
    if (command == "nexus_card_ready") {
        m_web_loaded = true;
        push_web_state();
    } else if (command == "nexus_card_click" && msg.contains("id") && msg["id"].is_string()) {
        // After the click, not inside the web view's message, as the native tiles (a dialog may open).
        const std::string id = msg["id"].get<std::string>();
        m_web->CallAfter([this, id] { on_web_click(id); });
    } else if (command == "nexus_card_height" && msg.contains("height") && msg["height"].is_number()) {
        const int h = m_web->FromDIP(std::max(0, msg["height"].get<int>()));
        if (h != m_web->GetMinSize().y) {
            m_web->SetMinSize(wxSize(-1, h));
            m_content->Layout();
            m_sizer->Layout();
            m_parent->Layout();
            if (auto* scrolled = dynamic_cast<wxScrolledWindow*>(m_parent))
                scrolled->FitInside();
            m_parent->Refresh();
        }
    } else if (command == "nexus_card_wheel" && msg.contains("dy") && msg["dy"].is_number()) {
        // The web view takes the wheel; the sidebar scrolls as it would under a native card.
        for (wxWindow* w = m_parent; w != nullptr; w = w->GetParent())
            if (auto* scrolled = dynamic_cast<wxScrolledWindow*>(w)) {
                int x = 0, y = 0, ppu_x = 0, ppu_y = 0;
                scrolled->GetViewStart(&x, &y);
                scrolled->GetScrollPixelsPerUnit(&ppu_x, &ppu_y);
                if (ppu_y > 0)
                    scrolled->Scroll(-1, y + int(std::lround(msg["dy"].get<double>() * m_web->FromDIP(100) / 100.0 / ppu_y)));
                break;
            }
    }
}

#ifdef __WXGTK__
// A wheel turn over the web view, as a wheel event of the sidebar: it scrolls as under a native card.
gboolean NexusModelCard::on_gtk_scroll(GtkWidget*, GdkEventScroll* event, gpointer card_ptr)
{
    auto*  card  = static_cast<NexusModelCard*>(card_ptr);
    double steps = 0.; // notches down
    if (event->direction == GDK_SCROLL_DOWN)
        steps = 1.;
    else if (event->direction == GDK_SCROLL_UP)
        steps = -1.;
    else if (event->direction == GDK_SCROLL_SMOOTH)
        steps = event->delta_y;
    else
        return FALSE; // a sideways turn: the page's
    wxMouseEvent wheel(wxEVT_MOUSEWHEEL);
    wheel.SetEventObject(card->m_parent);
    wheel.m_wheelAxis       = wxMOUSE_WHEEL_VERTICAL;
    wheel.m_wheelDelta      = 120;
    wheel.m_wheelRotation   = int(std::lround(-steps * 120.));
    wheel.m_linesPerAction  = 3;
    if (wheel.m_wheelRotation != 0)
        card->m_parent->GetEventHandler()->ProcessEvent(wheel);
    return TRUE;
}
#endif

void NexusModelCard::on_web_click(const std::string& id)
{
    const auto index = [&id](const char* prefix) -> long {
        const size_t n = std::char_traits<char>::length(prefix);
        return id.compare(0, n, prefix) == 0 ? std::strtol(id.c_str() + n, nullptr, 10) : -1;
    };
    if (id == "new")
        plater()->new_project();
    else if (id == "open")
        plater()->add_file();
    else if (long site = index("site:"); site >= 0 && site <= 2)
        NexusModelSites::open(site == 0 ? NexusModelSites::Site::MakerWorld :
                              site == 1 ? NexusModelSites::Site::Printables :
                                          NexusModelSites::Site::Thingiverse);
    else if (long recent = index("recent:"); recent >= 0 && size_t(recent) < m_recent_files.size()) {
        if (MainFrame* frame = wxGetApp().mainframe)
            frame->open_recent_project(size_t(recent), m_recent_files[size_t(recent)]);
    } else if (long handy = index("handy:"); handy >= 0 && size_t(handy) < MenuFactory::handy_models().size())
        MenuFactory::load_handy_model(size_t(handy));
}

}} // namespace Slic3r::GUI
