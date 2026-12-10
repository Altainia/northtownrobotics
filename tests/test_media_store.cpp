#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>

#include "admin/media_editor.hpp"
#include "admin_test_fixture.hpp"
#include "media/manifest_document.hpp"
#include <vips/vips.h>

#include "media/image_shrink.hpp"
#include "media/media_store.hpp"
#include "png_fixtures.hpp"
#include "vips_fixtures.hpp"
#include "media/image_source.hpp"
#include "widgets/asset_image.hpp"
#include <Wt/WImage.h>
#include <iterator>

namespace
{
	std::string valid_png(const std::string& image_data = "compressed image data")
	{
		// A real, decodable image (uploads are resized now); the data's length
		// picks its shade, so two different strings are two different images.
		return decodable_png(static_cast<std::uint8_t>(image_data.size() * 7));
	}

	std::string read_bytes(const std::filesystem::path& path)
	{
		std::ifstream     in{path, std::ios::binary};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}

	void write_bytes(const std::filesystem::path& path, const std::string& bytes)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream out{path, std::ios::binary | std::ios::trunc};
		out << bytes;
	}

	// True when the directory is absent or holds nothing at all.
	bool empty_or_absent(const std::filesystem::path& dir)
	{
		std::error_code ec;
		if(!std::filesystem::exists(dir, ec))
		{
			return true;
		}
		return std::filesystem::is_empty(dir, ec) && !ec;
	}

	// Records, at the manifest's FIRST durable write, whether the upload's
	// file was already in img/ — the served directory. The seam runs after
	// the write lands and before the rescan, which is exactly the moment the
	// entry first exists on disk.
	class first_write_recorder: public media::manifest_writer
	{
	public:
		first_write_recorder(media_db& db, std::filesystem::path media_dir, std::filesystem::path watched):
		  media::manifest_writer{db, std::move(media_dir)}, m_watched{std::move(watched)}
		{
		}

		std::optional<bool> img_file_existed_at_first_write;
		int                 writes{0};

	protected:
		void after_write_before_rescan() override
		{
			++writes;
			if(!img_file_existed_at_first_write.has_value())
			{
				img_file_existed_at_first_write = std::filesystem::exists(m_watched);
			}
		}

	private:
		std::filesystem::path m_watched;
	};

	// fixture.context(), but with a different manifest_writer behind it.
	render_context context_with(editor_fixture& fixture, media::manifest_writer& writer)
	{
		return render_context{.content                = fixture.content,
		                      .media                  = fixture.media,
		                      .contact_store          = fixture.contact_store,
		                      .contact_limiter        = fixture.contact_limiter,
		                      .users                  = fixture.users,
		                      .session                = fixture.session,
		                      .revisions              = fixture.revisions,
		                      .tray                   = fixture.tray,
		                      .drafts                 = fixture.drafts,
		                      .login_ip_limiter       = fixture.login_ip_limiter,
		                      .login_username_limiter = fixture.login_username_limiter,
		                      .source_ip              = "127.0.0.1",
		                      .on_signed_in           = [](const std::string&) {},
		                      .on_signed_out          = [] {},
		                      .manifest               = writer,
		                      .media_dir              = fixture.media_root,
		                      .tasks_store            = fixture.tasks_store,
		                      .mail                   = fixture.mail_service,
		                      .site_url               = "https://northtownrobotics.com",
		                      .email_limiter          = fixture.email_limiter,
		                      .reset_limiter          = fixture.reset_limiter,
		                      .refresh_notifications  = [] {},
		                      .formats                = fixture.formats};
	}

	asset_entry pending_asset(const std::string& key, const std::string& file)
	{
		asset_entry asset;
		asset.key      = key;
		asset.path     = "pending/" + file;
		asset.alt_text = "Described";
		return asset;
	}
} // namespace

TEST_CASE("an upload's file is never in img/ before its entry exists", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-upload-order"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	first_write_recorder recorder{fixture.media, fixture.media_root, fixture.media_root / "img" / "robot-tim-hero.png"};
	auto                 ctx = context_with(fixture, recorder);

	CHECK(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());

	// img/ is served straight from disk. A file there with no entry is
	// reachable by anyone who guesses its name, so it must not be there
	// until the entry naming it has been written.
	REQUIRE(recorder.img_file_existed_at_first_write.has_value());
	CHECK_FALSE(*recorder.img_file_existed_at_first_write);
	// Two writes: the entry naming pending/, then the flip to img/.
	CHECK(recorder.writes == 2);
}

TEST_CASE("a finished upload names img/ and leaves nothing in pending/", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-upload-finished"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	// The stored file is the resized re-encode, not the received bytes.
	CHECK(read_bytes(fixture.media_root / "img" / "robot-tim-hero.png") == media::shrink_image(valid_png()).bytes);
	CHECK(empty_or_absent(fixture.media_root / media::pending_dirname));

	// The derived store agrees, so the page renders the image now.
	const auto stored = fixture.media.find_asset("robot.tim.hero");
	REQUIRE(stored.has_value());
	CHECK(stored->path == "img/robot-tim-hero.png");
}

TEST_CASE("an entry left naming pending/ is finished at startup", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-finish-startup"};
	write_bytes(fixture.media_root / "pending" / "x.png", "the staged image");

	media::manifest_document document;
	document.assets.push_back(pending_asset("x.site", "x.png"));
	// The interrupted state is a valid manifest — the file it names exists —
	// so it can be seeded through the writer like any other.
	REQUIRE(fixture.seed_manifest(document).ok);

	const auto errors = media::finish_pending_uploads(fixture.manifest, fixture.media_root);
	CHECK(errors.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "img/x.png");
	CHECK(read_bytes(fixture.media_root / "img" / "x.png") == "the staged image");
	CHECK(empty_or_absent(fixture.media_root / "pending"));

	media::manifest_document accepted;
	CHECK(media::validate_manifest(reloaded.document, fixture.media_root, accepted).empty());
	CHECK(fixture.media.find_asset("x.site")->path == "img/x.png");
}

