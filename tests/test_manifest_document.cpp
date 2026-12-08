#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include "media/manifest_document.hpp"
#include "temp_path.hpp"

namespace
{
	// A directory that cleans itself up, holding whatever image files a case
	// needs to exist for validation to accept an asset.
	struct temp_media_dir
	{
		std::filesystem::path path;

		explicit temp_media_dir(const std::string& stem):
		  path{test_support::unique_temp_path(stem)}
		{
			std::filesystem::create_directories(path / "img");
		}

		~temp_media_dir()
		{
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}

		temp_media_dir(const temp_media_dir&)            = delete;
		temp_media_dir& operator=(const temp_media_dir&) = delete;

		void write_image(const std::string& relative) const
		{
			std::ofstream out{path / relative, std::ios::binary};
			out << "not really an image, but a real file";
		}

	};
} // namespace

TEST_CASE("parsing reads every category out of a manifest", "[manifest]")
{
	const std::string text = R"({
	  "assets": [{"key": "logo.site", "file": "img/logo.png", "alt": "The team logo", "credit": "A photographer", "width": 10, "height": 20}],
	  "media_items": [{"album": "2025", "caption": "At competition", "asset_key": "logo.site", "year": 2025, "ordinal": 1}],
	  "alumni": [{"name": "A Person", "team_role": "Driver", "note": "Studying engineering", "asset_key": "logo.site", "grad_year": 2020, "published": true}],
	  "staff": [{"name": "A Coach", "role": "Head coach", "email": "coach@example.edu", "ordinal": 1, "published": true}]
	})";

	const auto parsed = media::parse_manifest(text, "test");
	CHECK(parsed.errors.empty());

	REQUIRE(parsed.document.assets.size() == 1);
	CHECK(parsed.document.assets[0].key == "logo.site");
	CHECK(parsed.document.assets[0].path == "img/logo.png");
	CHECK(parsed.document.assets[0].alt_text == "The team logo");
	CHECK(parsed.document.assets[0].credit == "A photographer");
	CHECK(parsed.document.assets[0].width == 10);
	CHECK(parsed.document.assets[0].height == 20);

	REQUIRE(parsed.document.media_items.size() == 1);
	CHECK(parsed.document.media_items[0].album == "2025");
	CHECK(parsed.document.media_items[0].year == 2025);

	REQUIRE(parsed.document.alumni.size() == 1);
	CHECK(parsed.document.alumni[0].name == "A Person");
	CHECK(parsed.document.alumni[0].grad_year == 2020);
	CHECK(parsed.document.alumni[0].published);

	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].email == "coach@example.edu");
}

TEST_CASE("parsing never throws on malformed input", "[manifest]")
{
	// scan() runs at server startup, where one typo'd manifest must not stop
	// the site from booting — and a CMS save must report a problem rather than
	// take down the session that made it.
	CHECK_FALSE(media::parse_manifest("{ not json", "test").errors.empty());
	CHECK_FALSE(media::parse_manifest(R"({"assets": "a string"})", "test").errors.empty());
	CHECK_FALSE(media::parse_manifest(R"({"assets": ["a string"]})", "test").errors.empty());
	CHECK(media::parse_manifest("{}", "test").errors.empty());
}

TEST_CASE("a duplicated top-level key is reported as an error naming the key", "[manifest]")
{
	// Wt::Json resolves a repeated top-level key as last-one-wins with no
	// exception and no trace of the earlier occurrence. Pasting a second
	// "staff" block instead of merging into the first is an ordinary mistake
	// on a file this project documents as hand-editable, and the outcome —
	// a whole category silently gone, with a clean parse — is exactly the
	// shape a takedown-launder needs.
	const std::string text = R"({
	  "assets": [],
	  "staff": [{"name": "Jane Mentor", "role": "Coach", "email": "", "ordinal": 0, "published": false}],
	  "alumni": [{"name": "Sam Alum", "team_role": "", "note": "", "asset_key": "", "grad_year": 2020, "published": false}],
	  "staff": []
	})";

	const auto parsed = media::parse_manifest(text, "test");
	REQUIRE_FALSE(parsed.errors.empty());

	bool names_staff = false;
	for(const auto& error: parsed.errors)
	{
		if(error.find("staff") != std::string::npos)
		{
			names_staff = true;
		}
	}
	CHECK(names_staff);

	// What Wt::Json actually kept: the second, empty "staff" — Jane is gone
	// from the parsed document too, which is the whole danger this closes.
	// The point of the fix is that this is now flagged, not that the
	// document magically recovers her.
	CHECK(parsed.document.staff.empty());
	REQUIRE(parsed.document.alumni.size() == 1);
	CHECK(parsed.document.alumni[0].name == "Sam Alum");
}

