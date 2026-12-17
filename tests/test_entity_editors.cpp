#include <regex>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <algorithm>
#include <filesystem>
#include <set>
#include <string>

#include <Wt/WAnchor.h>
#include <Wt/WCheckBox.h>

#include "admin/admin_shell.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/list_order.hpp"
#include "admin/event_editor.hpp"
#include "admin/robot_editor.hpp"
#include "md_toolbar_check.hpp"
#include "admin/sponsor_editor.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/team_clock.hpp"
#include "widgets/date_text.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/modal_dialog.hpp"
#include "content/section_types.hpp"
#include "media/manifest_document.hpp"
#include "put_copy.hpp"
#include "toast_capture.hpp"

namespace
{
	// What a control actually holds, rather than what the surrounding markup
	// suggests it holds.
	//
	// Every assertion about an empty field needs this: an absent substring in
	// the rendered page proves nothing, because a control with the wrong value
	// and a control that was never rendered look identical from outside. This
	// anchors to the element under test, which is the thing three consecutive
	// tasks on this branch got wrong in the other direction — asserting on a
	// substring that a nav label or an aria-label happened to satisfy.
	std::string value_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->valueText().toUTF8();
	}

	std::size_t count_of(const std::string& html, const std::string& needle)
	{
		std::size_t found = 0;
		for(auto at = html.find(needle); at != std::string::npos; at = html.find(needle, at + 1))
		{
			++found;
		}
		return found;
	}

	// The document outline, in the order the headings appear.
	//
	// "<h" also begins "<html" and "<hr", so the level digit is what decides;
	// a closing "</h2>" does not match at all.
	std::vector<int> heading_levels(const std::string& html)
	{
		std::vector<int> levels;
		for(std::size_t at = 0; (at = html.find("<h", at)) != std::string::npos; ++at)
		{
			if(at + 2 < html.size() && html[at + 2] >= '1' && html[at + 2] <= '6')
			{
				levels.push_back(html[at + 2] - '0');
			}
		}
		return levels;
	}
	// A robot editor's Publish… and its confirmation, as a browser without
	// JavaScript answers them (the question is in #editor-confirm).
	void publish_robot(Wt::WWidget& editor)
	{
		click(editor, "publish-robot");
		click(editor, "publish-confirm");
	}

	void delete_robot(Wt::WWidget& editor)
	{
		click(editor, "delete-robot");
		click(editor, "delete-robot-confirm");
	}

	// A sponsor editor's Publish… and its confirmation, which submits the
	// working copy to the draft and then publishes it.
	void publish_sponsor(Wt::WWidget& editor)
	{
		click(editor, "publish-sponsor");
		click(editor, "publish-confirm");
	}

	void delete_sponsor(Wt::WWidget& editor)
	{
		click(editor, "delete-sponsor");
		click(editor, "delete-sponsor-confirm");
	}

	// An event editor's Publish… and its confirmation, which submits the
	// working copy to the draft and then publishes it.
	void publish_event(Wt::WWidget& editor)
	{
		click(editor, "publish-event");
		click(editor, "publish-confirm");
	}

	void delete_event(Wt::WWidget& editor)
	{
		click(editor, "delete-event");
		click(editor, "delete-event-confirm");
	}

	// Ticks or unticks a box, as a post carrying the visitor's choice does.
	void tick(Wt::WWidget& root, const std::string& id, bool checked)
	{
		auto* const box = find_by_id<Wt::WCheckBox>(root, id);
		REQUIRE(box != nullptr);
		box->setChecked(checked);
	}

	bool ticked(Wt::WWidget& root, const std::string& id)
	{
		auto* const box = find_by_id<Wt::WCheckBox>(root, id);
		REQUIRE(box != nullptr);
		return box->isChecked();
	}
} // namespace

// ── What the brief pins ───────────────────────────────────────────────────────

TEST_CASE("the sponsor editor offers a tier picker, not a free-text field")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sponsor_entry  s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// sponsors_section.cpp renders exactly three tiers and a sponsor whose
	// tier matches none of them renders NOWHERE — no error, no warning, just
	// absent. A free-text field makes that a one-typo mistake.
	CHECK(html.find("<select") != std::string::npos);
	for(const auto tier: content::sponsor_tiers)
	{
		INFO("tier: " << tier);
		CHECK(html.find(std::string{tier}) != std::string::npos);
	}
}

TEST_CASE("a sponsor whose stored tier is unrenderable is flagged in the editor")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sponsor_entry  s;
	s.name = "Typo Inc";
	s.tier = "Busines";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The picker cannot represent this value, so silently selecting the
	// first tier would change the sponsor's tier as a side effect of opening
	// the editor. Say so instead.
	CHECK(html.find("not shown on the site") != std::string::npos);
}

TEST_CASE("the robot editor keeps NEEDS-INPUT markers intact")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	robot_entry    r;
	r.year        = 2014;
	r.name        = "Robbie";
	r.slug        = "robbie-2014";
	r.description = "NEEDS-INPUT: the live page sits behind a member login.";
	r.id          = fx.content.add_robot(r);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The 35 NEEDS-INPUT markers record what the team owes. An editor that
	// hid or "cleaned" them would erase the record, and the README's
	// grep-based inventory would silently shrink.
	CHECK(html.find("NEEDS-INPUT") != std::string::npos);

	// Anchored to the control, not to the page: the marker appearing anywhere
	// in the markup would also be satisfied by a help text mentioning it.
	CHECK(value_of(*ed, "robot-description") == r.description);

	// Each of the three Markdown fields has the toolbar (ui::md_editor).
	for(const auto* field: {"robot-description", "robot-specs", "robot-awards"})
	{
		test_support::check_md_toolbar(html, field, field);
	}

	// The slug help is a <p>, not a bare <div>. setInline(false) alone gives a
	// <div>, and a paragraph of prose emitted as one is not what a screen
	// reader's "next paragraph" command moves to — which is why
	// editor_widgets.hpp has add_paragraph at all. Four help-text sites in this
	// branch bypassed it and emitted the <div>; axe does not flag this, so
	// nothing else would notice it coming back.
	CHECK(html.find("<p id=\"robot-slug-help\"") != std::string::npos);
	// The rule stays visible; what the slug is for is behind its "?".
	CHECK(html.find("Lowercase letters, digits and hyphens only.") != std::string::npos);
	CHECK(html.find("id=\"robot-slug-help-button\"") != std::string::npos);
	CHECK(html.find("Its gallery is the album with the same name, and moves with it when published.") !=
	      std::string::npos);
}

TEST_CASE("the event editor accepts an event with no end time")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	event_entry    e;
	e.title     = "Build session";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
	e.season    = 2027;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// content/events.json is empty, so the first real event is typed by
	// hand — very likely a weekly build session with no end time. An empty
	// end field must render empty, not as a 1970 date.
	CHECK(html.find("1970") == std::string::npos);
	CHECK(html.find("Ends at") != std::string::npos);

	// The two checks above are the brief's, and neither is sufficient on its
	// own: Wt formats an INVALID WDateTime as the literal "Null" rather than as
	// an epoch, so dropping the isValid() guard renders "Null" into the field
	// and still passes both. This is the assertion that fails when the guard
	// goes, and the start field beside it proves an empty Ends is not simply an
	// editor that renders no values at all.
	CHECK(value_of(*ed, "event-end-time").empty());
	CHECK(value_of(*ed, "event-date") == "2026-09-01");
	CHECK(value_of(*ed, "event-start-time") == "18:00");
	CHECK_FALSE(ticked(*ed, "event-all-day"));
	CHECK_FALSE(ticked(*ed, "event-has-end-time"));
	CHECK_FALSE(ticked(*ed, "event-ends-later-day"));
}

TEST_CASE("the event editor's pickers are native date and time inputs, and its boxes switches")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	event_entry    e;
	e.title     = "Build session";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
	e.season    = 2027;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);
	CHECK(count_of(html, "type=\"date\"") == 2);
	CHECK(count_of(html, "type=\"time\"") == 2);
	// Without JavaScript an unticked Wt box could never be unticked.
	for(const auto* const id: {"event-all-day", "event-has-end-time", "event-ends-later-day"})
	{
		INFO(id);
		CHECK(dynamic_cast<ui::form_switch*>(find_by_id<Wt::WCheckBox>(*ed, id)) != nullptr);
		CHECK(std::regex_search(html, std::regex{std::string{"<input[^>]*id=\""} + id + "\"[^>]*role=\"switch\""}));
	}
	// The words are a <label for> beside the switch, not a label around it.
	CHECK(std::regex_search(html, std::regex{"<label[^>]*for=\"event-all-day\"[^>]*>(<span[^>]*>)?All day<"}));
	CHECK(std::regex_search(
	  html, std::regex{"<label[^>]*for=\"event-has-end-time\"[^>]*>(<span[^>]*>)?Has an end time<"}));
	// The script's hooks: which fields each box clears.
	CHECK(html.find("data-part-clears=\"event-start-time event-has-end-time event-end-time\"") != std::string::npos);
	CHECK(html.find("data-part-clears=\"event-end-time\"") != std::string::npos);
	CHECK(html.find("data-part-clears=\"event-end-date\"") != std::string::npos);
}

TEST_CASE("the event editor shows an all-day event over several days as dates only")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	event_entry    e;
	e.title        = "Regional";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{0, 0}};
	e.ends_at      = Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{0, 0}};
	e.all_day      = true;
	e.has_end_date = true;
	e.season       = 2026;
	e.id           = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	CHECK(ticked(*ed, "event-all-day"));
	CHECK(value_of(*ed, "event-date") == "2026-04-03");
	CHECK(value_of(*ed, "event-start-time").empty());
	CHECK_FALSE(ticked(*ed, "event-has-end-time"));
	CHECK(value_of(*ed, "event-end-time").empty());
	CHECK(ticked(*ed, "event-ends-later-day"));
	CHECK(value_of(*ed, "event-end-date") == "2026-04-05");

	// The list shows what the editor takes, with "all day" where there is
	// no time.
	const auto listed = render(*admin::make_event_list(ctx));
	CHECK(listed.find(">2026-04-03, all day<") != std::string::npos);
	CHECK(listed.find(">2026-04-05, all day<") != std::string::npos);
}

TEST_CASE("the event list shows a timed event's start and end in the editor's formats")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	event_entry    e;
	e.title        = "Build";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{16, 0}};
	e.ends_at      = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{18, 30}};
	e.has_end_time = true;
	e.season       = 2026;
	fx.content.add_event(e);

	auto       ctx    = fx.context();
	const auto listed = render(*admin::make_event_list(ctx));
	CHECK(listed.find(">2026-04-03 16:00<") != std::string::npos);
	CHECK(listed.find(">18:30<") != std::string::npos);
}

TEST_CASE("the event list retains past events")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	event_entry    past;
	past.title     = "2024 Regional";
	past.starts_at = Wt::WDateTime{Wt::WDate{2024, 3, 1}, Wt::WTime{9, 0}};
	past.season    = 2024;
	fx.content.add_event(past);

	auto       ctx  = fx.context();
	auto       list = admin::make_event_list(ctx);
	const auto html = render(*list);

	// /upcoming-events filters to the future. The editor must not, or an
	// event with a typo in its date becomes uneditable the moment it passes.
	CHECK(html.find("2024 Regional") != std::string::npos);
}

TEST_CASE("an unknown entity id yields no editor")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	auto           ctx = fx.context();

	CHECK(admin::make_robot_editor(9999, ctx) == nullptr);
	CHECK(admin::make_sponsor_editor(9999, ctx) == nullptr);
	CHECK(admin::make_event_editor(9999, ctx) == nullptr);
}

// ── Routing ───────────────────────────────────────────────────────────────────

TEST_CASE("the three entity editors answer on their own paths and nowhere else")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	robot_entry    r;
	r.name = "Robbie";
	r.slug = "robbie-2014";
	r.year = 2014;
	r.id   = fx.content.add_robot(r);

	auto ctx = fx.context();

	CHECK(admin::render_admin_screen("/admin/robots", ctx) != nullptr);
	CHECK(admin::render_admin_screen("/admin/sponsors", ctx) != nullptr);
	CHECK(admin::render_admin_screen("/admin/events", ctx) != nullptr);
	CHECK(admin::render_admin_screen("/admin/robots/" + std::to_string(r.id), ctx) != nullptr);

	// Everything that is not exactly an id resolves to nothing, which routing
	// turns into the site's 404. std::stoi would have accepted "12x" as 12 and
	// thrown outright on "abc" — inside a page controller that is a 500 where a
	// 404 was the answer.
	CHECK(admin::render_admin_screen("/admin/robots/abc", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/robots/" + std::to_string(r.id) + "x", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/robots/", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/robots/" + std::to_string(r.id) + "/edit", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/sponsors/9999", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/events/9999", ctx) == nullptr);
}

// ── Driving the controls ──────────────────────────────────────────────────────
//
// Everything above renders a screen and reads the markup. None of it presses a
// button, so none of it reaches the properties that carry consequences: what a
// revision holds, what a refused slug leaves behind, and whether opening an
// editor can rewrite the row it opened. Those are below, and each was confirmed
// to fail with the guard it covers removed.

TEST_CASE("a robot publish records the state it replaced, not the state it produced")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	robot_entry r;
	r.name = "Robbie";
	r.slug = "robbie-2014";
	r.year = 2014;
	r.id   = fx.content.add_robot(r);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "robot-name", "Robbie the Second");
	click(*ed, "save-draft");
	// A draft: the live robot is as it was until it is published.
	CHECK(fx.content.find_robot_by_id(r.id)->name == "Robbie");
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, r.id).empty());
	publish_robot(*ed);

	const auto saved = fx.content.find_robot_by_id(r.id);
	REQUIRE(saved.has_value());
	CHECK(saved->name == "Robbie the Second");

	const auto history = fx.revisions.history_for(admin::entity_kind::robot, r.id);
	REQUIRE(history.size() == 1);

	// The whole value of a revision is that reverting to it restores what was
	// there before. A snapshot taken after the write would be a copy of the
	// thing it is meant to undo, and this is the only assertion that can tell
	// the two apart.
	CHECK(history.front().snapshot_json.find("Robbie the Second") == std::string::npos);
	CHECK(history.front().snapshot_json.find("Robbie") != std::string::npos);
	CHECK(history.front().summary.find("name") != std::string::npos);
}

TEST_CASE("a duplicate robot slug is refused and leaves the robot untouched")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	robot_entry first;
	first.name = "Robbie";
	first.slug = "robbie-2014";
	first.year = 2014;
	first.id   = fx.content.add_robot(first);

	robot_entry second;
	second.name = "Bolt";
	second.slug = "bolt-2015";
	second.year = 2015;
	second.id   = fx.content.add_robot(second);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(second.id, ctx);
	REQUIRE(ed != nullptr);

	// content_db::find_robot resolves a slug through Dbo's resultValue(), which
	// throws on a multi-row result: two robots sharing a slug takes BOTH of
	// their pages down with a 500, not one of them quietly off the site.
	type_into(*ed, "robot-slug", "robbie-2014");
	type_into(*ed, "robot-name", "Should not be written either");
	click(*ed, "save-draft");
	// Not even into a draft.
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, second.id).has_value());

	const auto after = fx.content.find_robot_by_id(second.id);
	REQUIRE(after.has_value());
	CHECK(after->slug == "bolt-2015");
	// Refused before the write, so nothing on the form landed — not just the
	// slug.
	CHECK(after->name == "Bolt");
	CHECK(text_of(*ed, "robot-slug-error").find("already uses") != std::string::npos);

	// And no revision: nothing happened, so history must not claim otherwise.
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, second.id).empty());
}

namespace
{
	// One photo in `album`, with its asset and file, so validate_manifest
	// accepts the document.
	void seed_album_photo(editor_fixture& fx, media::manifest_document& doc, const std::string& album, int n)
	{
		const auto key  = "robot.photo." + album + "." + std::to_string(n);
		const auto file = "img/photo-" + album + "-" + std::to_string(n) + ".png";
		fx.write_media_file(file);
		doc.assets.push_back(asset_entry{.key = key, .path = file});
		doc.media_items.push_back(
		  media_item_entry{.year = 2024, .album = album, .caption = "", .asset_key = key, .ordinal = n});
	}

	std::size_t photos_in(editor_fixture& fx, const std::string& album)
	{
		const auto loaded = fx.manifest.load();
		return static_cast<std::size_t>(
		  std::ranges::count_if(loaded.document.media_items, [&](const auto& item) { return item.album == album; }));
	}
} // namespace

