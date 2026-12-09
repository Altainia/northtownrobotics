#include <catch2/catch_test_macros.hpp>
#include <sys/stat.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"
#include "temp_path.hpp"

namespace
{
	struct writer_fixture
	{
		std::filesystem::path root;
		std::filesystem::path db_path;
		media_db              db;
		media::manifest_writer writer;

		explicit writer_fixture(const std::string& stem):
		  root{test_support::unique_temp_path(stem)},
		  db_path{root / "northtown.db"},
		  db{(std::filesystem::create_directories(root / "img"), db_path.string())},
		  writer{db, root}
		{
		}

		~writer_fixture()
		{
			std::error_code ec;
			std::filesystem::remove_all(root, ec);
		}

		writer_fixture(const writer_fixture&)            = delete;
		writer_fixture& operator=(const writer_fixture&) = delete;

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

		media::manifest_document one_described_asset() const
		{
			media::manifest_document document;
			asset_entry              asset;
			asset.key      = "logo.site";
			asset.path     = "img/logo.png";
			asset.alt_text = "The team logo";
			document.assets.push_back(asset);
			return document;
		}

	};
} // namespace

TEST_CASE("a save writes the manifest and re-scans it into the database", "[manifest_writer]")
{
	writer_fixture fixture{"writer-save"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);
	CHECK(result.errors.empty());

	// Re-scanned immediately, so the derived database and the editor agree
	// before the screen redraws. This is what makes a takedown take effect
	// without a restart.
	CHECK(result.rescan.errors.empty());
	CHECK(result.rescan.assets_upserted == 1);
	CHECK(fixture.db.find_asset("logo.site").has_value());
}

TEST_CASE("a save asked not to rescan writes the file and leaves the database alone", "[manifest_writer][perf]")
{
	writer_fixture fixture{"writer-no-rescan"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());

	// An upload's pending save (media_store.hpp, step 2): the flip that
	// follows rescans, so this one need not.
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text,
	                                        media::save_mode::ordinary, media::rescan_after::skip);
	REQUIRE(result.ok);
	CHECK_FALSE(result.rescan_incomplete);
	CHECK(result.rescan.assets_upserted == 0);
	CHECK(fixture.read_manifest().find("logo.site") != std::string::npos);
	CHECK_FALSE(fixture.db.find_asset("logo.site").has_value());
}

TEST_CASE("a save of an unmigrated manifest keeps every image's alt text and credit", "[manifest_writer][places]")
{
	// A coach's save before the alt-text-per-use migration has run must not
	// erase the words the migration copies onto each place.
	writer_fixture fixture{"writer-unmigrated"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": [{"key": "logo.site", "file": "img/logo.png", "alt": "The team logo",
	  "credit": "A designer", "width": 0, "height": 0}]})");

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());
	REQUIRE_FALSE(loaded.document.has_places_section);

	auto candidate = loaded.document;
	candidate.assets[0].width = 400;
	REQUIRE(fixture.writer.save(candidate, loaded.on_disk_text).ok);

	const auto written = fixture.read_manifest();
	CHECK(written.find("The team logo") != std::string::npos);
	CHECK(written.find("A designer") != std::string::npos);
	CHECK(written.find(R"("places")") == std::string::npos);
	const auto asset = fixture.db.find_asset("logo.site");
	REQUIRE(asset.has_value());
	CHECK(asset->alt_text == "The team logo");
	CHECK(asset->width == 400);
}