TEST_CASE("a value containing the literal text \"staff\": is not mistaken for a duplicated key", "[manifest]")
{
	// The test a naive substring scan would fail. The alt text below embeds
	// the exact characters a duplicate "staff" key would produce, but as the
	// VALUE of an asset nested two levels below the top of the document —
	// never in a position JSON grammar would call a key.
	const std::string text =
	  R"({"assets": [{"key": "logo.site", "file": "img/logo.png", )"
	  R"("alt": "Includes the literal text \"staff\": right here", )"
	  R"("credit": "", "width": 0, "height": 0}], "staff": []})";

	const auto parsed = media::parse_manifest(text, "test");
	CHECK(parsed.errors.empty());
	REQUIRE(parsed.document.assets.size() == 1);
	CHECK(parsed.document.assets[0].alt_text == R"(Includes the literal text "staff": right here)");
}

TEST_CASE("validation accepts an image with no alt text", "[manifest]")
{
	// The image no longer carries a description; each place it is shown in
	// does. An image entry without alt text is an ordinary image.
	const temp_media_dir media_dir{"manifest-alt"};
	media_dir.write_image("img/logo.png");

	media::manifest_document candidate;
	asset_entry              bare;
	bare.key         = "logo.bare";
	bare.path        = "img/logo.png";
	candidate.assets = {bare};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	CHECK(errors.empty());
	REQUIRE(accepted.assets.size() == 1);
	CHECK(accepted.assets[0].key == "logo.bare");
}

TEST_CASE("validation refuses an asset outside img/ and one with no file on disk", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-paths"};

	media::manifest_document candidate;
	asset_entry              escaping;
	escaping.key      = "escaping";
	escaping.path     = "../manifest.json";
	escaping.alt_text = "described";
	asset_entry missing;
	missing.key      = "missing";
	missing.path     = "img/absent.png";
	missing.alt_text = "described";
	candidate.assets = {escaping, missing};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	REQUIRE(errors.size() == 2);
	CHECK(errors[0].find("img/") != std::string::npos);
	CHECK(errors[1].find("not found") != std::string::npos);
	// The key, never the path: an operator-chosen filename like
	// "jane-smith-2024.jpg" is person-identifying and this string reaches a log.
	CHECK(errors[1].find("absent.png") == std::string::npos);
	CHECK(accepted.assets.empty());
}

TEST_CASE("validation refuses a dot, empty or backslash segment under img/ and pending/", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-segments"};
	std::filesystem::create_directories(media_dir.path / "img" / "sub");
	std::filesystem::create_directories(media_dir.path / "pending");
	for(const auto* const name: {"img/ok.png", "img/sub/ok.png", "pending/ok.png", "img/a..b.png"})
	{
		std::ofstream out{media_dir.path / name};
		out << "a real file";
	}
	{
		std::ofstream out{media_dir.path / "manifest.json"};
		out << "{}";
	}

	const auto with_path = [](const std::string& key, const std::string& path)
	{
		asset_entry e;
		e.key      = key;
		e.path     = path;
		e.alt_text = "described";
		return e;
	};

	// Everything the old prefix-only rule accepted that really is inside
	// img/ (or pending/) is still accepted.
	media::manifest_document good;
	good.assets = {with_path("a", "img/ok.png"), with_path("b", "img/sub/ok.png"), with_path("c", "pending/ok.png"),
	               with_path("d", "img/a..b.png")};
	media::manifest_document accepted;
	CHECK(media::validate_manifest(good, media_dir.path, accepted).empty());
	CHECK(accepted.assets.size() == 4);

	// Each of these resolves to a real file, so only the segment rule can
	// refuse it.
	for(const auto* const path: {"pending/../manifest.json", "img/../manifest.json", "img/./ok.png", "img//ok.png",
	                             "img/sub/../ok.png", "img\\..\\manifest.json"})
	{
		INFO(path);
		media::manifest_document bad;
		bad.assets = {with_path("bad.key", path)};
		media::manifest_document none;
		const auto               errors = media::validate_manifest(bad, media_dir.path, none);
		REQUIRE(errors.size() == 1);
		CHECK(errors[0].find("pending/") != std::string::npos);
		CHECK(none.assets.empty());
	}
}

