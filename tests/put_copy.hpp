#pragma once

#include "admin/draft_db.hpp"

namespace test_support
{
	// Stores `payload` as `owner`'s working copy of the item, as an editor's
	// store does, over a base no payload equals (so an empty payload is a
	// copy too), at the version the stored copy has now. True when the copy
	// holds `payload` afterwards.
	inline bool put_copy(admin::draft_db& db, long long owner, admin::entity_kind kind, long long entity_id,
	                     const admin::draft_payload& payload)
	{
		admin::draft_payload base;
		base.snapshot_json = "test_support::put_copy: never a payload";
		const auto current = db.find_unsaved(owner, kind, entity_id);
		const auto result =
		  db.store_working(owner, kind, entity_id, payload, base, current ? current->copy_version : 0);
		return result.outcome == admin::store_outcome::stored || result.outcome == admin::store_outcome::unchanged;
	}
} // namespace test_support
