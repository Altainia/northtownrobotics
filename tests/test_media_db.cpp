#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "media/media_db.hpp"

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