TEST_CASE("finishing is idempotent when img/ already has the file", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-finish-idempotent"};
	// Interrupted between step 3 (the copy) and step 4 (the flip): both
	// copies exist and the entry still names pending/.
	write_bytes(fixture.media_root / "pending" / "x.png", "the staged image");
	write_bytes(fixture.media_root / "img" / "x.png", "the staged image");

	media::manifest_document document;
	document.assets.push_back(pending_asset("x.site", "x.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	CHECK(media::finish_pending_uploads(fixture.manifest, fixture.media_root).empty());
	// And again, with nothing left to do.
	CHECK(media::finish_pending_uploads(fixture.manifest, fixture.media_root).empty());
	CHECK(media::finish_pending_upload(fixture.manifest, fixture.media_root, "x.site").empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "img/x.png");
	CHECK(read_bytes(fixture.media_root / "img" / "x.png") == "the staged image");
	CHECK(empty_or_absent(fixture.media_root / "pending"));
}

TEST_CASE("finishing replaces an older img/ file with the staged one", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-finish-replace"};
	// A re-upload interrupted before step 3: img/ still has the previous
	// image, and pending/ has its replacement.
	write_bytes(fixture.media_root / "img" / "x.png", "the old image");
	write_bytes(fixture.media_root / "pending" / "x.png", "the new image");

	media::manifest_document document;
	document.assets.push_back(pending_asset("x.site", "x.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	CHECK(media::finish_pending_uploads(fixture.manifest, fixture.media_root).empty());
	CHECK(read_bytes(fixture.media_root / "img" / "x.png") == "the new image");
	CHECK(empty_or_absent(fixture.media_root / "pending"));
}

TEST_CASE("a finishing failure is reported without naming the image, and the manifest stays valid",
          "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-finish-fails"};
	write_bytes(fixture.media_root / "pending" / "jane-smith.png", "the staged image");

	media::manifest_document document;
	document.assets.push_back(pending_asset("jane.smith", "jane-smith.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	// img/ is a regular file, so nothing can be copied into it.
	std::filesystem::remove_all(fixture.media_root / "img");
	write_bytes(fixture.media_root / "img", "not a directory");

	const auto errors = media::finish_pending_uploads(fixture.manifest, fixture.media_root);
	REQUIRE(errors.size() == 1);
	CHECK(errors[0].find("jane") == std::string::npos);

	// Still an unfinished upload, still valid: the file it names exists.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	CHECK(reloaded.document.assets[0].path == "pending/jane-smith.png");
	media::manifest_document accepted;
	CHECK(media::validate_manifest(reloaded.document, fixture.media_root, accepted).empty());
}

TEST_CASE("path_named_by_other_entry ignores only the excepted key", "[media_store]")
{
	media::manifest_document document;
	asset_entry              a;
	a.key  = "a";
	a.path = "img/shared.png";
	asset_entry b = a;
	b.key         = "b";
	document.assets = {a, b};

	CHECK(media::path_named_by_other_entry(document, "/srv/media", "img/shared.png", "a"));
	CHECK_FALSE(media::path_named_by_other_entry(document, "/srv/media", "img/other.png", "a"));

	document.assets.pop_back();
	CHECK_FALSE(media::path_named_by_other_entry(document, "/srv/media", "img/shared.png", "a"));
}

TEST_CASE("an upload the manifest refuses leaves nothing in pending/", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-upload-refused"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// A writer validating against a DIFFERENT media directory: the staged
	// file accept_upload writes under fixture.media_root is not there, so
	// step 2's save is refused by validation — a failure before the entry
	// exists, with the staged file already on disk.
	const auto elsewhere = std::filesystem::path{fixture.media_root.string() + "-elsewhere"};
	std::filesystem::create_directories(elsewhere / "img");
	media::manifest_writer elsewhere_writer{fixture.media, elsewhere};
	auto                   ctx = context_with(fixture, elsewhere_writer);

	CHECK_FALSE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	CHECK(elsewhere_writer.load().document.assets.empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending" / "robot-tim-hero.png"));

	std::error_code ec;
	std::filesystem::remove_all(elsewhere, ec);
}

TEST_CASE("an unfinished upload's pending/ name is a collision too", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-pending-collision"};
	write_bytes(fixture.media_root / "pending" / "robot-tim-hero.png", "the first upload's image");
	media::manifest_document document;
	document.assets.push_back(pending_asset("robot.tim.hero", "robot-tim-hero.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	// A different key that slugifies to the same filename.
	auto       ctx     = fixture.context();
	const auto refusal = admin::accept_upload(ctx, "robot!tim@hero", valid_png());
	CHECK(refusal.find("robot.tim.hero") != std::string::npos);

	// The unfinished upload's staged bytes are untouched, and it still owns
	// its entry.
	CHECK(read_bytes(fixture.media_root / "pending" / "robot-tim-hero.png") == "the first upload's image");
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
}

TEST_CASE("an upload whose filename is taken by an unlisted file is refused, and the file is kept", "[media_store]")
{
	// Publishing renames over whatever is at img/<file>, and an unlisted file
	// (provisioned by hand, or waiting under Unlisted to be adopted) is in no
	// manifest backup: overwriting it was a silent loss with no undo. Adoption
	// already refused this; the upload did not.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-unlisted-collision"};
	write_bytes(fixture.media_root / "img" / "team-photo.png", "the unlisted photo");
	write_bytes(fixture.media_root / "pending" / "team-staged.png", "a stray staged file");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();
	for(const auto* key: {"team.photo", "team.staged"})
	{
		CAPTURE(key);
		const auto refusal = admin::accept_upload(ctx, key, valid_png());
		CHECK(refusal.find("already in the image directory") != std::string::npos);
	}

	CHECK(read_bytes(fixture.media_root / "img" / "team-photo.png") == "the unlisted photo");
	CHECK(read_bytes(fixture.media_root / "pending" / "team-staged.png") == "a stray staged file");
	CHECK(fixture.manifest.load().document.assets.empty());
}

TEST_CASE("re-uploading a listed key still replaces its own file", "[media_store]")
{
	// The refusal above is for a file NO entry names. The key's own file is
	// the one a re-upload is meant to replace.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-own-file"};
	auto           ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "team.photo", valid_png("first")).empty());
	const auto first = read_bytes(fixture.media_root / "img" / "team-photo.png");
	CHECK(admin::accept_upload(ctx, "team.photo", valid_png("second")).empty());
	const auto second = read_bytes(fixture.media_root / "img" / "team-photo.png");
	CHECK_FALSE(second.empty());
	CHECK(second != first);
}

TEST_CASE("store_file names only a plain file under img/ or pending/", "[media_store]")
{
	const std::filesystem::path root{"/srv/media"};
	CHECK(media::store_file(root, "img/a.png") == root / "img/a.png");
	CHECK(media::store_file(root, "pending/a.png") == root / "pending/a.png");
	CHECK(media::store_file(root, "img/sub/a.png") == root / "img/sub/a.png");

	// Everything a delete must never be pointed at.
	for(const auto* const path: {"../manifest.json", "img/../manifest.json", "img/../../northtown.db", "pending/..",
	                              "img/./a.png", "img/", "img//a.png", "tasks/a.png", "manifest.json", "/etc/passwd",
	                              "img\\..\\manifest.json", "img/..\\manifest.json"})
	{
		INFO(path);
		CHECK_FALSE(media::store_file(root, path).has_value());
	}
}

// Step 3 may publish by hard link, so an upload left unfinished after it has
// pending/<file> and img/<file> sharing one inode. A same-key re-upload must
// replace the pending/ NAME, never write through it into the public file.
TEST_CASE("a re-upload over a linked unfinished upload never writes into the public file", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-linked-reupload"};
	write_bytes(fixture.media_root / "img" / "robot-tim-hero.png", "the published image");
	std::filesystem::create_directories(fixture.media_root / "pending");
	std::filesystem::create_hard_link(fixture.media_root / "img" / "robot-tim-hero.png",
	                                  fixture.media_root / "pending" / "robot-tim-hero.png");
	media::manifest_document document;
	document.assets.push_back(pending_asset("robot.tim.hero", "robot-tim-hero.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	// A writer that refuses step 2, as in the refused-upload case above.
	const auto elsewhere = std::filesystem::path{fixture.media_root.string() + "-elsewhere"};
	std::filesystem::create_directories(elsewhere / "img");
	media::manifest_writer elsewhere_writer{fixture.media, elsewhere};
	auto                   ctx = context_with(fixture, elsewhere_writer);

	CHECK_FALSE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	CHECK(read_bytes(fixture.media_root / "img" / "robot-tim-hero.png") == "the published image");

	std::error_code ec;
	std::filesystem::remove_all(elsewhere, ec);
}

// A manifest that parses but fails validation (an entry's file removed by
// hand) is not a manifest that "could not be read". With no upload pending
// there is nothing to finish and nothing to say; with one pending, the message
// says what actually stops it — the writer refuses any save while another
// entry is invalid — rather than that the file is unreadable.
TEST_CASE("a manifest that only fails validation is not reported as unreadable", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-finish-invalid"};
	write_bytes(fixture.media_root / "img" / "gone.png", "an image");
	write_bytes(fixture.media_root / "pending" / "x.png", "the staged image");

	asset_entry gone;
	gone.key      = "gone";
	gone.path     = "img/gone.png";
	gone.alt_text = "Removed by hand";

	SECTION("with no upload pending, there is nothing to report")
	{
		media::manifest_document document;
		document.assets.push_back(gone);
		REQUIRE(fixture.seed_manifest(document).ok);
		std::filesystem::remove(fixture.media_root / "img" / "gone.png");
		REQUIRE_FALSE(fixture.manifest.load().errors.empty());

		CHECK(media::finish_pending_uploads(fixture.manifest, fixture.media_root).empty());
	}

	SECTION("with one pending, the message names the real obstacle")
	{
		media::manifest_document document;
		document.assets.push_back(gone);
		document.assets.push_back(pending_asset("x.site", "x.png"));
		REQUIRE(fixture.seed_manifest(document).ok);
		std::filesystem::remove(fixture.media_root / "img" / "gone.png");

		const auto errors = media::finish_pending_uploads(fixture.manifest, fixture.media_root);
		REQUIRE(errors.size() == 1);
		CHECK(errors[0].find("could not be read") == std::string::npos);
		CHECK(errors[0].find("errors") != std::string::npos);

		const auto single = media::finish_pending_upload(fixture.manifest, fixture.media_root, "x.site");
		CHECK(single.find("could not be read") == std::string::npos);
		CHECK(single.find("errors") != std::string::npos);
	}
}

TEST_CASE("resolve_within keeps a path inside its directory, after canonicalisation", "[media_store][resolve_within]")
{
	editor_fixture fixture{"resolve-within"};
	const auto&    root = fixture.media_root;
	write_bytes(root / "img" / "a.png", "x");
	write_bytes(root / "img" / "nested" / "b.png", "x");
	write_bytes(root / "img-private" / "c.png", "x");
	write_bytes(root / "pending" / "d.png", "x");

	const auto canonical = [&](const std::string& relative)
	{ return std::filesystem::weakly_canonical(root / relative); };

	SECTION("a file inside, nested or not, resolves to its canonical path")
	{
		CHECK(media::resolve_within(root, "img", "img/a.png") == canonical("img/a.png"));
		CHECK(media::resolve_within(root, "img", "img/nested/b.png") == canonical("img/nested/b.png"));
		CHECK(media::resolve_within(root, "pending", "pending/d.png") == canonical("pending/d.png"));
	}

	SECTION("a file that does not exist yet still resolves: existence is the caller's question")
	{
		CHECK(media::resolve_within(root, "img", "img/not-yet.png") == canonical("img/not-yet.png"));
	}

	SECTION("another directory, a '..' escape, a sibling sharing the prefix, and the directory itself are refused")
	{
		CHECK_FALSE(media::resolve_within(root, "img", "pending/d.png").has_value());
		CHECK_FALSE(media::resolve_within(root, "img", "img/../manifest.json").has_value());
		CHECK_FALSE(media::resolve_within(root, "img", "img/../img-private/c.png").has_value());
		CHECK_FALSE(media::resolve_within(root, "img", "img").has_value());
		CHECK_FALSE(media::resolve_within(root, "img", "img/.").has_value());
	}

	SECTION("a symlink inside pointing out of the directory is refused")
	{
		std::filesystem::create_symlink(root / "pending" / "d.png", root / "img" / "link-out.png");
		std::filesystem::create_symlink(root, root / "img" / "link-root");
		CHECK_FALSE(media::resolve_within(root, "img", "img/link-out.png").has_value());
		CHECK_FALSE(media::resolve_within(root, "img", "img/link-root/manifest.json").has_value());
	}
}

TEST_CASE("entry_naming finds the entry for a path by its spelling or by the file it resolves to",
          "[media_store][resolve_within]")
{
	editor_fixture fixture{"entry-naming"};
	const auto&    root = fixture.media_root;
	write_bytes(root / "img" / "listed.png", "x");
	write_bytes(root / "img" / "other.png", "x");
	std::filesystem::create_symlink(root / "img" / "listed.png", root / "img" / "alias.png");

	media::manifest_document doc;
	asset_entry              asset;
	asset.key      = "the.key";
	asset.path     = "img/listed.png";
	asset.alt_text = "Alt";
	doc.assets.push_back(asset);

	CHECK(media::entry_naming(doc, root, "img/listed.png") == std::optional<std::string>{"the.key"});
	CHECK(media::entry_naming(doc, root, "img/alias.png") == std::optional<std::string>{"the.key"});
	CHECK_FALSE(media::entry_naming(doc, root, "img/other.png").has_value());
	CHECK_FALSE(media::entry_naming(media::manifest_document{}, root, "img/listed.png").has_value());
}

// ── The final review's lifecycle findings ────────────────────────────────

namespace
{
	// A real, decodable JPEG (uploads are resized now), made by libvips.
	std::string valid_jpeg()
	{
		media::init_vips();
		VipsImage* picture = nullptr;
		REQUIRE(vips_black(&picture, 16, 16, "bands", 3, nullptr) == 0);
		void*       encoded = nullptr;
		std::size_t size    = 0;
		REQUIRE(vips_jpegsave_buffer(picture, &encoded, &size, nullptr) == 0);
		g_object_unref(picture);
		std::string bytes(static_cast<const char*>(encoded), size);
		g_free(encoded);
		return bytes;
	}

	asset_entry listed_asset(const std::string& key, const std::string& path)
	{
		asset_entry asset;
		asset.key      = key;
		asset.path     = path;
		asset.alt_text = "Described";
		return asset;
	}

	const asset_entry* asset_named(const media::manifest_document& doc, const std::string& key)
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

// F1: a same-key re-upload of a different type lands at a different filename,
// and the old one must not stay in img/, unlisted and public.
TEST_CASE("a re-upload under a new filename deletes the old file", "[media_store][reupload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-reupload-rename"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();

	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", valid_jpeg()).empty());
	REQUIRE(std::filesystem::exists(fixture.media_root / "img" / "robot-tim-hero.jpg"));

	CHECK(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	const auto* entry = asset_named(reloaded.document, "robot.tim.hero");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/robot-tim-hero.png");
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "robot-tim-hero.png"));
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "robot-tim-hero.jpg"));
	CHECK(media::find_unlisted_files(reloaded.document, fixture.media_root).empty());
}

// F1, the other way it happens: an adopted entry keeps its original name.
TEST_CASE("a re-upload of an adopted image deletes the file it was adopted under", "[media_store][reupload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-reupload-adopted"};
	write_bytes(fixture.media_root / "img" / "IMG_0412.png", "an adopted image");
	media::manifest_document document;
	document.assets.push_back(listed_asset("robot.tim.hero", "img/IMG_0412.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx = fixture.context();
	CHECK(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "IMG_0412.png"));
	CHECK(asset_named(fixture.manifest.load().document, "robot.tim.hero")->path == "img/robot-tim-hero.png");
}

// F1: the old file is kept while another remaining entry names it.
TEST_CASE("a re-upload keeps the old file when another entry still names it", "[media_store][reupload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-reupload-shared"};
	write_bytes(fixture.media_root / "img" / "shared.png", "a shared image");
	media::manifest_document document;
	document.assets.push_back(listed_asset("robot.tim.hero", "img/shared.png"));
	document.assets.push_back(listed_asset("other.key", "img/shared.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx = fixture.context();
	CHECK(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "shared.png"));
	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.errors.empty());
	CHECK(asset_named(reloaded.document, "other.key")->path == "img/shared.png");
}

// F1: removed only AFTER the new entry is finished.
TEST_CASE("a re-upload that cannot be finished keeps the old file", "[media_store][reupload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-reupload-unfinished"};
	write_bytes(fixture.media_root / "img" / "IMG_0412.png", "an adopted image");
	media::manifest_document document;
	document.assets.push_back(listed_asset("robot.tim.hero", "img/IMG_0412.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	// Step 3 fails: the published name is a directory, so nothing can be
	// renamed over it.
	std::filesystem::create_directories(fixture.media_root / "img" / "robot-tim-hero.png");

	auto ctx = fixture.context();
	CHECK_FALSE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "IMG_0412.png"));
	CHECK(fixture.manifest.load().errors.empty());
}

// F2: the picker's Add tab never silently replaces a listed image.
TEST_CASE("an upload that must not replace refuses an already-listed key", "[media_store][reupload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-upload-new-only"};
	write_bytes(fixture.media_root / "img" / "robot-tim-hero.png", "the robot's image");
	media::manifest_document document;
	document.assets.push_back(listed_asset("robot.tim.hero", "img/robot-tim-hero.png"));
	REQUIRE(fixture.seed_manifest(document).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto       ctx     = fixture.context();
	const auto refusal = admin::accept_upload(ctx, " robot.tim.hero ", valid_png(),
	                                          admin::existing_key::refuse);
	CHECK(refusal == "That key is already an image — choose it on the Choose tab, or use a different key.");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(read_bytes(fixture.media_root / "img" / "robot-tim-hero.png") == "the robot's image");
	CHECK(empty_or_absent(fixture.media_root / "pending"));

	// A new key is still accepted on the same path.
	CHECK(admin::accept_upload(ctx, "robot.new", valid_png(), admin::existing_key::refuse).empty());
}

// F3: between steps 3 and 4 the img/ copy belongs to the unfinished upload.
TEST_CASE("the published copy of an unfinished upload is not an unlisted file", "[media_store][unlisted]")
{
	editor_fixture fixture{"store-unlisted-published"};
	write_bytes(fixture.media_root / "pending" / "x.png", "the staged image");
	write_bytes(fixture.media_root / "img" / "x.png", "the staged image");
	write_bytes(fixture.media_root / "img" / "stray.png", "a stray");

	media::manifest_document document;
	document.assets.push_back(pending_asset("x.site", "x.png"));

	const auto unlisted = media::find_unlisted_files(document, fixture.media_root);
	REQUIRE(unlisted.size() == 1);
	CHECK(unlisted[0].relative_path == "img/stray.png");
}

// F4: entry B names a symlink to A's file. Deleting A must keep the file, or
// B dangles and the manifest fails validation, which disables takedowns.
TEST_CASE("a file another entry names through a link is never deleted", "[media_store][shared]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-shared-symlink"};
	write_bytes(fixture.media_root / "img" / "a.png", "the image");
	std::filesystem::create_symlink("a.png", fixture.media_root / "img" / "link.png");
	media::manifest_document document;
	document.assets.push_back(listed_asset("a.key", "img/a.png"));
	document.assets.push_back(listed_asset("b.key", "img/link.png"));
	REQUIRE(fixture.seed_manifest(document).ok);

	CHECK(media::path_named_by_other_entry(document, fixture.media_root, "img/a.png", "a.key"));

	auto ctx = fixture.context();
	CHECK(admin::delete_asset_and_file(ctx, "a.key").empty());
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "a.png"));
	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "b.key");
}