TEST_CASE("validation refuses a duplicate staff entry without naming the person", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-staff"};

	media::manifest_document candidate;
	staff_entry              first;
	first.name      = "A Coach";
	first.role      = "Head coach";
	first.ordinal   = 1;
	first.published = true;
	staff_entry second = first;
	second.ordinal     = 2;
	second.published   = false;
	candidate.staff    = {first, second};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	REQUIRE(errors.size() == 1);
	// The ordinal, not the name. This string reaches stderr and from there the
	// container log; a real person's name belongs in the manifest, not in logs
	// an operator did not choose to expose.
	CHECK(errors[0].find("A Coach") == std::string::npos);
	CHECK(errors[0].find("ordinal 2") != std::string::npos);

	// First entry wins, including its published flag — the one way an unrelated
	// edit could otherwise republish someone who opted out.
	REQUIRE(accepted.staff.size() == 1);
	CHECK(accepted.staff[0].published);
}

TEST_CASE("validation refuses entries missing the field that identifies them", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-identity"};

	media::manifest_document candidate;
	candidate.assets.push_back({});                       // no key
	candidate.media_items.push_back({});                  // no asset_key
	candidate.alumni.push_back({});                       // no name
	candidate.staff.push_back({});                        // no name

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	CHECK(errors.size() == 4);
	CHECK(accepted.assets.empty());
	CHECK(accepted.media_items.empty());
	CHECK(accepted.alumni.empty());
	CHECK(accepted.staff.empty());
}

TEST_CASE("serialising round-trips through the parser", "[manifest]")
{
	media::manifest_document original;

	asset_entry asset;
	asset.key      = "logo.site";
	asset.path     = "img/logo.png";
	asset.alt_text = R"(A logo with "quotes", a backslash \ and a
newline)";
	asset.credit   = "A photographer";
	asset.width    = 800;
	asset.height   = 600;
	original.assets.push_back(asset);

	media_item_entry item;
	item.album     = "2025";
	item.caption   = "At the regional";
	item.asset_key = "logo.site";
	item.year      = 2025;
	item.ordinal   = 3;
	original.media_items.push_back(item);

	alumni_entry alumnus;
	alumnus.name      = "A Person";
	alumnus.team_role = "Driver";
	alumnus.note      = "Studying engineering";
	alumnus.asset_key = "logo.site";
	alumnus.grad_year = 2020;
	alumnus.published = true;
	original.alumni.push_back(alumnus);

	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Head coach";
	coach.email     = "coach@example.edu";
	coach.ordinal   = 1;
	coach.published = false;
	original.staff.push_back(coach);

	const auto text   = media::serialise_manifest(original);
	const auto parsed = media::parse_manifest(text, "round trip");
	REQUIRE(parsed.errors.empty());

	REQUIRE(parsed.document.assets.size() == 1);
	CHECK(parsed.document.assets[0].key == asset.key);
	CHECK(parsed.document.assets[0].path == asset.path);
	// The awkward one. An unmigrated manifest's image keeps its alt text and
	// credit through a save, for the migration to copy; a serialiser that loses
	// a quote or a newline silently rewrites what someone wrote about a
	// photograph of their child.
	CHECK(parsed.document.assets[0].alt_text == asset.alt_text);
	CHECK(parsed.document.assets[0].credit == asset.credit);
	CHECK(parsed.document.assets[0].width == 800);
	CHECK(parsed.document.assets[0].height == 600);

	REQUIRE(parsed.document.media_items.size() == 1);
	CHECK(parsed.document.media_items[0].album == item.album);
	CHECK(parsed.document.media_items[0].caption == item.caption);
	CHECK(parsed.document.media_items[0].asset_key == item.asset_key);
	CHECK(parsed.document.media_items[0].year == 2025);
	CHECK(parsed.document.media_items[0].ordinal == 3);

	REQUIRE(parsed.document.alumni.size() == 1);
	CHECK(parsed.document.alumni[0].name == alumnus.name);
	CHECK(parsed.document.alumni[0].team_role == alumnus.team_role);
	CHECK(parsed.document.alumni[0].note == alumnus.note);
	CHECK(parsed.document.alumni[0].asset_key == alumnus.asset_key);
	CHECK(parsed.document.alumni[0].grad_year == 2020);
	CHECK(parsed.document.alumni[0].published);

	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].name == coach.name);
	CHECK(parsed.document.staff[0].role == coach.role);
	CHECK(parsed.document.staff[0].email == coach.email);
	CHECK(parsed.document.staff[0].ordinal == 1);
	CHECK_FALSE(parsed.document.staff[0].published);
}

