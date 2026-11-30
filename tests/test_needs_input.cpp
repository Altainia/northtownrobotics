#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <unistd.h>

#include "admin/content_export.hpp"
#include "admin/needs_input.hpp"
#include "content/needs_input.hpp"
#include "content/content_db.hpp"

// admin::find_needs_input: where each NEEDS-INPUT marker is, for the
// overview's Needs input page, counted over exactly the text an export
// writes, so its total is the number README.md's grep is checked against.
namespace
{
	struct content_fixture
	{
		std::filesystem::path path{std::filesystem::temp_directory_path() /
		                           ("needs-input-" + std::to_string(::getpid()) + ".sqlite3")};
		content_db            content{path.string()};

		~content_fixture()
		{
			std::error_code ec;
			std::filesystem::remove(path, ec);
		}

		long long add_page(const std::string& slug, const std::string& title, const std::string& meta, bool published)
		{
			page_entry page;
			page.slug             = slug;
			page.title            = title;
			page.nav_label        = title;
			page.meta_description = meta;
			page.published        = published;
			return content.add_page(page);
		}

		void add_section(long long page_id, int ordinal, const std::string& body)
		{
			section_entry section;
			section.page_id = page_id;
			section.ordinal = ordinal;
			section.type    = "text";
			section.body    = body;
			content.add_section(section);
		}
	};

	// The markers in an export, file by file, the way the overview counted
	// them before this list existed.
	int markers_in_export(content_db& content)
	{
		int total = 0;
		for(const auto& file: admin::serialise_content(content).files)
		{
			total += admin::count_needs_input(file.text);
		}
		return total;
	}
} // namespace

TEST_CASE("count_needs_input counts occurrences, not lines", "[needs_input]")
{
	CHECK(admin::count_needs_input("") == 0);
	CHECK(admin::count_needs_input("nothing owed") == 0);
	CHECK(admin::count_needs_input("NEEDS-INPUT: a\nNEEDS-INPUT: b") == 2);
	CHECK(admin::count_needs_input("NEEDS-INPUTNEEDS-INPUT") == 2);
	// Case matters: the marker is spelled one way.
	CHECK(admin::count_needs_input("needs-input") == 0);
}

TEST_CASE("find_needs_input says where each marker is and links its editor", "[needs_input]")
{
	content_fixture f;
	const auto      frc = f.add_page("frc", "FRC", "NEEDS-INPUT: a meta description", true);
	f.add_section(frc, 1, "No marker here.");
	f.add_section(frc, 2, "NEEDS-INPUT: the team's history\n\nNEEDS-INPUT: a photo caption");
	// A draft still owes its text.
	const auto draft = f.add_page("draft", "", "", false);
	f.add_section(draft, 1, "NEEDS-INPUT: everything");

	robot_entry robot;
	robot.year   = 2020;
	robot.name   = "Tim";
	robot.slug   = "tim-2020";
	robot.specs  = "NEEDS-INPUT: specifications";
	const auto robot_id = f.content.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name       = "Alpha Inc";
	sponsor.tier       = "Business";
	sponsor.url        = "NEEDS-INPUT";
	const auto sponsor_id = f.content.add_sponsor(sponsor);

	event_entry event;
	event.title       = "Kickoff";
	event.starts_at   = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{10, 0}};
	event.ends_at     = event.starts_at;
	event.description = "NEEDS-INPUT: where";
	const auto event_id = f.content.add_event(event);

	// A clean one of each, which must not appear at all.
	robot_entry clean_robot = robot;
	clean_robot.slug        = "clean-2021";
	clean_robot.year        = 2021;
	clean_robot.specs       = "Six wheels.";
	f.content.add_robot(clean_robot);

	const auto hits = admin::find_needs_input(f.content);

	const auto find = [&hits](const std::string& where) -> const admin::needs_input_hit*
	{
		for(const auto& hit: hits)
		{
			if(hit.where == where)
			{
				return &hit;
			}
		}
		return nullptr;
	};

	const auto* const page_fields = find("Page: FRC");
	REQUIRE(page_fields != nullptr);
	CHECK(page_fields->count == 1);
	CHECK(page_fields->editor_path == "/admin/pages/frc");

	const auto* const section = find("Page: FRC, section 2");
	REQUIRE(section != nullptr);
	CHECK(section->count == 2);
	CHECK(section->editor_path == "/admin/pages/frc");
	CHECK(find("Page: FRC, section 1") == nullptr);

	// An untitled page is named by its slug.
	const auto* const untitled = find("Page: draft, section 1");
	REQUIRE(untitled != nullptr);
	CHECK(untitled->editor_path == "/admin/pages/draft");

	const auto* const robot_hit = find("Robot: Tim (2020)");
	REQUIRE(robot_hit != nullptr);
	CHECK(robot_hit->editor_path == "/admin/robots/" + std::to_string(robot_id));
	CHECK(find("Robot: Tim (2021)") == nullptr);

	const auto* const sponsor_hit = find("Sponsor: Alpha Inc");
	REQUIRE(sponsor_hit != nullptr);
	CHECK(sponsor_hit->editor_path == "/admin/sponsors/" + std::to_string(sponsor_id));

	const auto* const event_hit = find("Event: Kickoff");
	REQUIRE(event_hit != nullptr);
	CHECK(event_hit->editor_path == "/admin/events/" + std::to_string(event_id));

	CHECK(hits.size() == 6);
	CHECK(admin::needs_input_total(hits) == 7);
}