TEST_CASE("a save refuses a document that would fail validation and leaves the file untouched", "[manifest_writer]")
{
	writer_fixture fixture{"writer-invalid"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();

	media::manifest_document candidate;
	asset_entry              bare;
	bare.key  = "logo.bare";
	bare.path = "img/absent.png";
	// A file that is not there. The scan refuses it at startup; refusing it
	// here means the file is never where a bad document is discovered.
	candidate.assets.push_back(bare);

	const auto result = fixture.writer.save(candidate, loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors[0].find("logo.bare") != std::string::npos);

	CHECK(fixture.read_manifest() == before);
	CHECK_FALSE(fixture.db.find_asset("logo.bare").has_value());
}

TEST_CASE("a save refuses when the file changed underneath", "[manifest_writer]")
{
	writer_fixture fixture{"writer-conflict"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();

	// Hand-editing the manifest is documented and supported, so this is
	// expected rather than exotic. Never clobber an edit made outside the CMS.
	fixture.write_manifest(R"({"assets": []})");
	const auto interloper = fixture.read_manifest();

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	CHECK(result.changed_on_disk);
	CHECK(fixture.read_manifest() == interloper);
}

TEST_CASE("a save backs up the previous manifest before replacing it", "[manifest_writer]")
{
	writer_fixture fixture{"writer-backup"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);

	// Inside the gitignored store, on the same side of the privacy boundary as
	// the manifest itself.
	REQUIRE(std::filesystem::exists(result.backup));
	CHECK(result.backup.parent_path() == fixture.writer.backups_dir());
	CHECK(fixture.writer.backups_dir().parent_path() == fixture.root);

	std::ifstream     in{result.backup};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str() == before);
}

TEST_CASE("saving into a store with no manifest at all works", "[manifest_writer]")
{
	// A fresh checkout that has never run provision-media.sh. The first save
	// must create the file rather than refuse because there was nothing to
	// compare against.
	writer_fixture fixture{"writer-fresh"};
	fixture.write_image("logo.png");

	const auto loaded = fixture.writer.load();
	CHECK_FALSE(loaded.exists);
	CHECK(loaded.on_disk_text.empty());

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);
	CHECK(std::filesystem::exists(fixture.root / "manifest.json"));
	// Nothing to back up, so no backup — not an empty file pretending to be one.
	CHECK(result.backup.empty());
}

TEST_CASE("the manifest on disk is never a partial document", "[manifest_writer]")
{
	writer_fixture fixture{"writer-atomic"};
	fixture.write_image("logo.png");
	fixture.write_manifest("{}");

	const auto loaded = fixture.writer.load();
	REQUIRE(fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text).ok);

	// The write is temp-file-plus-rename, so no reader can observe a truncated
	// manifest — and a crash mid-write leaves the old one, never a half one.
	// What is checkable here is the invariant the rename guarantees: whatever
	// is at the path parses, always.
	const auto parsed = media::parse_manifest(fixture.read_manifest(), "after save");
	CHECK(parsed.errors.empty());

	// And no temp file was left behind to be picked up as manifest.json.tmp by
	// a backup script or a curious operator.
	int strays = 0;
	for(const auto& entry: std::filesystem::directory_iterator{fixture.root})
	{
		if(entry.path().filename().string().find("manifest.json") == 0 &&
		   entry.path().filename() != "manifest.json")
		{
			++strays;
		}
	}
	CHECK(strays == 0);
}

