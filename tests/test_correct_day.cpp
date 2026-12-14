#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "admin_test_fixture.hpp"
#include "attendance_record_fixture.hpp"
#include "attendance/correct_day.hpp"
#include "attendance/visits.hpp"
#include "display/date_format.hpp"
#include "widgets/modal_dialog.hpp"
#include "toast_capture.hpp"

// Correcting one day (attendance/correct_day.cpp): the preview sentence, the
// record's popup ("Correct this day", "Add a missing day"), and the day page
// a browser without JavaScript corrects on. Every refusal keeps what was
// typed and is said inside the popup; nothing refused is written.
namespace
{
	attendance::day_record day_of(year_month_day day, std::vector<sys_seconds> at, sys_seconds now)
	{
		std::vector<attendance::entry_view> entries;
		long long                           id = 0;
		for(const auto when: at)
		{
			entries.push_back(attendance::entry_view{.id = ++id, .at = when, .terminal = true});
		}
		return attendance::derive_day(day, entries, now, chicago());
	}

	constexpr auto monday = 2026y / November / 16;
	const auto     noon   = local(2026y / November / 26, 12h);

	ui::modal_dialog* dialog_in(Wt::WWidget& root)
	{
		return find_by_id<ui::modal_dialog>(root, "correct-dialog");
	}

	// Presses a day's "Correct this day" and returns the popup, open.
	ui::modal_dialog& open_day(Wt::WWidget& root, const std::string& iso)
	{
		click(root, "correct-" + iso);
		auto* const dialog = dialog_in(root);
		REQUIRE(dialog != nullptr);
		REQUIRE(dialog->is_open());
		return *dialog;
	}

	// Types into a field and fires its change, as the browser does when the
	// field is left or a picker sets it.
	void change(Wt::WWidget& root, const std::string& id, const std::string& value)
	{
		auto* const edit = find_by_id<Wt::WLineEdit>(root, id);
		REQUIRE(edit != nullptr);
		edit->setText(Wt::WString::fromUTF8(value));
		edit->changed().emit();
	}

	bool shown(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(found != nullptr);
		for(auto* at = found; at != nullptr; at = at->parent())
		{
			if(at->isHidden())
			{
				return false;
			}
		}
		return true;
	}

	std::string field_value(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->valueText().toUTF8();
	}

	struct popup_fixture: record_fixture
	{
		// Sam, seeded, with the coach granted edit_attendance and signed in.
		popup_fixture()
		{
			seed();
			grant(coach);
			sign_in(coach, auth::role::coach);
		}

		std::unique_ptr<Wt::WWidget> open_page(const std::string& path)
		{
			auto ctx       = fixture.context();
			ctx.attendance = &store;
			return attendance::make_correct_day_page(ctx, attendance::parse_route(path), [this] { return now; });
		}

		std::string day_path(const std::string& iso) const
		{
			return "/attendance/student/" + std::to_string(sam) + "/day/" + iso;
		}
	};
} // namespace

// ── The preview ─────────────────────────────────────────────────────────

TEST_CASE("preview_sentence: adding a missing sign-out closes the visit", "[correct_day][preview]")
{
	const auto before = day_of(monday, {local(monday, 17h, 57min)}, noon);
	const auto after  = day_of(monday, {local(monday, 17h, 57min), local(monday, 20h, 25min)}, noon);
	CHECK(attendance::preview_sentence(before, after, {}, chicago()) ==
	      "After saving: 5:57 pm to 8:25 pm, 2 h 28 min.");
	// The reader's clock.
	CHECK(attendance::preview_sentence(before, after, display::date_format{.clock_24h = true}, chicago()) ==
	      "After saving: 17:57 to 20:25, 2 h 28 min.");
}

