#include "documents_view.hpp"

#include <Wt/WAnchor.h>

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "auth/capability.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "documents/highlight.hpp"
#include "documents/link_address.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/external_links.hpp"
#include "widgets/icons.hpp"
#include "widgets/page_link.hpp"
#include "widgets/render_context.hpp"
#include "widgets/ui_text.hpp"

namespace documents
{
	namespace
	{
		constexpr std::string_view unseen_words = "Highlighted since your last visit";

		// One document as the page draws it, under its heading (ids
		// "document-…") or in the Highlighted section ("highlighted-document-…",
		// with "Under <heading>"). `unseen`: the dot before the title, its
		// words visually hidden there (read just before the title in reading
		// order, and the link's description), never colour alone, and shown
		// on hover or focus.
		void add_document(Wt::WContainerWidget* list, const document_entry& d, const auth::session_data& session,
		                  std::string_view site_url, const std::string& prefix, bool unseen,
		                  const std::string& under = {})
		{
			const auto  id   = std::to_string(d.id);
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("document-item");

			// The title line: a tooltip holder (ui::add_tooltip_beside) when it
			// carries the dot, so hovering it or focusing the link shows the
			// dot's words.
			auto* const line = item->addNew<Wt::WContainerWidget>();
			line->setHtmlTagName("span");
			line->setStyleClass("document-title-line");
			if(unseen)
			{
				auto* const dot = line->addNew<Wt::WContainerWidget>();
				dot->setHtmlTagName("span");
				dot->setStyleClass("document-unseen-dot");
				dot->setId(prefix + "-unseen-" + id);
				auto* const words = ui::add_text(dot, std::string{unseen_words}, "visually-hidden");
				words->setId(prefix + "-unseen-text-" + id);
			}

			// A file is a download: the resource's own Content-Disposition
			// makes the browser save it, so the link stays in this tab,
			// unmarked. The empty download attribute (the server's name kept)
			// makes the click a download from the start rather than a
			// navigation the browser turns into one: Firefox, opening an image
			// or a PDF itself, left the page's connection to Wt hanging
			// otherwise. A link opens its address, marked and in a new tab when
			// it leads off the site (ui::mark_external); an address not in its
			// stored form (is_stored_address, the store's own rule; only a
			// hand-edited row holds one) is drawn as its title alone, never an
			// href.
			Wt::WWebWidget* link = nullptr;
			if(!d.is_link())
			{
				auto* const anchor = line->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::document_prefix} + id));
				anchor->setAttributeValue("download", "");
				ui::set_plain_text(anchor, d.title);
				link = anchor;
			}
			else if(is_stored_address(d.url))
			{
				auto* const anchor = line->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::Url, d.url));
				ui::mark_external(anchor, d.title, site_url);
				link = anchor;
			}
			else
			{
				link = ui::add_text(line, d.title);
			}
			link->setId(prefix + "-link-" + id);
			link->addStyleClass("document-title");
			if(unseen)
			{
				// Heard with the title when the link is reached by Tab or
				// from a list of links, not only in reading order.
				link->setAttributeValue("aria-describedby", prefix + "-unseen-text-" + id);
				ui::add_tooltip_beside(line, std::string{unseen_words});
			}

			if(!text::is_blank(d.description))
			{
				ui::add_paragraph(item, d.description, "document-description")->setId(prefix + "-description-" + id);
			}
			ui::add_paragraph(item, meta_line(d), "document-meta")->setId(prefix + "-meta-" + id);
			if(!under.empty())
			{
				ui::add_paragraph(item, "Under " + under, "document-under")->setId(prefix + "-under-" + id);
			}

			// Only an administer_site holder sees a document outside their
			// role's set: say who else does, so a coach sees what members see.
			if(auth::can(session.capabilities, auth::capability::administer_site) &&
			   (d.roles & role_bit(session.user_role)) == 0)
			{
				ui::add_paragraph(item, visible_to_line(d.roles), "document-visible-to")->setId(prefix + "-visible-" + id);
			}
		}

		std::string count_words(std::size_t held)
		{
			return held == 1 ? std::string{" (1 document)"} : " (" + std::to_string(held) + " documents)";
		}

		// The Highlighted section (spec "The reader's side"): before the
		// headings, open, its summary an h2 with a decorative star (drawn by
		// the stylesheet) and the visible count; the viewer's highlighted
		// documents most recently highlighted first, each with where it lives.
		void add_highlighted(Wt::WContainerWidget* page, const std::vector<document_entry>& listed,
		                     const std::map<long long, std::string>& heading_titles, const std::set<long long>& unseen,
		                     const auth::session_data& session, std::string_view site_url)
		{
			auto* const body  = ui::add_disclosure(page, "documents-highlighted", "documents-highlighted", "Highlighted",
			                                       true, count_words(listed.size()));
			auto* const title = ui::disclosure_summary(body);
			title->setHtmlTagName("h2");
			title->setInline(false);
			title->setId("documents-highlighted-heading");
			title->setStyleClass("documents-highlighted-star");
			if(auto* const shown = ui::disclosure_suffix(body))
			{
				shown->setStyleClass("documents-group-count");
				shown->setId("documents-highlighted-count");
			}
			auto* const list = body->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setStyleClass("documents-list");
			list->setId("documents-highlighted-list");
			for(const auto& d: listed)
			{
				const auto heading = heading_titles.find(d.heading_id);
				add_document(list, d, session, site_url, "highlighted-document", unseen.contains(d.id),
				             heading != heading_titles.end() ? heading->second : std::string{});
			}
		}
	} // namespace

	documents_reads read_documents(document_db& db, long long user_id)
	{
		return {.documents = db.documents(), .roles = db.highlight_roles(), .seen_at = db.seen_at(user_id)};
	}

	documents_view::documents_view(const render_context& ctx, document_db& db):
	  documents_view(ctx, db, read_documents(db, ctx.session.user_id), {})
	{
	}

	documents_view::documents_view(const render_context& ctx, document_db& db, documents_reads reads,
	                               std::function<void(bool recorded)> seen)
	{
		setStyleClass("documents-page");
		ui::add_heading(this, "h1", "Documents")->setId("documents-heading");

		const auto& session  = ctx.session;
		const auto  now      = Wt::WDateTime::currentDateTime();
		auto        all      = std::move(reads.documents);
		const auto  headings = db.headings();
		// Read before the page records this visit: the dots are what reached
		// the viewer since the last one.
		const auto highlights = highlights_for(session, all, reads.roles, reads.seen_at, now);

		if(!highlights.listed.empty())
		{
			std::map<long long, std::string> titles;
			for(const auto& h: headings)
			{
				titles.emplace(h.id, h.title);
			}
			add_highlighted(this, highlights.listed, titles, highlights.unseen, session, ctx.site_url);
		}

		// Grouped by heading, in documents()'s order (heading position, then
		// position), keeping only what this viewer may open.
		std::map<long long, std::vector<document_entry>> visible;
		for(auto& d: all)
		{
			if(may_open(session, d.roles))
			{
				visible[d.heading_id].push_back(std::move(d));
			}
		}

		bool any = false;
		for(const auto& heading: headings)
		{
			const auto found = visible.find(heading.id);
			if(found == visible.end())
			{
				continue;
			}
			any               = true;
			const auto  id    = std::to_string(heading.id);
			auto* const group = addNew<Wt::WContainerWidget>();
			group->setStyleClass("documents-group");
			// A fold, closed at first (ui::add_disclosure: a <details> Wt
			// cannot create in an Ajax update otherwise), whose summary is
			// the heading's h2 and, shown, how many documents under it this
			// viewer may open. Without JavaScript the browser opens it.
			auto* const body  = ui::add_disclosure(group, "documents-group-fold-" + id, "documents-group-fold",
			                                       heading.title, false, count_words(found->second.size()));
			auto* const title = ui::disclosure_summary(body);
			title->setHtmlTagName("h2");
			title->setInline(false);
			title->setId("documents-group-" + id);
			if(auto* const shown = ui::disclosure_suffix(body))
			{
				shown->setStyleClass("documents-group-count");
				shown->setId("documents-group-count-" + id);
			}
			auto* const list = body->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setStyleClass("documents-list");
			list->setId("documents-list-" + id);
			for(const auto& d: found->second)
			{
				add_document(list, d, session, ctx.site_url, "document", highlights.unseen.contains(d.id));
			}
		}

		if(!any)
		{
			ui::add_paragraph(this, "There are no documents for you yet.")->setId("documents-empty");
		}

		// Opening the page sees everything at once. A failed write is logged
		// by mark_seen and the page stands; then the bell and the Documents
		// link are drawn again, so the count drops as the page opens.
		const bool recorded = db.mark_seen(session.user_id, now);
		if(seen)
		{
			seen(recorded);
		}
		else if(ctx.refresh_notifications)
		{
			ctx.refresh_notifications();
		}
	}

	void show_documents_link(Wt::WAnchor* link, std::size_t counted)
	{
		const auto state = documents_link_for(counted);
		link->toggleStyleClass("member-link-highlighted", !state.style_class.empty());
		// The word stays the link's only text; the name is its aria-label,
		// set every time (Wt cannot remove an attribute), so it is "Documents"
		// or "Documents, N highlighted" exactly. Visually hidden words would
		// not do: a browser names an absolutely positioned span as a block of
		// its own, so "Documents" and ", N highlighted" read "Documents , N
		// highlighted".
		ui::set_plain_text(link, "Documents");
		link->setAttributeValue("aria-label", Wt::WString::fromUTF8(state.name));
	}

	bool update_documents_link(Wt::WAnchor* link, std::optional<std::size_t>& drawn, std::size_t counted)
	{
		if(drawn == counted)
		{
			return false;
		}
		show_documents_link(link, counted);
		drawn = counted;
		return true;
	}
} // namespace documents
