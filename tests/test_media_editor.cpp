#include <Wt/WCheckBox.h>
#include <Wt/WFileUpload.h>
#include <Wt/WLineEdit.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "admin/media_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "admin_test_fixture.hpp"
#include <vips/vips.h>

#include "media/image_shrink.hpp"
#include "media/media_store.hpp"
#include "media/upload_guard.hpp"
#include "png_fixtures.hpp"
#include "put_copy.hpp"
#include "request_limit_guard.hpp"
#include "webp_fixtures.hpp"

namespace
{
	// The dashboard's unlisted-files list (media::find_unlisted_files), as
	// paths: what a refused upload must not leave behind.
	std::vector<std::string> unlisted_paths(editor_fixture& fixture)
	{
		std::vector<std::string> paths;
		for(const auto& file: media::find_unlisted_files(fixture.manifest.load().document, fixture.media_root))
		{
			paths.push_back(file.relative_path);
		}
		return paths;
	}

	media::manifest_document with_one_asset()
	{
		media::manifest_document document;
		asset_entry              asset;
		asset.key  = "logo.site";
		asset.path = "img/logo.png";
		document.assets.push_back(asset);
		return document;
	}

	// The smallest CRC-correct PNG: a header, one byte of "compressed" image
	// data, and the terminator. Built from the shared png_builder rather than
	// a hand-written byte string, so its chunks carry CRCs strip_png's own
	// verification actually accepts.
	std::string valid_png()
	{
		return decodable_png();
	}

	// The same image, carrying an eXIf chunk with something that looks
	// exactly like what a phone puts there — this is the payload
	// strip_metadata exists to remove, and the accepted-upload test below
	// checks it is gone from the file that lands on disk.
	std::string png_with_exif()
	{
		return decodable_png(0x80, png_chunk("eXIf", "GPSLatitude 41.8781"));
	}
} // namespace

// ── Task 13: upload, and the orphan report ──────────────────────────────

TEST_CASE("an upload refuses a file whose contents are not an image", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-type"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();

	// A .png that is not a PNG. The extension does not decide this.
	const auto refused = admin::accept_upload(ctx, "logo.new", "<?php echo 1; ?>");
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
	// No file written, so a refusal cannot leave an orphan either.
	CHECK(unlisted_paths(fixture).empty());
}

TEST_CASE("an upload asks for no alt text, and lists the image with none", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-alt"};
	auto           ctx = fixture.context();
	// Alt text per use: an image carries none; each place that shows it is
	// described there.
	CHECK(admin::accept_upload(ctx, "logo.new", valid_png()).empty());
	const auto doc   = fixture.manifest.load().document;
	const auto entry = std::ranges::find(doc.assets, "logo.new", &asset_entry::key);
	REQUIRE(entry != doc.assets.end());
}

TEST_CASE("an upload refuses a file over the size cap", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-size"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto        ctx  = fixture.context();
	std::string huge = valid_png();
	huge.resize(media::max_received_bytes + 1, 'x');
	const auto refused = admin::accept_upload(ctx, "logo.new", huge);
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
}

TEST_CASE("an upload still over 8 MB after resizing is refused", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-size-after-resize"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// Noise does not compress: 2400x1800 of it is far over 8 MB as a PNG.
	media::init_vips();
	VipsImage* bands[3] = {};
	for(auto& band: bands)
	{
		REQUIRE(vips_gaussnoise(&band, 2400, 1800, "mean", 128.0, "sigma", 60.0, nullptr) == 0);
	}
	VipsImage* pair = nullptr;
	REQUIRE(vips_bandjoin2(bands[0], bands[1], &pair, nullptr) == 0);
	VipsImage* noise = nullptr;
	REQUIRE(vips_bandjoin2(pair, bands[2], &noise, nullptr) == 0);
	for(auto* band: {bands[0], bands[1], bands[2], pair})
	{
		g_object_unref(band);
	}
	VipsImage* bytes8 = nullptr;
	REQUIRE(vips_cast(noise, &bytes8, VIPS_FORMAT_UCHAR, nullptr) == 0);
	void*       encoded = nullptr;
	std::size_t size    = 0;
	REQUIRE(vips_pngsave_buffer(bytes8, &encoded, &size, nullptr) == 0);
	g_object_unref(noise);
	g_object_unref(bytes8);
	const std::string png(static_cast<const char*>(encoded), size);
	g_free(encoded);
	REQUIRE(png.size() > media::max_upload_bytes);
	REQUIRE(png.size() < media::max_received_bytes);

	auto       ctx     = fixture.context();
	const auto refused = admin::accept_upload(ctx, "logo.new", png);
	CHECK(refused.find("still over 8 MB after resizing") != std::string::npos);
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(unlisted_paths(fixture).empty());
}

