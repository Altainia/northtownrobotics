#pragma once

// Reading an event's three flags from JSON: the one rule for every reader
// of event JSON (admin/entity_snapshot.cpp for drafts, working copies and
// History snapshots; content/seed_loader.cpp for fixtures and exports).
// Header-only, beside derive_event_flags (event.hpp), which it falls back on.

#include <Wt/Json/Object.h>
#include <Wt/Json/Value.h>

#include "content/event.hpp"

namespace content
{
	// An event's three flags, read after its times. JSON written before
	// they existed (a draft, working copy or History snapshot, an old
	// export) lacks the keys, and when any is missing all three are worked
	// out from the times (derive_event_flags), never defaulted to false.
	inline void read_event_flags(const Wt::Json::Object& obj, event_entry& e)
	{
		if(!obj.contains("all_day") || !obj.contains("has_end_time") || !obj.contains("has_end_date"))
		{
			derive_event_flags(e);
			return;
		}
		const auto flag = [&obj](const char* name) { return obj.get(name).toBool().orIfNull(false); };
		e.all_day      = flag("all_day");
		e.has_end_time = flag("has_end_time");
		e.has_end_date = flag("has_end_date");
	}
} // namespace content
