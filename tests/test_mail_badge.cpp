#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "contact/contact_db.hpp"
#include "contact/contact_in_use.hpp"
#include "contact/mail_badge.hpp"
#include "widgets/member_area_freshness.hpp"
#include "content/content_db.hpp"
#include "display/date_format.hpp"
#include "zone_scope.hpp"
#include "actor_check_fixture.hpp"

// contact::mail_badge: the mail icon beside the bell. Its count is the
// viewer's own new contact messages, its panel their newest few, each opening
// that message in the inbox, then "View inbox".

namespace
{
	const display::date_format default_formats{};
	constexpr long long        viewer = 7;

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget->id() == id)
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_id(container->widget(i), id))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	void collect_anchors(Wt::WWidget* widget, std::vector<Wt::WAnchor*>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget))
		{
			out.push_back(anchor);
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_anchors(container->widget(i), out);
			}
		}
	}

	std::string span_text(const Wt::WPushButton& toggle, const std::string& css_class)
	{
		const auto        markup = toggle.text().toUTF8();
		const std::string open   = "<span class=\"" + css_class + "\"";
		const auto        start  = markup.find(open);
		if(start == std::string::npos)
		{
			return "(no " + css_class + " span)";
		}
		const auto body = markup.find('>', start) + 1;
		return markup.substr(body, markup.find("</span>", body) - body);
	}

	std::string hidden_name(const Wt::WPushButton& toggle)
	{
		return span_text(toggle, "visually-hidden");
	}

	Wt::WPushButton* toggle_of(contact::mail_badge& badge)
	{
		return dynamic_cast<Wt::WPushButton*>(find_by_id(&badge, "mail-toggle"));
	}

	// One message, arriving `minute` minutes after 09:00 UTC on 20 November.
	long long add_message(contact_db& store, int minute, const std::string& subject,
	                      const std::string& sender = "A. Parent")
	{
		contact_submission_entry entry;
		entry.name        = sender;
		entry.email       = "parent@example.invalid";
		entry.subject     = subject;
		entry.body        = "The body is never in the panel.";
		entry.received_at = Wt::WDateTime{Wt::WDate{2026, 11, 20}, Wt::WTime{9, 0}}.addSecs(minute * 60);
		entry.source_ip   = "203.0.113.10";
		return store.record(entry);
	}

	std::vector<Wt::WWidget*> children_of(Wt::WWidget* widget)
	{
		std::vector<Wt::WWidget*> out;
		auto* const               container = dynamic_cast<Wt::WContainerWidget*>(widget);
		for(int i = 0; container != nullptr && i < container->count(); ++i)
		{
			out.push_back(container->widget(i));
		}
		return out;
	}

	contact::mail_badge::shown_source always()
	{
		return [] { return true; };
	}
} // namespace

TEST_CASE("the mail icon's name says how many are new", "[mail_badge]")
{
	CHECK(contact::mail_badge_name(0) == "Contact messages");
	CHECK(contact::mail_badge_name(1) == "Contact messages: 1 new");
	CHECK(contact::mail_badge_name(2) == "Contact messages: 2 new");
}

TEST_CASE("named 'Contact messages' at 0", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};

	// A handled message is never new.
	REQUIRE(store.set_handled(add_message(store, 1, "Old news"), true));

	contact::mail_badge badge{store, viewer, default_formats, live_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	CHECK(hidden_name(*toggle) == "Contact messages");
	CHECK(span_text(*toggle, "icon-tooltip") == "Contact messages");
	CHECK(toggle->text().toUTF8().find("notification-count") == std::string::npos);
	CHECK_FALSE(badge.isHidden());
}

TEST_CASE("the mail icon is loaded like any widget once it is on the page", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};

	// Its own reading of the counts must never be Wt's virtual load(): one that
	// hid it left the icon never marked loaded, and Wt logged "improper load()
	// implementation" on every page a coach opened.
	auto* const badge =
	  app.root()->addNew<contact::mail_badge>(store, viewer, default_formats, live_actor(), always());
	app.root()->load();
	CHECK(badge->loaded());
}