TEST_CASE("renaming a robot's slug takes its gallery with it")
{
	// A robot's Gallery is the album named by its slug: a rename used to leave
	// every photo behind in the old album, on no page, with "Saved." on screen.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	robot_entry robot;
	robot.name = "Tim";
	robot.slug = "tim";
	robot.year = 2024;
	robot.id   = fx.content.add_robot(robot);

	media::manifest_document doc;
	seed_album_photo(fx, doc, "tim", 1);
	seed_album_photo(fx, doc, "tim", 2);
	REQUIRE(fx.seed_manifest(doc).ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-slug", "tim-2024");
	click(*ed, "save-draft");
	// The draft does not move it: the robot's page still shows it.
	CHECK(photos_in(fx, "tim") == 2);
	publish_robot(*ed);

	CHECK(fx.content.find_robot_by_id(robot.id)->slug == "tim-2024");
	CHECK(photos_in(fx, "tim") == 0);
	CHECK(photos_in(fx, "tim-2024") == 2);
	CHECK(fx.media.load_album("tim-2024").size() == 2);
}

TEST_CASE("a robot slug whose album already holds photos is refused")
{
	// Moving into it would merge two galleries into one, with no way to tell
	// them apart afterwards.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	robot_entry robot;
	robot.name = "Tim";
	robot.slug = "tim";
	robot.year = 2024;
	robot.id   = fx.content.add_robot(robot);

	media::manifest_document doc;
	seed_album_photo(fx, doc, "tim", 1);
	seed_album_photo(fx, doc, "old-tim", 2);
	REQUIRE(fx.seed_manifest(doc).ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-slug", "old-tim");
	click(*ed, "save-draft");

	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot.id).has_value());
	CHECK(fx.content.find_robot_by_id(robot.id)->slug == "tim");
	CHECK(photos_in(fx, "tim") == 1);
	CHECK(photos_in(fx, "old-tim") == 1);
	CHECK(text_of(*ed, "robot-slug-error").find("photos") != std::string::npos);
}

TEST_CASE("a robot slug carrying a separator is refused")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	robot_entry r;
	r.name = "Robbie";
	r.slug = "robbie-2014";
	r.year = 2014;
	r.id   = fx.content.add_robot(r);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);

	// /robots/robbie/../admin parses as three segments and reaches no robot at
	// all. slugify() is what derived every existing slug, so anything it would
	// change is something no URL can carry.
	type_into(*ed, "robot-slug", "Robbie/../admin");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, r.id).has_value());

	CHECK(fx.content.find_robot_by_id(r.id)->slug == "robbie-2014");
	CHECK_FALSE(text_of(*ed, "robot-slug-error").empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, r.id).empty());

	// An empty name is refused on its own field, not silently written.
	type_into(*ed, "robot-slug", "robbie-2014");
	type_into(*ed, "robot-name", "   ");
	click(*ed, "save-draft");
	CHECK(fx.content.find_robot_by_id(r.id)->name == "Robbie");
	CHECK_FALSE(text_of(*ed, "robot-name-error").empty());
}

TEST_CASE("the robots list creates a robot and the editor deletes it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// A real signed-in administrator: the editor re-reads this account's row
	// before it deletes anything, so a session with no row behind it is one
	// the delete control now refuses to act for.
	const auto me   = fx.sign_in_as(auth::role::admin);
	auto       ctx  = fx.context();
	auto       list = admin::make_robot_list(ctx);
	REQUIRE(list != nullptr);

	CHECK(fx.content.load_robots().empty());
	click(*list, "new-robot");

	// A generated slug, unique against what is already there, so the new row
	// cannot be the one that takes both robots' pages down.
	const auto created = fx.content.load_robots();
	REQUIRE(created.size() == 1);
	CHECK(created.front().slug == "new-robot");

	// Pressed a SECOND time without renaming the first. The generated slug has
	// to step aside for the row already holding it, and the only assertion that
	// can tell a working uniqueness loop from a missing one is this: against an
	// empty database "new-robot" is correct either way.
	//
	// Two robots on one slug is not a cosmetic clash. content_db::find_robot
	// resolves through Dbo's resultValue(), which THROWS on a multi-row result,
	// so BOTH robot pages answer 500 — and this is the one path that can reach
	// that state without a coach typing anything at all.
	click(*list, "new-robot");

	auto both = fx.content.load_robots();
	REQUIRE(both.size() == 2);
	CHECK(both.front().slug != both.back().slug);
	CHECK(fx.content.find_robot("new-robot", false).has_value());
	CHECK(fx.content.find_robot("new-robot-2", false).has_value());
	// Both start Not on site: no "Untitled robot" is live from the moment it
	// is created, so the public read finds neither.
	CHECK_FALSE(both.front().published);
	CHECK_FALSE(both.back().published);
	CHECK_FALSE(fx.content.find_robot("new-robot").has_value());

	// Working copies of both robots, two people's of the one deleted.
	REQUIRE(
	  test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, created.front().id, admin::draft_payload{}));
	REQUIRE(test_support::put_copy(fx.drafts, me + 100, admin::entity_kind::robot, created.front().id,
	                               admin::draft_payload{}));
	const auto other = fx.content.find_robot("new-robot-2", false);
	REQUIRE(other.has_value());
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, other->id, admin::draft_payload{}));

	auto ed = admin::make_robot_editor(created.front().id, ctx);
	REQUIRE(ed != nullptr);
	// Asked first: nothing is deleted by the first press.
	click(*ed, "delete-robot");
	CHECK(fx.content.load_robots().size() == 2);
	CHECK(text_of(*ed, "editor-confirm-question") ==
	      "Delete the robot 'Untitled robot'? It leaves the site at once, with its draft.");
	click(*ed, "delete-robot-confirm");

	// Only the one whose editor was open. delete_robot matches on id alone, so
	// "the other robot is still here" is the half of the assertion that would
	// catch a delete scoped too widely.
	const auto remaining = fx.content.load_robots();
	REQUIRE(remaining.size() == 1);
	CHECK(remaining.front().slug == "new-robot-2");
	CHECK_FALSE(fx.content.find_robot_by_id(created.front().id).has_value());
	// Every working copy of it went with it; the other robot's stays.
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, created.front().id).has_value());
	CHECK_FALSE(fx.drafts.find_unsaved(me + 100, admin::entity_kind::robot, created.front().id).has_value());
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::robot, remaining.front().id).has_value());

	// The delete is the last moment the robot's content exists, so the revision
	// has to hold it — otherwise the history screen records a deletion whose
	// subject it cannot name.
	const auto history = fx.revisions.history_for(admin::entity_kind::robot, created.front().id);
	REQUIRE(history.size() == 1);
	CHECK(history.front().snapshot_json.find("Untitled robot") != std::string::npos);
	CHECK(history.front().summary.find("Deleted") != std::string::npos);
}

TEST_CASE("opening and saving a sponsor never rewrites a tier the picker cannot represent")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	sponsor_entry s;
	s.name = "Typo Inc";
	s.tier = "Busines";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);

	// A save made for a completely unrelated reason. A picker defaulted to the
	// first tier would move this sponsor into "Business" here, destroying the
	// only evidence of what the typo was — and the coach would have no way to
	// know it happened, because the sponsor would start rendering.
	type_into(*ed, "sponsor-url", "https://example.com");
	publish_sponsor(*ed);

	const auto after = fx.content.find_sponsor_by_id(s.id);
	REQUIRE(after.has_value());
	CHECK(after->url == "https://example.com");
	CHECK(after->tier == "Busines");
	CHECK_FALSE(admin::tier_is_renderable(after->tier));

	const auto history = fx.revisions.history_for(admin::entity_kind::sponsor, s.id);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary.find("tier") == std::string::npos);

	// An empty name is refused on its own field rather than written. A sponsor
	// card with no name renders as a bare logo, or as nothing at all when there
	// is no logo either.
	type_into(*ed, "sponsor-name", "   ");
	click(*ed, "save-draft");
	CHECK(fx.content.find_sponsor_by_id(s.id)->name == "Typo Inc");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, s.id).has_value());
	CHECK_FALSE(text_of(*ed, "sponsor-name-error").empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, s.id).size() == 1);
}

TEST_CASE("choosing a tier from the picker writes exactly that tier")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	sponsor_entry s;
	s.name = "Typo Inc";
	s.tier = "Busines";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);

	// The unrepresentable tier sits at index 0 as a "keep it" entry, so every
	// real tier is one index further down than its position in the array. Set
	// by TEXT rather than by index, so the test is not a copy of the arithmetic
	// it is checking.
	type_into(*ed, "sponsor-tier", "Education");
	publish_sponsor(*ed);

	const auto after = fx.content.find_sponsor_by_id(s.id);
	REQUIRE(after.has_value());
	CHECK(after->tier == "Education");
	CHECK(admin::tier_is_renderable(after->tier));

	// And the sponsor now actually reaches the public page, which is the whole
	// point of the picker: load_sponsors_by_tier is what sponsors_section.cpp
	// calls, and it is the query a typo makes return nothing.
	const auto in_tier = fx.content.load_sponsors_by_tier("Education");
	REQUIRE(in_tier.size() == 1);
	CHECK(in_tier.front().id == s.id);
}

TEST_CASE("the sponsor Website field completes a bare domain and refuses a script")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	sponsor_entry s;
	s.name = "Acme";
	s.tier = "Business";
	s.url  = "https://acme.example.org";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "sponsor-url", "acme.com");
	publish_sponsor(*ed);
	CHECK(fx.content.find_sponsor_by_id(s.id)->url == "https://acme.com");

	type_into(*ed, "sponsor-url", "javascript:fetch('/admin')");
	click(*ed, "save-draft");
	CHECK(fx.content.find_sponsor_by_id(s.id)->url == "https://acme.com");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, s.id).has_value());
	CHECK_FALSE(text_of(*ed, "sponsor-url-error").empty());
}

TEST_CASE("a sponsor whose tier the site renders gets no sentinel and keeps its tier")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	sponsor_entry s;
	s.name = "Example Foundation";
	// Deliberately NOT the first tier. "Business" is index 0, which is also
	// where a picker that wrongly carried a sentinel would land — so a test
	// written against the first tier passes whether the offset is right or not.
	s.tier = "Foundations";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The picker starts on the tier the sponsor actually has. A sentinel added
	// unconditionally shifts every real tier down one, so a Foundations sponsor
	// would open pre-selecting Business — and the coach has no way to notice,
	// because that is what the form would then say the sponsor is.
	CHECK(html.find("<option value=\"1\" selected") != std::string::npos);
	CHECK(html.find("not shown on the site") == std::string::npos);
	CHECK(html.find("Keep unrecognized tier") == std::string::npos);

	// And a save touching nothing else leaves the tier where it was.
	type_into(*ed, "sponsor-url", "https://example.org");
	publish_sponsor(*ed);

	const auto after = fx.content.find_sponsor_by_id(s.id);
	REQUIRE(after.has_value());
	CHECK(after->tier == "Foundations");
	CHECK(after->url == "https://example.org");

	// An explicit change to a different tier lands on that tier, not one index
	// away from it and not silently out of range.
	auto reopened = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(reopened != nullptr);
	type_into(*reopened, "sponsor-tier", "Education");
	publish_sponsor(*reopened);
	CHECK(fx.content.find_sponsor_by_id(s.id)->tier == "Education");

	// The revision holds the state the save REPLACED, not the state it made.
	// Without this a revert would restore the tier the sponsor already has —
	// a revert reporting success while changing nothing.
	const auto history = fx.revisions.history_for(admin::entity_kind::sponsor, s.id);
	REQUIRE(history.size() == 2);
	CHECK(history.front().snapshot_json.find("Foundations") != std::string::npos);
	CHECK(history.front().snapshot_json.find("Education") == std::string::npos);
	CHECK(history.front().summary.find("Education") != std::string::npos);
}

TEST_CASE("the sponsors list says which sponsors the site cannot show")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sponsor_entry  good;
	good.name = "Real Sponsor";
	good.tier = "Business";
	fx.content.add_sponsor(good);

	sponsor_entry bad;
	bad.name = "Typo Inc";
	bad.tier = "Busines";
	fx.content.add_sponsor(bad);

	auto       ctx  = fx.context();
	auto       list = admin::make_sponsor_list(ctx);
	const auto html = render(*list);

	// load_sponsors_all(), not the per-tier query: a sponsor omitted from this
	// list is one nobody can fix, and the mistyped row is precisely the one
	// somebody opened the screen for.
	CHECK(html.find("Typo Inc") != std::string::npos);
	CHECK(html.find("Real Sponsor") != std::string::npos);
	// In words, and on exactly ONE row. A red dot is invisible to a screen
	// reader and fails WCAG 1.4.1; a count rather than a bare find is what
	// distinguishes "the mistyped row is flagged" from "every row is".
	std::size_t flagged = 0;
	for(auto at = html.find("tier not shown"); at != std::string::npos; at = html.find("tier not shown", at + 1))
	{
		++flagged;
	}
	CHECK(flagged == 1);

	CHECK(admin::tier_is_renderable("Business"));
	CHECK_FALSE(admin::tier_is_renderable("Busines"));
	CHECK_FALSE(admin::tier_is_renderable(""));
}

TEST_CASE(
  "the sponsors list says a Not-on-site sponsor is not on the site, and the list screens say new ones start so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sponsor_entry  hidden;
	hidden.name      = "Hidden Inc";
	hidden.tier      = "Business";
	hidden.published = false;
	fx.content.add_sponsor(hidden);

	auto       ctx  = fx.context();
	const auto html = render(*admin::make_sponsor_list(ctx));
	// A renderable tier is no longer enough to say "Yes".
	CHECK(html.find(">Not on site<") != std::string::npos);
	CHECK(html.find(">Yes<") == std::string::npos);
	CHECK(html.find("A new sponsor starts Not on site") != std::string::npos);
	CHECK(html.find("from the moment it is created") == std::string::npos);

	const auto robots = render(*admin::make_robot_list(ctx));
	CHECK(robots.find("A new robot starts Not on site") != std::string::npos);
	CHECK(robots.find("from the moment it is created") == std::string::npos);
	CHECK(render(*admin::make_event_list(ctx)).find("A new event starts Not on site") != std::string::npos);
}

TEST_CASE("the sponsors list creates a sponsor and the editor deletes it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// A real signed-in administrator — see the robots case above for why the
	// delete control no longer acts for a hand-built session.
	fx.sign_in_as(auth::role::admin);
	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	REQUIRE(list != nullptr);

	click(*list, "new-sponsor");

	const auto created = fx.content.load_sponsors_all();
	REQUIRE(created.size() == 1);
	// Created into a tier the site renders. A new sponsor defaulted to an empty
	// tier would be invisible from the moment it existed.
	CHECK(admin::tier_is_renderable(created.front().tier));
	// Not on site until it is published.
	CHECK_FALSE(created.front().published);
	CHECK(fx.content.load_sponsors_by_tier(created.front().tier).empty());

	auto ed = admin::make_sponsor_editor(created.front().id, ctx);
	REQUIRE(ed != nullptr);
	// A draft, which goes with the sponsor.
	type_into(*ed, "sponsor-url", "https://example.org");
	click(*ed, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::sponsor, created.front().id).has_value());
	// Asked first: nothing is deleted by the first press.
	click(*ed, "delete-sponsor");
	CHECK(fx.content.load_sponsors_all().size() == 1);
	CHECK(text_of(*ed, "editor-confirm-question") ==
	      "Delete the sponsor 'Untitled sponsor'? It leaves the site at once, with its draft.");
	click(*ed, "delete-sponsor-confirm");

	CHECK(fx.content.load_sponsors_all().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, created.front().id).size() == 1);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, created.front().id).has_value());
}

TEST_CASE("an event with no end time saves and stays empty")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Build session";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
	e.season    = 2027;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "event-location", "The workshop");
	click(*ed, "save-draft");
	// A draft, until it is published.
	CHECK(fx.content.find_event_by_id(e.id)->location.empty());
	publish_event(*ed);

	const auto after = fx.content.find_event_by_id(e.id);
	REQUIRE(after.has_value());
	CHECK(after->location == "The workshop");
	// Still no end time. An empty field parsed as an epoch would put
	// 1970-01-01 on the schedule page, and the event would sort before every
	// other event ever held.
	CHECK_FALSE(after->ends_at.isValid());
	CHECK(after->starts_at == e.starts_at);
}

