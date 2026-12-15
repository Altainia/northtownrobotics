#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

#include "db/migrator.hpp"
#include "media/media_db.hpp"
#include "db/immediate_transaction.hpp"
#include "db/open.hpp"
#include "held_write.hpp"
#include "temp_path.hpp"

namespace
{
	staff_entry make_staff(const std::string& name, const std::string& role, bool published)
	{
		staff_entry s;
		s.name      = name;
		s.role      = role;
		s.email     = name + "@example.org";
		s.ordinal   = 1;
		s.published = published;
		return s;
	}
} // namespace

TEST_CASE("two staff sharing a name but not a role are distinct records")
{
	// The scanner's per-manifest duplicate check cannot cover this: it is a fresh
	// set on every scan, so across a restart the SQL key is the only thing
	// keeping these two people apart.
	media_db db{":memory:"};

	db.upsert_staff(make_staff("A. Person", "Head Coach", true));
	db.upsert_staff(make_staff("A. Person", "Volunteer", false));

	const auto all = db.load_staff(false);
	REQUIRE(all.size() == 2);

	// And the opt-out on the second is independent of the first.
	const auto published = db.load_staff(true);
	REQUIRE(published.size() == 1);
	REQUIRE(published[0].role == "Head Coach");
}

TEST_CASE("re-upserting the same person updates rather than duplicating")
{
	media_db db{":memory:"};

	db.upsert_staff(make_staff("A. Person", "Head Coach", true));
	auto revised  = make_staff("A. Person", "Head Coach", false);
	revised.email = "new@example.org";
	db.upsert_staff(revised);

	const auto all = db.load_staff(false);
	REQUIRE(all.size() == 1);
	REQUIRE(all[0].email == "new@example.org");
	// Withdrawing consent on a later scan must take effect.
	REQUIRE(db.load_staff(true).empty());
}

TEST_CASE("alumni keep their own (name, grad_year) identity")
{
	media_db db{":memory:"};

	alumni_entry first;
	first.name      = "A. Graduate";
	first.grad_year = 2020;
	first.published = true;
	db.upsert_alumni(first);

	alumni_entry second;
	second.name      = "A. Graduate";
	second.grad_year = 2024;
	second.published = false;
	db.upsert_alumni(second);

	REQUIRE(db.load_alumni(false).size() == 2);
	REQUIRE(db.load_alumni(true).size() == 1);
}

TEST_CASE("prune_staff removes rows whose identity is not in the keep list")
{
	media_db db{":memory:"};
	db.upsert_staff(make_staff("Kept", "Head Coach", true));
	db.upsert_staff(make_staff("Dropped", "Assistant Coach", true));

	const auto removed = db.prune_staff({{"Kept", "Head Coach"}});
	REQUIRE(removed == 1);

	const auto all = db.load_staff(false);
	REQUIRE(all.size() == 1);
	REQUIRE(all[0].name == "Kept");
}

TEST_CASE("prune_alumni removes rows whose (name, grad_year) is not in the keep list")
{
	media_db db{":memory:"};

	alumni_entry kept;
	kept.name      = "Kept";
	kept.grad_year = 2020;
	db.upsert_alumni(kept);

	alumni_entry dropped;
	dropped.name      = "Dropped";
	dropped.grad_year = 2021;
	db.upsert_alumni(dropped);

	const auto removed = db.prune_alumni({{"Kept", 2020}});
	REQUIRE(removed == 1);

	const auto all = db.load_alumni(false);
	REQUIRE(all.size() == 1);
	REQUIRE(all[0].name == "Kept");
}

TEST_CASE("prune_assets removes rows whose key is not in the keep list")
{
	media_db db{":memory:"};

	asset_entry kept;
	kept.key = "logo.kept";
	db.upsert_asset(kept);

	asset_entry dropped;
	dropped.key = "logo.dropped";
	db.upsert_asset(dropped);

	const auto removed = db.prune_assets({"logo.kept"});
	REQUIRE(removed == 1);

	REQUIRE(db.find_asset("logo.kept").has_value());
	REQUIRE_FALSE(db.find_asset("logo.dropped").has_value());
}

TEST_CASE("pruning an empty keep list removes everything")
{
	media_db db{":memory:"};
	db.upsert_staff(make_staff("Someone", "Head Coach", true));

	REQUIRE(db.prune_staff({}) == 1);
	REQUIRE(db.load_staff(false).empty());
}

