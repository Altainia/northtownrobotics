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
#include "media/media_store.hpp"
#include "png_fixtures.hpp"

namespace
{
	std::string valid_png(const std::string& image_data = "compressed image data")
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", image_data);
		builder.chunk("IEND", "");
		return builder.bytes;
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
		                      .reset_limiter          = fixture.reset_limiter};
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

	CHECK(admin::accept_upload(ctx, "robot.tim.hero", "Tim on the field", valid_png()).empty());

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
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", "Tim on the field", valid_png()).empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	CHECK(read_bytes(fixture.media_root / "img" / "robot-tim-hero.png") == valid_png());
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

	CHECK(media::path_named_by_other_entry(document, "img/shared.png", "a"));
	CHECK_FALSE(media::path_named_by_other_entry(document, "img/other.png", "a"));

	document.assets.pop_back();
	CHECK_FALSE(media::path_named_by_other_entry(document, "img/shared.png", "a"));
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

	CHECK_FALSE(admin::accept_upload(ctx, "robot.tim.hero", "Tim on the field", valid_png()).empty());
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
	const auto refusal = admin::accept_upload(ctx, "robot!tim@hero", "A different Tim", valid_png());
	CHECK(refusal.find("robot.tim.hero") != std::string::npos);

	// The unfinished upload's staged bytes are untouched, and it still owns
	// its entry.
	CHECK(read_bytes(fixture.media_root / "pending" / "robot-tim-hero.png") == "the first upload's image");
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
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

	CHECK_FALSE(admin::accept_upload(ctx, "robot.tim.hero", "Tim, again", valid_png()).empty());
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
