#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <vector>

#include "content/sponsor.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The sponsors screen: every sponsor, including the ones whose tier the
	// public site cannot render. load_sponsors_all() rather than the per-tier
	// query for exactly that reason — a sponsor omitted from this list is one
	// nobody can fix.
	std::unique_ptr<Wt::WWidget> make_sponsor_list(const render_context& ctx);

	// One sponsor's editor, on drafts (as make_robot_editor's, without a
	// gallery): Save draft, Preview (/admin/sponsors/<id>/preview),
	// Publish…, Discard draft…, Unpublish… and Delete sponsor…, the logo
	// placed as "sponsor-logo". Form id sponsor-editor-form. Null for an
	// unknown id, which routing turns into the site's 404.
	std::unique_ptr<Wt::WWidget> make_sponsor_editor(long long id, const render_context& ctx);

	// Whether the public site will render a sponsor carrying this tier.
	//
	// sponsors_section.cpp iterates content::sponsor_tiers and calls
	// load_sponsors_by_tier for each, so a tier matching none of the three
	// renders NOWHERE — no error, no warning, just absent. Exported because the
	// list screen says so per row and the editor says so per sponsor, and two
	// spellings of the same question would eventually disagree.
	bool tier_is_renderable(const std::string& tier);

	// The revision summary: which fields a save actually changed.
	// `also`: what changed besides the fields (a publish's "gallery"),
	// named after them.
	std::string describe_sponsor_change(const sponsor_entry& before, const sponsor_entry& after,
	                                    const std::vector<std::string>& also = {});
} // namespace admin
