#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <regex>
#include <string>

#include "admin/admin_shell.hpp"
#include "admin/draft_checks.hpp"
#include "admin/history_view.hpp"
#include "admin/page_order.hpp"
#include "admin_test_fixture.hpp"
#include "media/manifest_document.hpp"
#include "widgets/date_text.hpp"
#include "zone_scope.hpp"

// What this file is for.
//
// tests/test_revision_db.cpp drives revert_to directly and pins what a revert
// does to the database. Nothing there touches the screen, so every one of
// those guards would stay green if the Revert button were wired to a lambda
// that did nothing at all. That is precisely the gap Task 10's first test file
// shipped with — render-only assertions over a screen whose controls were
// never pressed — so the tests below press the button a coach presses and then
// look at the database, rather than at the markup.

namespace
{
	// A page, one section, and a revision holding that original state, with the
	// page since edited. The arrangement every revert test needs.
	struct edited_page
	{
		long long page_id{0};
		long long revision_id{0};
	};

	edited_page make_edited_page(editor_fixture& fx, long long actor_id)
	{
		page_entry p;
		p.slug      = "frc";
		p.title     = "Original title";
		p.published = false;
		p.id        = fx.content.add_page(p);

		section_entry s;
		s.page_id = p.id;
		s.ordinal = 1;
		s.type    = "text";
		s.body    = "Original body.";
		fx.content.add_section(s);

		admin::page_snapshot before;
		before.page     = *fx.content.find_page_by_id(p.id);
		before.sections = fx.content.load_sections(p.id);

		const auto rev =
		  fx.revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), actor_id, "Changed title");

		auto edited      = *fx.content.find_page_by_id(p.id);
		edited.title     = "Changed title";
		edited.published = true;
		fx.content.update_page(edited);

		auto edited_section = fx.content.load_sections(p.id)[0];
		edited_section.body = "Changed body.";
		fx.content.update_section(edited_section);

		return edited_page{p.id, rev};
	}
} // namespace

TEST_CASE("pressing Revert restores the page and appends a revision")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: a revert re-checks the sign-in.
	const auto me     = fx.sign_in_as(auth::role::admin);
	const auto target = make_edited_page(fx, me);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	REQUIRE(view != nullptr);

	// The button a coach presses, addressed by the id the markup carries.
	click(*view, "revert-" + std::to_string(target.revision_id));

	const auto restored = fx.content.find_page_by_id(target.page_id);
	REQUIRE(restored.has_value());
	CHECK(restored->title == "Original title");
	CHECK_FALSE(restored->published);
	REQUIRE(fx.content.load_sections(target.page_id).size() == 1);
	CHECK(fx.content.load_sections(target.page_id)[0].body == "Original body.");

	// Append-only through the screen too: the restored revision is still
	// there, and the revert added one of its own.
	const auto history = fx.revisions.history_for(admin::entity_kind::page, target.page_id);
	REQUIRE(history.size() == 2);
	CHECK(history[0].summary == "State before an attempted revert to revision 1");
}

TEST_CASE("a page's revert restores its content and keeps its current place in the menu")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me     = fx.sign_in_as(auth::role::admin);
	const auto     target = make_edited_page(fx, me);
	// The snapshot says 0; the Pages list has since put the page third.
	auto moved      = *fx.content.find_page_by_id(target.page_id);
	moved.nav_order = 3;
	REQUIRE(fx.content.update_page(moved));

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(target.revision_id));

	const auto restored = fx.content.find_page_by_id(target.page_id);
	REQUIRE(restored.has_value());
	CHECK(restored->title == "Original title");
	CHECK(restored->nav_order == 3);
}

