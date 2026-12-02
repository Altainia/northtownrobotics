#pragma once

#include <Wt/WDateTime.h>

#include <string>
#include <vector>

#include "admin/draft_db.hpp"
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
	// Part A drafts pages only: a draft of any other kind is skipped here.

	// "Draft of the FRC page": how a draft is named wherever the image lists
	// or the Needs input list say what uses something.
	inline std::string draft_label(const std::string& page_title)
	{
		return "Draft of the " + page_title + " page";
	}

	// The title a page draft is named by: the title it holds (a new page's
	// live row still has the title it was created with), else the live
	// page's, else the live page's slug.
	inline std::string draft_title(const draft_entry& draft, const page_entry& live)
	{
		if(const auto snap = page_from_json(draft.payload.snapshot_json); snap.has_value() && !snap->page.title.empty())
		{
			return snap->page.title;
		}
		return live.title.empty() ? live.slug : live.title;
	}

	// Every image key each page draft uses, as references of kind `draft`:
	// an image section of its snapshot (content::section_asset_key_is_image,
	// as collect_image_references reads the live page), each placement, and
	// each photo an album change adds. One reference per draft and key,
	// labelled draft_label, linking the page's editor, owner_id the page id,
	// draft_of its draft_title. A key the tray holds is left out: a tray
	// photo is not in the image list by design, so it is neither Missing nor
	// a listed image's use. Sorted by key, then label.
	std::vector<image_reference> collect_draft_references(draft_db& drafts, content_db& content, media::tray_db& tray);

	// The titles of the drafts in `refs` that use `key`, in `refs` order;
	// empty when none does.
	std::vector<std::string> drafts_using(const std::vector<image_reference>& refs, const std::string& key);

	// `refs` without the drafts' references: what the live site and the
	// image list use.
	std::vector<image_reference> live_references(const std::vector<image_reference>& refs);

	// One row of the Drafts waiting for review list. Only what a drafter may
	// see: a page title, a display name, a time and counts — never an image
	// key or an alt text.
	struct draft_row
	{
		long long     page_id{0};
		std::string   title;
		// The page's editor, /admin/pages/<slug>.
		std::string   editor_path;
		// The live page is on the site.
		bool          live{false};
		// Who saved it last: a display name, or auth::removed_member_name.
		std::string   saved_by;
		Wt::WDateTime saved_at;
		// The tray photos it places (distinct keys).
		int           tray_photos{0};
		// NEEDS-INPUT markers in it, counted as the Needs input list counts
		// its draft rows (needs_input_in_draft).
		int           needs_input{0};
	};

	// Every page draft, newest saved first (draft_db::all's order). Throws
	// what the stores throw on an unreadable database.
	std::vector<draft_row> collect_draft_rows(const render_context& ctx);
} // namespace admin
