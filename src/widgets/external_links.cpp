#include "external_links.hpp"

#include "content/markdown.hpp"
#include "links.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

#include <Wt/Utils.h>
#include <Wt/WAnchor.h>
#include <Wt/WLink.h>

namespace ui
{
	namespace
	{
		constexpr std::string_view new_tab_rel = "noopener noreferrer";

		// The icon, the hidden " (opens in a new tab)" and the tooltip — the
		// icon helpers' own markup, so the name/tooltip/aria-hidden rules are
		// the ones every other icon control follows. The leading space keeps
		// the spoken name "FIRST (opens in a new tab)" rather than "FIRST(opens…".
		std::string new_tab_markup()
		{
			return detail::icon_control_markup(icon::external_link, " (opens in a new tab)", "Opens in a new tab", {});
		}

		// Through the link rather than setAttributeValue("target"): WAnchor
		// renders the target from its WLink, and would overwrite a hand-set
		// attribute with "_self" on its next update.
		//
		// Cleared first because WLink::operator== compares type and URL but
		// not the target, so setLink() with the same URL and a new target is
		// an early-return no-op and the anchor renders with no target at all.
		void mark_anchor_new_tab(Wt::WAnchor* anchor, const std::string& text)
		{
			Wt::WLink link = anchor->link();
			link.setTarget(Wt::LinkTarget::NewWindow);
			anchor->setLink(Wt::WLink{});
			anchor->setLink(link);
			anchor->setAttributeValue("rel", std::string{new_tab_rel});
			anchor->addStyleClass(std::string{external_link_class});
			detail::set_icon_markup(anchor, Wt::Utils::htmlEncode(text) + new_tab_markup());
			detail::require_tooltip_script();
		}
	} // namespace

	std::string render_markdown(std::string_view markdown, std::string_view site_url, own_links own)
	{
		const std::string html = content::markdown_to_html(markdown);

		// cmark's link form is fixed: `<a href="…">` or `<a href="…" title="…">`,
		// href first, both values attribute-escaped (so neither holds a '"'
		// or a '>'). Text content is escaped too, so the literal `<a href="`
		// only ever begins a real link, and CommonMark forbids a link inside
		// a link, so the next `</a>` is always this link's own.
		//
		// The href is judged as cmark wrote it, still HTML-escaped. Escaping
		// only touches '&' and quotes, which never occur in a host, so the
		// decision is the one the unescaped URL would get.
		constexpr std::string_view open  = R"(<a href=")";
		constexpr std::string_view close = "</a>";

		std::string out;
		out.reserve(html.size());
		std::size_t at = 0;
		while(true)
		{
			const auto start = html.find(open, at);
			if(start == std::string::npos)
			{
				break;
			}
			const auto href_begin = start + open.size();
			const auto href_end   = html.find('"', href_begin);
			const auto tag_end    = href_end == std::string::npos ? href_end : html.find('>', href_end);
			const auto end        = tag_end == std::string::npos ? tag_end : html.find(close, tag_end);
			if(end == std::string::npos)
			{
				break; // not cmark's shape; leave the rest untouched
			}

			const std::string_view href{html.data() + href_begin, href_end - href_begin};
			if(!(links::is_external(href, site_url) ||
			     (own == own_links::new_tab && links::is_own_page(href, site_url))))
			{
				out.append(html, at, end + close.size() - at);
				at = end + close.size();
				continue;
			}

			out.append(html, at, tag_end - at);
			out += R"( target="_blank" rel=")";
			out += new_tab_rel;
			out += R"(" class=")";
			out += external_link_class;
			out += '"';
			out.append(html, tag_end, end - tag_end); // the '>' and the link text
			out += new_tab_markup();
			out += close;
			at = end + close.size();
		}
		out.append(html, at);

		if(out.size() != html.size())
		{
			detail::require_tooltip_script();
		}
		return out;
	}

	void mark_external(Wt::WAnchor* anchor, const std::string& text, std::string_view site_url)
	{
		Wt::WLink link = anchor->link();
		if(link.type() != Wt::LinkType::Url || !links::is_external(link.url(), site_url))
		{
			set_plain_text(anchor, text);
			return;
		}

		mark_anchor_new_tab(anchor, text);
	}

	void mark_new_tab(Wt::WAnchor* anchor, const std::string& text)
	{
		mark_anchor_new_tab(anchor, text);
	}
} // namespace ui
