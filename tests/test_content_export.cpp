#include <catch2/catch_test_macros.hpp>

#include <sys/resource.h>

#include <csignal>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "admin/content_export.hpp"
#include "content/seed_loader.hpp"
#include "temp_path.hpp"

namespace
{
	std::filesystem::path make_dir(const std::string& name)
	{
		const auto dir = test_support::unique_temp_path("ntr-export-" + name);
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		return dir;
	}

	std::string read_file(const std::filesystem::path& path)
	{
		std::ifstream     in{path};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}
} // namespace

TEST_CASE("export writes the four fixture files the seed loader reads")
{
	const auto dir = make_dir("files");
	content_db db{":memory:"};

	page_entry p;
	p.slug      = "home";
	p.title     = "Northtown Robotics";
	p.nav_label = "Home";
	p.published = true;
	p.id        = db.add_page(p);

	const auto result = admin::export_content(db, dir);
	REQUIRE(result.errors.empty());
	CHECK(result.pages == 1);

	// The same four names seed_from_directory looks for. A fifth file, or a
	// different name, exports something nothing can read back.
	CHECK(std::filesystem::exists(dir / "pages.json"));
	CHECK(std::filesystem::exists(dir / "robots.json"));
	CHECK(std::filesystem::exists(dir / "sponsors.json"));
	CHECK(std::filesystem::exists(dir / "events.json"));
}

TEST_CASE("export then seed then export produces identical text")
{
	const auto first_dir = make_dir("round-one");
	const auto second_dir = make_dir("round-two");

	content_db original{":memory:"};

	page_entry p;
	p.slug             = "frc";
	p.title            = "FRC";
	p.nav_label        = "FRC";
	p.meta_description = "Our FIRST Robotics Competition team.";
	p.nav_order        = 2;
	p.published        = true;
	p.id               = original.add_page(p);

	section_entry hero;
	hero.page_id   = p.id;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.heading   = "Team 5098";
	hero.asset_key = "logo.site";
	original.add_section(hero);

	section_entry text;
	text.page_id = p.id;
	text.ordinal = 2;
	text.type    = "text";
	text.body    = "We are **STING-R**.\n\n- One\n- Two";
	original.add_section(text);

	robot_entry r;
	r.year        = 2019;
	r.name        = "Tim V2";
	r.slug        = "tim-v2-2019";
	r.description = "NEEDS-INPUT: no description on the live site.";
	original.add_robot(r);

	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.url  = "https://example.org";
	original.add_sponsor(s);

	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.kind      = "competition";
	original.add_event(e);

	REQUIRE(admin::export_content(original, first_dir).errors.empty());

	// Seed a fresh database from the export, then export again. Byte
	// equality is what makes the round trip trustworthy: anything the
	// exporter drops, reorders or reformats shows up here rather than as a
	// diff nobody notices three commits later.
	content_db reseeded{":memory:"};
	const auto seed = content::seed_from_directory(reseeded, first_dir);
	REQUIRE(seed.errors.empty());
	REQUIRE(admin::export_content(reseeded, second_dir).errors.empty());

	for(const auto* const name: {"pages.json", "robots.json", "sponsors.json", "events.json"})
	{
		INFO("file: " << name);
		CHECK(read_file(first_dir / name) == read_file(second_dir / name));
	}
}

TEST_CASE("an unwritable destination fails loudly and writes nothing partial")
{
	content_db db{":memory:"};
	page_entry p;
	p.slug  = "home";
	p.title = "Home";
	db.add_page(p);

	const auto result = admin::export_content(db, "/proc/nonexistent-directory/nope");
	CHECK_FALSE(result.errors.empty());
	// The path is in the message: an export that fails without saying where
	// sends a coach looking in the wrong directory.
	CHECK(result.errors[0].find("nope") != std::string::npos);
}

TEST_CASE("exporting an empty database writes empty collections, not missing files")
{
	const auto dir = make_dir("empty");
	content_db db{":memory:"};

	const auto result = admin::export_content(db, dir);
	REQUIRE(result.errors.empty());
	CHECK(result.pages == 0);

	// seed_from_directory treats a missing pages.json as an error and a
	// present-but-empty one as "nothing to seed". Writing the file keeps a
	// fresh checkout seeded from an export working.
	CHECK(std::filesystem::exists(dir / "pages.json"));
	CHECK(read_file(dir / "pages.json").find("\"pages\"") != std::string::npos);
}

// ── Beyond the brief ─────────────────────────────────────────────────────────
//
// The four cases above are the brief's. These pin the three properties the
// round-trip check cannot see on its own, because a byte-equality assertion is
// satisfied by any two runs that agree — including two runs that agree on
// dropping the same field.

