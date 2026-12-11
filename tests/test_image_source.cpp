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
	const media::place_words listed_words{.alt_text   = "The listed words",
	                                      .credit     = "Listed credit",
	                                      .decorative = false};

	media::place_key section(long long id)
	{
		return {.kind = media::place_kind::section, .id = id};
	}

	struct stores
	{
		media_db       media{":memory:"};
		media::tray_db tray{test_support::unique_temp_path("image-source-tray").string() + ".sqlite3"};

		stores()
		{
			media.upsert_asset({.key = "logo.site", .path = "img/logo.png", .width = 400, .height = 120});
			media::tray_photo p;
			p.key           = "photo.2026-12-01-1";
			p.file          = "2026-12-01-1.jpg";
			p.original_name = "IMG_0001.jpg";
			p.uploaded_by   = 1;
			p.width         = 800;
			p.height        = 600;
			REQUIRE(tray.add(p) > 0);
			// Section 9 shows the same image live, with its own words.
			media.upsert_place({.key = section(9), .image_key = "logo.site", .words = listed_words});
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

TEST_CASE("live_images resolves a listed key to its media URL", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	const auto image = resolve_image(live, "logo.site", listed_words);
	REQUIRE(image.resolved);
	CHECK(image.src == "/asset/img/logo.png");
	CHECK(image.alt == "The listed words");
	CHECK(image.width == 400);

	// The tray is invisible to the live site.
	CHECK_FALSE(resolve_image(live, "photo.2026-12-01-1", listed_words).resolved);
}

TEST_CASE("live_images gives a place the image list's words for it, and nothing for a place with none",
          "[image_source]")
{
	stores      s;
	live_images live{s.media};

	CHECK(live.words_for(section(9), "logo.site") == listed_words);
	CHECK_FALSE(live.words_for(section(4), "logo.site").has_value());
	CHECK_FALSE(live.words_for({.kind = media::place_kind::robot, .id = 9}, "logo.site").has_value());
}

TEST_CASE("draft_images resolves a tray key to /unlisted/tray/<file> with the placement's words", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "photo.2026-12-01-1", "Two students at the lathe", true));
	draft_images draft{live, s.tray, payload};
	draft.begin_section(4);

	const auto words = draft.words_for(section(4), "photo.2026-12-01-1");
	REQUIRE(words.has_value());
	CHECK(words->alt_text == "Two students at the lathe");
	const auto image = resolve_image(draft, "photo.2026-12-01-1", words);
	REQUIRE(image.resolved);
	CHECK(image.src == "/unlisted/tray/2026-12-01-1.jpg");
	CHECK(image.alt == "Two students at the lathe");
	CHECK(image.width == 800);
	CHECK(image.height == 600);

	// The widget the renderers draw, with no session id in the address.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	const auto                 widget = make_asset_image(draft, "photo.2026-12-01-1", words);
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

	CHECK_FALSE(resolve_image(draft, "photo.2026-12-01-1", listed_words).resolved);

	std::stringstream captured;
	auto* const       old    = std::cerr.rdbuf(captured.rdbuf());
	const auto        widget = make_asset_image(draft, "photo.2026-12-01-1", listed_words);
	std::cerr.rdbuf(old);
	CHECK(widget == nullptr);
	CHECK(captured.str().find("media: unresolved asset key 'photo.2026-12-01-1'") != std::string::npos);
}

TEST_CASE("a draft's placement changes one section's words and leaves another using the same image alone",
          "[image_source]")
{
	stores      s;
	live_images live{s.media};
	s.media.upsert_place(
	  {.key = section(4), .image_key = "logo.site", .words = {.alt_text = "Live words for four"}});

	admin::draft_payload payload;
	auto                 p = place("section:4", "logo.site", "The drafted words", false);
	p.credit               = "Drafted credit";
	payload.placements.push_back(p);
	draft_images draft{live, s.tray, payload};

	const auto four = draft.words_for(section(4), "logo.site");
	REQUIRE(four.has_value());
	CHECK(four->alt_text == "The drafted words");
	CHECK(four->credit == "Drafted credit");
	CHECK_FALSE(four->decorative);
	// Section 9 shows the same image: its own live words, not the draft's.
	CHECK(draft.words_for(section(9), "logo.site") == listed_words);

	// The image itself carries no words a renderer reads.
	draft.begin_section(4);
	CHECK(resolve_image(draft, "logo.site", draft.words_for(section(4), "logo.site")).alt == "The drafted words");
	draft.begin_section(9);
	CHECK(resolve_image(draft, "logo.site", draft.words_for(section(9), "logo.site")).alt == "The listed words");
}