// F9: one obstacle, said once, however many uploads it blocks.
TEST_CASE("finishing several blocked uploads says why once", "[media_store]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-finish-dedupe"};
	write_bytes(fixture.media_root / "img" / "gone.png", "an image");
	write_bytes(fixture.media_root / "pending" / "x.png", "one");
	write_bytes(fixture.media_root / "pending" / "y.png", "two");

	SECTION("blocked by an invalid entry")
	{
		media::manifest_document document;
		document.assets.push_back(listed_asset("gone", "img/gone.png"));
		document.assets.push_back(pending_asset("x.site", "x.png"));
		document.assets.push_back(pending_asset("y.site", "y.png"));
		REQUIRE(fixture.seed_manifest(document).ok);
		std::filesystem::remove(fixture.media_root / "img" / "gone.png");

		CHECK(media::finish_pending_uploads(fixture.manifest, fixture.media_root).size() == 1);
	}

	SECTION("each failing for the same reason")
	{
		media::manifest_document document;
		document.assets.push_back(pending_asset("x.site", "x.png"));
		document.assets.push_back(pending_asset("y.site", "y.png"));
		REQUIRE(fixture.seed_manifest(document).ok);
		std::filesystem::remove_all(fixture.media_root / "img");
		write_bytes(fixture.media_root / "img", "not a directory");

		CHECK(media::finish_pending_uploads(fixture.manifest, fixture.media_root).size() == 1);
	}
}