TEST_CASE("a move on the Pages list is listed with no Revert, which would restore no order")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture       fx;
	const auto           me     = fx.sign_in_as(auth::role::admin);
	const auto           target = make_edited_page(fx, me);
	admin::page_snapshot now;
	now.page        = *fx.content.find_page_by_id(target.page_id);
	now.sections    = fx.content.load_sections(target.page_id);
	const auto move = fx.revisions.record(admin::entity_kind::page, target.page_id, admin::to_json(now), me,
	                                      std::string{admin::page_reorder_summary});

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);
	CHECK(html.find("Reordered the pages") != std::string::npos);
	CHECK(html.find("revert-" + std::to_string(move) + "\"") == std::string::npos);
	CHECK(text_of(*view, "revert-none-" + std::to_string(move)) == "The order is set on the Pages list.");
	// The page's content revision keeps its Revert.
	CHECK(html.find("revert-" + std::to_string(target.revision_id) + "\"") != std::string::npos);
}

TEST_CASE("a move on the Sponsors list is listed with no Revert, saying where the order is set")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me = fx.sign_in_as(auth::role::admin);
	sponsor_entry  sponsor;
	sponsor.name    = "Acme";
	sponsor.tier    = "Business";
	sponsor.id      = fx.content.add_sponsor(sponsor);
	const auto edit = fx.revisions.record(admin::entity_kind::sponsor, sponsor.id, admin::to_json(sponsor), me,
	                                      "Edited the sponsor 'Acme'");
	const auto move = fx.revisions.record(admin::entity_kind::sponsor, sponsor.id, admin::to_json(sponsor), me,
	                                      std::string{admin::sponsor_reorder_summary});

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);
	CHECK(html.find("Reordered the sponsors") != std::string::npos);
	CHECK(html.find("revert-" + std::to_string(move) + "\"") == std::string::npos);
	CHECK(text_of(*view, "revert-none-" + std::to_string(move)) == "The order is set on the Sponsors list.");
	CHECK(html.find("revert-" + std::to_string(edit) + "\"") != std::string::npos);
	// A move changes no content: the latest revision a draft is based on is
	// the edit.
	CHECK(fx.revisions.latest_revision_id(admin::entity_kind::sponsor, sponsor.id) == edit);
}

TEST_CASE("a revert through the screen is credited to the signed-in administrator")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// The revision being reverted belongs to somebody else. The revert is a
	// separate act by a separate person, and recording it against the original
	// author would make the history name the wrong coach.
	const auto target = make_edited_page(fx, 11);

	// A real sign-in: a revert re-checks it.
	const auto reverter = fx.sign_in_as(auth::role::admin);
	REQUIRE(reverter != 11);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(target.revision_id));

	const auto history = fx.revisions.history_for(admin::entity_kind::page, target.page_id);
	REQUIRE(history.size() == 2);
	CHECK(history[0].actor_id == reverter);
	CHECK(history[1].actor_id == 11);
}

TEST_CASE("the screen rebuilds after a revert so the new revision is on it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto target = make_edited_page(fx, 7);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(target.revision_id));

	// The revert's own revision has a Revert button of its own, so undoing the
	// undo is one more press rather than a database edit. A screen that did not
	// rebuild would still be showing only the original row.
	const auto history = fx.revisions.history_for(admin::entity_kind::page, target.page_id);
	REQUIRE(history.size() == 2);
	const auto html = render(*view);
	CHECK(html.find("revert-" + std::to_string(history[0].id)) != std::string::npos);

	// And pressing it really does put the edit back.
	click(*view, "revert-" + std::to_string(history[0].id));
	CHECK(fx.content.find_page_by_id(target.page_id)->title == "Changed title");
}

TEST_CASE("pressing Revert on a corrupt revision reports and writes nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto page_id = fx.add_page("frc", true);

	const auto corrupt = fx.revisions.record(admin::entity_kind::page, page_id, "{not json", 7, "Corrupt");

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(corrupt));

	// The page is untouched — the whole reason revert_to refuses — and the
	// person who pressed the button is told so rather than left believing a
	// restore happened.
	CHECK(fx.content.find_page_by_id(page_id)->title == "Title frc");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page_id).size() == 1);

	const auto message = text_of(*view, "history-summary");
	CHECK(message.find("Nothing was reverted") != std::string::npos);
}

