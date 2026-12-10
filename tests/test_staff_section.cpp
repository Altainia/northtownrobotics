#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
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
	db.upsert_staff(
	  {.name = "Shown Coach", .role = "Head Coach", .email = "shown@example.org", .ordinal = 1, .published = true});
	db.upsert_staff({.name      = "Hidden Coach",
	                 .role      = "Assistant Coach",
	                 .email     = "hidden@example.org",
	                 .ordinal   = 2,
	                 .published = false});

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
	db.upsert_staff(
	  {.name = "A. Coach", .role = "Head Coach", .email = "coach@example.org", .ordinal = 1, .published = true});

	const auto widget = make_staff_section(heading_section(), db);

	auto* const link = find_anchor(widget.get(), "coach@example.org");
	REQUIRE(link != nullptr);
	REQUIRE(link->link().url() == "mailto:coach@example.org");
}

TEST_CASE("a staff email is a visible \"Email <name>\" link with the envelope beside it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	const std::string address = "a.very.long.address@nkcschools.org";
	media_db          db{":memory:"};
	db.upsert_staff({.name = "Ann Lee", .role = "Coach", .email = address, .ordinal = 1, .published = true});

	const auto widget = make_staff_section(heading_section(), db);

	auto* const link = find_anchor(widget.get(), address);
	REQUIRE(link != nullptr);
	CHECK(link->hasStyleClass("staff-email"));
	// A text link, not an icon-only control: no hidden name, no tooltip.
	CHECK_FALSE(link->hasStyleClass("icon-link"));

	std::stringstream out;
	link->htmlText(out);
	const auto html = out.str();
	INFO(html);
	CHECK(html.find("<svg") != std::string::npos);
	CHECK(html.find(">Email Ann Lee<") != std::string::npos);
	CHECK(html.find("visually-hidden") == std::string::npos);
	CHECK(html.find("icon-tooltip") == std::string::npos);
	// The address is the link's target, never its text: a long address in a
	// card on a narrow screen ran past the card.
	CHECK(html.find(">" + address) == std::string::npos);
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
	REQUIRE(got == std::vector<std::string>{"h2:Coaches", "h3:First Person", "div:Head Coach",
	                                        "href=mailto:a@example.org", "h3:Second Person", "div:Assistant Coach",
	                                        "href=mailto:b@example.org"});
}

namespace
{
	// The first card in the staff section's grid.
	Wt::WContainerWidget* first_card(Wt::WWidget* section)
	{
		auto* const container = dynamic_cast<Wt::WContainerWidget*>(section);
		REQUIRE(container != nullptr);
		for(int i = 0; i < container->count(); ++i)
		{
			auto* const grid = dynamic_cast<Wt::WContainerWidget*>(container->widget(i));
			if(grid != nullptr && grid->hasStyleClass("staff-grid") && grid->count() > 0)
			{
				return dynamic_cast<Wt::WContainerWidget*>(grid->widget(0));
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("a staff card shows the coach's photo before the name", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db    db{":memory:"};
	asset_entry photo;
	photo.key    = "staff.coach";
	photo.path   = "img/coach.jpg";
	photo.width  = 400;
	photo.height = 300;
	db.upsert_asset(photo);
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "Head Coach",
	                 .email     = "coach@example.org",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.coach",
	                 .words     = {.alt_text = "A coach in the shop"}});

	const auto  widget = make_staff_section(heading_section(), db);
	auto* const card   = first_card(widget.get());
	REQUIRE(card != nullptr);
	REQUIRE(card->count() >= 2);

	auto* const image = dynamic_cast<Wt::WImage*>(card->widget(0));
	REQUIRE(image != nullptr);
	CHECK(image->imageLink().url() == "/asset/img/coach.jpg");
	CHECK(image->alternateText().toUTF8() == "A coach in the shop");

	auto* const name = dynamic_cast<Wt::WText*>(card->widget(1));
	REQUIRE(name != nullptr);
	CHECK(name->htmlTagName() == "h3");
	CHECK(name->text().toUTF8() == "A. Coach");
}

TEST_CASE("every staff photo carries the frame class, whatever its shape", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_asset({.key = "staff.square", .path = "img/square.jpg", .width = 300, .height = 300});
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "Head Coach",
	                 .email     = "",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.square",
	                 .words     = {.alt_text = "A square photo"}});

