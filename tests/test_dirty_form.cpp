#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <stdexcept>
#include <string>

#include "widgets/dirty_form.hpp"

// ui::track_dirty / follow_dirty / follow_dirty_label / disable_when_clean
// (widgets/dirty_form.hpp): the attributes form_dirty.js reads, and the form
// id it writes into a JavaScript string, never anything but a plain id.
namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	bool has(const std::string& html, const std::string& what)
	{
		return html.find(what) != std::string::npos;
	}
} // namespace

TEST_CASE("a tracked form and its Save button carry form_dirty.js's attributes", "[dirty_form]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const                form = root.addNew<Wt::WContainerWidget>();
	ui::track_dirty(form, "robot-form-3");
	auto* const save  = root.addNew<Wt::WPushButton>("Save");
	auto* const again = root.addNew<Wt::WPushButton>("Saved ✓");
	ui::follow_dirty(save, "robot-form-3", "Save", "robot-status");
	ui::follow_dirty(again, "robot-form-3", "Save", "robot-status", true);

	CHECK(has(render(*form), R"(id="robot-form-3")"));
	CHECK(has(render(*form), R"(data-dirty-form="1")"));
	const auto plain = render(*save);
	CHECK(has(plain, R"(data-dirty-for="robot-form-3")"));
	CHECK(has(plain, R"(data-dirty-label="Save")"));
	CHECK(has(plain, R"(data-clean-label="Save")"));
	CHECK(has(plain, R"(data-clean-disabled="1")"));
	CHECK(has(plain, R"(data-dirty-focus="robot-status")"));
	// Rendered enabled: a browser without JavaScript keeps it so.
	CHECK_FALSE(has(plain, "disabled=\"disabled\""));
	CHECK(has(render(*again), R"(data-clean-label="Saved ✓")"));
}

TEST_CASE("a status line and a second action follow the form with their own words", "[dirty_form]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const                status  = root.addNew<Wt::WText>("No unsaved changes");
	auto* const                publish = root.addNew<Wt::WPushButton>("Publish…");
	ui::follow_dirty_label(status, "page-editor-form", "Unsaved changes", "No unsaved changes");
	ui::follow_dirty_label(publish, "page-editor-form", "Save & publish…", "Publish draft…");
	ui::disable_when_clean(publish, "editor-bar-status", false);

	const auto line = render(*status);
	CHECK(has(line, R"(data-dirty-label="Unsaved changes")"));
	CHECK(has(line, R"(data-clean-label="No unsaved changes")"));
	CHECK_FALSE(has(line, "data-clean-disabled"));
	const auto action = render(*publish);
	CHECK(has(action, R"(data-dirty-label="Save &amp; publish…")"));
	CHECK(has(action, R"(data-clean-disabled="0")"));
}

TEST_CASE("a form id is refused unless it is letters, digits, '_' and '-'", "[dirty_form]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const                form = root.addNew<Wt::WContainerWidget>();
	auto* const                save = root.addNew<Wt::WPushButton>("Save");
	for(const char* bad: {"x');alert(1);('", "", "a b", "a\\b", "a\"b", "a.b"})
	{
		INFO(bad);
		CHECK_THROWS_AS(ui::track_dirty(form, bad), std::invalid_argument);
		CHECK_THROWS_AS(ui::follow_dirty(save, bad, "Save", "s"), std::invalid_argument);
		CHECK_THROWS_AS(ui::mark_saved(save, bad), std::invalid_argument);
		CHECK_THROWS_AS(ui::mark_changed(bad), std::invalid_argument);
		CHECK_THROWS_AS(ui::recheck_dirty(bad), std::invalid_argument);
		CHECK_THROWS_AS(ui::mark_clean(bad), std::invalid_argument);
		CHECK_THROWS_AS(ui::settle_clean(bad), std::invalid_argument);
	}
	CHECK_NOTHROW(ui::track_dirty(form, "Type_form-12"));
	CHECK_NOTHROW(ui::mark_changed("Type_form-12"));
	CHECK_NOTHROW(ui::recheck_dirty("Type_form-12"));
	CHECK_NOTHROW(ui::settle_clean("Type_form-12"));
}

TEST_CASE("mark_saved relabels the Save button for the clean form", "[dirty_form]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const                save = root.addNew<Wt::WPushButton>("Save");
	ui::follow_dirty(save, "f", "Save", "s");
	ui::mark_saved(save, "f");
	CHECK(has(render(*save), R"(data-clean-label="Saved ✓")"));
	CHECK_NOTHROW(ui::mark_saved(nullptr, "f"));
}

TEST_CASE("mark_saved with a refused id leaves the Save button as it was", "[dirty_form]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const                save = root.addNew<Wt::WPushButton>("Save");
	ui::follow_dirty(save, "f", "Save", "s");
	CHECK_THROWS_AS(ui::mark_saved(save, "x');alert(1);('"), std::invalid_argument);
	const auto html = render(*save);
	CHECK(has(html, R"(data-clean-label="Save")"));
	CHECK_FALSE(has(html, R"(data-clean-label="Saved ✓")"));
}
