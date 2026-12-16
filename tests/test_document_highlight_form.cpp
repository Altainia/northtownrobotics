#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WButtonGroup.h>
#include <Wt/WComboBox.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WRadioButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>

#include "admin/documents_admin.hpp"
#include "admin/notice_carrier.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"
#include "documents/document_db.hpp"
#include "documents/document_store.hpp"
#include "documents/highlight.hpp"
#include "toast_capture.hpp"
#include "widgets/modal_dialog.hpp"

// Highlighting a document on the Site admin Documents tab (spec
// 2026-12-15-document-highlights-design.md, "The coach's side"): the popup and
// its no-JavaScript page, what each opens on, the refusals on their fields, a
// save reading only the chosen choice's fields, Stop highlighting, and a
// document deleted while the popup is open.
namespace
{
	using documents::role_bit;

	struct highlight_fixture
	{
		editor_fixture                       fixture{"document-highlight-form"};
		documents::document_db               db{fixture.db_path.string()};
		long long                            coach_id{0};
		long long                            slip{0};
		std::optional<admin::carried_notice> carried;

		highlight_fixture()
		{
			coach_id         = fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
			const auto trips = db.add_heading("Field trips");
			REQUIRE(trips.has_value());
			const auto id = db.insert_document(documents::document_fields{.heading_id  = *trips,
			                                                              .title       = "Permission slip",
			                                                              .description = {},
			                                                              .roles       = role_bit(auth::role::parent)},
			                                   "slip.pdf", "pdf", 2048, coach_id);
			REQUIRE(id.has_value());
			slip            = *id;
			const auto path = documents::stored_path(fixture.media_root, slip, "pdf");
			std::filesystem::create_directories(path.parent_path());
			std::ofstream{path, std::ios::binary} << "%PDF-1.4";
		}

		std::unique_ptr<Wt::WWidget> open(const std::string& path = "/admin/documents")
		{
			auto ctx         = fixture.context();
			ctx.documents    = &db;
			ctx.carry_notice = [this](admin::carried_notice n) { carried = std::move(n); };
			auto widget      = admin::make_documents_screen(path, ctx);
			REQUIRE(widget != nullptr);
			return widget;
		}

		std::string key() const { return std::to_string(slip); }
	};

	bool has(const std::string& html, const std::string& needle)
	{
		return html.find(needle) != std::string::npos;
	}

	std::chrono::sys_seconds now_seconds()
	{
		return std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
	}

	// Today in UTC (no team zone in these tests) plus `days`, as a date input holds it.
	std::string day_from_today(int days)
	{
		const auto today = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
		return attendance::iso_day(std::chrono::year_month_day{today + std::chrono::days{days}});
	}

	void choose(Wt::WWidget& root, const std::string& id)
	{
		auto* const radio = find_by_id<Wt::WRadioButton>(root, id);
		REQUIRE(radio != nullptr);
		REQUIRE(radio->group() != nullptr);
		radio->group()->setCheckedButton(radio);
	}

	bool chosen(Wt::WWidget& root, const std::string& id)
	{
		auto* const radio = find_by_id<Wt::WRadioButton>(root, id);
		REQUIRE(radio != nullptr);
		return radio->isChecked();
	}

	std::string value_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->valueText().toUTF8();
	}

	std::string invalid_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->attributeValue("aria-invalid").toUTF8();
	}

	std::string button_text(Wt::WWidget& root, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(root, id);
		REQUIRE(button != nullptr);
		return button->text().toUTF8();
	}

	ui::modal_dialog& dialog(Wt::WWidget& root)
	{
		auto* const d = find_by_id<ui::modal_dialog>(root, "documents-highlight-dialog");
		REQUIRE(d != nullptr);
		return *d;
	}

	// Highlighted until `date` (the end of that day, UTC here), as a coach's save leaves it.
	void highlight_until(highlight_fixture& f, const std::string& date)
	{
		const auto end = documents::highlight_end(
		  {.how = documents::highlight_choice::kind::until, .count = 0, .unit = {}, .until_date = date}, now_seconds(),
		  nullptr);
		REQUIRE(end.has_value());
		REQUIRE(
		  f.db.set_highlight(f.slip, Wt::WDateTime::fromTimePoint(**end), f.coach_id, Wt::WDateTime::currentDateTime())
		    .has_value());
	}
} // namespace

