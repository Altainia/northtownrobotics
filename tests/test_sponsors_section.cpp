#include <algorithm>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "content/content_db.hpp"
#include "media/image_source.hpp"
#include "media/media_db.hpp"
#include "media/tray_db.hpp"
#include "temp_path.hpp"
#include "widgets/sponsors_section.hpp"

namespace
{
	// Every WText and every WAnchor href, in DOM order. Mirrors
	// tests/test_staff_section.cpp's collect_content: a single assertion
	// against the full list pins grouping, ordering, heading levels, and link
	// rendering together, rather than needing one narrow test per property.
	void collect_content(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget))
		{
			out.push_back("href=" + anchor->link().url());
		}
		else if(auto* const text = dynamic_cast<Wt::WText*>(widget))
		{
			out.push_back(text->htmlTagName() + ":" + text->text().toUTF8());
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_content(container->widget(i), out);
			}
		}
	}

	section_entry heading_section()
	{
		section_entry section;
		section.type    = "sponsors";
		section.heading = "Our Sponsors";
		return section;
	}
} // namespace

TEST_CASE(
  "sponsors render grouped by tier in order, logos resolved, links honouring NEEDS-INPUT, empty tier intact")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};

	// Logos resolve to real <img> elements (not placeholders) so the ordered
	// assertion below reflects only text/link content, not asset-resolution
	// noise that belongs to asset_image's own tests.
	media.upsert_asset({.key = "sponsor.atlas", .path = "img/atlas.png"});
	media.upsert_asset({.key = "sponsor.gene", .path = "img/gene.png"});

	const auto add_sponsor = [&db](const char* name, const char* tier, const char* url, const char* logo_key,
	                               int sort_order) {
		sponsor_entry s;
		s.name           = name;
		s.tier           = tier;
		s.url            = url;
		s.logo_asset_key = logo_key;
		s.sort_order     = sort_order;
		db.add_sponsor(s);
	};

	// Inserted out of sort order deliberately, so the assertion pins the SORT
	// applied by content_db::load_sponsors_by_tier, not insertion order.
	add_sponsor("No Logo Co", "Business", "NEEDS-INPUT: no url published for this sponsor", "", 2);
	add_sponsor("Atlas Co", "Business", "https://atlas.example.org", "sponsor.atlas", 1);
	add_sponsor("Gene Foundation", "Foundations", "", "sponsor.gene", 1);
	// Education tier deliberately has no sponsors — the empty-state case.

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");

	std::vector<std::string> got;
	collect_content(widget.get(), got);

	// An external sponsor link is marked (icon, hidden text, tooltip) inside the
	// anchor, after the name: the name is what must lead, and the marking must
	// be there. widgets/external_links.hpp owns the markup itself.
	const auto atlas =
	  std::ranges::find_if(got, [](const std::string& s) { return s.starts_with("span:Atlas Co"); });
	REQUIRE(atlas != got.end());
	CHECK(atlas->find("(opens in a new tab)") != std::string::npos);
	*atlas = "span:Atlas Co";

	REQUIRE(got == std::vector<std::string>{
	                 "h2:Our Sponsors",
	                 "h3:Business",
	                 // Atlas Co sorts before No Logo Co (sort_order 1 then 2); its
	                 // real url becomes a link, and the anchor's own text child is
	                 // the sponsor's name.
	                 "href=https://atlas.example.org",
	                 "span:Atlas Co",
	                 // A NEEDS-INPUT url is a content gap, not a real link: the
	                 // name renders as plain text instead of an anchor.
	                 "div:No Logo Co",
	                 "h3:Foundations",
	                 // An empty url is likewise not a link.
	                 "div:Gene Foundation",
	                 // Education has no sponsors, but its heading still renders.
	                 "h3:Education",
	                 "div:No sponsors listed yet.",
	               });
}

TEST_CASE("the sponsors section renders every tier heading even with no sponsors at all")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");

	std::vector<std::string> got;
	collect_content(widget.get(), got);

	REQUIRE(got == std::vector<std::string>{
	                 "h2:Our Sponsors",
	                 "h3:Business",
	                 "div:No sponsors listed yet.",
	                 "h3:Foundations",
	                 "div:No sponsors listed yet.",
	                 "h3:Education",
	                 "div:No sponsors listed yet.",
	               });
}