TEST_CASE("load_asset_paths returns every asset's path")
{
	// Backs the orphan-file report on the dashboard: a file under img/ that
	// appears in none of these paths is served by nothing and named by
	// nothing.
	media_db db{":memory:"};

	asset_entry first;
	first.key  = "logo.one";
	first.path = "img/one.png";
	db.upsert_asset(first);

	asset_entry second;
	second.key  = "logo.two";
	second.path = "img/two.png";
	db.upsert_asset(second);

	const auto paths = db.load_asset_paths();
	REQUIRE(paths.size() == 2);
	CHECK(std::find(paths.begin(), paths.end(), "img/one.png") != paths.end());
	CHECK(std::find(paths.begin(), paths.end(), "img/two.png") != paths.end());
}

// ── One photo, many albums ────────────────────────────────────────────────

namespace
{
	media_item_entry make_item(const std::string& asset_key, const std::string& album, int year,
	                           const std::string& caption)
	{
		media_item_entry e;
		e.asset_key = asset_key;
		e.album     = album;
		e.year      = year;
		e.caption   = caption;
		e.ordinal   = 1;
		return e;
	}
} // namespace

TEST_CASE("one asset can belong to two albums")
{
	// Teams reuse a good photo across years. Keyed on asset_key alone, the
	// second album silently OVERWROTE the first — no error, no warning, one
	// album quietly missing a picture it was supposed to have.
	media_db db{":memory:"};

	db.upsert_media_item(make_item("img.chassis", "build-season", 2016, "In the shop"));
	db.upsert_media_item(make_item("img.chassis", "highlights", 2016, "Our favourite build"));

	const auto build = db.load_album("build-season");
	REQUIRE(build.size() == 1);
	CHECK(build.front().caption == "In the shop");

	const auto highlights = db.load_album("highlights");
	REQUIRE(highlights.size() == 1);
	CHECK(highlights.front().caption == "Our favourite build");
}

TEST_CASE("re-upserting the same asset in the same album updates rather than duplicates")
{
	// The other half of the key: (asset_key, album) identifies ONE appearance,
	// so a second scan of an unchanged manifest must not grow the album.
	media_db db{":memory:"};

	db.upsert_media_item(make_item("img.chassis", "build-season", 2016, "First caption"));
	db.upsert_media_item(make_item("img.chassis", "build-season", 2017, "Corrected caption"));

	const auto items = db.load_album("build-season");
	REQUIRE(items.size() == 1);
	CHECK(items.front().caption == "Corrected caption");
	// Year is an attribute of the appearance, not part of its identity — so
	// correcting it edits the row in place instead of creating a second one.
	CHECK(items.front().year == 2017);
}

TEST_CASE("pruning removes one album's appearance and leaves the other")
{
	// Reconciliation keys on the same pair the upsert does. Keyed on
	// asset_key alone, keeping either appearance kept BOTH — so a photo
	// withdrawn from one album stayed on the site.
	media_db db{":memory:"};

	db.upsert_media_item(make_item("img.chassis", "build-season", 2016, "In the shop"));
	db.upsert_media_item(make_item("img.chassis", "highlights", 2016, "Our favourite build"));

	// The manifest now lists it only under build-season.
	const std::vector<std::pair<std::string, std::string>> keep{{"img.chassis", "build-season"}};
	CHECK(db.prune_media_items(keep) == 1);

	CHECK(db.load_album("build-season").size() == 1);
	CHECK(db.load_album("highlights").empty());
}

// ── The media domain's version 2: staff photos ───────────────────────────

namespace
{
	// A real file, unique to this process, removed on construction and on
	// destruction, for a test that opens the database again or reads it on a
	// second connection, which :memory: cannot do.
	class temp_db
	{
	public:
		explicit temp_db(const std::string& stem):
		  m_path{std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3")}
		{
			std::filesystem::remove(m_path);
		}
		~temp_db() { std::filesystem::remove(m_path); }

		temp_db(const temp_db&)            = delete;
		temp_db& operator=(const temp_db&) = delete;

		std::string path() const { return m_path.string(); }

	private:
		std::filesystem::path m_path;
	};

	int raw_int(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
		t.commit();
		return n;
	}

