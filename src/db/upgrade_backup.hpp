#pragma once

#include <Wt/Dbo/Session.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>

// The copy of the database an upgrade takes before it changes a populated
// schema, so that rolling a release back means restoring a file the upgrade
// itself wrote.
//
// db::migrator::run calls back_up_before_upgrade before the first migration
// it would run on a domain already stamped (and before adopting an untracked
// schema, which writes to existing tables too). A brand-new database, and one
// whose every domain is already at its newest version, is never copied: that
// is every ordinary start.
namespace db
{
	// "<stem>-<YYYY-MM-DD-HHMMSS>-before-<domain>-v<from>-to-v<to>.db", in
	// local time: northtown-2026-12-12-093015-before-media-v1-to-v2.db.
	std::string upgrade_backup_name(std::string_view stem, std::string_view domain, int from, int to,
	                                std::chrono::system_clock::time_point at);

	// Copies the database `session` is connected to into "backups/" beside it
	// with VACUUM INTO (a consistent snapshot, WAL included), mode 0600,
	// creating the directory (0700) when it is missing, and says on stderr
	// where it went. At most once per database file per process: the domains
	// share one file, and the first to migrate takes the copy for them all.
	// An in-memory database has nothing to copy. Throws std::runtime_error,
	// naming the path and the cause, when the copy cannot be made; the caller
	// must then not migrate.
	void back_up_before_upgrade(Wt::Dbo::Session& session, std::string_view domain, int from, int to);
} // namespace db
