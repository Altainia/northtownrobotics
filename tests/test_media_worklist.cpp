#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <ranges>
#include <string>
#include <vector>

#include "admin/draft_checks.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/media_editor.hpp"
#include "admin/media_worklist.hpp"
#include "admin_test_fixture.hpp"
#include "content/content_db.hpp"
#include "media/manifest_document.hpp"
#include "media/media_store.hpp"
#include "text.hpp"
#include "temp_path.hpp"
#include "put_copy.hpp"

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

	long long add_section(content_db& db, long long page_id, int ordinal, const std::string& type,
	                      const std::string& asset_key)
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
		a.key  = key;
		a.path = path;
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

		temp_media_dir(): root{test_support::unique_temp_path("worklist-test")}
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

	const auto& uses      = missing[0].uses;
	const auto  robot_use = std::ranges::find_if(
    uses, [](const admin::image_reference& r) { return r.kind == admin::reference_kind::robot; });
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
	// No page or robot shows album 2024: it has no editor.
	CHECK(missing[1].uses[0].label == "Album 2024 (not on any page)");
	CHECK(missing[1].uses[0].view_path == "/admin/media");
	CHECK(missing[1].uses[0].edit_path.empty());
}

TEST_CASE("a gallery entry is named by its album and edited where a page or robot shows it", "[worklist]")
{
	content_db db{":memory:"};
	// Two pages show album 2014; the first (in page order) is its editor.
	const auto first = add_page(db, "events", "Events", true);
	add_section(db, first, 1, "gallery", "2014");
	const auto second = add_page(db, "history", "History", false);
	add_section(db, second, 1, "gallery", "2014");

	robot_entry robot;
	robot.slug          = "tim";
	robot.name          = "Tim";
	robot.year          = 2016;
	robot.published     = false;
	const auto robot_id = db.add_robot(robot);

	media::manifest_document doc;
	for(const auto& [album, key]: std::vector<std::pair<std::string, std::string>>{
	      {"2014", "a.photo"}, {"tim", "b.photo"}, {"nowhere", "c.photo"}})
	{
		doc.assets.push_back(asset(key, "img/" + key + ".png"));
		media_item_entry item;
		item.year      = 2014;
		item.album     = album;
		item.asset_key = key;
		doc.media_items.push_back(item);
	}

	const auto refs = admin::collect_image_references(db, doc);
	const auto use  = [&refs](const std::string& key) {
    const auto found = std::ranges::find(refs, key, &admin::image_reference::key);
    REQUIRE(found != refs.end());
    return *found;
	};
	CHECK(use("a.photo").label == "Album 2014");
	CHECK(use("a.photo").edit_path == "/admin/pages/events");
	// Published: its public page.
	CHECK(use("a.photo").view_path == "/events");
	CHECK(use("b.photo").label == "Album tim");
	CHECK(use("b.photo").edit_path == "/admin/robots/" + std::to_string(robot_id));
	// A robot not on the site: its editor.
	CHECK(use("b.photo").view_path == "/admin/robots/" + std::to_string(robot_id));
	CHECK(use("c.photo").label == "Album nowhere (not on any page)");
	CHECK(use("c.photo").edit_path.empty());
	CHECK(use("c.photo").view_path == "/admin/media");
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
	CHECK(paths ==
	      std::vector<std::string>{"img/stray.png", "pending/crashed.png.uploading", "pending/leftover.png"});

	REQUIRE(unlisted.size() == 3);
	CHECK(unlisted[0].size == 12);
	CHECK(unlisted[0].modified == std::filesystem::last_write_time(media.root / "img/stray.png"));
}

