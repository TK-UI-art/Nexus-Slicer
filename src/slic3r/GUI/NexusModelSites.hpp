#pragma once

#include "GUI_Utils.hpp"

#include <wx/gdicmn.h>
#include <wx/string.h>

class wxWebView;
class wxWebViewEvent;

namespace Slic3r { namespace GUI {

// Nexus: the model sites (MakerWorld, Printables, Thingiverse) in a browser window of the slicer, opened from the
// model card. A model the user downloads there, through a site's "Open in slicer" button or a file link, goes to
// the slicer's downloader, which puts it on the plate. One window serves all three sites.
class NexusModelSites : public DPIFrame
{
public:
    enum class Site { MakerWorld, Printables, Thingiverse };

    // Shows the window with `site`, creating it on first use.
    static void open(Site site);
    // Shows the window with the page at `url`, such as a model's page on one of the sites.
    static void open_url(const wxString& url);

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;

private:
    explicit NexusModelSites(wxWindow* parent);
    ~NexusModelSites() override;

    void load(Site site);
    void on_navigating(wxWebViewEvent& evt);
    void on_new_window(wxWebViewEvent& evt);
    // Hands `url` to the downloader when it opens or downloads a model; false for any other page.
    static bool take_model_link(const wxString& url);

    wxWebView* m_browser{nullptr};
    static NexusModelSites* s_instance;
};

}} // namespace Slic3r::GUI