TEST_CASE("preview_sentence: adding a stray sign-in warns that it never signs out", "[correct_day][preview]")
{
	const auto before = day_of(monday, {local(monday, 17h, 57min), local(monday, 19h, 59min)}, noon);
	const auto after =
	  day_of(monday, {local(monday, 17h, 57min), local(monday, 19h, 59min), local(monday, 20h, 25min)}, noon);
	CHECK(attendance::preview_sentence(before, after, {}, chicago()) ==
	      "After saving: 5:57 pm to 7:59 pm, then signed in 8:25 pm, never signed out: 2 h 2 min and unknown hours. "
	      "This leaves the day with a sign-in that never signs out.");

	// A day already left open is not warned about again.
	const auto open_before = day_of(monday, {local(monday, 17h, 57min)}, noon);
	const auto open_after  = day_of(monday, {local(monday, 16h), local(monday, 17h, 57min)}, noon);
	CHECK(attendance::preview_sentence(open_before, open_after, {}, chicago()) ==
	      "After saving: 4:00 pm to 5:57 pm, 1 h 57 min.");

	// Today, still in the building: an open visit is warned about too.
	const auto today = 2026y / November / 26;
	CHECK(
	  attendance::preview_sentence(day_of(today, {}, noon), day_of(today, {local(today, 9h)}, noon), {},
	                               chicago()) ==
	  "After saving: signed in 9:00 am, still signed in. This leaves the day with a sign-in that never signs out.");
}

TEST_CASE("preview_sentence: setting aside a sign-out says what is left", "[correct_day][preview]")
{
	const auto before = day_of(monday, {local(monday, 17h, 57min), local(monday, 19h, 59min)}, noon);
	const auto after  = day_of(monday, {local(monday, 17h, 57min)}, noon);
	CHECK(attendance::preview_sentence(before, after, {}, chicago(), attendance::preview_kind::setting_aside) ==
	      "After this: signed in 5:57 pm, never signed out: unknown hours.");
	CHECK(attendance::preview_sentence(before, day_of(monday, {}, noon), {}, chicago(),
	                                   attendance::preview_kind::setting_aside) == "After this: no visits.");
}

// ── The popup ───────────────────────────────────────────────────────────

TEST_CASE("Correct this day opens one popup listing the day's sign-ins and sign-outs, each with Set aside…",
          "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	f.press(f.sam, local(monday, 18h, 25min) + 20s); // pressed again
	auto  widget = f.open_sam();
	auto& dialog = open_day(*widget, "2026-11-16");

	CHECK(text_of(*widget, "correct-dialog-title") == "Correct Monday, November 16, 2026");
	CHECK(text_of(*widget, "correct-now") == "Sam Student · now 3:00 pm to 6:25 pm, 3 h 25 min");
	const auto rows = attendance::label_entries(
	  monday, f.store.entries_for(f.sam, local(monday, 0h), local(monday, 24h)), chicago(), {}, {});
	REQUIRE(rows.size() == 3);
	for(const auto& row: rows)
	{
		const auto id = std::to_string(row.id);
		INFO(id);
		CHECK(has(*widget, "correct-entry-" + id));
		CHECK(has(*widget, "correct-void-open-" + id));
		// Closed until asked for.
		CHECK_FALSE(shown(*widget, "correct-void-" + id));
	}
	const auto first = html_of(*widget, "correct-entry-" + std::to_string(rows[0].id));
	CHECK(first.find("Signed in") != std::string::npos);
	CHECK(first.find("3:00 pm") != std::string::npos);
	CHECK(first.find("door terminal") != std::string::npos);
	CHECK(html_of(*widget, "correct-entry-" + std::to_string(rows[2].id)).find("Pressed again (not counted)") !=
	      std::string::npos);
	CHECK(dialog.content()->children().size() > 0);

	// A set-aside entry: struck through with its reason, and no button.
	close_dialog_in_browser(*widget, "correct-dialog");
	open_day(*widget, "2026-11-17");
	const auto set_aside = html_of(*widget, "correct-entry-" + std::to_string(f.set_aside));
	CHECK(set_aside.find("<s") != std::string::npos);
	CHECK(set_aside.find("Pressed for a friend") != std::string::npos);
	CHECK_FALSE(has(*widget, "correct-void-open-" + std::to_string(f.set_aside)));
}