TEST_CASE("every field the seed loader reads survives the round trip")
{
	const auto dir = make_dir("fields");

	content_db original{":memory:"};

	// Every field of every entity is populated with a distinct value, so a
	// serialiser that omits one is caught here. The round-trip test cannot
	// catch it: an exporter that drops `awards` drops it on both passes and
	// the two files still match byte for byte.
	page_entry p;
	p.slug             = "ftc-1";
	p.title            = "FTC Team 1";
	p.nav_label        = "FTC 1";
	p.meta_description = "Meta for FTC 1";
	p.nav_order        = 7;
	p.published        = false;
	p.id               = original.add_page(p);

	section_entry section;
	section.page_id   = p.id;
	section.ordinal   = 1;
	section.type      = "text";
	section.heading   = "Section heading";
	section.body      = "Section body";
	section.asset_key = "some.asset";
	original.add_section(section);

	robot_entry r;
	r.year           = 2018;
	r.name           = "Robot name";
	r.slug           = "robot-slug-2018";
	r.season         = "Power Up";
	r.description    = "Robot description";
	r.specs          = "Robot specs";
	r.awards         = "Robot awards";
	r.hero_asset_key = "robot.hero";
	original.add_robot(r);

	sponsor_entry s;
	s.name           = "Sponsor name";
	s.tier           = "Business";
	s.url            = "https://sponsor.example";
	s.logo_asset_key = "sponsor.logo";
	s.sort_order     = 4;
	original.add_sponsor(s);

	event_entry e;
	e.title       = "Event title";
	e.starts_at   = Wt::WDateTime{Wt::WDate{2026, 3, 4}, Wt::WTime{8, 30}};
	e.ends_at     = Wt::WDateTime{Wt::WDate{2026, 3, 6}, Wt::WTime{17, 15}};
	e.location    = "Event location";
	e.description = "Event description";
	e.season      = 2026;
	e.kind        = "outreach";
	// Not what derive_event_flags would work out from the times (it would
	// set has_end_time), so a round trip proves the flags are carried.
	e.has_end_date = true;
	original.add_event(e);

	REQUIRE(admin::export_content(original, dir).errors.empty());

	content_db reseeded{":memory:"};
	REQUIRE(content::seed_from_directory(reseeded, dir).errors.empty());

	const auto pages = reseeded.load_pages(false);
	REQUIRE(pages.size() == 1);
	CHECK(pages[0].slug == "ftc-1");
	CHECK(pages[0].title == "FTC Team 1");
	CHECK(pages[0].nav_label == "FTC 1");
	CHECK(pages[0].meta_description == "Meta for FTC 1");
	CHECK(pages[0].nav_order == 7);
	// An unpublished page must come back unpublished. Exporting `published`
	// and losing it would put every draft on the public site the moment
	// someone re-seeded from an export.
	CHECK_FALSE(pages[0].published);

	const auto sections = reseeded.load_sections(pages[0].id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].type == "text");
	CHECK(sections[0].heading == "Section heading");
	CHECK(sections[0].body == "Section body");
	CHECK(sections[0].asset_key == "some.asset");

	const auto robots = reseeded.load_robots();
	REQUIRE(robots.size() == 1);
	CHECK(robots[0].year == 2018);
	CHECK(robots[0].name == "Robot name");
	CHECK(robots[0].slug == "robot-slug-2018");
	CHECK(robots[0].season == "Power Up");
	CHECK(robots[0].description == "Robot description");
	CHECK(robots[0].specs == "Robot specs");
	CHECK(robots[0].awards == "Robot awards");
	CHECK(robots[0].hero_asset_key == "robot.hero");

	const auto sponsors = reseeded.load_sponsors_all();
	REQUIRE(sponsors.size() == 1);
	CHECK(sponsors[0].name == "Sponsor name");
	CHECK(sponsors[0].tier == "Business");
	CHECK(sponsors[0].url == "https://sponsor.example");
	CHECK(sponsors[0].logo_asset_key == "sponsor.logo");
	CHECK(sponsors[0].sort_order == 4);

	const auto events = reseeded.load_events_all();
	REQUIRE(events.size() == 1);
	CHECK(events[0].title == "Event title");
	CHECK(events[0].starts_at == Wt::WDateTime{Wt::WDate{2026, 3, 4}, Wt::WTime{8, 30}});
	CHECK(events[0].ends_at == Wt::WDateTime{Wt::WDate{2026, 3, 6}, Wt::WTime{17, 15}});
	CHECK(events[0].location == "Event location");
	CHECK(events[0].description == "Event description");
	CHECK(events[0].season == 2026);
	CHECK(events[0].kind == "outreach");
	CHECK_FALSE(events[0].all_day);
	CHECK_FALSE(events[0].has_end_time);
	CHECK(events[0].has_end_date);
}

