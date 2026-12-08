#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>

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

namespace
{
	const media::place_words described{.alt_text = "The place's own words", .credit = {}, .decorative = false};

	std::string captured_stderr(const std::function<void()>& run)
	{
		std::stringstream captured;
		auto* const       old = std::cerr.rdbuf(captured.rdbuf());
		run();
		std::cerr.rdbuf(old);
		return captured.str();
	}
} // namespace

TEST_CASE("a known asset key resolves to a media URL with the place's words, never the image's")
{
	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	const auto image = resolve_image(live, "logo.site", described);
	REQUIRE(image.resolved);
	REQUIRE(image.src == "/asset/img/logo.png");
	REQUIRE(image.alt == "The place's own words");
	REQUIRE(image.width == 400);
	REQUIRE(image.height == 120);
}

TEST_CASE("an unknown asset key resolves to a placeholder, never a throw")
{
	// One missing image must not take down a page.
	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	const auto image = resolve_image(live, "logo.frc", described);
	REQUIRE_FALSE(image.resolved);
	REQUIRE(image.src.empty());
}

TEST_CASE("an empty asset key resolves to an unresolved image")
{
	media_db    db{":memory:"};
	live_images live{db};
	const auto  image = resolve_image(live, "", described);
	REQUIRE_FALSE(image.resolved);
}

TEST_CASE("an undescribed place does not resolve, whatever its image")
{
	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	CHECK_FALSE(resolve_image(live, "logo.site", std::nullopt).resolved);
	CHECK_FALSE(resolve_image(live, "logo.site", media::place_words{.alt_text = "   "}).resolved);
}

// The tests above cover resolve_image, which is pure data. The ones below
// cover make_asset_image, which builds the actual widget: an <img> with the
// place's alt text for a key that resolves, and nothing for one that does
// not.
//
// Wt widgets cannot be constructed outside an application context; doing so
// segfaults. Wt::Test::WTestEnvironment provides that context, which is what
// makes widget-level unit testing possible here at all.

TEST_CASE("a resolved key produces an <img> carrying the place's alt text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	const auto  widget = make_asset_image(live, "logo.site", described);
	auto* const img    = dynamic_cast<Wt::WImage*>(widget.get());

	REQUIRE(img != nullptr);
	REQUIRE(img->alternateText().toUTF8() == "The place's own words");
	// Explicit dimensions reserve layout space and prevent content shift.
	REQUIRE(img->attributeValue("width") == "400");
	REQUIRE(img->attributeValue("height") == "120");
	REQUIRE(img->attributeValue("loading") == "lazy");
}

TEST_CASE("a Decorative place draws its image with alt=\"\"")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	// Any alt text left over beside the tick is not read.
	const auto  widget = make_asset_image(live, "logo.site", media::place_words{.alt_text = "Leftover", .decorative = true});
	auto* const img    = dynamic_cast<Wt::WImage*>(widget.get());
	REQUIRE(img != nullptr);
	CHECK(img->alternateText().toUTF8().empty());
	std::stringstream html;
	img->htmlText(html);
	CHECK(html.str().find("alt=\"\"") != std::string::npos);
}

TEST_CASE("an undescribed place draws nothing and logs nothing")
{
	// Not an unresolved key: the image is there, and the e2e gate's line is
	// for a key that names nothing. The Missing descriptions worklist is
	// where the team sees this gap.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	const auto log = captured_stderr([&] {
		CHECK(make_asset_image(live, "logo.site", std::nullopt) == nullptr);
		CHECK(make_asset_image(live, "logo.site", media::place_words{}) == nullptr);
	});
	CHECK(log.find("media: unresolved asset key") == std::string::npos);
}

TEST_CASE("an unresolved key produces nothing at all, and is logged")
{
	// A public page shows only what is there: no dashed frame, no announced
	// "Image not available". The admin "Missing" worklist is where the gap
	// shows, and the stderr line is what the e2e suite fails on.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());
	live_images live{db};

	const auto log = captured_stderr([&] {
		CHECK(make_asset_image(live, "logo.absent", described) == nullptr);
		CHECK(make_asset_image(live, "", described) == nullptr);
	});
	CHECK(log.find("media: unresolved asset key 'logo.absent'") != std::string::npos);
}
