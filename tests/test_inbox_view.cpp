#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <unordered_set>
#include <vector>

#include "admin/inbox_view.hpp"
#include "admin_test_fixture.hpp"
#include "widgets/date_text.hpp"
#include "widgets/modal_dialog.hpp"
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
	click(*widget, "inbox-delete-confirm-action");
	CHECK_FALSE(fixture.contact_store.find(id).has_value());
}

TEST_CASE("Delete this message permanently asks in the screen's popup, and only its action deletes", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-delete-asks"};
	fixture.sign_in_as(auth::role::admin);
	const auto id = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	auto* const opener = find_by_id<Wt::WPushButton>(*widget, "inbox-delete");
	REQUIRE(opener != nullptr);
	CHECK(opener->text().toUTF8() == "Delete this message permanently…");
	CHECK(opener->hasStyleClass("button-destructive"));

	click(*widget, "inbox-delete");
	CHECK(fixture.contact_store.find(id).has_value());
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "inbox-confirm");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Delete the message from Someone, \"Subject for Someone\"?");
	CHECK(render(*dialog).find("It is deleted for everyone and cannot be undone.") != std::string::npos);
	auto* const safe = find_by_id<Wt::WPushButton>(*widget, "inbox-delete-confirm-safe");
	REQUIRE(safe != nullptr);
	CHECK(safe->text().toUTF8() == "Cancel");
	auto* const action = find_by_id<Wt::WPushButton>(*widget, "inbox-delete-confirm-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Delete permanently");
	CHECK(action->hasStyleClass("button-destructive"));

	click(*widget, "inbox-delete-confirm-safe");
	CHECK_FALSE(dialog->is_open());
	CHECK(fixture.contact_store.find(id).has_value());

	click(*widget, "inbox-delete");
	click(*widget, "inbox-delete-confirm-action");
	CHECK_FALSE(dialog->is_open());
	CHECK_FALSE(fixture.contact_store.find(id).has_value());
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-deleted") != nullptr);
}

TEST_CASE("without JavaScript Delete this message permanently asks in place, with the same ids", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	editor_fixture fixture{"inbox-delete-asks-plain"};
	fixture.sign_in_as(auth::role::admin);
	const auto id = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "inbox-delete");
	CHECK(fixture.contact_store.find(id).has_value());
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "inbox-confirm")->is_open());
	CHECK(text_of(*widget, "inbox-delete-confirm-question") == "Delete the message from Someone, \"Subject for Someone\"?");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "inbox-delete") == nullptr);

	click(*widget, "inbox-delete-confirm-safe");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "inbox-delete") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-delete-confirm-question") == nullptr);
	CHECK(fixture.contact_store.find(id).has_value());

	click(*widget, "inbox-delete");
	click(*widget, "inbox-delete-confirm-action");
	CHECK_FALSE(fixture.contact_store.find(id).has_value());
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-deleted") != nullptr);
}