TEST_CASE("seed_loader reads published and export writes it")
{
	// Not on site must survive the round trip for each of the three kinds:
	// an export that dropped the flag would re-seed every hidden robot,
	// sponsor and event onto the public site, because a missing key reads as
	// published.
	const auto dir = make_dir("published");
	content_db original{":memory:"};

	for(const bool published: {true, false})
	{
		const std::string tag = published ? "live" : "hidden";

		robot_entry r;
		r.year      = 2020;
		r.name      = "Robot " + tag;
		r.slug      = "robot-" + tag;
		r.published = published;
		original.add_robot(r);

		sponsor_entry s;
		s.name      = "Sponsor " + tag;
		s.tier      = "Business";
		s.published = published;
		original.add_sponsor(s);

		event_entry e;
		e.title     = "Event " + tag;
		e.starts_at = Wt::WDateTime{Wt::WDate{2026, 3, published ? 4 : 5}, Wt::WTime{8, 30}};
		e.season    = 2026;
		e.published = published;
		original.add_event(e);
	}

	REQUIRE(admin::export_content(original, dir).errors.empty());
	for(const char* file: {"robots.json", "sponsors.json", "events.json"})
	{
		INFO(file);
		auto text = read_file(dir / file);
		std::erase_if(text, [](char c) { return c == ' ' || c == '\n' || c == '\t'; });
		CHECK(text.find(R"("published":false)") != std::string::npos);
		CHECK(text.find(R"("published":true)") != std::string::npos);
	}

	content_db reseeded{":memory:"};
	REQUIRE(content::seed_from_directory(reseeded, dir).errors.empty());

	const auto robots = reseeded.load_robots();
	REQUIRE(robots.size() == 2);
	for(const auto& robot: robots)
	{
		CHECK(robot.published == (robot.slug == "robot-live"));
	}
	const auto sponsors = reseeded.load_sponsors_all();
	REQUIRE(sponsors.size() == 2);
	for(const auto& sponsor: sponsors)
	{
		CHECK(sponsor.published == (sponsor.name == "Sponsor live"));
	}
	const auto events = reseeded.load_events_all();
	REQUIRE(events.size() == 2);
	for(const auto& event: events)
	{
		CHECK(event.published == (event.title == "Event live"));
	}
}

TEST_CASE("NEEDS-INPUT markers are exported verbatim")
{
	const auto dir = make_dir("markers");
	content_db db{":memory:"};

	page_entry p;
	p.slug             = "frc";
	p.title            = "FRC";
	p.meta_description = "NEEDS-INPUT: no meta description is published for this page";
	db.add_page(p);

	robot_entry r;
	r.year   = 2020;
	r.name   = "Tim";
	r.slug   = "tim-2020";
	r.specs  = "NEEDS-INPUT: robot specifications are not published";
	r.awards = "NEEDS-INPUT: awards are not published";
	db.add_robot(r);

	REQUIRE(admin::export_content(db, dir).errors.empty());

	// README.md and docs/known-issues.md both carry a grep-based count of
	// these. An exporter that dropped or "cleaned" a marker would silently
	// shrink what the team knows it still owes, and the inventory would go on
	// agreeing with itself.
	const auto pages  = read_file(dir / "pages.json");
	const auto robots = read_file(dir / "robots.json");
	CHECK(pages.find("NEEDS-INPUT: no meta description is published for this page") != std::string::npos);
	CHECK(robots.find("NEEDS-INPUT: robot specifications are not published") != std::string::npos);
	CHECK(robots.find("NEEDS-INPUT: awards are not published") != std::string::npos);
}

TEST_CASE("an export that fails part-way leaves earlier files whole and later ones untouched")
{
	const auto dir = make_dir("partial");

	// A previous export's sponsors.json, which this run must not damage.
	{
		std::ofstream out{dir / "sponsors.json"};
		out << "{\"sponsors\": [{\"name\": \"From the previous export\"}]}";
	}

	// robots.json's name is taken by a non-empty DIRECTORY, so the rename
	// into place fails AFTER its temp file has been written in full — the
	// one failure mode the temp-and-rename dance exists to survive.
	std::filesystem::create_directories(dir / "robots.json" / "occupied");

	content_db db{":memory:"};
	page_entry p;
	p.slug  = "home";
	p.title = "Northtown Robotics";
	db.add_page(p);
	// A robot and a sponsor, so no collection is empty in the source. Without
	// them the per-collection no-clobber guard refuses this export before a
	// byte is written — correctly, but that is a different behaviour from the
	// one this case exists to pin, and the test would pass for the wrong
	// reason.
	robot_entry r;
	r.year = 2020;
	r.name = "Tim";
	r.slug = "tim-2020";
	db.add_robot(r);
	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	db.add_sponsor(s);

	const auto result = admin::export_content(db, dir);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors[0].find("robots.json") != std::string::npos);
	// The rename failure, not the no-clobber refusal.
	CHECK(result.errors[0].find("could not replace") != std::string::npos);

	// pages.json was written before the failure and is whole, not truncated.
	CHECK(read_file(dir / "pages.json").find("Northtown Robotics") != std::string::npos);

	// sponsors.json comes after robots.json, so the previous export's copy is
	// still there. A partial export that half-replaced a directory would be
	// worse than one that wrote nothing.
	CHECK(read_file(dir / "sponsors.json").find("From the previous export") != std::string::npos);

	// No temp file left behind for the next reader to mistake for a fixture.
	CHECK_FALSE(std::filesystem::exists(dir / "robots.json.tmp"));
}