TEST_CASE("a staff asset_key round-trips through parse and write", "[manifest]")
{
	media::manifest_document original;
	staff_entry              coach;
	coach.name      = "A Coach";
	coach.role      = "Head coach";
	coach.asset_key = "staff.coach";
	original.staff.push_back(coach);

	const auto text = media::serialise_manifest(original);
	CHECK(text.find(R"("asset_key": "staff.coach")") != std::string::npos);
	const auto parsed = media::parse_manifest(text, "staff photo");
	REQUIRE(parsed.errors.empty());
	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].asset_key == "staff.coach");
}

TEST_CASE("a staff entry without an asset_key parses as no photo", "[manifest]")
{
	// Every manifest written before coaches had photos.
	const auto parsed = media::parse_manifest(
	  R"({"assets": [], "media_items": [], "alumni": [],
	  "staff": [{"name": "A Coach", "role": "Head coach", "email": "", "ordinal": 1, "published": true}]})",
	  "no staff photo");
	REQUIRE(parsed.errors.empty());
	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].asset_key.empty());
}

TEST_CASE("serialising is byte-stable and orders keys the same way every time", "[manifest]")
{
	media::manifest_document document;
	asset_entry              asset;
	asset.key      = "logo.site";
	asset.path     = "img/logo.png";
	asset.alt_text = "The team logo";
	document.assets.push_back(asset);

	const auto once  = media::serialise_manifest(document);
	const auto twice = media::serialise_manifest(document);
	// Byte-stable, so an export that changed nothing produces no diff. A
	// serialiser whose key order follows a hash container's iteration order
	// produces a different file on a different build.
	CHECK(once == twice);

	// Declared order, so a hand-diff of a backup against the live file is
	// readable rather than a reshuffle.
	CHECK(once.find(R"("key")") < once.find(R"("file")"));
	CHECK(once.find(R"("file")") < once.find(R"("alt")"));
	CHECK(once.find(R"("alt")") < once.find(R"("credit")"));
	CHECK(once.find(R"("credit")") < once.find(R"("width")"));
	CHECK(once.find(R"("assets")") < once.find(R"("media_items")"));
	CHECK(once.find(R"("media_items")") < once.find(R"("alumni")"));
	CHECK(once.find(R"("alumni")") < once.find(R"("staff")"));
}

TEST_CASE("an empty manifest serialises to something that parses", "[manifest]")
{
	// The state a fresh media store starts in, and the state a takedown of the
	// last remaining person leaves behind. Neither may produce a file that
	// startup then refuses.
	const auto text   = media::serialise_manifest(media::manifest_document{});
	const auto parsed = media::parse_manifest(text, "empty");
	CHECK(parsed.errors.empty());
	CHECK(parsed.document.assets.empty());
	CHECK(parsed.document.staff.empty());
}