TEST_CASE("an unparseable or backwards event time is refused")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);

	// A date that does not parse must not be stored: an invalid starts_at
	// drops the event out of /upcoming-events and out of its season on
	// /schedule at once, visibly gone with nothing saying why. (A browser
	// with no date picker sends what was typed.)
	type_into(*ed, "event-date", "10 January 2026");
	click(*ed, "save-draft");
	CHECK(fx.content.find_event_by_id(e.id)->starts_at == e.starts_at);
	CHECK(text_of(*ed, "event-date-error") == "Use the form " + admin::date_example + ".");

	// So must a start time, unless the event is all day.
	type_into(*ed, "event-date", "2026-01-10");
	type_into(*ed, "event-start-time", "nine");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "event-start-time-error") == "Use the form " + admin::time_example + ", or tick All day.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, e.id).has_value());

	// A non-empty end that does not parse is refused rather than quietly
	// stored as "no end time" — a coach who mistyped a time must not have it
	// silently discarded. The MESSAGE, not merely some message: an invalid
	// end time must not fall through to the ends-before-starts check below.
	type_into(*ed, "event-start-time", "09:00");
	tick(*ed, "event-has-end-time", true);
	type_into(*ed, "event-end-time", "half past four");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.content.find_event_by_id(e.id)->ends_at.isValid());
	CHECK(text_of(*ed, "event-end-time-error") ==
	      "Use the form " + admin::time_example + ", or untick Has an end time.");

	// An end time before the start on one day.
	type_into(*ed, "event-end-time", "08:00");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, e.id).has_value());
	CHECK(text_of(*ed, "event-end-time-error") == "An event cannot end before it starts.");
	CHECK(text_of(*ed, "event-editor-summary") == "The draft was not saved: it would end before it starts.");

	// An empty title is refused on its own field.
	tick(*ed, "event-has-end-time", false);
	type_into(*ed, "event-title", "  ");
	click(*ed, "save-draft");
	CHECK(fx.content.find_event_by_id(e.id)->title == "Kickoff");
	CHECK_FALSE(text_of(*ed, "event-title-error").empty());

	// None of the four refusals wrote anything — no draft either — so none
	// of them may have recorded a revision claiming otherwise.
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, e.id).has_value());
	CHECK(fx.revisions.history_for(admin::entity_kind::event, e.id).empty());
}

TEST_CASE("All day ticked saves all_day with no times")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Open house";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 5, 2}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	tick(*ed, "event-all-day", true);
	// What the time fields still hold is ignored: an all-day event has none.
	tick(*ed, "event-has-end-time", true);
	type_into(*ed, "event-end-time", "17:00");
	click(*ed, "save-draft");

	const auto draft = fx.drafts.find(admin::entity_kind::event, e.id);
	REQUIRE(draft.has_value());
	const auto drafted = admin::event_from_json(draft->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK(drafted->all_day);
	CHECK(drafted->starts_at == Wt::WDateTime{Wt::WDate{2026, 5, 2}, Wt::WTime{0, 0}});
	CHECK_FALSE(drafted->has_end_time);
	CHECK_FALSE(drafted->has_end_date);
	CHECK_FALSE(drafted->ends_at.isValid());
}

TEST_CASE("Has an end time unticked clears ends_at's time")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title        = "Regional";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{16, 0}};
	e.ends_at      = Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{14, 0}};
	e.has_end_time = true;
	e.has_end_date = true;
	e.season       = 2026;
	e.id           = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	CHECK(value_of(*ed, "event-end-time") == "14:00");
	CHECK(value_of(*ed, "event-end-date") == "2026-04-05");
	tick(*ed, "event-has-end-time", false);
	click(*ed, "save-draft");

	const auto drafted =
	  admin::event_from_json(fx.drafts.find(admin::entity_kind::event, e.id)->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK_FALSE(drafted->has_end_time);
	CHECK(drafted->has_end_date);
	// The end date stays; its time is gone.
	CHECK(drafted->ends_at == Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{0, 0}});

	// And with no later day either, there is no end at all.
	auto again = admin::make_event_editor(e.id, ctx);
	tick(*again, "event-ends-later-day", false);
	click(*again, "save-draft");
	const auto none = admin::event_from_json(fx.drafts.find(admin::entity_kind::event, e.id)->payload.snapshot_json);
	REQUIRE(none.has_value());
	CHECK_FALSE(none->has_end_date);
	CHECK_FALSE(none->ends_at.isValid());
}

TEST_CASE("an end date before the start is refused, naming End date")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Regional";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{16, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	tick(*ed, "event-ends-later-day", true);
	type_into(*ed, "event-end-date", "2026-04-02");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, e.id).has_value());
	CHECK(text_of(*ed, "event-end-date-error") == "The end date must be after the start date.");
	CHECK(text_of(*ed, "event-editor-summary") ==
	      "The draft was not saved: the end date must be after the start date.");

	// The same day is not a later day either.
	type_into(*ed, "event-end-date", "2026-04-03");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, e.id).has_value());
	CHECK(text_of(*ed, "event-end-date-error") == "The end date must be after the start date.");

	// Ticked and left empty.
	type_into(*ed, "event-end-date", "");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "event-end-date-error") ==
	      "Use the form " + admin::date_example + ", or untick Ends on a later day.");

	type_into(*ed, "event-end-date", "2026-04-05");
	click(*ed, "save-draft");
	const auto drafted =
	  admin::event_from_json(fx.drafts.find(admin::entity_kind::event, e.id)->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK(drafted->has_end_date);
	CHECK(drafted->ends_at.date() == Wt::WDate{2026, 4, 5});
}

TEST_CASE("an end time before the start on one day is refused, and on a later day is not")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Regional";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{16, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	tick(*ed, "event-has-end-time", true);
	type_into(*ed, "event-end-time", "14:00");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, e.id).has_value());
	CHECK(text_of(*ed, "event-end-time-error") == "An event cannot end before it starts.");

	// 2:00 pm two days on is after 4:00 pm today.
	tick(*ed, "event-ends-later-day", true);
	type_into(*ed, "event-end-date", "2026-04-05");
	click(*ed, "save-draft");
	const auto drafted =
	  admin::event_from_json(fx.drafts.find(admin::entity_kind::event, e.id)->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK(drafted->ends_at == Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{14, 0}});
	CHECK(drafted->has_end_time);
	CHECK(drafted->has_end_date);
}

TEST_CASE("without JavaScript, an unticked box's field is ignored")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Regional";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{16, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	// Every field shows: nothing hides it without a script.
	for(const auto* const id: {"event-start-time", "event-end-time", "event-end-date"})
	{
		INFO(id);
		auto* const field = find_by_id<Wt::WFormWidget>(*ed, id);
		REQUIRE(field != nullptr);
		CHECK_FALSE(field->isHidden());
	}
	// Filled in, but the boxes left unticked: a value nobody chose to keep.
	type_into(*ed, "event-end-time", "18:00");
	type_into(*ed, "event-end-date", "2026-04-05");
	type_into(*ed, "event-location", "The gym");
	click(*ed, "save-draft");

	const auto drafted =
	  admin::event_from_json(fx.drafts.find(admin::entity_kind::event, e.id)->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK(drafted->location == "The gym");
	CHECK_FALSE(drafted->has_end_time);
	CHECK_FALSE(drafted->has_end_date);
	CHECK_FALSE(drafted->ends_at.isValid());
	CHECK(drafted->starts_at == e.starts_at);
}

TEST_CASE("an event save records the state it replaced")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "event-date", "2026-01-17");
	type_into(*ed, "event-start-time", "09:00");
	tick(*ed, "event-has-end-time", true);
	type_into(*ed, "event-end-time", "17:00");
	// Publish…: the confirm submits the typing to the draft, then publishes it.
	publish_event(*ed);

	const auto after = fx.content.find_event_by_id(e.id);
	REQUIRE(after.has_value());
	CHECK(after->starts_at == Wt::WDateTime{Wt::WDate{2026, 1, 17}, Wt::WTime{9, 0}});
	CHECK(after->ends_at == Wt::WDateTime{Wt::WDate{2026, 1, 17}, Wt::WTime{17, 0}});

	const auto history = fx.revisions.history_for(admin::entity_kind::event, e.id);
	REQUIRE(history.size() == 1);
	// The state BEFORE the write: the old start, not the new one.
	CHECK(history.front().snapshot_json.find("2026-01-10T09:00") != std::string::npos);
	CHECK(history.front().snapshot_json.find("2026-01-17T09:00") == std::string::npos);
	// Moved a week at the same time: the date changed, the start time did not.
	CHECK(history.front().summary.find("date") != std::string::npos);
	CHECK(history.front().summary.find("start time") == std::string::npos);
}

TEST_CASE("the events list creates an event and the editor deletes it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	// A real signed-in administrator — see the robots case above for why the
	// delete control no longer acts for a hand-built session.
	fx.sign_in_as(auth::role::admin);
	auto ctx  = fx.context();
	auto list = admin::make_event_list(ctx);
	REQUIRE(list != nullptr);

	click(*list, "new-event");

	const auto created = fx.content.load_events_all();
	REQUIRE(created.size() == 1);
	// A created event has a real start time, not an invalid one: an event with
	// no start is absent from both event views at once.
	CHECK(created.front().starts_at.isValid());
	CHECK_FALSE(created.front().ends_at.isValid());
	// Not on site until it is published.
	CHECK_FALSE(created.front().published);

	// The list says so in words, in the row's own cell (the intro
	// paragraph names "Not on site" too).
	// (A fresh list: create moves the tab to the editor without redrawing
	// this one.)
	const auto listed = render(*admin::make_event_list(ctx));
	const auto cell   = listed.find("event-row-state");
	REQUIRE(cell != std::string::npos);
	CHECK(listed.find(">Not on site<", cell) != std::string::npos);

	auto ed = admin::make_event_editor(created.front().id, ctx);
	REQUIRE(ed != nullptr);
	// A draft, which goes with the event.
	type_into(*ed, "event-location", "The workshop");
	click(*ed, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::event, created.front().id).has_value());
	// Asked first: nothing is deleted by the first press.
	click(*ed, "delete-event");
	CHECK(fx.content.load_events_all().size() == 1);
	CHECK(text_of(*ed, "editor-confirm-question") ==
	      "Delete the event 'Untitled event'? It leaves the site at once, with its draft.");
	click(*ed, "delete-event-confirm");

	CHECK(fx.content.load_events_all().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::event, created.front().id).size() == 1);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, created.front().id).has_value());
}

// ── The change summaries ──────────────────────────────────────────────────────

TEST_CASE("each change summary names what actually changed")
{
	robot_entry robot_before;
	robot_before.name       = "Robbie";
	robot_before.slug       = "robbie-2014";
	robot_entry robot_after = robot_before;
	robot_after.slug        = "robbie";

	const auto robot_summary = admin::describe_robot_change(robot_before, robot_after);
	CHECK(robot_summary.find("slug") != std::string::npos);
	CHECK(robot_summary.find("name") == std::string::npos);

	sponsor_entry sponsor_before;
	sponsor_before.tier         = "Busines";
	sponsor_entry sponsor_after = sponsor_before;
	sponsor_after.tier          = "Business";

	// The destination is in the summary, because a tier change is the one edit
	// on that form that decides whether the sponsor appears at all.
	const auto sponsor_summary = admin::describe_sponsor_change(sponsor_before, sponsor_after);
	CHECK(sponsor_summary.find("tier") != std::string::npos);
	CHECK(sponsor_summary.find("Business") != std::string::npos);

	event_entry event_before;
	event_before.title        = "Kickoff";
	event_before.ends_at      = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{17, 0}};
	event_before.has_end_time = true;
	event_entry event_after   = event_before;
	event_after.ends_at       = Wt::WDateTime{};
	event_after.has_end_time  = false;

	// Clearing an end time says so in words. "end time" alone would not say
	// which direction it moved, and it is the edit most likely to be wanted
	// back.
	const auto event_summary = admin::describe_event_change(event_before, event_after);
	CHECK(event_summary.find("now none") != std::string::npos);

	// None of the three is ever empty: a save that moved nothing is itself the
	// answer to "I edited this, why does it still look wrong", and an empty
	// history cell reads as a bug.
	CHECK_FALSE(admin::describe_robot_change(robot_before, robot_before).empty());
	CHECK_FALSE(admin::describe_sponsor_change(sponsor_before, sponsor_before).empty());
	CHECK_FALSE(admin::describe_event_change(event_before, event_before).empty());
}

TEST_CASE("an event's History says which of its date and start time a save changed")
{
	event_entry before;
	before.title     = "Kickoff";
	before.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};

	// Another day at the same time is a date change, not a start time one.
	auto moved      = before;
	moved.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 17}, Wt::WTime{9, 0}};
	const auto day  = admin::describe_event_change(before, moved);
	CAPTURE(day);
	CHECK(day.find("date") != std::string::npos);
	CHECK(day.find("start time") == std::string::npos);

	auto later       = before;
	later.starts_at  = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{10, 30}};
	const auto clock = admin::describe_event_change(before, later);
	CAPTURE(clock);
	CHECK(clock.find("start time") != std::string::npos);
	CHECK(clock.find("date") == std::string::npos);

	auto both       = before;
	both.starts_at  = Wt::WDateTime{Wt::WDate{2026, 1, 17}, Wt::WTime{10, 30}};
	const auto each = admin::describe_event_change(before, both);
	CAPTURE(each);
	CHECK(each.find("date") != std::string::npos);
	CHECK(each.find("start time") != std::string::npos);
}

// ── The accessibility properties, pinned here rather than inherited ───────────

TEST_CASE("every entity screen carries one h1, unskipped headings and scoped column headers")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;

	robot_entry r;
	r.name = "Robbie";
	r.slug = "robbie-2014";
	r.year = 2014;
	r.id   = fx.content.add_robot(r);

	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.id   = fx.content.add_sponsor(s);

	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);

	auto ctx = fx.context();

	// These properties come from admin_shell and editor_widgets rather than
	// from each screen, and were true before this test existed. That is exactly
	// why they are pinned: nothing here would notice a screen that grew its own
	// <h1>, opened at <h3>, or hand-built a table without scope — and all three
	// are silent for anyone reading the screen with their eyes.
	const auto check_screen = [](const std::string& name, Wt::WWidget& screen) {
		INFO("screen: " << name);
		const auto html = render(screen);

		// Exactly one, and it is the shell's. Two <h1> elements is an axe
		// failure and leaves a screen-reader user with no single page title.
		CHECK(count_of(html, "<h1") == 1);

		const auto levels = heading_levels(html);
		REQUIRE_FALSE(levels.empty());
		CHECK(levels.front() == 1);
		for(std::size_t i = 1; i < levels.size(); ++i)
		{
			// A skip reads as a missing section in the heading list, which is
			// the document outline a screen-reader user navigates by.
			INFO("heading " << levels[i - 1] << " followed by " << levels[i]);
			CHECK(levels[i] - levels[i - 1] <= 1);
		}

		// Without scope a screen reader cannot tell a column header from a row
		// header, and axe flags the table.
		//
		// "<th " and "<th>" rather than "<th": the latter also matches the
		// "<thead>" that every one of these tables opens with, which made this
		// assertion read one header short on first run.
		const auto header_cells = count_of(html, "<th ") + count_of(html, "<th>");
		CHECK(header_cells == count_of(html, "scope=\"col\""));
	};

	auto robots = admin::make_robot_list(ctx);
	check_screen("robot list", *robots);
	auto robot = admin::make_robot_editor(r.id, ctx);
	REQUIRE(robot != nullptr);
	check_screen("robot editor", *robot);

	auto sponsors = admin::make_sponsor_list(ctx);
	check_screen("sponsor list", *sponsors);
	auto sponsor = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(sponsor != nullptr);
	check_screen("sponsor editor", *sponsor);

	auto events = admin::make_event_list(ctx);
	check_screen("event list", *events);
	auto event = admin::make_event_editor(e.id, ctx);
	REQUIRE(event != nullptr);
	check_screen("event editor", *event);
}

// ── Mid-session revocation ────────────────────────────────────────────────────