TEST_CASE("row order does not depend on insertion order")
{
	const auto forward_dir = make_dir("order-forward");
	const auto reverse_dir = make_dir("order-reverse");

	// The same content inserted in two different orders. SQLite's natural
	// order follows rowid, so these two databases hand their rows back in
	// opposite orders — and the exports must still be byte-identical, because
	// that is the whole reason the exporter sorts rather than trusting the
	// query. The brief's round-trip check cannot see this: one page, one
	// robot, one sponsor and one event have only one possible order, so
	// deleting every sort in the exporter leaves it green.
	const auto fill = [](content_db& db, bool reversed)
	{
		const auto page_slugs = std::vector<std::string>{"about", "frc", "ftc-1"};
		const auto years      = std::vector<int>{2019, 2020, 2021};

		for(int i = 0; i < 3; ++i)
		{
			const auto at = reversed ? 2 - i : i;

			page_entry p;
			p.slug      = page_slugs[static_cast<std::size_t>(at)];
			p.title     = "Title " + p.slug;
			// One nav_order shared by all three, so the slug tiebreak is what
			// decides — a sort on nav_order alone would pass here by accident.
			p.nav_order = 3;
			p.published = true;
			p.id        = db.add_page(p);

			section_entry first;
			first.page_id = p.id;
			first.ordinal = 1;
			first.type    = "text";
			first.body    = "First on " + p.slug;
			section_entry second;
			second.page_id = p.id;
			second.ordinal = 2;
			second.type    = "text";
			second.body    = "Second on " + p.slug;
			// Sections inserted in reverse too: load_sections orders by
			// ordinal, but nothing here should depend on that staying true.
			db.add_section(reversed ? second : first);
			db.add_section(reversed ? first : second);

			robot_entry r;
			r.year = years[static_cast<std::size_t>(at)];
			r.name = "Robot " + std::to_string(r.year);
			r.slug = "robot-" + std::to_string(r.year);
			db.add_robot(r);

			sponsor_entry s;
			s.name       = "Sponsor " + std::to_string(at);
			s.tier       = at == 0 ? "Business" : "Foundations";
			s.sort_order = at;
			db.add_sponsor(s);

			event_entry e;
			e.title     = "Event " + std::to_string(at);
			e.starts_at = Wt::WDateTime{Wt::WDate{2026, 2, 1 + at}, Wt::WTime{9, 0}};
			e.season    = 2026;
			db.add_event(e);
		}
	};

	content_db forward{":memory:"};
	fill(forward, false);
	content_db reverse{":memory:"};
	fill(reverse, true);

	REQUIRE(admin::export_content(forward, forward_dir).errors.empty());
	REQUIRE(admin::export_content(reverse, reverse_dir).errors.empty());

	for(const auto* const name: {"pages.json", "robots.json", "sponsors.json", "events.json"})
	{
		INFO("file: " << name);
		CHECK(read_file(forward_dir / name) == read_file(reverse_dir / name));
	}
}