TEST_CASE("an accepted upload writes a stripped file and then the manifest entry", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-accept"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx      = fixture.context();
	const auto rejected = admin::accept_upload(ctx, "robot.tim.hero", png_with_exif());
	CHECK(rejected.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
	// The filename is generated from the asset key, never taken from the client.
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	// No words: an image carries none of its own.

	// The file is on disk and no longer carries what the camera put there.
	const auto written = fixture.media_root / reloaded.document.assets[0].path;
	REQUIRE(std::filesystem::exists(written));
	std::ifstream     in{written, std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str().find("GPSLatitude") == std::string::npos);

	// And the scan the writer performs put it in the database, so the image
	// renders without a restart.
	CHECK(fixture.media.find_asset("robot.tim.hero").has_value());
}

TEST_CASE("a file with no manifest entry is reported as an orphan", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-orphan"};
	fixture.write_media_file("img/stray.png");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// Not harmless: img/ is served from disk whether or not anything names
	// the file, so a coach who uploaded something and then hit a refusal
	// needs to know it is still there and still public.
	CHECK(unlisted_paths(fixture) == std::vector<std::string>{"img/stray.png"});
}

// Beyond the brief's own list: pins contract 2 (filename_for cannot see the
// manifest, so accept_upload must check the generated path is not already
// claimed by a DIFFERENT asset key before writing). Without this check the
// second upload here would silently overwrite the first's file on disk, and
// the first manifest entry would then render someone else's photograph.
TEST_CASE("an upload refuses a filename collision with a different asset's key", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-collision"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();

	const auto first = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
	CHECK(first.empty());

	// A different key that slugifies to the identical filename — the exact
	// collision upload_guard.hpp documents filename_for cannot itself detect.
	const auto second = admin::accept_upload(ctx, "robot!tim@hero", png_with_exif());
	CHECK_FALSE(second.empty());
	// Names both keys, so a coach reading the refusal knows which existing
	// entry is in the way and which key they just typed.
	CHECK(second.find("robot.tim.hero") != std::string::npos);
	CHECK(second.find("robot!tim@hero") != std::string::npos);

	// The original entry, and the file it names, are untouched.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
	// No words: an image carries none of its own.
	std::ifstream     in{fixture.media_root / "img/robot-tim-hero.png", std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str().find("GPSLatitude") == std::string::npos);
}

// Step 8's third mutation: reordering the file write and the manifest save
// does not fail either of the two cases above, because every accepted
// upload in them succeeds at both writes.
//
// It also does not fail on ITS OWN if the failure is "the directory could
// not be created" the way this case constructs it: under a save-before-
// write mutant, validate_manifest's own "does the file referenced by this
// entry exist on disk" check would refuse the candidate anyway, since
// nothing has created img/logo-new.png yet either way — so this case alone
// cannot tell correct code from a reordered mutant apart. It is still worth
// keeping: create_directories failing is a real failure mode.
TEST_CASE("a failed file write leaves no manifest entry behind", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-write-fails"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// pending/ is where the file is first written, so a regular FILE at that
	// path makes create_directories and the write fail while everything else
	// is fine.
	{
		std::ofstream blocker{fixture.media_root / "pending"};
		blocker << "not a directory";
	}

	auto       ctx     = fixture.context();
	const auto refused = admin::accept_upload(ctx, "logo.new", valid_png());
	CHECK_FALSE(refused.empty());
	// The file is written BEFORE the manifest entry precisely so this holds: an
	// entry naming a file that does not exist fails validation for the whole
	// document, and one invalid entry disables reconciliation for every
	// category — a broken manifest is a silently disabled takedown.
	CHECK(fixture.manifest.load().document.assets.empty());
}

// The case above cannot distinguish correct ordering from a save-before-
// write mutant, because validate_manifest's own existence check refuses the
// candidate either way when the target path is empty. This closes that gap:
// a STALE file already occupies the exact path filename_for would generate
// — so validate_manifest's existence check has something to find and
// cannot save the day — and the write is made to fail by permissions
// (read-only) rather than a missing directory, so a mutant that ran
// manifest.save() first would find the path already "exists", validate
// cleanly against the stale bytes, and leave a manifest entry behind even
// though accept_upload's own write never actually ran.
TEST_CASE("a failed file write leaves no manifest entry behind, even with a stale file already at the path",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-write-fails-stale"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// The exact path filename_for("logo.new", image_kind::png) generates, in
	// pending/, where an upload is first written.
	std::filesystem::create_directories(fixture.media_root / "pending");
	const auto target = fixture.media_root / "pending" / "logo-new.png";
	{
		std::ofstream stale{target, std::ios::binary};
		stale << "stale content from an unrelated earlier file";
	}
	// Step 1 writes a temporary in pending/ and renames it over the target,
	// so a read-only target alone no longer stops it. A read-only pending/
	// DIRECTORY does: the temporary cannot be created.
	const auto pending_dir = fixture.media_root / "pending";
	std::filesystem::permissions(pending_dir,
	                             std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
	                             std::filesystem::perm_options::replace);

	auto       ctx     = fixture.context();
	const auto refused = admin::accept_upload(ctx, "logo.new", valid_png());
	std::filesystem::permissions(pending_dir, std::filesystem::perms::owner_all,
	                             std::filesystem::perm_options::replace);
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());

	// The stale file itself is untouched: accept_upload never got far enough
	// to overwrite it.
	std::ifstream     in{target, std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str() == "stale content from an unrelated earlier file");
}

// The publish step (pending/ to img/) failing is not a refusal: the entry
// already exists and names the staged file, which is a valid manifest. It is
// an unfinished upload, finished at the next start.
TEST_CASE("an upload whose publish step fails stays listed as unfinished, and the manifest stays valid",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-publish-fails"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	std::filesystem::remove_all(fixture.media_root / "img");
	{
		std::ofstream blocker{fixture.media_root / "img"};
		blocker << "not a directory";
	}

	auto       ctx    = fixture.context();
	const auto result = admin::accept_upload(ctx, "logo.new", valid_png());
	CHECK_FALSE(result.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "pending/logo-new.png");
	media::manifest_document accepted;
	CHECK(media::validate_manifest(reloaded.document, fixture.media_root, accepted).empty());
}

// ── Review findings (round 2) ───────────────────────────────────────────