TEST_CASE("a save refuses when the manifest on disk cannot be parsed, rather than laundering the typo into a takedown",
          "[manifest_writer]")
{
	writer_fixture fixture{"writer-unreadable"};
	fixture.write_image("logo.png");

	// A clean manifest with a staff member and an alumna, scanned in the way
	// startup would.
	media::manifest_document good;
	asset_entry              asset;
	asset.key      = "logo.site";
	asset.path     = "img/logo.png";
	asset.alt_text = "The team logo";
	good.assets.push_back(asset);

	staff_entry staff;
	staff.name = "Jane Mentor";
	staff.role = "Coach";
	good.staff.push_back(staff);

	alumni_entry alum;
	alum.name      = "Sam Alum";
	alum.grad_year = 2020;
	good.alumni.push_back(alum);

	fixture.write_manifest(media::serialise_manifest(good));
	const auto initial_scan = media::scan(fixture.db, fixture.root);
	REQUIRE(initial_scan.errors.empty());
	REQUIRE(fixture.db.load_staff(false).size() == 1);
	REQUIRE(fixture.db.load_alumni(false).size() == 1);

	// Someone hand-edits the file and leaves a trailing comma. parse_manifest
	// drops everything on a syntax error — this is not "a document missing
	// staff", it is no document at all.
	fixture.write_manifest(R"({"assets": [], "staff": [],)");
	const auto broken = fixture.read_manifest();

	const auto loaded = fixture.writer.load();
	REQUIRE_FALSE(loaded.errors.empty());

	// A coach, unaware the file on disk is broken, adds one asset and saves.
	// expected_on_disk_text is exactly what load() just read, so a
	// byte-comparison alone would not catch this — the save must refuse on
	// its own inability to parse `current`, not on a conflict with the coach's
	// copy of it.
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	CHECK(result.unreadable_on_disk);
	// CHECK, not REQUIRE: this must not gate the two database assertions
	// below. They are the ones that actually demonstrate the takedown a
	// regression here would cause, and a REQUIRE that aborted the case
	// before reaching them would hide exactly the failure this test exists
	// to catch.
	CHECK_FALSE(result.errors.empty());

	CHECK(fixture.read_manifest() == broken);
	// The load-bearing assertion: Jane and Sam are still in the database.
	// Before the fix, this save's rescan finds no staff/alumni arrays in the
	// candidate (the coach's edit only touched assets), reconciles cleanly,
	// and prunes both of them — a hand-edit typo silently taking down two
	// real people.
	CHECK(fixture.db.load_staff(false).size() == 1);
	CHECK(fixture.db.load_alumni(false).size() == 1);
}