	int media_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "media");
		t.commit();
		return v;
	}

	constexpr const char* asset_key_column =
	  "select count(*) from pragma_table_info('staff') where name = 'asset_key'";
} // namespace

TEST_CASE("a fresh media database is created at the current version with staff.asset_key", "[media_db]")
{
	temp_db file{"media-fresh"};
	{
		media_db store{file.path()};
	}
	CHECK(media_version(file.path()) == media::media_schema_version);
	CHECK(raw_int(file.path(), asset_key_column) == 1);
}

TEST_CASE("a staff photo key is stored and loaded", "[media_db]")
{
	media_db db{":memory:"};
	auto     coach  = make_staff("A. Person", "Head Coach", true);
	coach.asset_key = "staff.person";
	db.upsert_staff(coach);
	REQUIRE(db.load_staff(false).size() == 1);
	CHECK(db.load_staff(false)[0].asset_key == "staff.person");

	coach.asset_key.clear();
	db.upsert_staff(coach);
	CHECK(db.load_staff(false)[0].asset_key.empty());
}

// Every upsert finds by identity and then inserts or updates, and every
// prune reads all rows and then removes some. Under a deferred BEGIN, with
// another session's write in progress, the write got SQLITE_BUSY at once
// (tests/held_write.hpp); they take the lock first.
TEST_CASE("an upsert and a prune wait for another session's write")
{
	const auto path = (std::filesystem::temp_directory_path() /
	                   ("ntr-test-media-held-write-" + std::to_string(::getpid()) + ".sqlite3"))
	                    .string();
	std::filesystem::remove(path);
	{
		media_db seed{path};
		seed.upsert_staff(make_staff("A. Person", "Head Coach", true));
		seed.upsert_staff(make_staff("B. Person", "Mentor", true));
	}

	media_db   db{path};
	const auto upsert =
	  run_under_held_write(path, [&] { db.upsert_staff(make_staff("A. Person", "Head Coach", false)); });
	INFO("upsert_staff: " << upsert.what);
	CHECK_FALSE(upsert.threw);

	int        removed = 0;
	const auto prune = run_under_held_write(path, [&] { removed = db.prune_staff({{"A. Person", "Head Coach"}}); });
	INFO("prune_staff: " << prune.what);
	CHECK_FALSE(prune.threw);
	CHECK(removed == 1);
	const auto staff = db.load_staff(false);
	REQUIRE(staff.size() == 1);
	CHECK_FALSE(staff.front().published);
	std::filesystem::remove(path);
}

// Wt's Sqlite3 waits 1000 ms for a lock; a full e2e run's load outlasted
// that. Every connection here is a db::immediate_sqlite3, which waits
// db::busy_timeout_ms, and db::open_domain makes one for a path.
TEST_CASE("every connection waits db::busy_timeout_ms for a lock")
{
	Wt::Dbo::Session direct;
	direct.setConnection(std::make_unique<db::immediate_sqlite3>(":memory:"));
	Wt::Dbo::Transaction t{direct};
	CHECK(direct.query<int>("select timeout from pragma_busy_timeout").resultValue() == db::busy_timeout_ms);
	CHECK(db::busy_timeout_ms >= 5000);

	Wt::Dbo::Session opened;
	db::open_domain(opened, std::string{":memory:"}, "probe", [](Wt::Dbo::Session&) {});
	Wt::Dbo::Transaction t2{opened};
	CHECK(opened.query<int>("select timeout from pragma_busy_timeout").resultValue() == db::busy_timeout_ms);
}