TEST_CASE("an unlisted file says whether its bytes are an image sniff knows, whatever its name says", "[worklist]")
{
	const temp_media_dir media;
	media.write("img/real.png", std::string{"\x89PNG\r\n\x1a\n", 8} + "rest");
	media.write("pending/real.jpg", std::string{"\xFF\xD8\xFF\xE0", 4} + "rest");
	media.write("img/fake.png", "<html>not a png</html>");
	media.write("img/.DS_Store", std::string{"\0\0\0\1Bud1", 8});
	media.write("img/logo.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\"/>");
	media.write("img/photo.webp", std::string{"RIFF\x04\0\0\0WEBP", 12});
	// "<svg" three thousand bytes in, behind an editor's comment: only a
	// first-bytes read of media::sniff_prefix_bytes sees it.
	media.write("img/commented.svg",
	            "<!--" + std::string(3000, 'x') + "--><svg xmlns=\"http://www.w3.org/2000/svg\"/>");

	std::vector<std::string> images;
	std::vector<std::string> others;
	for(const auto& file: media::find_unlisted_files(media::manifest_document{}, media.root))
	{
		(file.is_image ? images : others).push_back(file.relative_path);
	}
	CHECK(images == std::vector<std::string>{"img/commented.svg", "img/logo.svg", "img/photo.webp", "img/real.png",
	                                         "pending/real.jpg"});
	CHECK(others == std::vector<std::string>{"img/.DS_Store", "img/fake.png"});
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

TEST_CASE("a staff photo counts as a use labelled Staff photo, published or not", "[worklist]")
{
	content_db db{":memory:"};

	media::manifest_document doc;
	doc.assets.push_back(asset("staff.shown", "img/shown.png"));
	doc.assets.push_back(asset("staff.draft", "img/draft.png"));
	doc.assets.push_back(asset("zz.nothing", "img/zz.png"));

	staff_entry shown;
	shown.name      = "Shown Coach";
	shown.asset_key = "staff.shown";
	shown.published = true;
	doc.staff.push_back(shown);

	// A draft entry's photo is still the one it shows the moment it is
	// published.
	staff_entry draft;
	draft.name      = "Draft Coach";
	draft.asset_key = "staff.draft";
	draft.published = false;
	doc.staff.push_back(draft);

	// And one naming nothing listed, which is missing.
	staff_entry dangling;
	dangling.name      = "Dangling Coach";
	dangling.asset_key = "staff.gone";
	doc.staff.push_back(dangling);

	// No photo at all is no reference.
	staff_entry none;
	none.name = "No Photo Coach";
	doc.staff.push_back(none);

	const auto refs = admin::collect_image_references(db, doc);
	REQUIRE(refs.size() == 3);
	for(const auto& ref: refs)
	{
		CHECK(ref.kind == admin::reference_kind::staff_photo);
		CHECK(ref.label == "Staff photo");
		CHECK(ref.view_path == "/admin/media/people");
		CHECK(ref.owner_id == 0);
	}

	const auto unused = admin::find_unused_images(refs, doc);
	REQUIRE(unused.size() == 1);
	CHECK(unused[0].key == "zz.nothing");

	const auto missing = admin::find_missing_images(refs, doc);
	REQUIRE(missing.size() == 1);
	CHECK(missing[0].key == "staff.gone");
	REQUIRE(missing[0].uses.size() == 1);
	CHECK(missing[0].uses[0].label == "Staff photo");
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

// ── Re-pointing a missing key at an existing image ──────────────────────────

namespace
{
	// The fixture's image list: one image to choose, and whatever tier-2
	// references the test adds to `doc` first.
	void seed_with_chosen(editor_fixture& fixture, media::manifest_document doc = {})
	{
		fixture.write_media_file("img/chosen.png");
		doc.assets.push_back(asset("chosen.key", "img/chosen.png"));
		REQUIRE(fixture.seed_manifest(doc).ok);
	}

	long long add_robot_using(editor_fixture& fixture, const std::string& name, const std::string& key)
	{
		robot_entry robot;
		robot.year           = 2025;
		robot.name           = name;
		robot.slug           = text::slugify(name);
		robot.hero_asset_key = key;
		return fixture.content.add_robot(robot);
	}

	long long add_section_using(editor_fixture& fixture, long long page_id, int ordinal, const std::string& key)
	{
		section_entry section;
		section.page_id   = page_id;
		section.ordinal   = ordinal;
		section.type      = "hero";
		section.asset_key = key;
		return fixture.content.add_section(section);
	}

	// The dashboard's row for `key`, worked out the way the dashboard does.
	admin::missing_image missing_row(editor_fixture& fixture, const std::string& key)
	{
		const auto doc     = fixture.manifest.load().document;
		const auto missing = admin::find_missing_images(admin::collect_image_references(fixture.content, doc), doc);
		const auto row = std::ranges::find_if(missing, [&key](const admin::missing_image& m) { return m.key == key; });
		REQUIRE(row != missing.end());
		return *row;
	}

	std::string section_key(editor_fixture& fixture, long long page_id, long long section_id)
	{
		for(const auto& section: fixture.content.load_sections(page_id))
		{
			if(section.id == section_id)
			{
				return section.asset_key;
			}
		}
		return "(no such section)";
	}
} // namespace

TEST_CASE("re-pointing changes every editable reference and records one revision each", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);

	media::manifest_document doc;
	alumni_entry             person;
	person.name      = "Fixture Graduate";
	person.asset_key = "gone.key";
	doc.alumni.push_back(person);
	seed_with_chosen(fixture, doc);

	const auto page_id    = fixture.add_page("frc", true);
	const auto section_id = add_section_using(fixture, page_id, 1, "gone.key");
	// The same page, a section using something else: untouched.
	const auto other_section = add_section_using(fixture, page_id, 2, "other.key");
	const auto robot_id      = add_robot_using(fixture, "Unnamed Robot", "gone.key");
	const auto bystander     = add_robot_using(fixture, "Other Robot", "other.key");

	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "gone.key";
	const auto sponsor_id  = fixture.content.add_sponsor(sponsor);

	const auto row = missing_row(fixture, "gone.key");
	REQUIRE(row.uses.size() == 4);

	const auto ctx     = fixture.context();
	const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);

	CHECK(outcome.error.empty());
	CHECK(outcome.changed.size() == 4);
	CHECK(outcome.skipped.empty());
	CHECK(outcome.not_editable.empty());

	CHECK(fixture.content.find_robot_by_id(robot_id)->hero_asset_key == "chosen.key");
	CHECK(fixture.content.find_robot_by_id(bystander)->hero_asset_key == "other.key");
	CHECK(fixture.content.find_sponsor_by_id(sponsor_id)->logo_asset_key == "chosen.key");
	CHECK(section_key(fixture, page_id, section_id) == "chosen.key");
	CHECK(section_key(fixture, page_id, other_section) == "other.key");
	const auto after = fixture.manifest.load();
	REQUIRE(after.document.alumni.size() == 1);
	CHECK(after.document.alumni[0].asset_key == "chosen.key");
	CHECK(after.document.alumni[0].name == "Fixture Graduate");

	// One revision each, with what the editor's own Save would have written
	// for the same change — field names, never the keys — and the state
	// before, so a revert puts the old key back.
	const auto robot_history = fixture.revisions.history_for(admin::entity_kind::robot, robot_id);
	REQUIRE(robot_history.size() == 1);
	CHECK(robot_history[0].summary == "Changed hero image");
	CHECK(robot_history[0].actor_id == actor);
	CHECK(admin::robot_from_json(robot_history[0].snapshot_json)->hero_asset_key == "gone.key");

	const auto sponsor_history = fixture.revisions.history_for(admin::entity_kind::sponsor, sponsor_id);
	REQUIRE(sponsor_history.size() == 1);
	CHECK(sponsor_history[0].summary == "Changed logo");
	CHECK(admin::sponsor_from_json(sponsor_history[0].snapshot_json)->logo_asset_key == "gone.key");

	const auto page_history = fixture.revisions.history_for(admin::entity_kind::page, page_id);
	REQUIRE(page_history.size() == 1);
	CHECK(page_history[0].summary == "Changed section content");
	const auto snapshot = admin::page_from_json(page_history[0].snapshot_json);
	REQUIRE(snapshot.has_value());
	REQUIRE(snapshot->sections.size() == 2);
	CHECK(snapshot->sections[0].asset_key == "gone.key");

	CHECK(fixture.revisions.history_for(admin::entity_kind::robot, bystander).empty());

	// And the dashboard has nothing left to say about it.
	const auto fresh = fixture.manifest.load().document;
	CHECK_FALSE(has_key(admin::find_missing_images(admin::collect_image_references(fixture.content, fresh), fresh),
	                    "gone.key"));
}

TEST_CASE("re-pointing a missing key re-points a staff photo", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);

	media::manifest_document doc;
	staff_entry              coach;
	coach.name      = "Fixture Coach";
	coach.role      = "Head Coach";
	coach.asset_key = "gone.key";
	doc.staff.push_back(coach);
	staff_entry bystander;
	bystander.name      = "Other Coach";
	bystander.role      = "Mentor";
	bystander.asset_key = "chosen.key";
	doc.staff.push_back(bystander);
	alumni_entry graduate;
	graduate.name      = "Fixture Graduate";
	graduate.asset_key = "gone.key";
	doc.alumni.push_back(graduate);
	seed_with_chosen(fixture, doc);

	const auto row = missing_row(fixture, "gone.key");
	REQUIRE(row.uses.size() == 2);

	const auto ctx     = fixture.context();
	const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);

	CHECK(outcome.error.empty());
	REQUIRE(outcome.changed.size() == 2);
	CHECK(outcome.skipped.empty());
	CHECK(std::ranges::count_if(outcome.changed, [](const admin::image_reference& r) {
		      return r.kind == admin::reference_kind::staff_photo && r.label == "Staff photo";
	      }) == 1);

	const auto after = fixture.manifest.load();
	REQUIRE(after.document.staff.size() == 2);
	CHECK(after.document.staff[0].name == "Fixture Coach");
	CHECK(after.document.staff[0].asset_key == "chosen.key");
	CHECK(after.document.staff[1].asset_key == "chosen.key");
	REQUIRE(after.document.alumni.size() == 1);
	CHECK(after.document.alumni[0].asset_key == "chosen.key");

	const auto fresh = after.document;
	CHECK_FALSE(has_key(admin::find_missing_images(admin::collect_image_references(fixture.content, fresh), fresh),
	                    "gone.key"));
}