TEST_CASE("find_needs_input adds up to the markers an export holds", "[needs_input]")
{
	content_fixture f;
	const auto      page = f.add_page("home", "Home NEEDS-INPUT", "NEEDS-INPUT", true);
	f.add_section(page, 1, "NEEDS-INPUT NEEDS-INPUT");
	f.add_section(page, 2, "fine");
	robot_entry robot;
	robot.year   = 2024;
	robot.name   = "NEEDS-INPUT";
	robot.slug   = "unnamed-2024";
	robot.awards = "NEEDS-INPUT";
	f.content.add_robot(robot);

	const auto hits = admin::find_needs_input(f.content);
	CHECK(admin::needs_input_total(hits) == markers_in_export(f.content));
	// The title twice (it is the nav label too), the meta description, the
	// section's two, and the robot's name and awards.
	CHECK(admin::needs_input_total(hits) == 7);
}

TEST_CASE("find_needs_input finds nothing in clean content", "[needs_input]")
{
	content_fixture f;
	const auto      page = f.add_page("home", "Home", "The team.", true);
	f.add_section(page, 1, "Welcome.");
	CHECK(admin::find_needs_input(f.content).empty());
}

TEST_CASE("is_shown_text hides a body that is a marker, and nothing else", "[needs_input]")
{
	CHECK_FALSE(content::is_shown_text(""));
	CHECK_FALSE(content::is_shown_text("  \n"));
	CHECK_FALSE(content::is_shown_text("NEEDS-INPUT: awards are not published"));
	// The admin editors keep a body verbatim, leading whitespace and all.
	CHECK_FALSE(content::is_shown_text("\n  NEEDS-INPUT: x"));
	// A marker later in real prose leaves the prose: hiding it would hide text.
	CHECK(content::is_shown_text("Real prose. NEEDS-INPUT: a later gap"));
	// Case-sensitive, as the admin count is.
	CHECK(content::is_shown_text("needs-input"));
	CHECK(content::is_needs_input("\tNEEDS-INPUT"));
	STATIC_CHECK(admin::needs_input_marker == content::needs_input_marker);
}

TEST_CASE("a page titled with a marker, or a robot named with one, is not for visitors", "[needs_input]")
{
	page_entry page;
	page.title     = "FRC";
	page.published = true;
	CHECK(content::is_for_visitors(page));

	page.published = false;
	CHECK_FALSE(content::is_for_visitors(page));

	page.published = true;
	page.title     = "NEEDS-INPUT: no title";
	CHECK_FALSE(content::is_for_visitors(page));

	robot_entry robot;
	robot.name = "Tim";
	CHECK(content::is_for_visitors(robot));
	robot.name = "\nNEEDS-INPUT: no name";
	CHECK_FALSE(content::is_for_visitors(robot));
}

TEST_CASE("an administrator previewing a page visitors cannot see is told why", "[needs_input]")
{
	page_entry page;
	page.title     = "FRC";
	page.published = true;
	CHECK(content::why_hidden_from_visitors(page).empty());

	page.published = false;
	CHECK(content::why_hidden_from_visitors(page) == "Not published — only administrators can see this page.");

	page.published = true;
	page.title     = "NEEDS-INPUT: no title";
	CHECK(content::why_hidden_from_visitors(page) ==
	      "Its title is still marked NEEDS-INPUT, so visitors get “page not found” — only administrators can "
	      "see this page.");

	page.published = false;
	CHECK(content::why_hidden_from_visitors(page) ==
	      "Not published, and its title is still marked NEEDS-INPUT — only administrators can see this page.");
}