TEST_CASE("'Contact messages: 2 new' at 2", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};

	add_message(store, 1, "First");
	add_message(store, 2, "Second");
	// Read by this viewer: no longer new to them, still new to anyone else.
	const auto read = add_message(store, 3, "Already read");
	store.mark_read(read, viewer);

	contact::mail_badge badge{store, viewer, default_formats, live_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	CHECK(hidden_name(*toggle) == "Contact messages: 2 new");
	CHECK(span_text(*toggle, "icon-tooltip") == "Contact messages: 2 new");
	CHECK(toggle->text().toUTF8().find(R"(<span class="notification-count" aria-hidden="true">2</span>)") !=
	      std::string::npos);
}

TEST_CASE("the panel lists the newest new messages, each linking to its message in the inbox, then 'View inbox'",
          "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};

	// Seven new messages, the newest last; the panel shows five. The three
	// newest have awkward subjects.
	std::vector<long long> ids;
	for(int i = 1; i <= 4; ++i)
	{
		ids.push_back(add_message(store, i, "Contact subject " + std::to_string(i), "Sender " + std::to_string(i)));
	}
	ids.push_back(add_message(store, 5, std::string(300, 'w')));
	ids.push_back(add_message(store, 6, ""));
	ids.push_back(add_message(store, 7, "<b>Sponsorship</b> question", "<i>Pat</i>"));

	contact::mail_badge badge{store, viewer, default_formats, live_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	// The count is every new message, not the rows the panel shows.
	CHECK(hidden_name(*toggle) == "Contact messages: 7 new");

	CHECK(find_by_id(&badge, "mail-panel")->isHidden());
	toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(find_by_id(&badge, "mail-panel")->isHidden());
	CHECK(toggle->attributeValue("aria-expanded") == "true");

	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(find_by_id(&badge, "mail-panel"), anchors);

	// Five rows, newest first, each to its own message; then View inbox.
	REQUIRE(anchors.size() == 6);
	const auto url = [](const std::string& path) { return Wt::WApplication::instance()->bookmarkUrl(path); };
	CHECK(anchors[0]->link().url() == url("/admin/inbox/" + std::to_string(ids[6])));
	CHECK(anchors[1]->link().url() == url("/admin/inbox/" + std::to_string(ids[5])));
	CHECK(anchors[2]->link().url() == url("/admin/inbox/" + std::to_string(ids[4])));
	CHECK(anchors[4]->link().url() == url("/admin/inbox/" + std::to_string(ids[2])));
	CHECK(anchors[5]->link().url() == url("/admin/inbox"));
	CHECK(anchors[5]->id() == "mail-view-inbox");
	CHECK(anchors[5]->text().toUTF8() == "View inbox");

	// The subject as plain text, "(no subject)" for an empty one, a long one
	// kept whole (the ellipsis is CSS's).
	CHECK(anchors[0]->text().toUTF8() == "<b>Sponsorship</b> question");
	CHECK(anchors[0]->textFormat() == Wt::TextFormat::Plain);
	CHECK(anchors[1]->text().toUTF8() == "(no subject)");
	CHECK(anchors[2]->text().toUTF8() == std::string(300, 'w'));

	const auto html = render(badge);
	// The group's label, then the rows: sender and arrival time beside each.
	const auto heading = html.find("Contact messages");
	REQUIRE(heading != std::string::npos);
	CHECK(heading < html.find("Sponsorship"));
	CHECK(html.find("&lt;b&gt;Sponsorship") != std::string::npos);
	CHECK(html.find("&lt;i&gt;Pat&lt;/i&gt;") != std::string::npos);
	CHECK(html.find("Sender 4") != std::string::npos);
	CHECK(html.find("Contact subject 2") == std::string::npos); // beyond the cap
	CHECK(html.find("Sender 1") == std::string::npos);
	// The newest arrived at 09:07 UTC; no team zone is set, so UTC.
	CHECK(html.find("Nov 20") != std::string::npos);
	CHECK(html.find("9:07 am") != std::string::npos);
	CHECK(html.find("datetime=\"2026-11-20T09:07:00Z\"") != std::string::npos);
	// Never a message body, and no title attribute.
	CHECK(html.find("The body is never") == std::string::npos);
	CHECK(html.find(" title=") == std::string::npos);
	CHECK(html.find("No new messages.") == std::string::npos);
}

TEST_CASE("with none new: 'No new messages.' then 'View inbox'", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};

	const auto read = add_message(store, 1, "Read already");
	store.mark_read(read, viewer);

	contact::mail_badge badge{store, viewer, default_formats, live_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});

	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(find_by_id(&badge, "mail-panel"), anchors);
	REQUIRE(anchors.size() == 1);
	CHECK(anchors[0]->id() == "mail-view-inbox");

	const auto html = render(badge);
	REQUIRE(html.find("No new messages.") != std::string::npos);
	CHECK(html.find("No new messages.") < html.find("View inbox"));
	CHECK(html.find("Read already") == std::string::npos);
}

