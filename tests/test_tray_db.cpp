#include <catch2/catch_test_macros.hpp>
#include <filesystem>

#include "held_write.hpp"
#include "media/tray_db.hpp"
#include "temp_path.hpp"

namespace
{
	media::tray_photo photo(const std::string& key)
	{
		media::tray_photo p;
		p.key           = key;
		p.file          = key.substr(6) + ".jpg";
		p.original_name = "x.jpg";
		p.uploaded_by   = 7;
		p.width         = 10;
		p.height        = 20;
		return p;
	}
} // namespace

TEST_CASE("tray rows are added, listed newest first, found and removed", "[tray_db]")
{
	media::tray_db db{test_support::unique_temp_path("tray-db").string() + ".sqlite3"};

	const auto a = db.add(photo("photo.2026-12-01-1"));
	const auto b = db.add(photo("photo.2026-12-01-2"));
	REQUIRE(a > 0);
	REQUIRE(b > a);

	const auto all = db.list();
	REQUIRE(all.size() == 2);
	CHECK(all[0].key == "photo.2026-12-01-2");
	CHECK(all[1].width == 10);

	CHECK(db.find_by_key("photo.2026-12-01-1")->id == a);
	CHECK_FALSE(db.find_by_key("photo.2026-12-01-9").has_value());

	CHECK(db.remove(a));
	CHECK_FALSE(db.remove(a));
	CHECK(db.list().size() == 1);
}

TEST_CASE("a key already in the tray is not added twice", "[tray_db]")
{
	media::tray_db db{test_support::unique_temp_path("tray-db-dup").string() + ".sqlite3"};
	REQUIRE(db.add(photo("photo.2026-12-01-1")) > 0);
	CHECK(db.add(photo("photo.2026-12-01-1")) == 0);
	CHECK(db.list().size() == 1);
}

TEST_CASE("keys_on lists only that date's keys", "[tray_db]")
{
	media::tray_db db{test_support::unique_temp_path("tray-db-keys").string() + ".sqlite3"};
	db.add(photo("photo.2026-12-01-1"));
	db.add(photo("photo.2026-12-02-1"));
	const auto keys = db.keys_on("2026-12-01");
	REQUIRE(keys.size() == 1);
	CHECK(keys[0] == "photo.2026-12-01-1");
}

// The Photos tab's Delete under a full e2e run: remove() read the row and then
// deleted it under a deferred BEGIN, which cannot promote its read lock while
// another session holds the write lock, so SQLite answered "database is
// locked" at once and the exception ended the deleting session (after the
// file was gone). It takes the write lock first and waits its turn instead.
TEST_CASE("remove waits for another session's write", "[tray_db]")
{
	const auto     path = test_support::unique_temp_path("tray-db-held").string() + ".sqlite3";
	media::tray_db db{path};
	const auto     id = db.add(photo("photo.2026-12-01-1"));
	REQUIRE(id > 0);

	bool       removed = false;
	const auto outcome = run_under_held_write(path, [&] { removed = db.remove(id); });
	INFO("remove: " << outcome.what);
	CHECK_FALSE(outcome.threw);
	CHECK(removed);
	CHECK(db.list().empty());
}