// Team documents are not site images: media/documents/ is a directory the
// dashboard's unlisted-file scan (the Unlisted worklist's source) never reads.
TEST_CASE("a file in media/documents/ is not an unlisted file", "[media_store][unlisted][documents]")
{
	editor_fixture fixture{"store-unlisted-documents"};
	write_bytes(fixture.media_root / "documents" / "1.png", std::string{"\x89PNG\r\n\x1a\n", 8} + "a document image");
	write_bytes(fixture.media_root / "documents" / "2.pdf", "%PDF-1.7");
	write_bytes(fixture.media_root / "img" / "stray.png", "a stray");

	const auto unlisted = media::find_unlisted_files(media::manifest_document{}, fixture.media_root);
	REQUIRE(unlisted.size() == 1);
	CHECK(unlisted[0].relative_path == "img/stray.png");
}

TEST_CASE("an upload's pending save triggers no scan: only the flip's does", "[media_store][perf]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-upload-one-scan"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx    = fixture.context();
	const auto before = fixture.media.transactions_opened();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	// A scan is one transaction on the media store, and nothing else in an
	// upload touches it: one scan, the flip's (step 4). The pending save
	// (step 2) names a file nothing serves, and the flip rescans anyway.
	CHECK(fixture.media.transactions_opened() - before == 1);
	CHECK(fixture.media.find_asset("robot.tim.hero")->path == "img/robot-tim-hero.png");
}

