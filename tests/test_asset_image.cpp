#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "media/media_scanner.hpp"
#include "widgets/asset_image.hpp"

namespace
{
	std::filesystem::path make_media_dir()
	{
		const auto dir = std::filesystem::temp_directory_path() / "ntr-asset-image";
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir / "img");

		std::ofstream{dir / "img" / "logo.png"} << "fake-png";
		std::ofstream{dir / "manifest.json"} << R"({
		  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Northtown Robotics logo","width":400,"height":120}]
		})";
		return dir;
	}
} // namespace

TEST_CASE("a known asset key resolves to a media URL with its alt text")
{
	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto image = resolve_image(db, "logo.site");
	REQUIRE(image.resolved);
	REQUIRE(image.src == "/media/img/logo.png");
	REQUIRE(image.alt == "Northtown Robotics logo");
	REQUIRE(image.width == 400);
	REQUIRE(image.height == 120);
}

TEST_CASE("an unknown asset key resolves to a placeholder, never a throw")
{
	// One missing image must not take down a page.
	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto image = resolve_image(db, "logo.frc");
	REQUIRE_FALSE(image.resolved);
	REQUIRE(image.src.empty());
	// The placeholder still carries text, so the gap is announced rather than
	// silently invisible to a screen reader.
	REQUIRE_FALSE(image.alt.empty());
}

TEST_CASE("an empty asset key resolves to an unresolved image")
{
	media_db   db{":memory:"};
	const auto image = resolve_image(db, "");
	REQUIRE_FALSE(image.resolved);
}
