#pragma once

#include <Wt/Dbo/Session.h>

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

	// Maps a schema-only placeholder for auth_verification_token onto
	// `session`, so that a genuinely brand-new database — which never runs
	// part_b_migrations()'s SQL at all, see db::migrator::run's
	// brand-new-database fast path — still gets the table via
	// Session::createTables(), with the identical shape the migration
	// creates on an upgraded database (both come from the same struct; see
	// auth_migrations.cpp).
	//
	// Task 3 replaces this call with mapClass<>() for its own real record
	// type and can delete this function once that lands; until then it is
	// what keeps a fresh developer database and northtown.db in the same
	// shape.
	void map_pending_tables(Wt::Dbo::Session& session);
} // namespace auth