TEST_CASE("a page deleted after the screen rendered is restored, not refused")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto target = make_edited_page(fx, 7);

	// Rendered while the page still exists, so the row carries an ordinary
	// Revert button — then deleted underneath it, by another coach or another
	// tab. The screen's view of the world is always one action out of date,
	// which is why the handler decides for itself rather than trusting what it
	// rendered.
	//
	// This used to assert a refusal, and that was the right answer while
	// restoring was impossible. Now the same button covers both: the handler
	// finds no live page and puts it back under its own id.
	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	REQUIRE(render(*view).find("revert-" + std::to_string(target.revision_id)) != std::string::npos);

	fx.content.delete_page(target.page_id);
	click(*view, "revert-" + std::to_string(target.revision_id));

	const auto restored = fx.content.find_page_by_id(target.page_id);
	REQUIRE(restored.has_value());
	CHECK(restored->id == target.page_id);
	CHECK(text_of(*view, "history-summary").find("Nothing was reverted") == std::string::npos);
}

TEST_CASE("pressing Revert restores a robot through the screen")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);

	robot_entry r;
	r.year        = 2024;
	r.name        = "Hydra";
	r.slug        = "hydra";
	r.description = "Original description.";
	r.id          = fx.content.add_robot(r);

	const auto rev =
	  fx.revisions.record(admin::entity_kind::robot, r.id, admin::to_json(*fx.content.find_robot_by_id(r.id)), 7,
	                      "Changed the description");

	auto edited        = *fx.content.find_robot_by_id(r.id);
	edited.description = "Changed description.";
	fx.content.update_robot(edited);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(rev));

	// The robots editor lands in Task 12, but robot revisions can already be
	// recorded and this screen already offers to revert them. A button that
	// silently did nothing would be worse than no button at all.
	CHECK(fx.content.find_robot_by_id(r.id)->description == "Original description.");
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, r.id).size() == 2);
}

TEST_CASE("reverting a robot's slug takes its gallery back with it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);

	robot_entry r;
	r.year         = 2024;
	r.name         = "Hydra";
	r.slug         = "hydra";
	r.id           = fx.content.add_robot(r);
	const auto rev = fx.revisions.record(admin::entity_kind::robot, r.id,
	                                     admin::to_json(*fx.content.find_robot_by_id(r.id)), 7, "Changed slug");

	// The state after the editor renamed it: slug and album both "hydra-2".
	auto renamed = *fx.content.find_robot_by_id(r.id);
	renamed.slug = "hydra-2";
	fx.content.update_robot(renamed);
	fx.write_media_file("img/hydra-1.png");
	media::manifest_document doc;
	doc.assets.push_back(asset_entry{.key = "robot.hydra.1", .path = "img/hydra-1.png"});
	doc.media_items.push_back(
	  media_item_entry{.year = 2024, .album = "hydra-2", .caption = "", .asset_key = "robot.hydra.1", .ordinal = 1});
	REQUIRE(fx.seed_manifest(doc).ok);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(rev));

	CHECK(fx.content.find_robot_by_id(r.id)->slug == "hydra");
	CHECK(fx.media.load_album("hydra").size() == 1);
	CHECK(fx.media.load_album("hydra-2").empty());
}