TEST_CASE("a demotion between the render and the press deletes no robot")
{
	// The gap this closes: auth::session_data is filled once, when the Wt
	// session is constructed, and an editor rendered while somebody was a
	// coach kept its Delete button — and its authority — after another admin
	// demoted them. The re-read happens immediately before the write, so the
	// press that lands after the demotion destroys nothing.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	robot_entry r;
	r.name = "Sparky";
	r.slug = "sparky";
	r.year = 2026;
	r.id   = fx.content.add_robot(r);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);

	// Rendered as an admin. Only the ROW changes now — the session struct in
	// this tab still says admin, exactly as it does in production.
	fx.demote(editor_id, auth::role::student);

	delete_robot(*ed);

	CHECK(fx.content.find_robot_by_id(r.id).has_value());
	CHECK(text_of(*ed, "robot-editor-summary").find("access changed") != std::string::npos);
	// Refused, not signed out: the account is still there, it simply may not
	// do this any more.
	CHECK_FALSE(fx.signed_out);
	// And no revision either. A history row for a deletion that did not
	// happen is worse than none: the history screen would offer to revert it.
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, r.id).empty());
}

TEST_CASE("a demotion takes the delete control off the next render")
{
	// The other half, and the one that matters far more often: the refusal
	// above is the last line of defence, and this is what a demoted coach
	// actually sees. northtown_app::handle_path refreshes the session before
	// it dispatches, so the next internal navigation renders under the
	// account's current authority rather than the authority it had when the
	// tab was opened.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	robot_entry r;
	r.name = "Sparky";
	r.slug = "sparky";
	r.year = 2026;
	r.id   = fx.content.add_robot(r);

	{
		auto ctx = fx.context();
		auto ed  = admin::make_robot_editor(r.id, ctx);
		REQUIRE(ed != nullptr);
		REQUIRE(find_by_id<Wt::WPushButton>(*ed, "delete-robot") != nullptr);
	}

	fx.demote(editor_id, auth::role::student);
	// What handle_path does at the top of every internal path change.
	REQUIRE(fx.users.refresh_session(fx.session) == auth::refresh_result::refreshed);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-robot") == nullptr);
}

TEST_CASE("an account removed between the render and the press is signed out, not refused")
{
	// A refusal implies there is still somebody to refuse. Once the row is
	// gone there is not, and leaving the tab signed in as a deleted account —
	// merely unable to delete robots — is the wrong answer: everything else
	// the session still believes it may do is equally unbacked.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	robot_entry r;
	r.name = "Sparky";
	r.slug = "sparky";
	r.year = 2026;
	r.id   = fx.content.add_robot(r);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);

	fx.remove_account(editor_id);

	delete_robot(*ed);

	CHECK(fx.content.find_robot_by_id(r.id).has_value());
	CHECK(fx.signed_out);
	CHECK_FALSE(fx.session.logged_in);
	CHECK(fx.session.capabilities == 0);
}

TEST_CASE("a demotion between the render and the press deletes no sponsor")
{
	// Its own case, not covered by the robot one. The three editors are three
	// separate files with three separate handlers, and a union test — delete
	// every guard at once and watch something fail — proves only that the set
	// is not entirely untested. Deleting sponsor_editor.cpp's two guards alone
	// left the whole suite green, which is what this case exists to stop.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	sponsor_entry sp;
	sp.name = "Example Foundation";
	sp.tier = "Foundations";
	sp.id   = fx.content.add_sponsor(sp);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(sp.id, ctx);
	REQUIRE(ed != nullptr);
	REQUIRE(find_by_id<Wt::WPushButton>(*ed, "delete-sponsor") != nullptr);

	// Only the ROW changes: this tab's session struct still says admin.
	fx.demote(editor_id, auth::role::student);

	delete_sponsor(*ed);

	CHECK(fx.content.find_sponsor_by_id(sp.id).has_value());
	CHECK(text_of(*ed, "sponsor-editor-summary").find("access changed") != std::string::npos);
	CHECK_FALSE(fx.signed_out);
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, sp.id).empty());
	// The rebuild the refusal triggered reads the corrected session, so the
	// control is gone with it — the render-time half of this file's guard,
	// pinned here rather than in a fourth case.
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-sponsor") == nullptr);
}

TEST_CASE("a demotion between the render and the press deletes no event")
{
	// See the sponsor case: event_editor.cpp's own guards, pinned on their
	// own file rather than inside a union.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	event_entry ev;
	ev.title     = "Kickoff";
	ev.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	ev.id        = fx.content.add_event(ev);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(ev.id, ctx);
	REQUIRE(ed != nullptr);
	REQUIRE(find_by_id<Wt::WPushButton>(*ed, "delete-event") != nullptr);

	fx.demote(editor_id, auth::role::student);

	delete_event(*ed);

	CHECK(fx.content.find_event_by_id(ev.id).has_value());
	CHECK(text_of(*ed, "event-editor-summary").find("access changed") != std::string::npos);
	CHECK_FALSE(fx.signed_out);
	CHECK(fx.revisions.history_for(admin::entity_kind::event, ev.id).empty());
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-event") == nullptr);
}

TEST_CASE("a sponsor save after the sign-in ended writes nothing and signs the tab out")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     admin = fx.users.create_user("editor", "The Editor", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto raw = fx.users.create_session_token(admin->user_id);
	REQUIRE(fx.users.verify_session_token(raw, fx.session));

	sponsor_entry s;
	s.name = "Acme Robotics";
	s.tier = "Business";
	s.id   = fx.content.add_sponsor(s);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "sponsor-name", "Renamed Robotics");

	// Another device ends this sign-in (a claim, a reset).
	fx.users.delete_session_token(raw);
	click(*ed, "save-draft");

	CHECK(fx.signed_out);
	CHECK_FALSE(fx.session.logged_in);
	CHECK(fx.content.find_sponsor_by_id(s.id)->name == "Acme Robotics");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, s.id).has_value());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, s.id).empty());
}

TEST_CASE("a demotion between the render and the press saves no sponsor")
{
	// Still signed in is not still permitted: refresh_actor answers `present`
	// for a demoted account, and the save used to go ahead on the authority
	// the editor was rendered with.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	sponsor_entry sp;
	sp.name = "Acme Robotics";
	sp.tier = "Business";
	sp.id   = fx.content.add_sponsor(sp);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(sp.id, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "sponsor-name", "Renamed Robotics");

	fx.demote(editor_id, auth::role::student);
	click(*ed, "save-draft");

	CHECK(fx.content.find_sponsor_by_id(sp.id)->name == "Acme Robotics");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, sp.id).has_value());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, sp.id).empty());
	CHECK(text_of(*ed, "sponsor-editor-summary").starts_with("Nothing was submitted: you are no longer permitted"));
	CHECK_FALSE(fx.signed_out);
}

TEST_CASE("a demotion between the render and the press creates no sponsor")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);

	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	REQUIRE(list != nullptr);

	fx.demote(editor_id, auth::role::student);
	click(*list, "new-sponsor");

	CHECK(fx.content.load_sponsors_all().empty());
	CHECK(text_of(*list, "sponsor-list-summary").starts_with("Nothing was created: you are no longer permitted"));
}

// ── The robot editor on drafts (Part B) ───────────────────────────────────────

namespace
{
	// A student holding "Allow drafting site content", signed in.
	long long sign_in_drafter(editor_fixture& fx)
	{
		const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
		REQUIRE(granter.has_value());
		const auto drafter = fx.users.create_user("drafter", "Ava Quill", auth::role::student, auth::actor::system());
		REQUIRE(drafter.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), drafter->user_id, true));
		REQUIRE(sign_in_for_test(fx.users, drafter->user_id, fx.session));
		return drafter->user_id;
	}

	long long add_sparky(editor_fixture& fx)
	{
		robot_entry r;
		r.name = "Sparky";
		r.slug = "sparky";
		r.year = 2026;
		return fx.content.add_robot(r);
	}
} // namespace

TEST_CASE("a drafter's robot editor saves a draft, with Preview but no Publish, Unpublish or Delete")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	sign_in_drafter(fx);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "save-draft") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "preview-draft") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "publish-robot") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "unpublish-robot") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-robot") == nullptr);
	click(*ed, "preview-draft");
	// Nothing typed: the draft's (here the live robot's) preview, no copy.
	CHECK(app.internalPath() == "/admin/robots/" + std::to_string(robot) + "/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot).has_value());

	type_into(*ed, "robot-description", "Sparky climbs.");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::robot, robot);
	REQUIRE(draft.has_value());
	CHECK(admin::robot_from_json(draft->payload.snapshot_json)->description == "Sparky climbs.");
	// The live robot is untouched until a coach publishes.
	CHECK(fx.content.find_robot_by_id(robot)->description.empty());
	CHECK(text_of(*ed, "robot-editor-summary").empty());
}

TEST_CASE("a drafter may create a robot from the list, and it starts Not on site with no draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	auto ctx  = fx.context();
	auto list = admin::make_robot_list(ctx);
	REQUIRE(list != nullptr);
	click(*list, "new-robot");

	const auto created = fx.content.load_robots();
	REQUIRE(created.size() == 1);
	CHECK_FALSE(created.front().published);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, created.front().id).has_value());
}

TEST_CASE("a second Submit over a newer robot draft is refused and keeps the typing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx   = fx.context();
	auto first = admin::make_robot_editor(robot, ctx);
	auto other = admin::make_robot_editor(robot, ctx);
	REQUIRE(first != nullptr);
	REQUIRE(other != nullptr);

	type_into(*first, "robot-season", "Reefscape");
	click(*first, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());

	// The second editor loaded before that save: its save is stale.
	type_into(*other, "robot-season", "Crescendo");
	click(*other, "save-draft");
	CHECK(text_of(*other, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
	CHECK(value_of(*other, "robot-season") == "Crescendo");
	CHECK(admin::robot_from_json(fx.drafts.find(admin::entity_kind::robot, robot)->payload.snapshot_json)->season ==
	      "Reefscape");
}

TEST_CASE("a gallery photo added in the robot's draft names the draft's slug, and a renamed slug takes it along")
{
	// Without JavaScript: the album's own fields, and the confirmations in
	// the page.
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	robot_entry robot;
	robot.name = "Tim";
	robot.slug = "tim";
	robot.year = 2024;
	robot.id   = fx.content.add_robot(robot);
	media::manifest_document doc;
	seed_album_photo(fx, doc, "tim", 1);
	seed_album_photo(fx, doc, "elsewhere", 2);
	REQUIRE(fx.seed_manifest(doc).ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(ed != nullptr);
	// The live album is listed, and the no-JavaScript fields add to it.
	CHECK(render(*ed).find("robot.photo.tim.1") != std::string::npos);
	type_into(*ed, "robot-gallery-album-new-key", "robot.photo.elsewhere.2");
	type_into(*ed, "robot-gallery-album-new-alt", "Tim in week one");
	type_into(*ed, "robot-gallery-album-new-caption", "Week one");
	click(*ed, "robot-gallery-album-new-submit");

	// Into this person's working copy, until Submit for review.
	const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot.id);
	REQUIRE(copy.has_value());
	REQUIRE(copy->payload.album_states.size() == 1);
	CHECK(copy->payload.album_states.front().album == "tim");
	// Over the live album: its photo, then the one added with its words.
	REQUIRE(copy->payload.album_states.front().photos.size() == 2);
	CHECK(copy->payload.album_states.front().photos.back().words.alt_text == "Tim in week one");
	CHECK(copy->payload.album_states.front().photos.back().caption == "Week one");
	CHECK(copy->payload.placements.empty());
	std::optional<admin::draft_entry> draft;
	// Not on the site: the image list's album is as it was.
	CHECK(photos_in(fx, "tim") == 1);

	type_into(*ed, "robot-slug", "tim-2024");
	click(*ed, "save-draft");
	draft = fx.drafts.find(admin::entity_kind::robot, robot.id);
	// The renamed slug takes the state along, its base the live album under
	// the old slug.
	REQUIRE(draft->payload.album_states.size() == 1);
	CHECK(draft->payload.album_states.front().album == "tim-2024");
	CHECK(draft->payload.album_states.front().base.size() == 1);

	// Published: the old photo moved, the new one joined it.
	publish_robot(*ed);
	CHECK(photos_in(fx, "tim") == 0);
	CHECK(photos_in(fx, "tim-2024") == 2);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot.id).has_value());
}

TEST_CASE("a tray photo as the robot's hero needs its alt text before the draft saves")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	sign_in_drafter(fx);
	media::tray_photo photo;
	photo.key           = "photo.2026-12-02-1";
	photo.file          = "2026-12-02-1.jpg";
	photo.original_name = "IMG_1.jpg";
	photo.uploaded_by   = 1;
	photo.width         = 64;
	photo.height        = 48;
	REQUIRE(fx.tray.add(photo) > 0);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-hero-asset-key", photo.key);
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(text_of(*ed, "robot-hero-alt-error") == "Describe this image, or tick Decorative.");

	// The fields to write it in are shown now; with words, it saves.
	type_into(*ed, "robot-hero-alt", "Sparky at the pit");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::robot, robot);
	REQUIRE(draft.has_value());
	REQUIRE(draft->payload.placements.size() == 1);
	CHECK(draft->payload.placements.front().where == "robot-hero");
	CHECK(draft->payload.placements.front().alt_text == "Sparky at the pit");
	CHECK(draft->payload.placements.front().from_tray);
}

TEST_CASE("the robot editor's Submit hands its tray photo to the save, which refuses one gone from the tray")
{
	// The checks read a tray that holds the photo (fixture.tray_override);
	// the save, under its lock, finds it gone from photo_tray: the Delete
	// that lands between the two. Refused on the hero, nothing written.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	sign_in_drafter(fx);
	media::tray_db    elsewhere{fx.db_path.string() + "-elsewhere.sqlite3"};
	media::tray_photo photo;
	photo.key         = "photo.2026-12-02-1";
	photo.file        = "2026-12-02-1.jpg";
	photo.uploaded_by = 1;
	REQUIRE(elsewhere.add(photo) > 0);
	fx.tray_override = &elsewhere;

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-hero-asset-key", photo.key);
	// The first press asks for the photo's words, and shows where to write them.
	click(*ed, "save-draft");
	type_into(*ed, "robot-hero-alt", "Sparky at the pit");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(text_of(*ed, "robot-hero-asset-key-error") == "That photo is no longer in the tray. Choose it again.");
	CHECK(text_of(*ed, "robot-editor-summary") ==
	      "The draft was not saved. That photo is no longer in the tray. Choose it again.");
	std::filesystem::remove(fx.db_path.string() + "-elsewhere.sqlite3");
}

TEST_CASE("a drafter's album add is stored with the typing, and Submit refuses a hero key they may not use")
{
	// Without JavaScript: the album's own fields. An album change is a store
	// like any other (working-copy spec), which asks no Submit questions;
	// Submit asks them of everything it hands over.
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	sign_in_drafter(fx);
	REQUIRE(fx.seed_manifest(media::manifest_document{}).ok);
	media::tray_photo photo;
	photo.key           = "photo.2026-12-02-1";
	photo.file          = "2026-12-02-1.jpg";
	photo.original_name = "IMG_1.jpg";
	photo.uploaded_by   = 1;
	photo.width         = 64;
	photo.height        = 48;
	REQUIRE(fx.tray.add(photo) > 0);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-hero-asset-key", "staff.coach-rivera");
	type_into(*ed, "robot-gallery-album-new-key", photo.key);
	type_into(*ed, "robot-gallery-album-new-alt", "Sparky in the pit");
	click(*ed, "robot-gallery-album-new-submit");

	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot);
	REQUIRE(copy.has_value());
	CHECK(copy->payload.album_states.size() == 1);
	// The typing is kept, to be put right.
	CHECK(value_of(*ed, "robot-hero-asset-key") == "staff.coach-rivera");

	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(text_of(*ed, "robot-editor-summary") ==
	      "The draft was not saved: the hero image key is not one you can use.");
	CHECK(text_of(*ed, "robot-hero-asset-key-error").find("not one you can use") != std::string::npos);

	// Put right, Submit hands the add over with it.
	type_into(*ed, "robot-hero-asset-key", "");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::robot, robot);
	REQUIRE(draft.has_value());
	CHECK(draft->payload.album_states.size() == 1);
}