// Closes two mutants the collision-check test above cannot: changing
// `asset.key != key` to always compare true (refusing every re-upload, not
// only a genuine collision), and deleting the add-or-replace branch
// entirely so a same-key upload always push_back's a duplicate — the exact
// state the code's own comment says validate_manifest accepts and
// media_db::upsert_asset then resolves arbitrarily.
TEST_CASE("re-uploading under the same key replaces the entry rather than duplicating it",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-reupload"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();

	const auto first = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
	CHECK(first.empty());

	// Re-uploading under the SAME key is not a collision — it is the same
	// asset being replaced — so this must be accepted and leave exactly one
	// entry.
	const auto second = admin::accept_upload(ctx, "robot.tim.hero", png_with_exif());
	CHECK(second.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
}

// Every other [upload] case seeds an empty document, so none of them can
// tell a correct load-mutate-save from accept_upload quietly building a
// document out of only what it itself knows about — the screen's own path
// has an equivalent test ("editing an asset does not touch staff or alumni
// entries"); this one is the same contract for accept_upload.
TEST_CASE("an upload sends back the whole manifest document, not just the asset it adds", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-preserves-people"};
	fixture.write_media_file("img/logo.png");

	media::manifest_document seeded;

	asset_entry existing_asset;
	existing_asset.key  = "logo.site";
	existing_asset.path = "img/logo.png";
	seeded.assets.push_back(existing_asset);

	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Lead mentor";
	coach.email     = "coach@example.org";
	coach.ordinal   = 1;
	coach.published = true;
	seeded.staff.push_back(coach);

	alumni_entry grad;
	grad.name      = "A Graduate";
	grad.grad_year = 2020;
	grad.team_role = "Captain";
	grad.published = true;
	seeded.alumni.push_back(grad);

	media_item_entry item;
	item.album          = "2025";
	item.asset_key      = "logo.site";
	item.caption        = "At the regional";
	item.year           = 2025;
	item.ordinal        = 1;
	item.words.alt_text = "A described photo";
	seeded.media_items.push_back(item);

	REQUIRE(fixture.seed_manifest(seeded).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);
	REQUIRE(fixture.media.load_alumni(false).size() == 1);

	auto       ctx      = fixture.context();
	const auto rejected = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
	CHECK(rejected.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	REQUIRE(reloaded.document.alumni.size() == 1);
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.staff[0].name == "A Coach");
	CHECK(reloaded.document.alumni[0].name == "A Graduate");
	CHECK(reloaded.document.media_items[0].asset_key == "logo.site");
	// The pre-existing asset survives alongside the one this upload added.
	CHECK(reloaded.document.assets.size() == 2);

	// And derived back into the database by the same rescan that would have
	// pruned them had the document sent to save() been built from only
	// what accept_upload itself knows about.
	CHECK(fixture.media.load_staff(false).size() == 1);
	CHECK(fixture.media.load_alumni(false).size() == 1);
}

// Finding 1: WFileUpload renders a <form> wrapping the real <input
// type=file> under Ajax, and that <form>'s own id is the widget's id — a
// for="upload-file" pointing at it resolves to a non-labelable element, so
// the input would have no accessible name at all in the one mode uploading
// actually works. This pins the fix: the label WRAPS the control, so the
// association is implicit and holds regardless of what WFileUpload renders
// its <input> inside of.
// ── Project C, task 1: deleting an entry deletes its file ───────────────

TEST_CASE("a file another entry names is kept", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-shared"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto        document = with_one_asset();
	asset_entry twin     = document.assets[0];
	twin.key             = "logo.footer";
	document.assets.push_back(twin);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx = fixture.context();
	CHECK(admin::delete_asset_and_file(ctx, "logo.footer").empty());

	// The remaining entry still names the file, so deleting it would leave
	// an entry pointing at nothing — a manifest error, which disables every
	// takedown.
	CHECK(std::filesystem::exists(fixture.media_root / "img/logo.png"));
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "logo.site");
	// The library says so (test_media_library_view.cpp).
}

TEST_CASE("re-uploading an existing key replaces its image", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-replaces-image"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	const std::string second_image = decodable_png(0x10);

	auto ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", second_image).empty());

	std::ifstream     in{fixture.media_root / "img/robot-tim-hero.png", std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str() == media::shrink_image(second_image).bytes);
	CHECK(buffer.str() != media::shrink_image(valid_png()).bytes);

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending/robot-tim-hero.png"));
}

// An unfinished upload interrupted after step 3 has a copy in img/ too, which
// is served; deleting its entry must not leave that copy reachable.
TEST_CASE("deleting an unfinished upload deletes its published copy too", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-unfinished"};
	std::filesystem::create_directories(fixture.media_root / "pending");
	fixture.write_media_file("pending/logo.png");
	fixture.write_media_file("img/logo.png");
	auto document           = with_one_asset();
	document.assets[0].path = "pending/logo.png";
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx = fixture.context();
	CHECK(admin::delete_asset_and_file(ctx, "logo.site").empty());

	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending/logo.png"));
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img/logo.png"));
}

// ── The dashboard's review actions ───────────────────────────────────────
// delete_unlisted_file, adopt_unlisted_file and remove_unused_image each
// re-read the manifest when they are pressed, so a row someone else resolved
// meanwhile is refused rather than acted on.