TEST_CASE("the history screen names the actor, the entity and what changed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page_id = fx.add_page("frc", true);

	const auto created = fx.users.create_user("coach.hall", "Dana Hall", auth::role::admin, auth::actor::system());
	REQUIRE(created.has_value());

	fx.revisions.record(admin::entity_kind::page, page_id, "{}", created->user_id, "Changed title and nav order");

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	// Who, which entity, and what actually changed. "Edited page" on every row
	// is a log, not a history.
	CHECK(html.find("Dana Hall") != std::string::npos);
	CHECK(html.find("Changed title and nav order") != std::string::npos);
	// The entity by its live name, and the kind as a word. Both are checked
	// inside their own cell rather than anywhere on the page: "frc" and "Page"
	// both appear in the Revert button's aria-label too, so a bare substring
	// search would pass with the whole row body missing.
	CHECK(html.find(">frc</") != std::string::npos);
	CHECK(html.find(">Page</") != std::string::npos);
}

TEST_CASE("a revision by a removed account renders as the removed-member name")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page_id = fx.add_page("frc", true);

	// Two managers, because remove_user refuses to remove the last one.
	const auto keeper = fx.users.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system());
	REQUIRE(keeper.has_value());
	const auto leaver = fx.users.create_user("leaver", "Robin Vale", auth::role::admin, auth::actor::system());
	REQUIRE(leaver.has_value());

	fx.revisions.record(admin::entity_kind::page, page_id, "{}", leaver->user_id, "Changed title");

	{
		auto       ctx  = fx.context();
		auto       view = admin::make_history_view(ctx);
		const auto html = render(*view);
		CHECK(html.find("Robin Vale") != std::string::npos);
	}

	REQUIRE(fx.users.remove_user(leaver->user_id, auth::actor::user(keeper->user_id)) == auth::admin_error::none);

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	// Revisions reference actor_id only, matching auth_event, so a removed
	// account leaves rows that say what happened without saying who it was.
	// The row still renders — history is append-only and nothing may drop out
	// of it — and the absence is spelled out rather than left as a blank cell
	// that reads as a bug.
	//
	// Asserted through auth::removed_member_name rather than against a
	// literal. This screen used to say "(deleted user)" while the five task
	// screens said "a removed member" — one rule, eight implementations, two
	// answers. Naming the constant is what stops the test from re-encoding a
	// second spelling if the first ever moves.
	CHECK(html.find("Robin Vale") == std::string::npos);
	CHECK(html.find(std::string{auth::removed_member_name}) != std::string::npos);
	CHECK(html.find("Changed title") != std::string::npos);
}

TEST_CASE("a revision whose entity was deleted stays listed and offers Restore")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     target = make_edited_page(fx, 7);
	fx.content.delete_page(target.page_id);

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	// The row cannot simply vanish: history is append-only, and a coach
	// looking for "what happened to that page" is looking for exactly this
	// row.
	//
	// The id is spelled out rather than looking for the bare word "deleted":
	// this revision's actor does not exist either, so its Who cell already
	// names a removed member and a bare search passes with the entity column
	// left blank. Measured, not assumed — with entity_label's fallback mutated
	// to return "", the bare-word form stayed green and this one failed.
	CHECK(html.find("#" + std::to_string(target.page_id) + " (deleted)") != std::string::npos);
	CHECK(html.find("Changed title") != std::string::npos);

	// A button, where there used to be none. It used to be suppressed because
	// revert_to refused a deleted entity outright; content_db::restore_page
	// removed that reason, so withholding the control now hides a working
	// action rather than protecting anyone from a broken one.
	CHECK(html.find("revert-" + std::to_string(target.revision_id)) != std::string::npos);
	CHECK(html.find("Deleted — cannot be restored") == std::string::npos);

	// Labelled for what it will actually do — and the accessible name follows
	// the visible word, as WCAG 2.5.3 requires.
	CHECK(html.find("Restore") != std::string::npos);
	CHECK(html.find("Restore Page") != std::string::npos);

	// And the intro no longer claims deletion is permanent, which it is not.
	CHECK(html.find("cannot be reverted") == std::string::npos);
	CHECK(html.find("no longer permanent") != std::string::npos);
}

