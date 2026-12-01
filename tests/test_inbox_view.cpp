#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/inbox_view.hpp"
#include "admin_test_fixture.hpp"
#include "widgets/date_text.hpp"
#include "zone_scope.hpp"

// EVERY fixture here signs in as a real administrator, and that is not
// decoration. The contact-submission delete re-reads the actor's row immediately
// before it acts, so a session assembled by hand — capabilities set on a
// user_id with no account behind it — is one the delete control correctly
// refuses. Production reaches these screens only behind administer_site
// anyway; the fixtures now say so.

namespace
{
	long long add_submission(contact_db& store, const std::string& name, const std::string& body, bool handled)
	{
		contact_submission_entry entry;
		entry.name        = name;
		entry.email       = "sender@example.com";
		entry.subject     = "Subject for " + name;
		entry.body        = body;
		entry.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
		entry.source_ip   = "203.0.113.7";
		const auto id     = store.record(entry);
		if(handled)
		{
			store.set_handled(id, true);
		}
		return id;
	}
} // namespace

TEST_CASE("the inbox renders a submission's text as plain text", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-escaping"};
	fixture.sign_in_as(auth::role::admin);
	// The whole point of this screen's rendering rules. A submission is the
	// only genuinely attacker-controlled text on the site, and WText defaults
	// to XHTML — so a helper that sets the text before the format would run
	// this through Wt's XSS filter and silently drop it from the STORED
	// string, not merely from the render.
	const auto id = add_submission(fixture.contact_store,
	                               "<script>alert('name')</script>",
	                               "<script>alert('body')</script> and <b>bold</b>",
	                               false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// Scoped to the message's own fragment, not the whole page. The "From"
	// field carries its own <script> payload and is rendered correctly
	// (add_fact -> set_plain_text) regardless of what happens to the body —
	// so an unscoped html.find("&lt;script&gt;") is satisfied by that field
	// alone and stays green even when the body's escaping breaks. Confirmed
	// empirically: the setText()-then-setTextFormat(Plain) mutation this
	// test exists to catch does not merely fail to escape the body's
	// <script> tag, it makes Wt's XHTML parser discard the tag AND its
	// contents outright, so an unscoped check for the escaped form still
	// finds one from the name field and never sees the body ever went
	// through the wrong path.
	const auto message_start = html.find("id=\"inbox-body\"");
	REQUIRE(message_start != std::string::npos);
	const auto message_html = html.substr(message_start);

	// Escaped, so the browser renders it as characters rather than markup.
	CHECK(message_html.find("&lt;script&gt;") != std::string::npos);
	// And no live tag anywhere in the message.
	CHECK(message_html.find("<script>") == std::string::npos);
	CHECK(message_html.find("<b>bold</b>") == std::string::npos);
}

TEST_CASE("the inbox's full list shows every submission and marks which are handled", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-list"};
	fixture.sign_in_as(auth::role::admin);
	add_submission(fixture.contact_store, "Unhandled Person", "please reply", false);
	add_submission(fixture.contact_store, "Handled Person", "already answered", true);

	auto ctx    = fixture.context();
	// The full list, /admin/inbox/all: the default view leaves handled
	// messages out (see test_admin_shell.cpp's inbox cases).
	auto widget = admin::make_inbox_list(ctx, true);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("Unhandled Person") != std::string::npos);
	CHECK(html.find("Handled Person") != std::string::npos);
	// The list never shows a body. A message body is the longest and most
	// person-identifying field, and an inbox that prints all of them is a
	// screen someone reads over a coach's shoulder.
	CHECK(html.find("please reply") == std::string::npos);
}

TEST_CASE("marking handled and deleting drive the store, not just the markup", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-actions"};
	fixture.sign_in_as(auth::role::admin);
	const auto     id = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "inbox-mark-handled");
	CHECK(fixture.contact_store.find(id).value().handled);
	CHECK(fixture.contact_store.unhandled_count() == 0);

	click(*widget, "inbox-delete");
	CHECK_FALSE(fixture.contact_store.find(id).has_value());
}

TEST_CASE("a message sent with no subject is headed \"(no subject)\", never an empty heading", "[inbox]")
{
	// The subject is optional on the contact form; the message page drew an
	// empty <h2>, which axe reports (found by the new scan for review #37).
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-no-subject"};
	fixture.sign_in_as(auth::role::admin);
	contact_submission_entry entry;
	entry.name        = "No Subject";
	entry.email       = "sender@example.com";
	entry.body        = "Hello.";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
	const auto id     = fixture.contact_store.record(entry);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("(no subject)</h2>") != std::string::npos);
	CHECK(html.find("></h2>") == std::string::npos);
}

TEST_CASE("an inbox detail path with no such submission renders nothing", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-missing"};
	fixture.sign_in_as(auth::role::admin);
	auto           ctx = fixture.context();

	// nullptr, which routing turns into the site's 404 — the same answer a
	// typo gets, rather than an empty frame that looks like a working screen.
	CHECK(admin::make_inbox_detail(999, ctx) == nullptr);
}