namespace
{
	void write_bytes_to(const std::filesystem::path& path, const std::string& bytes)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream out{path, std::ios::binary | std::ios::trunc};
		out << bytes;
	}

	std::string bytes_of(const std::filesystem::path& path)
	{
		std::ifstream     in{path, std::ios::binary};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}

	const asset_entry* find_asset(const media::manifest_document& doc, const std::string& key)
	{
		for(const auto& asset: doc.assets)
		{
			if(asset.key == key)
			{
				return &asset;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("deleting an unlisted file removes it", "[media_editor][review]")
{
	editor_fixture fixture{"review-delete"};
	write_bytes_to(fixture.media_root / "img" / "stray.png", valid_png());
	write_bytes_to(fixture.media_root / "pending" / "half.png.uploading", "partial");
	auto ctx = fixture.context();

	CHECK(admin::delete_unlisted_file(ctx, "img/stray.png").empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "stray.png"));

	CHECK(admin::delete_unlisted_file(ctx, "pending/half.png.uploading").empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending" / "half.png.uploading"));
	CHECK(unlisted_paths(fixture).empty());
}

TEST_CASE("deleting a file that became listed meanwhile is refused and deletes nothing", "[media_editor][review]")
{
	editor_fixture fixture{"review-delete-listed"};
	fixture.write_media_file("img/logo.png");
	write_bytes_to(fixture.media_root / "img" / "other.png", "other");
	auto ctx = fixture.context();

	// Listed by someone else between the dashboard's render and this press.
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	const auto refusal = admin::delete_unlisted_file(ctx, "img/logo.png");
	CHECK_FALSE(refusal.empty());
	CHECK(refusal.find("logo.site") != std::string::npos);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "other.png"));

	SECTION("a symlink to a listed file is the listed file")
	{
		std::filesystem::create_symlink(fixture.media_root / "img" / "logo.png",
		                                fixture.media_root / "img" / "alias.png");
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/alias.png").empty());
		CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	}

	SECTION("a file already gone is refused, saying so")
	{
		const auto gone = admin::delete_unlisted_file(ctx, "img/never-there.png");
		CHECK(gone.find("no longer") != std::string::npos);
		CHECK_FALSE(admin::is_still_unlisted(ctx, "img/never-there.png"));
	}

	SECTION("a path out of img/ and pending/ is refused")
	{
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "manifest.json").empty());
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/../manifest.json").empty());
		CHECK(std::filesystem::exists(fixture.media_root / "manifest.json"));
	}
}

TEST_CASE("adopting strips metadata and lists the file under its key", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt"};
	auto           ctx = fixture.context();

	SECTION("a file in img/ keeps its name")
	{
		write_bytes_to(fixture.media_root / "img" / "Found Photo.png", png_with_exif());
		CHECK(admin::adopt_unlisted_file(ctx, "img/Found Photo.png", " found.photo ").empty());

		const auto  doc   = fixture.manifest.load().document;
		const auto* entry = find_asset(doc, "found.photo");
		REQUIRE(entry != nullptr);
		CHECK(entry->path == "img/Found Photo.png");
		// An adopted image is given no words: each place describes it.
		const auto bytes = bytes_of(fixture.media_root / "img" / "Found Photo.png");
		CHECK(bytes.find("eXIf") == std::string::npos);
		CHECK(bytes.find("GPSLatitude") == std::string::npos);
		CHECK(media::sniff(bytes).has_value());
		CHECK(unlisted_paths(fixture).empty());
		CHECK_FALSE(admin::is_still_unlisted(ctx, "img/Found Photo.png"));
	}

	SECTION("a file in pending/ is finished into img/")
	{
		write_bytes_to(fixture.media_root / "pending" / "left.png", png_with_exif());
		CHECK(admin::adopt_unlisted_file(ctx, "pending/left.png", "left.over").empty());

		const auto  doc   = fixture.manifest.load().document;
		const auto* entry = find_asset(doc, "left.over");
		REQUIRE(entry != nullptr);
		CHECK(entry->path == "img/left.png");
		CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending" / "left.png"));
		CHECK(bytes_of(fixture.media_root / "img" / "left.png").find("GPSLatitude") == std::string::npos);
		CHECK(unlisted_paths(fixture).empty());
	}

	SECTION("a pending/ file whose img/ name is taken is refused and nothing changes")
	{
		write_bytes_to(fixture.media_root / "pending" / "logo.png", valid_png());
		fixture.write_media_file("img/logo.png");
		REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
		CHECK_FALSE(admin::adopt_unlisted_file(ctx, "pending/logo.png", "new.key").empty());
		CHECK(bytes_of(fixture.media_root / "img" / "logo.png") == "a real file");
		CHECK(find_asset(fixture.manifest.load().document, "new.key") == nullptr);
	}

	SECTION("a file that became listed meanwhile is refused")
	{
		fixture.write_media_file("img/logo.png");
		REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
		CHECK_FALSE(admin::adopt_unlisted_file(ctx, "img/logo.png", "second.key").empty());
		CHECK(find_asset(fixture.manifest.load().document, "second.key") == nullptr);
		CHECK(bytes_of(fixture.media_root / "img" / "logo.png") == "a real file");
	}
}

TEST_CASE("adopting under an existing key is refused, naming it", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt-key"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	write_bytes_to(fixture.media_root / "img" / "stray.png", png_with_exif());
	auto ctx = fixture.context();

	const auto refusal = admin::adopt_unlisted_file(ctx, "img/stray.png", "logo.site");
	CHECK(refusal.find("\"logo.site\"") != std::string::npos);

	// Nothing changed: the entry still names its own file, and the stray is
	// still stray, unrewritten.
	const auto* entry = find_asset(fixture.manifest.load().document, "logo.site");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/logo.png");
	CHECK(bytes_of(fixture.media_root / "img" / "stray.png") == png_with_exif());
}

