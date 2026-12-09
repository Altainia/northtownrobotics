#include <catch2/catch_test_macros.hpp>

#include <string>

#include "admin/entity_snapshot.hpp"

TEST_CASE("a page and its sections round-trip through JSON")
{
	admin::page_snapshot snap;
	snap.page.id               = 7;
	snap.page.slug             = "frc";
	snap.page.title            = "FRC";
	snap.page.nav_label        = "FRC";
	snap.page.meta_description = "Our FRC team.";
	snap.page.nav_order        = 3;
	snap.page.published        = true;

	section_entry hero;
	hero.id        = 11;
	hero.page_id   = 7;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.heading   = "Team 5098";
	hero.asset_key = "logo.site";
	snap.sections.push_back(hero);

	section_entry text;
	text.id      = 12;
	text.page_id = 7;
	text.ordinal = 2;
	text.type    = "text";
	text.body    = "We are **STING-R**.";
	snap.sections.push_back(text);

	const auto json   = admin::to_json(snap);
	const auto parsed = admin::page_from_json(json);
	REQUIRE(parsed.has_value());

	CHECK(parsed->page.slug == "frc");
	CHECK(parsed->page.title == "FRC");
	CHECK(parsed->page.meta_description == "Our FRC team.");
	CHECK(parsed->page.nav_order == 3);
	CHECK(parsed->page.published);
	REQUIRE(parsed->sections.size() == 2);
	CHECK(parsed->sections[0].type == "hero");
	CHECK(parsed->sections[0].asset_key == "logo.site");
	CHECK(parsed->sections[1].ordinal == 2);
	CHECK(parsed->sections[1].body == "We are **STING-R**.");
}

TEST_CASE("section order is preserved by ordinal, not by array position")
{
	admin::page_snapshot snap;
	snap.page.slug  = "media";
	snap.page.title = "Media";

	section_entry second;
	second.ordinal = 2;
	second.type    = "gallery";
	second.heading = "2024";
	snap.sections.push_back(second);

	section_entry first;
	first.ordinal = 1;
	first.type    = "text";
	first.heading = "Photos";
	snap.sections.push_back(first);

	// A revert writes these straight back, so a snapshot that lost the
	// ordering would silently reorder a page on restore — the one operation
	// whose entire promise is that nothing changes except going back.
	const auto parsed = admin::page_from_json(admin::to_json(snap));
	REQUIRE(parsed.has_value());
	REQUIRE(parsed->sections.size() == 2);
	CHECK(parsed->sections[0].ordinal == 1);
	CHECK(parsed->sections[0].type == "text");
	CHECK(parsed->sections[1].ordinal == 2);
	CHECK(parsed->sections[1].type == "gallery");
}

TEST_CASE("text with quotes, newlines and markup survives a round trip")
{
	admin::page_snapshot snap;
	snap.page.slug  = "home";
	snap.page.title = R"(He said "hello" & left)";

	section_entry s;
	s.ordinal = 1;
	s.type    = "text";
	// Markdown bodies contain newlines and backslashes routinely, and a page
	// title with an ampersand is ordinary editorial copy. A serialiser that
	// mangled either would corrupt content on the first save.
	s.body = "Line one\nLine two\n\n- item \"quoted\"\n- back\\slash";
	snap.sections.push_back(s);

	const auto parsed = admin::page_from_json(admin::to_json(snap));
	REQUIRE(parsed.has_value());
	CHECK(parsed->page.title == R"(He said "hello" & left)");
	REQUIRE(parsed->sections.size() == 1);
	CHECK(parsed->sections[0].body == "Line one\nLine two\n\n- item \"quoted\"\n- back\\slash");
}