TEST_CASE("a reference changed meanwhile is skipped, not overwritten", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);
	seed_with_chosen(fixture);

	const auto first   = add_robot_using(fixture, "First Robot", "gone.key");
	const auto second  = add_robot_using(fixture, "Second Robot", "gone.key");
	const auto page_id = fixture.add_page("frc", true);
	const auto section = add_section_using(fixture, page_id, 1, "gone.key");

	// The summary is drawn from this...
	const auto row = missing_row(fixture, "gone.key");
	REQUIRE(row.uses.size() == 3);

	// ...and then someone else edits two of them by hand before Confirm.
	auto edited           = *fixture.content.find_robot_by_id(second);
	edited.hero_asset_key = "someone.else";
	REQUIRE(fixture.content.update_robot(edited));
	for(auto entry: fixture.content.load_sections(page_id))
	{
		entry.asset_key = "their.choice";
		REQUIRE(fixture.content.update_section(entry));
	}

	const auto ctx     = fixture.context();
	const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);

	CHECK(outcome.error.empty());
	REQUIRE(outcome.changed.size() == 1);
	CHECK(outcome.changed[0].owner_id == first);
	REQUIRE(outcome.skipped.size() == 2);
	CHECK(
	  std::ranges::any_of(outcome.skipped, [&](const admin::image_reference& r) { return r.owner_id == second; }));
	CHECK(
	  std::ranges::any_of(outcome.skipped, [&](const admin::image_reference& r) { return r.owner_id == section; }));

	CHECK(fixture.content.find_robot_by_id(first)->hero_asset_key == "chosen.key");
	CHECK(fixture.content.find_robot_by_id(second)->hero_asset_key == "someone.else");
	CHECK(section_key(fixture, page_id, section) == "their.choice");
	// Nothing changed on them, so nothing is recorded for them.
	CHECK(fixture.revisions.history_for(admin::entity_kind::robot, second).empty());
	CHECK(fixture.revisions.history_for(admin::entity_kind::page, page_id).empty());
	CHECK(fixture.revisions.history_for(admin::entity_kind::robot, first).size() == 1);
}

TEST_CASE("gallery entries are reported, not changed", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);

	media::manifest_document doc;
	media_item_entry         item;
	item.year      = 2024;
	item.album     = "2024";
	item.asset_key = "gone.key";
	doc.media_items.push_back(item);
	seed_with_chosen(fixture, doc);
	const auto robot_id = add_robot_using(fixture, "Unnamed Robot", "gone.key");

	const auto row     = missing_row(fixture, "gone.key");
	const auto ctx     = fixture.context();
	const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);

	CHECK(outcome.error.empty());
	REQUIRE(outcome.changed.size() == 1);
	CHECK(outcome.changed[0].owner_id == robot_id);
	REQUIRE(outcome.not_editable.size() == 1);
	CHECK(outcome.not_editable[0].kind == admin::reference_kind::gallery_entry);
	CHECK(outcome.skipped.empty());

	const auto after = fixture.manifest.load().document;
	REQUIRE(after.media_items.size() == 1);
	CHECK(after.media_items[0].asset_key == "gone.key");
	// So the key is still missing, used by the gallery entry alone.
	const auto still = admin::find_missing_images(admin::collect_image_references(fixture.content, after), after);
	REQUIRE(has_key(still, "gone.key"));
	CHECK(still[0].uses.size() == 1);
}

TEST_CASE("re-pointing to the missing key itself or to a key not in the image list is refused", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);

	media::manifest_document doc;
	alumni_entry             person;
	person.name      = "Fixture Graduate";
	person.asset_key = "gone.key";
	doc.alumni.push_back(person);
	seed_with_chosen(fixture, doc);
	const auto robot_id = add_robot_using(fixture, "Unnamed Robot", "gone.key");
	const auto row      = missing_row(fixture, "gone.key");
	const auto ctx      = fixture.context();
	const auto before   = fixture.manifest.load().on_disk_text;

	for(const std::string chosen: {"gone.key", "not.listed", ""})
	{
		INFO(chosen);
		const auto outcome = admin::repoint_references(ctx, row, chosen, actor);
		CHECK_FALSE(outcome.error.empty());
		CHECK(outcome.changed.empty());
		CHECK(outcome.skipped.empty());
		CHECK(fixture.content.find_robot_by_id(robot_id)->hero_asset_key == "gone.key");
		CHECK(fixture.revisions.history_for(admin::entity_kind::robot, robot_id).empty());
		CHECK(fixture.manifest.load().on_disk_text == before);
	}

	// The missing key itself, even once an upload has listed it meanwhile:
	// re-pointing a key at itself is not a choice.
	fixture.write_media_file("img/gone.png");
	auto listed = fixture.manifest.load();
	listed.document.assets.push_back(asset("gone.key", "img/gone.png"));
	REQUIRE(fixture.manifest.save(listed.document, listed.on_disk_text).ok);
	const auto outcome = admin::repoint_references(ctx, row, "gone.key", actor);
	CHECK_FALSE(outcome.error.empty());
	CHECK(outcome.changed.empty());
	CHECK(fixture.revisions.history_for(admin::entity_kind::robot, robot_id).empty());
}

// F8: a section that became a gallery section meanwhile holds an album name in
// asset_key, not an image key, so a re-point must skip it even though the
// text still matches.
TEST_CASE("a section changed to a gallery meanwhile is skipped, not re-pointed", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);
	seed_with_chosen(fixture);

	const auto page_id = fixture.add_page("frc", true);
	const auto section = add_section_using(fixture, page_id, 1, "gone.key");
	const auto row     = missing_row(fixture, "gone.key");
	REQUIRE(row.uses.size() == 1);

	for(auto entry: fixture.content.load_sections(page_id))
	{
		entry.type = "gallery";
		REQUIRE(fixture.content.update_section(entry));
	}

	const auto ctx     = fixture.context();
	const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);
	CHECK(outcome.error.empty());
	CHECK(outcome.changed.empty());
	REQUIRE(outcome.skipped.size() == 1);
	CHECK(outcome.skipped[0].owner_id == section);
	CHECK(section_key(fixture, page_id, section) == "gone.key");
	CHECK(fixture.revisions.history_for(admin::entity_kind::page, page_id).empty());
}

// F7: what the catch says depends on what had happened when it threw.
TEST_CASE("a re-point that throws says what was and was not changed", "[worklist]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);
	seed_with_chosen(fixture);
	const auto robot_id = add_robot_using(fixture, "Unnamed Robot", "gone.key");
	const auto row      = missing_row(fixture, "gone.key");
	const auto ctx      = fixture.context();

	// A second connection to the same file, as an operator's sqlite3 shell
	// would be, installing a trigger that makes one write fail.
	Wt::Dbo::backend::Sqlite3 raw{fixture.db_path.string()};

	SECTION("the history entry fails after the change was committed")
	{
		raw.executeSql("create trigger refuse_history before insert on content_revision "
		               "begin select raise(abort, 'refused'); end");
		const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);
		CHECK(fixture.content.find_robot_by_id(robot_id)->hero_asset_key == "chosen.key");
		CHECK(outcome.changed.size() == 1);
		CHECK(outcome.error.find("refused a change") == std::string::npos);
		CHECK(outcome.error.find("history") != std::string::npos);
		CHECK(outcome.error.find("was made") != std::string::npos);
	}

	SECTION("the first write fails, so nothing changed")
	{
		raw.executeSql("create trigger refuse_robot before update on robot "
		               "begin select raise(abort, 'refused'); end");
		const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);
		CHECK(fixture.content.find_robot_by_id(robot_id)->hero_asset_key == "gone.key");
		CHECK(outcome.changed.empty());
		CHECK(outcome.error.find("part of the way through") == std::string::npos);
		CHECK(outcome.error.find("Nothing was changed") != std::string::npos);
	}
}