TEST_CASE("adopting a file of no image type, or one over 8 MB, is refused with the rule it broke",
          "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt-rules"};
	auto           ctx = fixture.context();

	write_bytes_to(fixture.media_root / "img" / "drawing.gif", "GIF89a not one of the four");
	const auto gif = admin::adopt_unlisted_file(ctx, "img/drawing.gif", "drawing");
	CHECK(gif == "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — the "
	             "contents do.");
	CHECK(admin::check_adoption(ctx, "img/drawing.gif").refusal == gif);

	std::string big = valid_png();
	big.resize(media::max_upload_bytes + 1, '\0');
	write_bytes_to(fixture.media_root / "img" / "huge.png", big);
	const auto huge = admin::adopt_unlisted_file(ctx, "img/huge.png", "huge");
	CHECK(huge.find("larger than 8 MB") != std::string::npos);
	CHECK(admin::check_adoption(ctx, "img/huge.png").refusal.find("larger than 8 MB") != std::string::npos);

	write_bytes_to(fixture.media_root / "img" / "fine.png", valid_png());
	CHECK(admin::check_adoption(ctx, "img/fine.png").refusal.empty());

	// Nothing was listed, and nothing was deleted.
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(unlisted_paths(fixture).size() == 3);

	// No alt text is asked: a file within the rules is adopted with none.
	CHECK(admin::adopt_unlisted_file(ctx, "img/fine.png", "fine").empty());
}