TEST_CASE("Unpublish submits what is typed into the robot's draft first, and refuses typing Submit would")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);

	// Typing Save draft refuses: nothing is unpublished, the typing kept.
	type_into(*ed, "robot-name", "");
	click(*ed, "unpublish-robot");
	click(*ed, "unpublish-confirm");
	CHECK(fx.content.find_robot_by_id(robot)->published);
	CHECK(text_of(*ed, "robot-editor-summary") == "Nothing was unpublished: the robot needs a name.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());

	type_into(*ed, "robot-name", "Sparky");
	type_into(*ed, "robot-season", "Reefscape");
	click(*ed, "unpublish-robot");
	click(*ed, "unpublish-confirm");
	CHECK_FALSE(fx.content.find_robot_by_id(robot)->published);
	const auto draft = fx.drafts.find(admin::entity_kind::robot, robot);
	REQUIRE(draft.has_value());
	CHECK(admin::robot_from_json(draft->payload.snapshot_json)->season == "Reefscape");
	// The rebuilt form shows it, and no copy is left.
	CHECK(value_of(*ed, "robot-season") == "Reefscape");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot).has_value());
	CHECK(test_support::toast_said().starts_with("Saved your changes to the draft. Unpublished."));
}

TEST_CASE("Publish… refused on the robot's hero says nothing was published, not that the draft was not saved")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	fx.sign_in_as(auth::role::admin);
	media::tray_photo photo;
	photo.key           = "photo.2026-12-02-1";
	photo.file          = "2026-12-02-1.jpg";
	photo.original_name = "IMG_1.jpg";
	photo.uploaded_by   = 1;
	photo.width         = 64;
	photo.height        = 48;
	REQUIRE(fx.tray.add(photo) > 0);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-hero-asset-key", photo.key);
	click(*ed, "publish-robot");
	CHECK(text_of(*ed, "robot-editor-summary") == "Nothing was published. Describe this image, or tick Decorative.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
}

TEST_CASE("a robot Publish whose descriptions are not saved says so and ends the copy")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.seed_described({"robot.hero"}).ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-hero-asset-key", "robot.hero");
	// Refused for want of words, which shows the fields to write them in.
	click(*ed, "save-draft");
	type_into(*ed, "robot-hero-alt", "Sparky at the pit");
	click(*ed, "publish-robot");
	{
		// The content is written to the database; the image list's save,
		// the descriptions, is refused.
		const read_only_media locked{fx.media_root};
		click(*ed, "publish-confirm");
	}

	CHECK(fx.content.find_robot_by_id(robot)->hero_asset_key == "robot.hero");
	CHECK(
	  text_of(*ed, "robot-editor-summary").starts_with("Published, but the images' descriptions were not saved"));
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	// The draft holds the words, so publishing again writes them.
	CHECK(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
}

TEST_CASE("a robot draft's slug naming an album with photos lists them, and refuses adding one it already holds")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	robot_entry robot;
	robot.name = "Tim";
	robot.slug = "tim";
	robot.year = 2024;
	robot.id   = fx.content.add_robot(robot);
	// "tim" has no photos; "tim-2024" has one. Publishing keeps it there.
	media::manifest_document doc;
	seed_album_photo(fx, doc, "tim-2024", 1);
	REQUIRE(fx.seed_manifest(doc).ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-slug", "tim-2024");
	click(*ed, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::robot, robot.id).has_value());

	CHECK(text_of(*ed, "robot-gallery-album-photos").find("No photos") == std::string::npos);
	CHECK(render(*ed).find("robot.photo.tim-2024.1") != std::string::npos);

	type_into(*ed, "robot-gallery-album-new-key", "robot.photo.tim-2024.1");
	type_into(*ed, "robot-gallery-album-new-alt", "Tim in 2024");
	click(*ed, "robot-gallery-album-new-submit");
	CHECK(text_of(*ed, "robot-editor-summary").find("already in this album") != std::string::npos);
	CHECK(fx.drafts.find(admin::entity_kind::robot, robot.id)->payload.album_states.empty());
}

// ── The sponsor editor on drafts (Part B) ─────────────────────────────────────

namespace
{
	long long add_acme(editor_fixture& fx)
	{
		sponsor_entry s;
		s.name       = "Acme";
		s.tier       = "Business";
		s.url        = "https://acme.example.org";
		s.sort_order = 1;
		return fx.content.add_sponsor(s);
	}
} // namespace

TEST_CASE(
  "a drafter's sponsor editor saves the tier in a draft, and no order, with Preview but no Publish, Unpublish or Delete")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     sponsor = add_acme(fx);
	sign_in_drafter(fx);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(sponsor, ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "save-draft") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "preview-draft") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "publish-sponsor") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "unpublish-sponsor") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-sponsor") == nullptr);
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/sponsors/" + std::to_string(sponsor) + "/preview");

	// The order is set on the Sponsors list, never here.
	CHECK(find_by_id<Wt::WWidget>(*ed, "sponsor-sort-order") == nullptr);
	CHECK(render(*ed).find("Order within tier") == std::string::npos);
	type_into(*ed, "sponsor-tier", "Education");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::sponsor, sponsor);
	REQUIRE(draft.has_value());
	CHECK(draft->payload.snapshot_json.find("sort_order") == std::string::npos);
	const auto drafted = admin::sponsor_from_json(draft->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK(drafted->tier == "Education");
	// The live sponsor is untouched until a coach publishes.
	CHECK(fx.content.find_sponsor_by_id(sponsor)->tier == "Business");
	CHECK(fx.content.find_sponsor_by_id(sponsor)->sort_order == 1);
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, sponsor).empty());
	// Reopened, the form is the draft's.
	auto reopened = admin::make_sponsor_editor(sponsor, ctx);
	CHECK(value_of(*reopened, "sponsor-tier") == "Education");
}

TEST_CASE("a drafter may create a sponsor from the list, and it starts Not on site with no draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	REQUIRE(list != nullptr);
	click(*list, "new-sponsor");

	const auto created = fx.content.load_sponsors_all();
	REQUIRE(created.size() == 1);
	CHECK_FALSE(created.front().published);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, created.front().id).has_value());
}

TEST_CASE("a second Save draft over a newer sponsor draft is refused and keeps the typing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     sponsor = add_acme(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx   = fx.context();
	auto first = admin::make_sponsor_editor(sponsor, ctx);
	auto other = admin::make_sponsor_editor(sponsor, ctx);
	REQUIRE(first != nullptr);
	REQUIRE(other != nullptr);

	type_into(*first, "sponsor-name", "Acme Robotics");
	click(*first, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::sponsor, sponsor).has_value());

	type_into(*other, "sponsor-name", "Acme Industries");
	click(*other, "save-draft");
	CHECK(text_of(*other, "sponsor-editor-summary") == admin::stale_copy_sentence("sponsor"));
	CHECK(value_of(*other, "sponsor-name") == "Acme Industries");
	CHECK(
	  admin::sponsor_from_json(fx.drafts.find(admin::entity_kind::sponsor, sponsor)->payload.snapshot_json)->name ==
	  "Acme Robotics");
}

TEST_CASE("a tray photo as the sponsor's logo needs its alt text before the draft saves")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     sponsor = add_acme(fx);
	sign_in_drafter(fx);
	media::tray_photo photo;
	photo.key           = "photo.2026-12-02-1";
	photo.file          = "2026-12-02-1.jpg";
	photo.original_name = "IMG_1.jpg";
	photo.uploaded_by   = 1;
	photo.width         = 64;
	photo.height        = 48;
	REQUIRE(fx.tray.add(photo) > 0);

	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(sponsor, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "sponsor-logo-asset-key", photo.key);
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, sponsor).has_value());
	CHECK(text_of(*ed, "sponsor-logo-alt-error") == "Describe this image, or tick Decorative.");

	type_into(*ed, "sponsor-logo-alt", "The Acme logo");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::sponsor, sponsor);
	REQUIRE(draft.has_value());
	REQUIRE(draft->payload.placements.size() == 1);
	CHECK(draft->payload.placements.front().where == "sponsor-logo");
	CHECK(draft->payload.placements.front().alt_text == "The Acme logo");
	CHECK(draft->payload.placements.front().from_tray);
}

TEST_CASE("a drafter may not put a coach's image key on a sponsor's logo")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     sponsor = add_acme(fx);
	sign_in_drafter(fx);
	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(sponsor, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "sponsor-logo-asset-key", "staff.coach-rivera");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, sponsor).has_value());
	CHECK(text_of(*ed, "sponsor-logo-asset-key-error").find("not one you can use") != std::string::npos);
}

TEST_CASE("without JavaScript a coach's sponsor Publish asks in the page, and Unpublish takes it off")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     sponsor = add_acme(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(sponsor, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "sponsor-name", "Acme Robotics");
	click(*ed, "save-draft");
	click(*ed, "publish-sponsor");
	CHECK(text_of(*ed, "editor-confirm-question") == "Publish this draft? The sponsors page changes at once.");
	CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme Robotics");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, sponsor).has_value());

	click(*ed, "unpublish-sponsor");
	CHECK(text_of(*ed, "editor-confirm-question") ==
	      "Take Acme Robotics off the sponsors page? It stays here and can be published again.");
	click(*ed, "unpublish-confirm");
	CHECK_FALSE(fx.content.find_sponsor_by_id(sponsor)->published);
}

// ── The event editor on drafts (Part B) ───────────────────────────────────────

namespace
{
	long long add_kickoff(editor_fixture& fx)
	{
		event_entry e;
		e.title     = "Kickoff";
		e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
		e.season    = 2026;
		e.location  = "The gym";
		return fx.content.add_event(e);
	}
} // namespace

TEST_CASE("a drafter's event editor saves in a draft, with Preview but no Publish, Unpublish or Delete")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     event = add_kickoff(fx);
	sign_in_drafter(fx);

	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(event, ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "save-draft") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "preview-draft") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "publish-event") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "unpublish-event") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-event") == nullptr);
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/events/" + std::to_string(event) + "/preview");
	const auto html = render(*ed);
	CHECK(html.find("id=\"event-editor-form\"") != std::string::npos);
	// An event shows no image: its editor carries no picker to open.
	CHECK(html.find("picker-dialog") == std::string::npos);

	type_into(*ed, "event-date", "2026-01-17");
	type_into(*ed, "event-start-time", "10:00");
	type_into(*ed, "event-location", "The cafeteria");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::event, event);
	REQUIRE(draft.has_value());
	CHECK(draft->payload.placements.empty());
	const auto drafted = admin::event_from_json(draft->payload.snapshot_json);
	REQUIRE(drafted.has_value());
	CHECK(drafted->location == "The cafeteria");
	CHECK(drafted->starts_at == Wt::WDateTime{Wt::WDate{2026, 1, 17}, Wt::WTime{10, 0}});
	// The live event is untouched until a coach publishes.
	CHECK(fx.content.find_event_by_id(event)->location == "The gym");
	CHECK(fx.revisions.history_for(admin::entity_kind::event, event).empty());
	// Reopened, the form is the draft's.
	auto reopened = admin::make_event_editor(event, ctx);
	CHECK(value_of(*reopened, "event-location") == "The cafeteria");
	CHECK(value_of(*reopened, "event-date") == "2026-01-17");
	CHECK(value_of(*reopened, "event-start-time") == "10:00");
}

TEST_CASE("a drafter may create an event from the list, and it starts Not on site with no draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	auto ctx  = fx.context();
	auto list = admin::make_event_list(ctx);
	REQUIRE(list != nullptr);
	click(*list, "new-event");

	const auto created = fx.content.load_events_all();
	REQUIRE(created.size() == 1);
	CHECK_FALSE(created.front().published);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, created.front().id).has_value());
}

TEST_CASE("a second Save draft over a newer event draft is refused and keeps the typing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     event = add_kickoff(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx   = fx.context();
	auto first = admin::make_event_editor(event, ctx);
	auto other = admin::make_event_editor(event, ctx);
	REQUIRE(first != nullptr);
	REQUIRE(other != nullptr);

	type_into(*first, "event-location", "The cafeteria");
	click(*first, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::event, event).has_value());

	type_into(*other, "event-location", "The library");
	click(*other, "save-draft");
	CHECK(text_of(*other, "event-editor-summary") == admin::stale_copy_sentence("event"));
	CHECK(value_of(*other, "event-location") == "The library");
	CHECK(
	  admin::event_from_json(fx.drafts.find(admin::entity_kind::event, event)->payload.snapshot_json)->location ==
	  "The cafeteria");
}

TEST_CASE("an event's Publish… with an end time that is not a time refuses rather than dropping it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     event = add_kickoff(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(event, ctx);
	REQUIRE(ed != nullptr);
	// A saved draft, so Publish… has something to put live.
	type_into(*ed, "event-location", "The cafeteria");
	click(*ed, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::event, event).has_value());

	// The event has no end time, and garbage parses to none: the form must
	// still count as changed, so the refusal says what is wrong.
	tick(*ed, "event-has-end-time", true);
	type_into(*ed, "event-end-time", "half past four");
	click(*ed, "publish-event");
	CHECK(text_of(*ed, "event-editor-summary") ==
	      "Nothing was published: the end time must read like " + admin::time_example + ".");
	CHECK(find_by_id<Wt::WPushButton>(*ed, "publish-confirm") == nullptr);
	CHECK(fx.content.find_event_by_id(event)->location == "The gym");
	CHECK(value_of(*ed, "event-end-time") == "half past four");
}

TEST_CASE("without JavaScript a coach's event Publish asks in the page, and Unpublish takes it off")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     event = add_kickoff(fx);
	fx.sign_in_as(auth::role::admin);
	auto ctx = fx.context();
	auto ed  = admin::make_event_editor(event, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "event-title", "Season kickoff");
	click(*ed, "save-draft");
	click(*ed, "publish-event");
	CHECK(text_of(*ed, "editor-confirm-question") ==
	      "Publish this draft? The schedule and Upcoming Events change at once.");
	CHECK(fx.content.find_event_by_id(event)->title == "Kickoff");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_event_by_id(event)->title == "Season kickoff");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, event).has_value());

	click(*ed, "unpublish-event");
	CHECK(text_of(*ed, "editor-confirm-question") ==
	      "Take Season kickoff off the schedule? It stays here and can be published again.");
	click(*ed, "unpublish-confirm");
	CHECK_FALSE(fx.content.find_event_by_id(event)->published);
}

// ── One draft check per kind (preview of unsaved changes, Task 2) ─────────────
//
// item_draft_refusal is Save draft's check with no form, which the preview of
// unsaved changes also asks: each case gives the function and the editor the
// same typing and expects the same words.

namespace
{
	media::tray_photo tray_photo_for_check(editor_fixture& fx)
	{
		media::tray_photo photo;
		photo.key           = "photo.2026-12-02-7";
		photo.file          = "2026-12-02-7.jpg";
		photo.original_name = "IMG_7.jpg";
		photo.uploaded_by   = 1;
		photo.width         = 64;
		photo.height        = 48;
		REQUIRE(fx.tray.add(photo) > 0);
		return photo;
	}

	// What the editor's Save draft reports for `state` ("" when it saves).
	std::string robot_editor_refusal(editor_fixture& fx, const robot_entry& state)
	{
		auto ctx = fx.context();
		auto ed  = admin::make_robot_editor(state.id, ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "robot-name", state.name);
		type_into(*ed, "robot-slug", state.slug);
		type_into(*ed, "robot-hero-asset-key", state.hero_asset_key);
		click(*ed, "save-draft");
		return fx.drafts.find(admin::entity_kind::robot, state.id).has_value() ? std::string{}
		                                                                       : text_of(*ed, "robot-editor-summary");
	}

	std::string sponsor_editor_refusal(editor_fixture& fx, const sponsor_entry& state)
	{
		auto ctx = fx.context();
		auto ed  = admin::make_sponsor_editor(state.id, ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "sponsor-name", state.name);
		type_into(*ed, "sponsor-url", state.url);
		type_into(*ed, "sponsor-logo-asset-key", state.logo_asset_key);
		click(*ed, "save-draft");
		return fx.drafts.find(admin::entity_kind::sponsor, state.id).has_value()
		         ? std::string{}
		         : text_of(*ed, "sponsor-editor-summary");
	}

	std::string event_editor_refusal(editor_fixture& fx, const event_entry& state, const std::string& date,
	                                 const std::string& start, const std::string& end_time,
	                                 const std::string& end_date)
	{
		auto ctx = fx.context();
		auto ed  = admin::make_event_editor(state.id, ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "event-title", state.title);
		type_into(*ed, "event-date", date);
		type_into(*ed, "event-start-time", start);
		tick(*ed, "event-has-end-time", !end_time.empty());
		type_into(*ed, "event-end-time", end_time);
		tick(*ed, "event-ends-later-day", !end_date.empty());
		type_into(*ed, "event-end-date", end_date);
		click(*ed, "save-draft");
		return fx.drafts.find(admin::entity_kind::event, state.id).has_value() ? std::string{}
		                                                                       : text_of(*ed, "event-editor-summary");
	}
} // namespace