TEST_CASE("document_highlight_form: a document not highlighted opens on Indefinitely, with no Stop",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	auto                        screen = f.open();

	const auto list = render(*screen);
	CHECK(button_text(*screen, "documents-highlight-" + f.key()).starts_with("Highlight…"));
	CHECK_FALSE(has(list, "id=\"documents-highlighted-" + f.key() + "\""));

	click(*screen, "documents-highlight-" + f.key());
	REQUIRE(dialog(*screen).is_open());
	const auto html = render(*screen);
	CHECK(has(html, "Highlight “Permission slip”"));
	for(const auto* id: {"documents-highlight-form", "documents-highlight-indefinitely", "documents-highlight-for",
	                     "documents-highlight-until", "documents-highlight-count", "documents-highlight-unit",
	                     "documents-highlight-date", "documents-highlight-cancel", "documents-highlight-save"})
	{
		INFO(id);
		CHECK(has(html, "id=\"" + std::string{id} + "\""));
	}
	CHECK(has(html, "type=\"date\""));
	CHECK(has(html, "through the end of that day"));
	CHECK(chosen(*screen, "documents-highlight-indefinitely"));
	CHECK_FALSE(chosen(*screen, "documents-highlight-until"));
	CHECK_FALSE(has(html, "id=\"documents-highlight-stop\""));
	CHECK(button_text(*screen, "documents-highlight-save") == "Highlight");
	auto* const unit = find_by_id<Wt::WComboBox>(*screen, "documents-highlight-unit");
	REQUIRE(unit != nullptr);
	REQUIRE(unit->count() == 2);
	CHECK(unit->itemText(0).toUTF8() == "days");
	CHECK(unit->itemText(1).toUTF8() == "weeks");
}

TEST_CASE("document_highlight_form: Indefinitely saves, says so, and the row shows the pill and Highlighted…",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	auto                        screen = f.open();

	click(*screen, "documents-highlight-" + f.key());
	click(*screen, "documents-highlight-save");
	const auto saved = f.db.find(f.slip);
	REQUIRE(saved.has_value());
	CHECK(saved->highlighted_at.isValid());
	CHECK_FALSE(saved->highlight_until.isValid());
	CHECK_FALSE(dialog(*screen).is_open());
	CHECK(toasts.said() == "Highlighted “Permission slip”.");
	const auto html = render(*screen);
	CHECK(has(html, "id=\"documents-highlighted-" + f.key() + "\""));
	CHECK(button_text(*screen, "documents-highlight-" + f.key()).starts_with("Highlighted…"));
	CHECK(has(html, "indefinitely"));
}

TEST_CASE("document_highlight_form: one highlighted until a date opens on Until with that date, and Stop",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	const auto                  date = day_from_today(10);
	highlight_until(f, date);
	auto screen = f.open();

	CHECK(has(render(*screen), "id=\"documents-highlighted-" + f.key() + "\""));
	click(*screen, "documents-highlight-" + f.key());
	CHECK(chosen(*screen, "documents-highlight-until"));
	CHECK_FALSE(chosen(*screen, "documents-highlight-indefinitely"));
	CHECK(value_of(*screen, "documents-highlight-date") == date);
	CHECK(button_text(*screen, "documents-highlight-stop") == "Stop highlighting");

	click(*screen, "documents-highlight-stop");
	const auto stopped = f.db.find(f.slip);
	REQUIRE(stopped.has_value());
	CHECK_FALSE(stopped->highlighted_at.isValid());
	CHECK_FALSE(dialog(*screen).is_open());
	CHECK(toasts.said() == "Stopped highlighting “Permission slip”.");
	CHECK_FALSE(has(render(*screen), "id=\"documents-highlighted-" + f.key() + "\""));
}

