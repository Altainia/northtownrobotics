#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "media/media_scanner.hpp"
#include "widgets/alumni_section.hpp"

namespace
{
	// Walk the widget tree and collect every heading, as "<tag>=<text>", in DOM
	// order. Mirrors test_schedule_section.cpp's collect_headings.
	void collect_headings(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(widget))
		{
			const auto tag = text->htmlTagName();
			if(tag.size() == 2 && tag[0] == 'h')
			{
				out.push_back(tag + "=" + text->text().toUTF8());
			}
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_headings(container->widget(i), out);
			}
		}
	}

	section_entry heading_section()
	{
		section_entry section;
		section.type    = "alumni";
		section.heading = "Team Alumni";
		return section;
	}
} // namespace

TEST_CASE("an alumni entry with published:false is omitted")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_alumni({.name = "Shown Grad", .grad_year = 2020, .team_role = "Captain", .published = true});
	db.upsert_alumni({.name = "Hidden Grad", .grad_year = 2021, .team_role = "Programmer", .published = false});

	const auto widget = make_alumni_section(heading_section(), db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	REQUIRE(headings == std::vector<std::string>{"h2=Team Alumni", "h3=Shown Grad"});
}

TEST_CASE("the alumni section renders its empty state with the heading intact")
{
	// content/pages.json ships the alumni page unpublished and with no roster
	// yet provisioned, so this is what actually renders today: a heading with
	// no cards, not an empty section.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};

	const auto widget = make_alumni_section(heading_section(), db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	REQUIRE(headings == std::vector<std::string>{"h2=Team Alumni"});
}

TEST_CASE("an alumnus whose photo key names nothing starts at the name")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_alumni({.name = "Shown Grad", .grad_year = 2020, .asset_key = "alumni.gone", .published = true});

	const auto  widget  = make_alumni_section(heading_section(), db);
	auto* const section = dynamic_cast<Wt::WContainerWidget*>(widget.get());
	REQUIRE(section != nullptr);
	auto* const grid = dynamic_cast<Wt::WContainerWidget*>(section->widget(1));
	REQUIRE(grid != nullptr);
	auto* const card = dynamic_cast<Wt::WContainerWidget*>(grid->widget(0));
	REQUIRE(card != nullptr);
	auto* const name = dynamic_cast<Wt::WText*>(card->widget(0));
	REQUIRE(name != nullptr);
	CHECK(name->text().toUTF8() == "Shown Grad");
}

TEST_CASE("with no section heading, alumni names are h2, and a marker note is not printed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_alumni({.name = "Shown Grad", .grad_year = 2020, .note = "NEEDS-INPUT: note", .published = true});
	db.upsert_alumni({.name = "NEEDS-INPUT: name", .grad_year = 2021, .published = true});

	section_entry section;
	section.type      = "alumni";
	const auto widget = make_alumni_section(section, db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	CHECK(headings == std::vector<std::string>{"h2=Shown Grad"});

	std::stringstream html;
	widget->htmlText(html);
	CHECK(html.str().find("NEEDS-INPUT") == std::string::npos);
}

TEST_CASE("an alumnus's photo is drawn with the alumnus's own words, and not at all with none", "[alumni_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_asset({.key = "alumni.group", .path = "img/group.jpg"});
	db.upsert_alumni({.name      = "Ann Grad",
	                  .grad_year = 2020,
	                  .asset_key = "alumni.group",
	                  .published = true,
	                  .words     = {.alt_text = "Ann holding the trophy"}});
	db.upsert_alumni({.name = "Bo Grad", .grad_year = 2019, .asset_key = "alumni.group", .published = true});

	const auto  widget  = make_alumni_section(heading_section(), db);
	auto* const section = dynamic_cast<Wt::WContainerWidget*>(widget.get());
	REQUIRE(section != nullptr);
	auto* const grid = dynamic_cast<Wt::WContainerWidget*>(section->widget(1));
	REQUIRE(grid != nullptr);
	REQUIRE(grid->count() == 2);

	auto* const ann = dynamic_cast<Wt::WContainerWidget*>(grid->widget(0));
	REQUIRE(ann != nullptr);
	auto* const image = dynamic_cast<Wt::WImage*>(ann->widget(0));
	REQUIRE(image != nullptr);
	CHECK(image->alternateText().toUTF8() == "Ann holding the trophy");

	// Bo's place has no words: no photo, and the card starts at the name.
	auto* const bo = dynamic_cast<Wt::WContainerWidget*>(grid->widget(1));
	REQUIRE(bo != nullptr);
	auto* const name = dynamic_cast<Wt::WText*>(bo->widget(0));
	REQUIRE(name != nullptr);
	CHECK(name->text().toUTF8() == "Bo Grad");
}

TEST_CASE("alumni in one year are drawn in their stored order", "[alumni_order]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_alumni({.name = "Zed", .grad_year = 2020, .published = true, .ordinal = 0});
	db.upsert_alumni({.name = "Amy", .grad_year = 2020, .published = true, .ordinal = 1});

	const auto widget = make_alumni_section(heading_section(), db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	REQUIRE(headings == std::vector<std::string>{"h2=Team Alumni", "h3=Zed", "h3=Amy"});
}
