#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "content/content_db.hpp"
#include "media/media_scanner.hpp"
#include "temp_path.hpp"

namespace
{
	// Each test gets its own directory so parallel CTest runs cannot collide.
	std::filesystem::path make_media_dir(const std::string& name)
	{
		const auto dir = test_support::unique_temp_path("ntr-media-" + name);
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir / "img");
		return dir;
	}

	void write_file(const std::filesystem::path& path, const std::string& contents)
	{
		std::ofstream out{path};
		out << contents;
	}
} // namespace

TEST_CASE("scan loads assets, media items, and alumni from the manifest")
{
	const auto dir = make_media_dir("happy");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "img" / "team.jpg", "fake-jpg");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"logo.site","file":"img/logo.png","alt":"Northtown Robotics logo","width":400,"height":120},
	    {"key":"media.2025.01","file":"img/team.jpg","alt":"The team at the 2025 regional"}
	  ],
	  "media_items": [
	    {"album":"2025","year":2025,"caption":"Regional","asset_key":"media.2025.01","ordinal":1}
	  ],
	  "alumni": [
	    {"name":"A. Graduate","grad_year":2020,"team_role":"Lead Programmer","published":true}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.assets_upserted == 2);
	REQUIRE(result.media_items_upserted == 1);
	REQUIRE(result.alumni_upserted == 1);

	const auto logo = db.find_asset("logo.site");
	REQUIRE(logo.has_value());
	REQUIRE(logo->width == 400);

	REQUIRE(db.load_album("2025").size() == 1);
	REQUIRE(db.load_alumni(true).size() == 1);
	REQUIRE(db.load_alumni(true)[0].name == "A. Graduate");
}

TEST_CASE("scan reads the staff array from the manifest")
{
	const auto dir = make_media_dir("staff-happy");
	write_file(dir / "manifest.json", R"({
	  "staff": [
	    {"name":"A. Coach","role":"Head Coach","email":"coach@example.org","ordinal":1,"published":true}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.errors.empty());
	REQUIRE(result.staff_upserted == 1);

	const auto staff = db.load_staff(true);
	REQUIRE(staff.size() == 1);
	REQUIRE(staff[0].name == "A. Coach");
	REQUIRE(staff[0].role == "Head Coach");
	REQUIRE(staff[0].email == "coach@example.org");
}

TEST_CASE("a duplicate staff entry is reported rather than silently merged")
{
	// Silent merge would let a later entry overwrite an earlier one's published
	// flag — republishing someone who opted out.
	const auto dir = make_media_dir("dupstaff");
	write_file(dir / "manifest.json", R"({
	  "staff": [
	    {"name":"A. Coach","role":"Head Coach","email":"a@example.org","ordinal":1,"published":false},
	    {"name":"A. Coach","role":"Head Coach","email":"a@example.org","ordinal":1,"published":true}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.staff_upserted == 1);
	REQUIRE_FALSE(result.errors.empty());
	// The first entry wins, so the opt-out stands.
	REQUIRE(db.load_staff(true).empty());
	// The error reaches stderr and, from there, the container log — it must
	// name an ordinal, not the person.
	REQUIRE(result.errors[0].find("A. Coach") == std::string::npos);
}

TEST_CASE("a non-object entry in the staff array is rejected without throwing")
{
	const auto dir = make_media_dir("staffelem");
	write_file(dir / "manifest.json", R"({"staff": [42]})");

	media_db db{":memory:"};
	REQUIRE_NOTHROW(media::scan(db, dir));
	REQUIRE_FALSE(media::scan(db, dir).errors.empty());
}

TEST_CASE("scan rejects a staff entry with an empty name")
{
	const auto dir = make_media_dir("staff-noname");
	write_file(dir / "manifest.json", R"({
	  "staff": [{"name":"","role":"Head Coach","email":"coach@example.org"}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.staff_upserted == 0);
	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("staff") != std::string::npos);
	REQUIRE(db.load_staff(false).empty());
}

TEST_CASE("scan accepts an image with no alt text")
{
	// An image carries no description now; each place it is shown in does.
	const auto dir = make_media_dir("noalt");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":""}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	CHECK(result.errors.empty());
	CHECK(result.assets_upserted == 1);
	CHECK(db.find_asset("logo.site").has_value());
}

TEST_CASE("scan rejects an asset whose file is not under img/")
{
	// The media resource only ever serves <media-dir>/img/*. A manifest entry
	// pointing anywhere else must fail loudly at startup rather than 404
	// silently at render time — or, worse, resolve to something it shouldn't.
	const auto dir = make_media_dir("outside-img");
	write_file(dir / "secret.txt", "shh");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"secret.txt","alt":"Logo"}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.assets_upserted == 0);
	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("logo.site") != std::string::npos);
	REQUIRE_FALSE(db.find_asset("logo.site").has_value());
}

