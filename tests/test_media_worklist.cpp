#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "admin/media_worklist.hpp"
#include "content/content_db.hpp"
#include "media/manifest_document.hpp"
#include "media/media_store.hpp"

// The dashboard's three image worklists, as pure computations. The dashboard's
// own rendering of them is pinned in test_admin_shell.cpp.

namespace
{
	long long add_page(content_db& db, const std::string& slug, const std::string& title, bool published)
	{
		page_entry page;
		page.slug      = slug;
		page.title     = title;
		page.nav_label = title;
		page.published = published;
		return db.add_page(page);
	}

	long long add_section(content_db& db, long long page_id, int ordinal, const std::string& type, const std::string& asset_key)
	{
		section_entry section;
		section.page_id   = page_id;
		section.ordinal   = ordinal;
		section.type      = type;
		section.asset_key = asset_key;
		return db.add_section(section);
	}

	asset_entry asset(const std::string& key, const std::string& path)
	{
		asset_entry a;
		a.key      = key;
		a.path     = path;
		a.alt_text = "Alt for " + key;
		return a;
	}

	bool has_key(const std::vector<admin::missing_image>& missing, const std::string& key)
	{
		return std::ranges::any_of(missing, [&key](const admin::missing_image& m) { return m.key == key; });
	}

	// A media directory under the temp directory, removed afterwards. Never
	// the real media/: remove_all follows wherever this points.
	struct temp_media_dir
	{
		std::filesystem::path root;

		temp_media_dir():
		  root{std::filesystem::temp_directory_path() / ("worklist-test-" + std::to_string(::getpid()) + "-" + std::to_string(next_serial()))}
		{
			std::filesystem::remove_all(root);
			std::filesystem::create_directories(root / "img");
			std::filesystem::create_directories(root / "pending");
		}

		~temp_media_dir()
		{
			std::error_code ec;
			std::filesystem::remove_all(root, ec);
		}

		temp_media_dir(const temp_media_dir&)            = delete;
		temp_media_dir& operator=(const temp_media_dir&) = delete;

		void write(const std::string& relative, const std::string& bytes = "a file") const
		{
			std::ofstream out{root / relative, std::ios::binary};
			out << bytes;
		}

	private:
		static int next_serial()
		{
			static std::atomic<int> counter{0};
			return counter.fetch_add(1);
		}
	};
} // namespace

TEST_CASE("a gallery section's album name is not an image reference", "[worklist]")
{
	content_db db{":memory:"};
	const auto page_id = add_page(db, "media", "Media", true);
	add_section(db, page_id, 1, "gallery", "2025");

	const media::manifest_document doc;
	const auto                     refs = admin::collect_image_references(db, doc);

	CHECK(refs.empty());
	CHECK_FALSE(has_key(admin::find_missing_images(refs, doc), "2025"));

	// And the older, key-only query agrees: it is the startup log's source,
	// and it used to count album names too.
	CHECK(db.referenced_asset_keys().empty());
}

TEST_CASE("one key used in two places is one missing row with both uses", "[worklist]")
{
	content_db db{":memory:"};

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.hero_asset_key = "shared.key";
	const auto robot_id  = db.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "shared.key";
	const auto sponsor_id  = db.add_sponsor(sponsor);

	media::manifest_document doc;
	doc.assets.push_back(asset("present.key", "img/present.png"));

	const auto refs    = admin::collect_image_references(db, doc);
	const auto missing = admin::find_missing_images(refs, doc);

	REQUIRE(missing.size() == 1);
	CHECK(missing[0].key == "shared.key");
	REQUIRE(missing[0].uses.size() == 2);

	const auto& uses = missing[0].uses;
	const auto  robot_use =
	  std::ranges::find_if(uses, [](const admin::image_reference& r) { return r.kind == admin::reference_kind::robot; });
	const auto sponsor_use = std::ranges::find_if(
	  uses, [](const admin::image_reference& r) { return r.kind == admin::reference_kind::sponsor; });
	REQUIRE(robot_use != uses.end());
	REQUIRE(sponsor_use != uses.end());

	CHECK(robot_use->label == "Robot: Unnamed Robot (2025)");
	CHECK(robot_use->view_path == "/robots/unnamed-robot-2025");
	CHECK(robot_use->owner_id == robot_id);
	CHECK(sponsor_use->label == "Sponsor: Alpha Inc");
	CHECK(sponsor_use->owner_id == sponsor_id);
	// No published page lists sponsors in this database, so the use links to
	// the sponsor's own editor rather than to a page that would not show it.
	CHECK(sponsor_use->view_path == "/admin/sponsors/" + std::to_string(sponsor_id));
}