TEST_CASE("item_draft_refusal refuses a robot as Save draft does, in the same words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	robot_entry    other;
	other.name = "Zappy";
	other.slug = "zappy";
	fx.content.add_robot(other);
	sign_in_drafter(fx);
	const auto photo = tray_photo_for_check(fx);

	struct typed
	{
		std::string        name;
		std::string        slug;
		std::string        key;
		std::string        sentence;
		admin::draft_field field;
	};
	const auto t = GENERATE_COPY(
	  typed{"", "sparky", "", "the robot needs a name.", admin::draft_field::name},
	  typed{"Sparky", "", "", "the robot needs a slug.", admin::draft_field::slug},
	  typed{"Sparky", "Sparky Two", "", "a slug may contain lowercase letters, digits and hyphens only.",
	        admin::draft_field::slug},
	  typed{"Sparky", "zappy", "", "another robot already uses the slug 'zappy'.", admin::draft_field::slug},
	  typed{"Sparky", "sparky", "staff.coach-rivera", "the hero image key is not one you can use.",
	        admin::draft_field::image},
	  typed{"Sparky", "sparky", photo.key, "Describe this image, or tick Decorative.", admin::draft_field::image});

	auto state           = *fx.content.find_robot_by_id(robot);
	state.name           = t.name;
	state.slug           = t.slug;
	state.hero_asset_key = t.key;
	auto       ctx       = fx.context();
	const auto base =
	  std::optional{admin::item_draft_base<robot_entry>{.live = *fx.content.find_robot_by_id(robot)}};
	REQUIRE(base.has_value());
	const auto refusal = admin::item_draft_refusal(ctx, state, {}, *base);
	CHECK(refusal.sentence == t.sentence);
	REQUIRE(refusal.marks.size() == 1);
	CHECK(refusal.marks.front().field == t.field);
	CHECK(robot_editor_refusal(fx, state) == refusal.led("The draft was not saved"));
}

TEST_CASE("item_draft_refusal passes a robot's tray photo with its alt text, and a kept key")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	sign_in_drafter(fx);
	const auto photo = tray_photo_for_check(fx);
	auto       ctx   = fx.context();

	auto state           = *fx.content.find_robot_by_id(robot);
	state.hero_asset_key = photo.key;
	const auto base      = admin::item_draft_base<robot_entry>{.live = *fx.content.find_robot_by_id(robot)};
	const std::vector<admin::placement> placed{
	  {.where = "robot-hero", .key = photo.key, .alt_text = "Sparky at the pit", .from_tray = true}};
	const auto passed = admin::item_draft_refusal(ctx, state, placed, base);
	CHECK_FALSE(passed);
	// Accepted as a tray photo: the save looks for it again.
	CHECK(passed.tray_keys == std::set<std::string>{photo.key});

	// A key the readable saved draft holds (a coach put it there) is kept,
	// though the drafter may not see it.
	state.hero_asset_key = "staff.coach-rivera";
	CHECK(admin::item_draft_refusal(ctx, state, {}, base));
	auto with_draft            = base;
	with_draft.draft_image_key = "staff.coach-rivera";
	CHECK_FALSE(admin::item_draft_refusal(ctx, state, {}, with_draft));
}

TEST_CASE("item_draft_refusal refuses a sponsor as Save draft does, and completes a bare domain")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     sponsor = add_acme(fx);
	sign_in_drafter(fx);
	const auto photo = tray_photo_for_check(fx);

	struct typed
	{
		std::string        name;
		std::string        url;
		std::string        key;
		std::string        sentence;
		admin::draft_field field;
	};
	const auto t =
	  GENERATE_COPY(typed{"", "https://acme.example.org", "", "the sponsor needs a name.", admin::draft_field::name},
	                typed{"Acme", "javascript:fetch('/admin')", "", "the sponsor's website is not a web address.",
	                      admin::draft_field::url},
	                typed{"Acme", "https://acme.example.org", "staff.coach-rivera",
	                      "the logo key is not one you can use.", admin::draft_field::image},
	                typed{"Acme", "https://acme.example.org", photo.key, "Describe this image, or tick Decorative.",
	                      admin::draft_field::image});

	auto state           = *fx.content.find_sponsor_by_id(sponsor);
	state.name           = t.name;
	state.url            = t.url;
	state.logo_asset_key = t.key;
	auto       ctx       = fx.context();
	const auto base =
	  std::optional{admin::item_draft_base<sponsor_entry>{.live = *fx.content.find_sponsor_by_id(sponsor)}};
	REQUIRE(base.has_value());
	const auto refusal = admin::item_draft_refusal(ctx, state, {}, *base);
	CHECK(refusal.sentence == t.sentence);
	REQUIRE(refusal.marks.size() == 1);
	CHECK(refusal.marks.front().field == t.field);
	CHECK(sponsor_editor_refusal(fx, state) == refusal.led("The draft was not saved"));

	// A bare domain passes, and is completed as it is saved; what the live
	// sponsor shows is kept as it is.
	auto bare = *fx.content.find_sponsor_by_id(sponsor);
	bare.url  = "acme.com";
	CHECK_FALSE(admin::item_draft_refusal(ctx, bare, {}, *base));
	admin::complete_item_draft(bare, *base);
	CHECK(bare.url == "https://acme.com");
}

TEST_CASE("item_draft_refusal refuses an event as Save draft does, in the same words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     event = add_kickoff(fx);
	sign_in_drafter(fx);

	struct typed
	{
		std::string        title;
		std::string        date;
		std::string        start;
		std::string        end_time;
		std::string        end_date;
		std::string        sentence;
		admin::draft_field field;
	};
	const auto t =
	  GENERATE(typed{"", "2026-01-10", "09:00", "", "", "the event needs a title.", admin::draft_field::title},
	           typed{"Kickoff", "10 January 2026", "09:00", "", "", "the date must read like 2026-03-12.",
	                 admin::draft_field::starts_at},
	           typed{"Kickoff", "2026-01-10", "09:00", "08:00", "", "it would end before it starts.",
	                 admin::draft_field::ends_at},
	           typed{"Kickoff", "2026-01-10", "09:00", "", "2026-01-09",
	                 "the end date must be after the start date.", admin::draft_field::end_date});

	auto state         = *fx.content.find_event_by_id(event);
	state.title        = t.title;
	state.starts_at    = Wt::WDateTime::fromString(t.date + "T" + t.start, admin::datetime_format);
	state.has_end_time = !t.end_time.empty();
	state.has_end_date = !t.end_date.empty();
	state.ends_at  = state.has_end_date ? Wt::WDateTime::fromString(t.end_date + "T00:00", admin::datetime_format)
	                 : state.has_end_time
	                   ? Wt::WDateTime::fromString(t.date + "T" + t.end_time, admin::datetime_format)
	                   : Wt::WDateTime{};
	auto       ctx = fx.context();
	const auto base =
	  std::optional{admin::item_draft_base<event_entry>{.live = *fx.content.find_event_by_id(event)}};
	REQUIRE(base.has_value());
	const auto refusal = admin::item_draft_refusal(ctx, state, {}, *base);
	CHECK(refusal.sentence == t.sentence);
	REQUIRE(refusal.marks.size() == 1);
	CHECK(refusal.marks.front().field == t.field);
	CHECK(event_editor_refusal(fx, state, t.date, t.start, t.end_time, t.end_date) ==
	      refusal.led("The draft was not saved"));
}

// ── Working copies (working-copy spec): Preview shows the typing ──────────

namespace
{
	// Sparky as `fx`'s coach would type it: the live robot with `season`.
	admin::draft_payload sparky_with_season(editor_fixture& fx, long long robot, const std::string& season)
	{
		auto typed   = *fx.content.find_robot_by_id(robot);
		typed.season = season;
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(typed);
		return payload;
	}

	std::string season_of_draft(editor_fixture& fx, long long robot)
	{
		const auto draft = fx.drafts.find(admin::entity_kind::robot, robot);
		REQUIRE(draft.has_value());
		return admin::robot_from_json(draft->payload.snapshot_json)->season;
	}

	std::string season_of_copy(editor_fixture& fx, long long robot)
	{
		const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot);
		REQUIRE(copy.has_value());
		return admin::robot_from_json(copy->payload.snapshot_json)->season;
	}
} // namespace

TEST_CASE("Preview with typed changes stores a copy and does not write the draft")
{
	const bool scripted = GENERATE(true, false);
	CAPTURE(scripted);
	Wt::Test::WTestEnvironment env;
	env.setAjax(scripted);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	auto           ctx   = fx.context();
	auto           ed    = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "robot-season", "Reefscape");
	click(*ed, "preview-draft");

	CHECK(season_of_copy(fx, robot) == "Reefscape");
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot);
	REQUIRE(copy.has_value());
	// Begun from the robot as it stands: its revision now.
	CHECK(copy->base_item_revision == fx.drafts.item_revision(admin::entity_kind::robot, robot));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(fx.content.find_robot_by_id(robot)->season.empty());
	if(scripted)
	{
		// The preview shows the viewer's own copy at /preview.
		CHECK(app.internalPath() == "/admin/robots/" + std::to_string(robot) + "/preview");
	}
	CHECK(text_of(*ed, "robot-editor-summary").empty());
}

TEST_CASE("a copy made over a draft is stale once the draft is saved again, and stays stored")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted"), std::nullopt,
	                       me, 0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;

	auto ctx = fx.context();
	{
		auto ed = admin::make_robot_editor(robot, ctx);
		type_into(*ed, "robot-season", "Typed once");
		click(*ed, "preview-draft");
	}
	CHECK(season_of_copy(fx, robot) == "Typed once");

	// Someone saves the draft; the copy, typed on, is still stored and stale.
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Newer"), version, me,
	                       0) == admin::draft_save::saved);
	auto ed = admin::make_robot_editor(robot, ctx);
	type_into(*ed, "robot-season", "Typed twice");
	click(*ed, "preview-draft");
	CHECK(season_of_copy(fx, robot) == "Typed twice");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
	CHECK(season_of_draft(fx, robot) == "Newer");
}

TEST_CASE("opening the editor with a copy loads it and shows the note")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted"), std::nullopt,
	                       me, 0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept")));
	// Someone else's copy of the same robot is never this person's.
	REQUIRE(test_support::put_copy(fx.drafts, me + 1000, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Not mine")));

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);

	CHECK(value_of(*ed, "robot-season") == "Kept");
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot);
	REQUIRE(copy.has_value());
	CHECK(text_of(*ed, "unsaved-note-text") ==
	      "Your changes from " +
	        ui::short_when(copy->saved_at, ctx.formats, attendance::team_zone().value_or(nullptr)) +
	        " aren't submitted yet.");
	CHECK(find_by_id<Wt::WPushButton>(*ed, "discard-mine") != nullptr);
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*ed, "discard-mine")->isHidden());
	CHECK(find_by_id<Wt::WPushButton>(*ed, "discard-mine")->hasStyleClass("button-destructive"));
	// The banner is still the draft's: the copy is not the draft.
	CHECK(find_by_id<Wt::WWidget>(*ed, "draft-banner") != nullptr);
	CHECK(season_of_draft(fx, robot) == "Drafted");

	// Without a copy: no note, the draft's values.
	fx.drafts.discard_unsaved(me, admin::entity_kind::robot, robot);
	auto plain = admin::make_robot_editor(robot, ctx);
	CHECK(find_by_id<Wt::WWidget>(*plain, "unsaved-note") == nullptr);
	CHECK(value_of(*plain, "robot-season") == "Drafted");
}

TEST_CASE("Discard draft… ends this person's copy with it, and Discard my changes… the copy only")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted"), std::nullopt,
	                       me, 0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept")));

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);

	// Discard draft…: the changes were over that draft, and go with it.
	click(*ed, "discard-draft");
	click(*ed, "discard-draft-confirm");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK(value_of(*ed, "robot-season").empty());

	// A draft and a copy, then Discard my changes…: asked first, in the popup.
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted again"),
	                       std::nullopt, me, 0) == admin::draft_save::saved);
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept again")));
	auto again = admin::make_robot_editor(robot, ctx);
	click(*again, "discard-mine");
	auto* const dialog = find_by_id<ui::modal_dialog>(*again, "editor-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(render(*dialog).find("Discard your changes? The draft is not affected.") != std::string::npos);
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());

	click(*again, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK(season_of_draft(fx, robot) == "Drafted again");
	CHECK(value_of(*again, "robot-season") == "Drafted again");
	CHECK(find_by_id<Wt::WWidget>(*again, "unsaved-note") == nullptr);
	CHECK(test_support::toast_said() == "Discarded your changes. This is the draft.");
}

TEST_CASE("Submit from a loaded copy whose base is stale is refused and keeps the copy")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted"), std::nullopt,
	                       me, 0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept")));
	// Someone saves the draft after the copy was made.
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Newer"), version, me,
	                       0) == admin::draft_save::saved);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	CHECK(value_of(*ed, "robot-season") == "Kept");
	click(*ed, "save-draft");

	CHECK(text_of(*ed, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
	CHECK(season_of_draft(fx, robot) == "Newer");
	CHECK(season_of_copy(fx, robot) == "Kept");
	CHECK(value_of(*ed, "robot-season") == "Kept");

	// Publish is refused the same way, nothing published.
	click(*ed, "publish-robot");
	CHECK(text_of(*ed, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
	CHECK(fx.content.find_robot_by_id(robot)->season.empty());
	CHECK(season_of_copy(fx, robot) == "Kept");
}

TEST_CASE("Submit for review ends the copy")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	// A copy made with no draft, and still none: its base holds.
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept")));

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "save-draft");

	CHECK(season_of_draft(fx, robot) == "Kept");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note") == nullptr);
	CHECK(test_support::toast_said() == "Submitted for review.");
}

TEST_CASE("Publish from a loaded copy submits it on Publish, publishes, and ends the copy")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept")));

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "publish-robot");
	// Asked about the copy, which is still this person's alone.
	CHECK(text_of(*ed, "publish-summary") == "Changed season");
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	click(*ed, "confirm-keep");
	// Cancelled: nothing handed over.
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(fx.content.find_robot_by_id(robot)->season != "Kept");

	click(*ed, "publish-robot");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_robot_by_id(robot)->season == "Kept");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());

	// A copy holding just what the draft holds: kept through the question,
	// handed over (changing nothing) and ended by the confirm, and the draft
	// is published.
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Same"), std::nullopt, me,
	                       0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Same")));
	auto same = admin::make_robot_editor(robot, ctx);
	click(*same, "publish-robot");
	CHECK(fx.drafts.find(admin::entity_kind::robot, robot)->version == version);
	click(*same, "publish-confirm");
	CHECK(fx.content.find_robot_by_id(robot)->season == "Same");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
}

TEST_CASE("a copy a takedown took a photo out of says so in the note, until the next store")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	auto           typed = *fx.content.find_robot_by_id(robot);
	typed.season         = "Kept";
	typed.hero_asset_key = "coach.photo";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(typed);
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot, payload));

	auto ctx = fx.context();
	{
		auto ed = admin::make_robot_editor(robot, ctx);
		CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note-photo") == nullptr);
	}

	REQUIRE(fx.drafts.strip_key_from_unsaved("coach.photo"));
	{
		auto ed = admin::make_robot_editor(robot, ctx);
		CHECK(text_of(*ed, "unsaved-note-photo") == "A photo in your changes was removed from the site.");
		CHECK(value_of(*ed, "robot-season") == "Kept");
		// The next store writes the copy again: what it holds now is what
		// the person has seen.
		type_into(*ed, "robot-season", "Kept, then previewed");
		click(*ed, "preview-draft");
	}
	auto ed = admin::make_robot_editor(robot, ctx);
	CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note-photo") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note") != nullptr);
}

TEST_CASE("a loaded copy typed back to the draft goes when Preview finds nothing unsaved")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted"), std::nullopt,
	                       me, 0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Kept")));

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	type_into(*ed, "robot-season", "Drafted");
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/robots/" + std::to_string(robot) + "/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	auto reopened = admin::make_robot_editor(robot, ctx);
	CHECK(value_of(*reopened, "robot-season") == "Drafted");
	CHECK(find_by_id<Wt::WWidget>(*reopened, "unsaved-note") == nullptr);
}

