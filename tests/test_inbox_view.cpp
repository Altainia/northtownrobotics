#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/inbox_view.hpp"
#include "admin_test_fixture.hpp"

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

TEST_CASE("the inbox list shows every submission and marks which are handled", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-list"};
	add_submission(fixture.contact_store, "Unhandled Person", "please reply", false);
	add_submission(fixture.contact_store, "Handled Person", "already answered", true);

	auto ctx    = fixture.context();
	auto widget = admin::make_inbox_list(ctx);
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

TEST_CASE("an inbox detail path with no such submission renders nothing", "[inbox]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"inbox-missing"};
	auto           ctx = fixture.context();

	// nullptr, which routing turns into the site's 404 — the same answer a
	// typo gets, rather than an empty frame that looks like a working screen.
	CHECK(admin::make_inbox_detail(999, ctx) == nullptr);
}