TEST_CASE("a dangling alumni photo or gallery entry is missing", "[worklist]")
{
	content_db db{":memory:"};

	media::manifest_document doc;
	doc.assets.push_back(asset("present.key", "img/present.png"));

	alumni_entry person;
	person.name      = "Fixture Graduate";
	person.asset_key = "alumni.gone";
	doc.alumni.push_back(person);

	media_item_entry item;
	item.year      = 2024;
	item.album     = "2024";
	item.asset_key = "gallery.gone";
	doc.media_items.push_back(item);

	// And one of each that resolves, which must not be reported.
	alumni_entry resolved_person;
	resolved_person.name      = "Second Graduate";
	resolved_person.asset_key = "present.key";
	doc.alumni.push_back(resolved_person);

	const auto refs    = admin::collect_image_references(db, doc);
	const auto missing = admin::find_missing_images(refs, doc);

	REQUIRE(missing.size() == 2);
	// Sorted by key.
	CHECK(missing[0].key == "alumni.gone");
	CHECK(missing[1].key == "gallery.gone");

	REQUIRE(missing[0].uses.size() == 1);
	CHECK(missing[0].uses[0].kind == admin::reference_kind::alumni);
	CHECK(missing[0].uses[0].label == "Alumni photo");
	CHECK(missing[0].uses[0].view_path == "/admin/media/people");
	CHECK(missing[0].uses[0].owner_id == 0);

	REQUIRE(missing[1].uses.size() == 1);
	CHECK(missing[1].uses[0].kind == admin::reference_kind::gallery_entry);
	CHECK(missing[1].uses[0].label == "Gallery: 2024");
	CHECK(missing[1].uses[0].view_path == "/admin/media");
}

TEST_CASE("a pending file named by an entry is not unlisted; one no entry names is", "[worklist]")
{
	const temp_media_dir media;
	media.write("img/listed.png");
	media.write("img/stray.png", "twelve bytes");
	media.write("pending/unfinished.png");
	media.write("pending/leftover.png");
	media.write("pending/crashed.png.uploading");

	media::manifest_document doc;
	doc.assets.push_back(asset("listed", "img/listed.png"));
	// An unfinished upload: its entry names pending/.
	doc.assets.push_back(asset("unfinished", "pending/unfinished.png"));

	const auto unlisted = media::find_unlisted_files(doc, media.root);

	std::vector<std::string> paths;
	for(const auto& file: unlisted)
	{
		paths.push_back(file.relative_path);
	}
	CHECK(paths == std::vector<std::string>{"img/stray.png", "pending/crashed.png.uploading", "pending/leftover.png"});

	REQUIRE(unlisted.size() == 3);
	CHECK(unlisted[0].size == 12);
	CHECK(unlisted[0].modified == std::filesystem::last_write_time(media.root / "img/stray.png"));
}

TEST_CASE("an unlisted file says whether its bytes are a JPEG or PNG, whatever its name says", "[worklist]")
{
	const temp_media_dir media;
	media.write("img/real.png", std::string{"\x89PNG\r\n\x1a\n", 8} + "rest");
	media.write("pending/real.jpg", std::string{"\xFF\xD8\xFF\xE0", 4} + "rest");
	media.write("img/fake.png", "<html>not a png</html>");
	media.write("img/.DS_Store", std::string{"\0\0\0\1Bud1", 8});
	media.write("img/logo.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\"/>");

	std::vector<std::string> images;
	std::vector<std::string> others;
	for(const auto& file: media::find_unlisted_files(media::manifest_document{}, media.root))
	{
		(file.is_image ? images : others).push_back(file.relative_path);
	}
	CHECK(images == std::vector<std::string>{"img/real.png", "pending/real.jpg"});
	CHECK(others == std::vector<std::string>{"img/.DS_Store", "img/fake.png", "img/logo.svg"});
}

TEST_CASE("unlisted files are sorted by path whatever order the directory lists them in", "[worklist]")
{
	const temp_media_dir media;
	// Written out of order in BOTH directions: tmpfs lists a directory in
	// reverse creation order and ext4 in hash order, so neither creation
	// order nor its reverse may happen to be sorted.
	const std::vector<std::string> names{"mike", "zulu", "alpha", "yankee", "bravo", "oscar", "charlie", "papa"};
	std::vector<std::string>       expected;
	for(const auto& name: names)
	{
		media.write("img/" + name + ".png");
		media.write("pending/" + name + ".png");
		expected.push_back("img/" + name + ".png");
	}
	for(const auto& name: names)
	{
		expected.push_back("pending/" + name + ".png");
	}
	std::ranges::sort(expected);

	std::vector<std::string> paths;
	for(const auto& file: media::find_unlisted_files(media::manifest_document{}, media.root))
	{
		paths.push_back(file.relative_path);
	}
	CHECK(paths == expected);

	// No media directory at all is an empty list, not a throw.
	CHECK(media::find_unlisted_files(media::manifest_document{}, media.root / "does-not-exist").empty());
}