TEST_CASE("a person's photo is used only by them when exactly one reference names it", "[worklist][person_photo]")
{
	const auto ref = [](admin::reference_kind kind, const std::string& key, const std::string& label) {
		return admin::image_reference{.kind = kind, .key = key, .label = label, .view_path = "/", .owner_id = 0};
	};

	const auto coach = ref(admin::reference_kind::staff_photo, "person.photo", "Staff photo");

	SECTION("one reference, the person's own row")
	{
		CHECK(admin::photo_used_only_by_its_person({coach}, "person.photo"));
	}
	SECTION("two person rows naming it")
	{
		CHECK_FALSE(admin::photo_used_only_by_its_person(
		  {coach, ref(admin::reference_kind::alumni, "person.photo", "Alumni photo")}, "person.photo"));
	}
	SECTION("a person and a robot")
	{
		CHECK_FALSE(admin::photo_used_only_by_its_person(
		  {coach, ref(admin::reference_kind::robot, "person.photo", "Robot: Tim (2025)")}, "person.photo"));
	}
	SECTION("nothing names it")
	{
		CHECK_FALSE(admin::photo_used_only_by_its_person({}, "person.photo"));
		CHECK_FALSE(admin::photo_used_only_by_its_person(
		  {ref(admin::reference_kind::robot, "other.key", "Robot: Tim (2025)")}, "person.photo"));
	}
}

TEST_CASE("a file's last change is in the reader's format and the zone", "[worklist]")
{
	using namespace std::chrono;
	const auto at       = sys_days{year{2026} / 11 / 20} + hours{1} + minutes{30};
	const auto modified = clock_cast<std::filesystem::file_time_type::clock>(
	  time_point_cast<std::filesystem::file_time_type::duration>(at));

	const auto text = admin::format_modified(modified, display::date_format{display::date_order::day_first, true},
	                                         locate_zone("America/Chicago"));
	CHECK(text.find("19 Nov") != std::string::npos);
	CHECK(text.find("19:30") != std::string::npos);
	CHECK(!text.ends_with("UTC"));

	CHECK(admin::format_modified(std::filesystem::file_time_type{}, display::date_format{}, nullptr) ==
	      "date unknown");
}

TEST_CASE("published references take sponsor logos as the sponsors section draws them", "[worklist][drafter]")
{
	editor_fixture fx;
	const auto     page = add_page(fx.content, "sponsors", "Our sponsors", true);
	add_section(fx.content, page, 1, "sponsors", "");

	const auto add = [&fx](const std::string& name, const std::string& tier, const std::string& key) {
		sponsor_entry s;
		s.name           = name;
		s.tier           = tier;
		s.logo_asset_key = key;
		fx.content.add_sponsor(s);
	};
	add("Atlas Tube", "Business", "logo.shown");
	add("NEEDS-INPUT: the sponsor's name", "Business", "logo.marked");
	add("Mystery Co", "Platinum", "logo.unknown-tier");

	std::vector<std::string> keys;
	for(const auto& ref: admin::collect_published_image_references(fx.content, media::manifest_document{}))
	{
		keys.push_back(ref.key);
	}
	CHECK(keys == std::vector<std::string>{"logo.shown"});
}

// ── Drafts (drafts spec §3: "Every image worklist counts drafts") ─────────────

namespace
{
	// A hero section on `page_id` naming `key`, in the draft only.
	void draft_hero(editor_fixture& fx, long long page_id, const std::string& key,
	                std::vector<admin::placement> placements = {})
	{
		save_page_draft(
		  fx, page_id,
		  [&key](admin::page_snapshot& snap) {
			  section_entry s;
			  s.id        = -1;
			  s.page_id   = snap.page.id;
			  s.ordinal   = static_cast<int>(snap.sections.size()) + 1;
			  s.type      = "hero";
			  s.heading   = "Drafted hero";
			  s.asset_key = key;
			  snap.sections.push_back(s);
		  },
		  std::move(placements));
	}

	media::manifest_document listing(editor_fixture& fx, const std::vector<std::string>& keys)
	{
		media::manifest_document doc;
		for(const auto& key: keys)
		{
			fx.write_media_file("img/" + key + ".png");
			doc.assets.push_back(asset(key, "img/" + key + ".png"));
		}
		REQUIRE(fx.seed_manifest(doc).ok);
		return fx.manifest.load().document;
	}

	// A tray photo with its file on disk.
	media::tray_photo tray_photo_on_disk(editor_fixture& fx, const std::string& key, const std::string& file)
	{
		std::filesystem::create_directories(fx.media_root / "tray");
		fx.write_media_file("tray/" + file);
		media::tray_photo photo;
		photo.key           = key;
		photo.file          = file;
		photo.original_name = "upload.jpg";
		photo.uploaded_by   = 1;
		photo.uploaded_at   = Wt::WDateTime::currentDateTime();
		photo.id            = fx.tray.add(photo);
		REQUIRE(photo.id > 0);
		return photo;
	}
} // namespace

TEST_CASE("a key only a draft uses is not Unused", "[worklist][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-draft-unused"};
	const auto                 page = add_page(fx.content, "frc", "FRC", true);
	const auto                 doc  = listing(fx, {"robot.drafted", "robot.idle"});
	draft_hero(fx, page, "robot.drafted");

	auto ctx = fx.context();
	// The live content alone would call it unused...
	CHECK(std::ranges::any_of(admin::find_unused_images(admin::collect_image_references(fx.content, doc), doc),
	                          [](const asset_entry& a) { return a.key == "robot.drafted"; }));
	// ...but the draft will show it once published.
	const auto unused = admin::find_unused_images(admin::collect_image_references(ctx, doc), doc);
	REQUIRE(unused.size() == 1);
	CHECK(unused[0].key == "robot.idle");

	// An album photo a draft adds counts as well.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	save_page_draft(fx, page, {}, {}, {{.album = "2025", .base = {}, .photos = {{.key = "robot.idle"}}}});
	const auto after = admin::find_unused_images(admin::collect_image_references(ctx, doc), doc);
	REQUIRE(after.size() == 1);
	CHECK(after[0].key == "robot.drafted");
}

TEST_CASE("a key a draft names that nothing holds is Missing, labelled as the draft's", "[worklist][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-draft-missing"};
	const auto                 page = add_page(fx.content, "frc", "FRC", true);
	const auto                 doc  = listing(fx, {});
	// A tray photo the draft places is held by the tray: not missing.
	tray_photo_on_disk(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	draft_hero(fx, page, "robot.new",
	           {{.where = "section:new-1", .key = "photo.2026-12-01-1", .alt_text = "A robot", .from_tray = true}});

	auto       ctx     = fx.context();
	const auto missing = admin::find_missing_images(admin::collect_image_references(ctx, doc), doc);
	REQUIRE(missing.size() == 1);
	CHECK(missing[0].key == "robot.new");
	REQUIRE(missing[0].uses.size() == 1);
	const auto& use = missing[0].uses[0];
	CHECK(use.kind == admin::reference_kind::draft);
	CHECK(use.label == "Draft of the FRC page");
	CHECK(use.view_path == "/admin/pages/frc");
	CHECK(use.owner_id == page);
	CHECK(use.draft_of == "FRC");

	// The key chooser offers it, saying where it is used.
	const auto offered = admin::current_missing_images(ctx);
	REQUIRE(offered.size() == 1);
	CHECK(admin::describe_uses(offered[0].uses) == "Draft of the FRC page");

	// Once the tray photo is deleted, the draft's placement names nothing.
	REQUIRE(fx.tray.remove(fx.tray.find_by_key("photo.2026-12-01-1")->id));
	CHECK(has_key(admin::find_missing_images(admin::collect_image_references(ctx, doc), doc), "photo.2026-12-01-1"));
}

