#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>

#include "content/content_db.hpp"
#include "media/alt_migration.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"
#include "temp_path.hpp"

// The one-time alt-text-per-use migration: each image's old alt text and
// credit copied onto every place that uses it, then "places" written, once.

namespace
{
	struct migration_fixture
	{
		std::filesystem::path  root;
		std::filesystem::path  db_path;
		media_db               media;
		media::manifest_writer writer;
		content_db             content;

		explicit migration_fixture(const std::string& stem):
		  root{test_support::unique_temp_path(stem)},
		  db_path{root / "northtown.db"},
		  media{(std::filesystem::create_directories(root / "img"), db_path.string())},
		  writer{media, root},
		  content{db_path.string()}
		{
		}

		~migration_fixture()
		{
			std::error_code ec;
			std::filesystem::remove_all(root, ec);
		}

		migration_fixture(const migration_fixture&)            = delete;
		migration_fixture& operator=(const migration_fixture&) = delete;

		void write_image(const std::string& name) const
		{
			std::ofstream out{root / "img" / name, std::ios::binary};
			out << "a real file";
		}

		void write_manifest(const std::string& text) const
		{
			std::ofstream out{root / "manifest.json"};
			out << text;
		}

		std::string read_manifest() const
		{
			std::ifstream     in{root / "manifest.json"};
			std::stringstream buffer;
			buffer << in.rdbuf();
			return buffer.str();
		}
	};

	asset_entry image(const std::string& key, const std::string& file, const std::string& alt, const std::string& credit)
	{
		asset_entry a;
		a.key      = key;
		a.path     = "img/" + file;
		a.alt_text = alt;
		a.credit   = credit;
		return a;
	}

	long long add_page(content_db& db, const std::string& slug)
	{
		page_entry page;
		page.slug      = slug;
		page.title     = slug;
		page.nav_label = slug;
		page.published = true;
		return db.add_page(page);
	}

	long long add_section(content_db& db, long long page_id, int ordinal, const std::string& type, const std::string& key)
	{
		section_entry section;
		section.page_id   = page_id;
		section.ordinal   = ordinal;
		section.type      = type;
		section.asset_key = key;
		return db.add_section(section);
	}

	std::optional<media::place_entry> place_for(const media::manifest_document& doc, media::place_kind kind, long long id)
	{
		const auto found = std::ranges::find(doc.places, media::place_key{kind, id}, &media::place_entry::key);
		if(found == doc.places.end())
		{
			return std::nullopt;
		}
		return *found;
	}

	// The fixture of the brief: images A, B, C and the photos, an album X,
	// a coach and an alumnus; two sections on A, a gallery naming X, a robot
	// on B and a sponsor on C.
	struct full_fixture
	{
		migration_fixture f;
		long long         first_section{0};
		long long         second_section{0};
		long long         gallery_section{0};
		long long         robot_id{0};
		long long         sponsor_id{0};

		explicit full_fixture(const std::string& stem):
		  f{stem}
		{
			for(const auto* name: {"a.jpg", "b.jpg", "c.png", "album.jpg", "coach.jpg", "alum.jpg"})
			{
				f.write_image(name);
			}
			media::manifest_document doc;
			doc.assets.push_back(image("img.a", "a.jpg", "Students at the pit", "Photo by A"));
			doc.assets.push_back(image("img.b", "b.jpg", "The robot Tim", "Photo by B"));
			doc.assets.push_back(image("img.c", "c.png", "Acme logo", ""));
			doc.assets.push_back(image("img.album", "album.jpg", "A match in progress", "Photo by D"));
			doc.assets.push_back(image("img.coach", "coach.jpg", "Coach smiling", "Photo by E"));
			doc.assets.push_back(image("img.alum", "alum.jpg", "An alumnus", "Photo by F"));

			media_item_entry item;
			item.year      = 2025;
			item.album     = "X";
			item.asset_key = "img.album";
			doc.media_items.push_back(item);

			staff_entry coach;
			coach.name      = "Coach";
			coach.role      = "Head coach";
			coach.asset_key = "img.coach";
			doc.staff.push_back(coach);

			alumni_entry alum;
			alum.name      = "Alum";
			alum.grad_year = 2020;
			alum.asset_key = "img.alum";
			doc.alumni.push_back(alum);

			REQUIRE_FALSE(doc.has_places_section);
			f.write_manifest(media::serialise_manifest(doc));

			const auto page = add_page(f.content, "home");
			first_section   = add_section(f.content, page, 1, "hero", "img.a");
			second_section  = add_section(f.content, page, 2, "text", "img.a");
			gallery_section = add_section(f.content, page, 3, "gallery", "X");

			robot_entry robot;
			robot.year           = 2025;
			robot.name           = "Tim";
			robot.slug           = "tim";
			robot.hero_asset_key = "img.b";
			robot_id             = f.content.add_robot(robot);

			sponsor_entry sponsor;
			sponsor.name           = "Acme";
			sponsor.tier           = "Gold";
			sponsor.logo_asset_key = "img.c";
			sponsor_id             = f.content.add_sponsor(sponsor);
		}
	};
} // namespace