TEST_CASE("load surfaces the parsed document, not just what validated, so a broken row stays visible to repair",
          "[manifest_writer]")
{
	writer_fixture fixture{"writer-load-parsed"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({
		"assets": [
			{"key": "logo.bad", "file": "img/absent.png", "alt": "", "credit": "", "width": 0, "height": 0},
			{"key": "logo.site", "file": "img/logo.png", "alt": "The team logo", "credit": "", "width": 0, "height": 0}
		]
	})");

	const auto loaded = fixture.writer.load();

	// Both entries — including the one whose file is missing, which
	// validate_manifest refuses — must reach the editor. Showing only what
	// validated would make the broken row invisible on the one screen built
	// to repair it, and the next save would silently drop it rather than the
	// coach fixing it.
	CHECK(loaded.document.assets.size() == 2);
	CHECK_FALSE(loaded.errors.empty());
}

TEST_CASE("load surfaces errors when the file on disk cannot be parsed at all", "[manifest_writer]")
{
	writer_fixture fixture{"writer-load-broken"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": [],)");

	const auto loaded = fixture.writer.load();
	CHECK(loaded.exists);
	REQUIRE_FALSE(loaded.errors.empty());
	CHECK(loaded.document.assets.empty());
}

TEST_CASE("a save refuses when the backup cannot be written, leaving the file and the database untouched",
          "[manifest_writer]")
{
	// This test's only mechanism for making copy_file() fail inside save()
	// is stripping write permission from backups_dir, below. Root (uid 0)
	// does not obey filesystem permissions — CAP_DAC_OVERRIDE bypasses the
	// write check entirely — so under root the copy would succeed anyway,
	// result.ok would come back true, and the refusal branch this test
	// exists to exercise would never run. Fail loudly rather than let a
	// root CI run certify a refusal path it never took.
	if(::geteuid() == 0)
	{
		FAIL("running as root (uid 0): filesystem permissions are not enforced, so this test cannot force "
		     "copy_file() to fail by stripping write permission from backups_dir, and the "
		     "backup-cannot-be-written refusal in manifest_writer::save goes completely unexercised. Run this "
		     "test as a non-root user.");
	}

	writer_fixture fixture{"writer-backup-fail"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();

	// Pre-create backups/ so create_directories is a no-op, then strip write
	// permission so copy_file fails on its own inside save() — distinct from
	// a missing backups directory, which create_directories's own guard
	// already covers, and the specific branch a reviewer found unpinned.
	std::filesystem::create_directories(fixture.writer.backups_dir());
	std::filesystem::permissions(fixture.writer.backups_dir(),
	                              std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
	                              std::filesystem::perm_options::replace);

	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);

	// Restore write permission before any assertion below can abort the test
	// and before the fixture destructor's remove_all() runs over this tree.
	std::filesystem::permissions(fixture.writer.backups_dir(), std::filesystem::perms::owner_all,
	                              std::filesystem::perm_options::replace);

	CHECK_FALSE(result.ok);
	REQUIRE_FALSE(result.errors.empty());
	// A save that cannot be rolled back is exactly the save someone will
	// want to roll back — so it never happened at all.
	CHECK(fixture.read_manifest() == before);
	CHECK_FALSE(fixture.db.find_asset("logo.site").has_value());
}

TEST_CASE("a save preserves the manifest's file mode instead of resetting it on every edit", "[manifest_writer]")
{
	writer_fixture fixture{"writer-mode"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");

	// An operator tightened the mode by hand at some point.
	std::filesystem::permissions(fixture.root / "manifest.json",
	                              std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
	                              std::filesystem::perm_options::replace);

	const auto loaded = fixture.writer.load();
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);

	struct stat after
	{
	};
	REQUIRE(::stat((fixture.root / "manifest.json").c_str(), &after) == 0);
	// rename() replaces the inode outright, so nothing about the previous
	// mode survives unless the writer goes out of its way to carry it over.
	CHECK((after.st_mode & 07777) == (S_IRUSR | S_IWUSR));
}

TEST_CASE("saving into a store with no manifest at all creates one that is not world-readable", "[manifest_writer]")
{
	writer_fixture fixture{"writer-fresh-mode"};
	fixture.write_image("logo.png");

	const auto loaded = fixture.writer.load();
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);

	struct stat after
	{
	};
	REQUIRE(::stat((fixture.root / "manifest.json").c_str(), &after) == 0);
	// No previous file to preserve the mode of: this is the file that would
	// otherwise land at whatever the temp file's open() mode defaulted to.
	CHECK((after.st_mode & 07777) == (S_IRUSR | S_IWUSR));
}

TEST_CASE("a save creates the backups directory at a private mode", "[manifest_writer]")
{
	writer_fixture fixture{"writer-backups-mode"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");

	const auto loaded = fixture.writer.load();
	const auto result = fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text);
	REQUIRE(result.ok);
	REQUIRE_FALSE(result.backup.empty());

	struct stat backups
	{
	};
	REQUIRE(::stat(fixture.writer.backups_dir().c_str(), &backups) == 0);
	// The backups directory holds full copies of every manifest this store
	// has ever had — every staff email, every alumni entry — so it gets the
	// same private mode as the manifest itself, not whatever the umask hands
	// create_directories.
	CHECK((backups.st_mode & 07777) == S_IRWXU);
}

