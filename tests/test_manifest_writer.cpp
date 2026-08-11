#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <unistd.h>

#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"

namespace
{
	struct writer_fixture
	{
		std::filesystem::path root;
		std::filesystem::path db_path;
		media_db              db;
		media::manifest_writer writer;

		explicit writer_fixture(const std::string& stem):
		  root{std::filesystem::temp_directory_path()
		       / (stem + "-" + std::to_string(::getpid()) + "-" + std::to_string(next_serial()))},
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

	private:
		static int next_serial()
		{
			static int counter = 0;
			return counter++;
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
	bare.path = "img/logo.png";
	// No alt text. An empty alt is refused at startup by the scan; requiring it
	// here means the accessibility gate is never the thing that discovers the
	// problem, and — far more importantly — the file is never where a bad
	// document is discovered.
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