TEST_CASE("scan reports an asset whose file is missing from disk")
{
	const auto dir = make_media_dir("missing");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/absent.png","alt":"Logo"}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.assets_upserted == 0);
	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("logo.site") != std::string::npos);
	// The key, not the operator-chosen filename: a name like
	// "jane-smith-2024.jpg" has no business reaching the container log.
	REQUIRE(result.errors[0].find("absent.png") == std::string::npos);
}

TEST_CASE("scan never throws on a structurally malformed manifest")
{
	// Wt::Json's Array/Object conversion operators throw TypeException on a
	// type mismatch. scan() runs at server startup, so one typo'd manifest must
	// produce errors, not a boot failure.
	const auto dir = make_media_dir("malformed");

	for(const auto* const manifest: {R"({"assets": {}})", R"({"assets": "oops"})", R"({"assets": null})",
	                                 R"({"assets": [42]})", R"({"assets": ["not-an-object"]})", R"({"alumni": 7})",
	                                 R"({"staff": 7})", R"({"media_items": {"album": "2025"}})"})
	{
		write_file(dir / "manifest.json", manifest);

		media_db db{":memory:"};
		REQUIRE_NOTHROW(media::scan(db, dir));
		// And it reports the problem rather than swallowing it.
		REQUIRE_FALSE(media::scan(db, dir).errors.empty());
	}
}

TEST_CASE("a wrong-typed scalar field degrades instead of throwing")
{
	const auto dir = make_media_dir("badscalar");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Logo","width":"not-a-number"}]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	// toNumber() coerces and falls back, so the asset still loads.
	REQUIRE(result.assets_upserted == 1);
	const auto logo = db.find_asset("logo.site");
	REQUIRE(logo.has_value());
	REQUIRE(logo->width == 0);
}

TEST_CASE("load_album_names deduplicates across non-adjacent rows")
{
	// album and year are independent, so one album spanning two years
	// interleaves with other albums under "year desc, album".
	media_db db{":memory:"};

	const auto add = [&db](const std::string& album, int year, const std::string& key) {
		media_item_entry e;
		e.album     = album;
		e.year      = year;
		e.asset_key = key;
		db.upsert_media_item(e);
	};

	add("Regionals", 2025, "m1");
	add("Districts", 2024, "m2");
	add("Regionals", 2024, "m3");

	const auto names = db.load_album_names();
	REQUIRE(names.size() == 2);
	REQUIRE(std::count(names.begin(), names.end(), "Regionals") == 1);
}

TEST_CASE("scan reports a missing manifest without throwing")
{
	const auto dir = make_media_dir("nomanifest");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.errors.size() == 1);
	REQUIRE(result.errors[0].find("manifest.json") != std::string::npos);
}

TEST_CASE("scan is idempotent — re-running updates rather than duplicates")
{
	const auto dir = make_media_dir("idempotent");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","width":100}]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).assets_upserted == 1);

	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","width":200}]
	})");
	REQUIRE(media::scan(db, dir).assets_upserted == 1);

	const auto logo = db.find_asset("logo.site");
	REQUIRE(logo.has_value());
	REQUIRE(logo->width == 200);
}