TEST_CASE("document_highlight_form: a save with Until chosen reads only the date, For's fields ignored",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	auto                        screen = f.open();

	click(*screen, "documents-highlight-" + f.key());
	choose(*screen, "documents-highlight-until");
	type_into(*screen, "documents-highlight-count", "abc");
	const auto date = day_from_today(3);
	type_into(*screen, "documents-highlight-date", date);
	click(*screen, "documents-highlight-save");

	const auto saved = f.db.find(f.slip);
	REQUIRE(saved.has_value());
	REQUIRE(saved->highlight_until.isValid());
	const auto until = std::chrono::time_point_cast<std::chrono::seconds>(saved->highlight_until.toTimePoint());
	CHECK(attendance::iso_day(documents::last_day_of(until, nullptr)) == date);
	CHECK_FALSE(dialog(*screen).is_open());
}

TEST_CASE("document_highlight_form: each refusal is said on its field, marked invalid, with the typing kept",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	auto                        screen = f.open();
	click(*screen, "documents-highlight-" + f.key());

	// For: not a number of days, then 53 weeks.
	choose(*screen, "documents-highlight-for");
	find_by_id<Wt::WComboBox>(*screen, "documents-highlight-unit")->setCurrentIndex(0);
	type_into(*screen, "documents-highlight-count", "abc");
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-highlight-count-error") == "Enter a whole number from 1 to 365.");
	CHECK(invalid_of(*screen, "documents-highlight-count") == "true");
	CHECK(value_of(*screen, "documents-highlight-count") == "abc");
	CHECK(text_of(*screen, "documents-highlight-dialog-summary") == "Enter a whole number from 1 to 365.");
	CHECK(dialog(*screen).is_open());

	type_into(*screen, "documents-highlight-count", "53");
	find_by_id<Wt::WComboBox>(*screen, "documents-highlight-unit")->setCurrentIndex(1);
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-highlight-count-error") == "Enter a whole number from 1 to 52.");

	// Until: blank, then yesterday. The count's refusal goes.
	choose(*screen, "documents-highlight-until");
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-highlight-date-error") == "Enter a date.");
	CHECK(invalid_of(*screen, "documents-highlight-date") == "true");
	CHECK(text_of(*screen, "documents-highlight-count-error").empty());
	CHECK(invalid_of(*screen, "documents-highlight-count") != "true");

	const auto yesterday = day_from_today(-1);
	type_into(*screen, "documents-highlight-date", yesterday);
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-highlight-date-error") == "Choose today or a later date.");
	CHECK(value_of(*screen, "documents-highlight-date") == yesterday);
	CHECK(value_of(*screen, "documents-highlight-count") == "53");

	// More than a year ahead: refused on the date, the typing kept.
	const auto far = day_from_today(366);
	type_into(*screen, "documents-highlight-date", far);
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-highlight-date-error") == "Choose a date within a year.");
	CHECK(value_of(*screen, "documents-highlight-date") == far);
	type_into(*screen, "documents-highlight-date", "9999-12-31");
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-highlight-date-error") == "Choose a date within a year.");

	CHECK_FALSE(f.db.find(f.slip)->highlighted_at.isValid());
	CHECK(dialog(*screen).is_open());
}

TEST_CASE("document_highlight_form: a document deleted while the popup is open says so, and closes",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	auto                        screen = f.open();

	click(*screen, "documents-highlight-" + f.key());
	REQUIRE(documents::remove_document(f.db, f.fixture.media_root, f.slip).has_value());
	click(*screen, "documents-highlight-save");
	CHECK(text_of(*screen, "documents-admin-summary") == "That document no longer exists.");
	CHECK_FALSE(dialog(*screen).is_open());
	CHECK_FALSE(has(render(*screen), "documents-row-" + f.key()));
}