TEST_CASE("an upload records the stored size, and the image drawn from it carries it", "[media_store][sizes]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-upload-size"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", vips_fixtures::make_jpeg(3000, 2000)).empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].width == 2400);
	CHECK(reloaded.document.assets[0].height == 1600);

	live_images images{fixture.media};
	const auto  drawn = make_asset_image(images, "robot.tim.hero",
	                                     media::place_words{.alt_text = "Tim", .credit = {}, .decorative = false});
	auto* const img = dynamic_cast<Wt::WImage*>(drawn.get());
	REQUIRE(img != nullptr);
	CHECK(img->attributeValue("width") == "2400");
	CHECK(img->attributeValue("height") == "1600");
}

TEST_CASE("an adopted file records its size", "[media_store][sizes]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-adopt-size"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	write_bytes(fixture.media_root / "img" / "found.png", vips_fixtures::make_png(640, 480));

	auto ctx = fixture.context();
	REQUIRE(admin::adopt_unlisted_file(ctx, "img/found.png", "photo.found").empty());
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].width == 640);
	CHECK(reloaded.document.assets[0].height == 480);
}

TEST_CASE("the startup fill-in sizes every listed image without one, in one save", "[media_store][sizes]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-fill-in-sizes"};
	write_bytes(fixture.media_root / "img" / "a.jpg", vips_fixtures::make_jpeg(800, 600));
	write_bytes(fixture.media_root / "img" / "b.png", vips_fixtures::make_png(300, 200));
	write_bytes(fixture.media_root / "img" / "c.svg",
	            R"(<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10"><rect width="10" height="10"/></svg>)");
	media::manifest_document doc;
	doc.has_places_section = true;
	asset_entry a;
	a.key  = "photo.a";
	a.path = "img/a.jpg";
	asset_entry b;
	b.key    = "photo.b";
	b.path   = "img/b.png";
	b.width  = 300; // already sized: left alone
	b.height = 200;
	asset_entry c;
	c.key  = "logo.c";
	c.path = "img/c.svg";
	doc.assets = {a, b, c};
	REQUIRE(fixture.seed_manifest(doc).ok);
	const auto backups = [&] {
		std::error_code ec;
		std::filesystem::directory_iterator it{fixture.manifest.backups_dir(), ec};
		return ec ? 0L : static_cast<long>(std::distance(it, std::filesystem::directory_iterator{}));
	};
	const auto backups_before = backups();

	const auto filled = media::fill_in_image_sizes(fixture.manifest, fixture.media_root);
	CHECK(filled.errors.empty());
	CHECK(filled.filled == 1);

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	CHECK(reloaded.document.has_places_section);
	CHECK(reloaded.document.assets[0].width == 800);
	CHECK(reloaded.document.assets[0].height == 600);
	CHECK(reloaded.document.assets[1].width == 300);
	CHECK(reloaded.document.assets[2].width == 0); // an SVG has no pixel size
	// Through the writer: backed up, and mirrored into the store.
	CHECK(backups() == backups_before + 1);
	CHECK(fixture.media.find_asset("photo.a")->width == 800);

	// Nothing left to size: no save at all.
	const auto again = media::fill_in_image_sizes(fixture.manifest, fixture.media_root);
	CHECK(again.filled == 0);
	CHECK(backups() == backups_before + 1);
}

