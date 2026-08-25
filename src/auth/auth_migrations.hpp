#pragma once

#include <vector>

#include "db/migrator.hpp"

namespace auth
{
	// The auth domain's migrations. Empty until Part B: every auth database in
	// existence got its schema from createTables() and none had ever been
	// upgraded.
	//
	// The upgrade path is the one that matters. northtown.db holds every
	// account, the whole task board and every contact submission, and
	// CLAUDE.md forbids deleting it to re-seed — so a live database can only
	// reach the new schema through here.
	std::vector<db::migrator::migration> part_b_migrations();
} // namespace auth