TEST_CASE("two gallery entries sharing (asset_key, album) are refused", "[manifest]")
{
	const temp_media_dir media_dir{"manifest-gallery-dup"};

	media_item_entry first;
	first.asset_key = "logo.site";
	first.album     = "2025";
	first.caption   = "First";
	media_item_entry other_album = first;
	other_album.album            = "2024";
	media_item_entry duplicate   = first;
	duplicate.caption            = "Second";

	media::manifest_document candidate;
	candidate.media_items = {first, other_album, duplicate};

	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(candidate, media_dir.path, accepted);

	REQUIRE(errors.size() == 1);
	CHECK(errors[0] == "media: That image is already in 2025.");
	REQUIRE(accepted.media_items.size() == 2);
	CHECK(accepted.media_items[0].caption == "First");
}

// ── Words for each place (alt text per use) ──────────────────────────────

namespace
{
	// The canonical form serialise_manifest writes: a manifest with places,
	// and words on an album item, a coach and an alumnus. Every awkward
	// character a person might type into a description is in it.
	const std::string with_places = R"({
	"assets": [
		{
			"key": "photo.team",
			"file": "img/team.jpg",
			"width": 800,
			"height": 600
		}
	],
	"media_items": [
		{
			"album": "2025",
			"asset_key": "photo.team",
			"caption": "At the regional",
			"year": 2025,
			"ordinal": 1,
			"alt": "The team lifting a crate",
			"credit": "A parent",
			"decorative": false
		}
	],
	"alumni": [
		{
			"name": "A Person",
			"grad_year": 2020,
			"team_role": "Driver",
			"note": "",
			"asset_key": "photo.team",
			"published": true,
			"alt": "",
			"credit": "",
			"decorative": true
		}
	],
	"staff": [
		{
			"name": "A Coach",
			"role": "Head coach",
			"email": "",
			"asset_key": "photo.team",
			"ordinal": 1,
			"published": true,
			"alt": "A coach with \"quotes\", a backslash \\ and a\nnewline",
			"credit": "",
			"decorative": false
		}
	],
	"places": [
		{
			"place": "section:12",
			"image": "photo.team",
			"alt": "Our team at the 2026 regional",
			"credit": "A photographer",
			"decorative": false
		},
		{
			"place": "robot:3",
			"image": "photo.team",
			"alt": "Tim lifting a crate",
			"credit": "",
			"decorative": false
		},
		{
			"place": "sponsor:7",
			"image": "photo.team",
			"alt": "",
			"credit": "",
			"decorative": true
		}
	]
}
)";
} // namespace

TEST_CASE("a manifest with places and words round-trips byte for byte", "[manifest][places]")
{
	const auto parsed = media::parse_manifest(with_places, "places");
	REQUIRE(parsed.errors.empty());
	CHECK(parsed.document.has_places_section);

	REQUIRE(parsed.document.places.size() == 3);
	CHECK(parsed.document.places[0].key == media::place_key{media::place_kind::section, 12});
	CHECK(parsed.document.places[0].image_key == "photo.team");
	CHECK(parsed.document.places[0].words.alt_text == "Our team at the 2026 regional");
	CHECK(parsed.document.places[0].words.credit == "A photographer");
	CHECK_FALSE(parsed.document.places[0].words.decorative);
	CHECK(parsed.document.places[1].key == media::place_key{media::place_kind::robot, 3});
	CHECK(parsed.document.places[1].words.alt_text == "Tim lifting a crate");
	CHECK(parsed.document.places[2].key == media::place_key{media::place_kind::sponsor, 7});
	CHECK(parsed.document.places[2].words.decorative);

	REQUIRE(parsed.document.media_items.size() == 1);
	CHECK(parsed.document.media_items[0].words.alt_text == "The team lifting a crate");
	CHECK(parsed.document.media_items[0].words.credit == "A parent");
	CHECK_FALSE(parsed.document.media_items[0].words.decorative);
	REQUIRE(parsed.document.alumni.size() == 1);
	CHECK(parsed.document.alumni[0].words.decorative);
	REQUIRE(parsed.document.staff.size() == 1);
	CHECK(parsed.document.staff[0].words.alt_text == "A coach with \"quotes\", a backslash \\ and a\nnewline");

	CHECK(media::serialise_manifest(parsed.document) == with_places);
}