// ── The smaller copy (media/small_copy.hpp) ──────────────────────────────────

#include "media/small_copy.hpp"
#include "media/tray_listing.hpp"

namespace
{
	bool on_disk(const std::filesystem::path& p)
	{
		std::error_code ec;
		return std::filesystem::exists(p, ec);
	}

	std::optional<media::image_dimensions> size_of(const std::filesystem::path& p)
	{
		return media::image_size(read_bytes(p));
	}
} // namespace

TEST_CASE("an upload larger than 800 gets its copy beside it, recorded once it is there", "[media_store][small_copy]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-upload"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();

	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", vips_fixtures::make_jpeg(3000, 2000)).empty());
	const auto copy = fixture.media_root / "img" / "robot-tim-hero.800.jpg";
	REQUIRE(on_disk(copy));
	const auto copy_size = size_of(copy);
	REQUIRE(copy_size.has_value());
	CHECK(copy_size->width == 800);
	CHECK(copy_size->height == 533);
	CHECK(fixture.media.find_asset("robot.tim.hero")->small_copy);
	// Nothing in pending/ is left behind by it, and it is no unlisted file.
	CHECK(empty_or_absent(fixture.media_root / "pending"));
	CHECK(media::find_unlisted_files(fixture.manifest.load().document, fixture.media_root).empty());

	// A smaller photo under the same name: its copy goes, and none is offered.
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", vips_fixtures::make_jpeg(640, 480)).empty());
	CHECK_FALSE(on_disk(copy));
	CHECK_FALSE(fixture.media.find_asset("robot.tim.hero")->small_copy);
}

