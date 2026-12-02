#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WImage.h>

#include <catch2/catch_test_macros.hpp>
#include <iostream>
#include <sstream>

#include "admin/draft_payload.hpp"
#include "media/image_source.hpp"
#include "media/media_db.hpp"
#include "media/tray_db.hpp"
#include "temp_path.hpp"
#include "widgets/asset_image.hpp"

namespace
{
	struct stores
	{
		media_db       media{":memory:"};
		media::tray_db tray{test_support::unique_temp_path("image-source-tray").string() + ".sqlite3"};

		stores()
		{
			media.upsert_asset({.key = "logo.site", .path = "img/logo.png", .alt_text = "The listed alt", .credit = "Listed credit", .width = 400, .height = 120});
			media::tray_photo p;
			p.key           = "photo.2026-12-01-1";
			p.file          = "2026-12-01-1.jpg";
			p.original_name = "IMG_0001.jpg";
			p.uploaded_by   = 1;
			p.width         = 800;
			p.height        = 600;
			REQUIRE(tray.add(p) > 0);
		}
	};

	admin::placement place(std::string where, std::string key, std::string alt, bool from_tray)
	{
		admin::placement out;
		out.where     = std::move(where);
		out.key       = std::move(key);
		out.alt_text  = std::move(alt);
		out.from_tray = from_tray;
		return out;
	}

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("live_images resolves a listed key to its media URL, as resolve_image always has", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	const auto image = resolve_image(live, "logo.site");
	REQUIRE(image.resolved);
	CHECK(image.src == "/asset/img/logo.png");
	CHECK(image.alt == "The listed alt");
	CHECK(image.width == 400);

	// The tray is invisible to the live site.
	CHECK_FALSE(resolve_image(live, "photo.2026-12-01-1").resolved);
}

TEST_CASE("draft_images resolves a tray key to /unlisted/tray/<file> with the placement's alt text", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "photo.2026-12-01-1", "Two students at the lathe", true));
	draft_images draft{live, s.tray, payload};
	draft.begin_section(4);

	const auto image = resolve_image(draft, "photo.2026-12-01-1");
	REQUIRE(image.resolved);
	CHECK(image.src == "/unlisted/tray/2026-12-01-1.jpg");
	CHECK(image.alt == "Two students at the lathe");
	CHECK(image.width == 800);
	CHECK(image.height == 600);

	// The widget the renderers draw, with no session id in the address.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	const auto                 widget = make_asset_image(draft, "photo.2026-12-01-1");
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("wtd=") == std::string::npos);
	CHECK(html.find("Two students at the lathe") != std::string::npos);
}

TEST_CASE("a tray key no placement names is unresolved in a draft, and logged", "[image_source]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	stores               s;
	live_images          live{s.media};
	admin::draft_payload payload;
	draft_images         draft{live, s.tray, payload};

	CHECK_FALSE(resolve_image(draft, "photo.2026-12-01-1").resolved);

	std::stringstream captured;
	auto* const       old    = std::cerr.rdbuf(captured.rdbuf());
	const auto        widget = make_asset_image(draft, "photo.2026-12-01-1");
	std::cerr.rdbuf(old);
	CHECK(widget == nullptr);
	CHECK(captured.str().find("media: unresolved asset key 'photo.2026-12-01-1'") != std::string::npos);
}

TEST_CASE("a listed key with a placement uses the placement's alt text", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	auto                 p = place("section:4", "logo.site", "The drafted alt", false);
	p.credit               = "Drafted credit";
	payload.placements.push_back(p);
	draft_images draft{live, s.tray, payload};
	draft.begin_section(4);

	const auto image = resolve_image(draft, "logo.site");
	REQUIRE(image.resolved);
	CHECK(image.src == "/asset/img/logo.png");
	CHECK(image.alt == "The drafted alt");
	CHECK(draft.find_asset("logo.site")->credit == "Drafted credit");
}

TEST_CASE("the placement for the section being rendered wins over another of the same key", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "logo.site", "Alt for four", false));
	payload.placements.push_back(place("section:new-2", "logo.site", "Alt for a new section", false));
	draft_images draft{live, s.tray, payload};

	draft.begin_section(-2);
	CHECK(resolve_image(draft, "logo.site").alt == "Alt for a new section");
	draft.begin_section(4);
	CHECK(resolve_image(draft, "logo.site").alt == "Alt for four");
}

TEST_CASE("a placement's alt text applies only where it was placed", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "logo.site", "Alt for four", false));
	payload.placements.push_back(place("section:4", "photo.2026-12-01-1", "Tray alt", true));
	// The one spelling of a new section is section:new-<n>; a negative id is
	// not another.
	payload.placements.push_back(place("section:-2", "logo.site", "Not a spelling", false));
	draft_images draft{live, s.tray, payload};

	// A section the draft placed nothing in keeps the image list's alt text,
	// never another section's placement.
	draft.begin_section(9);
	CHECK(resolve_image(draft, "logo.site").alt == "The listed alt");
	draft.begin_section(-2);
	CHECK(resolve_image(draft, "logo.site").alt == "The listed alt");
	// Outside any section, likewise.
	draft_images outside{live, s.tray, payload};
	CHECK(resolve_image(outside, "logo.site").alt == "The listed alt");
	// And a tray photo placed in section 4 is not drawn in section 9.
	draft.begin_section(9);
	CHECK_FALSE(resolve_image(draft, "photo.2026-12-01-1").resolved);
}

