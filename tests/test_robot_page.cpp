#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "admin/draft_payload.hpp"
#include "media/image_source.hpp"
#include "media/media_db.hpp"
#include "media/tray_db.hpp"
#include "pages/robot_page.hpp"
#include "temp_path.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	robot_entry dennis()
	{
		robot_entry robot;
		robot.id             = 3;
		robot.year           = 2017;
		robot.name           = "Dennis Copperbottom";
		robot.slug           = "dennis-copperbottom-2017";
		robot.hero_asset_key = "photo.2026-12-01-1";
		return robot;
	}
} // namespace

TEST_CASE("robot_page renders the hero through the image_source", "[robot_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db       media{":memory:"};
	media::tray_db tray{test_support::unique_temp_path("robot-page-tray").string() + ".sqlite3"};
	media.upsert_asset({.key = "robot.gallery", .path = "img/gallery.jpg", .alt_text = "Listed gallery alt"});

	media::tray_photo photo;
	photo.key           = "photo.2026-12-01-1";
	photo.file          = "2026-12-01-1.jpg";
	photo.original_name = "IMG_0001.jpg";
	photo.uploaded_by   = 1;
	photo.width         = 800;
	photo.height        = 600;
	REQUIRE(tray.add(photo) > 0);

	live_images live{media};

	// The live image list alone: a tray hero does not resolve, and there is
	// no gallery.
	{
		robot_page page{dennis(), live, "https://northtownrobotics.com"};
		const auto html = render(page);
		CHECK(html.find("/unlisted/tray/") == std::string::npos);
		CHECK(html.find(">Gallery<") == std::string::npos);
	}

	// A draft: the hero is the robot-hero placement's tray photo with its alt
	// text, and the gallery is the album its slug names with the draft's add.
	admin::draft_payload payload;
	admin::placement     hero;
	hero.where     = "robot-hero";
	hero.key       = "photo.2026-12-01-1";
	hero.alt_text  = "Dennis on the field";
	hero.from_tray = true;
	payload.placements.push_back(hero);
	payload.album_changes.push_back({.album = "dennis-copperbottom-2017", .key = "robot.gallery", .add = true, .caption = "In the pits"});
	draft_images draft{live, tray, payload};

	robot_page page{dennis(), draft, "https://northtownrobotics.com"};
	const auto html = render(page);
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("Dennis on the field") != std::string::npos);
	CHECK(html.find(">Gallery<") != std::string::npos);
	CHECK(html.find("/asset/img/gallery.jpg") != std::string::npos);
	CHECK(html.find("In the pits") != std::string::npos);
}