TEST_CASE("an empty history says so rather than rendering a headings-only table")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx  = fx.context();
	auto           view = admin::make_history_view(ctx);

	CHECK_FALSE(text_of(*view, "history-empty").empty());
	CHECK(render(*view).find("<table") == std::string::npos);
}

TEST_CASE("the history screen carries one h1 and an accessible table")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page_id = fx.add_page("frc", true);
	fx.revisions.record(admin::entity_kind::page, page_id, "{}", 7, "Changed title");

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	// One h1 per page is a site-wide rule and an axe rule; admin_shell owns
	// it, and this screen must not add a second.
	CHECK(html.find("<h1") != std::string::npos);
	CHECK(html.find("<h1") == html.rfind("<h1"));

	// Without scope, a screen reader cannot tell a column header from a row
	// header, and axe flags the table.
	CHECK(html.find("scope=\"col\"") != std::string::npos);
	CHECK(html.find("<caption") != std::string::npos);
}

TEST_CASE("every Revert button has a name that says which change it undoes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     first  = fx.add_page("frc", true);
	const auto     second = fx.add_page("media", true);
	fx.revisions.record(admin::entity_kind::page, first, "{}", 7, "Changed title");
	fx.revisions.record(admin::entity_kind::page, second, "{}", 7, "Changed nav order");

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	// Otherwise every button on the screen is named "Revert" and a
	// screen-reader user tabbing the table hears nothing that says which
	// change they are about to undo.
	CHECK(html.find("aria-label=\"Revert Page frc to revision 1\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Revert Page media to revision 1\"") != std::string::npos);
}

TEST_CASE("the mutation controls on this screen are buttons, not links")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page_id = fx.add_page("frc", true);
	fx.revisions.record(admin::entity_kind::page, page_id, "{}", 7, "Changed title");

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	// A revert writes restored content over live rows. Behind a link that is
	// a destructive act on a GET, which a prefetcher or a crawler will follow
	// without anyone pressing anything.
	const auto id_pos = html.find("id=\"revert-");
	REQUIRE(id_pos != std::string::npos);
	const auto tag_start = html.rfind('<', id_pos);
	REQUIRE(tag_start != std::string::npos);
	CHECK(html.substr(tag_start, 7) == "<button");

	// And no nested <form>: Wt's progressive-bootstrap fallback already wraps
	// the page body in one, and HTML5 forbids nesting, which desyncs the DOM
	// from the one Wt's bootstrap script assumes it built.
	CHECK(html.find("<form") == std::string::npos);
}

TEST_CASE("render_admin_screen answers on the history path")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx = fx.context();

	// The sub-nav already links History, so the route has to answer or the
	// link 404s — which is the failure `implemented` exists to prevent.
	auto screen = admin::render_admin_screen("/admin/history", ctx);
	REQUIRE(screen != nullptr);
	// Containment, not "History appears somewhere": the word is also this
	// screen's own entry in the sub-nav, which EVERY admin screen renders, so
	// a bare substring search passes even when the route hands back the pages
	// list. The <h1> is the thing that says which screen actually answered.
	CHECK(render(*screen).find(">History</h1>") != std::string::npos);

	// Exact match only, as everywhere else under /admin.
	CHECK(admin::render_admin_screen("/admin/history/1", ctx) == nullptr);
}