	const auto  widget = make_staff_section(heading_section(), db);
	auto* const card   = first_card(widget.get());
	REQUIRE(card != nullptr);
	auto* const image = dynamic_cast<Wt::WImage*>(card->widget(0));
	REQUIRE(image != nullptr);
	// The stylesheet's 4:5 frame, cropped from the top, keys on this class.
	CHECK(image->hasStyleClass("staff-photo"));
}

TEST_CASE("a staff photo key naming nothing is treated as no key", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "Head Coach",
	                 .email     = "",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.gone"});

	const auto  widget = make_staff_section(heading_section(), db);
	auto* const card   = first_card(widget.get());
	REQUIRE(card != nullptr);
	// No photo resolves anywhere in the section, so the card starts at the
	// name, exactly as a coach with no key does.
	auto* const name = dynamic_cast<Wt::WText*>(card->widget(0));
	REQUIRE(name != nullptr);
	CHECK(name->text().toUTF8() == "A. Coach");
	for(int i = 0; i < card->count(); ++i)
	{
		CHECK_FALSE(card->widget(i)->hasStyleClass("staff-photo"));
	}
}

namespace
{
	// The n-th card in the staff section's grid.
	Wt::WContainerWidget* nth_card(Wt::WWidget* section, int n)
	{
		auto* const container = dynamic_cast<Wt::WContainerWidget*>(section);
		for(int i = 0; container != nullptr && i < container->count(); ++i)
		{
			auto* const grid = dynamic_cast<Wt::WContainerWidget*>(container->widget(i));
			if(grid != nullptr && grid->hasStyleClass("staff-grid") && grid->count() > n)
			{
				return dynamic_cast<Wt::WContainerWidget*>(grid->widget(n));
			}
		}
		return nullptr;
	}

	bool has_frame(Wt::WContainerWidget* card)
	{
		for(int i = 0; i < card->count(); ++i)
		{
			if(card->widget(i)->hasStyleClass("staff-photo-none"))
			{
				return true;
			}
		}
		return false;
	}
} // namespace

TEST_CASE("when no coach has a photo, no card holds an empty frame", "[staff_section]")
{
	// The live site today: coaches and no photos. Empty frames would be
	// blank blocks with no row of names to line up.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_staff({.name = "A. Coach", .role = "Head Coach", .email = "", .ordinal = 1, .published = true});
	db.upsert_staff({.name = "B. Coach", .role = "Mentor", .email = "", .ordinal = 2, .published = true});

	const auto widget = make_staff_section(heading_section(), db);
	for(int n = 0; n < 2; ++n)
	{
		auto* const card = nth_card(widget.get(), n);
		REQUIRE(card != nullptr);
		// Exactly as before the layout overhaul: the name first, then the role.
		REQUIRE(card->count() == 2);
		auto* const name = dynamic_cast<Wt::WText*>(card->widget(0));
		REQUIRE(name != nullptr);
		CHECK(name->htmlTagName() == "h3");
		CHECK_FALSE(has_frame(card));
	}
}

TEST_CASE("when every coach has a photo, no card holds an empty frame", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_asset({.key = "staff.a", .path = "img/a.jpg", .width = 300, .height = 300});
	db.upsert_asset({.key = "staff.b", .path = "img/b.jpg", .width = 200, .height = 500});
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "",
	                 .email     = "",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.a",
	                 .words     = {.alt_text = "Coach A"}});
	db.upsert_staff({.name      = "B. Coach",
	                 .role      = "",
	                 .email     = "",
	                 .ordinal   = 2,
	                 .published = true,
	                 .asset_key = "staff.b",
	                 .words     = {.alt_text = "Coach B"}});

	const auto widget = make_staff_section(heading_section(), db);
	for(int n = 0; n < 2; ++n)
	{
		auto* const card = nth_card(widget.get(), n);
		REQUIRE(card != nullptr);
		CHECK(dynamic_cast<Wt::WImage*>(card->widget(0)) != nullptr);
		CHECK_FALSE(has_frame(card));
	}
}

