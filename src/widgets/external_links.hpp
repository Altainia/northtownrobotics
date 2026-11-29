#pragma once

#include <string>
#include <string_view>

namespace Wt
{
	class WAnchor;
}

// Rendering for links to other sites. links::is_external (src/links.hpp)
// decides; this marks.
//
// An external link opens in a new tab and says so, three ways at once:
// target="_blank" with rel="noopener noreferrer"; the external-link icon from
// the catalogue (widgets/icons.hpp) inside the anchor; and, from the same
// icon helper, a visually-hidden " (opens in a new tab)" that joins the
// link's accessible name plus the CSS tooltip "Opens in a new tab". Every
// caller that renders a link a person might follow off the site goes through
// one of the three functions below, so the rule and the markup each exist once.
//
// Both produce markup for TextFormat::XHTML, never UnsafeXHTML: Wt's filter
// keeps target, rel and class, and tests/test_external_links.cpp renders the
// output through it to prove so.
namespace ui
{
	// Whether this site's own pages are marked as well as other sites'.
	enum class own_links
	{
		same_tab,
		new_tab
	};

	// The anchor class the stylesheet and tooltip.js key on.
	inline constexpr std::string_view external_link_class = "external-link";

	// content::markdown_to_html, then every <a> whose href is external gains
	// target, rel and the external-link class, and the icon markup just
	// before its </a>. href and title values are never altered, and the link
	// text is not re-escaped — it is cmark's output, already HTML.
	//
	// `site_url` is the resolved NORTHTOWN_SITE_URL.
	//
	// With `own_links::new_tab`, a link to one of this site's own pages
	// (links::is_own_page) is marked exactly the same way: for text shown
	// inside a popup, where a same-tab link would lose the popup.
	std::string render_markdown(std::string_view markdown, std::string_view site_url,
	                            own_links own = own_links::same_tab);

	// Sets `anchor`'s content to `text` (plain text, escaped) and, when its
	// link is external, opens it in a new tab with the icon, hidden text and
	// tooltip. An internal link gets the text and nothing else.
	//
	// Call it after the anchor's link is set: the link is what it judges.
	// A later setStyleClass on the anchor drops "external-link"; use addStyleClass.
	void mark_external(Wt::WAnchor* anchor, const std::string& text, std::string_view site_url);

	// Marks `anchor` as opening in a new tab whatever its link, with the same
	// markup as mark_external (they share one helper). Sets `text` (escaped).
	void mark_new_tab(Wt::WAnchor* anchor, const std::string& text);
} // namespace ui