TEST_CASE("collect_draft_references names a robot draft \"Draft of the robot …\"", "[worklist][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-draft-kinds"};
	const auto                 doc = listing(fx, {});

	// Each kind's draft names a key nothing holds, under a name the live
	// row does not have yet (the draft's own is the one shown).
	robot_entry robot;
	robot.name           = "Old name";
	robot.slug           = "tim";
	robot.year           = 2025;
	robot.id             = fx.content.add_robot(robot);
	robot.name           = "Tim";
	robot.hero_asset_key = "robot.tim-new";
	sponsor_entry sponsor;
	sponsor.name           = "Acme";
	sponsor.tier           = "Gold";
	sponsor.id             = fx.content.add_sponsor(sponsor);
	sponsor.logo_asset_key = "logo.acme-new";
	event_entry event;
	event.title     = "Kickoff";
	event.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 3}, Wt::WTime{9, 0}};
	event.season    = 2026;
	event.id        = fx.content.add_event(event);

	const auto save = [&](admin::entity_kind kind, long long id, std::string json,
	                      std::vector<admin::placement> placed) {
		admin::draft_payload payload;
		payload.snapshot_json = std::move(json);
		payload.placements    = std::move(placed);
		REQUIRE(fx.drafts.save(kind, id, payload, std::nullopt, 1, 0) == admin::draft_save::saved);
	};
	save(admin::entity_kind::robot, robot.id, admin::to_json(robot), {});
	save(admin::entity_kind::sponsor, sponsor.id, admin::to_json(sponsor), {});
	// An event shows no image, but a placement it carried would still count.
	save(admin::entity_kind::event, event.id, admin::to_json(event),
	     {{.where = "event", .key = "event.stray", .alt_text = "A stray", .from_tray = false}});

	const auto ctx  = fx.context();
	const auto refs = admin::collect_draft_references(ctx);
	const auto find = [&](const std::string& key) -> const admin::image_reference* {
		const auto it = std::ranges::find(refs, key, &admin::image_reference::key);
		return it == refs.end() ? nullptr : &*it;
	};

	const auto* const hero = find("robot.tim-new");
	REQUIRE(hero != nullptr);
	CHECK(hero->kind == admin::reference_kind::draft);
	CHECK(hero->label == "Draft of the robot Tim");
	CHECK(hero->view_path == "/admin/robots/" + std::to_string(robot.id));
	CHECK(hero->owner_id == robot.id);
	CHECK(hero->draft_of == "Tim");

	const auto* const logo = find("logo.acme-new");
	REQUIRE(logo != nullptr);
	CHECK(logo->label == "Draft of the sponsor Acme");
	CHECK(logo->view_path == "/admin/sponsors/" + std::to_string(sponsor.id));

	const auto* const stray = find("event.stray");
	REQUIRE(stray != nullptr);
	CHECK(stray->label == "Draft of the event Kickoff");
	CHECK(stray->view_path == "/admin/events/" + std::to_string(event.id));

	// The Missing worklist says so.
	const auto missing = admin::find_missing_images(admin::collect_image_references(ctx, doc), doc);
	CHECK(has_key(missing, "robot.tim-new"));
	CHECK(has_key(missing, "logo.acme-new"));

	// A draft of a deleted item names nothing.
	REQUIRE(fx.content.delete_robot(robot.id));
	CHECK(admin::collect_draft_references(ctx).size() == 2);
}

TEST_CASE("a tray photo a draft uses is not offered for deletion", "[worklist][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-draft-tray"};
	fx.sign_in_as(auth::role::coach);
	const auto page  = add_page(fx.content, "frc", "FRC", true);
	const auto doc   = listing(fx, {});
	const auto photo = tray_photo_on_disk(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	draft_hero(fx, page, photo.key,
	           {{.where = "section:new-1", .key = photo.key, .alt_text = "A robot", .from_tray = true}});

	auto ctx = fx.context();
	// Not an unlisted file: the tray is not img/ or pending/...
	CHECK(media::find_unlisted_files(doc, fx.media_root).empty());
	// ...and the unlisted delete cannot reach it.
	CHECK_FALSE(admin::delete_unlisted_file(ctx, "tray/" + photo.file).empty());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
}

TEST_CASE("an image a draft uses is not deleted from the image list", "[worklist][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-draft-delete"};
	fx.sign_in_as(auth::role::coach);
	const auto page = add_page(fx.content, "frc", "FRC", true);
	listing(fx, {"robot.drafted"});
	draft_hero(fx, page, "robot.drafted");

	auto       ctx     = fx.context();
	const auto refusal = admin::delete_asset_and_file(ctx, "robot.drafted");
	CHECK(refusal == "That image is used by a draft (Draft of the FRC page), so it was not deleted. Take it out of "
	                 "the draft, or publish or discard the draft, first.");
	CHECK(std::ranges::any_of(fx.manifest.load().document.assets,
	                          [](const asset_entry& a) { return a.key == "robot.drafted"; }));
	CHECK(std::filesystem::exists(fx.media_root / "img" / "robot.drafted.png"));
	// The Unused review's remove says the same: it is in use.
	CHECK(admin::remove_unused_image(ctx, "robot.drafted").find("Draft of the FRC page") != std::string::npos);

	// Without the draft it goes.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	CHECK(admin::delete_asset_and_file(ctx, "robot.drafted").empty());
}

TEST_CASE("an image a robot draft's hero uses is not deleted, and the refusal names the robot's draft",
          "[worklist][drafts]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-draft-delete-robot"};
	fx.sign_in_as(auth::role::coach);
	listing(fx, {"robot.tim-hero"});
	robot_entry robot;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.year           = 2025;
	robot.id             = fx.content.add_robot(robot);
	robot.hero_asset_key = "robot.tim-hero";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(robot);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot.id, payload, std::nullopt, 1, 0) ==
	        admin::draft_save::saved);

	auto ctx = fx.context();
	CHECK(admin::delete_asset_and_file(ctx, "robot.tim-hero") ==
	      "That image is used by a draft (Draft of the robot Tim), so it was not deleted. Take it out of the "
	      "draft, or publish or discard the draft, first.");
	CHECK(std::filesystem::exists(fx.media_root / "img" / "robot.tim-hero.png"));

	REQUIRE(fx.drafts.discard(admin::entity_kind::robot, robot.id));
	CHECK(admin::delete_asset_and_file(ctx, "robot.tim-hero").empty());
}


// ── Working copies (working-copy spec: "It counts as a use of its images") ──