TEST_CASE("purging removes every backup, not only the ones naming a person", "[manifest_writer]")
{
	writer_fixture fixture{"writer-purge"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");

	// Three saves, three backups, only one of which mentions the person being
	// removed.
	auto document = fixture.one_described_asset();
	for(int i = 0; i < 3; ++i)
	{
		const auto loaded = fixture.writer.load();
		staff_entry coach;
		coach.name = i == 1 ? "A Person Asking To Be Removed" : "Someone Else";
		coach.role = "Mentor";
		document.staff = {coach};
		REQUIRE(fixture.writer.save(document, loaded.on_disk_text).ok);
	}

	int before = 0;
	for(const auto& entry: std::filesystem::directory_iterator{fixture.writer.backups_dir()})
	{
		(void)entry;
		++before;
	}
	REQUIRE(before == 3);

	// ALL of them. A selective scrub is one missed field away from an
	// incomplete takedown with nothing to make the failure visible, whereas a
	// whole-directory purge cannot fail partially. The cost — rollback for
	// unrelated recent edits is discarded too — is real, and the confirmation
	// dialog says exactly that before the delete proceeds.
	CHECK(fixture.writer.purge_backups() == 3);

	int after = 0;
	for(const auto& entry: std::filesystem::directory_iterator{fixture.writer.backups_dir()})
	{
		(void)entry;
		++after;
	}
	CHECK(after == 0);

	// The claim the whole-directory design rests on, confirmed directly
	// rather than inferred from the count purge_backups() returned.
	CHECK(fixture.writer.backups_dir_is_empty());

	// The live manifest is untouched: purging discards rollback, it does not
	// undo the takedown that prompted it.
	CHECK(std::filesystem::exists(fixture.writer.manifest_path()));
}

TEST_CASE("purging a store that has never been backed up is not an error", "[manifest_writer]")
{
	writer_fixture fixture{"writer-purge-empty"};
	CHECK(fixture.writer.purge_backups() == 0);
	// No backups/ directory was ever created — still "empty", not "unknown".
	CHECK(fixture.writer.backups_dir_is_empty());
}

TEST_CASE("backups_dir_is_empty reports false when a backup is left behind", "[manifest_writer]")
{
	writer_fixture fixture{"writer-purge-leftover"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": []})");

	const auto loaded = fixture.writer.load();
	REQUIRE(fixture.writer.save(fixture.one_described_asset(), loaded.on_disk_text).ok);

	// One real backup sitting in backups/, untouched by any purge. This is
	// the exact case a partially-failed purge would produce: a leftover
	// file that purge_backups()'s return count alone cannot distinguish
	// from "there was nothing more to remove".
	CHECK_FALSE(fixture.writer.backups_dir_is_empty());
}

namespace
{
	// Overrides manifest_writer's protected test-only seam (see its
	// declaration) to delete a file at the exact point save() calls it:
	// after the manifest is durably on disk, before the rescan that
	// re-validates it. This is what lets the test below reproduce "the
	// write succeeded, but the rescan came back with an asset file
	// missing" DETERMINISTICALLY — the same outcome a concurrent hand-edit
	// or cleanup touching media/img/ in that exact window would produce —
	// without racing a real background thread against this synchronous,
	// single-threaded call.
	struct writer_with_delete_hook: media::manifest_writer
	{
		std::filesystem::path to_delete_before_rescan;

		using media::manifest_writer::manifest_writer;

		void after_write_before_rescan() override
		{
			if(!to_delete_before_rescan.empty())
			{
				std::error_code ec;
				std::filesystem::remove(to_delete_before_rescan, ec);
			}
		}
	};
} // namespace

TEST_CASE("a save reports an incomplete rescan instead of throwing, and does not lose the write",
          "[manifest_writer]")
{
	// CRITICAL 2 from the re-review: an earlier version of this code threw
	// std::logic_error when the rescan disagreed with save()'s own
	// validation, on the theory that the two could never actually diverge.
	// They can — asset validation calls std::filesystem::exists() on
	// media/img/, and nothing holds that directory locked between save()'s
	// checks and its rescan a moment later — and the throw was reachable in
	// production: a background writer repeatedly removing and recreating
	// one referenced image tripped it after eleven ordinary saves. It
	// escaped uncaught to WebSession, which killed the session and served a
	// 500 — and because the throw happened AFTER the write, a takedown
	// using this path would have ended with the person removed from the
	// manifest, still live on the site (the rescan that would have pruned
	// them never completed), every backup intact (purge_backups() never
	// ran), and no message at all.
	const auto root = std::filesystem::temp_directory_path() /
	                  ("writer-rescan-incomplete-" + std::to_string(::getpid()));
	std::error_code ec;
	std::filesystem::remove_all(root, ec);
	std::filesystem::create_directories(root / "img");

	struct cleanup_guard
	{
		std::filesystem::path path;
		~cleanup_guard()
		{
			std::error_code cleanup_ec;
			std::filesystem::remove_all(path, cleanup_ec);
		}
	} cleanup{root};

	media_db                 db{(root / "northtown.db").string()};
	writer_with_delete_hook  writer{db, root};

	const auto image_path = root / "img" / "logo.png";
	{
		std::ofstream out{image_path, std::ios::binary};
		out << "a real file";
	}

	media::manifest_document document;
	asset_entry              asset;
	asset.key      = "logo.site";
	asset.path     = "img/logo.png";
	asset.alt_text = "The team logo";
	document.assets.push_back(asset);

	const auto loaded = writer.load();
	REQUIRE(loaded.on_disk_text.empty());

	// The file exists at every check save() runs before writing — the
	// candidate validates, the round trip validates — so the write itself
	// goes through. It vanishes only in the hook, at the exact point
	// between the write and the rescan.
	writer.to_delete_before_rescan = image_path;

	const auto result = writer.save(document, loaded.on_disk_text);

	// The write is a fact: ok is true, and the manifest on disk really
	// does name this asset. Nothing was lost or silently reverted.
	CHECK(result.ok);
	CHECK(result.rescan.reconciliation_skipped);
	CHECK(result.rescan_incomplete);

	std::ifstream     in{root / "manifest.json"};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str().find("logo.site") != std::string::npos);
}