TEST_CASE("deleting an image deletes its copy too", "[media_store][small_copy]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-delete"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", vips_fixtures::make_png(1200, 900)).empty());
	REQUIRE(on_disk(fixture.media_root / "img" / "robot-tim-hero.800.png"));

	CHECK(admin::delete_asset_and_file(ctx, "robot.tim.hero").empty());
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "robot-tim-hero.png"));
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "robot-tim-hero.800.png"));
}

TEST_CASE("a copy whose image is on disk is never an unlisted file; one left alone is", "[media_store][small_copy][unlisted]")
{
	editor_fixture fixture{"store-small-copy-unlisted"};
	write_bytes(fixture.media_root / "img" / "listed.jpg", "a listed image");
	write_bytes(fixture.media_root / "img" / "listed.800.jpg", "its copy");
	write_bytes(fixture.media_root / "img" / "stray.jpg", "an unlisted image");
	write_bytes(fixture.media_root / "img" / "stray.800.jpg", "its copy");
	write_bytes(fixture.media_root / "img" / "orphan.800.jpg", "a copy whose image is gone");

	media::manifest_document document;
	document.assets.push_back(listed_asset("listed", "img/listed.jpg"));

	const auto unlisted = media::find_unlisted_files(document, fixture.media_root);
	REQUIRE(unlisted.size() == 2);
	CHECK(unlisted[0].relative_path == "img/orphan.800.jpg");
	CHECK(unlisted[1].relative_path == "img/stray.jpg");
}

TEST_CASE("deleting an unlisted image deletes its copy; adopting one makes it", "[media_store][small_copy][unlisted]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-unlisted-actions"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	write_bytes(fixture.media_root / "img" / "stray.jpg", vips_fixtures::make_jpeg(1600, 1200));
	write_bytes(fixture.media_root / "img" / "stray.800.jpg", "its copy");
	write_bytes(fixture.media_root / "img" / "found.png", vips_fixtures::make_png(900, 1800));
	auto ctx = fixture.context();

	CHECK(admin::delete_unlisted_file(ctx, "img/stray.jpg").empty());
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "stray.jpg"));
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "stray.800.jpg"));

	REQUIRE(admin::adopt_unlisted_file(ctx, "img/found.png", "photo.found").empty());
	const auto copy = size_of(fixture.media_root / "img" / "found.800.png");
	REQUIRE(copy.has_value());
	CHECK(copy->width == 400);
	CHECK(copy->height == 800);
	CHECK(fixture.media.find_asset("photo.found")->small_copy);
}

TEST_CASE("the startup fill-in makes every listed image's missing copy, and the store records it", "[media_store][small_copy][sizes]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-fill-in"};
	write_bytes(fixture.media_root / "img" / "a.jpg", vips_fixtures::make_jpeg(2400, 1600));
	write_bytes(fixture.media_root / "img" / "b.png", vips_fixtures::make_png(300, 200));
	media::manifest_document doc;
	doc.has_places_section = true;
	asset_entry a;
	a.key    = "photo.a";
	a.path   = "img/a.jpg";
	a.width  = 2400; // sized already: only its copy is missing
	a.height = 1600;
	asset_entry b;
	b.key    = "photo.b";
	b.path   = "img/b.png";
	b.width  = 300;
	b.height = 200;
	doc.assets = {a, b};
	REQUIRE(fixture.seed_manifest(doc).ok);
	REQUIRE_FALSE(fixture.media.find_asset("photo.a")->small_copy);

	const auto filled = media::fill_in_image_sizes(fixture.manifest, fixture.media_root);
	CHECK(filled.errors.empty());
	CHECK(filled.filled == 0);
	CHECK(filled.copies == 1);
	CHECK(on_disk(fixture.media_root / "img" / "a.800.jpg"));
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "b.800.png"));
	CHECK(fixture.media.find_asset("photo.a")->small_copy);

	// Nothing more to make.
	CHECK(media::fill_in_image_sizes(fixture.manifest, fixture.media_root).copies == 0);
}

