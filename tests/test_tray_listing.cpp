#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "admin_test_fixture.hpp"
#include "media/media_store.hpp"
#include "media/tray_listing.hpp"

namespace
{
	std::string read_file_bytes(const std::filesystem::path& p)
	{
		std::ifstream f{p, std::ios::binary};
		return {std::istreambuf_iterator<char>{f}, {}};
	}

	// A tray photo as an upload leaves one: the file under media/tray/ and
	// its row.
	media::tray_photo put_in_tray(editor_fixture& fx, const std::string& key, const std::string& file)
	{
		std::filesystem::create_directories(fx.media_root / "tray");
		{
			std::ofstream out{fx.media_root / "tray" / file, std::ios::binary};
			out << "bytes of " << file;
		}
		media::tray_photo p;
		p.key           = key;
		p.file          = file;
		p.original_name = "ava-quill.jpg";
		p.uploaded_by   = 7;
		p.uploaded_at   = Wt::WDateTime::currentDateTime();
		p.width         = 640;
		p.height        = 480;
		p.id            = fx.tray.add(p);
		REQUIRE(p.id > 0);
		return p;
	}

	const asset_entry* listed(const media::loaded_manifest& loaded, const std::string& key)
	{
		for(const auto& a: loaded.document.assets)
		{
			if(a.key == key)
			{
				return &a;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("list_tray_photo moves the tray file into img/ under its key, with its alt text and credit", "[!mayfail]")
{
	editor_fixture fx{"tray-listing-list"};
	const auto     photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");

	REQUIRE(media::list_tray_photo(fx.manifest, fx.media_root, fx.tray, photo, "Students at the pit", "Ava") == "");

	const auto loaded = fx.manifest.load();
	REQUIRE(loaded.errors.empty());
	const auto* const entry = listed(loaded, photo.key);
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/2026-12-01-1.jpg");
	CHECK(entry->alt_text == "Students at the pit");
	CHECK(entry->credit == "Ava");
	CHECK(entry->width == 640);
	CHECK(entry->height == 480);

	CHECK(read_file_bytes(fx.media_root / "img" / photo.file) == "bytes of 2026-12-01-1.jpg");
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "tray" / photo.file));
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "pending" / photo.file));
	// The row stays until the content naming the key is live.
	CHECK(fx.tray.find_by_key(photo.key).has_value());
	// And the scan has it, so a public render resolves it.
	CHECK(fx.media.find_asset(photo.key).has_value());
}

TEST_CASE("unlist_tray_photo puts the file back in the tray and takes the entry out")
{
	editor_fixture fx{"tray-listing-unlist"};
	const auto     photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	REQUIRE(media::list_tray_photo(fx.manifest, fx.media_root, fx.tray, photo, "Alt", "") == "");

	REQUIRE(media::unlist_tray_photo(fx.manifest, fx.media_root, photo) == "");

	const auto loaded = fx.manifest.load();
	REQUIRE(loaded.errors.empty());
	CHECK(listed(loaded, photo.key) == nullptr);
	CHECK_FALSE(fx.media.find_asset(photo.key).has_value());
	CHECK(read_file_bytes(fx.media_root / "tray" / photo.file) == "bytes of 2026-12-01-1.jpg");
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "img" / photo.file));
	CHECK(fx.tray.find_by_key(photo.key).has_value());
}

TEST_CASE("list_tray_photo refuses, moving nothing, when the manifest cannot be read")
{
	editor_fixture fx{"tray-listing-unreadable"};
	const auto     photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	{
		std::ofstream out{fx.manifest.manifest_path()};
		out << "{ this is not json";
	}

	CHECK_FALSE(media::list_tray_photo(fx.manifest, fx.media_root, fx.tray, photo, "Alt", "").empty());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "img" / photo.file));
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "pending" / photo.file));
}

TEST_CASE("list_tray_photo never overwrites a file already in img/, and never lists without alt text")
{
	editor_fixture fx{"tray-listing-collide"};
	const auto     photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	fx.write_media_file("img/2026-12-01-1.jpg");

	CHECK_FALSE(media::list_tray_photo(fx.manifest, fx.media_root, fx.tray, photo, "Alt", "").empty());
	CHECK(read_file_bytes(fx.media_root / "img" / photo.file) == "a real file");
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
	CHECK(listed(fx.manifest.load(), photo.key) == nullptr);

	std::filesystem::remove(fx.media_root / "img" / photo.file);
	CHECK_FALSE(media::list_tray_photo(fx.manifest, fx.media_root, fx.tray, photo, "  ", "").empty());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
	CHECK(listed(fx.manifest.load(), photo.key) == nullptr);
}

TEST_CASE("list_tray_photo refuses a photo no longer in the tray")
{
	editor_fixture fx{"tray-listing-gone"};
	const auto     photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	REQUIRE(fx.tray.remove(photo.id));

	CHECK_FALSE(media::list_tray_photo(fx.manifest, fx.media_root, fx.tray, photo, "Alt", "").empty());
	CHECK(listed(fx.manifest.load(), photo.key) == nullptr);
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
}