TEST_CASE("a message's time follows the reader's setting and the team's zone", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	team_zone_in_scope         zone{"America/Chicago"};
	contact_db                 store{":memory:"};

	// 01:30 UTC on the 20th is 7:30 pm on the 19th in Chicago.
	contact_submission_entry entry;
	entry.name        = "Evening sender";
	entry.subject     = "Evening";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 11, 20}, Wt::WTime{1, 30}};
	store.record(entry);

	display::date_format live{display::date_order::day_first, true};
	contact::mail_badge  badge{store, viewer, live, live_actor(), always()};
	auto* const          toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});
	const auto before = render(badge);
	CHECK(before.find("19 Nov") != std::string::npos);
	CHECK(before.find("19:30") != std::string::npos);
	CHECK(before.find("datetime=\"2026-11-20T01:30:00Z\"") != std::string::npos);

	live = display::date_format{display::date_order::month_first, false};
	badge.refresh();
	toggle->clicked().emit(Wt::WMouseEvent{});
	const auto after = render(badge);
	CHECK(after.find("Nov 19") != std::string::npos);
	CHECK(after.find("7:30 pm") != std::string::npos);
}

TEST_CASE("a refresh after contact_in_use turns false removes the icon and closes its panel", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	content_db                 content{":memory:"};
	contact_db                 store{":memory:"};

	page_entry page;
	page.slug      = "contact";
	page.title     = "Contact us";
	page.nav_label = "Contact";
	page.nav_order = 1;
	page.published = true;
	page.id        = content.add_page(page);
	section_entry form;
	form.page_id = page.id;
	form.ordinal = 1;
	form.type    = "contact_form";
	content.add_section(form);

	contact::mail_badge badge{store, viewer, default_formats, live_actor(),
	                          [&] { return contact::contact_in_use(content, store); }};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	CHECK_FALSE(badge.isHidden());
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.is_open());
	REQUIRE(badge.outside_listener_armed());

	// The contact page is unpublished in another tab; no message exists.
	page.published = false;
	REQUIRE(content.update_page(page));
	badge.refresh();

	CHECK(badge.isHidden());
	CHECK_FALSE(badge.is_open());
	CHECK_FALSE(badge.outside_listener_armed());
	CHECK(toggle->attributeValue("aria-expanded") == "false");
	// Nothing left to read in the DOM: no rows, no link.
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(find_by_id(&badge, "mail-panel"), anchors);
	CHECK(anchors.empty());

	SECTION("and comes back at the next refresh once a message arrives")
	{
		add_message(store, 1, "Hello");
		badge.refresh();
		CHECK_FALSE(badge.isHidden());
		CHECK(hidden_name(*toggle) == "Contact messages: 1 new");
	}
}

TEST_CASE("a press on the mail icon after the sign-in ended opens nothing", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	add_message(store, 1, "Hello");

	contact::mail_badge badge{store, viewer, default_formats, signed_out_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});

	CHECK(toggle->attributeValue("aria-expanded") == "false");
	CHECK(find_by_id(&badge, "mail-panel")->isHidden());
	CHECK_FALSE(badge.outside_listener_armed());
}