TEST_CASE("a tab that finds another tab's copy stops, and its Submit writes nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	auto           ctx   = fx.context();

	// Tab A opens with no copy; tab B then keeps one.
	auto tab_a = admin::make_robot_editor(robot, ctx);
	auto tab_b = admin::make_robot_editor(robot, ctx);
	type_into(*tab_b, "robot-season", "Typed in B");
	click(*tab_b, "preview-draft");
	REQUIRE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());

	type_into(*tab_a, "robot-season", "Typed in A");
	click(*tab_a, "save-draft");
	CHECK(text_of(*tab_a, "robot-editor-summary") == std::string{admin::other_tab_words});
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(season_of_copy(fx, robot) == "Typed in B");
}

TEST_CASE("a copy that cannot be read is said so, with Discard my changes…")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture       fx;
	const auto           robot = add_sparky(fx);
	const auto           me    = fx.sign_in_as(auth::role::admin);
	admin::draft_payload broken;
	broken.snapshot_json = "{not json";
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot, broken));

	auto       ctx  = fx.context();
	auto       ed   = admin::make_robot_editor(robot, ctx);
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot);
	CHECK(text_of(*ed, "unsaved-note-text") ==
	      "Your changes from " +
	        ui::short_when(copy->saved_at, ctx.formats, attendance::team_zone().value_or(nullptr)) +
	        " could not be read, so this shows what is saved.");
	CHECK(value_of(*ed, "robot-season").empty());
	click(*ed, "discard-mine");
	click(*ed, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note") == nullptr);
}

TEST_CASE("a robot copy made with no draft is stale once the robot was published since, and keeps the typing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	auto           ctx   = fx.context();
	{
		auto ed = admin::make_robot_editor(robot, ctx);
		type_into(*ed, "robot-season", "Typed");
		click(*ed, "preview-draft");
	}
	REQUIRE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());

	// Someone publishes a change (a draft of theirs, now gone): the robot's
	// revision moves on.
	fx.drafts.raise_item_revision(admin::entity_kind::robot, robot);

	auto ed = admin::make_robot_editor(robot, ctx);
	CHECK(value_of(*ed, "robot-season") == "Typed");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	CHECK(season_of_copy(fx, robot) == "Typed");
	CHECK(value_of(*ed, "robot-season") == "Typed");

	// Publish: refused the same way, nothing published.
	click(*ed, "publish-robot");
	CHECK(text_of(*ed, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
	CHECK(fx.content.find_robot_by_id(robot)->season.empty());

	// Typed on, the copy stays stale: its base is where it was begun.
	type_into(*ed, "robot-season", "Typed again");
	click(*ed, "preview-draft");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "robot-editor-summary") == admin::stale_copy_sentence("robot"));
}

TEST_CASE(
  "an event's Preview is refused while a time does not parse, with the editor's sentence and the typing kept")
{
	const bool                 scripted = GENERATE(true, false);
	Wt::Test::WTestEnvironment env;
	env.setAjax(scripted);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me = fx.sign_in_as(auth::role::admin);
	event_entry    e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season    = 2026;
	e.id        = fx.content.add_event(e);
	auto ctx    = fx.context();
	auto ed     = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	const auto path = app.internalPath();

	type_into(*ed, "event-location", "The gym");
	tick(*ed, "event-has-end-time", true);
	type_into(*ed, "event-end-time", "half past four");
	click(*ed, "preview-draft");
	CHECK(text_of(*ed, "event-editor-summary") ==
	      "Nothing was previewed: the end time must read like " + admin::time_example + ".");
	CHECK(text_of(*ed, "event-end-time-error") ==
	      "Use the form " + admin::time_example + ", or untick Has an end time.");
	// The press stored the form first: the time as typed, kept beside the
	// entry, so nothing typed lives only in the browser.
	REQUIRE(fx.drafts.find_unsaved(me, admin::entity_kind::event, e.id).has_value());
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::event, e.id)->payload.raw_fields.at("event-end-time") ==
	      "half past four");
	CHECK(value_of(*ed, "event-end-time") == "half past four");
	CHECK(value_of(*ed, "event-location") == "The gym");
	CHECK(app.internalPath() == path);

	tick(*ed, "event-has-end-time", false);
	type_into(*ed, "event-date", "10 January");
	click(*ed, "preview-draft");
	CHECK(text_of(*ed, "event-editor-summary") ==
	      "Nothing was previewed: the date must read like " + admin::date_example + ".");
	CHECK(text_of(*ed, "event-date-error") == "Use the form " + admin::date_example + ".");
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::event, e.id)->payload.raw_fields.at("event-date") ==
	      "10 January");

	// Every field reads: the copy is kept, with the location typed.
	type_into(*ed, "event-date", "2026-01-10");
	click(*ed, "preview-draft");
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::event, e.id);
	REQUIRE(copy.has_value());
	CHECK(admin::event_from_json(copy->payload.snapshot_json)->location == "The gym");
	CHECK(copy->payload.raw_fields.empty());
}

TEST_CASE("Discard my changes in a tab whose copy another tab replaced keeps the newer copy and says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     robot = add_sparky(fx);
	const auto     me    = fx.sign_in_as(auth::role::admin);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, sparky_with_season(fx, robot, "Drafted"), std::nullopt,
	                       me, 0) == admin::draft_save::saved);
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Older")));

	auto ctx    = fx.context();
	auto loaded = admin::make_robot_editor(robot, ctx);
	// Another tab of the same person stores newer typing.
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::robot, robot,
	                               sparky_with_season(fx, robot, "Newer")));

	click(*loaded, "discard-mine");
	click(*loaded, "discard-mine-confirm");
	CHECK(season_of_copy(fx, robot) == "Newer");
	CHECK(text_of(*loaded, "robot-editor-summary") == std::string{admin::other_tab_words});

	// Reloaded, it discards for real: the draft, said so.
	auto reloaded = admin::make_robot_editor(robot, ctx);
	click(*reloaded, "discard-mine");
	click(*reloaded, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK(test_support::toast_said() == "Discarded your changes. This is the draft.");
}

// ── Alt text per use: a robot's or sponsor's own place ──────────────────────

TEST_CASE("the robot's hero fields start from its own place's words, and Decorative is saved")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto  sparky = add_sparky(fx);
	robot_entry other;
	other.name           = "Tim";
	other.slug           = "tim";
	other.year           = 2025;
	other.hero_asset_key = "robot.hero";
	const auto tim       = fx.content.add_robot(other);
	{
		auto r           = *fx.content.find_robot_by_id(sparky);
		r.hero_asset_key = "robot.hero";
		REQUIRE(fx.content.update_robot(r));
	}
	const auto place_of = [](long long id) { return media::place_key{.kind = media::place_kind::robot, .id = id}; };
	REQUIRE(
	  fx.seed_described({"robot.hero"},
	                    {{.key       = place_of(sparky),
	                      .image_key = "robot.hero",
	                      .words     = {.alt_text = "Sparky lifting a crate", .credit = "Ava", .decorative = false}},
	                     {.key       = place_of(tim),
	                      .image_key = "robot.hero",
	                      .words     = {.alt_text = "Tim at the regional", .credit = {}, .decorative = false}}})
	    .ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(sparky, ctx);
	REQUIRE(ed != nullptr);
	CHECK_FALSE(find_by_id<Wt::WWidget>(*ed, "robot-hero-placement")->isHidden());
	CHECK(value_of(*ed, "robot-hero-alt") == "Sparky lifting a crate");
	CHECK(value_of(*ed, "robot-hero-credit") == "Ava");

	auto* const box = find_by_id<Wt::WCheckBox>(*ed, "robot-hero-decorative");
	REQUIRE(box != nullptr);
	box->setChecked(true);
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::robot, sparky);
	REQUIRE(draft.has_value());
	REQUIRE(draft->payload.placements.size() == 1);
	CHECK(draft->payload.placements.front().where == "robot-hero");
	CHECK(draft->payload.placements.front().key == "robot.hero");
	CHECK(draft->payload.placements.front().decorative);
	CHECK(draft->payload.placements.front().alt_text.empty());
	CHECK(draft->payload.placements.front().credit == "Ava");
}

TEST_CASE("without JavaScript an album add asks for a description, or Decorative")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto robot = add_sparky(fx);
	REQUIRE(fx.seed_described({"robot.photo"}).ok);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "robot-gallery-album-new-key", "robot.photo");
	click(*ed, "robot-gallery-album-new-submit");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot).has_value());
	CHECK(text_of(*ed, "robot-gallery-album-new-alt-error") == "Describe this photo, or tick Decorative.");

	auto* const box = find_by_id<Wt::WCheckBox>(*ed, "robot-gallery-album-new-decorative");
	REQUIRE(box != nullptr);
	box->setChecked(true);
	click(*ed, "robot-gallery-album-new-submit");
	// Into this person's working copy.
	const auto draft = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot);
	REQUIRE(draft.has_value());
	REQUIRE(draft->payload.album_states.size() == 1);
	REQUIRE(draft->payload.album_states.front().photos.size() == 1);
	CHECK(draft->payload.album_states.front().photos.front().words.decorative);
}

TEST_CASE("Save draft accepts a robot hero and a sponsor logo whose key the image list lacks, with no words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_described({}).ok);
	auto ctx = fx.context();

	SECTION("a robot hero")
	{
		const auto sparky = add_sparky(fx);
		auto       r      = *fx.content.find_robot_by_id(sparky);
		r.hero_asset_key  = "no.such.hero";
		REQUIRE(fx.content.update_robot(r));
		auto ed = admin::make_robot_editor(sparky, ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "robot-season", "Reefscape");
		click(*ed, "save-draft");
		CHECK(text_of(*ed, "robot-hero-alt-error").empty());
		const auto draft = fx.drafts.find(admin::entity_kind::robot, sparky);
		REQUIRE(draft.has_value());
		CHECK(draft->payload.placements.empty());
	}
	SECTION("a sponsor logo")
	{
		sponsor_entry s;
		s.name           = "Acme";
		s.tier           = "Business";
		s.url            = "https://acme.example.org";
		s.logo_asset_key = "no.such.logo";
		s.id             = fx.content.add_sponsor(s);
		auto ed          = admin::make_sponsor_editor(s.id, ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "sponsor-name", "Acme, drafted");
		click(*ed, "save-draft");
		CHECK(text_of(*ed, "sponsor-logo-alt-error").empty());
		const auto draft = fx.drafts.find(admin::entity_kind::sponsor, s.id);
		REQUIRE(draft.has_value());
		CHECK(draft->payload.placements.empty());
	}
}

TEST_CASE("an untouched robot draft saved before per-place words is no change, and Preview keeps no copy")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me    = fx.sign_in_as(auth::role::coach);
	const auto     robot = add_sparky(fx);
	{
		auto live           = *fx.content.find_robot_by_id(robot);
		live.hero_asset_key = "robot.hero";
		REQUIRE(fx.content.update_robot(live));
	}
	REQUIRE(
	  fx.seed_described({"robot.hero"},
	                    {media::place_entry{.key       = {.kind = media::place_kind::robot, .id = robot},
	                                        .image_key = "robot.hero",
	                                        .words = {.alt_text = "Live words", .credit = {}, .decorative = false}}})
	    .ok);
	// Saved before every place had to be described: no placement for it.
	auto snap        = *fx.content.find_robot_by_id(robot);
	snap.description = "Sparky, drafted.";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(snap);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, payload, std::nullopt, me, 0) ==
	        admin::draft_save::saved);

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/robots/" + std::to_string(robot) + "/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
}

// ── The working copy (working-copy spec) ─────────────────────────────────────

namespace
{
	void store_typing(Wt::WWidget& ed, const std::string& form_id)
	{
		auto* const form = find_by_id<admin::working_form>(ed, form_id);
		REQUIRE(form != nullptr);
		form->store_requested().emit(1);
	}

	long long add_build_session(editor_fixture& fx)
	{
		event_entry e;
		e.title        = "Build session";
		e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{18, 0}};
		e.ends_at      = Wt::WDateTime{Wt::WDate{2026, 9, 1}, Wt::WTime{20, 30}};
		e.has_end_time = true;
		e.season       = 2027;
		e.published    = true;
		return fx.content.add_event(e);
	}
} // namespace

TEST_CASE("an opened robot, sponsor or event editor stores nothing while nothing is changed", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me    = fx.sign_in_as(auth::role::admin);
	const auto     robot = add_sparky(fx);
	sponsor_entry  s;
	s.name           = "Acme";
	s.tier           = "Business";
	s.url            = "https://acme.example";
	s.id             = fx.content.add_sponsor(s);
	const auto event = add_build_session(fx);
	auto       ctx   = fx.context();

	{
		auto ed = admin::make_robot_editor(robot, ctx);
		store_typing(*ed, "robot-editor-form");
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	}
	{
		auto ed = admin::make_sponsor_editor(s.id, ctx);
		store_typing(*ed, "sponsor-editor-form");
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::sponsor, s.id).has_value());
	}
	{
		auto ed = admin::make_event_editor(event, ctx);
		store_typing(*ed, "event-editor-form");
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::event, event).has_value());
	}
}

TEST_CASE(
  "a robot's typing is stored as a copy, Submit for review hands it to the draft, and an album add is a store",
  "[working]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture           fx;
	const auto               me    = fx.sign_in_as(auth::role::admin);
	const auto               robot = add_sparky(fx);
	media::manifest_document doc;
	seed_album_photo(fx, doc, "elsewhere", 1);
	REQUIRE(fx.seed_manifest(doc).ok);
	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(robot, ctx);

	type_into(*ed, "robot-season", "Reefscape");
	store_typing(*ed, "robot-editor-form");
	auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot);
	REQUIRE(copy.has_value());
	CHECK(admin::robot_from_json(copy->payload.snapshot_json)->season == "Reefscape");

	// An album add goes into the copy with the typing, and no draft yet.
	type_into(*ed, "robot-gallery-album-new-key", "robot.photo.elsewhere.1");
	type_into(*ed, "robot-gallery-album-new-alt", "Sparky in the pit");
	click(*ed, "robot-gallery-album-new-submit");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
	copy = fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot);
	REQUIRE(copy.has_value());
	CHECK(copy->payload.album_states.size() == 1);
	CHECK(value_of(*ed, "robot-season") == "Reefscape");

	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::robot, robot);
	REQUIRE(draft.has_value());
	CHECK(admin::robot_from_json(draft->payload.snapshot_json)->season == "Reefscape");
	CHECK(draft->payload.album_states.size() == 1);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::robot, robot).has_value());
	CHECK(test_support::toast_said() == "Submitted for review.");
}

TEST_CASE("a sponsor's Submit for review refuses a stale copy with the sentence and keeps it", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me = fx.sign_in_as(auth::role::admin);
	sponsor_entry  s;
	s.name   = "Acme";
	s.tier   = "Business";
	s.url    = "https://acme.example";
	s.id     = fx.content.add_sponsor(s);
	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);

	type_into(*ed, "sponsor-name", "Acme Corp");
	store_typing(*ed, "sponsor-editor-form");
	fx.drafts.raise_item_revision(admin::entity_kind::sponsor, s.id);
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "sponsor-editor-summary") ==
	      "This sponsor changed since you started editing. Discard your changes to start again from the current "
	      "version.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, s.id).has_value());
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::sponsor, s.id).has_value());
}

TEST_CASE("a sponsor's store after the sign-in ended elsewhere retires the tab and writes no copy", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me = fx.sign_in_as(auth::role::admin);
	sponsor_entry  s;
	s.name   = "Acme";
	s.tier   = "Business";
	s.url    = "https://acme.example";
	s.id     = fx.content.add_sponsor(s);
	auto ctx = fx.context();
	auto ed  = admin::make_sponsor_editor(s.id, ctx);

	type_into(*ed, "sponsor-name", "Typed after the sign-in ended");
	fx.session.token_hash = "ended-elsewhere";
	store_typing(*ed, "sponsor-editor-form");
	CHECK(fx.signed_out);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::sponsor, s.id).has_value());
}

