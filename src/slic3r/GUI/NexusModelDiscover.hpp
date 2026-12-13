#pragma once

#include "GUI_Utils.hpp"

#include <wx/gdicmn.h>

#include <memory>
#include <string>

class wxWebView;
class wxWebViewEvent;

namespace Slic3r { namespace GUI {

// Nexus: the "Discover models" window, a wall of model pictures from the model platforms in the manner of
// Pinterest, opened from the model card. The wall is a web page (resources/web/nexus/discover.html); this window
// fetches the models for it and acts on its clicks. Thingiverse is searched through its public API with the user's
// app token. MakerWorld and Printables offer no API for other programs, so their chips open the site in the
// slicer's browser window (NexusModelSites). A model goes onto the plate through the slicer's downloader.
class NexusModelDiscover : public DPIFrame
{
public:
    // Shows the window, creating it on first use.
    static void open();
    // False where the system has no web view to show the page.
    static bool available();

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;

private:
    explicit NexusModelDiscover(wxWindow* parent);
    ~NexusModelDiscover() override;

    void on_message(wxWebViewEvent& evt);
    void push_init();
    void search(const std::string& query, const std::string& sort, int page, int seq);
    void details(const std::string& id);
    // Runs `script` in the page of `self` on the GUI thread, if that window still exists then. Callable from any thread.
    static void run_later(NexusModelDiscover* self, std::weak_ptr<bool> alive, std::string script);

    wxWebView*            m_web{nullptr};
    bool                  m_loaded{false};
    std::shared_ptr<bool> m_alive{std::make_shared<bool>(true)};
    static NexusModelDiscover* s_instance;
};

}} // namespace Slic3r::GUI
