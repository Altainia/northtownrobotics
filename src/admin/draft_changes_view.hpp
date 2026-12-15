#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "admin/admin_routes.hpp"
#include "admin/draft_changes.hpp"
#include "admin/draft_payload.hpp"
#include "admin/entity_snapshot.hpp"
#include "widgets/render_context.hpp"

// The changes view (docs/superpowers/specs/2026-12-14-draft-changes-review-
// design.md, "Text: inline, word by word"): what a draft changes compared
// with live, drawn from admin::compare. A box per changed section (or the
// item's own fields), each changed field labelled, removed words struck
// (<s>) and added words underlined (<u>), each run with a visually hidden
// "removed:" or "added:"; unchanged sections folded where they are in a
// <details> (ui::add_disclosure). Images and albums are drawn by their own
// part of the view.
namespace admin
{
	// /admin/<pages/<slug>|robots/<id>|sponsors/<id>|events/<id>>/changes,
	// .../changes/draft or .../changes/submission/<n>. `id_or_slug` is a
	// page's slug, or the row id of the other three.
	std::string changes_path(entity_kind kind, std::string_view id_or_slug, changes_which which);

	// The id the view gives the element of a change whose model id
	// (section_changes::id, photo_change::id, or the field ids the view adds)
	// is `change_id`: "change-" and the id, each character outside
	// [A-Za-z0-9.-] spelled "_" and two hex digits ('_' included), so a raw
	// image key in a photo's id still makes one valid id, and two ids never
	// spell the same.
	std::string change_anchor(std::string_view change_id);

	// Asked once per change the view draws, with the element holding it and
	// the change's id (not its anchor): a review's "Comment on this change".
	using comment_link_hook = std::function<void(Wt::WContainerWidget*, const std::string& change_id)>;

	// What the view draws for `raw_draft` against `live`: compare over the
	// draft as Publish would write it (its album states rebased on the live
	// album), a key counted as listed when the image list has it or the draft
	// places it from the tray. The review comment's quotes read it too, so a
	// quote and the change it names are one model.
	item_changes changes_for_view(const render_context& ctx, entity_kind kind, const draft_payload& live,
	                              const draft_payload& raw_draft);

	// The view of a page by slug, or of a robot, sponsor or event by row id.
	// `mine`: the viewer's own working copy, else the draft, else live (which
	// changes nothing), compared with live now; `draft`: the draft, null (the
	// 404) with none; `submission`: the stored submitted payload against the
	// live payload stored with it, null for a number the item has not had.
	// Null too for an item that does not exist, and for a viewer holding
	// neither draft_content nor administer_site (Preview's access).
	std::unique_ptr<Wt::WWidget> make_page_changes(const std::string& slug, const render_context& ctx,
	                                               changes_which which, const comment_link_hook& comment_link = {});
	std::unique_ptr<Wt::WWidget> make_item_changes(entity_kind kind, long long id, const render_context& ctx,
	                                               changes_which which, const comment_link_hook& comment_link = {});
} // namespace admin