namespace
{
	void collect_images(Wt::WWidget* widget, std::vector<Wt::WImage*>& out)
	{
		if(auto* const image = dynamic_cast<Wt::WImage*>(widget))
		{
			out.push_back(image);
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_images(container->widget(i), out);
			}
		}
	}
} // namespace

// The plaque is what keeps a transparent logo looking the way its owner drew
// it on a dark page (resources/scss/_sections.scss); a logo added straight to
// its card would sit on whatever the active palette paints there.
TEST_CASE("every sponsor logo sits on its own plaque")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};
	media.upsert_asset({.key = "sponsor.atlas", .path = "img/atlas.png"});

	sponsor_entry with_logo;
	with_logo.name           = "Atlas Co";
	with_logo.tier           = "Business";
	with_logo.logo_asset_key = "sponsor.atlas";
	const auto with_logo_id  = db.add_sponsor(with_logo);
	media.upsert_place({.key       = {.kind = media::place_kind::sponsor, .id = with_logo_id},
	                    .image_key = "sponsor.atlas",
	                    .words     = {.alt_text = "Atlas Co logo"}});

	sponsor_entry without_logo;
	without_logo.name = "No Logo Co";
	without_logo.tier = "Business";
	db.add_sponsor(without_logo);

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");

	std::vector<Wt::WImage*> images;
	collect_images(widget.get(), images);
	REQUIRE(images.size() == 1);

	auto* const plaque = dynamic_cast<Wt::WContainerWidget*>(images.front()->parent());
	REQUIRE(plaque != nullptr);
	CHECK(plaque->hasStyleClass("sponsor-logo-plaque"));
	CHECK(plaque->count() == 1);
}

TEST_CASE("a sponsor whose logo key names nothing has no plaque, and keeps its name")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};

	sponsor_entry gone;
	gone.name           = "Gone Logo Co";
	gone.tier           = "Business";
	gone.logo_asset_key = "sponsor.gone";
	db.add_sponsor(gone);

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");

	std::vector<Wt::WWidget*>         plaques;
	std::vector<Wt::WWidget*>         names;
	std::function<void(Wt::WWidget*)> walk = [&](Wt::WWidget* w) {
		if(w->hasStyleClass("sponsor-logo-plaque"))
			plaques.push_back(w);
		if(w->hasStyleClass("sponsor-name"))
			names.push_back(w);
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(w))
		{
			for(int i = 0; i < c->count(); ++i)
				walk(c->widget(i));
		}
	};
	walk(widget.get());
	CHECK(plaques.empty());
	CHECK(names.size() == 1);
}

TEST_CASE("with no section heading, the tiers are h2")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};

	section_entry section;
	section.type      = "sponsors";
	const auto widget = make_sponsors_section(section, db, media, "https://northtownrobotics.com");

	std::vector<std::string> got;
	collect_content(widget.get(), got);
	CHECK(got.front() == "h2:Business");
}

TEST_CASE("a sponsor named with a marker is not listed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db    db{":memory:"};
	media_db      media{":memory:"};
	sponsor_entry gap;
	gap.name = "NEEDS-INPUT: name not published";
	gap.tier = "Business";
	gap.url  = "https://example.org/";
	db.add_sponsor(gap);

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");

	std::vector<std::string> got;
	collect_content(widget.get(), got);
	CHECK(std::ranges::none_of(
	  got, [](const std::string& line) { return line.find("NEEDS-INPUT") != std::string::npos; }));
	CHECK(std::ranges::none_of(got, [](const std::string& line) { return line == "href=https://example.org/"; }));
	// The tier is left with nobody, so it says so.
	CHECK(got.at(2) == "div:No sponsors listed yet.");
}

TEST_CASE("a stored sponsor address that is not a web address is drawn as the name alone")
{
	// Saved before the editor checked it: a javascript: href would run on the
	// site's origin when a visitor clicked the name, and a bare domain went to
	// the site's own 404.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};
	for(const auto* url: {"javascript:alert(1)", "acme.com"})
	{
		sponsor_entry s;
		s.name       = std::string{"Sponsor "} + url;
		s.tier       = "Business";
		s.url        = url;
		s.sort_order = 1;
		db.add_sponsor(s);
	}

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");
	std::vector<std::string> got;
	collect_content(widget.get(), got);
	for(const auto& item: got)
	{
		CHECK_FALSE(item.starts_with("href="));
	}
}