TEST_CASE("a save that would add places to an unmigrated manifest is refused, the file untouched", "[manifest_writer][places]")
{
	// Writing "places" stops every image writing its own alt and credit, and
	// marks the manifest migrated, so the migration would never run to copy
	// them: every other place's old words would be lost. Only the migration
	// may write the first "places".
	writer_fixture fixture{"writer-unmigrated-place"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": [{"key": "logo.site", "file": "img/logo.png", "alt": "The team logo",
	  "credit": "A designer", "width": 0, "height": 0}]})");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());
	REQUIRE_FALSE(loaded.document.has_places_section);

	auto candidate = loaded.document;
	candidate.places.push_back({.key = {media::place_kind::section, 4}, .image_key = "logo.site",
	                            .words = {.alt_text = "Our logo", .credit = "", .decorative = false}});

	const auto result = fixture.writer.save(candidate, loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	CHECK(result.unmigrated_on_disk);
	CHECK_FALSE(result.drops_places);
	REQUIRE(result.errors.size() == 1);
	CHECK(result.errors[0] ==
	      "The image list has not been updated to per-place descriptions yet. Restart the site to update it, then "
	      "try again.");
	CHECK(fixture.read_manifest() == before);

	// An empty "places" marks it migrated just the same.
	auto marked                = loaded.document;
	marked.has_places_section  = true;
	const auto marked_result   = fixture.writer.save(marked, loaded.on_disk_text);
	CHECK_FALSE(marked_result.ok);
	CHECK(marked_result.unmigrated_on_disk);
	CHECK(fixture.read_manifest() == before);

	// The migration's own save is the one that may.
	const auto migrated = fixture.writer.save(candidate, loaded.on_disk_text, media::save_mode::alt_migration);
	CHECK(migrated.ok);
	CHECK(fixture.read_manifest().find(R"("places")") != std::string::npos);
}

TEST_CASE("a save adding a place to a migrated manifest is an ordinary save", "[manifest_writer][places]")
{
	writer_fixture fixture{"writer-migrated-place"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": [{"key": "logo.site", "file": "img/logo.png", "width": 0, "height": 0}],
	  "places": []})");

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());
	auto candidate = loaded.document;
	candidate.places.push_back({.key = {media::place_kind::section, 4}, .image_key = "logo.site",
	                            .words = {.alt_text = "Our logo", .credit = "", .decorative = false}});
	CHECK(fixture.writer.save(candidate, loaded.on_disk_text).ok);
}