TEST_CASE("opening one row's Set aside form closes any other, and it says what the day becomes",
          "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget = f.open_sam();
	open_day(*widget, "2026-11-16");
	const auto first  = std::to_string(f.set_aside - 2);
	const auto second = std::to_string(f.set_aside - 1);

	click(*widget, "correct-void-open-" + first);
	CHECK(shown(*widget, "correct-void-" + first));
	CHECK_FALSE(shown(*widget, "correct-void-" + second));
	CHECK(html_of(*widget, "correct-void-" + first).find("Why set aside the 3:00 pm sign-in?") != std::string::npos);
	CHECK(text_of(*widget, "correct-void-after-" + first) ==
	      "After this: signed in 6:25 pm, never signed out: unknown hours.");

	click(*widget, "correct-void-open-" + second);
	CHECK_FALSE(shown(*widget, "correct-void-" + first));
	CHECK(shown(*widget, "correct-void-" + second));
	CHECK(text_of(*widget, "correct-void-after-" + second) ==
	      "After this: signed in 3:00 pm, never signed out: unknown hours.");

	click(*widget, "correct-void-cancel-" + second);
	CHECK_FALSE(shown(*widget, "correct-void-" + second));
}

TEST_CASE("Set aside with no reason is refused inside the popup, which stays open; with one it saves and closes",
          "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget = f.open_sam();
	auto&                       dialog = open_day(*widget, "2026-11-16");
	const auto                  logged = f.logs();
	const auto                  first  = std::to_string(f.set_aside - 2);

	click(*widget, "correct-void-open-" + first);
	click(*widget, "correct-void-save-" + first);
	CHECK(dialog.is_open());
	CHECK(text_of(dialog, "correct-dialog-summary") == "Give a reason for setting this aside.");
	CHECK(text_of(dialog, "correct-void-reason-" + first + "-error") == "Give a reason for setting this aside.");
	CHECK(shown(*widget, "correct-void-" + first));
	CHECK(f.voids() == 1);
	CHECK(f.logs() == logged);

	type_into(*widget, "correct-void-reason-" + first, "Pressed for a friend");
	click(*widget, "correct-void-save-" + first);
	REQUIRE_FALSE(dialog_in(*widget)->is_open());
	CHECK(test_support::toast_said() == "Set aside.");
	CHECK(f.voids() == 2);
	CHECK(f.logs() == logged + 1);
	// The day, the totals and the calendar are drawn again.
	CHECK(html_of(*widget, "day-2026-11-16").find("never signed out") != std::string::npos);
	CHECK(text_of(*widget, "record-hours") == "None known");
	CHECK(render(*widget).find("Monday, November 16, 2026: forgot to sign out, hours unknown") != std::string::npos);
	// The day's own button is back, for focus to return to.
	CHECK(has(*widget, "correct-2026-11-16"));

	// A second correction in a row, without anything drawn from scratch.
	open_day(*widget, "2026-11-16");
	const auto second = std::to_string(f.set_aside - 1);
	click(*widget, "correct-void-open-" + second);
	type_into(*widget, "correct-void-reason-" + second, "Pressed twice");
	click(*widget, "correct-void-save-" + second);
	CHECK_FALSE(dialog_in(*widget)->is_open());
	CHECK(f.voids() == 3);
}