TEST_CASE("a staff entry removed from the manifest is gone after the next scan")
{
	// This is the takedown case: a mentor or alumnus asks to be removed, the
	// operator deletes their manifest entry and restarts. If reconciliation is
	// ever removed from media::scan, this test must fail — the person stays
	// published forever with no error printed.
	const auto dir = make_media_dir("staff-takedown");
	write_file(dir / "manifest.json", R"({
	  "staff": [
	    {"name":"Kept Coach","role":"Head Coach","email":"kept@example.org","ordinal":1,"published":true},
	    {"name":"Leaving Coach","role":"Assistant Coach","email":"leaving@example.org","ordinal":2,"published":true}
	  ]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	REQUIRE(db.load_staff(false).size() == 2);

	write_file(dir / "manifest.json", R"({
	  "staff": [
	    {"name":"Kept Coach","role":"Head Coach","email":"kept@example.org","ordinal":1,"published":true}
	  ]
	})");
	const auto second = media::scan(db, dir);
	REQUIRE(second.errors.empty());
	REQUIRE(second.staff_removed == 1);

	const auto remaining = db.load_staff(false);
	REQUIRE(remaining.size() == 1);
	REQUIRE(remaining[0].name == "Kept Coach");
}

TEST_CASE("an alumni entry removed from the manifest is gone after the next scan")
{
	const auto dir = make_media_dir("alumni-takedown");
	write_file(dir / "manifest.json", R"({
	  "alumni": [
	    {"name":"Kept Graduate","grad_year":2020,"published":true},
	    {"name":"Leaving Graduate","grad_year":2021,"published":true}
	  ]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	REQUIRE(db.load_alumni(false).size() == 2);

	write_file(dir / "manifest.json", R"({
	  "alumni": [
	    {"name":"Kept Graduate","grad_year":2020,"published":true}
	  ]
	})");
	const auto second = media::scan(db, dir);
	REQUIRE(second.errors.empty());
	REQUIRE(second.alumni_removed == 1);

	const auto remaining = db.load_alumni(false);
	REQUIRE(remaining.size() == 1);
	REQUIRE(remaining[0].name == "Kept Graduate");
}

TEST_CASE("an asset removed from the manifest is gone after the next scan")
{
	const auto dir = make_media_dir("asset-takedown");
	write_file(dir / "img" / "kept.png", "fake-png");
	write_file(dir / "img" / "leaving.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"logo.kept","file":"img/kept.png","alt":"Kept"},
	    {"key":"logo.leaving","file":"img/leaving.png","alt":"Leaving"}
	  ]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	REQUIRE(db.find_asset("logo.leaving").has_value());

	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.kept","file":"img/kept.png","alt":"Kept"}]
	})");
	const auto second = media::scan(db, dir);
	REQUIRE(second.errors.empty());
	REQUIRE(second.assets_removed == 1);

	REQUIRE_FALSE(db.find_asset("logo.leaving").has_value());
	REQUIRE(db.find_asset("logo.kept").has_value());
}