TEST_CASE("the icon hiding under the focus calls focus_away; nothing else does", "[mail_badge]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	add_message(store, 1, "Hello");

	bool                shown = true;
	int                 moved = 0;
	contact::mail_badge badge{
	  store, viewer, default_formats, live_actor(), [&shown] { return shown; }, [&moved] { ++moved; }};
	auto* const toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);

	SECTION("hiding while the toggle has the focus moves it once")
	{
		toggle->setFocus(true);
		REQUIRE(toggle->hasFocus());
		shown = false;
		badge.refresh();
		CHECK(badge.isHidden());
		CHECK(moved == 1);
		// Already hidden: a later refresh moves nothing.
		badge.refresh();
		CHECK(moved == 1);
	}
	SECTION("hiding while a row or View inbox in the open panel has the focus moves it once")
	{
		toggle->clicked().emit(Wt::WMouseEvent{});
		REQUIRE(badge.is_open());
		const char* const id     = GENERATE("mail-view-inbox", "row");
		Wt::WWidget*      target = nullptr;
		if(std::string{id} == "row")
		{
			std::vector<Wt::WAnchor*> anchors;
			collect_anchors(find_by_id(&badge, "mail-panel"), anchors);
			REQUIRE_FALSE(anchors.empty());
			target = anchors.front(); // the first row's subject link
		}
		else
		{
			target = find_by_id(&badge, id);
		}
		REQUIRE(target != nullptr);
		target->setFocus(true);
		REQUIRE_FALSE(toggle->hasFocus());
		shown = false;
		badge.refresh();
		CHECK(badge.isHidden());
		CHECK(moved == 1);
	}
	SECTION("hiding while the focus is elsewhere moves nothing")
	{
		Wt::WPushButton elsewhere{"Elsewhere"};
		elsewhere.setFocus(true);
		REQUIRE_FALSE(toggle->hasFocus());
		shown = false;
		badge.refresh();
		CHECK(badge.isHidden());
		CHECK(moved == 0);
	}
	SECTION("a refresh that keeps the icon moves nothing, focused or not")
	{
		toggle->setFocus(true);
		badge.refresh();
		CHECK_FALSE(badge.isHidden());
		CHECK(moved == 0);
	}
}

TEST_CASE("a rebuild's badges are not refreshed again in the same event", "[mail_badge][member_area]")
{
	// northtown_app::populate_member_area builds the badges (each loads in its
	// constructor) and handle_path then refreshes them; ui::member_area_freshness
	// is what spares that second load. Counted through `shown`, which every
	// load asks once.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};

	int                       loads = 0;
	ui::member_area_freshness freshness;

	// populate_member_area: the badge built, then marked.
	contact::mail_badge badge{store, viewer, default_formats, live_actor(), [&loads] {
		                          ++loads;
		                          return true;
	                          }};
	freshness.built();
	REQUIRE(loads == 1);

	// handle_path, in the same event: no second load.
	freshness.refresh_unless_fresh([&] { badge.refresh(); });
	CHECK(loads == 1);
	// A second ask in the same event (none happens today) loads.
	freshness.refresh_unless_fresh([&] { badge.refresh(); });
	CHECK(loads == 2);

	SECTION("a rebuild with no navigation does not spare the next event's refresh")
	{
		freshness.built(); // a sign-in on /members: rebuilt, no handle_path
		freshness.event_started();
		freshness.refresh_unless_fresh([&] { badge.refresh(); });
		CHECK(loads == 3);
	}
}

TEST_CASE("new_summary_for moves with every new message in or out", "[mail_badge][live]")
{
	contact_db store{":memory:"};
	CHECK(store.new_summary_for(viewer) == contact_new_summary{});

	const auto first  = add_message(store, 1, "First");
	const auto second = add_message(store, 2, "Second");
	const auto two    = store.new_summary_for(viewer);
	CHECK(two.count == 2);
	CHECK(two.newest_id == second);
	CHECK(two.id_sum == first + second);
	CHECK(store.new_summary_for(viewer) == two);

	// One read and another arriving keep the count, never the summary.
	store.mark_read(first, viewer);
	add_message(store, 3, "Third");
	const auto three = store.new_summary_for(viewer);
	CHECK(three.count == 2);
	CHECK(three != two);
	// Handled is no longer new.
	REQUIRE(store.set_handled(second, true));
	CHECK(store.new_summary_for(viewer).count == 1);
}

TEST_CASE("a tick with the mail panel open renames the icon and keeps its rows until the next open",
          "[mail_badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	add_message(store, 1, "First");

	contact::mail_badge badge{store, viewer, default_formats, live_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.is_open());

	add_message(store, 2, "Sponsorship question");
	badge.live_refresh();

	CHECK(hidden_name(*toggle) == "Contact messages: 2 new");
	CHECK(badge.is_open());
	CHECK(badge.outside_listener_armed());
	CHECK(render(badge).find("Sponsorship question") == std::string::npos);

	toggle->clicked().emit(Wt::WMouseEvent{});
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.is_open());
	CHECK(render(badge).find("Sponsorship question") != std::string::npos);
}