TEST_CASE("the migration copies each image's words onto every place that uses it", "[alt_migration]")
{
	full_fixture fx{"alt-migration-copies"};
	auto&        f = fx.f;

	const auto result = media::migrate_alt_to_places(f.writer, f.content);
	CHECK(result.errors.empty());
	CHECK(result.ran);
	CHECK(result.places_written == 4);
	CHECK(result.entries_written == 3);
	CHECK(result.saved);

	const auto loaded = f.writer.load();
	REQUIRE(loaded.errors.empty());
	const auto& doc = loaded.document;
	CHECK(doc.has_places_section);

	const media::place_words a_words{"Students at the pit", "Photo by A", false};
	for(const auto id: {fx.first_section, fx.second_section})
	{
		const auto place = place_for(doc, media::place_kind::section, id);
		REQUIRE(place.has_value());
		CHECK(place->image_key == "img.a");
		CHECK(place->words == a_words);
	}
	CHECK_FALSE(place_for(doc, media::place_kind::section, fx.gallery_section).has_value());

	const auto robot = place_for(doc, media::place_kind::robot, fx.robot_id);
	REQUIRE(robot.has_value());
	CHECK(robot->image_key == "img.b");
	CHECK(robot->words == media::place_words{"The robot Tim", "Photo by B", false});

	const auto sponsor = place_for(doc, media::place_kind::sponsor, fx.sponsor_id);
	REQUIRE(sponsor.has_value());
	CHECK(sponsor->words == media::place_words{"Acme logo", "", false});

	REQUIRE(doc.media_items.size() == 1);
	CHECK(doc.media_items[0].words == media::place_words{"A match in progress", "Photo by D", false});
	REQUIRE(doc.staff.size() == 1);
	CHECK(doc.staff[0].words == media::place_words{"Coach smiling", "Photo by E", false});
	REQUIRE(doc.alumni.size() == 1);
	CHECK(doc.alumni[0].words == media::place_words{"An alumnus", "Photo by F", false});

	// The image itself carries no words any more.
	for(const auto& asset: doc.assets)
	{
		CHECK(asset.alt_text.empty());
		CHECK(asset.credit.empty());
	}

	// And the migration took a backup, as every save does.
	CHECK(std::filesystem::exists(f.writer.backups_dir()));
	CHECK_FALSE(f.writer.backups_dir_is_empty());

	// media_db mirrors what was written.
	CHECK(f.media.find_asset("img.a").has_value());
}

TEST_CASE("a Not-on-site page, robot and sponsor get their places too", "[alt_migration]")
{
	// Words written for an item taken off the site are still its words when
	// it is published again: the migration reads every row, not only the
	// ones a visitor sees.
	migration_fixture f{"alt-migration-not-on-site"};
	for(const auto* name: {"a.jpg", "b.jpg", "c.png"})
	{
		f.write_image(name);
	}
	media::manifest_document doc;
	doc.assets.push_back(image("img.a", "a.jpg", "Students at the pit", "Photo by A"));
	doc.assets.push_back(image("img.b", "b.jpg", "The robot Tim", ""));
	doc.assets.push_back(image("img.c", "c.png", "Acme logo", ""));
	f.write_manifest(media::serialise_manifest(doc));

	page_entry page;
	page.slug           = "draft-only";
	page.title          = "Draft only";
	page.nav_label      = "Draft only";
	page.published      = false;
	const auto page_id  = f.content.add_page(page);
	const auto section  = add_section(f.content, page_id, 1, "hero", "img.a");

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "img.b";
	robot.published      = false;
	const auto robot_id  = f.content.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name           = "Acme";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "img.c";
	sponsor.published      = false;
	const auto sponsor_id  = f.content.add_sponsor(sponsor);

	const auto result = media::migrate_alt_to_places(f.writer, f.content);
	REQUIRE(result.saved);
	CHECK(result.places_written == 3);

	const auto loaded = f.writer.load();
	const auto on_section = place_for(loaded.document, media::place_kind::section, section);
	REQUIRE(on_section.has_value());
	CHECK(on_section->words == media::place_words{"Students at the pit", "Photo by A", false});
	const auto on_robot = place_for(loaded.document, media::place_kind::robot, robot_id);
	REQUIRE(on_robot.has_value());
	CHECK(on_robot->words.alt_text == "The robot Tim");
	const auto on_sponsor = place_for(loaded.document, media::place_kind::sponsor, sponsor_id);
	REQUIRE(on_sponsor.has_value());
	CHECK(on_sponsor->words.alt_text == "Acme logo");
}