// db::read_then_write on its own: with no transaction open it takes the write
// lock first (BEGIN IMMEDIATE); inside a caller's transaction it rides that
// one, so its commit is the caller's to make and a rollback of the outer
// transaction undoes what it wrote.
TEST_CASE("read_then_write opens IMMEDIATE alone and rides a caller's transaction")
{
	const auto path = (std::filesystem::temp_directory_path() /
	                   ("ntr-test-read-then-write-" + std::to_string(::getpid()) + ".sqlite3"))
	                    .string();
	std::filesystem::remove(path);

	auto             conn = std::make_unique<db::immediate_sqlite3>(path);
	auto* const      raw  = conn.get();
	Wt::Dbo::Session session;
	session.setConnection(std::move(conn));
	{
		Wt::Dbo::Transaction t{session};
		session.execute("create table probe (x integer)");
		t.commit();
	}
	const auto count = [&] {
		Wt::Dbo::Transaction t{session};
		const auto           n = session.query<int>("select count(1) from probe").resultValue();
		t.commit();
		return n;
	};

	// Alone: IMMEDIATE, and its commit is a commit.
	{
		db::read_then_write t{*raw, session};
		CHECK(t.immediate.has_value());
		CHECK_FALSE(t.nested.has_value());
		session.execute("insert into probe (x) values (1)");
		t.commit();
	}
	CHECK(raw->last_transaction_was_immediate());
	CHECK(count() == 1);

	// Inside a caller's transaction: nested, and the caller's rollback wins.
	{
		Wt::Dbo::Transaction outer{session};
		session.query<int>("select count(1) from probe").resultValue(); // opens it
		{
			db::read_then_write t{*raw, session};
			CHECK_FALSE(t.immediate.has_value());
			CHECK(t.nested.has_value());
			session.execute("insert into probe (x) values (2)");
			t.commit();
		}
		CHECK(raw->in_transaction());
		outer.rollback();
	}
	CHECK(count() == 1);
	std::filesystem::remove(path);
}

// ── Words for each place ─────────────────────────────────────────────────

namespace
{
	int column_count(const std::string& path, const std::string& table)
	{
		return raw_int(path, "select count(*) from pragma_table_info('" + table +
		                       "') where name in ('alt_text', 'credit', 'decorative')");
	}

	constexpr const char* place_table = "select count(*) from sqlite_master where type = 'table' and name = 'place'";
	constexpr const char* place_index =
	  "select count(*) from sqlite_master where type = 'index' and name = 'idx_place_place' and sql like '%UNIQUE%'";

	// A second row for a place key, written past media_db: the unique index
	// refuses it.
	bool second_row_for_one_place_refused(const std::string& file)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file));
		try
		{
			Wt::Dbo::Transaction t{session};
			for(int i = 0; i < 2; ++i)
			{
				session.execute("insert into place (version, place, image_key, alt_text, credit, decorative) "
				                "values (0, 'section:77', 'k', 'a', '', 0)");
			}
			t.commit();
		}
		catch(const Wt::Dbo::Exception&)
		{
			return true;
		}
		return false;
	}
} // namespace

TEST_CASE("a fresh media database has the place table and the words columns", "[media_db]")
{
	const auto file = test_support::unique_temp_path("media-fresh-words").string();
	{
		media_db store{file};
	}
	CHECK(media_version(file) == media::media_schema_version);
	CHECK(column_count(file, "media_item") == 3);
	CHECK(column_count(file, "staff") == 3);
	CHECK(column_count(file, "alumni") == 3);
	CHECK(raw_int(file, place_table) == 1);
	CHECK(raw_int(file, place_index) == 1);
	CHECK(second_row_for_one_place_refused(file));
}

TEST_CASE("a place's words are stored, found, replaced and pruned", "[media_db][places]")
{
	media_db               db{":memory:"};
	const media::place_key section{media::place_kind::section, 12};
	const media::place_key robot{media::place_kind::robot, 12};

	db.upsert_place({section, "photo.a", {.alt_text = "On the home page", .credit = "A photographer"}});
	db.upsert_place({robot, "photo.a", {.decorative = true}});

	// One image, two places, two sets of words; the same id in another kind is
	// another place.
	const auto found = db.find_place(section);
	REQUIRE(found.has_value());
	CHECK(found->key == section);
	CHECK(found->image_key == "photo.a");
	CHECK(found->words.alt_text == "On the home page");
	CHECK(found->words.credit == "A photographer");
	CHECK_FALSE(found->words.decorative);
	REQUIRE(db.find_place(robot).has_value());
	CHECK(db.find_place(robot)->words.decorative);
	CHECK(db.find_place(robot)->words.alt_text.empty());

	db.upsert_place({section, "photo.b", {.alt_text = "Changed"}});
	CHECK(db.find_place(section)->image_key == "photo.b");
	CHECK(db.find_place(section)->words.alt_text == "Changed");
	CHECK(db.find_place(section)->words.credit.empty());

	CHECK(db.prune_places({section}) == 1);
	CHECK(db.find_place(section).has_value());
	CHECK_FALSE(db.find_place(robot).has_value());
}

