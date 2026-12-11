#pragma once

#include <string>
#include <vector>

#include "admin/album_state.hpp"
#include "admin_test_fixture.hpp"

namespace test_support
{
	// Album changes in the old form, as a test wrote them before album
	// states, made the states draft_db reads such a draft as: applied to the
	// fixture's live albums now, each album:<name> placement folded into the
	// photo it describes and taken out of `placements`. Link album_state.cpp.
	inline std::vector<admin::album_state> legacy_states(editor_fixture&                         fx,
	                                                     const std::vector<admin::album_change>& changes,
	                                                     std::vector<admin::placement>&          placements)
	{
		const auto doc = fx.manifest.load().document;
		return admin::states_from_legacy(changes, placements, [&doc](const std::string& album) {
			return admin::album_photos_of(doc.media_items, album);
		});
	}
} // namespace test_support
