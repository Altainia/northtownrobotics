#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <unistd.h>

#include "admin/content_export.hpp"
#include "admin/draft_db.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/entity_snapshot.hpp"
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
	robot.year          = 2020;
	robot.name          = "Tim";
	robot.slug          = "tim-2020";
	robot.specs         = "NEEDS-INPUT: specifications";
	const auto robot_id = f.content.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name          = "Alpha Inc";
	sponsor.tier          = "Business";
	sponsor.url           = "NEEDS-INPUT";
	const auto sponsor_id = f.content.add_sponsor(sponsor);

	event_entry event;
	event.title         = "Kickoff";
	event.starts_at     = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{10, 0}};
	event.ends_at       = event.starts_at;
	event.description   = "NEEDS-INPUT: where";
	const auto event_id = f.content.add_event(event);

	// A clean one of each, which must not appear at all.
	robot_entry clean_robot = robot;
	clean_robot.slug        = "clean-2021";
	clean_robot.year        = 2021;
	clean_robot.specs       = "Six wheels.";
	f.content.add_robot(clean_robot);

	const auto hits = admin::find_needs_input(f.content);

	const auto find = [&hits](const std::string& where) -> const admin::needs_input_hit* {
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

	CHECK(page_fields->anchor == "page-details");
	CHECK(section->anchor == admin::section_anchor(f.content.load_sections(frc)[1].id));
	CHECK(robot_hit->anchor.empty());
	CHECK(sponsor_hit->anchor.empty());
	CHECK(event_hit->anchor.empty());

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

TEST_CASE("NEEDS-INPUT in a draft is listed as the draft's", "[needs_input][drafts]")
{
	content_fixture f;
	const auto      frc = f.add_page("frc", "FRC", "", true);
	f.add_section(frc, 1, "NEEDS-INPUT: the live page's history");
	admin::draft_db drafts{f.path.string()};

	// The draft keeps the live marker and adds two of its own.
	admin::page_snapshot snap{*f.content.find_page_by_id(frc), f.content.load_sections(frc)};
	snap.page.meta_description = "NEEDS-INPUT: a description";
	section_entry added;
	added.page_id = frc;
	added.ordinal = 2;
	added.type    = "text";
	added.body    = "NEEDS-INPUT: a new section";
	snap.sections.push_back(added);
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(snap);
	REQUIRE(drafts.save(admin::entity_kind::page, frc, payload, std::nullopt, 1, 0) == admin::draft_save::saved);

	// Live content alone: one marker, as an export has it.
	CHECK(admin::needs_input_total(admin::find_needs_input(f.content)) == 1);

	const auto hits = admin::find_needs_input(f.content, drafts);
	REQUIRE(hits.size() == 2);
	CHECK(hits[0].where == "Page: FRC, section 1");
	CHECK_FALSE(hits[0].in_draft);
	CHECK(hits[1].where == "Draft of the FRC page");
	CHECK(hits[1].editor_path == "/admin/pages/frc");
	CHECK(hits[1].count == 3);
	CHECK(hits[1].in_draft);
	// The first marked section of the draft: the live section keeps its id.
	CHECK(hits[1].anchor == admin::section_anchor(snap.sections[0].id));
	CHECK(admin::needs_input_total(hits) == 4);
	CHECK(admin::needs_input_in_draft(*drafts.find(admin::entity_kind::page, frc)) == 3);

	// A draft with no marker is not listed.
	REQUIRE(drafts.discard(admin::entity_kind::page, frc));
	admin::draft_payload clean;
	clean.snapshot_json = admin::to_json(admin::page_snapshot{*f.content.find_page_by_id(frc), {}});
	REQUIRE(drafts.save(admin::entity_kind::page, frc, clean, std::nullopt, 1, 0) == admin::draft_save::saved);
	CHECK(admin::find_needs_input(f.content, drafts).size() == 1);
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

TEST_CASE("NEEDS-INPUT in a robot, sponsor or event draft is listed as that draft's", "[needs_input][drafts]")
{
	content_fixture f;
	admin::draft_db drafts{f.path.string()};

	robot_entry robot;
	robot.name   = "Tim";
	robot.slug   = "tim";
	robot.id     = f.content.add_robot(robot);
	robot.awards = "NEEDS-INPUT: the awards";
	sponsor_entry sponsor;
	sponsor.name = "Acme";
	sponsor.id   = f.content.add_sponsor(sponsor);
	sponsor.url  = "NEEDS-INPUT: the website";
	event_entry event;
	event.title       = "Kickoff";
	event.starts_at   = Wt::WDateTime{Wt::WDate{2026, 1, 3}, Wt::WTime{9, 0}};
	event.id          = f.content.add_event(event);
	event.location    = "NEEDS-INPUT: where";
	event.description = "NEEDS-INPUT: what";

	const auto save = [&](admin::entity_kind kind, long long id, std::string json) {
		admin::draft_payload payload;
		payload.snapshot_json = std::move(json);
		REQUIRE(drafts.save(kind, id, payload, std::nullopt, 1, 0) == admin::draft_save::saved);
	};
	save(admin::entity_kind::robot, robot.id, admin::to_json(robot));
	save(admin::entity_kind::sponsor, sponsor.id, admin::to_json(sponsor));
	save(admin::entity_kind::event, event.id, admin::to_json(event));

	CHECK(admin::needs_input_total(admin::find_needs_input(f.content)) == 0);
	const auto hits = admin::find_needs_input(f.content, drafts);
	const auto hit  = [&](const std::string& where) -> const admin::needs_input_hit* {
    const auto it = std::ranges::find(hits, where, &admin::needs_input_hit::where);
    return it == hits.end() ? nullptr : &*it;
	};
	REQUIRE(hits.size() == 3);
	REQUIRE(hit("Draft of the robot Tim") != nullptr);
	CHECK(hit("Draft of the robot Tim")->editor_path == "/admin/robots/" + std::to_string(robot.id));
	CHECK(hit("Draft of the robot Tim")->count == 1);
	REQUIRE(hit("Draft of the sponsor Acme") != nullptr);
	CHECK(hit("Draft of the sponsor Acme")->editor_path == "/admin/sponsors/" + std::to_string(sponsor.id));
	REQUIRE(hit("Draft of the event Kickoff") != nullptr);
	CHECK(hit("Draft of the event Kickoff")->count == 2);
	CHECK(hit("Draft of the event Kickoff")->in_draft);
}

TEST_CASE("a draft's anchor is its first marked section, else the page details, else the top",
          "[needs_input][drafts]")
{
	content_fixture f;
	f.add_page("frc", "FRC", "", true);

	const auto anchor_of = [&](admin::page_snapshot snap) {
		admin::draft_entry entry;
		entry.kind                  = admin::entity_kind::page;
		entry.payload.snapshot_json = admin::to_json(snap);
		return admin::needs_input_anchor_for(entry, std::nullopt);
	};

	section_entry clean;
	clean.id            = -1;
	clean.type          = "text";
	clean.body          = "Fine.";
	section_entry added = clean;
	added.id            = -2;
	added.body          = "NEEDS-INPUT: new";

	page_entry page;
	page.slug  = "frc";
	page.title = "FRC";
	CHECK(anchor_of({page, {clean, added}}) == "section-new-2");
	page.title = "NEEDS-INPUT";
	CHECK(anchor_of({page, {clean}}) == "page-details");
	CHECK(anchor_of({page, {clean, added}}) == "section-new-2");
	page.title = "FRC";
	CHECK(anchor_of({page, {clean}}).empty());
}

TEST_CASE("a draft's Edit anchor follows the viewer's own copy, else the draft", "[needs_input][drafts]")
{
	section_entry marked;
	marked.type = "text";
	marked.body = "NEEDS-INPUT: new";
	page_entry page;
	page.slug  = "frc";
	page.title = "FRC";

	const auto json_of = [&](long long id, bool with_marker) {
		auto s = marked;
		s.id   = id;
		if(!with_marker)
		{
			s.body = "Fine.";
		}
		return admin::to_json(admin::page_snapshot{page, {s}});
	};

	admin::draft_entry draft;
	draft.kind                  = admin::entity_kind::page;
	draft.payload.snapshot_json = json_of(-1, true);

	// No copy: the draft's.
	CHECK(admin::needs_input_anchor_for(draft, std::nullopt) == "section-new-1");

	// The viewer's copy numbers the same section differently: the copy's.
	admin::unsaved_copy copy;
	copy.kind                  = admin::entity_kind::page;
	copy.payload.snapshot_json = json_of(-2, true);
	CHECK(admin::needs_input_anchor_for(draft, copy) == "section-new-2");

	// A copy with no marked section and a clean page: nothing to land on.
	copy.payload.snapshot_json = json_of(-2, false);
	CHECK(admin::needs_input_anchor_for(draft, copy).empty());

	// A copy whose page's own fields are marked: the page details.
	page.title                 = "NEEDS-INPUT";
	copy.payload.snapshot_json = json_of(-2, false);
	CHECK(admin::needs_input_anchor_for(draft, copy) == "page-details");
}

TEST_CASE("find_needs_input's draft anchor follows only the viewer's own working copy", "[needs_input][drafts]")
{
	// Privacy: a working copy is its owner's alone. Another person's copy of
	// the same page must never steer the link the viewer is given.
	content_fixture f;
	const auto      frc = f.add_page("frc", "FRC", "", true);
	admin::draft_db drafts{f.path.string()};

	const auto payload_of = [&](long long section_id) {
		auto page = f.content.find_page_by_id(frc);
		REQUIRE(page.has_value());
		section_entry s;
		s.id   = section_id;
		s.type = "text";
		s.body = "NEEDS-INPUT: new";
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(admin::page_snapshot{*page, {s}});
		return payload;
	};

	REQUIRE(drafts.save(admin::entity_kind::page, frc, payload_of(-1), std::nullopt, 0, 0) ==
	        admin::draft_save::saved);
	const auto base = drafts.find(admin::entity_kind::page, frc);
	REQUIRE(base.has_value());

	constexpr long long ava = 501;
	constexpr long long ben = 502;
	constexpr long long cam = 503;
	REQUIRE(drafts.store_working(ava, admin::entity_kind::page, frc, payload_of(-2), base->payload, 0).outcome ==
	        admin::store_outcome::stored);
	REQUIRE(drafts.store_working(ben, admin::entity_kind::page, frc, payload_of(-3), base->payload, 0).outcome ==
	        admin::store_outcome::stored);

	const auto anchor_for = [&](long long viewer) {
		const auto hits = admin::find_needs_input(f.content, drafts, viewer);
		const auto hit  = std::ranges::find_if(hits, [](const admin::needs_input_hit& h) { return h.in_draft; });
		REQUIRE(hit != hits.end());
		return hit->anchor;
	};

	// Each viewer lands where their own editor draws the section.
	CHECK(anchor_for(ava) == "section-new-2");
	CHECK(anchor_for(ben) == "section-new-3");
	// Someone with no copy, or no viewer at all, gets the draft's: never
	// anyone else's copy.
	CHECK(anchor_for(cam) == "section-new-1");
	CHECK(anchor_for(0) == "section-new-1");
}
