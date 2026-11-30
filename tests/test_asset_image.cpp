#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "media/media_scanner.hpp"
#include "widgets/asset_image.hpp"
#include "temp_path.hpp"

namespace
{
	std::filesystem::path make_media_dir()
	{
		const auto dir = test_support::unique_temp_path("ntr-asset-image");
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
	REQUIRE(image.src == "/asset/img/logo.png");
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

// The tests above cover resolve_image, which is pure data. The two below cover
// make_asset_image, which builds the actual widget: an <img> with its alt
// text for a key that resolves, and nothing for one that does not.
//
// Wt widgets cannot be constructed outside an application context; doing so
// segfaults. Wt::Test::WTestEnvironment provides that context, which is what
// makes widget-level unit testing possible here at all.

TEST_CASE("a resolved key produces an <img> carrying the manifest's alt text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto  widget = make_asset_image(db, "logo.site");
	auto* const img    = dynamic_cast<Wt::WImage*>(widget.get());

	REQUIRE(img != nullptr);
	REQUIRE(img->alternateText().toUTF8() == "Northtown Robotics logo");
	// Explicit dimensions reserve layout space and prevent content shift.
	REQUIRE(img->attributeValue("width") == "400");
	REQUIRE(img->attributeValue("height") == "120");
	REQUIRE(img->attributeValue("loading") == "lazy");
}

TEST_CASE("an unresolved key produces nothing at all")
{
	// A public page shows only what is there: no dashed frame, no announced
	// "Image not available". The admin "Missing" worklist is where the gap
	// shows, and the stderr line is what the e2e suite fails on.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	CHECK(make_asset_image(db, "logo.absent") == nullptr);
	CHECK(make_asset_image(db, "") == nullptr);
}