TEST_CASE("uploading an SVG with an embedded image reports the note", "[media_editor][upload][svg]")
{
	editor_fixture fixture{"upload-svg-note"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();

	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"#x\" width=\"1\" height=\"1\"/>"
	                        "<rect width=\"2\" height=\"2\"/><image/></svg>";
	std::vector<std::string> notes;
	REQUIRE(admin::accept_upload(ctx, "sponsor.acme.logo", svg, admin::existing_key::replace, &notes).empty());
	CHECK(notes == std::vector<std::string>{"an embedded picture"});
	CHECK(admin::notes_sentence(notes) == "Removed from the SVG: an embedded picture.");

	const auto  document = fixture.manifest.load().document;
	const auto* entry    = find_asset(document, "sponsor.acme.logo");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/sponsor-acme-logo.svg");
	const auto stored = bytes_of(fixture.media_root / entry->path);
	CHECK(stored.find("<image") == std::string::npos);
	CHECK(stored.find("<rect") != std::string::npos);

	// A refusal hands back no notes, even when the cleaner had some.
	std::vector<std::string> refused_notes{"left alone"};
	CHECK_FALSE(admin::accept_upload(ctx, "   ", svg, admin::existing_key::replace, &refused_notes).empty());
	CHECK(refused_notes == std::vector<std::string>{"left alone"});
}

TEST_CASE("notes_sentence joins the notes, and says nothing for none", "[media_editor][svg]")
{
	CHECK(admin::notes_sentence({}).empty());
	CHECK(admin::notes_sentence({"an embedded picture", "a font"}) ==
	      "Removed from the SVG: an embedded picture; a font.");
}

TEST_CASE("adopting an unlisted SVG with script is refused with the script sentence",
          "[media_editor][review][svg]")
{
	editor_fixture fixture{"review-adopt-svg-script"};
	auto           ctx = fixture.context();

	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script>"
	                        "<rect width=\"1\" height=\"1\"/></svg>";
	write_bytes_to(fixture.media_root / "img" / "logo.svg", svg);
	// It is an SVG by its bytes, so the popup offers adoption; the cleaner is
	// what refuses it.
	CHECK(admin::check_adoption(ctx, "img/logo.svg").refusal.empty());
	std::vector<std::string> notes;
	CHECK(admin::adopt_unlisted_file(ctx, "img/logo.svg", "logo", &notes) ==
	      "This SVG contains script, which the site does not accept.");
	CHECK(notes.empty());
	// Nothing listed, and the file is as it was.
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(bytes_of(fixture.media_root / "img" / "logo.svg") == svg);
}

TEST_CASE("adopting an unlisted SVG cleans it and hands back the notes, wherever <svg> starts in its first 4 KB",
          "[media_editor][review][svg]")
{
	editor_fixture fixture{"review-adopt-svg"};
	auto           ctx = fixture.context();

	// "<svg" three thousand bytes in, behind an editor's comment: the
	// first-bytes read that decides whether this can be adopted must read
	// media::sniff_prefix_bytes, not a handful.
	const auto svg = "<!--" + std::string(3000, 'x') +
	                 "--><svg xmlns=\"http://www.w3.org/2000/svg\"><metadata>/home/coach/logo.svg</metadata>"
	                 "<a href=\"https://example.org/\"><rect width=\"1\" height=\"1\"/></a></svg>";
	write_bytes_to(fixture.media_root / "img" / "logo.svg", svg);
	CHECK(admin::check_adoption(ctx, "img/logo.svg").refusal.empty());

	std::vector<std::string> notes;
	REQUIRE(admin::adopt_unlisted_file(ctx, "img/logo.svg", "logo", &notes).empty());
	CHECK(notes == std::vector<std::string>{"a link"});
	const auto cleaned = bytes_of(fixture.media_root / "img" / "logo.svg");
	CHECK(cleaned.find("/home/coach") == std::string::npos);
	CHECK(cleaned.find("xxxx") == std::string::npos);
	CHECK(cleaned.find("<rect") != std::string::npos);
	CHECK(find_asset(fixture.manifest.load().document, "logo") != nullptr);
}

TEST_CASE("adopting an unlisted WebP strips its EXIF", "[media_editor][review][webp]")
{
	editor_fixture fixture{"review-adopt-webp"};
	auto           ctx = fixture.context();

	// A real WebP carrying EXIF (an orientation tag), made by libvips: the
	// adoption now decodes and re-encodes the picture.
	media::init_vips();
	VipsImage* picture = nullptr;
	REQUIRE(vips_black(&picture, 64, 48, "bands", 3, nullptr) == 0);
	vips_image_set_int(picture, VIPS_META_ORIENTATION, 1);
	vips_image_set_string(picture, "exif-ifd0-Make", "GPSLatitude 41.8781");
	void*       encoded      = nullptr;
	std::size_t encoded_size = 0;
	REQUIRE(vips_webpsave_buffer(picture, &encoded, &encoded_size, nullptr) == 0);
	g_object_unref(picture);
	const std::string webp(static_cast<const char*>(encoded), encoded_size);
	g_free(encoded);
	REQUIRE(webp.find("EXIF") != std::string::npos);
	write_bytes_to(fixture.media_root / "img" / "field.webp", webp);
	std::vector<std::string> notes{"stale"};
	REQUIRE(admin::adopt_unlisted_file(ctx, "img/field.webp", "field.photo", &notes).empty());
	CHECK(notes.empty());

	const auto stripped = bytes_of(fixture.media_root / "img" / "field.webp");
	CHECK(media::sniff(stripped) == media::image_kind::webp);
	CHECK(stripped.find("EXIF") == std::string::npos);
	CHECK(stripped.find("GPSLatitude") == std::string::npos);
}

TEST_CASE("removing an unused image deletes entry and file", "[media_editor][review]")
{
	editor_fixture fixture{"review-remove"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	REQUIRE(admin::is_still_unused(ctx, "logo.site"));
	CHECK(admin::remove_unused_image(ctx, "logo.site").empty());
	CHECK(find_asset(fixture.manifest.load().document, "logo.site") == nullptr);
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	CHECK_FALSE(admin::is_still_unused(ctx, "logo.site"));

	// Gone already: refused, saying so.
	CHECK(admin::remove_unused_image(ctx, "logo.site").find("no longer") != std::string::npos);
}

// Two coaches acting at the same moment, through the CMS, on different
// entries. Each action loads the manifest fresh and saves straight away, so
// neither is working from a stale screen and neither may be refused: a
// "changed on disk" refusal is for a hand edit, not for another CMS write.
// It used to be possible, because nothing stopped another save from landing
// between an action's load() and its save(); the e2e suite hit it as a flaky
// dashboard removal (admin.spec.ts against a11y-states.spec.ts, each removing
// its own unused image). The other coach here is a thread that keeps saving
// an unrelated edit through the same writer, the way a second session does.
TEST_CASE("deleting an unlisted file waits for a CMS save in progress, and refuses if it listed the file",
          "[media_editor][review]")
{
	editor_fixture fixture{"review-delete-concurrent"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();
	REQUIRE(admin::is_still_unlisted(ctx, "img/logo.png"));

	std::string       refusal;
	std::atomic<bool> finished{false};
	std::thread       remover;
	{
		// Another coach's adopt, from its load to its save.
		const auto held = fixture.manifest.hold_writes();
		remover         = std::thread{[&] {
      refusal = admin::delete_unlisted_file(ctx, "img/logo.png");
      finished.store(true);
    }};
		// Long enough for an unguarded delete to check and remove.
		std::this_thread::sleep_for(std::chrono::milliseconds{200});
		CHECK_FALSE(finished.load());
		CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));

		auto loaded = fixture.manifest.load();
		loaded.document.assets.push_back(asset_entry{.key = "logo.site", .path = "img/logo.png"});
		// CHECK, not REQUIRE: a throw here would leave the thread unjoined.
		CHECK(fixture.manifest.save(loaded.document, loaded.on_disk_text).ok);
	}
	remover.join();

	CHECK(refusal.find("logo.site") != std::string::npos);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
}

TEST_CASE("an upload stages its file only once it holds the manifest's writes", "[media_editor][upload][review]")
{
	// Two uploads under different keys that slugify alike both stage
	// pending/<same file>. Staged before the lock, the second rename replaced
	// the first's bytes, and the first then published the other's photo under
	// its own key (review #15). Staged under it, the second finds the first's
	// entry and is refused before it writes.
	editor_fixture fixture{"upload-stage-locked"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();

	std::string       refusal{"not run"};
	std::atomic<bool> finished{false};
	std::thread       uploader;
	{
		const auto held = fixture.manifest.hold_writes();
		uploader        = std::thread{[&] {
      refusal = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
      finished.store(true);
    }};
		std::this_thread::sleep_for(std::chrono::milliseconds{200});
		CHECK_FALSE(finished.load());
		CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending"));
	}
	uploader.join();
	CHECK(refusal.empty());
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "robot-tim-hero.png"));
}

