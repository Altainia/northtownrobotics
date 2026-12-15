#pragma once

#include <Wt/WDateTime.h>

#include <optional>
#include <string_view>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/draft_subject.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/media_worklist.hpp"

class content_db;
struct render_context; // widgets/render_context.hpp

namespace media
{
	class tray_db;
}

namespace admin
{
	class draft_db;

	// Drafts in the overview and its worklists (drafts spec §3 "Every image
	// worklist counts drafts", §9 "The overview"). A draft is saved work a
	// visitor does not see yet, but the image list must not lose what it will
	// show the moment it is published: a key a draft uses is not Unused, one
	// it names that nothing holds is Missing, and a takedown or a delete that
	// would take an image a draft uses refuses or keeps it.
	//
	// Every kind is named here (pages, robots, sponsors and events): a draft
	// of any of them is listed, counted and named by draft_subject.hpp.

	// Every image key each draft uses (image_keys_of: a page's image
	// sections, a robot's hero, a sponsor's logo, each placement and each
	// photo an album change adds), as references of kind `draft`. One
	// reference per draft and key, labelled and linked by its draft_subject,
	// owner_id the item's id, draft_of its title. A key the tray holds is
	// left out: a tray photo is not in the image list by design, so it is
	// neither Missing nor a listed image's use. Every person's working copy
	// counts the same way, as one reference per item and key labelled by
	// unsaved_label ("Someone's unsaved changes to the robot Tim"): never its
	// owner, never its own title. A copy's key counts only when its owner may
	// see that image (every key for an owner holding administer_site, else
	// drafter_visible_keys), so a drafter's typing never holds another
	// person's photo in place: a key they may not see is no use of it, is
	// never Missing, and blocks no delete (working-copy spec, "What a store
	// accepts"). Sorted by key, then label.
	std::vector<image_reference> collect_draft_references(const render_context& ctx);

	// The labels of the saved drafts in `refs` that use `key` ("Draft of the
	// FRC page", "Draft of the robot Tim"), in `refs` order; empty when none
	// does. A label, never a bare title, so a page and a robot of the same
	// name are told apart. Never a working copy: see copies_use.
	std::vector<std::string> drafts_using(const std::vector<image_reference>& refs, const std::string& key);

	// Whether someone's working copy in `refs` uses `key`.
	bool copies_use(const std::vector<image_reference>& refs, const std::string& key);

	// `refs` without the working copies' references: what a person-photo
	// takedown weighs, since it overrides copies (and strips the key from
	// them, draft_db::strip_key_from_unsaved).
	std::vector<image_reference> without_copies(const std::vector<image_reference>& refs);

	// What any refusal says when the only thing in the way is someone's
	// working copy: true, and naming neither the owner nor the copy, which
	// only its owner can save or discard.
	inline constexpr std::string_view copies_use_sentence =
	  "Someone's unsaved changes use it; it can be removed once they save or discard them.";

	// `refs` without the drafts' references: what the live site and the
	// image list use.
	std::vector<image_reference> live_references(const std::vector<image_reference>& refs);

	// One row of the Drafts waiting for review list. Only what a drafter may
	// see: a title, a display name, a time and counts — never an image key
	// or an alt text.
	struct draft_row
	{
		entity_kind kind{entity_kind::page};
		long long   entity_id{0};
		std::string title;
		// The item's editor (draft_subject::editor_path).
		std::string editor_path;
		// The shared draft's own preview (<editor>/preview/draft), never a
		// person's working copy.
		std::string preview_path;
		// The live item is on the site.
		bool live{false};
		// Who saved it last: a display name, or auth::removed_member_name.
		std::string   saved_by;
		Wt::WDateTime saved_at;
		// The tray photos it places (distinct keys).
		int tray_photos{0};
		// NEEDS-INPUT markers in it, counted as the Needs input list counts
		// its draft rows (needs_input_in_draft).
		int needs_input{0};
		// A coach sent it back to its author (draft_db::sent_back_of).
		bool sent_back{false};
	};

	// Every draft of every kind, newest saved first (draft_db::all's order).
	// Throws what the stores throw on an unreadable database.
	std::vector<draft_row> collect_draft_rows(const render_context& ctx);
} // namespace admin