TEST_CASE("an image used only by a gallery entry or an alumni photo is not unused", "[worklist]")
{
	content_db db{":memory:"};

	robot_entry robot;
	robot.year           = 2024;
	robot.name           = "Robbie";
	robot.slug           = "robbie-2024";
	robot.hero_asset_key = "robot.used";
	db.add_robot(robot);

	media::manifest_document doc;
	doc.assets.push_back(asset("zz.nothing", "img/zz.png"));
	doc.assets.push_back(asset("gallery.only", "img/gallery.png"));
	doc.assets.push_back(asset("alumni.only", "img/alumni.png"));
	doc.assets.push_back(asset("robot.used", "img/robot.png"));
	doc.assets.push_back(asset("aa.nothing", "img/aa.png"));

	media_item_entry item;
	item.album     = "2023";
	item.asset_key = "gallery.only";
	doc.media_items.push_back(item);

	alumni_entry person;
	person.asset_key = "alumni.only";
	doc.alumni.push_back(person);

	const auto refs   = admin::collect_image_references(db, doc);
	const auto unused = admin::find_unused_images(refs, doc);

	std::vector<std::string> keys;
	for(const auto& entry: unused)
	{
		keys.push_back(entry.key);
	}
	// Sorted by key, and only the two nothing uses.
	CHECK(keys == std::vector<std::string>{"aa.nothing", "zz.nothing"});
}

TEST_CASE("a section on an unpublished page links to its editor; a published one to its page", "[worklist]")
{
	content_db db{":memory:"};

	const auto frc   = add_page(db, "frc", "FRC", true);
	const auto draft = add_page(db, "draft-page", "Draft Page", false);
	const auto home  = add_page(db, "home", "Home", true);
	add_section(db, frc, 1, "text", "");
	const auto frc_section   = add_section(db, frc, 2, "hero", "frc.hero");
	const auto draft_section = add_section(db, draft, 1, "cards", "draft.cards");
	add_section(db, home, 1, "hero", "home.hero");

	const media::manifest_document doc;
	const auto                     refs = admin::collect_image_references(db, doc);

	REQUIRE(refs.size() == 3);
	// Sorted by key.
	CHECK(refs[0].key == "draft.cards");
	CHECK(refs[0].kind == admin::reference_kind::section);
	CHECK(refs[0].label == "Page: Draft Page, section 1");
	CHECK(refs[0].view_path == "/admin/pages/draft-page");
	CHECK(refs[0].owner_id == draft_section);

	CHECK(refs[1].key == "frc.hero");
	CHECK(refs[1].label == "Page: FRC, section 2");
	CHECK(refs[1].view_path == "/frc");
	CHECK(refs[1].owner_id == frc_section);

	// The home page's public address is /, not /home.
	CHECK(refs[2].key == "home.hero");
	CHECK(refs[2].view_path == "/");
}

TEST_CASE("a sponsor logo links to the published page that lists sponsors", "[worklist]")
{
	content_db db{":memory:"};

	// A draft sponsors page first, which must not be chosen: it would 404.
	const auto draft = add_page(db, "old-sponsors", "Old Sponsors", false);
	add_section(db, draft, 1, "sponsors", "");
	const auto page = add_page(db, "sponsors", "Sponsors", true);
	add_section(db, page, 1, "sponsors", "");

	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "sponsor.alpha";
	db.add_sponsor(sponsor);

	const auto refs = admin::collect_image_references(db, media::manifest_document{});
	REQUIRE(refs.size() == 1);
	CHECK(refs[0].view_path == "/sponsors");
}

// media/img/ moved to another disk and symlinked back is an ordinary deployment.
// The listed path must still read "img/<file>" — the form an entry's path takes
// — or every file there matches no entry and is listed as unlisted, which a
// later task offers for deletion.
TEST_CASE("a symlinked img directory still lists paths under img/", "[worklist]")
{
	const temp_media_dir media;
	const temp_media_dir elsewhere;
	std::filesystem::remove_all(media.root / "img");
	std::filesystem::create_directory_symlink(elsewhere.root / "img", media.root / "img");
	media.write("img/listed.png");
	media.write("img/stray.png");

	media::manifest_document doc;
	doc.assets.push_back(asset("listed", "img/listed.png"));

	std::vector<std::string> paths;
	for(const auto& file: media::find_unlisted_files(doc, media.root))
	{
		paths.push_back(file.relative_path);
	}
	CHECK(paths == std::vector<std::string>{"img/stray.png"});
}