TEST_CASE("robots, sponsors and events round-trip")
{
	robot_entry r;
	r.id             = 3;
	r.year           = 2019;
	r.name           = "Tim V2";
	r.slug           = "tim-v2-2019";
	r.season         = "Destination: Deep Space";
	r.description    = "NEEDS-INPUT: the live site does not publish a description.";
	r.specs          = "";
	r.awards         = "";
	r.hero_asset_key = "robot.tim-v2.hero";

	const auto robot = admin::robot_from_json(admin::to_json(r));
	REQUIRE(robot.has_value());
	CHECK(robot->year == 2019);
	CHECK(robot->slug == "tim-v2-2019");
	CHECK(robot->season == "Destination: Deep Space");
	// NEEDS-INPUT markers are content. A serialiser that dropped or
	// "cleaned" them would erase the record of what the team still owes.
	CHECK(robot->description.starts_with("NEEDS-INPUT"));
	CHECK(robot->specs.empty());

	sponsor_entry s;
	s.id             = 4;
	s.name           = "Example Foundation";
	s.tier           = "Foundations";
	s.url            = "https://example.org/give?a=1&b=2";
	s.logo_asset_key = "logo.example";
	s.sort_order     = 2;

	const auto sponsor = admin::sponsor_from_json(admin::to_json(s));
	REQUIRE(sponsor.has_value());
	CHECK(sponsor->tier == "Foundations");
	CHECK(sponsor->url == "https://example.org/give?a=1&b=2");
	CHECK(sponsor->sort_order == 2);

	event_entry e;
	e.id          = 5;
	e.title       = "Greater Kansas City Regional";
	e.starts_at   = Wt::WDateTime{Wt::WDate{2026, 3, 12}, Wt::WTime{8, 30}};
	e.ends_at     = Wt::WDateTime{Wt::WDate{2026, 3, 14}, Wt::WTime{17, 0}};
	e.location    = "Municipal Auditorium";
	e.description = "District event.";
	e.season      = 2026;
	e.kind        = "competition";

	const auto event = admin::event_from_json(admin::to_json(e));
	REQUIRE(event.has_value());
	CHECK(event->starts_at == e.starts_at);
	CHECK(event->ends_at == e.ends_at);
	CHECK(event->season == 2026);
	CHECK(event->kind == "competition");
}

TEST_CASE("an event with no end date round-trips as having none")
{
	// content/events.json is empty today and the live site had no future
	// events, so the first real event will be typed by hand — very likely
	// without an end time. An invalid WDateTime must stay invalid rather
	// than becoming the epoch, which would render as a 1970 date range.
	event_entry e;
	e.title     = "Build session";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
	e.season    = 2027;

	const auto parsed = admin::event_from_json(admin::to_json(e));
	REQUIRE(parsed.has_value());
	CHECK(parsed->starts_at.isValid());
	CHECK_FALSE(parsed->ends_at.isValid());
}

TEST_CASE("an event's three flags round-trip")
{
	event_entry e;
	e.title        = "Regional";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{0, 0}};
	e.ends_at      = Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{0, 0}};
	e.all_day      = true;
	e.has_end_date = true;

	const auto parsed = admin::event_from_json(admin::to_json(e));
	REQUIRE(parsed.has_value());
	CHECK(parsed->all_day);
	CHECK_FALSE(parsed->has_end_time);
	CHECK(parsed->has_end_date);
}

TEST_CASE("a draft JSON without the keys, with a later-day ends_at, keeps both flags true")
{
	// A draft, working copy or History snapshot written before the flags
	// existed. Defaulted to false, its end date and end time would both be
	// dropped by the next publish or revert.
	const auto parsed = admin::event_from_json(
	  R"({"entity_kind":"event","title":"Regional","starts_at":"2026-04-03T16:00","ends_at":"2026-04-05T14:00",)"
	  R"("location":"","description":"","season":2026,"kind":"","published":true})");
	REQUIRE(parsed.has_value());
	CHECK_FALSE(parsed->all_day);
	CHECK(parsed->has_end_time);
	CHECK(parsed->has_end_date);
	CHECK(parsed->ends_at == Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{14, 0}});

	// The same text with no end at all: nothing set.
	const auto open_ended = admin::event_from_json(
	  R"({"entity_kind":"event","title":"Build","starts_at":"2026-04-03T16:00","ends_at":"","season":2026})");
	REQUIRE(open_ended.has_value());
	CHECK_FALSE(open_ended->has_end_time);
	CHECK_FALSE(open_ended->has_end_date);
}