TEST_CASE("an album item, a coach and an alumnus keep their words", "[media_db][places]")
{
	media_db         db{":memory:"};
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "photo.a";
	item.words     = {.alt_text = "At the regional", .credit = "A parent"};
	db.upsert_media_item(item);
	alumni_entry alumnus;
	alumnus.name      = "A Person";
	alumnus.grad_year = 2020;
	alumnus.words     = {.decorative = true};
	db.upsert_alumni(alumnus);
	auto coach  = make_staff("A Coach", "Coach", true);
	coach.words = {.alt_text = "A coach", .credit = "Someone"};
	db.upsert_staff(coach);

	CHECK(db.load_album("2025").at(0).words.alt_text == "At the regional");
	CHECK(db.load_album("2025").at(0).words.credit == "A parent");
	CHECK(db.load_alumni(false).at(0).words.decorative);
	CHECK(db.load_staff(false).at(0).words.alt_text == "A coach");
	CHECK(db.load_staff(false).at(0).words.credit == "Someone");

	// Replaced in place, not kept from before.
	coach.words = {};
	db.upsert_staff(coach);
	CHECK_FALSE(db.load_staff(false).at(0).words.described());
	CHECK(db.load_staff(false).at(0).words.credit.empty());
}

TEST_CASE("an image's small_copy flag is false until set, and is stored", "[media_db]")
{
	media_db store{":memory:"};
	store.upsert_asset(asset_entry{.key = "photo.team", .path = "img/team.jpg"});
	const auto asset = store.find_asset("photo.team");
	REQUIRE(asset.has_value());
	CHECK_FALSE(asset->small_copy);

	auto copied       = *asset;
	copied.small_copy = true;
	store.upsert_asset(copied);
	CHECK(store.find_asset("photo.team")->small_copy);
}

// ── The media domain's version 2: the alumni order within a year ────────

namespace
{
	// The alumni row as the baseline build mapped it, with no ordinal: what
	// the live site's northtown.db was created from.
	struct baseline_alumni_record
	{
		std::string name;
		int         grad_year{0};
		std::string team_role;
		std::string note;
		std::string asset_key;
		bool        published{false};
		std::string alt_text;
		std::string credit;
		bool        decorative{false};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, grad_year, "grad_year");
			Wt::Dbo::field(a, team_role, "team_role");
			Wt::Dbo::field(a, note, "note");
			Wt::Dbo::field(a, asset_key, "asset_key");
			Wt::Dbo::field(a, published, "published");
			Wt::Dbo::field(a, alt_text, "alt_text");
			Wt::Dbo::field(a, credit, "credit");
			Wt::Dbo::field(a, decorative, "decorative");
		}
	};

	// A media database exactly as the baseline build made one: its tables from
	// createTables() over the baseline mapping, stamped version 1, holding
	// `names` as alumni (each in 2020 but the last, which has no year).
	void make_baseline_media_db(const std::string& path, const std::vector<std::string>& names)
	{
		Wt::Dbo::Session session;
		db::open_domain(session, path, "media", [](Wt::Dbo::Session& s) {
			s.mapClass<asset_record>("asset");
			s.mapClass<media_item_record>("media_item");
			s.mapClass<baseline_alumni_record>("alumni");
			s.mapClass<staff_record>("staff");
			s.mapClass<place_record>("place");
		});
		Wt::Dbo::Transaction t{session};
		for(std::size_t i = 0; i < names.size(); ++i)
		{
			auto r       = std::make_unique<baseline_alumni_record>();
			r->name      = names[i];
			r->grad_year = i + 1 == names.size() ? 0 : 2020;
			r->team_role = "Role " + std::to_string(i);
			r->published = true;
			session.add(std::move(r));
		}
		t.commit();
	}

	constexpr const char* alumni_ordinal_column =
	  "select count(*) from pragma_table_info('alumni') where name = 'ordinal'";
} // namespace

TEST_CASE("a fresh media database is created at version 2 with alumni.ordinal", "[media_db][alumni_order]")
{
	const auto file = test_support::unique_temp_path("media-fresh-ordinal").string();
	{
		media_db store{file};
	}
	CHECK(media::media_schema_version == 2);
	CHECK(media_version(file) == media::media_schema_version);
	CHECK(raw_int(file, alumni_ordinal_column) == 1);
}