TEST_CASE("words a coach wrote on an album photo or a person before the migration ran are kept",
          "[alt_migration]")
{
	// /admin/media's gallery rows and /admin/media/people write an entry's own
	// words whatever the manifest's state, so a manifest whose migration has
	// not yet succeeded can hold them; the image's old words never overwrite
	// them.
	full_fixture fx{"alt-migration-keeps-entry-words"};
	auto&        f = fx.f;
	{
		auto loaded = f.writer.load();
		REQUIRE(loaded.errors.empty());
		loaded.document.media_items[0].words = media::place_words{"Written on the album row", "", false};
		loaded.document.staff[0].words       = media::place_words{"", "", true};
		f.write_manifest(media::serialise_manifest(loaded.document));
	}

	REQUIRE(media::migrate_alt_to_places(f.writer, f.content).ran);
	const auto doc = f.writer.load().document;
	CHECK(doc.media_items[0].words == media::place_words{"Written on the album row", "", false});
	CHECK(doc.staff[0].words == media::place_words{"", "", true});
	// An entry with none still gets its image's old words.
	CHECK(doc.alumni[0].words == media::place_words{"An alumnus", "Photo by F", false});
}

TEST_CASE("the migration runs once: a second run changes nothing", "[alt_migration]")
{
	full_fixture fx{"alt-migration-once"};
	auto&        f = fx.f;

	REQUIRE(media::migrate_alt_to_places(f.writer, f.content).ran);
	const auto after_first = f.read_manifest();

	const auto second = media::migrate_alt_to_places(f.writer, f.content);
	CHECK_FALSE(second.ran);
	CHECK(second.places_written == 0);
	CHECK(second.errors.empty());
	CHECK(f.read_manifest() == after_first);
}

TEST_CASE("the migration writes an empty places array when nothing uses an image", "[alt_migration]")
{
	migration_fixture f{"alt-migration-empty"};
	f.write_image("a.jpg");
	media::manifest_document doc;
	doc.assets.push_back(image("img.a", "a.jpg", "Unused", ""));
	f.write_manifest(media::serialise_manifest(doc));

	const auto result = media::migrate_alt_to_places(f.writer, f.content);
	CHECK(result.ran);
	CHECK(result.errors.empty());
	CHECK(result.places_written == 0);
	CHECK(f.read_manifest().find(R"("places")") != std::string::npos);
	CHECK(f.writer.load().document.has_places_section);
}

TEST_CASE("an image with no old alt text gives its users no place, never a blank one", "[alt_migration]")
{
	migration_fixture f{"alt-migration-blank"};
	f.write_image("a.jpg");
	f.write_image("p.jpg");
	media::manifest_document doc;
	doc.assets.push_back(image("img.a", "a.jpg", "", "Photo by A"));
	doc.assets.push_back(image("img.p", "p.jpg", "  ", ""));
	staff_entry coach;
	coach.name      = "Coach";
	coach.asset_key = "img.p";
	doc.staff.push_back(coach);
	f.write_manifest(media::serialise_manifest(doc));

	const auto page    = add_page(f.content, "home");
	const auto section = add_section(f.content, page, 1, "hero", "img.a");

	const auto result = media::migrate_alt_to_places(f.writer, f.content);
	CHECK(result.ran);
	CHECK(result.errors.empty());
	CHECK(result.places_written == 0);

	const auto loaded = f.writer.load();
	REQUIRE(loaded.errors.empty());
	CHECK(loaded.document.has_places_section);
	CHECK_FALSE(place_for(loaded.document, media::place_kind::section, section).has_value());
	REQUIRE(loaded.document.staff.size() == 1);
	CHECK(loaded.document.staff[0].words == media::place_words{});
}