TEST_CASE("the add form has a Time field and previews what the day becomes as the time changes",
          "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget = f.open_sam();
	auto&                       dialog = open_day(*widget, "2026-11-18");

	const auto html = render(dialog);
	CHECK(html.find(R"(id="correct-add-time")") != std::string::npos);
	CHECK(html_of(dialog, "correct-add-time").find(R"(type="time")") != std::string::npos);
	CHECK(html.find(R"(for="correct-add-time")") != std::string::npos);
	CHECK(html.find(">Time<") != std::string::npos);
	CHECK(html.find(">Reason (optional)<") != std::string::npos);
	CHECK(html.find("Add a missing sign-in or sign-out") != std::string::npos);
	CHECK_FALSE(shown(dialog, "correct-add-preview"));
	// The popup previews as the time changes, so Add saves in one step.
	CHECK_FALSE(has(dialog, "correct-add-confirm"));

	change(*widget, "correct-add-time", "18:30");
	CHECK(shown(dialog, "correct-add-preview"));
	CHECK(text_of(dialog, "correct-add-after") == "After saving: 3:00 pm to 6:30 pm, 3 h 30 min.");
	CHECK_FALSE(shown(dialog, "correct-add-warning"));

	// Entries pair in time order: a time before the sign-in becomes it.
	change(*widget, "correct-add-time", "09:00");
	CHECK(text_of(dialog, "correct-add-after") == "After saving: 9:00 am to 3:00 pm, 6 h.");

	// Not a time: no preview.
	change(*widget, "correct-add-time", "");
	CHECK_FALSE(shown(dialog, "correct-add-preview"));
	CHECK(f.entries() == 4);

	// On a day whose visit is closed, a stray sign-in is warned about, not
	// refused.
	close_dialog_in_browser(*widget, "correct-dialog");
	open_day(*widget, "2026-11-16");
	change(*widget, "correct-add-time", "19:00");
	CHECK(
	  text_of(*widget, "correct-add-after") ==
	  "After saving: 3:00 pm to 6:25 pm, then signed in 7:00 pm, never signed out: 3 h 25 min and unknown hours.");
	CHECK(shown(*widget, "correct-add-warning"));
	CHECK(text_of(*widget, "correct-add-warning") == "This leaves the day with a sign-in that never signs out.");
}

TEST_CASE("Add saves a missing sign-out, closes the popup and redraws the day and the totals",
          "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget = f.open_sam();
	open_day(*widget, "2026-11-18");
	const auto logged = f.logs();

	change(*widget, "correct-add-time", "18:30");
	type_into(*widget, "correct-add-reason", "Left with a parent");
	click(*widget, "correct-add");
	CHECK_FALSE(dialog_in(*widget)->is_open());
	CHECK(test_support::toast_said() == "Added.");
	CHECK(f.logs() == logged + 1);
	const auto wednesday = html_of(*widget, "day-2026-11-18");
	CHECK(wednesday.find("Signed out 6:30 pm, added by Cora Coach") != std::string::npos);
	CHECK(wednesday.find("3 h 30 min") != std::string::npos);
	CHECK(text_of(*widget, "record-unknown") == "0");
	CHECK(text_of(*widget, "record-hours") == "6 h 55 min");
	CHECK(details_of(*widget, "correction-log").find("Left with a parent") != std::string::npos);

	// Opened again, the popup is that day as it now is, the form empty.
	open_day(*widget, "2026-11-18");
	CHECK(text_of(*widget, "correct-now") == "Sam Student · now 3:00 pm to 6:30 pm, 3 h 30 min");
	CHECK(field_value(*widget, "correct-add-time").empty());
	CHECK(html_of(*widget, "correct-dialog").find("Signed out, added by Cora Coach") != std::string::npos);
}

TEST_CASE("Add whose time arrives with the click previews it instead of saving; the next Add saves",
          "[correct_day][popup]")
{
	// A browser that commits a time field only on blur, or a reader who
	// types the last digit and presses Add at once, posts the time with the
	// click: changed() never drew a preview of it. Add must not save what
	// the reader has not been shown (the anti-goal the day page's Confirm
	// keeps), so it draws the preview and says so.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget = f.open_sam();
	auto&                       dialog = open_day(*widget, "2026-11-18");
	const auto                  before = f.entries();
	const auto                  logged = f.logs();

	SECTION("no preview drawn at all")
	{
		type_into(*widget, "correct-add-time", "18:30");
		click(*widget, "correct-add");
		CHECK(dialog.is_open());
		CHECK(f.entries() == before);
		CHECK(shown(dialog, "correct-add-preview"));
		CHECK(text_of(dialog, "correct-add-after") == "After saving: 3:00 pm to 6:30 pm, 3 h 30 min.");
		CHECK(text_of(dialog, "correct-dialog-summary") ==
		      "Nothing was added yet: check what the day becomes, then Add.");
		CHECK(field_value(dialog, "correct-add-time") == "18:30");
	}

	SECTION("a preview drawn for another time")
	{
		change(*widget, "correct-add-time", "18:00");
		CHECK(text_of(dialog, "correct-add-after") == "After saving: 3:00 pm to 6:00 pm, 3 h.");
		type_into(*widget, "correct-add-time", "18:30");
		click(*widget, "correct-add");
		CHECK(dialog.is_open());
		CHECK(f.entries() == before);
		CHECK(text_of(dialog, "correct-add-after") == "After saving: 3:00 pm to 6:30 pm, 3 h 30 min.");
		CHECK(text_of(dialog, "correct-dialog-summary") ==
		      "Nothing was added yet: check what the day becomes, then Add.");
	}

	// Pressed again with the preview now showing that time: it saves.
	click(*widget, "correct-add");
	CHECK_FALSE(dialog_in(*widget)->is_open());
	CHECK(f.entries() == before + 1);
	CHECK(f.logs() == logged + 1);
	CHECK(html_of(*widget, "day-2026-11-18").find("Signed out 6:30 pm, added by Cora Coach") != std::string::npos);
}

