#pragma once

#include <Wt/Dbo/Exception.h>

#include <string_view>

namespace db
{
	// Whether a Wt::Dbo::Exception is the lock not had: SQLITE_BUSY's and
	// SQLITE_LOCKED's own words (sqlite3_errstr), which Wt's Sqlite3 backend
	// puts in the message of everything it throws for them ("Sqlite3: commit
	// transaction: database is locked"). Its exceptions carry no code, so the
	// words are the only way to tell "try again in a moment" from any other
	// fault. The one copy: document_db and the tray's delete ask it.
	inline bool is_lock_fault(const Wt::Dbo::Exception& e)
	{
		const std::string_view what = e.what();
		return what.find("database is locked") != std::string_view::npos ||
		       what.find("database table is locked") != std::string_view::npos;
	}
} // namespace db