TEST_CASE("a manifest changed on disk during the migration is not overwritten", "[alt_migration]")
{
	full_fixture fx{"alt-migration-conflict"};
	auto&        f = fx.f;

	std::string interloper;
	const auto  result = media::migrate_alt_to_places(f.writer, f.content, [&] {
        f.write_manifest(R"({"assets": []})");
        interloper = f.read_manifest();
    });
	CHECK(result.ran);
	CHECK(result.places_written == 0);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors[0].find("changed") != std::string::npos);
	CHECK(f.read_manifest() == interloper);
}

TEST_CASE("an error already in the manifest does not block the migration, and is still listed after it",
          "[alt_migration]")
{
	full_fixture fx{"alt-migration-existing-error"};
	auto&        f = fx.f;

	// An image's file gone by hand: validate_manifest refuses that entry
	// before and after the migration alike.
	std::filesystem::remove(f.root / "img" / "b.jpg");
	const auto before = f.writer.load();
	REQUIRE_FALSE(before.errors.empty());

	const auto result = media::migrate_alt_to_places(f.writer, f.content);
	CHECK(result.ran);
	CHECK(result.saved);
	CHECK(result.errors.empty());
	CHECK(result.places_written == 4);

	const auto loaded = f.writer.load();
	CHECK(loaded.document.has_places_section);
	const auto hero = place_for(loaded.document, media::place_kind::section, fx.first_section);
	REQUIRE(hero.has_value());
	CHECK(hero->words.alt_text == "Students at the pit");
	// The problem is not hidden by the migration: the image list still
	// reports it, and the scan still drops that entry.
	CHECK(loaded.errors == before.errors);
	CHECK(std::ranges::any_of(loaded.errors, [](const std::string& e) {
		return e.find("'img.b' file not found on disk") != std::string::npos;
	}));
}

TEST_CASE("a migration save that would add an error of its own is still refused, and the file kept",
          "[alt_migration]")
{
	full_fixture fx{"alt-migration-new-error"};
	auto&        f = fx.f;
	std::filesystem::remove(f.root / "img" / "b.jpg");

	const auto loaded = f.writer.load();
	REQUIRE_FALSE(loaded.errors.empty());
	const auto before = f.read_manifest();

	auto candidate               = loaded.document;
	candidate.has_places_section = true;
	// A place with no words and Decorative unticked: an error the file on
	// disk does not have.
	candidate.places.push_back({.key = {media::place_kind::section, fx.first_section}, .image_key = "img.a"});

	const auto saved = f.writer.save(candidate, loaded.on_disk_text, media::save_mode::alt_migration);
	CHECK_FALSE(saved.ok);
	CHECK(std::ranges::any_of(saved.errors, [](const std::string& e) {
		return e.find("place 'section:") != std::string::npos;
	}));
	CHECK(f.read_manifest() == before);
}

TEST_CASE("an ordinary save over a manifest with an error is still refused", "[alt_migration]")
{
	full_fixture fx{"alt-migration-ordinary-refused"};
	auto&        f = fx.f;
	std::filesystem::remove(f.root / "img" / "b.jpg");

	const auto loaded = f.writer.load();
	const auto before = f.read_manifest();
	const auto saved  = f.writer.save(loaded.document, loaded.on_disk_text);
	CHECK_FALSE(saved.ok);
	CHECK(f.read_manifest() == before);
}

TEST_CASE("a migration refused by the writer says images are not shown until it succeeds", "[alt_migration]")
{
	full_fixture fx{"alt-migration-refused-wording"};
	auto&        f = fx.f;

	const auto result = media::migrate_alt_to_places(f.writer, f.content, [&] { f.write_manifest(R"({"assets": []})"); });
	CHECK(result.ran);
	CHECK_FALSE(result.saved);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors[0].find("not shown") != std::string::npos);
}

TEST_CASE("no manifest at all is nothing to migrate", "[alt_migration]")
{
	migration_fixture f{"alt-migration-absent"};
	const auto        result = media::migrate_alt_to_places(f.writer, f.content);
	CHECK_FALSE(result.ran);
	CHECK(result.errors.empty());
	CHECK_FALSE(std::filesystem::exists(f.root / "manifest.json"));
}