TEST_CASE("a refused save reports inside the popup and keeps what was typed", "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget         = f.open_sam();
	const auto                  before_entries = f.entries();
	const auto                  before_voids   = f.voids();
	const auto                  before_logs    = f.logs();

	SECTION("a time that has not happened yet")
	{
		// Today, an hour from now: today has no entries, so it is reached
		// through Add a missing day.
		click(*widget, "add-missing-day");
		auto& dialog = *dialog_in(*widget);
		REQUIRE(dialog.is_open());
		change(*widget, "correct-date", "2026-11-26");
		type_into(*widget, "correct-add-time", "13:00");
		click(*widget, "correct-add");
		CHECK(dialog.is_open());
		CHECK(text_of(dialog, "correct-dialog-summary") == "Nothing was added: that time has not happened yet.");
		CHECK(text_of(dialog, "correct-add-time-error") == "Give a time that has already happened.");
		CHECK(field_value(dialog, "correct-add-time") == "13:00");
	}

	SECTION("a time that is not one")
	{
		auto& dialog = open_day(*widget, "2026-11-18");
		type_into(*widget, "correct-add-time", "25:00");
		click(*widget, "correct-add");
		CHECK(dialog.is_open());
		CHECK_FALSE(text_of(dialog, "correct-add-time-error").empty());
	}

	SECTION("the grant removed while the popup was open")
	{
		auto& dialog = open_day(*widget, "2026-11-18");
		f.grant(f.coach, false);
		type_into(*widget, "correct-add-time", "18:30");
		type_into(*widget, "correct-add-reason", "Left with a parent");
		click(*widget, "correct-add");
		CHECK(dialog.is_open());
		CHECK(text_of(dialog, "correct-dialog-summary").find("no longer permitted") != std::string::npos);
		CHECK(field_value(dialog, "correct-add-time") == "18:30");
		CHECK(field_value(dialog, "correct-add-reason") == "Left with a parent");

		const auto entry = std::to_string(f.set_aside + 1);
		click(*widget, "correct-void-open-" + entry);
		type_into(*widget, "correct-void-reason-" + entry, "Pressed twice");
		click(*widget, "correct-void-save-" + entry);
		CHECK(dialog.is_open());
		CHECK(text_of(dialog, "correct-dialog-summary").find("no longer permitted") != std::string::npos);
		CHECK(field_value(dialog, "correct-void-reason-" + entry) == "Pressed twice");
	}

	SECTION("a session that has not noticed the grant went: the write itself refuses")
	{
		auto& dialog = open_day(*widget, "2026-11-18");
		// The grant goes from the store's view, not the session's.
		f.store.set_editors([](long long) { return false; });
		change(*widget, "correct-add-time", "18:30");
		click(*widget, "correct-add");
		CHECK(dialog.is_open());
		CHECK_FALSE(text_of(dialog, "correct-dialog-summary").empty());
		CHECK(field_value(dialog, "correct-add-time") == "18:30");
	}

	SECTION("the coach's account removed: signed out")
	{
		auto& dialog = open_day(*widget, "2026-11-18");
		REQUIRE(f.fixture.users.remove_user(f.coach, auth::actor::user(f.root)) == auth::admin_error::none);
		type_into(*widget, "correct-add-time", "18:30");
		click(*widget, "correct-add");
		CHECK(text_of(dialog, "correct-dialog-summary").find("you have been signed out") != std::string::npos);
		CHECK(f.fixture.signed_out);
	}

	CHECK(f.entries() == before_entries);
	CHECK(f.voids() == before_voids);
	CHECK(f.logs() == before_logs);
}

