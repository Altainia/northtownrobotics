#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/media_worklist.hpp"
#include "admin/needs_input.hpp"
#include "display/date_format.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// One worklist the overview counts, on its own page
	// (/admin/worklists/<name>, admin_routes.hpp's `worklists`): the
	// overview's tiles across the top, kept current as the list below
	// changes, then the list itself with its review popups and actions.
	//
	// The image lists (missing, unlisted, unused) are the overview's own
	// screen class drawn with one list open — defined in dashboard_view.cpp,
	// because a review on one list can change another's count (an adopted
	// file stops being unlisted and starts being unused) and the tiles
	// across the top must follow it without a reload. Callers must already
	// have checked may_open: a drafter reaches the overview and the drafts
	// page, which then show the drafts tile alone.
	std::unique_ptr<Wt::WWidget> make_worklist_page(worklist page, const render_context& ctx);

	// The Needs input page's list: one row per place that carries the
	// NEEDS-INPUT marker, saying where and how many, with a link to the
	// editor that changes it; a sentence instead when there are none.
	void add_needs_input_list(Wt::WContainerWidget* parent, const std::vector<needs_input_hit>& hits);

	// The Missing descriptions page's list (alt text per use): one row per
	// place whose image is listed but which has no words (find_undescribed_
	// places), saying where, which image, and "No description", with an Edit
	// link to the editor that describes it; a sentence instead when there are
	// none. Never a description, an alt text or a person's name: a staff or
	// alumni row is "Staff photo" or "Alumni photo".
	void add_descriptions_list(Wt::WContainerWidget* parent, const std::vector<image_reference>& places);

	// The Drafts waiting for review page's list (drafts spec §9): a table, one
	// row per draft, newest saved first — the page's title linking its
	// editor, Live or Not on site, who saved it last and when (in `formats`
	// and the team's zone), and how many tray photos and NEEDS-INPUT markers
	// it holds; a sentence instead when there are none. Drafters see it too,
	// so it shows nothing a drafter may not: no image key, no alt text.
	void add_drafts_list(Wt::WContainerWidget* parent, const std::vector<draft_row>& rows,
	                     const display::date_format& formats);

	// The Image list problems page's body: what is wrong with
	// media/manifest.json (unreadable, or `errors` from validation) and a
	// link to Media, which fixes it; a sentence instead when nothing is.
	void add_image_list_problems(Wt::WContainerWidget* parent, bool unreadable,
	                             const std::vector<std::string>& errors);
} // namespace admin
