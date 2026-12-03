#pragma once

#include <optional>
#include <string>

#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"

class content_db;

namespace admin
{
	// How a draft of any kind is named and linked, wherever a list says what
	// uses something or what is waiting: the image worklists, Needs input,
	// the drafts list and the Photos tab. Its own file, with nothing of the
	// editors' behind it, so the Needs input count links without them.

	// "Draft of the FRC page", "Draft of the robot Tim", "Draft of the
	// sponsor Acme", "Draft of the event Kickoff": how a draft is named
	// wherever the image lists or the Needs input list say what uses
	// something.
	inline std::string draft_label(entity_kind kind, const std::string& title)
	{
		switch(kind)
		{
			case entity_kind::page:
				return "Draft of the " + title + " page";
			case entity_kind::robot:
				return "Draft of the robot " + title;
			case entity_kind::sponsor:
				return "Draft of the sponsor " + title;
			case entity_kind::event:
				return "Draft of the event " + title;
		}
		return "Draft of " + title;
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

	// What a draft of any kind is a draft of: the item it would change, as
	// every list that names a draft names it.
	struct draft_subject
	{
		entity_kind kind{entity_kind::page};
		long long   id{0};
		// The name it holds (a page's title, a robot's, sponsor's name, an
		// event's title), else the live row's, else "Untitled <kind>".
		std::string title;
		// draft_label(kind, title).
		std::string label;
		// Its editor: /admin/pages/<live slug>, /admin/<kind>s/<id>.
		std::string editor_path;
		// The live row is on the site.
		bool        live{false};
	};

	// Null when the live row is gone (a draft of a deleted item is deleted
	// with it; one left behind shows nothing anywhere).
	std::optional<draft_subject> subject_of(const draft_entry& draft, content_db& content);

} // namespace admin