TEST_CASE("a malformed manifest does not prune the existing store")
{
	// The guard that matters most: a scan that reports ANY error must leave
	// the store untouched, or a typo would look identical to "everyone
	// consented to be removed" and wipe the tier-2 store.
	const auto dir = make_media_dir("no-prune-on-error");
	write_file(dir / "manifest.json", R"({
	  "staff": [{"name":"Still Here","role":"Head Coach","email":"here@example.org","ordinal":1,"published":true}]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	REQUIRE(db.load_staff(false).size() == 1);

	// "staff" is now the wrong type entirely — a structurally malformed
	// manifest, not merely a missing field.
	write_file(dir / "manifest.json", R"({"staff": 7})");
	const auto second = media::scan(db, dir);
	REQUIRE_FALSE(second.errors.empty());
	REQUIRE(second.staff_removed == 0);

	const auto remaining = db.load_staff(false);
	REQUIRE(remaining.size() == 1);
	REQUIRE(remaining[0].name == "Still Here");
}

TEST_CASE("reconciliation_skipped reflects whether pruning ran")
{
	// This is the visibility half of the guard above: an operator who honours a
	// takedown request but leaves one unrelated error (a missing image) in the
	// manifest must be able to tell, from scan_result alone, that the removal
	// they just made did NOT take effect.
	const auto dir = make_media_dir("reconciliation-skipped");
	write_file(dir / "manifest.json", R"({
	  "staff": [{"name":"Leaving Coach","role":"Head Coach","email":"leaving@example.org","ordinal":1,"published":true}]
	})");

	media_db   db{":memory:"};
	const auto seeded = media::scan(db, dir);
	REQUIRE(seeded.errors.empty());
	REQUIRE_FALSE(seeded.reconciliation_skipped);
	REQUIRE(db.load_staff(false).size() == 1);

	// The takedown: "Leaving Coach" is dropped from the manifest entirely, a
	// different, valid staff entry replaces them, and one unrelated asset
	// points at a file that does not exist on disk.
	write_file(dir / "manifest.json", R"({
	  "staff": [{"name":"New Coach","role":"Assistant Coach","email":"new@example.org","ordinal":1,"published":true}],
	  "assets": [{"key":"logo.site","file":"img/absent.png","alt":"Logo"}]
	})");
	const auto second = media::scan(db, dir);

	REQUIRE_FALSE(second.errors.empty());
	REQUIRE(second.reconciliation_skipped);
	REQUIRE(second.staff_upserted == 1);
	REQUIRE(second.staff_removed == 0);

	// The existing behaviour this depends on: pruning did not run, so
	// "Leaving Coach" — absent from this manifest — is still in the store
	// alongside the newly upserted "New Coach". The takedown silently did not
	// apply, exactly as it must not.
	const auto remaining = db.load_staff(false);
	REQUIRE(remaining.size() == 2);
	REQUIRE(
	  std::any_of(remaining.begin(), remaining.end(), [](const auto& s) { return s.name == "Leaving Coach"; }));
}

TEST_CASE("find_unresolved reports referenced keys the store does not have")
{
	const auto dir = make_media_dir("unresolved");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Logo"}]
	})");

	media_db db{":memory:"};
	media::scan(db, dir);

	const auto missing = media::find_unresolved(db, {"logo.site", "logo.frc", "robot.robbie.hero"});
	REQUIRE(missing.size() == 2);
	REQUIRE(missing[0] == "logo.frc");
	REQUIRE(missing[1] == "robot.robbie.hero");

	REQUIRE(media::find_unresolved(db, {"logo.site"}).empty());
}

TEST_CASE("referenced_asset_keys collects keys from sections, robots, and sponsors")
{
	content_db db{":memory:"};

	page_entry page;
	page.slug          = "home";
	page.title         = "Home";
	page.published     = true;
	const auto page_id = db.add_page(page);

	section_entry with_asset;
	with_asset.page_id   = page_id;
	with_asset.ordinal   = 1;
	with_asset.type      = "hero";
	with_asset.asset_key = "hero.home";
	db.add_section(with_asset);

	section_entry without_asset;
	without_asset.page_id = page_id;
	without_asset.ordinal = 2;
	without_asset.type    = "text";
	db.add_section(without_asset);

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.hero_asset_key = "robot.unnamed.hero";
	db.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "sponsor.alpha";
	db.add_sponsor(sponsor);

	const auto keys = db.referenced_asset_keys();
	REQUIRE(keys.size() == 3);
	// Sorted and de-duplicated, and the empty key is never included.
	REQUIRE(keys[0] == "hero.home");
	REQUIRE(keys[1] == "robot.unnamed.hero");
	REQUIRE(keys[2] == "sponsor.alpha");
}