TEST_CASE("an event's unreadable date is kept as typed, restored, and refuses Submit, Publish and Preview",
          "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me    = fx.sign_in_as(auth::role::admin);
	const auto     event = add_build_session(fx);
	auto           ctx   = fx.context();
	{
		auto ed = admin::make_event_editor(event, ctx);
		type_into(*ed, "event-date", "next Tuesday");
		type_into(*ed, "event-location", "The shop");
		store_typing(*ed, "event-editor-form");
	}
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::event, event);
	REQUIRE(copy.has_value());
	// The date, and the times the entry cannot hold without it.
	CHECK(copy->payload.raw_fields == std::map<std::string, std::string>{{"event-date", "next Tuesday"},
	                                                                     {"event-end-time", "20:30"},
	                                                                     {"event-start-time", "18:00"}});

	auto ed = admin::make_event_editor(event, ctx);
	CHECK(value_of(*ed, "event-date") == "next Tuesday");
	CHECK(value_of(*ed, "event-start-time") == "18:00");
	CHECK(value_of(*ed, "event-end-time") == "20:30");
	CHECK(ticked(*ed, "event-has-end-time"));
	CHECK(value_of(*ed, "event-location") == "The shop");
	// Reopened, untouched: the copy stays as it is (raw text and all).
	store_typing(*ed, "event-editor-form");
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::event, event)->copy_version == copy->copy_version);

	click(*ed, "save-draft");
	CHECK(text_of(*ed, "event-editor-summary") == "The draft was not saved: the date must read like 2026-03-12.");
	CHECK(text_of(*ed, "event-date-error") == "Use the form 2026-03-12.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, event).has_value());

	click(*ed, "publish-event");
	CHECK(text_of(*ed, "event-editor-summary") == "Nothing was published: the date must read like 2026-03-12.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());

	click(*ed, "preview-draft");
	CHECK(text_of(*ed, "event-editor-summary") == "Nothing was previewed: the date must read like 2026-03-12.");
	CHECK(value_of(*ed, "event-date") == "next Tuesday");

	// Put right, it submits, and the draft holds no raw field.
	type_into(*ed, "event-date", "2026-09-08");
	click(*ed, "save-draft");
	const auto draft = fx.drafts.find(admin::entity_kind::event, event);
	REQUIRE(draft.has_value());
	CHECK(admin::event_from_json(draft->payload.snapshot_json)->starts_at.date() == Wt::WDate{2026, 9, 8});
	CHECK(draft->payload.raw_fields.empty());
}

// Wt calls a widget's virtual load() when the widget joins a loaded tree, and
// its own load() is what marks the widget and its children loaded. An editor
// that declares its own load() (it once read its saved state under that name)
// silently overrides Wt's: the widget never loads, Wt logs "improper load()
// implementation", and its state is read again behind its back.
TEST_CASE("each drafted item editor loads as a Wt widget once it joins the page")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	robot_entry    r;
	r.slug = "tim";
	r.name = "Tim";
	r.id   = fx.content.add_robot(r);
	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.id   = fx.content.add_sponsor(s);
	event_entry e;
	e.title     = "Kickoff";
	e.starts_at = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{9, 0}};
	e.id        = fx.content.add_event(e);

	auto                                      ctx = fx.context();
	std::vector<std::unique_ptr<Wt::WWidget>> editors;
	editors.push_back(admin::make_robot_editor(r.id, ctx));
	editors.push_back(admin::make_sponsor_editor(s.id, ctx));
	editors.push_back(admin::make_event_editor(e.id, ctx));
	for(auto& made: editors)
	{
		REQUIRE(made != nullptr);
		auto* const editor = made.get();
		app.root()->addWidget(std::move(made));
		CHECK(editor->loaded());
	}
}

TEST_CASE("the robot's hero, gallery and the sponsor's logo each have the block Used in lands on", "[anchors]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	robot_entry r;
	r.year = 2014;
	r.name = "Robbie";
	r.slug = "robbie-2014";
	r.id   = fx.content.add_robot(r);

	sponsor_entry s;
	s.name = "Example Foundation";
	s.tier = "Foundations";
	s.id   = fx.content.add_sponsor(s);

	auto ctx   = fx.context();
	auto robot = admin::make_robot_editor(r.id, ctx);
	REQUIRE(robot != nullptr);
	auto* const hero = find_by_id<Wt::WContainerWidget>(*robot, "robot-hero-image");
	REQUIRE(hero != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*hero, "robot-hero-asset-key") != nullptr);
	auto* const gallery = find_by_id<Wt::WContainerWidget>(*robot, "robot-gallery-album");
	REQUIRE(gallery != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*gallery, "robot-gallery-album-photos") != nullptr);

	auto sponsor = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(sponsor != nullptr);
	auto* const logo = find_by_id<Wt::WContainerWidget>(*sponsor, "sponsor-logo-image");
	REQUIRE(logo != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*logo, "sponsor-logo-asset-key") != nullptr);
}

// ── The Sponsors list sets the order (sponsors drag design, Part 1) ───────────

namespace
{
	std::string sponsors_attribute(Wt::WWidget& root, const std::string& id, const std::string& name)
	{
		auto* const widget = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(widget != nullptr);
		return widget->attributeValue(name).toUTF8();
	}

	// A tier's table as drawn: its data-sponsors-build.
	std::string tier_stamp(Wt::WWidget& list, const std::string& table)
	{
		return sponsors_attribute(list, table, "data-sponsors-build");
	}

	// What sponsors_drag.js sends for a drop.
	void drop_sponsor(Wt::WWidget& list, const std::string& tier, long long sponsor, int index,
	                  const std::string& build)
	{
		auto* const bridge = find_by_id<admin::sponsors_drop_bridge>(list, "sponsors-drop-bridge");
		REQUIRE(bridge != nullptr);
		bridge->dropped().emit(tier, std::to_string(sponsor), index, build);
	}

	long long add_tiered(editor_fixture& fx, const std::string& name, const std::string& tier, int order,
	                     bool published = true)
	{
		sponsor_entry s;
		s.name       = name;
		s.tier       = tier;
		s.sort_order = order;
		s.published  = published;
		return fx.content.add_sponsor(s);
	}

	std::vector<long long> tier_order(editor_fixture& fx, const std::string& tier)
	{
		std::vector<long long> ids;
		for(const auto& s: fx.content.load_sponsors_by_tier(tier, false))
		{
			ids.push_back(s.id);
		}
		return ids;
	}
} // namespace

TEST_CASE("the sponsors list is a table per tier, with the order note and no Order field or Tier column",
          "[sponsor_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto atlas  = add_tiered(fx, "Atlas", "Business", 1);
	const auto beacon = add_tiered(fx, "Beacon", "Business", 2);
	const auto nasa   = add_tiered(fx, "NASA", "Foundations", 1);
	const auto typo   = add_tiered(fx, "Typo Inc", "Busines", 1);

	auto       ctx  = fx.context();
	auto       list = admin::make_sponsor_list(ctx);
	const auto html = render(*list);
	CHECK(text_of(*list, "sponsors-order-note") == "Sponsors appear on the site in this order within each tier.");
	CHECK(tier_stamp(*list, "sponsors-tier-business") == admin::list_stamp({atlas, beacon}));
	CHECK(tier_stamp(*list, "sponsors-tier-foundations") == admin::list_stamp({nasa}));
	CHECK(tier_stamp(*list, "sponsors-tier-other-1") == admin::list_stamp({typo}));
	CHECK(sponsors_attribute(*list, "sponsors-tier-other-1", "data-sponsors-tier") == "Busines");
	CHECK(find_by_id<Wt::WWidget>(*list, "sponsors-tier-education") == nullptr);
	// The public tiers first, in the page's order, then the one it cannot show.
	CHECK(html.find("sponsors-tier-business") < html.find("sponsors-tier-foundations"));
	CHECK(html.find("sponsors-tier-foundations") < html.find("sponsors-tier-other-1"));
	CHECK(html.find("sponsor-row-order") == std::string::npos);
	CHECK(html.find("sponsor-row-tier") == std::string::npos);
	CHECK(html.find(">Move Atlas up</span>") != std::string::npos);
	// Each tier headed by its name, an h2 under the screen's h1, before its
	// table; the table keeps its caption (hidden), so it stays named.
	const auto* const business = find_by_id<Wt::WText>(*list, "sponsors-tier-business-heading");
	REQUIRE(business != nullptr);
	CHECK(business->htmlTagName() == "h2");
	CHECK(business->text().toUTF8() == "Business");
	CHECK(find_by_id<Wt::WText>(*list, "sponsors-tier-other-1-heading")->text().toUTF8() == "Busines");
	CHECK(html.find("id=\"sponsors-tier-business-heading\"") < html.find("id=\"sponsors-tier-business\""));
	const auto caption = html.find("<caption");
	REQUIRE(caption != std::string::npos);
	CHECK(html.substr(caption, html.find('>', caption) - caption).find("visually-hidden") != std::string::npos);

	for(const auto id: {atlas, beacon, nasa, typo})
	{
		const auto key = std::to_string(id);
		CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-grip-" + key) != nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-up-" + key) != nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-down-" + key) != nullptr);
	}
	// The ends of each tier are disabled: a sponsor alone in its tier moves nowhere.
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*list, "sponsors-up-" + std::to_string(atlas))->isEnabled());
	CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-down-" + std::to_string(atlas))->isEnabled());
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*list, "sponsors-down-" + std::to_string(beacon))->isEnabled());
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*list, "sponsors-up-" + std::to_string(nasa))->isEnabled());
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*list, "sponsors-down-" + std::to_string(nasa))->isEnabled());
}

TEST_CASE("a coach's drop renumbers the tier live and records History, raising no item revision",
          "[sponsor_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto atlas  = add_tiered(fx, "Atlas", "Business", 1);
	const auto beacon = add_tiered(fx, "Beacon", "Business", 2);
	const auto cobalt = add_tiered(fx, "Cobalt", "Business", 3);
	const auto nasa   = add_tiered(fx, "NASA", "Foundations", 7);
	const auto before = fx.drafts.item_revision(admin::entity_kind::sponsor, cobalt);

	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	drop_sponsor(*list, "Business", cobalt, 0, tier_stamp(*list, "sponsors-tier-business"));

	CHECK(tier_order(fx, "Business") == std::vector<long long>{cobalt, atlas, beacon});
	CHECK(fx.content.find_sponsor_by_id(cobalt)->sort_order == 1);
	CHECK(fx.content.find_sponsor_by_id(beacon)->sort_order == 3);
	CHECK(fx.content.find_sponsor_by_id(nasa)->sort_order == 7);
	CHECK(test_support::toast_said() == "Moved Cobalt to position 1 of 3 in Business.");
	CHECK(tier_stamp(*list, "sponsors-tier-business") == admin::list_stamp({cobalt, atlas, beacon}));

	const auto history = fx.revisions.history_for(admin::entity_kind::sponsor, cobalt);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Reordered the sponsors");
	CHECK(history.front().actor_id == fx.session.user_id);
	CHECK(fx.drafts.item_revision(admin::entity_kind::sponsor, cobalt) == before);
	CHECK_FALSE(fx.revisions.latest_revision_id(admin::entity_kind::sponsor, cobalt).has_value());

	click(*list, "sponsors-down-" + std::to_string(cobalt));
	CHECK(tier_order(fx, "Business") == std::vector<long long>{atlas, cobalt, beacon});
	CHECK(test_support::toast_said() == "Moved Cobalt down.");
	click(*list, "sponsors-up-" + std::to_string(cobalt));
	CHECK(tier_order(fx, "Business") == std::vector<long long>{cobalt, atlas, beacon});
	CHECK(test_support::toast_said() == "Moved Cobalt up.");

	// Dropped back in its own place: nothing written, nothing said.
	toasts.clear();
	drop_sponsor(*list, "Business", cobalt, 0, tier_stamp(*list, "sponsors-tier-business"));
	CHECK(toasts.shown().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, cobalt).size() == 3);
}

TEST_CASE("a sponsor drop on a tier changed since is refused, and one added since refuses nothing",
          "[sponsor_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto atlas  = add_tiered(fx, "Atlas", "Business", 1);
	const auto beacon = add_tiered(fx, "Beacon", "Business", 2);
	const auto cobalt = add_tiered(fx, "Cobalt", "Business", 3);

	auto ctx   = fx.context();
	auto list  = admin::make_sponsor_list(ctx);
	auto build = tier_stamp(*list, "sponsors-tier-business");

	// Another tab swapped the sponsors either side of the place.
	REQUIRE(fx.content.reorder_sponsors("Business", {beacon, atlas, cobalt}));
	toasts.clear();
	drop_sponsor(*list, "Business", cobalt, 1, build);
	CHECK(tier_order(fx, "Business") == std::vector<long long>{beacon, atlas, cobalt});
	CHECK(render(*list).find("This list changed since it was shown. Nothing was moved.") != std::string::npos);
	CHECK(toasts.shown().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, cobalt).empty());

	// Drawn again; someone adds a sponsor at the end: the move stands.
	build           = tier_stamp(*list, "sponsors-tier-business");
	const auto zeta = add_tiered(fx, "Zeta", "Business", 9, false);
	drop_sponsor(*list, "Business", cobalt, 0, build);
	CHECK(tier_order(fx, "Business") == std::vector<long long>{cobalt, beacon, atlas, zeta});

	// A drop naming another tier than the sponsor's (its tier changed since,
	// or a forged report): stale, nothing moved.
	drop_sponsor(*list, "Foundations", cobalt, 0, admin::list_stamp({cobalt}));
	CHECK(tier_order(fx, "Business") == std::vector<long long>{cobalt, beacon, atlas, zeta});
	CHECK(render(*list).find("This list changed since it was shown.") != std::string::npos);

	// Ids that do not read: redrawn, nothing moved.
	drop_sponsor(*list, "Business", cobalt, 1, "garbage");
	CHECK(tier_order(fx, "Business") == std::vector<long long>{cobalt, beacon, atlas, zeta});
}

TEST_CASE("a sponsor move whose order cannot be written moves nothing and leaves no History row",
          "[sponsor_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto atlas  = add_tiered(fx, "Atlas", "Business", 1);
	const auto beacon = add_tiered(fx, "Beacon", "Business", 2);
	{
		Wt::Dbo::Transaction t{fx.content.session_for_test()};
		fx.content.session_for_test().execute("CREATE TRIGGER no_order BEFORE UPDATE OF sort_order ON sponsor BEGIN "
		                                      "SELECT RAISE(ABORT, 'no order'); END");
	}

	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	toasts.clear();
	drop_sponsor(*list, "Business", beacon, 0, tier_stamp(*list, "sponsors-tier-business"));
	CHECK(tier_order(fx, "Business") == std::vector<long long>{atlas, beacon});
	CHECK(render(*list).find("The new order could not be saved. Nothing was moved.") != std::string::npos);
	CHECK(toasts.shown().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, beacon).empty());
}

TEST_CASE("a drafter moves only sponsors not on the site, and the others keep their order", "[sponsor_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     atlas  = add_tiered(fx, "Atlas", "Business", 1);
	const auto     beacon = add_tiered(fx, "Beacon", "Business", 2);
	const auto     draft  = add_tiered(fx, "Newcomer", "Business", 3, false);
	sign_in_drafter(fx);

	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	for(const auto id: {atlas, beacon})
	{
		const auto key = std::to_string(id);
		CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-grip-" + key) == nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-up-" + key) == nullptr);
	}
	CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-grip-" + std::to_string(draft)) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*list, "sponsors-up-" + std::to_string(draft)) != nullptr);

	drop_sponsor(*list, "Business", draft, 1, tier_stamp(*list, "sponsors-tier-business"));
	CHECK(tier_order(fx, "Business") == std::vector<long long>{atlas, draft, beacon});

	// A forged move of a live sponsor: refused, nothing moved.
	drop_sponsor(*list, "Business", beacon, 0, tier_stamp(*list, "sponsors-tier-business"));
	CHECK(tier_order(fx, "Business") == std::vector<long long>{atlas, draft, beacon});
	CHECK(render(*list).find("That sponsor is on the site now; only a coach can move it.") != std::string::npos);
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, beacon).empty());
}

TEST_CASE("a new sponsor goes last in its own tier, whatever the other tiers' orders", "[sponsor_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture    fx;
	const std::string tier{content::sponsor_tiers.front()};
	const std::string other{content::sponsor_tiers.back()};
	REQUIRE(tier != other);
	add_tiered(fx, "Atlas", tier, 1);
	add_tiered(fx, "Beacon", tier, 2);
	add_tiered(fx, "NASA", other, 9);
	fx.sign_in_as(auth::role::coach);

	auto ctx  = fx.context();
	auto list = admin::make_sponsor_list(ctx);
	click(*list, "new-sponsor");

	const auto in_tier = fx.content.load_sponsors_by_tier(tier, false);
	REQUIRE(in_tier.size() == 3);
	CHECK(in_tier.back().name == "Untitled sponsor");
	CHECK(in_tier.back().sort_order == 3);
}