TEST_CASE("document_highlight_form: a press after the viewer lost administer_site changes nothing",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	auto                        screen = f.open();

	click(*screen, "documents-highlight-" + f.key());
	f.fixture.demote(f.coach_id, auth::role::mentor);
	click(*screen, "documents-highlight-save");
	CHECK_FALSE(f.db.find(f.slip)->highlighted_at.isValid());
}

TEST_CASE("document_highlight_form: without JavaScript the page saves and goes back to the list with the notice",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;

	// The list's control is a link to the page.
	{
		auto        list = f.open();
		auto* const link = find_by_id<Wt::WAnchor>(*list, "documents-highlight-" + f.key());
		REQUIRE(link != nullptr);
		INFO(link->link().url());
		CHECK(link->link().url().ends_with("admin/documents/" + f.key() + "/highlight"));
	}

	auto       page = f.open("/admin/documents/" + f.key() + "/highlight");
	const auto html = render(*page);
	CHECK(has(html, "Highlight “Permission slip”"));
	CHECK(has(html, "id=\"documents-highlight-cancel\""));
	// Every field shows: Until chosen, For's fields filled with nonsense are ignored.
	choose(*page, "documents-highlight-until");
	type_into(*page, "documents-highlight-count", "abc");
	const auto today = day_from_today(0);
	type_into(*page, "documents-highlight-date", today);
	click(*page, "documents-highlight-save");
	const auto saved = f.db.find(f.slip);
	REQUIRE(saved.has_value());
	CHECK(saved->highlight_until.isValid());
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Highlighted “Permission slip”.");
	CHECK(f.carried->focus_id == "documents-highlight-" + f.key());
	CHECK(app.internalPath() == "/admin/documents");

	// The list it returns to says the notice.
	auto ctx           = f.fixture.context();
	ctx.documents      = &f.db;
	ctx.carried_notice = f.carried->text;
	ctx.carried_focus  = f.carried->focus_id;
	const auto list    = admin::make_documents_screen("/admin/documents", ctx);
	CHECK(toasts.said() == "Highlighted “Permission slip”.");
	auto* const control = find_by_id<Wt::WWidget>(*list, "documents-highlight-" + f.key());
	REQUIRE(control != nullptr);
	CHECK(control->attributeValue("autofocus").toUTF8() == "autofocus");
}

TEST_CASE("document_highlight_form: the page answers on its path and nowhere under it",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;

	auto ctx      = f.fixture.context();
	ctx.documents = &f.db;
	CHECK(admin::make_documents_screen("/admin/documents/" + f.key() + "/highlight/x", ctx) == nullptr);
	CHECK(admin::make_documents_screen("/admin/documents/x/highlight", ctx) == nullptr);
	CHECK(has(render(*f.open("/admin/documents/999999/highlight")), "That document no longer exists."));
}

// The row's header names the document by its title alone, highlighted or not:
// the pill and the end words sit in a cell of their own, never inside the
// <th scope="row"> a screen reader repeats for every cell of the row.
TEST_CASE("document_highlight_form: the Highlighted pill and its end are outside the row header",
          "[document_highlight_form]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	highlight_fixture           f;
	highlight_until(f, day_from_today(10));
	auto       screen = f.open();
	const auto html   = render(*screen);

	const auto pill = html.find("id=\"documents-highlighted-" + f.key() + "\"");
	const auto end  = html.find("id=\"documents-highlight-end-" + f.key() + "\"");
	REQUIRE(pill != std::string::npos);
	REQUIRE(end != std::string::npos);
	const auto row_start = html.rfind("<tr", pill);
	const auto th_start  = html.find("<th", row_start);
	const auto th_end    = html.find("</th>", th_start);
	REQUIRE(th_start != std::string::npos);
	CHECK(html.substr(th_start, th_end - th_start).find("Permission slip") != std::string::npos);
	CHECK((pill < th_start || pill > th_end));
	CHECK((end < th_start || end > th_end));
	// In a cell of the same row.
	CHECK(pill < html.find("</tr>", row_start));
	CHECK(html.rfind("<td", pill) > th_end);
}