TEST_CASE("a sponsor that is Not on site is not listed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db    db{":memory:"};
	media_db      media{":memory:"};
	sponsor_entry hidden;
	hidden.name      = "Untitled sponsor";
	hidden.tier      = "Business";
	hidden.published = false;
	db.add_sponsor(hidden);

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");

	std::vector<std::string> got;
	collect_content(widget.get(), got);
	CHECK(std::ranges::none_of(
	  got, [](const std::string& line) { return line.find("Untitled sponsor") != std::string::npos; }));
	CHECK(got.at(2) == "div:No sponsors listed yet.");
}

TEST_CASE("sponsors section with an override shows the draft's name and logo")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db     db{":memory:"};
	media_db       media{":memory:"};
	media::tray_db tray{test_support::unique_temp_path("sponsors-tray").string() + ".sqlite3"};
	media.upsert_asset({.key = "sponsor.atlas", .path = "img/atlas.png"});
	media.upsert_asset({.key = "sponsor.new", .path = "img/new.png"});

	const auto add_sponsor = [&db](const char* name, const char* tier, const char* logo_key, int sort_order,
	                               bool published) {
		sponsor_entry s;
		s.name           = name;
		s.tier           = tier;
		s.logo_asset_key = logo_key;
		s.sort_order     = sort_order;
		s.published      = published;
		s.id             = db.add_sponsor(s);
		return s;
	};
	auto atlas = add_sponsor("Atlas Co", "Business", "sponsor.atlas", 1, true);
	add_sponsor("No Logo Co", "Business", "", 2, true);
	add_sponsor("Gene Foundation", "Foundations", "", 1, true);
	auto hidden = add_sponsor("Hidden Co", "Education", "", 1, false);

	// The draft renames Atlas, moves it to Foundations after Gene, and gives
	// it a logo placed with its own alt text.
	atlas.name           = "Atlas Drafted";
	atlas.tier           = "Foundations";
	atlas.sort_order     = 2;
	atlas.logo_asset_key = "sponsor.new";
	admin::draft_payload payload;
	admin::placement     logo;
	logo.where    = "sponsor-logo";
	logo.key      = "sponsor.new";
	logo.alt_text = "The drafted logo alt";
	payload.placements.push_back(logo);
	live_images  live{media};
	draft_images images{live, tray, payload, media::place_key{.kind = media::place_kind::sponsor, .id = atlas.id}};

	const auto widget = make_sponsors_section(heading_section(), db, images, "https://northtownrobotics.com", atlas);
	std::vector<std::string> got;
	collect_content(widget.get(), got);
	CHECK(got == std::vector<std::string>{
	               "h2:Our Sponsors",
	               "h3:Business",
	               "div:No Logo Co",
	               "h3:Foundations",
	               "div:Gene Foundation",
	               "div:Atlas Drafted",
	               "h3:Education",
	               "div:No sponsors listed yet.",
	             });
	std::stringstream html;
	widget->htmlText(html);
	CHECK(html.str().find("The drafted logo alt") != std::string::npos);
	CHECK(html.str().find("img/new.png") != std::string::npos);
	CHECK(html.str().find("Atlas Co logo") == std::string::npos);

	// A sponsor that is Not on site is added in its tier.
	const auto with_hidden =
	  make_sponsors_section(heading_section(), db, images, "https://northtownrobotics.com", hidden);
	got.clear();
	collect_content(with_hidden.get(), got);
	CHECK(got.back() == "div:Hidden Co");
	CHECK(std::ranges::find(got, "div:No sponsors listed yet.") == got.end());
}