TEST_CASE("when some coaches have a photo, a coach without one holds an empty frame the size of a photo",
          "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_asset({.key = "staff.a", .path = "img/a.jpg", .width = 300, .height = 300});
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "",
	                 .email     = "",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.a",
	                 .words     = {.alt_text = "Coach A"}});
	db.upsert_staff({.name = "B. Coach", .role = "Mentor", .email = "", .ordinal = 2, .published = true});

	const auto  widget = make_staff_section(heading_section(), db);
	auto* const card   = nth_card(widget.get(), 1);
	REQUIRE(card != nullptr);
	// The frame, then the name, then the role: the frame keeps the names in
	// the row level, and is hidden from assistive technology because it shows
	// nothing. No image, and no placeholder announcing one.
	REQUIRE(card->count() == 3);
	auto* const frame = card->widget(0);
	CHECK(frame->hasStyleClass("staff-photo"));
	CHECK(frame->hasStyleClass("staff-photo-none"));
	CHECK(frame->attributeValue("aria-hidden") == "true");
	auto* const name = dynamic_cast<Wt::WText*>(card->widget(1));
	REQUIRE(name != nullptr);
	CHECK(name->text().toUTF8() == "B. Coach");
	for(int i = 0; i < card->count(); ++i)
	{
		CHECK(dynamic_cast<Wt::WImage*>(card->widget(i)) == nullptr);
	}
}

TEST_CASE("a coach whose photo does not resolve beside one whose does holds the empty frame", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_asset({.key = "staff.a", .path = "img/a.jpg", .width = 300, .height = 300});
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "",
	                 .email     = "",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.a",
	                 .words     = {.alt_text = "Coach A"}});
	db.upsert_staff(
	  {.name = "B. Coach", .role = "", .email = "", .ordinal = 2, .published = true, .asset_key = "staff.gone"});

	const auto  widget = make_staff_section(heading_section(), db);
	auto* const card   = nth_card(widget.get(), 1);
	REQUIRE(card != nullptr);
	auto* const frame = card->widget(0);
	CHECK(frame->hasStyleClass("staff-photo-none"));
	CHECK(frame->attributeValue("aria-hidden") == "true");
}

TEST_CASE("when every coach's photo key names nothing, no card holds a frame", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_staff(
	  {.name = "A. Coach", .role = "", .email = "", .ordinal = 1, .published = true, .asset_key = "staff.gone-a"});
	db.upsert_staff(
	  {.name = "B. Coach", .role = "", .email = "", .ordinal = 2, .published = true, .asset_key = "staff.gone-b"});

	const auto widget = make_staff_section(heading_section(), db);
	for(int n = 0; n < 2; ++n)
	{
		auto* const card = nth_card(widget.get(), n);
		REQUIRE(card != nullptr);
		for(int i = 0; i < card->count(); ++i)
		{
			CHECK_FALSE(card->widget(i)->hasStyleClass("staff-photo"));
		}
	}
}

TEST_CASE("with no section heading, coaches' names are h2, and a marker role is not printed", "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_staff({.name = "A. Coach", .role = "NEEDS-INPUT: role", .email = "", .ordinal = 1, .published = true});
	db.upsert_staff({.name = "NEEDS-INPUT: name", .role = "Mentor", .email = "", .ordinal = 2, .published = true});

	section_entry section;
	section.type      = "staff";
	const auto widget = make_staff_section(section, db);

	std::vector<std::string> headings;
	collect_headings(widget.get(), headings);
	CHECK(headings == std::vector<std::string>{"h2=A. Coach"});

	auto* const card = nth_card(widget.get(), 0);
	REQUIRE(card != nullptr);
	CHECK(card->count() == 1);
	CHECK(nth_card(widget.get(), 1) == nullptr);
}

TEST_CASE("a coach's photo is drawn with the coach's own words: Decorative is alt=\"\", none is no photo",
          "[staff_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	db.upsert_asset({.key = "staff.a", .path = "img/a.jpg", .width = 300, .height = 300});
	db.upsert_staff({.name      = "A. Coach",
	                 .role      = "",
	                 .email     = "",
	                 .ordinal   = 1,
	                 .published = true,
	                 .asset_key = "staff.a",
	                 .words     = {.decorative = true}});
	// The same image, undescribed for this coach: no photo, and the frame
	// that keeps the row level, as for a key naming nothing.
	db.upsert_staff(
	  {.name = "B. Coach", .role = "", .email = "", .ordinal = 2, .published = true, .asset_key = "staff.a"});

	const auto  widget = make_staff_section(heading_section(), db);
	auto* const first  = nth_card(widget.get(), 0);
	REQUIRE(first != nullptr);
	auto* const image = dynamic_cast<Wt::WImage*>(first->widget(0));
	REQUIRE(image != nullptr);
	CHECK(image->alternateText().toUTF8().empty());

	auto* const second = nth_card(widget.get(), 1);
	REQUIRE(second != nullptr);
	CHECK(second->widget(0)->hasStyleClass("staff-photo-none"));
	for(int i = 0; i < second->count(); ++i)
	{
		CHECK(dynamic_cast<Wt::WImage*>(second->widget(i)) == nullptr);
	}
}