TEST_CASE("a Dates and times change saved elsewhere reaches the mail panel's rows at a tick", "[mail_badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	// 09:01 UTC on 20 November (no team zone: UTC).
	add_message(store, 1, "First");

	display::date_format live{display::date_order::day_first, true};
	contact::mail_badge  badge{store, viewer, live, live_actor(), always()};
	auto* const          toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	SECTION("closed at the tick") {}
	SECTION("open at the tick, drawn at the next open")
	{
		toggle->clicked().emit(Wt::WMouseEvent{});
		REQUIRE(badge.is_open());
		CHECK(render(badge).find("20 Nov") != std::string::npos);
	}

	// The session's format, as a tick leaves it after another tab's save.
	live = display::date_format{display::date_order::month_first, false};
	badge.live_refresh();
	if(badge.is_open())
	{
		toggle->clicked().emit(Wt::WMouseEvent{});
	}
	toggle->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(badge.is_open());
	const auto after = render(badge);
	CHECK(after.find("Nov 20, 9:01 am") != std::string::npos);
	CHECK(after.find("20 Nov") == std::string::npos);
}

TEST_CASE("a tick with nothing new changes nothing in the mail icon", "[mail_badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	add_message(store, 1, "First");

	contact::mail_badge badge{store, viewer, default_formats, live_actor(), always()};
	auto* const         toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);
	SECTION("closed") {}
	SECTION("open")
	{
		toggle->clicked().emit(Wt::WMouseEvent{});
		REQUIRE(badge.is_open());
	}
	const auto rows     = children_of(find_by_id(&badge, "mail-panel"));
	const auto name     = toggle->text().toUTF8();
	const auto was_open = badge.is_open();
	badge.live_refresh();
	CHECK(children_of(find_by_id(&badge, "mail-panel")) == rows);
	CHECK(toggle->text().toUTF8() == name);
	CHECK(badge.is_open() == was_open);
	CHECK_FALSE(badge.isHidden());
}

TEST_CASE("a tick after contact_in_use turns false hides the icon; the focus inside it goes away",
          "[mail_badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	add_message(store, 1, "Hello");

	bool                shown = true;
	int                 moved = 0;
	contact::mail_badge badge{
	  store, viewer, default_formats, live_actor(), [&shown] { return shown; }, [&moved] { ++moved; }};
	auto* const toggle = toggle_of(badge);
	REQUIRE(toggle != nullptr);

	SECTION("closed, the focus elsewhere: hidden and blanked, nothing moved")
	{
		Wt::WPushButton elsewhere{"Elsewhere"};
		elsewhere.setFocus(true);
		shown = false;
		badge.live_refresh();
		CHECK(badge.isHidden());
		CHECK(moved == 0);
		std::vector<Wt::WAnchor*> anchors;
		collect_anchors(find_by_id(&badge, "mail-panel"), anchors);
		CHECK(anchors.empty());

		// Back once contact is in use again, at the next tick.
		shown = true;
		badge.live_refresh();
		CHECK_FALSE(badge.isHidden());
		CHECK(hidden_name(*toggle) == "Contact messages: 1 new");
	}
	SECTION("the toggle focused: hidden, and the focus sent on once")
	{
		toggle->setFocus(true);
		shown = false;
		badge.live_refresh();
		CHECK(badge.isHidden());
		CHECK(moved == 1);
		badge.live_refresh();
		CHECK(moved == 1);
	}
	SECTION("open with View inbox focused: closed, hidden, and the focus sent on once")
	{
		toggle->clicked().emit(Wt::WMouseEvent{});
		REQUIRE(badge.is_open());
		find_by_id(&badge, "mail-view-inbox")->setFocus(true);
		shown = false;
		badge.live_refresh();
		CHECK(badge.isHidden());
		CHECK_FALSE(badge.is_open());
		CHECK_FALSE(badge.outside_listener_armed());
		CHECK(moved == 1);
	}
}

TEST_CASE("a hidden mail icon reads no messages at a tick", "[mail_badge][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	contact_db                 store{":memory:"};
	add_message(store, 1, "Hello");

	int                 asked = 0;
	contact::mail_badge badge{store, viewer, default_formats, live_actor(), [&asked] {
		                          ++asked;
		                          return false;
	                          }};
	REQUIRE(badge.isHidden());
	const auto rows = children_of(find_by_id(&badge, "mail-panel"));
	asked           = 0;
	badge.live_refresh();
	CHECK(asked == 1);
	CHECK(badge.isHidden());
	CHECK(children_of(find_by_id(&badge, "mail-panel")) == rows);
}