TEST_CASE("one photo listed in two albums survives a scan, and its withdrawal from one is honoured")
{
	// The end-to-end shape of the defect: the manifest is the source of truth,
	// and it could list a photo in two albums perfectly legitimately. The
	// upsert then overwrote one appearance with the other, and reconciliation
	// — keyed the same way — could not tell them apart either. A team reusing
	// a good picture across years lost a gallery entry with no error anywhere.
	const auto dir = make_media_dir("shared-photo");
	write_file(dir / "img" / "chassis.jpg", "fake-jpg");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"media.chassis","file":"img/chassis.jpg","alt":"The chassis on the bench"}
	  ],
	  "media_items": [
	    {"album":"build-season","year":2016,"caption":"In the shop","asset_key":"media.chassis","ordinal":1},
	    {"album":"highlights","year":2016,"caption":"Our favourite build","asset_key":"media.chassis","ordinal":1}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);

	REQUIRE(result.errors.empty());
	CHECK(result.media_items_upserted == 2);
	CHECK(result.media_items_removed == 0);

	REQUIRE(db.load_album("build-season").size() == 1);
	CHECK(db.load_album("build-season").front().caption == "In the shop");
	REQUIRE(db.load_album("highlights").size() == 1);
	CHECK(db.load_album("highlights").front().caption == "Our favourite build");

	// Now the team withdraws it from one album only — a real takedown shape,
	// and the half reconciliation used to get wrong in the other direction:
	// keeping either appearance kept both.
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"media.chassis","file":"img/chassis.jpg","alt":"The chassis on the bench"}
	  ],
	  "media_items": [
	    {"album":"build-season","year":2016,"caption":"In the shop","asset_key":"media.chassis","ordinal":1}
	  ]
	})");

	const auto second = media::scan(db, dir);
	REQUIRE(second.errors.empty());
	CHECK(second.media_items_removed == 1);
	CHECK(db.load_album("build-season").size() == 1);
	CHECK(db.load_album("highlights").empty());
}

TEST_CASE("scan mirrors places and each entry's words into the store", "[places]")
{
	const auto dir = make_media_dir("places");
	write_file(dir / "img" / "team.jpg", "fake-jpg");
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"photo.team","file":"img/team.jpg"}],
	  "media_items": [{"album":"2025","year":2025,"asset_key":"photo.team","ordinal":1,
	                   "alt":"The team lifting a crate","credit":"A parent","decorative":false}],
	  "alumni": [{"name":"A. Graduate","grad_year":2020,"asset_key":"photo.team","published":true,
	              "alt":"","credit":"","decorative":true}],
	  "staff": [{"name":"A. Coach","role":"Head Coach","asset_key":"photo.team","ordinal":1,"published":true,
	             "alt":"A coach at kickoff","credit":"","decorative":false}],
	  "places": [
	    {"place":"section:12","image":"photo.team","alt":"Our team at the regional","credit":"A photographer",
	     "decorative":false},
	    {"place":"robot:3","image":"photo.team","alt":"Tim lifting a crate","credit":"","decorative":false}
	  ]
	})");

	media_db   db{":memory:"};
	const auto result = media::scan(db, dir);
	REQUIRE(result.errors.empty());
	CHECK(result.places_upserted == 2);

	const auto section = db.find_place({media::place_kind::section, 12});
	REQUIRE(section.has_value());
	CHECK(section->key == media::place_key{media::place_kind::section, 12});
	CHECK(section->image_key == "photo.team");
	CHECK(section->words.alt_text == "Our team at the regional");
	CHECK(section->words.credit == "A photographer");
	CHECK_FALSE(section->words.decorative);

	const auto robot = db.find_place({media::place_kind::robot, 3});
	REQUIRE(robot.has_value());
	CHECK(robot->words.alt_text == "Tim lifting a crate");
	CHECK_FALSE(db.find_place({media::place_kind::sponsor, 3}).has_value());

	const auto album = db.load_album("2025");
	REQUIRE(album.size() == 1);
	CHECK(album[0].words.alt_text == "The team lifting a crate");
	CHECK(album[0].words.credit == "A parent");
	REQUIRE(db.load_alumni(false).size() == 1);
	CHECK(db.load_alumni(false)[0].words.decorative);
	REQUIRE(db.load_staff(false).size() == 1);
	CHECK(db.load_staff(false)[0].words.alt_text == "A coach at kickoff");

	// A place taken out of the manifest, and one's words changed, follow on the
	// next clean scan.
	write_file(dir / "manifest.json", R"({
	  "assets": [{"key":"photo.team","file":"img/team.jpg"}],
	  "places": [
	    {"place":"section:12","image":"photo.team","alt":"","credit":"","decorative":true}
	  ]
	})");
	const auto again = media::scan(db, dir);
	REQUIRE(again.errors.empty());
	CHECK(again.places_removed == 1);
	CHECK_FALSE(db.find_place({media::place_kind::robot, 3}).has_value());
	const auto changed = db.find_place({media::place_kind::section, 12});
	REQUIRE(changed.has_value());
	CHECK(changed->words.decorative);
	CHECK(changed->words.alt_text.empty());
	CHECK(changed->words.credit.empty());
}