TEST_CASE("a baseline media database gains alumni.ordinal and keeps every row", "[media_db][alumni_order]")
{
	// In a directory of its own: the migration backs the file up into
	// "backups/" beside it (db/upgrade_backup.hpp).
	const auto dir = test_support::unique_temp_path("media-baseline-ordinal");
	std::filesystem::create_directories(dir);
	const auto file = (dir / "northtown.db").string();
	make_baseline_media_db(file, {"Zed", "Amy", "Bo", "Cy"});
	REQUIRE(media_version(file) == db::migrator::baseline_version);
	REQUIRE(raw_int(file, alumni_ordinal_column) == 0);
	const auto ids_before = raw_int(file, "select sum(id * id) from alumni");

	{
		media_db   store{file};
		const auto all = store.load_alumni(false);
		REQUIRE(all.size() == 4);
		std::vector<std::string> names;
		for(const auto& a: all)
		{
			CHECK(a.ordinal == 0);
			CHECK(a.published);
			names.push_back(a.name);
		}
		// Until a scan numbers them, a year reads by name, as it always has.
		CHECK(names == std::vector<std::string>{"Amy", "Bo", "Zed", "Cy"});
	}
	CHECK(media_version(file) == media::media_schema_version);
	CHECK(raw_int(file, alumni_ordinal_column) == 1);
	CHECK(raw_int(file, "select count(*) from alumni") == 4);
	CHECK(raw_int(file, "select sum(id * id) from alumni") == ids_before);
	CHECK(raw_int(file, "select count(*) from alumni where team_role like 'Role %'") == 4);

	// Opening it again changes nothing.
	{
		media_db again{file};
		CHECK(again.load_alumni(false).size() == 4);
	}
	CHECK(media_version(file) == media::media_schema_version);
}

TEST_CASE("the alumni migration does nothing when the column is already there", "[media_db][alumni_order]")
{
	const auto file = test_support::unique_temp_path("media-ordinal-present").string();
	{
		media_db store{file};
		store.upsert_alumni({.name = "Kept", .grad_year = 2020, .published = true, .ordinal = 5});
	}
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file));
		Wt::Dbo::Transaction t{s};
		s.execute("UPDATE schema_version SET version = 1 WHERE domain = 'media'");
		t.commit();
	}
	// A copy, so this thread opens it afresh (db/shared_connection.hpp keeps
	// one open per file for the thread's life) and the migration runs.
	const auto copy_dir = test_support::unique_temp_path("media-ordinal-present-copy");
	std::filesystem::create_directories(copy_dir);
	const auto copy = (copy_dir / "northtown.db").string();
	std::filesystem::copy_file(file, copy);
	CHECK(media_version(copy) == db::migrator::baseline_version);
	{
		media_db   store{copy};
		const auto all = store.load_alumni(false);
		REQUIRE(all.size() == 1);
		CHECK(all[0].ordinal == 5);
	}
	CHECK(media_version(copy) == media::media_schema_version);
}

TEST_CASE("load_alumni orders a year by ordinal, not by name", "[media_db][alumni_order]")
{
	media_db db{":memory:"};
	db.upsert_alumni({.name = "Zed", .grad_year = 2020, .published = true, .ordinal = 0});
	db.upsert_alumni({.name = "Amy", .grad_year = 2020, .published = true, .ordinal = 1});
	db.upsert_alumni({.name = "Bo", .grad_year = 2021, .published = true, .ordinal = 2});
	db.upsert_alumni({.name = "Cy", .grad_year = 0, .published = true, .ordinal = 3});

	std::vector<std::string> names;
	for(const auto& a: db.load_alumni(false))
	{
		names.push_back(a.name);
	}
	CHECK(names == std::vector<std::string>{"Bo", "Zed", "Amy", "Cy"});

	// A changed ordinal is written.
	db.upsert_alumni({.name = "Zed", .grad_year = 2020, .published = true, .ordinal = 9});
	names.clear();
	for(const auto& a: db.load_alumni(false))
	{
		names.push_back(a.name);
	}
	CHECK(names == std::vector<std::string>{"Bo", "Amy", "Zed", "Cy"});
}

TEST_CASE("media_schema_version is the last media migration's version")
{
	// The version a fresh database is stamped at is the last migration's; the constant is
	// raised by hand beside the list, so the two are held together here.
	const auto migrations = media::media_migrations();
	REQUIRE_FALSE(migrations.empty());
	CHECK(migrations.back().version == media::media_schema_version);
}
