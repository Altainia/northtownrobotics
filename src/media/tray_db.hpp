#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "db/shared_connection.hpp"

namespace media
{
	// One photo in the shared tray (drafts spec section 4): uploaded without a
	// draft, in media/tray/, listed nowhere public.
	struct tray_photo
	{
		long long id{0};
		// Neutral: "photo.<date>-<n>", never derived from the uploaded name.
		std::string key;
		// The file under media/tray/, "<date>-<n>.<ext>".
		std::string file;
		// Kept only for the Photos tab; it may name a person and goes no
		// further than this row.
		std::string   original_name;
		long long     uploaded_by{0};
		Wt::WDateTime uploaded_at;
		int           width{0};
		int           height{0};
	};

	struct tray_record
	{
		std::string   key;
		std::string   file;
		std::string   original_name;
		long long     uploaded_by{0};
		Wt::WDateTime uploaded_at;
		int           width{0};
		int           height{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, key, "photo_key");
			Wt::Dbo::field(a, file, "file");
			Wt::Dbo::field(a, original_name, "original_name");
			Wt::Dbo::field(a, uploaded_by, "uploaded_by");
			Wt::Dbo::field(a, uploaded_at, "uploaded_at");
			Wt::Dbo::field(a, width, "width");
			Wt::Dbo::field(a, height, "height");
		}
	};

	// The only class that touches photo_tray (domain "tray").
	class tray_db
	{
	public:
		explicit tray_db(const std::string& db_path);

		// The new row's id, or 0 when `p.key` is already in the tray (checked
		// under BEGIN IMMEDIATE, so two uploads cannot both take one key).
		long long add(const tray_photo& p);

		// Newest first.
		std::vector<tray_photo> list();

		std::optional<tray_photo> find_by_key(const std::string& key);
		std::optional<tray_photo> find(long long id);

		bool remove(long long id);

		// Removes row `id` once `before` has answered "" for it, all under the
		// write lock (BEGIN IMMEDIATE), taken before the row is read: what
		// `before` does (deleting the photo's file) happens only while no
		// other writer can come between it and the row's delete. A sentence
		// from `before` keeps the row and is answered as it is; nullopt when no
		// row has that id. A database failure (the lock not had within the busy
		// timeout among them) throws Wt::Dbo::Exception before `before` runs,
		// or after it with the row kept, rolled back first so the session
		// holds nothing queued for its next transaction.
		std::optional<std::string> remove_after(long long                                            id,
		                                        const std::function<std::string(const tray_photo&)>& before);

		// Keys "photo.<date>-<n>" for that date.
		std::vector<std::string> keys_on(std::string_view yyyy_mm_dd);

	private:
		// This thread's connection for the tray domain, shared with every other
		// tray_db on the same file (db/shared_connection.hpp); this object opens
		// nothing of its own. Guarded writes ask it for BEGIN IMMEDIATE
		// (db::read_then_write) before their transaction opens.
		db::shared_domain m_shared;

		Wt::Dbo::Session&      dbo() const { return m_shared.dbo(); }
		db::immediate_sqlite3& conn() const { return m_shared.conn(); }
	};
} // namespace media
