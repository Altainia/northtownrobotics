#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>
#include <Wt/WWidget.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/entity_snapshot.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/pages/<slug>: a page's editor. The slug is the LIVE one; a draft
	// may hold another until it is published.
	std::string editor_path(const std::string& slug);
	// /admin/pages/<slug>/preview (draft_preview.hpp).
	std::string preview_path(const std::string& slug);
	// Publish…'s question, for a live page and for one not on the site.
	std::string page_publish_question(bool live);

	// Where a page's drag on the Pages list reaches the server
	// (resources/js/pages_drag.js): built once in the screen's constructor,
	// outside the list it redraws. The browser calls window.ntrPagesDrop(pageId,
	// index, build), which this defines in its constructor (a session already
	// running scripts) and again in enableAjax() (a page load's upgrade), never
	// through a JSlot; `dropped` carries the page's id, the 0-based place it
	// takes in the list as drawn and that list's stamp (page_order.hpp).
	class pages_drop_bridge: public Wt::WContainerWidget
	{
	public:
		pages_drop_bridge();

		Wt::JSignal<std::string, int, std::string>& dropped() { return m_drop; }

	protected:
		void enableAjax() override;

	private:
		void define_drop_function();

		Wt::JSignal<std::string, int, std::string> m_drop{this, "pagesDrop"};
	};

	// The pages screen: every page, with "Live" or "Not on site", "Draft"
	// beside a page that has one, and a link into the editor.
	std::unique_ptr<Wt::WWidget> make_page_list(const render_context& ctx);

	// One page's own fields and its sections, edited as a draft (drafts spec
	// §3, §7): Save draft, Add section and Delete section write the page's
	// draft, never the live page. Null when no page has that slug, which
	// routing turns into the site's 404 rather than an empty frame that looks
	// like a working screen.
	// With `photo`, a gallery photo's own page (no JavaScript): nullptr when
	// the page has no such section or photo. With `open_section` (as
	// is_section_ref spells it), the editor with that section drawn open;
	// one the page no longer has opens nothing.
	std::unique_ptr<Wt::WWidget> make_page_editor(const std::string& slug, const render_context& ctx,
	                                              std::optional<album_photo_ref> photo        = std::nullopt,
	                                              std::optional<std::string>     open_section = std::nullopt);

	// The revision summary: which fields a save actually changed.
	//
	// A history screen is only useful if a row says what happened. "Edited
	// page" on every row is a log, not a history. Never empty — a save that
	// changed nothing is still worth seeing, because "someone pressed Save and
	// nothing moved" is itself an answer to "why does this look wrong".
	// `also`: what changed besides the fields (a publish's "gallery"),
	// named after them.
	std::string describe_page_change(const page_snapshot& before, const page_snapshot& after,
	                                 const std::vector<std::string>& also = {});
} // namespace admin