TEST_CASE("Add a missing day asks for the date first; a date with entries loads that day", "[correct_day][popup]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        widget = f.open_sam();
	click(*widget, "add-missing-day");
	auto* const dialog = dialog_in(*widget);
	REQUIRE(dialog->is_open());
	CHECK(text_of(*widget, "correct-dialog-title") == "Add a missing day");
	CHECK(html_of(*dialog, "correct-date").find(R"(type="date")") != std::string::npos);
	CHECK_FALSE(has(*dialog, "correct-add-time"));

	change(*widget, "correct-date", "2026-11-16");
	CHECK(text_of(*widget, "correct-dialog-title") == "Correct Monday, November 16, 2026");
	CHECK(has(*dialog, "correct-void-open-" + std::to_string(f.set_aside - 2)));
	CHECK(has(*dialog, "correct-add-time"));
	// The date stays, so another can be chosen.
	CHECK(field_value(*dialog, "correct-date") == "2026-11-16");

	// A day with nothing on it.
	change(*widget, "correct-date", "2026-11-10");
	CHECK(text_of(*widget, "correct-dialog-title") == "Correct Tuesday, November 10, 2026");
	CHECK(text_of(*widget, "correct-now") == "Sam Student · nothing recorded on this day");
	CHECK_FALSE(has(*dialog, "correct-void-open-" + std::to_string(f.set_aside - 2)));

	// 8 March 2026: Chicago's clocks jump from 02:00 to 03:00.
	change(*widget, "correct-date", "2026-03-08");
	type_into(*widget, "correct-add-time", "02:30");
	click(*widget, "correct-add");
	CHECK(text_of(*dialog, "correct-add-time-error").find("does not exist") != std::string::npos);
	CHECK(f.entries() == 4);

	// 1 November 2026: 01:30 happens twice; the first is 06:30 UTC.
	change(*widget, "correct-date", "2026-11-01");
	change(*widget, "correct-add-time", "01:30");
	click(*widget, "correct-add");
	CHECK_FALSE(dialog->is_open());
	const auto added = f.store.entries_for(f.sam, sys_days{2026y / November / 1}, sys_days{2026y / November / 2});
	REQUIRE(added.size() == 1);
	CHECK(added[0].at == sys_days{2026y / November / 1} + 6h + 30min);
	CHECK_FALSE(added[0].terminal);
	CHECK(has(*widget, "day-2026-11-01"));
	CHECK(has(*widget, "correct-2026-11-01"));
}

// ── The day page, without JavaScript ─────────────────────────────────────