TEST_CASE("entries without words parse as undescribed", "[manifest][places]")
{
	const auto parsed = media::parse_manifest(
	  R"({"media_items": [{"album": "2025", "asset_key": "a", "year": 2025, "ordinal": 1}],
	  "alumni": [{"name": "A Person", "grad_year": 2020}],
	  "staff": [{"name": "A Coach", "role": "Head coach"}]})",
	  "no words");
	REQUIRE(parsed.errors.empty());
	CHECK(parsed.document.media_items.at(0).words.alt_text.empty());
	CHECK(parsed.document.media_items.at(0).words.credit.empty());
	CHECK_FALSE(parsed.document.media_items.at(0).words.decorative);
	CHECK_FALSE(parsed.document.alumni.at(0).words.described());
	CHECK_FALSE(parsed.document.staff.at(0).words.described());
}

TEST_CASE("an unmigrated manifest keeps its image alt and credit through a save", "[manifest][places]")
{
	// Until the migration has copied them onto every place, an image's words
	// are the only copy: a CMS save before it (the migration's own save
	// refused, say) must not erase them.
	const std::string unmigrated = R"({
	"assets": [
		{
			"key": "logo.site",
			"file": "img/logo.png",
			"alt": "The team logo",
			"credit": "A designer",
			"width": 10,
			"height": 20
		}
	],
	"media_items": [],
	"alumni": [],
	"staff": []
}
)";
	const auto parsed = media::parse_manifest(unmigrated, "old manifest");
	REQUIRE(parsed.errors.empty());
	CHECK_FALSE(parsed.document.has_places_section);
	REQUIRE(parsed.document.assets.size() == 1);
	CHECK(parsed.document.assets[0].alt_text == "The team logo");
	CHECK(parsed.document.assets[0].credit == "A designer");

	CHECK(media::serialise_manifest(parsed.document) == unmigrated);
}

TEST_CASE("a migrated manifest writes no image alt or credit", "[manifest][places]")
{
	const auto parsed = media::parse_manifest(
	  R"({"assets": [{"key": "logo.site", "file": "img/logo.png", "alt": "The team logo", "credit": "A designer",
	  "width": 10, "height": 20}], "places": []})",
	  "migrated manifest");
	REQUIRE(parsed.errors.empty());
	CHECK(parsed.document.has_places_section);
	// Still read, so a stray hand-written one is visible to a reader of the
	// document, but never written back: the words belong to each place.
	CHECK(parsed.document.assets[0].alt_text == "The team logo");

	const auto text = media::serialise_manifest(parsed.document);
	CHECK(text.find("The team logo") == std::string::npos);
	CHECK(text.find("A designer") == std::string::npos);
	CHECK(text.find(R"("credit")") == std::string::npos);
	CHECK(text.find(R"("logo.site")") != std::string::npos);
	CHECK(text.find(R"("places": [])") != std::string::npos);
}

TEST_CASE("has_places_section says whether the manifest had a places key", "[manifest][places]")
{
	const auto without = media::parse_manifest(R"({"assets": []})", "without");
	REQUIRE(without.errors.empty());
	CHECK_FALSE(without.document.has_places_section);
	// Written back without one, so the migration still sees an unmigrated file.
	CHECK(media::serialise_manifest(without.document).find(R"("places")") == std::string::npos);

	const auto empty = media::parse_manifest(R"({"assets": [], "places": []})", "empty");
	REQUIRE(empty.errors.empty());
	CHECK(empty.document.has_places_section);
	CHECK(empty.document.places.empty());
	// And kept on the way back out, even with nothing in it.
	const auto text = media::serialise_manifest(empty.document);
	CHECK(text.find(R"("places": [])") != std::string::npos);
	CHECK(media::parse_manifest(text, "again").document.has_places_section);
}