TEST_CASE("a malformed place is dropped, named, and prunes nothing", "[places]")
{
	const auto dir = make_media_dir("places-malformed");
	write_file(dir / "manifest.json", R"({
	  "places": [
	    {"place":"section:1","image":"a","alt":"Kept","credit":"","decorative":false},
	    {"place":"robot:2","image":"a","alt":"Kept too","credit":"","decorative":false}
	  ]
	})");
	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());

	write_file(dir / "manifest.json", R"({
	  "places": [
	    {"place":"section:1","image":"a","alt":"","credit":"","decorative":false},
	    {"place":"robot:x","image":"a","alt":"Unreadable","credit":"","decorative":false}
	  ]
	})");
	const auto result = media::scan(db, dir);
	REQUIRE(result.errors.size() == 2);
	CHECK(result.reconciliation_skipped);
	CHECK(result.places_upserted == 0);
	// The site still has both places' last good words: a malformed entry is
	// never mistaken for a removed one.
	REQUIRE(db.find_place({media::place_kind::section, 1}).has_value());
	CHECK(db.find_place({media::place_kind::section, 1})->words.alt_text == "Kept");
	CHECK(db.find_place({media::place_kind::robot, 2}).has_value());
}

namespace
{
	// Every row's version, by table: a scan that left a row alone leaves its
	// version as it was (Wt::Dbo raises it on every write of the row).
	std::vector<long long> versions_of(const std::string& db_path, const std::string& table)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		Wt::Dbo::Transaction   t{session};
		std::vector<long long> out;
		for(const auto v: session.query<long long>("select version from \"" + table + "\" order by id").resultList())
		{
			out.push_back(v);
		}
		return out;
	}
} // namespace

TEST_CASE("a scan writes in one transaction and leaves unchanged rows untouched", "[scan][perf]")
{
	const auto dir = make_media_dir("one-transaction");
	write_file(dir / "img" / "logo.png", "fake-png");
	write_file(dir / "img" / "team.jpg", "fake-jpg");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"logo.site","file":"img/logo.png","width":400,"height":120},
	    {"key":"media.2025.01","file":"img/team.jpg"}
	  ],
	  "media_items": [
	    {"album":"2025","year":2025,"caption":"Regional","asset_key":"media.2025.01","ordinal":1,"alt":"The team"}
	  ],
	  "alumni": [{"name":"A. Graduate","grad_year":2020,"team_role":"Lead","published":true,"alt":"A"}],
	  "staff": [{"name":"A. Coach","role":"Head Coach","email":"c@example.org","ordinal":1,"published":true}],
	  "places": [{"place":"section:3","image":"logo.site","alt":"The logo"}]
	})");

	const auto db_path = test_support::unique_temp_path("ntr-media-one-transaction.sqlite3").string();
	media_db   db{db_path};

	const auto before_first = db.transactions_opened();
	REQUIRE(media::scan(db, dir).errors.empty());
	// Every upsert and every prune, in one transaction: one lock taken, one
	// commit, however many rows the image list has.
	CHECK(db.transactions_opened() - before_first == 1);

	const std::vector<std::string>      tables{"asset", "media_item", "alumni", "staff", "place"};
	std::vector<std::vector<long long>> first;
	for(const auto& table: tables)
	{
		first.push_back(versions_of(db_path, table));
		REQUIRE_FALSE(first.back().empty());
	}

	const auto before_second = db.transactions_opened();
	REQUIRE(media::scan(db, dir).errors.empty());
	CHECK(db.transactions_opened() - before_second == 1);
	// Nothing changed in the file, so no row was written again.
	for(std::size_t i = 0; i < tables.size(); ++i)
	{
		INFO(tables[i]);
		CHECK(versions_of(db_path, tables[i]) == first[i]);
	}

	// One entry changed: only its row is written.
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"logo.site","file":"img/logo.png","width":400,"height":121},
	    {"key":"media.2025.01","file":"img/team.jpg"}
	  ],
	  "media_items": [
	    {"album":"2025","year":2025,"caption":"Regional","asset_key":"media.2025.01","ordinal":1,"alt":"The team"}
	  ],
	  "alumni": [{"name":"A. Graduate","grad_year":2020,"team_role":"Lead","published":true,"alt":"A"}],
	  "staff": [{"name":"A. Coach","role":"Head Coach","email":"c@example.org","ordinal":1,"published":true}],
	  "places": [{"place":"section:3","image":"logo.site","alt":"The logo"}]
	})");
	REQUIRE(media::scan(db, dir).errors.empty());
	const auto assets = versions_of(db_path, "asset");
	REQUIRE(assets.size() == 2);
	CHECK(assets[0] > first[0][0]);
	CHECK(assets[1] == first[0][1]);
	CHECK(db.find_asset("logo.site")->height == 121);
}