TEST_CASE("the screen shows the reason a revert refused, not a generic guess")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);

	page_entry a;
	a.slug  = "frc";
	a.title = "FRC";
	a.id    = fx.content.add_page(a);

	admin::page_snapshot before;
	before.page    = *fx.content.find_page_by_id(a.id);
	const auto rev = fx.revisions.record(admin::entity_kind::page, a.id, admin::to_json(before), 7, "Before rename");

	// The four-step sequence, every step of it something the CMS permits.
	auto renamed = *fx.content.find_page_by_id(a.id);
	renamed.slug = "frc-2024";
	fx.content.update_page(renamed);

	page_entry b;
	b.slug  = "frc";
	b.title = "FRC 2025";
	b.id    = fx.content.add_page(b);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	click(*view, "revert-" + std::to_string(rev));

	const auto message = text_of(*view, "history-summary");
	INFO("message: " << message);

	CHECK(message.find("Nothing was reverted") != std::string::npos);
	// The reason, and something to do about it. This is the refusal reachable
	// purely through ordinary use, so it is the one a coach must be able to act
	// on rather than read about in stderr.
	CHECK(message.find("web address") != std::string::npos);
	CHECK(message.find("Rename") != std::string::npos);

	// And NOT the two things the old single message claimed, both false here.
	CHECK(message.find("could not be read") == std::string::npos);
	CHECK(message.find("deleted") == std::string::npos);

	// Nothing written, and the history not touched.
	CHECK(fx.content.find_page_by_id(a.id)->slug == "frc-2024");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, a.id).size() == 1);
}

TEST_CASE("reverting a revision of a deleted page restores it, under its original id")
{
	// This used to be refused outright, and known-issues called deletion
	// permanent. It was refused for a real reason — add_page issues a NEW id,
	// which would leave every revision keyed on the old one pointing at
	// nothing — and content_db::restore_page is what removed that reason.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto target = make_edited_page(fx, 7);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	REQUIRE(render(*view).find("revert-" + std::to_string(target.revision_id)) != std::string::npos);

	REQUIRE(fx.content.delete_page(target.page_id));
	REQUIRE_FALSE(fx.content.find_page_by_id(target.page_id).has_value());

	click(*view, "revert-" + std::to_string(target.revision_id));

	// Back, under the SAME id — which is what keeps the rest of its history
	// pointing at it.
	const auto restored = fx.content.find_page_by_id(target.page_id);
	REQUIRE(restored.has_value());
	CHECK(restored->id == target.page_id);
	CHECK(restored->slug == "frc");
	CHECK(restored->title == "Original title");

	// The sections come back too: the snapshot is the page/sections pair by
	// design, and a page restored without its content is not the page.
	const auto sections = fx.content.load_sections(target.page_id);
	REQUIRE(sections.size() == 1);
	CHECK(sections.front().body == "Original body.");
}

TEST_CASE("restoring a deleted page is itself recorded in the history")
{
	// Every other write through this screen records what it did. A restore
	// that left no trace would be the one way to change the site invisibly.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto target = make_edited_page(fx, 7);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);

	const auto before = fx.revisions.history_for(admin::entity_kind::page, target.page_id).size();
	REQUIRE(fx.content.delete_page(target.page_id));
	click(*view, "revert-" + std::to_string(target.revision_id));

	CHECK(fx.revisions.history_for(admin::entity_kind::page, target.page_id).size() > before);
}

TEST_CASE("a restore is refused when the slug has been taken since the deletion")
{
	// The slug rules are the same ones page_editor::save() applies, and a
	// restore is the third way a slug gets written. Two live pages sharing a
	// slug is the failure find_page() resolves through resultValue(), which
	// 500s BOTH of them.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto target = make_edited_page(fx, 7);

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);

	REQUIRE(fx.content.delete_page(target.page_id));

	// Somebody makes a new page at the freed slug.
	page_entry replacement;
	replacement.slug          = "frc";
	replacement.title         = "A newer FRC page";
	const auto replacement_id = fx.content.add_page(replacement);
	REQUIRE(replacement_id > 0);

	click(*view, "revert-" + std::to_string(target.revision_id));

	// Refused, and nothing written: the old page is still gone and the new
	// one still holds the slug alone.
	CHECK_FALSE(fx.content.find_page_by_id(target.page_id).has_value());
	const auto live = fx.content.find_page("frc");
	REQUIRE(live.has_value());
	CHECK(live->id == replacement_id);

	// "web address", not "slug" — the refusal messages are written for a
	// coach, and describe() deliberately never uses the internal word.
	const auto message = text_of(*view, "history-summary");
	INFO("message: " << message);
	CHECK(message.find("web address") != std::string::npos);
}