TEST_CASE("a Decorative placement previews as decorative, with no alt text", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	auto                 p = place("section:4", "logo.site", "", false);
	p.decorative           = true;
	payload.placements.push_back(p);
	draft_images draft{live, s.tray, payload};

	const auto words = draft.words_for(section(4), "logo.site");
	REQUIRE(words.has_value());
	CHECK(words->decorative);
	CHECK(words->described());
	draft.begin_section(4);
	const auto drawn = resolve_image(draft, "logo.site", words);
	CHECK(drawn.resolved);
	CHECK(drawn.alt.empty());
}

TEST_CASE("a new section's words are its section:new-<n> placement's", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "logo.site", "Words for four", false));
	payload.placements.push_back(place("section:new-2", "logo.site", "Words for a new section", false));
	// The one spelling of a new section is section:new-<n>; a negative id is
	// not another.
	payload.placements.push_back(place("section:-3", "logo.site", "Not a spelling", false));
	draft_images draft{live, s.tray, payload};

	CHECK(draft.words_for(section(-2), "logo.site")->alt_text == "Words for a new section");
	CHECK(draft.words_for(section(4), "logo.site")->alt_text == "Words for four");
	// A section the draft placed nothing in has the live words, or none.
	CHECK_FALSE(draft.words_for(section(-3), "logo.site").has_value());
	CHECK_FALSE(draft.words_for(section(5), "logo.site").has_value());
}

TEST_CASE("a tray photo placed in one section does not resolve in another", "[image_source]")
{
	stores      s;
	live_images live{s.media};

	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "photo.2026-12-01-1", "Tray words", true));
	draft_images draft{live, s.tray, payload};

	draft.begin_section(9);
	CHECK_FALSE(draft.find_asset("photo.2026-12-01-1").has_value());
	draft.begin_section(4);
	CHECK(draft.find_asset("photo.2026-12-01-1").has_value());
}

TEST_CASE("load_album draws the album as its state merges, in order, numbered 1..n", "[image_source]")
{
	stores s;
	s.media.upsert_asset({.key = "album.a", .path = "img/a.jpg"});
	s.media.upsert_asset({.key = "album.b", .path = "img/b.jpg"});
	s.media.upsert_asset({.key = "album.c", .path = "img/c.jpg"});
	s.media.upsert_media_item(
	  {.year = 2025, .album = "2025", .caption = "First", .asset_key = "album.a", .ordinal = 1});
	s.media.upsert_media_item({.year      = 2025,
	                           .album     = "2025",
	                           .caption   = "Second",
	                           .asset_key = "album.b",
	                           .ordinal   = 2,
	                           .words     = {.alt_text = "B as filed"}});
	s.media.upsert_media_item(
	  {.year = 2025, .album = "other", .caption = "Elsewhere", .asset_key = "album.c", .ordinal = 1});
	live_images live{s.media};

	const admin::album_photo a{.key = "album.a", .caption = "First", .words = {}};
	const admin::album_photo b{.key = "album.b", .caption = "Second", .words = {.alt_text = "B as filed"}};
	admin::draft_payload     payload;
	// a removed; a tray photo, a listed photo and a key nothing holds added.
	payload.album_states = {
	  admin::album_state{.album  = "2025",
	                     .base   = {a, b},
	                     .photos = {b,
	                                {.key     = "photo.2026-12-01-1",
	                                 .caption = "From the tray",
	                                 .words   = {.alt_text = "Students at the lathe", .credit = "Sam"}},
	                                {.key = "nothing.holds.it", .caption = "Gone", .words = {.alt_text = "Gone"}},
	                                {.key = "album.c", .caption = "Also here", .words = {}}}}};
	draft_images draft{live, s.tray, payload};

	const auto album = draft.load_album("2025");
	REQUIRE(album.size() == 3);
	CHECK(album[0].asset_key == "album.b");
	CHECK(album[0].caption == "Second");
	CHECK(album[0].words.alt_text == "B as filed");
	CHECK(album[0].year == 2025);
	CHECK(album[1].asset_key == "photo.2026-12-01-1");
	CHECK(album[1].caption == "From the tray");
	CHECK(album[1].words.alt_text == "Students at the lathe");
	CHECK(album[1].words.credit == "Sam");
	CHECK(album[2].asset_key == "album.c");
	CHECK_FALSE(album[2].words.described());
	for(std::size_t i = 0; i < album.size(); ++i)
	{
		CHECK(album[i].ordinal == static_cast<int>(i) + 1);
		CHECK(album[i].album == "2025");
	}

	// The tray photo an album state adds resolves through the tray.
	const auto image = resolve_image(draft, "photo.2026-12-01-1", album[1].words);
	REQUIRE(image.resolved);
	CHECK(image.src == "/unlisted/tray/2026-12-01-1.jpg");
	CHECK(image.alt == "Students at the lathe");

	// The live album is untouched, and an album with no state is the live
	// one.
	CHECK(live.load_album("2025").size() == 2);
	REQUIRE(draft.load_album("other").size() == 1);
	CHECK(draft.load_album("other").front().caption == "Elsewhere");
}