TEST_CASE("an album placement applies to that album's photos", "[image_source]")
{
	stores s;
	s.media.upsert_asset({.key = "album.a", .path = "img/a.jpg", .alt_text = "Listed A"});
	s.media.upsert_media_item({.year = 2025, .album = "2025", .caption = "First", .asset_key = "album.a", .ordinal = 1});
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("album:2025", "album.a", "Drafted A", false));
	draft_images draft{live, s.tray, payload};

	draft.begin_section(3);
	REQUIRE(draft.load_album("2025").size() == 1);
	CHECK(resolve_image(draft, "album.a").alt == "Drafted A");
	// Another gallery's section, another album: the listed text.
	draft.begin_section(5);
	draft.load_album("other");
	CHECK(resolve_image(draft, "album.a").alt == "Listed A");
}

TEST_CASE("a key with no placement falls through", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "photo.2026-12-01-1", "Tray alt", true));
	draft_images draft{live, s.tray, payload};

	const auto image = resolve_image(draft, "logo.site");
	REQUIRE(image.resolved);
	CHECK(image.src == "/asset/img/logo.png");
	CHECK(image.alt == "The listed alt");
	CHECK_FALSE(resolve_image(draft, "nothing.here").resolved);
}

TEST_CASE("load_album applies adds and removes", "[image_source]")
{
	stores s;
	s.media.upsert_asset({.key = "album.a", .path = "img/a.jpg", .alt_text = "A"});
	s.media.upsert_asset({.key = "album.b", .path = "img/b.jpg", .alt_text = "B"});
	s.media.upsert_asset({.key = "album.c", .path = "img/c.jpg", .alt_text = "C"});
	s.media.upsert_media_item({.year = 2025, .album = "2025", .caption = "First", .asset_key = "album.a", .ordinal = 1});
	s.media.upsert_media_item({.year = 2025, .album = "2025", .caption = "Second", .asset_key = "album.b", .ordinal = 2});
	s.media.upsert_media_item({.year = 2025, .album = "other", .caption = "Elsewhere", .asset_key = "album.c", .ordinal = 1});
	live_images live{s.media};

	admin::draft_payload payload;
	payload.album_changes.push_back({.album = "2025", .key = "album.a", .add = false, .caption = ""});
	payload.album_changes.push_back({.album = "2025", .key = "photo.2026-12-01-1", .add = true, .caption = "From the tray"});
	payload.album_changes.push_back({.album = "2025", .key = "album.c", .add = true, .caption = "Also here"});
	// Another album's removal leaves this one alone.
	payload.album_changes.push_back({.album = "other", .key = "album.b", .add = false, .caption = ""});
	draft_images draft{live, s.tray, payload};

	const auto album = draft.load_album("2025");
	REQUIRE(album.size() == 3);
	CHECK(album[0].asset_key == "album.b");
	CHECK(album[0].caption == "Second");
	CHECK(album[1].asset_key == "photo.2026-12-01-1");
	CHECK(album[1].caption == "From the tray");
	CHECK(album[2].asset_key == "album.c");
	CHECK(album[1].ordinal > album[0].ordinal);
	CHECK(album[2].ordinal > album[1].ordinal);
	CHECK(album[1].album == "2025");

	// The tray photo an album change adds resolves through the tray.
	const auto image = resolve_image(draft, "photo.2026-12-01-1");
	REQUIRE(image.resolved);
	CHECK(image.src == "/unlisted/tray/2026-12-01-1.jpg");

	// The live album is untouched.
	CHECK(live.load_album("2025").size() == 2);
	CHECK(draft.load_album("other").size() == 1);
}

TEST_CASE("draft_images gives a robot-hero placement's alt text", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("robot-hero", "photo.2026-12-01-1", "The robot on the field", true));
	draft_images draft{live, s.tray, payload};

	// Before begin_item, the placement is nowhere: the tray photo is unresolved.
	CHECK_FALSE(draft.find_asset("photo.2026-12-01-1").has_value());

	draft.begin_item("robot-hero");
	const auto image = resolve_image(draft, "photo.2026-12-01-1");
	REQUIRE(image.resolved);
	CHECK(image.src == "/unlisted/tray/2026-12-01-1.jpg");
	CHECK(image.alt == "The robot on the field");

	// Another item, a section, or the gallery album the robot page loads
	// after its hero: not where it was placed.
	draft.begin_item("sponsor-logo");
	CHECK_FALSE(draft.find_asset("photo.2026-12-01-1").has_value());
	draft.begin_section(4);
	CHECK_FALSE(draft.find_asset("photo.2026-12-01-1").has_value());
	draft.begin_item("robot-hero");
	draft.load_album("a-robot");
	CHECK_FALSE(draft.find_asset("photo.2026-12-01-1").has_value());
}

TEST_CASE("draft_images gives a sponsor-logo placement's alt text", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("sponsor-logo", "logo.site", "The drafted logo alt", false));
	draft_images draft{live, s.tray, payload};

	draft.begin_item("sponsor-logo");
	CHECK(resolve_image(draft, "logo.site").alt == "The drafted logo alt");
	draft.begin_item("robot-hero");
	CHECK(resolve_image(draft, "logo.site").alt == "The listed alt");
}

TEST_CASE("withholding_images passes begin_item to its base", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("sponsor-logo", "logo.site", "The drafted logo alt", false));
	draft_images       draft{live, s.tray, payload};
	withholding_images shown{draft, {"logo.site"}, "Withheld"};

	shown.begin_item("sponsor-logo");
	CHECK(resolve_image(shown, "logo.site").alt == "The drafted logo alt");
}