TEST_CASE("a deleted robot is restored the same way a deleted page is")
{
	// The simple-entity path is a separate function from the page one
	// (revert_simple_entity), so "pages can be restored" says nothing about
	// the other three kinds.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);

	robot_entry r;
	r.slug = "tim-2016";
	r.name = "Tim";
	r.year = 2016;
	r.id   = fx.content.add_robot(r);
	REQUIRE(r.id > 0);

	const auto revision_id =
	  fx.revisions.record(admin::entity_kind::robot, r.id, admin::to_json(r), 7, "Before deletion");

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);

	REQUIRE(fx.content.delete_robot(r.id));
	click(*view, "revert-" + std::to_string(revision_id));

	const auto restored = fx.content.find_robot_by_id(r.id);
	REQUIRE(restored.has_value());
	CHECK(restored->slug == "tim-2016");
	CHECK(restored->name == "Tim");
}

TEST_CASE("a revision's time is in the reader's format and the team's zone")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	team_zone_in_scope         zone{"America/Chicago"};

	editor_fixture fx;
	fx.formats         = display::date_format{display::date_order::day_first, true};
	const auto page_id = fx.add_page("frc", true);
	fx.revisions.record(admin::entity_kind::page, page_id, "{}", 0, "Changed the title");
	const auto recorded = fx.revisions.history_for(admin::entity_kind::page, page_id);
	REQUIRE(recorded.size() == 1);

	auto       ctx  = fx.context();
	auto       view = admin::make_history_view(ctx);
	const auto html = render(*view);

	const auto expected =
	  ui::short_when(recorded.front().created_at, fx.formats, std::chrono::locate_zone("America/Chicago"));
	REQUIRE(!expected.empty());
	CHECK(html.find(">" + expected + "<") != std::string::npos);
	CHECK(!std::regex_search(html, std::regex{R"(>\d{4}-\d{2}-\d{2} \d{2}:\d{2}<)"}));
}

TEST_CASE("a revert moves the item on, so a working copy begun before is stale; a refused one does not",
          "[item_revision]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me     = fx.sign_in_as(auth::role::admin);
	const auto     target = make_edited_page(fx, me);

	admin::page_snapshot live{*fx.content.find_page_by_id(target.page_id), fx.content.load_sections(target.page_id)};
	admin::draft_payload base;
	base.snapshot_json = admin::to_json(live);
	live.page.title    = "Typed in the copy";
	admin::draft_payload typed;
	typed.snapshot_json = admin::to_json(live);
	REQUIRE(fx.drafts.store_working(me, admin::entity_kind::page, target.page_id, typed, base, 0).outcome ==
	        admin::store_outcome::stored);
	const auto copy = *fx.drafts.find_unsaved(me, admin::entity_kind::page, target.page_id);
	const auto was  = fx.drafts.item_revision(admin::entity_kind::page, target.page_id);

	const auto corrupt = fx.revisions.record(admin::entity_kind::page, target.page_id, "{not json", me, "corrupt");
	auto       ctx     = fx.context();
	auto       view    = admin::make_history_view(ctx);
	REQUIRE(view != nullptr);

	click(*view, "revert-" + std::to_string(corrupt));
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, target.page_id) == was);
	CHECK_FALSE(admin::stale_copy_refusal(fx.drafts, copy, "page").has_value());

	click(*view, "revert-" + std::to_string(target.revision_id));
	REQUIRE(fx.content.find_page_by_id(target.page_id)->title == "Original title");
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, target.page_id) == was + 1);
	CHECK(admin::stale_copy_refusal(fx.drafts, copy, "page") ==
	      std::optional<std::string>{"This page changed since you started editing. Discard your changes to start "
	                                 "again from the current version."});
}