TEST_CASE("malformed JSON yields nothing rather than a default entity")
{
	// A corrupted snapshot must not restore as an empty page — that would
	// blank a page's content and record the blanking as a successful revert.
	CHECK_FALSE(admin::page_from_json("not json at all").has_value());
	CHECK_FALSE(admin::page_from_json("").has_value());
	CHECK_FALSE(admin::robot_from_json("{").has_value());
	CHECK_FALSE(admin::event_from_json("[]").has_value());
}

TEST_CASE("entity kinds round-trip through their stored strings")
{
	for(const auto kind: {admin::entity_kind::page,
	                      admin::entity_kind::robot,
	                      admin::entity_kind::sponsor,
	                      admin::entity_kind::event})
	{
		const auto text = admin::to_string(kind);
		CHECK_FALSE(text.empty());

		const auto parsed = admin::entity_kind_from_string(text);
		REQUIRE(parsed.has_value());
		CHECK(*parsed == kind);
	}

	// Stored as text so the table is legible when read by hand, and an
	// unknown value is rejected rather than coerced — a coerced kind would
	// revert the wrong entity.
	CHECK_FALSE(admin::entity_kind_from_string("staff").has_value());
	CHECK_FALSE(admin::entity_kind_from_string("").has_value());
}

TEST_CASE("cross-type payloads are rejected by every parser but their own")
{
	// robot_entry and sponsor_entry both have a "name" field. Gating a
	// parser on the presence of a data field it happens to share with
	// another type lets that other type's JSON through as a fabricated
	// entity of the wrong kind — sponsor_from_json(to_json(some_robot))
	// used to return a plausible-looking sponsor built from robot data.
	// Task 11's revert selects one of these four parsers from a stored
	// entity_kind and writes the result straight to the live database, so
	// this is checked for all twelve ordered pairs, not just the one that
	// was found to collide.
	admin::page_snapshot page_snap;
	page_snap.page.slug  = "frc";
	page_snap.page.title = "FRC";

	robot_entry robot;
	robot.slug = "tim-v2-2019";
	robot.name = "Tim V2";

	sponsor_entry sponsor;
	sponsor.name = "Example Foundation";
	sponsor.tier = "Foundations";

	event_entry event;
	event.title  = "Greater Kansas City Regional";
	event.season = 2026;

	const auto page_json    = admin::to_json(page_snap);
	const auto robot_json   = admin::to_json(robot);
	const auto sponsor_json = admin::to_json(sponsor);
	const auto event_json   = admin::to_json(event);

	// Each type's own parser still accepts its own JSON.
	CHECK(admin::page_from_json(page_json).has_value());
	CHECK(admin::robot_from_json(robot_json).has_value());
	CHECK(admin::sponsor_from_json(sponsor_json).has_value());
	CHECK(admin::event_from_json(event_json).has_value());

	// A page snapshot fed to the other three.
	CHECK_FALSE(admin::robot_from_json(page_json).has_value());
	CHECK_FALSE(admin::sponsor_from_json(page_json).has_value());
	CHECK_FALSE(admin::event_from_json(page_json).has_value());

	// A robot fed to the other three.
	CHECK_FALSE(admin::page_from_json(robot_json).has_value());
	CHECK_FALSE(admin::sponsor_from_json(robot_json).has_value());
	CHECK_FALSE(admin::event_from_json(robot_json).has_value());

	// A sponsor fed to the other three.
	CHECK_FALSE(admin::page_from_json(sponsor_json).has_value());
	CHECK_FALSE(admin::robot_from_json(sponsor_json).has_value());
	CHECK_FALSE(admin::event_from_json(sponsor_json).has_value());

	// An event fed to the other three.
	CHECK_FALSE(admin::page_from_json(event_json).has_value());
	CHECK_FALSE(admin::robot_from_json(event_json).has_value());
	CHECK_FALSE(admin::sponsor_from_json(event_json).has_value());
}