TEST_CASE("scan records whether an image's smaller copy is on disk", "[small_copy]")
{
	const auto dir = make_media_dir("small-copy");
	write_file(dir / "img" / "big.jpg", "fake-jpg");
	write_file(dir / "img" / "big.800.jpg", "fake-copy");
	write_file(dir / "img" / "nocopy.jpg", "fake-jpg");
	write_file(dir / "img" / "small.jpg", "fake-jpg");
	write_file(dir / "img" / "small.800.jpg", "a stale copy of a smaller photo");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"big","file":"img/big.jpg","width":2400,"height":1600},
	    {"key":"nocopy","file":"img/nocopy.jpg","width":2400,"height":1600},
	    {"key":"small","file":"img/small.jpg","width":640,"height":480}
	  ]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	CHECK(db.find_asset("big")->small_copy);
	CHECK_FALSE(db.find_asset("nocopy")->small_copy);
	// No larger than the copy: never offered, whatever is on disk.
	CHECK_FALSE(db.find_asset("small")->small_copy);

	// The copy gone: the next scan says so.
	std::filesystem::remove(dir / "img" / "big.800.jpg");
	REQUIRE(media::scan(db, dir).errors.empty());
	CHECK_FALSE(db.find_asset("big")->small_copy);
}

TEST_CASE("a copy-shaped file another entry names is never offered as an image's copy", "[small_copy]")
{
	const auto dir = make_media_dir("small-copy-named");
	write_file(dir / "img" / "x.jpg", "fake-jpg");
	write_file(dir / "img" / "x.800.jpg", "another listed image");
	write_file(dir / "manifest.json", R"({
	  "assets": [
	    {"key":"x","file":"img/x.jpg","width":2400,"height":1600},
	    {"key":"k","file":"img/x.800.jpg","width":1000,"height":700}
	  ]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	CHECK_FALSE(db.find_asset("x")->small_copy);
}

TEST_CASE("the scan writes each alumnus's array index as ordinal", "[alumni_order]")
{
	const auto dir = make_media_dir("alumni-ordinal");
	write_file(dir / "manifest.json", R"({
	  "alumni": [
	    {"name":"Zed","grad_year":2020,"published":true},
	    {"name":"Amy","grad_year":2020,"published":true}
	  ]
	})");

	media_db db{":memory:"};
	REQUIRE(media::scan(db, dir).errors.empty());
	auto all = db.load_alumni(false);
	REQUIRE(all.size() == 2);
	CHECK(all[0].name == "Zed");
	CHECK(all[0].ordinal == 0);
	CHECK(all[1].name == "Amy");
	CHECK(all[1].ordinal == 1);

	// Swapped in the array, swapped on the next scan.
	write_file(dir / "manifest.json", R"({
	  "alumni": [
	    {"name":"Amy","grad_year":2020,"published":true},
	    {"name":"Zed","grad_year":2020,"published":true}
	  ]
	})");
	REQUIRE(media::scan(db, dir).errors.empty());
	all = db.load_alumni(false);
	REQUIRE(all.size() == 2);
	CHECK(all[0].name == "Amy");
	CHECK(all[1].name == "Zed");
}