TEST_CASE("draft_images gives the drafted robot's hero its robot-hero placement's words", "[image_source]")
{
	stores                 s;
	live_images            live{s.media};
	const media::place_key dennis{.kind = media::place_kind::robot, .id = 3};
	const media::place_key other{.kind = media::place_kind::robot, .id = 4};
	s.media.upsert_place({.key = other, .image_key = "logo.site", .words = {.alt_text = "Another robot"}});

	admin::draft_payload payload;
	payload.placements.push_back(place("robot-hero", "photo.2026-12-01-1", "The robot on the field", true));
	draft_images draft{live, s.tray, payload, dennis};

	// Before begin_item, the placement is nowhere: the tray photo is unresolved.
	CHECK_FALSE(draft.find_asset("photo.2026-12-01-1").has_value());

	draft.begin_item("robot-hero");
	const auto words = draft.words_for(dennis, "photo.2026-12-01-1");
	REQUIRE(words.has_value());
	CHECK(words->alt_text == "The robot on the field");
	const auto image = resolve_image(draft, "photo.2026-12-01-1", words);
	REQUIRE(image.resolved);
	CHECK(image.src == "/unlisted/tray/2026-12-01-1.jpg");
	CHECK(image.alt == "The robot on the field");
	// Another robot's place is its own.
	CHECK(draft.words_for(other, "logo.site")->alt_text == "Another robot");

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

TEST_CASE("draft_images gives only the drafted sponsor's logo its sponsor-logo placement's words",
          "[image_source]")
{
	stores                 s;
	live_images            live{s.media};
	const media::place_key drafted{.kind = media::place_kind::sponsor, .id = 7};
	const media::place_key other{.kind = media::place_kind::sponsor, .id = 8};
	s.media.upsert_place({.key = drafted, .image_key = "logo.site", .words = {.alt_text = "Live logo words"}});
	s.media.upsert_place({.key = other, .image_key = "logo.site", .words = {.alt_text = "Another sponsor's logo"}});

	admin::draft_payload payload;
	payload.placements.push_back(place("sponsor-logo", "logo.site", "The drafted logo words", false));
	draft_images draft{live, s.tray, payload, drafted};

	CHECK(draft.words_for(drafted, "logo.site")->alt_text == "The drafted logo words");
	// Another card showing the same logo keeps its own words: one place, one
	// set of words.
	CHECK(draft.words_for(other, "logo.site")->alt_text == "Another sponsor's logo");
	// No drafted item named: no item placement applies.
	draft_images page_draft{live, s.tray, payload};
	CHECK(page_draft.words_for(drafted, "logo.site")->alt_text == "Live logo words");
}

TEST_CASE("withholding_images forwards a place's words, and a withheld image is words with no picture",
          "[image_source]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	stores s;
	s.media.upsert_asset({.key = "staff.rivera", .path = "img/staff.png"});
	s.media.upsert_media_item({.year      = 2025,
	                           .album     = "2025",
	                           .caption   = "Coach Rivera",
	                           .asset_key = "staff.rivera",
	                           .ordinal   = 1,
	                           .words     = {.alt_text = "Coach Rivera smiling"}});
	live_images        live{s.media};
	withholding_images shown{live, {"logo.site"}, "An image a coach set here."};

	CHECK(shown.words_for(section(9), "logo.site") == listed_words);

	// A withheld image's album row loses its words with its caption.
	const auto album = shown.load_album("2025");
	REQUIRE(album.size() == 1);
	CHECK(album[0].caption.empty());
	CHECK_FALSE(album[0].words.described());

	// Drawn as the stand-in whatever words the place has, and no alt text.
	for(const auto& words:
	    {std::optional<media::place_words>{}, std::optional{media::place_words{.alt_text = "Coach Rivera smiling"}}})
	{
		const auto widget = make_asset_image(shown, "staff.rivera", words);
		REQUIRE(widget != nullptr);
		const auto html = render(*widget);
		CHECK(html.find("An image a coach set here.") != std::string::npos);
		CHECK(html.find("Coach Rivera") == std::string::npos);
		CHECK(html.find("<img") == std::string::npos);
	}
}

TEST_CASE("withholding_images passes begin_item and words_for to its base", "[image_source]")
{
	stores                 s;
	live_images            live{s.media};
	const media::place_key drafted{.kind = media::place_kind::sponsor, .id = 7};

	admin::draft_payload payload;
	payload.placements.push_back(place("sponsor-logo", "logo.site", "The drafted logo words", false));
	draft_images       draft{live, s.tray, payload, drafted};
	withholding_images shown{draft, {"logo.site"}, "Withheld"};

	shown.begin_item("sponsor-logo");
	CHECK(resolve_image(shown, "logo.site", shown.words_for(drafted, "logo.site")).alt == "The drafted logo words");
}

TEST_CASE("a place's words are only for the image they were written for", "[image_source][stale]")
{
	stores      s;
	live_images live{s.media};

	// Section 9's words were written for logo.site; shown another image, it
	// has none (a History revert, a re-point, a changed image).
	CHECK(live.words_for(section(9), "logo.site") == listed_words);
	CHECK_FALSE(live.words_for(section(9), "photo.2026-12-01-1").has_value());

	// A draft's placement is likewise only for the image it names.
	admin::draft_payload payload;
	payload.placements.push_back(place("section:4", "photo.2026-12-01-1", "Tray words", true));
	draft_images draft{live, s.tray, payload};
	CHECK(draft.words_for(section(4), "photo.2026-12-01-1")->alt_text == "Tray words");
	CHECK_FALSE(draft.words_for(section(4), "logo.site").has_value());
	// And a placement for another image never hides the live words of the
	// one shown.
	payload.placements.push_back(place("section:9", "photo.2026-12-01-1", "Stale", true));
	draft_images stale{live, s.tray, payload};
	CHECK(stale.words_for(section(9), "logo.site") == listed_words);
}

TEST_CASE("a sponsor draft that changes its logo with no placement does not show the old logo's words",
          "[image_source][stale]")
{
	stores      s;
	live_images live{s.media};
	s.media.upsert_asset({.key = "logo.new", .path = "img/new.png"});
	const media::place_key drafted{.kind = media::place_kind::sponsor, .id = 7};
	s.media.upsert_place({.key = drafted, .image_key = "logo.site", .words = {.alt_text = "The old logo's words"}});

	admin::draft_payload payload;
	draft_images         draft{live, s.tray, payload, drafted};
	CHECK_FALSE(draft.words_for(drafted, "logo.new").has_value());
	CHECK(draft.words_for(drafted, "logo.site")->alt_text == "The old logo's words");
}