TEST_CASE("removing an unused image is never refused because another CMS save landed meanwhile",
          "[media_editor][review]")
{
	editor_fixture fixture{"review-remove-concurrent"};
	constexpr int  images   = 60;
	auto           document = with_one_asset();
	for(int i = 0; i < images; ++i)
	{
		const auto file = "img/unused-" + std::to_string(i) + ".png";
		fixture.write_media_file(file);
		document.assets.push_back(asset_entry{.key = "unused." + std::to_string(i), .path = file});
	}
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(document).ok);
	auto ctx = fixture.context();

	std::atomic<bool> stop{false};
	std::atomic<int>  other_saves{0};
	std::atomic<int>  other_refusals{0};
	std::thread       other_coach{[&] {
    bool toggle = false;
    while(!stop.load())
    {
      {
        // As every CMS change does (media_editor_screen::apply and the
        // rest), so this coach is not refused either.
        const auto held   = fixture.manifest.hold_writes();
        auto       loaded = fixture.manifest.load();
        for(auto& asset: loaded.document.assets)
        {
          if(asset.key == "logo.site")
          {
            asset.width = toggle ? 10 : 20;
          }
        }
        toggle = !toggle;
        if(fixture.manifest.save(loaded.document, loaded.on_disk_text).ok)
        {
          ++other_saves;
        }
        else
        {
          ++other_refusals;
        }
      }
      // A breath between changes, as a person's clicks have: a thread
      // that re-takes the lock the instant it lets go can starve the
      // remover's wait for it outright.
      std::this_thread::sleep_for(std::chrono::microseconds{200});
    }
  }};

	std::vector<std::string> refusals;
	for(int i = 0; i < images; ++i)
	{
		if(auto error = admin::remove_unused_image(ctx, "unused." + std::to_string(i)); !error.empty())
		{
			refusals.push_back(std::move(error));
		}
	}
	stop.store(true);
	other_coach.join();

	// The other coach really was writing meanwhile, or this proves nothing.
	CHECK(other_saves.load() > 0);
	CHECK(other_refusals.load() == 0);
	CHECK(refusals.empty());
	if(!refusals.empty())
	{
		UNSCOPED_INFO(refusals.size() << " refused, the first: " << refusals.front());
	}
	const auto after = fixture.manifest.load().document;
	CHECK(after.assets.size() == 1);
}

