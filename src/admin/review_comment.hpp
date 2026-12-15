#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/draft_changes.hpp"
#include "admin/draft_changes_view.hpp"
#include "admin/entity_snapshot.hpp"
#include "tasks/review_link.hpp"

struct render_context; // widgets/render_context.hpp

// "Comment on this change" (docs/superpowers/specs/2026-12-14-draft-changes-
// review-design.md, "Calls made for the builder", 3): a link from a change in
// the changes view to its review task's page, /tasks/<id>/comment/<n>/<change>,
// which draws the task page with its comment box holding a short quote of the
// change and a link back to it in submission <n>'s view.
//
// The board is team-wide, so a quote never names a photo by its caption, alt
// text or credit: a photo is "Photo 6 of 12, replaced", a section's image
// "Section 2 image, replaced". A text field is quoted by its label and the
// words removed and added, cut at quote_limit code points.
namespace admin
{
	// `path` on the site's own address (NORTHTOWN_SITE_URL, its trailing
	// slashes dropped), for a link read away from the page it was made on (a
	// comment, a task's description, a mail); `path` alone when `site_url` is
	// empty.
	std::string site_link(std::string_view site_url, std::string_view path);

	// The longest quote, in code points, before "…".
	inline constexpr std::size_t quote_limit = 300;

	// A change a reviewer may comment on: its id (the view's, before
	// change_anchor) and its quote.
	struct change_target
	{
		std::string id;
		std::string quote;
	};

	// The id the changes view gives a field's change inside `owner` (a
	// section's anchor, "item", or a photo's id): "<owner>-<field as a slug>",
	// "Alt text" being "alt-text".
	std::string field_change_id(std::string_view owner, std::string_view field);

	// Every change the view asks its comment hook about, with its quote, in
	// no particular order: the item's fields, its image and album, and for a
	// page each section's move, fields, image and album, or an added or
	// removed section as a whole. Pure.
	std::vector<change_target> comment_targets(const item_changes& changes);

	// The comment prefill's address: "/tasks/<task>/comment/<number>/<change>",
	// the change id spelled as its anchor less "change-" (so any id makes one
	// path segment of [A-Za-z0-9._-]).
	std::string comment_path(long long task_id, int number, std::string_view change_id);

	// What /tasks/<id>/comment/<number>/<segment> puts in the review task's
	// comment box: "> <quote>\n\n[See this change](<site><view>#<anchor>)",
	// the view being submission <number>'s, the link absolute (it is read on
	// the task page and in mail). nullopt (the 404) for a viewer who may not
	// open the changes (neither draft_content nor administer_site), an item
	// kind that does not read, a submission the item has not had, or a
	// segment naming no change of it.
	std::optional<std::string> review_comment_prefill(const render_context& ctx, const tasks::review_of& review,
	                                                  int number, std::string_view segment);

	// The changes view's "Comment on this change" links for submission
	// `number` of an item: empty (no links) when the viewer does not hold
	// use_task_board or the item has no live review task.
	comment_link_hook review_comment_links(const render_context& ctx, entity_kind kind, long long id, int number);
} // namespace admin