TEST_CASE("the worklists count an image used only in a copy as used, never as Missing",
          "[worklist][drafts][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-unsaved"};
	fx.sign_in_as(auth::role::coach);
	// Coaches: every key their copy names is one they may see, so each counts
	// (a drafter's unseen keys do not: the test after this one).
	const auto ada = fx.users.create_user("ada", "Ada Nguyen", auth::role::coach, auth::actor::system());
	const auto ben = fx.users.create_user("ben", "Ben Ortiz", auth::role::coach, auth::actor::system());
	REQUIRE((ada && ben));
	robot_entry robot;
	robot.name     = "Tim";
	robot.slug     = "tim";
	robot.year     = 2025;
	robot.id       = fx.content.add_robot(robot);
	const auto doc = listing(fx, {"robot.copied", "robot.idle"});

	// Two people's copies, each naming the listed key and one nothing holds,
	// under a name of their own typing.
	robot.name           = "Ada's private rename";
	robot.hero_asset_key = "robot.copied";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(robot);
	payload.placements    = {
    {.where = "robot-hero", .key = "robot.nowhere", .alt_text = "A robot", .from_tray = false}};
	REQUIRE(test_support::put_copy(fx.drafts, ada->user_id, admin::entity_kind::robot, robot.id, payload));
	REQUIRE(test_support::put_copy(fx.drafts, ben->user_id, admin::entity_kind::robot, robot.id, payload));

	auto ctx = fx.context();
	// Not Unused: the copy will show it once saved and published.
	const auto unused = admin::find_unused_images(admin::collect_image_references(ctx, doc), doc);
	REQUIRE(unused.size() == 1);
	CHECK(unused[0].key == "robot.idle");

	// Collected as someone's unsaved changes to the robot by its live name:
	// never its owner, never the name the copy holds, and once however many
	// people hold a copy.
	const auto refs = admin::collect_image_references(ctx, doc);
	const auto nowhere =
	  std::ranges::find_if(refs, [](const admin::image_reference& ref) { return ref.key == "robot.nowhere"; });
	REQUIRE(nowhere != refs.end());
	CHECK(std::ranges::count_if(refs,
	                            [](const admin::image_reference& ref) { return ref.key == "robot.nowhere"; }) == 1);
	CHECK(nowhere->kind == admin::reference_kind::draft);
	CHECK(nowhere->unsaved_copy);
	CHECK(nowhere->label == "Someone's unsaved changes to the robot Tim");
	CHECK(nowhere->view_path == "/admin/robots/" + std::to_string(robot.id));
	CHECK(nowhere->owner_id == robot.id);
	CHECK(nowhere->draft_of == "Tim");
	// But never Missing: only the copy's owner can change what it names,
	// and nobody else is shown it.
	CHECK(admin::find_missing_images(refs, doc).empty());

	// A delete from the image list is refused, naming nobody and giving no
	// advice nobody but the copy's owner could follow.
	CHECK(
	  admin::delete_asset_and_file(ctx, "robot.copied") ==
	  "That image was not deleted. Someone's unsaved changes use it; it can be removed once they save or discard "
	  "them.");
	CHECK(std::filesystem::exists(fx.media_root / "img" / "robot.copied.png"));
	// The Unused review's remove, for a copy taken since, says the same.
	CHECK(
	  admin::remove_unused_image(ctx, "robot.copied") ==
	  "That image was not deleted. Someone's unsaved changes use it; it can be removed once they save or discard "
	  "them.");
	CHECK(admin::copies_use(admin::collect_draft_references(ctx), "robot.copied"));
	CHECK(admin::drafts_using(admin::collect_draft_references(ctx), "robot.copied").empty());

	// A draft of the same item is still its own use, beside the copies'.
	admin::draft_payload drafted;
	drafted.snapshot_json = admin::to_json(robot);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot.id, drafted, std::nullopt, 1, 0) ==
	        admin::draft_save::saved);
	CHECK(admin::drafts_using(admin::collect_draft_references(ctx), "robot.copied") ==
	      std::vector<std::string>{"Draft of the robot Ada's private rename"});
	// Both: the draft named as before, and the copy's sentence after.
	CHECK(admin::delete_asset_and_file(ctx, "robot.copied") ==
	      "That image is used by a draft (Draft of the robot Ada's private rename), so it was not deleted. Take it "
	      "out of the draft, or publish or discard the draft, first. Someone's unsaved changes use it; it can be "
	      "removed once they save or discard them.");
	REQUIRE(fx.drafts.discard(admin::entity_kind::robot, robot.id));

	// Every copy gone, it is free.
	fx.drafts.discard_unsaved(ada->user_id, admin::entity_kind::robot, robot.id);
	CHECK_FALSE(admin::delete_asset_and_file(ctx, "robot.copied").empty());
	fx.drafts.discard_unsaved(ben->user_id, admin::entity_kind::robot, robot.id);
	CHECK(admin::delete_asset_and_file(ctx, "robot.copied").empty());
}

TEST_CASE("a drafter's copy naming an image they may not see is no use of it and never blocks its delete",
          "[worklist][drafts][unsaved][working]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-unsaved-drafter"};
	fx.sign_in_as(auth::role::coach);
	const auto coach = fx.users.create_user("cora", "Cora Diaz", auth::role::coach, auth::actor::system());
	const auto dana  = fx.users.create_user("dana", "Dana Lee", auth::role::student, auth::actor::system());
	REQUIRE((coach && dana));
	REQUIRE(fx.users.set_content_drafter(auth::actor::user(coach->user_id), dana->user_id, true));

	// Published, so "robot.shown" is a key a drafter may see.
	robot_entry robot;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.year           = 2025;
	robot.hero_asset_key = "robot.shown";
	robot.id             = fx.content.add_robot(robot);
	const auto doc       = listing(fx, {"robot.shown", "robot.secret", "robot.idle"});

	// Dana typed a key she was never shown, and adds a photo she may see.
	robot.hero_asset_key = "robot.secret";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(robot);
	payload.placements    = {{.where = "robot-hero", .key = "robot.secret", .alt_text = "Guess"}};
	payload.album_states  = {{.album = "tim", .base = {}, .photos = {{.key = "robot.shown"}}}};
	REQUIRE(fx.drafts.store_working(dana->user_id, admin::entity_kind::robot, robot.id, payload, {}, 0).outcome ==
	        admin::store_outcome::stored);

	auto       ctx  = fx.context();
	const auto refs = admin::collect_draft_references(ctx);
	CHECK_FALSE(admin::copies_use(refs, "robot.secret"));
	CHECK(admin::copies_use(refs, "robot.shown"));
	// Still Unused, and its delete is not held by her typing.
	const auto unused = admin::find_unused_images(admin::collect_image_references(ctx, doc), doc);
	CHECK(std::ranges::any_of(unused, [](const auto& u) { return u.key == "robot.secret"; }));
	CHECK(admin::delete_asset_and_file(ctx, "robot.secret").empty());
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "img" / "robot.secret.png"));

	// A coach's copy naming the same kind of key does hold it.
	REQUIRE(fx.drafts.store_working(coach->user_id, admin::entity_kind::robot, robot.id, payload, {}, 0).outcome ==
	        admin::store_outcome::stored);
	CHECK(admin::copies_use(admin::collect_draft_references(ctx), "robot.idle") == false);
	payload.placements[0].key = "robot.idle";
	REQUIRE(fx.drafts.store_working(coach->user_id, admin::entity_kind::robot, robot.id, payload, {}, 1).outcome ==
	        admin::store_outcome::stored);
	CHECK(admin::copies_use(admin::collect_draft_references(ctx), "robot.idle"));
	CHECK_FALSE(admin::delete_asset_and_file(ctx, "robot.idle").empty());
}