TEST_CASE("without JavaScript a message deleted elsewhere is refused and its question goes", "[inbox]")
{
	// One state after the refusal, as the popup leaves it: the question is
	// gone, the Delete button is back, and the refusal is reported.
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	editor_fixture fixture{"inbox-delete-gone-plain"};
	fixture.sign_in_as(auth::role::admin);
	const auto id = add_submission(fixture.contact_store, "Someone", "text", false);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_detail(id, ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "inbox-delete");
	REQUIRE(fixture.contact_store.remove_submission(id));
	click(*widget, "inbox-delete-confirm-action");

	CHECK(text_of(*widget, "inbox-summary").find("someone else deleted it") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-delete-confirm-question") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "inbox-delete-confirm-action") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "inbox-delete") != nullptr);
}

TEST_CASE("the delete question of a message with no subject names only its sender", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-delete-no-subject"};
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
	click(*widget, "inbox-delete");
	CHECK(find_by_id<ui::modal_dialog>(*widget, "inbox-confirm")->title() == "Delete the message from No Subject?");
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
	// The page's own headings, before the closed delete question, whose
	// heading is empty until it is asked (a closed <dialog> is not shown).
	const auto popup = html.find("id=\"inbox-confirm\"");
	REQUIRE(popup != std::string::npos);
	CHECK(html.substr(0, popup).find("></h2>") == std::string::npos);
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
	click(*widget, "inbox-delete-confirm-action");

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
	click(*widget, "inbox-delete-confirm-action");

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
	click(*widget, "inbox-delete-confirm-action");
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

// ── New rows, and contact not set up ──────────────────────────────────────────

namespace
{
	// The <tr> that holds `name`, as rendered.
	std::string row_html(const std::string& html, const std::string& name)
	{
		const auto at = html.find(", from " + name);
		REQUIRE(at != std::string::npos);
		const auto start = html.rfind("<tr", at);
		const auto end   = html.find("</tr>", at);
		REQUIRE(start != std::string::npos);
		REQUIRE(end != std::string::npos);
		return html.substr(start, end - start);
	}

	// The <td> of `row` whose opening tag carries `cls`.
	std::string cell_html(const std::string& row, const std::string& cls)
	{
		const auto at = row.find(cls);
		REQUIRE(at != std::string::npos);
		const auto start = row.rfind("<td", at);
		const auto end   = row.find("</td>", at);
		REQUIRE(start != std::string::npos);
		REQUIRE(end != std::string::npos);
		return row.substr(start, end - start);
	}

	std::string opening_tag(const std::string& row)
	{
		return row.substr(0, row.find('>'));
	}
} // namespace

TEST_CASE("a row the viewer has not opened is tinted, its subject bold, and New is a tag in the Status cell", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-new-row"};
	const auto     viewer = fixture.sign_in_as(auth::role::admin);
	add_submission(fixture.contact_store, "Fresh Sender", "unopened", false);
	const auto opened = add_submission(fixture.contact_store, "Opened Sender", "read already", false);
	fixture.contact_store.mark_read(opened, viewer);

	auto       ctx    = fixture.context();
	auto       widget = admin::make_inbox_list(ctx, false);
	const auto html   = render(*widget);

	const auto fresh = row_html(html, "Fresh Sender");
	CHECK(opening_tag(fresh).find("inbox-row-new") != std::string::npos);
	const auto subject = cell_html(fresh, "inbox-subject");
	CHECK(subject.find("Subject for Fresh Sender") != std::string::npos);
	CHECK(subject.find(">New<") == std::string::npos);
	const auto status = cell_html(fresh, "inbox-status-cell");
	const auto tag    = status.find(">New<");
	REQUIRE(tag != std::string::npos);
	CHECK(status.find("inbox-new") != std::string::npos);
	// Before the Handled / Unhandled tag.
	CHECK(tag < status.find(">Unhandled<"));

	const auto read = row_html(html, "Opened Sender");
	CHECK(opening_tag(read).find("inbox-row-new") == std::string::npos);
	CHECK(read.find(">New<") == std::string::npos);
}

TEST_CASE("the subject is the link to the message, named by subject then sender, and there is no Actions column", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-subject-link"};
	fixture.sign_in_as(auth::role::admin);
	const auto id = add_submission(fixture.contact_store, "Benji", "body", false);
	contact_submission_entry blank;
	blank.name        = "Quiet Sender";
	blank.email       = "q@example.com";
	blank.subject     = "";
	blank.body        = "x";
	blank.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
	blank.source_ip   = "203.0.113.7";
	fixture.contact_store.record(blank);

	auto       ctx    = fixture.context();
	auto       widget = admin::make_inbox_list(ctx, false);
	const auto html   = render(*widget);

	CHECK(html.find(">Actions<") == std::string::npos);
	CHECK(html.find("Read the message from") == std::string::npos);

	const auto subject = cell_html(row_html(html, "Benji"), "inbox-subject");
	CHECK(subject.find("href=\"") != std::string::npos);
	CHECK(subject.find("admin/inbox/" + std::to_string(id)) != std::string::npos);
	const auto text = subject.find("Subject for Benji");
	REQUIRE(text != std::string::npos);
	const auto hidden = subject.find("visually-hidden");
	REQUIRE(hidden != std::string::npos);
	CHECK(text < hidden);
	CHECK(subject.find(", from Benji") != std::string::npos);

	const auto none = cell_html(row_html(html, "Quiet Sender"), "inbox-subject");
	CHECK(none.find("(no subject)") != std::string::npos);
	CHECK(none.find(", from Quiet Sender") != std::string::npos);
}

TEST_CASE("the viewer's read marks among the listed messages come from one read", "[inbox]")
{
	// contact_db::read_among: what the inbox list asks once, in place of one
	// is_read_by per row.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-read-among"};
	const auto     viewer = fixture.sign_in_as(auth::role::admin);
	auto&          store  = fixture.contact_store;
	const auto     read   = add_submission(store, "Read Sender", "one", false);
	const auto     unread = add_submission(store, "Unread Sender", "two", false);
	const auto     other  = add_submission(store, "Other Reader", "three", false);
	const auto     unlisted = add_submission(store, "Not Listed", "four", false);
	store.mark_read(read, viewer);
	store.mark_read(other, viewer + 1000);
	store.mark_read(unlisted, viewer);

	const std::vector<long long> listed{read, unread, other};
	const auto                   marks = store.read_among(viewer, listed);
	CHECK(marks == std::unordered_set<long long>{read});
	CHECK(store.read_among(viewer, {}).empty());
}

TEST_CASE("the inbox list reads the viewer's read marks once, however many rows it lists", "[inbox]")
{
	// The wiring of read_among: a list of three unhandled messages reads the
	// marks once. One is_read_by per row, the path read_among replaced,
	// reads them three times.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-one-read"};
	const auto     viewer = fixture.sign_in_as(auth::role::admin);
	auto&          store  = fixture.contact_store;
	const auto     read   = add_submission(store, "First Sender", "one", false);
	add_submission(store, "Second Sender", "two", false);
	add_submission(store, "Third Sender", "three", false);
	store.mark_read(read, viewer);

	const auto before = store.read_mark_reads();
	auto       ctx    = fixture.context();
	auto       widget = admin::make_inbox_list(ctx, false);
	const auto html   = render(*widget);

	CHECK(store.read_mark_reads() - before == 1);
	// And what it read is what the rows show.
	CHECK(opening_tag(row_html(html, "First Sender")).find("inbox-row-new") == std::string::npos);
	CHECK(opening_tag(row_html(html, "Second Sender")).find("inbox-row-new") != std::string::npos);
	CHECK(opening_tag(row_html(html, "Third Sender")).find("inbox-row-new") != std::string::npos);
}

TEST_CASE("a handled row is muted and never New, read or not", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-new-handled"};
	const auto     viewer = fixture.sign_in_as(auth::role::admin);
	const auto     id     = add_submission(fixture.contact_store, "Handled Sender", "dealt with", true);

	// Never opened by this viewer: still not New, since it has been dealt with.
	{
		auto       ctx    = fixture.context();
		auto       widget = admin::make_inbox_list(ctx, true);
		const auto row    = row_html(render(*widget), "Handled Sender");
		CHECK(opening_tag(row).find("inbox-row-handled") != std::string::npos);
		CHECK(opening_tag(row).find("inbox-row-new") == std::string::npos);
		const auto status = cell_html(row, "inbox-status-cell");
		CHECK(status.find(">New<") == std::string::npos);
		CHECK(status.find(">Handled<") != std::string::npos);
	}

	fixture.contact_store.mark_read(id, viewer);
	auto       ctx    = fixture.context();
	auto       widget = admin::make_inbox_list(ctx, true);
	const auto row    = row_html(render(*widget), "Handled Sender");
	CHECK(opening_tag(row).find("inbox-row-handled") != std::string::npos);
	CHECK(opening_tag(row).find("inbox-row-new") == std::string::npos);
	CHECK(row.find(">New<") == std::string::npos);
}

TEST_CASE("with contact not in use the inbox explains itself and links to Pages, with no toggle", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-not-set-up"};
	fixture.sign_in_as(auth::role::admin);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_list(ctx, false);

	auto* const explanation = find_by_id<Wt::WContainerWidget>(*widget, "inbox-not-set-up");
	REQUIRE(explanation != nullptr);
	// The words of every child, joined: the paragraph as a reader hears it.
	std::string joined;
	for(auto* const child: explanation->children())
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(child))
		{
			joined += text->text().toUTF8();
		}
		else if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(child))
		{
			joined += anchor->text().toUTF8();
		}
	}
	CHECK(joined == "Contact isn't set up yet. Visitors can't send messages because no page on the site has a contact "
	                "form. Add a contact form section to a page and publish it, and messages will appear here.");
	auto* const link = find_by_id<Wt::WAnchor>(*widget, "inbox-set-up-link");
	REQUIRE(link != nullptr);
	CHECK(link->text().toUTF8() == "Add a contact form section to a page");
	CHECK(link->link().url().ends_with("admin/pages"));

	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-view-toggle") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-empty") == nullptr);
}

TEST_CASE("with a live contact form and no messages the inbox is the ordinary empty list", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-set-up-empty"};
	fixture.sign_in_as(auth::role::admin);
	const auto page = fixture.add_page("contact", true);
	fixture.add_section(page, 1, "contact_form");

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_list(ctx, false);
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-not-set-up") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "inbox-view-toggle") != nullptr);
	CHECK(text_of(*widget, "inbox-empty") == "There are no unhandled messages.");
}