TEST_CASE("a save that would drop places from a migrated manifest is refused, the file untouched", "[manifest_writer][places]")
{
	// A candidate with no "places" section over a migrated file would write
	// no place at all, and mark the manifest unmigrated with no image
	// holding words to migrate: every place's words gone. No caller builds
	// one today (load() of a migrated file keeps the mark); this is the
	// guard for the first that does.
	writer_fixture fixture{"writer-drop-places"};
	fixture.write_image("logo.png");
	fixture.write_manifest(R"({"assets": [{"key": "logo.site", "file": "img/logo.png", "width": 0, "height": 0}],
	  "places": [{"place": "section:4", "image": "logo.site", "alt": "Our logo", "credit": "", "decorative": false}]})");
	const auto before = fixture.read_manifest();

	const auto loaded = fixture.writer.load();
	REQUIRE(loaded.errors.empty());
	REQUIRE(loaded.document.has_places_section);

	auto candidate               = loaded.document;
	candidate.has_places_section = false;
	candidate.places.clear();

	const auto result = fixture.writer.save(candidate, loaded.on_disk_text);
	CHECK_FALSE(result.ok);
	CHECK(result.drops_places);
	CHECK_FALSE(result.unmigrated_on_disk);
	CHECK_FALSE(result.changed_on_disk);
	CHECK_FALSE(result.unreadable_on_disk);
	REQUIRE(result.errors.size() == 1);
	CHECK(result.errors[0] == media::drops_places_sentence);
	CHECK(fixture.read_manifest() == before);

	// Places held in memory without the mark are not written either.
	auto unmarked               = loaded.document;
	unmarked.has_places_section = false;
	const auto unmarked_result  = fixture.writer.save(unmarked, loaded.on_disk_text);
	CHECK_FALSE(unmarked_result.ok);
	CHECK(unmarked_result.drops_places);
	CHECK(fixture.read_manifest() == before);

	// The migration's mode is no way round it.
	CHECK_FALSE(fixture.writer.save(candidate, loaded.on_disk_text, media::save_mode::alt_migration).ok);
	CHECK(fixture.read_manifest() == before);
}

TEST_CASE("a first save with no manifest writes one already migrated", "[manifest_writer][places]")
{
	// No file has no image words to carry, so the first save writes "places"
	// (empty) and the migration never needs to run; a file born without it
	// would refuse every place's words until a restart.
	writer_fixture fixture{"writer-first-save"};
	fixture.write_image("logo.png");
	REQUIRE_FALSE(std::filesystem::exists(fixture.root / "manifest.json"));

	const auto loaded = fixture.writer.load();
	REQUIRE_FALSE(loaded.exists);
	REQUIRE(loaded.document.has_places_section);

	auto       candidate = loaded.document;
	asset_entry asset;
	asset.key  = "logo.site";
	asset.path = "img/logo.png";
	candidate.assets.push_back(asset);

	const auto result = fixture.writer.save(candidate, loaded.on_disk_text);
	REQUIRE(result.ok);
	CHECK(result.backup.empty());
	const auto written = fixture.read_manifest();
	CHECK(written.find(R"("places")") != std::string::npos);
	CHECK(written.find("logo.site") != std::string::npos);

	// And the next save, adding a place, is an ordinary one.
	const auto reloaded = fixture.writer.load();
	REQUIRE(reloaded.document.has_places_section);
	auto with_place = reloaded.document;
	with_place.places.push_back({.key = {media::place_kind::section, 4}, .image_key = "logo.site",
	                             .words = {.alt_text = "Our logo", .credit = "", .decorative = false}});
	CHECK(fixture.writer.save(with_place, reloaded.on_disk_text).ok);
}