TEST_CASE("a removed account's copies go with it and stop pinning a tray photo", "[worklist][drafts][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"worklist-unsaved-account"};
	// northtown_app installs the same hook on every session's user_db.
	fx.users.add_removal_hook(&admin::draft_db::purge_unsaved_of);
	const auto ada = fx.users.create_user("ada", "Ada Nguyen", auth::role::student, auth::actor::system());
	const auto ben = fx.users.create_user("ben", "Ben Ortiz", auth::role::student, auth::actor::system());
	REQUIRE((ada && ben));
	const auto           page  = add_page(fx.content, "frc", "FRC", true);
	const auto           photo = tray_photo_on_disk(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	admin::draft_payload payload;
	payload.placements = {{.where = "section:new-1", .key = photo.key, .alt_text = "A robot", .from_tray = true}};
	REQUIRE(test_support::put_copy(fx.drafts, ada->user_id, admin::entity_kind::page, page, payload));
	REQUIRE(test_support::put_copy(fx.drafts, ben->user_id, admin::entity_kind::page, page, admin::draft_payload{}));
	CHECK(fx.drafts.keys_in_use().contains(photo.key));

	fx.remove_account(ada->user_id);

	CHECK_FALSE(fx.drafts.find_unsaved(ada->user_id, admin::entity_kind::page, page).has_value());
	CHECK(fx.drafts.find_unsaved(ben->user_id, admin::entity_kind::page, page).has_value());
	CHECK_FALSE(fx.drafts.keys_in_use().contains(photo.key));
	CHECK_FALSE(fx.drafts.tray_keys_in_use().contains(photo.key));
}

// ── Missing descriptions (alt text per use) ────────────────────────────────

TEST_CASE("find_undescribed_places lists every place whose image resolves and has no words",
          "[worklist][descriptions]")
{
	content_db db{":memory:"};
	const auto page_id = add_page(db, "frc", "FRC", true);
	// No place at all: undescribed.
	const auto bare = add_section(db, page_id, 1, "hero", "img.shared");
	// Decorative: described.
	const auto decorative = add_section(db, page_id, 2, "hero", "img.shared");
	// Words written for another image: undescribed for this one.
	const auto stale = add_section(db, page_id, 3, "hero", "img.shared");
	// Described.
	const auto good = add_section(db, page_id, 4, "hero", "img.shared");
	// Its image is not in the list: Missing, never undescribed.
	add_section(db, page_id, 5, "hero", "img.gone");

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Rex";
	robot.slug           = "rex-2025";
	robot.hero_asset_key = "img.shared";
	const auto robot_id  = db.add_robot(robot);

	media::manifest_document doc;
	doc.assets.push_back(asset("img.shared", "img/shared.png"));
	const auto place = [](long long id, const std::string& image, media::place_words words) {
		return media::place_entry{
		  .key = {.kind = media::place_kind::section, .id = id}, .image_key = image, .words = words};
	};
	doc.places.push_back(place(decorative, "img.shared", {.alt_text = {}, .credit = {}, .decorative = true}));
	doc.places.push_back(place(stale, "img.other", {.alt_text = "Old words", .credit = {}, .decorative = false}));
	doc.places.push_back(place(good, "img.shared", {.alt_text = "The pit", .credit = {}, .decorative = false}));

	// An album photo with blank words, and one described.
	media_item_entry blank_item;
	blank_item.year      = 2024;
	blank_item.album     = "2024";
	blank_item.asset_key = "img.shared";
	blank_item.words     = {.alt_text = "   ", .credit = "Ava", .decorative = false};
	doc.media_items.push_back(blank_item);
	media_item_entry good_item = blank_item;
	good_item.words            = {.alt_text = "The stands", .credit = {}, .decorative = false};
	doc.media_items.push_back(good_item);

	// A coach's photo with no words, an alumnus's Decorative one, and a
	// coach whose photo is missing.
	staff_entry coach;
	coach.name      = "Bare Coach";
	coach.asset_key = "img.shared";
	doc.staff.push_back(coach);
	staff_entry missing_coach;
	missing_coach.name      = "Missing Coach";
	missing_coach.asset_key = "img.gone";
	doc.staff.push_back(missing_coach);
	alumni_entry alumnus;
	alumnus.name      = "Decorative Graduate";
	alumnus.asset_key = "img.shared";
	alumnus.words     = {.alt_text = {}, .credit = {}, .decorative = true};
	doc.alumni.push_back(alumnus);

	const auto refs        = admin::collect_image_references(db, doc);
	const auto undescribed = admin::find_undescribed_places(refs, doc);

	std::vector<std::pair<admin::reference_kind, std::string>> found;
	for(const auto& ref: undescribed)
	{
		found.emplace_back(ref.kind, ref.edit_path);
	}
	const auto has = [&found](admin::reference_kind kind, const std::string& path) {
		return std::ranges::find(found, std::pair{kind, path}) != found.end();
	};

	// The bare section, the stale one, the robot (no place), the blank album
	// photo and the bare coach: five, each linking its editor.
	CHECK(undescribed.size() == 5);
	CHECK(std::ranges::count(found, std::pair{admin::reference_kind::section, std::string{"/admin/pages/frc"}}) ==
	      2);
	CHECK(has(admin::reference_kind::robot, "/admin/robots/" + std::to_string(robot_id)));
	// The album no page or robot shows: no editor to link.
	CHECK(has(admin::reference_kind::gallery_entry, ""));
	CHECK(has(admin::reference_kind::staff_photo, "/admin/media/people"));
	CHECK_FALSE(std::ranges::any_of(undescribed, [](const admin::image_reference& r) {
		return r.kind == admin::reference_kind::alumni || r.key == "img.gone";
	}));
	std::vector<long long> ids;
	for(const auto& ref: undescribed)
	{
		if(ref.kind == admin::reference_kind::section)
		{
			ids.push_back(ref.owner_id);
		}
	}
	CHECK(std::ranges::find(ids, bare) != ids.end());
	CHECK(std::ranges::find(ids, stale) != ids.end());
	for(const auto& ref: undescribed)
	{
		CHECK(admin::words_summary(ref.words.value_or(media::place_words{})) == "No description");
	}
}

TEST_CASE("a draft's references are never undescribed: its words are its placements", "[worklist][descriptions]")
{
	media::manifest_document doc;
	doc.assets.push_back(asset("img.shared", "img/shared.png"));
	const std::vector<admin::image_reference> refs{
	  {.kind      = admin::reference_kind::draft,
	   .key       = "img.shared",
	   .label     = "Draft of the FRC page",
	   .view_path = "/admin/pages/frc",
	   .owner_id  = 1},
	};
	CHECK(admin::find_undescribed_places(refs, doc).empty());
}

TEST_CASE("a re-point moves each item it changes on, and only those", "[worklist][item_revision]")
{
	editor_fixture fixture;
	const auto     actor = fixture.sign_in_as(auth::role::coach);
	seed_with_chosen(fixture);

	const auto page_id = fixture.add_page("frc", true);
	add_section_using(fixture, page_id, 1, "gone.key");
	const auto    robot_id  = add_robot_using(fixture, "Unnamed Robot", "gone.key");
	const auto    bystander = add_robot_using(fixture, "Other Robot", "other.key");
	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "gone.key";
	const auto sponsor_id  = fixture.content.add_sponsor(sponsor);

	// A working copy of the robot, begun before the re-point.
	admin::draft_payload base;
	base.snapshot_json = admin::to_json(*fixture.content.find_robot_by_id(robot_id));
	auto typed_robot   = *fixture.content.find_robot_by_id(robot_id);
	typed_robot.name   = "Typed name";
	admin::draft_payload typed;
	typed.snapshot_json = admin::to_json(typed_robot);
	REQUIRE(fixture.drafts.store_working(actor, admin::entity_kind::robot, robot_id, typed, base, 0).outcome ==
	        admin::store_outcome::stored);
	const auto copy = *fixture.drafts.find_unsaved(actor, admin::entity_kind::robot, robot_id);
	CHECK_FALSE(admin::stale_copy_refusal(fixture.drafts, copy, "robot").has_value());

	const auto revision = [&](admin::entity_kind kind, long long id) {
		return fixture.drafts.item_revision(kind, id);
	};
	const auto page_was      = revision(admin::entity_kind::page, page_id);
	const auto robot_was     = revision(admin::entity_kind::robot, robot_id);
	const auto sponsor_was   = revision(admin::entity_kind::sponsor, sponsor_id);
	const auto bystander_was = revision(admin::entity_kind::robot, bystander);

	const auto row     = missing_row(fixture, "gone.key");
	const auto ctx     = fixture.context();
	const auto outcome = admin::repoint_references(ctx, row, "chosen.key", actor);
	REQUIRE(outcome.error.empty());
	REQUIRE(outcome.changed.size() == 3);

	CHECK(revision(admin::entity_kind::page, page_id) == page_was + 1);
	CHECK(revision(admin::entity_kind::robot, robot_id) == robot_was + 1);
	CHECK(revision(admin::entity_kind::sponsor, sponsor_id) == sponsor_was + 1);
	CHECK(revision(admin::entity_kind::robot, bystander) == bystander_was);
	CHECK(admin::stale_copy_refusal(fixture.drafts, copy, "robot") ==
	      std::optional<std::string>{"This robot changed since you started editing. Discard your changes to start "
	                                 "again from the current version."});
}

// ── Used in names the spot (people cards spec) ──────────────────────────

TEST_CASE("each kind of place has its anchor", "[worklist][anchors]")
{
	content_db db{":memory:"};
	const auto page    = add_page(db, "frc", "FRC", true);
	const auto section = add_section(db, page, 1, "text", "section.photo");

	robot_entry robot;
	robot.slug           = "tim";
	robot.name           = "Tim";
	robot.year           = 2016;
	robot.hero_asset_key = "robot.photo";
	db.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name           = "Acme";
	sponsor.tier           = "gold";
	sponsor.logo_asset_key = "sponsor.photo";
	db.add_sponsor(sponsor);

	media::manifest_document doc;
	for(int i = 0; i < 3; ++i)
	{
		staff_entry coach;
		coach.name      = "Coach " + std::to_string(i);
		coach.role      = "Coach";
		coach.asset_key = i == 2 ? "staff.photo" : "";
		doc.staff.push_back(coach);
	}
	alumni_entry first;
	first.name = "Grad A";
	doc.alumni.push_back(first);
	alumni_entry second;
	second.name      = "Grad B";
	second.asset_key = "alumni.photo";
	doc.alumni.push_back(second);

	const auto refs = admin::collect_image_references(db, doc);
	const auto use  = [&refs](const std::string& key) {
    const auto found = std::ranges::find(refs, key, &admin::image_reference::key);
    REQUIRE(found != refs.end());
    return *found;
	};

	CHECK(admin::use_anchor(use("section.photo")) == "section-" + std::to_string(section));
	CHECK(admin::use_anchor(use("robot.photo")) == "robot-hero-image");
	CHECK(admin::use_anchor(use("sponsor.photo")) == "sponsor-logo-image");
	CHECK(use("staff.photo").person_index == std::optional<std::size_t>{2});
	CHECK(admin::use_anchor(use("staff.photo")) == "staff-card-2");
	CHECK(use("alumni.photo").person_index == std::optional<std::size_t>{1});
	CHECK(admin::use_anchor(use("alumni.photo")) == "alumni-card-1");
	// A section's anchor is spelled once, for the editor and the link alike.
	CHECK(admin::section_anchor(12) == "section-12");
	CHECK(admin::section_anchor(-1) == "section-new-1");
	CHECK(admin::person_card_anchor(true, 0) == "staff-card-0");
	CHECK(admin::person_card_anchor(false, 7) == "alumni-card-7");

	admin::image_reference draft{.kind = admin::reference_kind::draft, .key = "x", .label = "Draft of the FRC page"};
	CHECK(admin::use_anchor(draft).empty());
}

TEST_CASE("an album shown by two pages and a robot has three homes, in page order then robots",
          "[worklist][anchors]")
{
	content_db db{":memory:"};
	const auto events = add_page(db, "events", "Events", true);
	add_section(db, events, 1, "text", "");
	const auto events_gallery  = add_section(db, events, 2, "gallery", "tim");
	const auto history         = add_page(db, "history", "", false);
	const auto history_gallery = add_section(db, history, 3, "gallery", "tim");

	robot_entry robot;
	robot.slug          = "tim";
	robot.name          = "Tim";
	robot.year          = 2016;
	const auto robot_id = db.add_robot(robot);

	media::manifest_document doc;
	doc.assets.push_back(asset("a.photo", "img/a.png"));
	doc.assets.push_back(asset("b.photo", "img/b.png"));
	for(const auto* key: {"a.photo", "b.photo"})
	{
		media_item_entry item;
		item.year      = 2016;
		item.album     = "tim";
		item.asset_key = key;
		doc.media_items.push_back(item);
	}

	const auto refs = admin::collect_image_references(db, doc);
	// Still one reference per album photo.
	CHECK(std::ranges::count(refs, admin::reference_kind::gallery_entry, &admin::image_reference::kind) == 2);
	const auto found = std::ranges::find(refs, std::string{"a.photo"}, &admin::image_reference::key);
	REQUIRE(found != refs.end());
	const auto& ref = *found;
	CHECK(ref.label == "Album tim");
	CHECK(ref.edit_path == "/admin/pages/events");
	CHECK(admin::use_anchor(ref).empty());
	REQUIRE(ref.homes.size() == 3);
	CHECK(ref.homes[0].label == "Page: Events, section 2");
	CHECK(ref.homes[0].edit_path == "/admin/pages/events");
	CHECK(ref.homes[0].view_path == "/events");
	CHECK(ref.homes[0].anchor == "section-" + std::to_string(events_gallery));
	CHECK(ref.homes[1].label == "Page: history, section 3");
	CHECK(ref.homes[1].edit_path == "/admin/pages/history");
	CHECK(ref.homes[1].anchor == "section-" + std::to_string(history_gallery));
	CHECK(ref.homes[2].label == "Robot: Tim (2016)");
	CHECK(ref.homes[2].edit_path == "/admin/robots/" + std::to_string(robot_id));
	CHECK(ref.homes[2].anchor == "robot-gallery-album");

	// An album nobody shows has no homes.
	media::manifest_document lonely;
	media_item_entry         item;
	item.album     = "nowhere";
	item.asset_key = "c.photo";
	lonely.media_items.push_back(item);
	const auto lonely_refs = admin::collect_image_references(db, lonely);
	REQUIRE(lonely_refs.size() == 1);
	CHECK(lonely_refs[0].homes.empty());
}