TEST_CASE("two sponsors showing one logo each draw their own place's words", "[sponsors_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db     db{":memory:"};
	media_db       media{":memory:"};
	media::tray_db tray{test_support::unique_temp_path("sponsors-shared-tray").string() + ".sqlite3"};
	media.upsert_asset({.key = "sponsor.shared", .path = "img/shared.png"});

	const auto add = [&](const char* name, int sort_order) {
		sponsor_entry s;
		s.name           = name;
		s.tier           = "Business";
		s.logo_asset_key = "sponsor.shared";
		s.sort_order     = sort_order;
		s.id             = db.add_sponsor(s);
		return s;
	};
	const auto atlas    = add("Atlas Co", 1);
	const auto bolt     = add("Bolt Co", 2);
	const auto cog      = add("Cog Co", 3);
	const auto place_of = [](const sponsor_entry& s) {
		return media::place_key{.kind = media::place_kind::sponsor, .id = s.id};
	};
	media.upsert_place({.key = place_of(atlas), .image_key = "sponsor.shared", .words = {.alt_text = "Atlas Co"}});
	media.upsert_place({.key = place_of(bolt), .image_key = "sponsor.shared", .words = {.decorative = true}});
	// Cog Co's place has no words: its logo is not drawn, and its name stays.

	const auto alts = [](Wt::WWidget* root) {
		std::vector<Wt::WImage*> found;
		collect_images(root, found);
		std::vector<std::string> out;
		for(auto* const image: found)
		{
			out.push_back(image->alternateText().toUTF8());
		}
		return out;
	};

	const auto widget = make_sponsors_section(heading_section(), db, media, "https://northtownrobotics.com");
	CHECK(alts(widget.get()) == std::vector<std::string>{"Atlas Co", ""});
	std::stringstream html;
	widget->htmlText(html);
	CHECK(html.str().find("The image's old words") == std::string::npos);
	CHECK(html.str().find("Cog Co") != std::string::npos);

	// A draft of Bolt Co's logo words changes Bolt Co's card only.
	admin::draft_payload payload;
	admin::placement     logo;
	logo.where    = "sponsor-logo";
	logo.key      = "sponsor.shared";
	logo.alt_text = "Bolt Co, drafted";
	payload.placements.push_back(logo);
	live_images  live{media};
	draft_images images{live, tray, payload, place_of(bolt)};
	const auto preview = make_sponsors_section(heading_section(), db, images, "https://northtownrobotics.com", bolt);
	CHECK(alts(preview.get()) == std::vector<std::string>{"Atlas Co", "Bolt Co, drafted"});
}

TEST_CASE("a sponsor draft that changes its logo with no placement does not draw the old logo's words",
          "[sponsors_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db     db{":memory:"};
	media_db       media{":memory:"};
	media::tray_db tray{test_support::unique_temp_path("sponsors-changed-tray").string() + ".sqlite3"};
	media.upsert_asset({.key = "sponsor.old", .path = "img/old.png"});
	media.upsert_asset({.key = "sponsor.new", .path = "img/new.png"});

	sponsor_entry atlas;
	atlas.name           = "Atlas Co";
	atlas.tier           = "Business";
	atlas.logo_asset_key = "sponsor.old";
	atlas.id             = db.add_sponsor(atlas);
	const media::place_key place{.kind = media::place_kind::sponsor, .id = atlas.id};
	media.upsert_place({.key = place, .image_key = "sponsor.old", .words = {.alt_text = "The old logo's words"}});

	atlas.logo_asset_key = "sponsor.new";
	admin::draft_payload payload;
	live_images          live{media};
	draft_images         images{live, tray, payload, place};
	const auto widget = make_sponsors_section(heading_section(), db, images, "https://northtownrobotics.com", atlas);
	std::stringstream html;
	widget->htmlText(html);
	CHECK(html.str().find("The old logo's words") == std::string::npos);
	CHECK(html.str().find("img/new.png") == std::string::npos);
	CHECK(html.str().find("Atlas Co") != std::string::npos);
}

TEST_CASE("a previewed sponsor tied on order and name keeps the database's place by id", "[sponsors_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	content_db db{":memory:"};
	media_db   media{":memory:"};
	const auto add_twin = [&db](const char* url) {
		sponsor_entry s;
		s.name       = "Twin Co";
		s.tier       = "Business";
		s.url        = url;
		s.sort_order = 1;
		s.id         = db.add_sponsor(s);
		return s;
	};
	auto       first  = add_twin("https://first.example");
	const auto second = add_twin("https://second.example");
	REQUIRE(first.id < second.id);

	// The database lists them sort_order, name, id: first, then second.
	// The preview of the first, unchanged, must draw it in that place too.
	live_images images{media};
	const auto widget = make_sponsors_section(heading_section(), db, images, "https://northtownrobotics.com", first);
	std::vector<std::string> got;
	collect_content(widget.get(), got);
	std::vector<std::string> hrefs;
	std::ranges::copy_if(got, std::back_inserter(hrefs),
	                     [](const std::string& line) { return line.starts_with("href=https://"); });
	CHECK(hrefs == std::vector<std::string>{"href=https://first.example", "href=https://second.example"});
}