// ── Mid-session revocation ────────────────────────────────────────────────────

TEST_CASE("a demotion between the render and the press deletes no submission", "[inbox]")
{
	// contact_db::remove_submission is a hard delete with no revision, no
	// soft-delete flag and no backup — this screen's own copy says "It cannot
	// be recovered." That makes it strictly less recoverable than the page
	// delete, which records a revertible revision first, so it needs the same
	// re-read of the actor's row that the page delete got.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"inbox-revocation"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	const auto     id        = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	// Only the ROW changes: this tab's session struct still says admin.
	fixture.demote(editor_id, auth::role::student);

	click(*widget, "inbox-delete");

	CHECK(fixture.contact_store.find(id).has_value());
	CHECK(text_of(*widget, "inbox-summary").find("access changed") != std::string::npos);
	CHECK_FALSE(fixture.signed_out);
}

TEST_CASE("a demotion takes the inbox delete control off the next render", "[inbox]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"inbox-revocation-render"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	const auto     id        = add_submission(fixture.contact_store, "Someone", "text", false);

	{
		auto ctx    = fixture.context();
		auto widget = admin::make_inbox_detail(id, ctx);
		REQUIRE(find_by_id<Wt::WPushButton>(*widget, "inbox-delete") != nullptr);
	}

	fixture.demote(editor_id, auth::role::student);
	// What handle_path does at the top of every internal path change.
	REQUIRE(fixture.users.refresh_session(fixture.session) == auth::refresh_result::refreshed);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "inbox-delete") == nullptr);
	// Mark-as-handled is NOT gated: it is reversible from this same screen,
	// and gating it would be a different decision from the one taken here.
	CHECK(find_by_id<Wt::WPushButton>(*widget, "inbox-mark-handled") != nullptr);
}

TEST_CASE("an account removed between the render and the press is signed out of the inbox", "[inbox]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"inbox-removed"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	const auto     id        = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	fixture.remove_account(editor_id);

	click(*widget, "inbox-delete");

	CHECK(fixture.contact_store.find(id).has_value());
	CHECK(fixture.signed_out);
	CHECK_FALSE(fixture.session.logged_in);
}

TEST_CASE("marking handled, unhandled and deleting each ask the bell to refresh, after the write", "[inbox]")
{
	// The bell counts unhandled messages; a press on this screen changes
	// that for every reader, the presser included, and handle_path's own
	// refresh ran before the press.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-actions-refresh"};
	fixture.sign_in_as(auth::role::admin);
	const auto id = add_submission(fixture.contact_store, "Someone", "text", false);

	bool handled_when_asked         = false;
	fixture.on_notification_refresh = [&] {
		const auto row     = fixture.contact_store.find(id);
		handled_when_asked = row.has_value() && row->handled;
	};

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);
	const auto after_open = fixture.notification_refreshes;

	click(*widget, "inbox-mark-handled");
	CHECK(fixture.notification_refreshes == after_open + 1);
	CHECK(handled_when_asked);

	click(*widget, "inbox-mark-handled"); // now "Mark as unhandled"
	CHECK(fixture.notification_refreshes == after_open + 2);
	CHECK_FALSE(handled_when_asked);

	fixture.on_notification_refresh = {};
	click(*widget, "inbox-delete");
	REQUIRE_FALSE(fixture.contact_store.find(id).has_value());
	CHECK(fixture.notification_refreshes == after_open + 3);
}

TEST_CASE("a submission's time is in the reader's format and the team's zone", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	team_zone_in_scope         zone{"America/Chicago"};

	editor_fixture fixture{"inbox-time"};
	fixture.sign_in_as(auth::role::admin);
	fixture.formats = display::date_format{display::date_order::day_first, true};

	// 01:30 UTC on the 20th is 19:30 on the 19th in Chicago.
	contact_submission_entry entry;
	entry.name        = "Late sender";
	entry.email       = "sender@example.com";
	entry.subject     = "Evening";
	entry.body        = "Body";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 11, 20}, Wt::WTime{1, 30}};
	entry.source_ip   = "203.0.113.7";
	const auto id     = fixture.contact_store.record(entry);

	auto       ctx  = fixture.context();
	auto       list = admin::make_inbox_list(ctx);
	const auto list_html = render(*list);
	CHECK(list_html.find("19 Nov") != std::string::npos);
	CHECK(list_html.find("19:30") != std::string::npos);
	CHECK(list_html.find("2026-11-20") == std::string::npos);

	auto       detail = admin::make_inbox_detail(id, ctx);
	REQUIRE(detail != nullptr);
	const auto detail_html = render(*detail);
	CHECK(detail_html.find(">19 November 2026, 19:30<") != std::string::npos);
}
