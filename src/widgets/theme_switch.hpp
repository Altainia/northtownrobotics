#pragma once

#include <Wt/WContainerWidget.h>

#include <memory>
#include <string>

#include "theme.hpp"

// The footer's Dark · Auto · Light switch.
//
// Three PLAIN links (LinkType::Url, never InternalPath) to the stateless
// /theme/<choice>?return=<path> resource, so a visitor without JavaScript
// follows one, gets the cookie, and is 303'd back to the page they were on.
// resources/js/theme.js takes the same links over when scripts run: it
// intercepts the click before Wt sees it, switches <html data-theme> in place,
// writes the cookie and moves aria-current. No Wt session is involved either
// way, which is why these are not Wt signals.
namespace ui
{
	// <nav aria-labelledby="theme-switch-label"> holding a visible "Theme"
	// label and a list of the three links, each with data-theme-choice="<c>".
	// `current` gets aria-current="true", the other two "false".
	std::unique_ptr<Wt::WContainerWidget> make_theme_switch(theme::choice current, const std::string& return_path);

	// Re-points every link's `return` at `return_path`, in place: the same
	// anchors, only their hrefs. It never touches aria-current, because once
	// theme.js has switched the theme the server's session-start choice is
	// stale, and re-applying it would mark the wrong link.
	void set_theme_return(Wt::WContainerWidget* theme_switch, const std::string& return_path);
} // namespace ui
