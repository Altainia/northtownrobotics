#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "media/media_scanner.hpp"
#include "widgets/staff_section.hpp"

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

	// Depth-first search for the first anchor whose text matches, so a test can
	// assert on the mailto: link without hard-coding the widget tree shape.
	Wt::WAnchor* find_anchor(Wt::WWidget* widget, const std::string& text)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget);
		   anchor != nullptr && anchor->link().url() == "mailto:" + text)
		{
			return anchor;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_anchor(container->widget(i), text))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	section_entry heading_section()
	{
		section_entry section;
		section.type    = "staff";
		section.heading = "Coaches";
		return section;
	}

	// Every WText and every WAnchor href, in DOM order. Headings alone are not
	// enough: role and ordering are plain text, so a heading-only walk cannot
	// see them being dropped or reordered.
	void collect_content(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget))
		{
			// Not descended into: an icon link's content is markup, and the
			// envelope test above owns it.
			out.push_back("href=" + anchor->link().url());
			return;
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
} // namespace

TEST_CASE("a staff entry with published:false is omitted")
{
	// The per-person opt-out: a coach who has not consented does not appear,
	// same as an unpublished alumni entry.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_staff({.name = "Shown Coach", .role = "Head Coach", .email = "shown@example.org", .ordinal = 1, .published = true});
	db.upsert_staff(
	  {.name = "Hidden Coach", .role = "Assistant Coach", .email = "hidden@example.org", .ordinal = 2, .published = false});

	const auto widget = make_staff_section(heading_section(), db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	REQUIRE(headings == std::vector<std::string>{"h2=Coaches", "h3=Shown Coach"});

	REQUIRE(find_anchor(widget.get(), "hidden@example.org") == nullptr);
}

TEST_CASE("a staff entry's email renders as a mailto: link")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_staff({.name = "A. Coach", .role = "Head Coach", .email = "coach@example.org", .ordinal = 1, .published = true});

	const auto widget = make_staff_section(heading_section(), db);

	auto* const link = find_anchor(widget.get(), "coach@example.org");
	REQUIRE(link != nullptr);
	REQUIRE(link->link().url() == "mailto:coach@example.org");
}

TEST_CASE("a staff email is an envelope link named for the person")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	const std::string address = "a.very.long.address@nkcschools.org";
	media_db          db{":memory:"};
	db.upsert_staff({.name = "Ann Lee", .role = "Coach", .email = address, .ordinal = 1, .published = true});

	const auto widget = make_staff_section(heading_section(), db);

	auto* const link = find_anchor(widget.get(), address);
	REQUIRE(link != nullptr);
	CHECK(link->hasStyleClass("icon-link"));
	CHECK(link->hasStyleClass("staff-email"));

	const auto html = link->text().toUTF8();
	INFO(html);
	CHECK(html.find(R"(class="visually-hidden">Email Ann Lee<)") != std::string::npos);
	CHECK(html.find(R"(class="icon-tooltip" aria-hidden="true">)" + address + "<") != std::string::npos);
	CHECK(html.find("<svg") != std::string::npos);

	// The address appears exactly once, inside the tooltip: no visible text.
	std::size_t count = 0;
	for(auto at = html.find(address); at != std::string::npos; at = html.find(address, at + 1))
	{
		++count;
	}
	CHECK(count == 1);
}

TEST_CASE("the staff section renders its empty state with the heading intact")
{
	// The current media store has no staff at all when this section first
	// ships, so this is what actually renders: a heading with no cards, not an
	// empty section.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};

	const auto widget = make_staff_section(heading_section(), db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	REQUIRE(headings == std::vector<std::string>{"h2=Coaches"});
}

TEST_CASE("staff render in ordinal order, with role and a mailto link, honouring opt-out")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};

	const auto add = [&db](const char* name, const char* role, const char* email, int ordinal, bool published) {
		staff_entry s;
		s.name      = name;
		s.role      = role;
		s.email     = email;
		s.ordinal   = ordinal;
		s.published = published;
		db.upsert_staff(s);
	};

	// Inserted out of order deliberately, so the assertion pins the SORT rather
	// than insertion order.
	add("Second Person", "Assistant Coach", "b@example.org", 2, true);
	add("First Person", "Head Coach", "a@example.org", 1, true);
	add("Hidden Person", "Volunteer", "c@example.org", 3, false);

	section_entry section;
	section.type    = "staff";
	section.heading = "Coaches";

	const auto               widget = make_staff_section(section, db);
	std::vector<std::string> got;
	collect_content(widget.get(), got);

	// This single assertion pins four things at once: the role text renders, the
	// ordinal sort is applied, the email becomes a mailto link, and the
	// unpublished person is absent.
	REQUIRE(got == std::vector<std::string>{"h2:Coaches",
	                                        "h3:First Person",
	                                        "div:Head Coach",
	                                        "href=mailto:a@example.org",
	                                        "h3:Second Person",
	                                        "div:Assistant Coach",
	                                        "href=mailto:b@example.org"});
}
