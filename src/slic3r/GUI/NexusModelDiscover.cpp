#include "NexusModelDiscover.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "NexusModelSites.hpp"
#include "NexusTheme.hpp"
#include "Widgets/StateColor.hpp"
#include "Widgets/WebView.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/format.hpp"
#include "slic3r/Utils/Http.hpp"

#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>

#include <wx/sizer.h>
#include <wx/webview.h>

#include <wx/utils.h>

#include <algorithm>
#include <utility>

namespace Slic3r { namespace GUI {

NexusModelDiscover* NexusModelDiscover::s_instance = nullptr;

namespace {

using json = nlohmann::json;

constexpr int         PER_PAGE      = 30;
constexpr const char* THINGIVERSE   = "Thingiverse";
constexpr const char* API           = "https://api.thingiverse.com";
// App config key of the user's Thingiverse app token.
constexpr const char* TOKEN_KEY     = "nexus_thingiverse_token";

std::string token() { return wxGetApp().app_config->get(TOKEN_KEY); }

// A string field of `j`, or "" when it is missing or not a string.
std::string str(const json& j, const char* key)
{
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// A Thingiverse thing as the page's item.
json to_item(const json& thing)
{
    std::string image = str(thing, "preview_image");
    if (image.empty())
        image = str(thing, "thumbnail");
    if (image.empty() || !thing.contains("id"))
        return nullptr;
    json        creator = thing.value("creator", json::object());
    std::string author  = str(creator, "name");
    json item = {{"id", thing["id"].is_string() ? thing["id"].get<std::string>() : std::to_string(thing["id"].get<long long>())},
                 {"platform", THINGIVERSE},
                 {"title", str(thing, "name")},
                 {"author", author},
                 {"avatar", str(creator, "thumbnail")},
                 {"image", image},
                 {"url", str(thing, "public_url")}};
    if (auto likes = thing.find("like_count"); likes != thing.end() && likes->is_number())
        item["likes"] = *likes;
    return item;
}

std::string call(const char* fn, const json& arg)
{
    // ASCII only, so no character of a name can end the script.
    return std::string("window.nexusDiscover && window.nexusDiscover.") + fn + "(" + arg.dump(-1, ' ', true) + ");";
}

} // namespace

bool NexusModelDiscover::available()
{
#ifdef _WIN32
    return WebView::CheckWebViewRuntime();
#else
    return wxWebView::IsBackendAvailable(wxWebViewBackendDefault);
#endif
}

void NexusModelDiscover::open()
{
    if (s_instance == nullptr)
        s_instance = new NexusModelDiscover(wxGetApp().mainframe);
    else
        s_instance->push_init(); // the theme may have changed since
    s_instance->Show();
    s_instance->Raise();
}

NexusModelDiscover::NexusModelDiscover(wxWindow* parent)
    : DPIFrame(parent, wxID_ANY, _L("Discover models"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_FRAME_STYLE | wxFRAME_FLOAT_ON_PARENT)
{
    SetBackgroundColour(StateColor::darkModeColorFor(wxColour(NEXUS_CARD)));
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    m_web       = WebView::CreateWebView(this, "");
    if (m_web != nullptr) {
        m_web->EnableContextMenu(false);
        m_web->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED, &NexusModelDiscover::on_message, this);
        m_web->Bind(wxEVT_WEBVIEW_LOADED, [this](wxWebViewEvent&) { m_loaded = true; push_init(); });
        // Links stay out of this page: the page itself asks for model pages through messages.
        m_web->Bind(wxEVT_WEBVIEW_NAVIGATING, [](wxWebViewEvent& evt) {
            if (evt.GetURL().Lower().StartsWith("http")) {
                evt.Veto();
                wxLaunchDefaultBrowser(evt.GetURL());
            }
        });
        m_web->Bind(wxEVT_WEBVIEW_NEWWINDOW, [](wxWebViewEvent& evt) { wxLaunchDefaultBrowser(evt.GetURL()); });
        sizer->Add(m_web, 1, wxEXPAND);
        const auto page = boost::filesystem::path(resources_dir()) / "web" / "nexus" / "discover.html";
        WebView::LoadUrl(m_web, wxString::FromUTF8(file_url_from_path(page)));
    }
    SetSizer(sizer);
    SetMinSize(wxSize(FromDIP(560), FromDIP(480)));
    SetSize(wxSize(FromDIP(1180), FromDIP(820)));
    CenterOnParent();

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& evt) {
        // Kept with its wall for the next time.
        if (evt.CanVeto()) {
            evt.Veto();
            Hide();
        } else
            evt.Skip();
    });
}

NexusModelDiscover::~NexusModelDiscover()
{
    *m_alive = false;
    if (s_instance == this)
        s_instance = nullptr;
}

void NexusModelDiscover::on_dpi_changed(const wxRect& /*suggested_rect*/)
{
    Layout();
    Refresh();
}

void NexusModelDiscover::run_later(NexusModelDiscover* self, std::weak_ptr<bool> alive, std::string script)
{
    wxGetApp().CallAfter([self, alive = std::move(alive), script = std::move(script)] {
        if (auto a = alive.lock(); a && *a && self->m_web != nullptr)
            WebView::RunScript(self->m_web, wxString::FromUTF8(script));
    });
}

void NexusModelDiscover::push_init()
{
    if (m_web == nullptr || !m_loaded)
        return;
    const json strings = {
        {"search", _u8L("Search models")},
        {"sort", _u8L("Sort")},
        {"loading", _u8L("Loading models…")},
        {"empty", _u8L("No models found.")},
        {"error", _u8L("The models could not be loaded.")},
        {"retry", _u8L("Try again")},
        {"load", _u8L("Load")},
        {"load_plate", _u8L("Load onto the plate")},
        // TRN %1% is the name of a model platform, such as Thingiverse.
        {"open_on", _u8L("Open on %1%")},
        // TRN %1% is the name of a model platform, such as MakerWorld.
        {"site_tip", _u8L("%1% offers no search for other programs. Opens its website.")},
        {"likes", _u8L("Likes")},
        {"downloads", _u8L("Downloads")},
        {"license", _u8L("License")},
        {"close", _u8L("Close")},
        {"key_title", _u8L("Connect Thingiverse")},
        {"key_text", _u8L("Thingiverse needs an app token for its search. Create a free app on Thingiverse and paste its token here.")},
        {"key_placeholder", _u8L("Thingiverse app token")},
        {"key_save", _u8L("Save")},
        {"key_help", _u8L("Create an app on Thingiverse")},
    };
    const json state = {
        {"dark", wxGetApp().dark_mode()},
        {"t", strings},
        // Brand names, not translated. Only Thingiverse can be searched from here.
        {"platforms", json::array({json{{"id", THINGIVERSE}, {"color", "#1E6FD9"}, {"search", true}},
                                   json{{"id", "MakerWorld"}, {"color", "#1F8A3B"}, {"search", false}},
                                   json{{"id", "Printables"}, {"color", "#E8622B"}, {"search", false}}})},
        {"sorts", json::array({json{{"id", "popular"}, {"label", _u8L("Popular")}},
                               json{{"id", "newest"}, {"label", _u8L("Newest")}},
                               json{{"id", "makes"}, {"label", _u8L("Most made")}}})},
    };
    WebView::RunScript(m_web, wxString::FromUTF8(call("init", state)));
}

void NexusModelDiscover::on_message(wxWebViewEvent& evt)
{
    const json msg = json::parse(into_u8(evt.GetString()), nullptr, false);
    if (!msg.is_object())
        return;
    const std::string command = str(msg, "command");
    if (command == "discover_ready") {
        m_loaded = true;
        push_init();
    } else if (command == "discover_search")
        search(str(msg, "q"), str(msg, "sort"), msg.value("page", 1), msg.value("seq", 0));
    else if (command == "discover_details")
        details(str(msg, "id"));
    else if (command == "discover_load") {
        // Thingiverse's archive of all the thing's files; the downloader unpacks it onto the plate.
        const std::string id = str(msg, "id");
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
            return;
        wxGetApp().start_download("orcaslicer://open?file=https://www.thingiverse.com/thing:" + id + "/zip");
        if (MainFrame* frame = wxGetApp().mainframe)
            frame->Raise();
    } else if (command == "discover_open") {
        const std::string url = str(msg, "url");
        if (url.rfind("https://", 0) == 0)
            NexusModelSites::open_url(wxString::FromUTF8(url));
    } else if (command == "discover_site") {
        const std::string site = str(msg, "site");
        if (site == "MakerWorld")
            NexusModelSites::open(NexusModelSites::Site::MakerWorld);
        else if (site == "Printables")
            NexusModelSites::open(NexusModelSites::Site::Printables);
    } else if (command == "discover_key") {
        std::string key = str(msg, "key");
        if (key.find_first_of(" \t\r\n") != std::string::npos)
            return;
        wxGetApp().app_config->set(TOKEN_KEY, key);
        wxGetApp().app_config->save();
    }
}

void NexusModelDiscover::search(const std::string& query, const std::string& sort, int page, int seq)
{
    const std::string key = token();
    // Taken here, on the GUI thread: the answers come on a worker thread.
    std::weak_ptr<bool> alive = m_alive;
    if (key.empty()) {
        run_later(this, alive, call("failed", json{{"seq", seq}, {"needKey", true}}));
        return;
    }
    const std::string order = sort == "newest" || sort == "makes" ? sort : "popular";
    const std::string url   = std::string(API) + "/search/" + Http::url_encode(query) + "?type=things&sort=" + order +
                            "&per_page=" + std::to_string(PER_PAGE) + "&page=" + std::to_string(std::max(page, 1));
    Http::get(url)
        .header("Authorization", "Bearer " + key)
        .timeout_connect(10)
        .timeout_max(30)
        .on_complete([this, alive, seq, page](std::string body, unsigned /*status*/) {
            const json data = json::parse(body, nullptr, false);
            // The search answers {total, hits: [...]}; a plain list is taken too.
            const json& things = data.is_object() && data.contains("hits") ? data["hits"] : data;
            json        items  = json::array();
            if (things.is_array())
                for (const json& thing : things)
                    if (json item = thing.is_object() ? to_item(thing) : json(); !item.is_null())
                        items.push_back(std::move(item));
            const bool more = things.is_array() && things.size() >= size_t(PER_PAGE);
            run_later(this, alive, call("results", json{{"seq", seq}, {"page", page}, {"items", items}, {"more", more}}));
        })
        .on_error([this, alive, seq](std::string /*body*/, std::string error, unsigned status) {
            BOOST_LOG_TRIVIAL(warning) << "Discover models: Thingiverse search failed, status " << status << ", " << error;
            json failure = {{"seq", seq}};
            if (status == 401 || status == 403) {
                failure["needKey"] = true;
                failure["message"] = _u8L("Thingiverse did not accept the app token. Check it and save it again.");
            } else
                // TRN %1% is the name of a model platform, such as Thingiverse.
                failure["message"] = Slic3r::format(_u8L("%1% could not be reached."), THINGIVERSE);
            run_later(this, alive, call("failed", failure));
        })
        .perform();
}

void NexusModelDiscover::details(const std::string& id)
{
    const std::string key = token();
    if (key.empty() || id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
        return;
    std::weak_ptr<bool> alive = m_alive;
    Http::get(std::string(API) + "/things/" + id)
        .header("Authorization", "Bearer " + key)
        .timeout_connect(10)
        .timeout_max(30)
        .on_complete([this, alive, id](std::string body, unsigned /*status*/) {
            const json thing = json::parse(body, nullptr, false);
            if (!thing.is_object())
                return;
            json d = {{"id", id}, {"license", str(thing, "license")}, {"description", str(thing, "description")}};
            if (auto n = thing.find("download_count"); n != thing.end() && n->is_number())
                d["downloads"] = *n;
            run_later(this, alive, call("details", d));
        })
        .on_error([](std::string, std::string error, unsigned status) {
            BOOST_LOG_TRIVIAL(warning) << "Discover models: Thingiverse details failed, status " << status << ", " << error;
        })
        .perform();
}

}} // namespace Slic3r::GUI