TEST_CASE("the startup fill-in removes a stale copy beside an image no larger than it, and records that",
          "[media_store][small_copy][sizes]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-stale"};
	write_bytes(fixture.media_root / "img" / "b.png", vips_fixtures::make_png(300, 200));
	write_bytes(fixture.media_root / "img" / "b.800.png", vips_fixtures::make_png(800, 533));
	// y's copy-shaped path is another image's own file: never removed.
	write_bytes(fixture.media_root / "img" / "y.jpg", vips_fixtures::make_jpeg(600, 400));
	const auto kept = vips_fixtures::make_jpeg(1000, 700);
	write_bytes(fixture.media_root / "img" / "y.800.jpg", kept);
	media::manifest_document doc;
	doc.has_places_section = true;
	asset_entry b;
	b.key    = "photo.b";
	b.path   = "img/b.png";
	b.width  = 300;
	b.height = 200;
	asset_entry y;
	y.key    = "photo.y";
	y.path   = "img/y.jpg";
	y.width  = 600;
	y.height = 400;
	asset_entry other;
	other.key    = "photo.other";
	other.path   = "img/y.800.jpg";
	other.width  = 1000;
	other.height = 700;
	doc.assets = {b, y, other};
	REQUIRE(fixture.seed_manifest(doc).ok);

	const auto filled = media::fill_in_image_sizes(fixture.manifest, fixture.media_root);
	CHECK(filled.errors.empty());
	CHECK(filled.copies == 0);
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "b.800.png"));
	CHECK_FALSE(fixture.media.find_asset("photo.b")->small_copy);
	CHECK(read_bytes(fixture.media_root / "img" / "y.800.jpg") == kept);
}

TEST_CASE("the startup fill-in records the copies it made even when the save of the sizes is refused",
          "[media_store][small_copy][sizes]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-refused"};
	write_bytes(fixture.media_root / "img" / "a.jpg", vips_fixtures::make_jpeg(2400, 1600));
	write_bytes(fixture.media_root / "img" / "c.jpg", vips_fixtures::make_jpeg(300, 200));
	media::manifest_document doc;
	doc.has_places_section = true;
	asset_entry a;
	a.key    = "photo.a";
	a.path   = "img/a.jpg";
	a.width  = 2400; // sized already: only its copy is missing
	a.height = 1600;
	asset_entry c;
	c.key  = "photo.c";
	c.path = "img/c.jpg"; // not sized: the fill-in saves
	doc.assets = {a, c};
	REQUIRE(fixture.seed_manifest(doc).ok);
	REQUIRE_FALSE(fixture.media.find_asset("photo.a")->small_copy);
	// No backup can be taken, so the save is refused.
	std::filesystem::remove_all(fixture.manifest.backups_dir());
	write_bytes(fixture.manifest.backups_dir(), "not a directory");

	const auto filled = media::fill_in_image_sizes(fixture.manifest, fixture.media_root);
	CHECK(filled.filled == 0);
	CHECK_FALSE(filled.errors.empty());
	CHECK(filled.copies == 1);
	CHECK(on_disk(fixture.media_root / "img" / "a.800.jpg"));
	CHECK(fixture.media.find_asset("photo.a")->small_copy);
}

TEST_CASE("a tray photo published to img/ gets its copy, and taken back it loses it", "[media_store][small_copy][tray]")
{
	editor_fixture fixture{"store-small-copy-tray"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	write_bytes(fixture.media_root / "tray" / "2026-12-01-1.jpg", vips_fixtures::make_jpeg(2400, 1080));
	media::tray_photo photo;
	photo.key           = "photo.2026-12-01-1";
	photo.file          = "2026-12-01-1.jpg";
	photo.original_name = "IMG_0001.jpg";
	photo.uploaded_by   = 1;
	photo.uploaded_at   = Wt::WDateTime::currentDateTime();
	photo.width         = 2400;
	photo.height        = 1080;
	photo.id            = fixture.tray.add(photo);

	REQUIRE(media::list_tray_photo(fixture.manifest, fixture.media_root, fixture.tray, photo).empty());
	CHECK(on_disk(fixture.media_root / "img" / "2026-12-01-1.800.jpg"));
	CHECK(fixture.media.find_asset(photo.key)->small_copy);

	REQUIRE(media::unlist_tray_photo(fixture.manifest, fixture.media_root, photo).empty());
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "2026-12-01-1.jpg"));
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "2026-12-01-1.800.jpg"));
}

TEST_CASE("a listed image named like another's copy is never overwritten, deleted or refilled as one",
          "[media_store][small_copy]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"store-small-copy-named"};
	const auto     kept = vips_fixtures::make_jpeg(1000, 700);
	write_bytes(fixture.media_root / "img" / "x.800.jpg", kept);
	media::manifest_document document;
	document.has_places_section = true;
	auto listed                 = listed_asset("photo.k", "img/x.800.jpg");
	listed.width                = 1000;
	listed.height               = 700;
	document.assets.push_back(listed);
	REQUIRE(fixture.seed_manifest(document).ok);
	auto ctx = fixture.context();

	// An upload of key "x" would make img/x.800.jpg as its copy.
	REQUIRE(admin::accept_upload(ctx, "x", vips_fixtures::make_jpeg(3000, 2000)).empty());
	CHECK(read_bytes(fixture.media_root / "img" / "x.800.jpg") == kept);
	CHECK_FALSE(fixture.media.find_asset("x")->small_copy);

	// The startup fill-in leaves it alone too.
	CHECK(media::fill_in_image_sizes(fixture.manifest, fixture.media_root).copies == 0);
	CHECK(read_bytes(fixture.media_root / "img" / "x.800.jpg") == kept);

	// Deleting x takes its file and never the other image's.
	CHECK(admin::delete_asset_and_file(ctx, "x").empty());
	CHECK_FALSE(on_disk(fixture.media_root / "img" / "x.jpg"));
	CHECK(read_bytes(fixture.media_root / "img" / "x.800.jpg") == kept);
}

TEST_CASE("an upload's stored file name is never shaped like a copy", "[media_store][small_copy]")
{
	for(const auto* key: {"x.800", "x 800", "x..800", "a.800.b"})
	{
		const auto name = media::filename_for(key, media::image_kind::jpeg);
		REQUIRE(name.has_value());
		CHECK_FALSE(media::original_of_small_copy("img/" + *name).has_value());
	}
}