TEST_CASE("page_from_json reads section ids when present and 0 when absent")
{
	admin::page_snapshot snap;
	snap.page.slug = "frc";
	section_entry a;
	a.id      = 41;
	a.ordinal = 1;
	a.type    = "text";
	snap.sections.push_back(a);

	const auto with_ids = admin::page_from_json(admin::to_json(snap));
	REQUIRE(with_ids.has_value());
	REQUIRE(with_ids->sections.size() == 1);
	CHECK(with_ids->sections[0].id == 41);

	const auto without = admin::page_from_json(
	  R"({"entity_kind":"page","page":{"slug":"frc"},"sections":[{"ordinal":1,"type":"text"}]})");
	REQUIRE(without.has_value());
	REQUIRE(without->sections.size() == 1);
	CHECK(without->sections[0].id == 0);
}

TEST_CASE("entity_snapshot: robot, sponsor and event json without \"published\" reads as published; with false reads false")
{
	// Every snapshot in the history was written before the column existed,
	// and described a row that was on the site.
	const auto robot = admin::robot_from_json(R"({"entity_kind":"robot","slug":"tim-2016","name":"Tim"})");
	REQUIRE(robot.has_value());
	CHECK(robot->published);
	const auto sponsor = admin::sponsor_from_json(R"({"entity_kind":"sponsor","name":"Alpha Inc"})");
	REQUIRE(sponsor.has_value());
	CHECK(sponsor->published);
	const auto event = admin::event_from_json(R"({"entity_kind":"event","title":"Kickoff"})");
	REQUIRE(event.has_value());
	CHECK(event->published);

	// And Not on site is written and read back, for each kind.
	robot_entry hidden_robot;
	hidden_robot.slug      = "new-robot";
	hidden_robot.name      = "Untitled robot";
	hidden_robot.published = false;
	const auto r           = admin::robot_from_json(admin::to_json(hidden_robot));
	REQUIRE(r.has_value());
	CHECK_FALSE(r->published);

	sponsor_entry hidden_sponsor;
	hidden_sponsor.name      = "Untitled sponsor";
	hidden_sponsor.published = false;
	const auto s             = admin::sponsor_from_json(admin::to_json(hidden_sponsor));
	REQUIRE(s.has_value());
	CHECK_FALSE(s->published);

	event_entry hidden_event;
	hidden_event.title     = "Untitled event";
	hidden_event.published = false;
	const auto e           = admin::event_from_json(admin::to_json(hidden_event));
	REQUIRE(e.has_value());
	CHECK_FALSE(e->published);

	// An explicit false in hand-written JSON too, not only our own output.
	const auto explicit_false =
	  admin::robot_from_json(R"({"entity_kind":"robot","slug":"x","name":"X","published":false})");
	REQUIRE(explicit_false.has_value());
	CHECK_FALSE(explicit_false->published);
}

TEST_CASE("a gallery section's display round-trips, and a snapshot without it reads automatic")
{
	admin::page_snapshot snap;
	snap.page.slug  = "media";
	snap.page.title = "Media";

	section_entry gallery;
	gallery.id              = 21;
	gallery.ordinal         = 1;
	gallery.type            = "gallery";
	gallery.asset_key       = "2024";
	gallery.gallery_display = "strip";
	snap.sections.push_back(gallery);

	const auto parsed = admin::page_from_json(admin::to_json(snap));
	REQUIRE(parsed.has_value());
	REQUIRE(parsed->sections.size() == 1);
	CHECK(parsed->sections[0].gallery_display == "strip");

	// History, a draft or a working copy from before the setting existed.
	const auto old = admin::page_from_json(
	  R"({"entity_kind":"page","page":{"slug":"media","title":"Media"},)"
	  R"("sections":[{"id":21,"ordinal":1,"type":"gallery","heading":"","body":"","asset_key":"2024"}]})");
	REQUIRE(old.has_value());
	REQUIRE(old->sections.size() == 1);
	CHECK(old->sections[0].gallery_display == "automatic");

	// A value this build does not know is automatic, never kept as typed.
	const auto odd = admin::page_from_json(
	  R"({"entity_kind":"page","page":{"slug":"media","title":"Media"},)"
	  R"("sections":[{"id":21,"ordinal":1,"type":"gallery","asset_key":"2024","gallery_display":"carousel"}]})");
	REQUIRE(odd.has_value());
	CHECK(odd->sections[0].gallery_display == "automatic");
}
