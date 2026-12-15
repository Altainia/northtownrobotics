#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>
#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <vector>

#include "content/sponsor.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// Where a sponsor's drag on the Sponsors list reaches the server
	// (resources/js/sponsors_drag.js): built once in the screen's constructor,
	// outside the tables it redraws. The browser calls
	// window.ntrSponsorsDrop(tier, sponsorId, index, build), which this defines
	// in its constructor (a session already running scripts) and again in
	// enableAjax() (a page load's upgrade), never through a JSlot; `dropped`
	// carries the tier's table, the sponsor's id, the 0-based place it takes
	// in that tier as drawn and the tier's stamp (list_order.hpp).
	class sponsors_drop_bridge: public Wt::WContainerWidget
	{
	public:
		sponsors_drop_bridge();

		Wt::JSignal<std::string, std::string, int, std::string>& dropped() { return m_drop; }

	protected:
		void enableAjax() override;

	private:
		void define_drop_function();

		Wt::JSignal<std::string, std::string, int, std::string> m_drop{this, "sponsorsDrop"};
	};

	// The sponsors screen: every sponsor, one table per tier (the public
	// page's tiers first, then any it cannot render), each sponsor's order in
	// its tier set by dragging or Move up / Move down, live at once. A
	// drafter moves only sponsors not on the site. Every sponsor, including
	// the ones whose tier the public site cannot render. load_sponsors_all() rather than the per-tier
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