TEST_CASE("gapped section ordinals survive a round trip")
{
	const auto first_dir  = make_dir("gaps-one");
	const auto second_dir = make_dir("gaps-two");

	content_db original{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "FRC";
	p.id    = original.add_page(p);

	// 5 and 9, not 1 and 2. Reachable: the page editor asks a coach to type an
	// ordinal, and content_db::renumber_sections only runs after a delete or a
	// reorder. seed_loader derives a section's ordinal from its position in
	// the array and ignores the value in the file, so exporting the stored
	// numbers would give 5,9 on the first pass and 1,2 on the second — a round
	// trip that is not a round trip.
	for(const auto ordinal: {5, 9})
	{
		section_entry s;
		s.page_id = p.id;
		s.ordinal = ordinal;
		s.type    = "text";
		s.body    = "Body " + std::to_string(ordinal);
		original.add_section(s);
	}

	REQUIRE(admin::export_content(original, first_dir).errors.empty());

	content_db reseeded{":memory:"};
	REQUIRE(content::seed_from_directory(reseeded, first_dir).errors.empty());
	REQUIRE(admin::export_content(reseeded, second_dir).errors.empty());

	CHECK(read_file(first_dir / "pages.json") == read_file(second_dir / "pages.json"));

	// And in the order the coach put them in, not renumbered into a different
	// arrangement.
	const auto sections = reseeded.load_sections(reseeded.load_pages(false).at(0).id);
	REQUIRE(sections.size() == 2);
	CHECK(sections[0].body == "Body 5");
	CHECK(sections[1].body == "Body 9");
}

TEST_CASE("the exported order is the exporter's, not the query's")
{
	const auto dir = make_dir("explicit-order");
	content_db db{":memory:"};

	// The forward/reverse test above cannot see most of this, and that is a
	// property of content_db rather than of the exporter: load_sections,
	// load_robots, load_sponsors_all and load_events_all all carry their own
	// ORDER BY, so SQLite hands those rows back the same way whatever order
	// they went in. Deleting the exporter's sort for any of them leaves that
	// test green. This one asserts the ORDER ITSELF, which is the only way to
	// see the two things a query-shaped test cannot:
	//
	//  - load_robots orders by `year desc` with NO tiebreak, so two robots in
	//    one year (an FRC and an FTC build, which is ordinary) are in whatever
	//    order SQLite chose;
	//  - load_events_all orders by `starts_at DESC` while a fixture reads
	//    chronologically, so dropping the exporter's sort silently reverses
	//    every exported event list and nothing else notices.
	const auto position = [&dir](const char* file, const std::string& needle)
	{
		const auto text = read_file(dir / file);
		const auto at   = text.find(needle);
		INFO("looking for " << needle << " in " << file);
		REQUIRE(at != std::string::npos);
		return at;
	};

	page_entry p;
	p.slug  = "frc";
	p.title = "FRC";
	p.id    = db.add_page(p);

	// Gapped ordinals inserted out of order: 9 before 5.
	for(const auto ordinal: {9, 5})
	{
		section_entry s;
		s.page_id = p.id;
		s.ordinal = ordinal;
		s.type    = "text";
		s.body    = "SectionBody" + std::to_string(ordinal);
		db.add_section(s);
	}

	// Two robots in one year, inserted with their slugs in reverse.
	for(const auto* const slug: {"zeta-2020", "alpha-2020"})
	{
		robot_entry r;
		r.year = 2020;
		r.name = slug;
		r.slug = slug;
		db.add_robot(r);
	}

	// Two sponsors identical but for name, inserted in reverse.
	for(const auto* const name: {"Zeta Works", "Alpha Works"})
	{
		sponsor_entry s;
		s.name       = name;
		s.tier       = "Business";
		s.sort_order = 1;
		db.add_sponsor(s);
	}

	// Two events at the same minute, inserted in reverse, plus an earlier one
	// so the direction of the sort is visible at all.
	for(const auto* const title: {"Zeta Meet", "Alpha Meet"})
	{
		event_entry e;
		e.title     = title;
		e.starts_at = Wt::WDateTime{Wt::WDate{2026, 5, 2}, Wt::WTime{9, 0}};
		e.season    = 2026;
		db.add_event(e);
	}
	{
		event_entry earliest;
		earliest.title     = "Kickoff";
		earliest.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
		earliest.season    = 2026;
		db.add_event(earliest);
	}

	REQUIRE(admin::export_content(db, dir).errors.empty());

	// Sections in ordinal order, so the page reads the way the coach arranged
	// it rather than the way the rows were inserted.
	CHECK(position("pages.json", "SectionBody5") < position("pages.json", "SectionBody9"));

	// Robots: newest year first, slug ascending inside a year.
	CHECK(position("robots.json", "alpha-2020") < position("robots.json", "zeta-2020"));

	// Sponsors: name breaks a tie that tier and sort_order do not.
	CHECK(position("sponsors.json", "Alpha Works") < position("sponsors.json", "Zeta Works"));

	// Events CHRONOLOGICALLY, which is the opposite of load_events_all's
	// `starts_at desc` — a fixture a person reads must run forwards in time.
	CHECK(position("events.json", "Kickoff") < position("events.json", "Alpha Meet"));
	// And title breaks a same-minute tie.
	CHECK(position("events.json", "Alpha Meet") < position("events.json", "Zeta Meet"));
}

TEST_CASE("a failure mid-write leaves the file it was replacing untouched")
{
	const auto dir = make_dir("mid-write");

	// The previous export's robots.json, which must survive this run intact.
	const std::string previous = "{\"robots\": [{\"slug\": \"survivor-2019\"}]}\n";
	{
		std::ofstream out{dir / "robots.json"};
		out << previous;
	}

	content_db db{":memory:"};

	page_entry p;
	p.slug  = "home";
	p.title = "Home";
	db.add_page(p);

	// A robot whose serialised form is far larger than the file-size limit
	// set below, while pages.json stays comfortably under it — so the write
	// fails part-way through robots.json specifically, which is the only
	// moment the temp-and-rename dance exists for.
	robot_entry r;
	r.year        = 2020;
	r.name        = "Tim";
	r.slug        = "tim-2020";
	r.description = std::string(40000, 'x');
	db.add_robot(r);

	// Both the file-size limit and the SIGXFSZ disposition are PROCESS-global,
	// and this binary runs every other case in the same process. Restoring
	// them in a destructor rather than after the call is not tidiness: an
	// unwinding REQUIRE, or a throw out of export_content, would otherwise
	// leave a 4096-byte write limit and an ignored SIGXFSZ in force for every
	// later test case — turning one failure into a cascade that looks nothing
	// like its cause.
	struct file_size_limit
	{
		rlimit                        original{};
		void                          (*previous_handler)(int){nullptr};

		file_size_limit(rlim_t bytes)
		{
			// SIGXFSZ terminates the process by default, which would take the
			// test runner with it rather than failing an assertion.
			previous_handler = std::signal(SIGXFSZ, SIG_IGN);
			::getrlimit(RLIMIT_FSIZE, &original);
			rlimit limited   = original;
			limited.rlim_cur = bytes;
			::setrlimit(RLIMIT_FSIZE, &limited);
		}

		~file_size_limit()
		{
			::setrlimit(RLIMIT_FSIZE, &original);
			std::signal(SIGXFSZ, previous_handler);
		}

		file_size_limit(const file_size_limit&)            = delete;
		file_size_limit& operator=(const file_size_limit&) = delete;
	};

	admin::export_result result;
	{
		const file_size_limit limit{4096};
		result = admin::export_content(db, dir);
	}

	// Restored before anything can fail: a REQUIRE below must not run under
	// the limit it was the scope guard's job to lift.
	rlimit now{};
	REQUIRE(::getrlimit(RLIMIT_FSIZE, &now) == 0);
	CHECK(now.rlim_cur != 4096);

	REQUIRE_FALSE(result.errors.empty());

	// The point of the whole exercise. Writing straight to the destination
	// would have truncated this to the 4096-byte limit; writing to a temp path
	// and renaming means the failure never touched it. Verified against the
	// mutation: with `dir / file.name` in place of the temp path, robots.json
	// is left at 4096 bytes of a half-serialised robot.
	CHECK(read_file(dir / "robots.json") == previous);

	// And the temp file is not left behind looking like a fixture.
	CHECK_FALSE(std::filesystem::exists(dir / "robots.json.tmp"));
}

TEST_CASE("an empty database refuses to empty a populated destination")
{
	const auto dir = make_dir("no-clobber");

	// A real export, of a real database.
	content_db populated{":memory:"};
	page_entry p;
	p.slug  = "home";
	p.title = "Northtown Robotics";
	populated.add_page(p);
	robot_entry r;
	r.year = 2020;
	r.name = "Tim";
	r.slug = "tim-2020";
	populated.add_robot(r);
	REQUIRE(admin::export_content(populated, dir).errors.empty());

	const auto before = read_file(dir / "pages.json");
	REQUIRE(before.find("Northtown Robotics") != std::string::npos);

	// Now export an EMPTY database over it. This is what a mistyped --approot
	// produces: content_db creates the file it is handed, so the wrong path
	// yields an empty database rather than an error, and without this guard
	// every page, robot, sponsor and marker is replaced with four empty
	// collections and exit 0.
	content_db empty{":memory:"};
	const auto result = admin::export_content(empty, dir);

	REQUIRE_FALSE(result.errors.empty());
	// Both the path and the count it would have destroyed, because "refused"
	// without either sends a coach looking for a problem in the wrong place.
	CHECK(result.errors[0].find("pages.json") != std::string::npos);
	CHECK(result.errors[0].find("--approot") != std::string::npos);

	// Nothing was written at all — not even the files that come before
	// pages.json, because pages.json is first.
	CHECK(read_file(dir / "pages.json") == before);
	CHECK(read_file(dir / "robots.json").find("tim-2020") != std::string::npos);
}

TEST_CASE("the refusal does not block bootstrapping an empty fixture directory")
{
	// The guard is a conjunction, and this is the half that must stay legal:
	// exporting an empty database into a destination that describes nothing is
	// how the fixture format gets started, and it is what the site's own
	// content/events.json is.
	const auto fresh = make_dir("bootstrap-fresh");
	content_db empty{":memory:"};
	CHECK(admin::export_content(empty, fresh).errors.empty());

	// And again over the empty files it just wrote: an empty destination that
	// happens to already exist is still empty.
	CHECK(admin::export_content(empty, fresh).errors.empty());

	// A destination whose pages.json is not readable JSON is not evidence of
	// anything, so it must not make the refusal permanent — otherwise a
	// corrupt fixture directory could never be repaired by exporting over it.
	const auto corrupt = make_dir("bootstrap-corrupt");
	{
		std::ofstream out{corrupt / "pages.json"};
		out << "{ this is not json";
	}
	CHECK(admin::export_content(empty, corrupt).errors.empty());
}

TEST_CASE("re-exporting over a previous export is the ordinary case")
{
	const auto dir = make_dir("re-export");

	content_db db{":memory:"};
	page_entry p;
	p.slug  = "home";
	p.title = "Northtown Robotics";
	p.id    = db.add_page(p);
	REQUIRE(admin::export_content(db, dir).errors.empty());

	// The whole point of the command: edit through the CMS, export again over
	// the same directory, read the diff. The no-clobber guard is a
	// conjunction precisely so this stays legal — a guard that refused any
	// overwrite of a populated destination would refuse every export after the
	// first, which no test caught until a mutation dropped that half.
	p.title = "Northtown Robotics, renamed";
	REQUIRE(db.update_page(p));

	const auto second = admin::export_content(db, dir);
	REQUIRE(second.errors.empty());
	CHECK(second.pages == 1);

	const auto text = read_file(dir / "pages.json");
	CHECK(text.find("Northtown Robotics, renamed") != std::string::npos);
	// And the previous title is gone, rather than the file having grown a
	// second copy of the page.
	CHECK(text.find("\"Northtown Robotics\"") == std::string::npos);
}

TEST_CASE("every collection refuses to be emptied, not just pages")
{
	// The first version of the no-clobber guard asked only about pages, which
	// was the exact condition of the reproduction it was written for. A source
	// database with at least one page and a missing collection sailed through
	// it and emptied the other three files with exit 0 — reachable by pointing
	// --approot at a staging instance or a partially-seeded database, which is
	// the same class of mistake as the typo the guard was added for.
	//
	// One case per collection, each with a source that is populated everywhere
	// EXCEPT the collection under test, so nothing here can pass because some
	// other collection happened to trip the guard.
	struct scenario
	{
		const char* file;
		const char* key;
		const char* survivor;
	};

	const auto scenarios = std::vector<scenario>{
	  {"pages.json", "pages", "home"},
	  {"robots.json", "robots", "tim-2020"},
	  {"sponsors.json", "sponsors", "Example Foundation"},
	  {"events.json", "events", "Kickoff"},
	};

	for(const auto& s: scenarios)
	{
		INFO("collection: " << s.key);

		const auto dir = make_dir(std::string{"per-collection-"} + s.key);

		// A full export, so every destination file describes something.
		content_db full{":memory:"};
		page_entry p;
		p.slug  = "home";
		p.title = "Northtown Robotics";
		full.add_page(p);
		robot_entry r;
		r.year = 2020;
		r.name = "Tim";
		r.slug = "tim-2020";
		full.add_robot(r);
		sponsor_entry sp;
		sp.name = "Example Foundation";
		sp.tier = "Foundations";
		full.add_sponsor(sp);
		event_entry e;
		e.title     = "Kickoff";
		e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
		e.season    = 2026;
		full.add_event(e);
		REQUIRE(admin::export_content(full, dir).errors.empty());

		// The same content with exactly one collection missing.
		content_db partial{":memory:"};
		if(std::string{s.key} != "pages")
		{
			partial.add_page(p);
		}
		if(std::string{s.key} != "robots")
		{
			partial.add_robot(r);
		}
		if(std::string{s.key} != "sponsors")
		{
			partial.add_sponsor(sp);
		}
		if(std::string{s.key} != "events")
		{
			partial.add_event(e);
		}

		const auto result = admin::export_content(partial, dir);
		REQUIRE_FALSE(result.errors.empty());
		CHECK(result.errors[0].find(s.file) != std::string::npos);
		CHECK(result.errors[0].find("--approot") != std::string::npos);

		// Nothing was written at all — the guard runs before the first file,
		// so even the collections that were fine are untouched.
		CHECK(read_file(dir / s.file).find(s.survivor) != std::string::npos);
		for(const auto& other: scenarios)
		{
			INFO("also intact: " << other.file);
			CHECK(read_file(dir / other.file).find(other.survivor) != std::string::npos);
		}
	}
}

TEST_CASE("every offending collection is named, not only the first")
{
	const auto dir = make_dir("all-offenders");

	content_db full{":memory:"};
	page_entry p;
	p.slug  = "home";
	p.title = "Northtown Robotics";
	full.add_page(p);
	robot_entry r;
	r.year = 2020;
	r.name = "Tim";
	r.slug = "tim-2020";
	full.add_robot(r);
	sponsor_entry sp;
	sp.name = "Example Foundation";
	sp.tier = "Foundations";
	full.add_sponsor(sp);
	REQUIRE(admin::export_content(full, dir).errors.empty());

	// A source with pages but neither robots nor sponsors. An operator who
	// fixed one refusal only to hit the next would reasonably conclude the
	// command was broken rather than that their --approot was.
	content_db partial{":memory:"};
	partial.add_page(p);

	const auto result = admin::export_content(partial, dir);
	REQUIRE(result.errors.size() == 2);

	std::string all;
	for(const auto& error: result.errors)
	{
		all += error;
	}
	CHECK(all.find("robots.json") != std::string::npos);
	CHECK(all.find("sponsors.json") != std::string::npos);
}

TEST_CASE("sponsors that tie on every sort key keep the order the query gave them")
{
	const auto dir = make_dir("sponsor-ties");
	content_db db{":memory:"};

	// Forty sponsors sharing tier, sort_order AND name — every key the
	// comparator looks at — but distinguishable by url. The exporter's sort
	// therefore cannot order them, and whatever it does to them is visible in
	// the output.
	//
	// Forty rather than a handful on purpose: libstdc++'s std::sort uses
	// insertion sort below 17 elements, which is incidentally stable, so a
	// smaller case would pass with an unstable sort and prove nothing. This is
	// why the earlier claim that this sort was "unkillable by construction"
	// was wrong — it was unkillable only at the sizes being tested.
	for(int i = 0; i < 40; ++i)
	{
		sponsor_entry s;
		s.name       = "Tied Sponsor";
		s.tier       = "Business";
		s.sort_order = 1;
		s.url        = "https://example.org/" + std::to_string(100 + i);
		db.add_sponsor(s);
	}

	REQUIRE(admin::export_content(db, dir).errors.empty());

	const auto text = read_file(dir / "sponsors.json");

	// Asserted against what the QUERY returned, not against insertion order:
	// that is the actual property — a stable sort leaves rows the comparator
	// cannot distinguish exactly where load_sponsors_all put them — and it
	// holds whatever order SQLite chooses for a full tie.
	std::size_t previous = 0;
	for(const auto& sponsor: db.load_sponsors_all())
	{
		const auto at = text.find(sponsor.url);
		INFO("url out of order: " << sponsor.url);
		REQUIRE(at != std::string::npos);
		CHECK(at >= previous);
		previous = at;
	}
}

TEST_CASE("an export carries no description, even of a fixture that had one")
{
	// Descriptions are tier 2 (alt text per use): they belong to the image
	// list alone. A fixture written before that, carrying "alt" and "credit"
	// beside an image key, seeds its content and nothing else, and the export
	// of what it seeded names neither.
	const auto fixtures = make_dir("described-fixtures");
	const auto out      = make_dir("described-export");
	{
		std::ofstream pages{fixtures / "pages.json"};
		pages << R"({"pages": [{"slug": "frc", "title": "FRC", "nav_label": "FRC", "published": true,
		  "sections": [{"type": "hero", "heading": "Team", "asset_key": "logo.site",
		                "alt": "Fixture alt words for a section", "credit": "Fixture section credit",
		                "decorative": false}]}]})";
		std::ofstream robots{fixtures / "robots.json"};
		robots << R"({"robots": [{"year": 2025, "name": "Rex", "slug": "rex-2025", "season": "Reefscape",
		  "hero_asset_key": "robot.rex.hero", "hero_alt": "Fixture alt words for a robot",
		  "alt": "Fixture alt words for a robot", "credit": "Fixture robot credit"}]})";
		std::ofstream sponsors{fixtures / "sponsors.json"};
		sponsors << R"({"sponsors": [{"name": "Acme", "tier": "Business", "url": "https://acme.example.org",
		  "logo_asset_key": "sponsor.acme", "alt": "Fixture alt words for a logo",
		  "credit": "Fixture logo credit"}]})";
	}

	content_db db{":memory:"};
	const auto seeded = content::seed_from_directory(db, fixtures);
	REQUIRE(seeded.errors.empty());
	REQUIRE(seeded.sections == 1);
	REQUIRE(seeded.robots == 1);
	REQUIRE(seeded.sponsors == 1);

	REQUIRE(admin::export_content(db, out).errors.empty());
	std::string exported;
	for(const auto* file: {"pages.json", "robots.json", "sponsors.json", "events.json"})
	{
		exported += read_file(out / file);
	}
	CHECK(exported.find("logo.site") != std::string::npos);
	for(const auto* words: {"Fixture alt words", "Fixture section credit", "Fixture robot credit",
	                         "Fixture logo credit", "\"alt\"", "\"credit\"", "\"decorative\""})
	{
		INFO(words);
		CHECK(exported.find(words) == std::string::npos);
	}
}

