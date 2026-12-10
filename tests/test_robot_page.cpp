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
	media.upsert_asset({.key = "robot.gallery", .path = "img/gallery.jpg"});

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
	payload.album_changes.push_back(
	  {.album = "dennis-copperbottom-2017", .key = "robot.gallery", .add = true, .caption = "In the pits"});
	admin::placement gallery;
	gallery.where    = "album:dennis-copperbottom-2017";
	gallery.key      = "robot.gallery";
	gallery.alt_text = "The pit crew at work";
	payload.placements.push_back(gallery);
	draft_images draft{live, tray, payload, media::place_key{.kind = media::place_kind::robot, .id = 3}};

	robot_page page{dennis(), draft, "https://northtownrobotics.com"};
	const auto html = render(page);
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("Dennis on the field") != std::string::npos);
	CHECK(html.find(">Gallery<") != std::string::npos);
	// A robot's gallery is Automatic, named by its heading.
	CHECK(html.find("data-display=\"automatic\"") != std::string::npos);
	CHECK(html.find("id=\"robot-gallery-heading\"") != std::string::npos);
	CHECK(html.find("/asset/img/gallery.jpg") != std::string::npos);
	CHECK(html.find("In the pits") != std::string::npos);
	CHECK(html.find("alt=\"The pit crew at work\"") != std::string::npos);
	CHECK(html.find("Listed gallery alt") == std::string::npos);
}

TEST_CASE("a robot's hero is drawn with the words of its place, robot:<id>", "[robot_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db media{":memory:"};
	media.upsert_asset({.key = "robot.hero", .path = "img/hero.jpg"});
	media.upsert_asset({.key = "robot.pits", .path = "img/pits.jpg"});
	media.upsert_media_item({.year      = 2017,
	                         .album     = "dennis-copperbottom-2017",
	                         .caption   = "In the pits",
	                         .asset_key = "robot.pits",
	                         .ordinal   = 1,
	                         .words     = {.alt_text = "The pit crew at work"}});
	media.upsert_media_item({.year      = 2017,
	                         .album     = "dennis-copperbottom-2017",
	                         .caption   = "Undescribed",
	                         .asset_key = "robot.hero",
	                         .ordinal   = 2});
	live_images live{media};

	auto robot           = dennis();
	robot.hero_asset_key = "robot.hero";

	// No words for robot:3 yet: no hero, nothing announced. The undescribed
	// album photo is not drawn either, caption and all.
	{
		robot_page page{robot, live, "https://northtownrobotics.com"};
		const auto html = render(page);
		CHECK(html.find("/asset/img/hero.jpg") == std::string::npos);
		CHECK(html.find("The image's old words") == std::string::npos);
		CHECK(html.find("alt=\"The pit crew at work\"") != std::string::npos);
		CHECK(html.find("Undescribed") == std::string::npos);
	}

	// Another robot's place is not this one's.
	media.upsert_place({.key       = {.kind = media::place_kind::robot, .id = 4},
	                    .image_key = "robot.hero",
	                    .words     = {.alt_text = "Robot four"}});
	media.upsert_place({.key       = {.kind = media::place_kind::robot, .id = 3},
	                    .image_key = "robot.hero",
	                    .words     = {.alt_text = "Dennis lifting a cube"}});
	robot_page page{robot, live, "https://northtownrobotics.com"};
	const auto html = render(page);
	CHECK(html.find("alt=\"Dennis lifting a cube\"") != std::string::npos);
	CHECK(html.find("Robot four") == std::string::npos);
}