TEST_CASE("the day page shows every row's Set aside form, no live preview, and a link back to the day",
          "[correct_day][page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        page = f.open_page(f.day_path("2026-11-16"));
	REQUIRE(page != nullptr);

	const auto html = render(*page);
	CHECK(html.find("Correct Monday, November 16, 2026") != std::string::npos);
	CHECK(text_of(*page, "correct-now") == "Sam Student · now 3:00 pm to 6:25 pm, 3 h 25 min");
	for(const auto id: {f.set_aside - 2, f.set_aside - 1})
	{
		const auto n = std::to_string(id);
		CHECK(shown(*page, "correct-void-" + n));
		CHECK(has(*page, "correct-void-reason-" + n));
		CHECK_FALSE(has(*page, "correct-void-open-" + n));
		CHECK_FALSE(has(*page, "correct-void-cancel-" + n));
	}
	CHECK(has(*page, "correct-add-time"));
	// The record's /days form, at that day. (Without cookies the test
	// session rides in the query, before the fragment.)
	const auto back = html_of(*page, "correct-back");
	CHECK(back.find("attendance/student/" + std::to_string(f.sam) + "/days") != std::string::npos);
	CHECK(back.find("#day-2026-11-16\"") != std::string::npos);
	CHECK(html.find("Back to Sam Student's record") != std::string::npos);

	// Add is two steps without JavaScript: first what the day becomes, with
	// its warning, and nothing written; then Confirm saves. Each save shows
	// the day as it now is, and says what was done.
	CHECK_FALSE(shown(*page, "correct-add-preview"));
	type_into(*page, "correct-add-time", "19:00");
	click(*page, "correct-add");
	CHECK(f.entries() == 4);
	CHECK(shown(*page, "correct-add-preview"));
	CHECK(
	  text_of(*page, "correct-add-after") ==
	  "After saving: 3:00 pm to 6:25 pm, then signed in 7:00 pm, never signed out: 3 h 25 min and unknown hours.");
	CHECK(text_of(*page, "correct-add-warning") == "This leaves the day with a sign-in that never signs out.");
	CHECK(shown(*page, "correct-add-confirm"));

	// A time changed after the preview is previewed again, not saved.
	type_into(*page, "correct-add-time", "18:00");
	click(*page, "correct-add-confirm");
	CHECK(f.entries() == 4);
	CHECK(text_of(*page, "correct-summary").find("Nothing was added yet") != std::string::npos);
	CHECK(text_of(*page, "correct-add-after").find("signed in 6:00 pm") == std::string::npos);
	CHECK(text_of(*page, "correct-add-after").find("6:00 pm") != std::string::npos);

	type_into(*page, "correct-add-time", "19:00");
	click(*page, "correct-add");
	click(*page, "correct-add-confirm");
	CHECK(test_support::toast_said() == "Added.");
	CHECK(text_of(*page, "correct-now").find("then signed in 7:00 pm, never signed out") != std::string::npos);
	CHECK(f.entries() == 5);

	const auto entry = std::to_string(f.set_aside - 1);
	type_into(*page, "correct-void-reason-" + entry, "Typed on the wrong day");
	click(*page, "correct-void-save-" + entry);
	CHECK(test_support::toast_said() == "Set aside.");
	CHECK(f.voids() == 2);
	CHECK(text_of(*page, "correct-now") == "Sam Student · now 3:00 pm to 7:00 pm, 4 h");

	// An empty reason is refused on the page.
	const auto first = std::to_string(f.set_aside - 2);
	click(*page, "correct-void-save-" + first);
	CHECK(text_of(*page, "correct-summary") == "Give a reason for setting this aside.");
	CHECK(f.voids() == 2);
}

TEST_CASE("the day page without a day asks for one, and Continue goes to that day's page", "[correct_day][page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	auto                        page = f.open_page("/attendance/student/" + std::to_string(f.sam) + "/day");
	REQUIRE(page != nullptr);
	CHECK(render(*page).find("Add a missing day") != std::string::npos);
	CHECK(has(*page, "correct-date"));
	CHECK_FALSE(has(*page, "correct-add-time"));

	// Not a date: refused where it is.
	click(*page, "correct-continue");
	CHECK_FALSE(text_of(*page, "correct-date-error").empty());

	type_into(*page, "correct-date", "2026-11-16");
	click(*page, "correct-continue");
	// Without JavaScript, a redirect to that day's page, so the address
	// names it.
	CHECK(app.internalPath() != f.day_path("2026-11-16"));
	CHECK(find_by_id<Wt::WWidget>(*page, "correct-summary")->isHidden());
	CHECK(text_of(*page, "correct-date-error").empty());
}

TEST_CASE("the day page is nothing (the 404) for anyone who may not correct, or for no record",
          "[correct_day][page]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	popup_fixture               f;
	CHECK(f.open_page(f.day_path("2026-11-16")) != nullptr);
	// Not a day page.
	CHECK(f.open_page("/attendance/student/" + std::to_string(f.sam)) == nullptr);
	// An adult with no attendance has no record to correct.
	CHECK(f.open_page("/attendance/student/" + std::to_string(f.root) + "/day/2026-11-16") == nullptr);
	// Without the grant.
	f.grant(f.coach, false);
	f.sign_in(f.coach, auth::role::coach);
	CHECK(f.open_page(f.day_path("2026-11-16")) == nullptr);
}