TEST_CASE("a places key that is not an array is an error", "[manifest][places]")
{
	const auto parsed = media::parse_manifest(R"({"places": {"place": "section:1"}})", "bad places");
	REQUIRE(parsed.errors.size() == 1);
	CHECK(parsed.errors[0].find("places") != std::string::npos);
	CHECK(parsed.document.places.empty());
}

TEST_CASE("a duplicated places key is an error", "[manifest][places]")
{
	const auto parsed = media::parse_manifest(R"({"places": [], "places": []})", "twice");
	REQUIRE_FALSE(parsed.errors.empty());
	CHECK(parsed.errors[0].find("places") != std::string::npos);
}

TEST_CASE("an unreadable place key and an undescribed place are dropped and named", "[manifest][places]")
{
	const temp_media_dir media_dir{"manifest-places"};

	const auto parsed = media::parse_manifest(R"({"places": [
	  {"place": "section:1", "image": "a", "alt": "Described", "credit": "", "decorative": false},
	  {"place": "section:2", "image": "a", "alt": "   ", "credit": "Someone", "decorative": false},
	  {"place": "robot:4", "image": "a", "alt": "", "credit": "", "decorative": true},
	  {"place": "section:x", "image": "a", "alt": "Described", "credit": "", "decorative": false},
	  {"place": "section:1", "image": "b", "alt": "A second", "credit": "", "decorative": false}
	]})",
	                                          "places");
	// A key that does not read names no place, so the parse drops the entry
	// and says which.
	REQUIRE(parsed.errors.size() == 1);
	CHECK(parsed.errors[0].find("section:x") != std::string::npos);
	CHECK(parsed.document.places.size() == 4);

	// Blank alt text with Decorative unticked, and a second entry for one
	// place, are the validator's (the first entry wins).
	media::manifest_document accepted;
	const auto               errors = media::validate_manifest(parsed.document, media_dir.path, accepted);

	REQUIRE(errors.size() == 2);
	CHECK(errors[0].find("section:2") != std::string::npos);
	CHECK(errors[1].find("section:1") != std::string::npos);

	REQUIRE(accepted.places.size() == 2);
	CHECK(accepted.places[0].key == media::place_key{media::place_kind::section, 1});
	CHECK(accepted.places[0].image_key == "a");
	CHECK(accepted.places[1].key == media::place_key{media::place_kind::robot, 4});
	CHECK(accepted.places[1].words.decorative);
}

TEST_CASE("validation keeps an album item, a coach and an alumnus with no words", "[manifest][places]")
{
	// An entry with no words is undescribed: not drawn, listed on the worklist,
	// and never dropped, or a pre-migration manifest would lose every album
	// photo, coach and alumnus at once.
	const temp_media_dir media_dir{"manifest-entry-words"};

	media::manifest_document candidate;
	media_item_entry         item;
	item.asset_key = "a";
	item.album     = "2025";
	candidate.media_items.push_back(item);
	alumni_entry alumnus;
	alumnus.name = "A Person";
	candidate.alumni.push_back(alumnus);
	staff_entry coach;
	coach.name = "A Coach";
	candidate.staff.push_back(coach);

	media::manifest_document accepted;
	CHECK(media::validate_manifest(candidate, media_dir.path, accepted).empty());
	CHECK(accepted.media_items.size() == 1);
	CHECK(accepted.alumni.size() == 1);
	CHECK(accepted.staff.size() == 1);
}

TEST_CASE("validation carries has_places_section into the accepted document", "[manifest][places]")
{
	const temp_media_dir     media_dir{"manifest-places-flag"};
	media::manifest_document candidate;
	candidate.has_places_section = true;
	media::manifest_document accepted;
	CHECK(media::validate_manifest(candidate, media_dir.path, accepted).empty());
	CHECK(accepted.has_places_section);
}