TEST_CASE("removing an image that became used meanwhile is refused and removes nothing", "[media_editor][review]")
{
	editor_fixture fixture{"review-remove-used"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	// Someone else points a page at it between the render and this press.
	section_entry section;
	section.page_id   = fixture.add_page("uses-logo", true);
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "logo.site";
	fixture.content.add_section(section);

	CHECK_FALSE(admin::is_still_unused(ctx, "logo.site"));
	const auto refusal = admin::remove_unused_image(ctx, "logo.site");
	CHECK(refusal.find("now used") != std::string::npos);
	CHECK(find_asset(fixture.manifest.load().document, "logo.site") != nullptr);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
}

TEST_CASE("a refusal that is not a resolution keeps the row on its list", "[media_editor][review]")
{
	editor_fixture fixture{"review-still"};
	auto           ctx = fixture.context();

	SECTION("a symlink in img/ leading outside it")
	{
		write_bytes_to(fixture.media_root / "outside.png", valid_png());
		std::filesystem::create_symlink(fixture.media_root / "outside.png", fixture.media_root / "img" / "link.png");
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/link.png").empty());
		CHECK(admin::is_still_unlisted(ctx, "img/link.png"));
		CHECK(std::filesystem::exists(fixture.media_root / "outside.png"));
	}

	SECTION("a manifest that does not parse")
	{
		write_bytes_to(fixture.media_root / "img" / "stray.png", valid_png());
		fixture.write_media_file("img/logo.png");
		REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
		write_bytes_to(fixture.media_root / "manifest.json", "{ not json");

		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/stray.png").empty());
		CHECK(admin::is_still_unlisted(ctx, "img/stray.png"));
		CHECK_FALSE(admin::remove_unused_image(ctx, "logo.site").empty());
		CHECK(admin::is_still_unused(ctx, "logo.site"));
	}
}

TEST_CASE("adopting a file with a short name in img/ works", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt-short"};
	write_bytes_to(fixture.media_root / "img" / "ab", valid_png());
	auto ctx = fixture.context();

	CHECK(admin::adopt_unlisted_file(ctx, "img/ab", "short.name").empty());
	const auto* entry = find_asset(fixture.manifest.load().document, "short.name");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/ab");
}

// F5: a crashed adoption's temporary is no image to list: adopted, it would
// publish as img/<file>.adopting.
TEST_CASE("an adoption's leftover temporary can only be deleted", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopting-temporary"};
	write_bytes_to(fixture.media_root / "pending" / "stray.png.adopting", valid_png());
	auto ctx = fixture.context();

	const auto check = admin::check_adoption(ctx, "pending/stray.png.adopting");
	CHECK(check.only_delete);
	CHECK_FALSE(check.gone);
	CHECK(check.refusal.find("temporary file") != std::string::npos);
	CHECK_FALSE(admin::adopt_unlisted_file(ctx, "pending/stray.png.adopting", "stray").empty());
	CHECK(fixture.manifest.load().document.assets.empty());
}

// F6: "can only be deleted" is for a file that is there and breaks the upload
// rules — never for one that is gone or listed now.
TEST_CASE("check_adoption tells a file that breaks the rules from one that is gone", "[media_editor][review]")
{
	editor_fixture fixture{"review-adoption-check"};
	write_bytes_to(fixture.media_root / "img" / "drawing.gif", "GIF89a not one of the four");
	write_bytes_to(fixture.media_root / "img" / "fine.png", valid_png());
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	const auto gif = admin::check_adoption(ctx, "img/drawing.gif");
	CHECK(gif.only_delete);
	CHECK_FALSE(gif.gone);

	const auto missing = admin::check_adoption(ctx, "img/never-there.png");
	CHECK_FALSE(missing.only_delete);
	CHECK(missing.gone);
	CHECK(missing.refusal.find("no longer there") != std::string::npos);

	const auto listed = admin::check_adoption(ctx, "img/logo.png");
	CHECK_FALSE(listed.only_delete);
	CHECK(listed.gone);

	const auto fine = admin::check_adoption(ctx, "img/fine.png");
	CHECK(fine.refusal.empty());
	CHECK_FALSE(fine.only_delete);
	CHECK_FALSE(fine.gone);
}

TEST_CASE("detach_asset removes the entry and its gallery entries in memory and returns its path",
          "[media_editor][person_photo]")
{
	media::manifest_document doc;
	asset_entry              photo;
	photo.key  = "person.photo";
	photo.path = "img/person.jpg";
	doc.assets.push_back(photo);
	asset_entry other = photo;
	other.key         = "other.key";
	other.path        = "img/other.jpg";
	doc.assets.push_back(other);
	media_item_entry item;
	item.asset_key = "person.photo";
	item.album     = "Album";
	doc.media_items.push_back(item);
	item.asset_key = "other.key";
	doc.media_items.push_back(item);

	const auto path = admin::detach_asset(doc, "person.photo");
	REQUIRE(path.has_value());
	CHECK(*path == "img/person.jpg");
	REQUIRE(doc.assets.size() == 1);
	CHECK(doc.assets[0].key == "other.key");
	REQUIRE(doc.media_items.size() == 1);
	CHECK(doc.media_items[0].asset_key == "other.key");

	CHECK_FALSE(admin::detach_asset(doc, "person.photo").has_value());
	CHECK(doc.assets.size() == 1);
}

TEST_CASE("detach_asset drops every place whose image is the detached key", "[media_editor][person_photo]")
{
	media::manifest_document doc;
	doc.assets.push_back(
	  asset_entry{.id = 0, .key = "person.photo", .path = "img/person.jpg", .width = 0, .height = 0});
	doc.places.push_back({.key       = {media::place_kind::section, 3},
	                      .image_key = "person.photo",
	                      .words = {.alt_text = "Coach Smith with the team", .credit = {}, .decorative = false}});
	doc.places.push_back({.key       = {media::place_kind::section, 4},
	                      .image_key = "other.key",
	                      .words     = {.alt_text = "Other", .credit = {}, .decorative = false}});

	REQUIRE(admin::detach_asset(doc, "person.photo").has_value());
	REQUIRE(doc.places.size() == 1);
	CHECK(doc.places[0].image_key == "other.key");
}

TEST_CASE("an upload or an adoption refuses a key that belongs to a photo in the tray", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-tray-key"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	media::tray_photo photo;
	photo.key         = "photo.2026-12-01-1";
	photo.file        = "2026-12-01-1.jpg";
	photo.uploaded_by = 1;
	REQUIRE(fixture.tray.add(photo) != 0);
	auto ctx = fixture.context();

	const std::string sentence = "That key belongs to a photo in the tray. Choose another key.";
	CHECK(admin::accept_upload(ctx, " photo.2026-12-01-1 ", valid_png()) == sentence);
	CHECK(admin::accept_upload(ctx, "photo.2026-12-01-1", valid_png(), admin::existing_key::refuse) == sentence);

	write_bytes_to(fixture.media_root / "img" / "found.png", valid_png());
	CHECK(admin::adopt_unlisted_file(ctx, "img/found.png", "photo.2026-12-01-1") == sentence);

	// Nothing was listed under it, and the file is still unlisted.
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(admin::is_still_unlisted(ctx, "img/found.png"));
	// Any other key is fine.
	CHECK(admin::accept_upload(ctx, "logo.new", valid_png()).empty());
}

TEST_CASE("a file named like an image's smaller copy cannot be adopted", "[media_editor][review][small_copy]")
{
	editor_fixture fixture{"review-adopt-copy-shaped"};
	auto           ctx = fixture.context();
	write_bytes_to(fixture.media_root / "img" / "x.800.jpg", valid_png());

	const std::string sentence =
	  "This file is a smaller copy the site makes itself and cannot be added as an image.";
	CHECK(admin::check_adoption(ctx, "img/x.800.jpg").refusal == sentence);
	CHECK(admin::check_adoption(ctx, "img/x.800.jpg").only_delete);
	CHECK(admin::adopt_unlisted_file(ctx, "img/x.800.jpg", "photo.x") == sentence);
	CHECK(fixture.manifest.load().document.assets.empty());

	// Under pending/ too: adopted, it would be published to img/ by that name.
	write_bytes_to(fixture.media_root / "pending" / "y.800.jpg", valid_png());
	CHECK(admin::check_adoption(ctx, "pending/y.800.jpg").refusal == sentence);
	CHECK(admin::adopt_unlisted_file(ctx, "pending/y.800.jpg", "photo.y") == sentence);
	CHECK(fixture.manifest.load().document.assets.empty());
}

TEST_CASE("deleting an image takes its key out of every draft's and copy's album base", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-base"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	const auto key = with_one_asset().assets[0].key;

	// A copy and a draft that removed the photo from their album: its words
	// wait in the base for an Undo, which is no use of it, so the delete
	// goes ahead.
	admin::draft_payload p;
	p.snapshot_json = "{}";
	p.album_states  = {admin::album_state{
	   .album  = "kickoff",
	   .base   = {admin::album_photo{.key = key, .caption = "", .words = {.alt_text = "Names a student"}}},
	   .photos = {}}};
	REQUIRE(fixture.drafts.save(admin::entity_kind::page, 1, p, std::nullopt, 7, 0) == admin::draft_save::saved);
	REQUIRE(test_support::put_copy(fixture.drafts, 7, admin::entity_kind::page, 1, p));

	auto ctx = fixture.context();
	REQUIRE(admin::delete_asset_and_file(ctx, key).empty());

	CHECK(fixture.drafts.find(admin::entity_kind::page, 1)->payload.album_states.front().base.empty());
	CHECK(fixture.drafts.find_unsaved(7, admin::entity_kind::page, 1)->payload.album_states.front().base.empty());
}