TEST_CASE("a gallery's display survives export and seed, and is written only for a gallery")
{
	const auto dir = make_dir("gallery-display");
	content_db original{":memory:"};
	page_entry page;
	page.slug      = "media";
	page.title     = "Media";
	page.published = true;
	const auto id  = original.add_page(page);

	section_entry strip;
	strip.page_id         = id;
	strip.ordinal         = 1;
	strip.type            = "gallery";
	strip.asset_key       = "2024";
	strip.gallery_display = "strip";
	original.add_section(strip);

	section_entry text;
	text.page_id = id;
	text.ordinal = 2;
	text.type    = "text";
	text.body    = "Words.";
	original.add_section(text);

	REQUIRE(admin::export_content(original, dir).errors.empty());
	auto exported = read_file(dir / "pages.json");
	std::erase_if(exported, [](char c) { return c == ' ' || c == '\n' || c == '\t'; });
	CHECK(exported.find(R"("gallery_display":"strip")") != std::string::npos);
	// One occurrence: the text section carries no display.
	CHECK(exported.find("gallery_display") == exported.rfind("gallery_display"));

	content_db reseeded{":memory:"};
	REQUIRE(content::seed_from_directory(reseeded, dir).errors.empty());
	const auto pages = reseeded.load_pages(false);
	REQUIRE(pages.size() == 1);
	const auto sections = reseeded.load_sections(pages[0].id);
	REQUIRE(sections.size() == 2);
	CHECK(sections[0].gallery_display == "strip");
	CHECK(sections[1].gallery_display == "automatic");
}
