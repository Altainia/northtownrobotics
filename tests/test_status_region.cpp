// status_region (widgets/status_region.hpp): a failure is said in place (the
// summary, shown and focused); a success is a toast (ui::toast), never text
// in the screen, and the same success twice is still a change a screen reader
// hears.
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <Wt/WStringStream.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "toast_capture.hpp"
#include "widgets/status_region.hpp"

namespace
{
	struct fixture
	{
		Wt::Test::WTestEnvironment  env;
		Wt::WApplication            app{env};
		test_support::toast_capture toasts;
		Wt::WContainerWidget*       root{app.root()->addNew<Wt::WContainerWidget>()};
		status_region               status;

		fixture() { status.attach(root, "test-summary"); }
	};
} // namespace

TEST_CASE("a success is a toast, and the screen holds no live region of its own", "[status_region]")
{
	fixture f;
	// The summary and the note, empty: a plain success writes nothing in the
	// screen.
	CHECK(f.root->count() == 2);

	f.status.announce("Saved.");
	CHECK(f.toasts.said() == "Saved.");
	CHECK(f.toasts.shows("Saved."));
	CHECK(f.root->count() == 2);
	CHECK(f.status.summary()->isHidden());
	CHECK(f.status.note()->text().empty());
}

TEST_CASE("a failure after a success is shown in place and focused", "[status_region]")
{
	fixture f;
	f.status.announce("Saved.");

	f.status.report("That did not save.");
	CHECK_FALSE(f.status.summary()->isHidden());
	CHECK(f.status.summary()->text().toUTF8() == "That did not save.");
	CHECK(f.app.focus() == f.status.summary()->id());

	// A success after it hides the summary again.
	f.status.announce("Saved.");
	CHECK(f.status.summary()->isHidden());
	CHECK(f.toasts.said() == "Saved.");
}

TEST_CASE("the same success twice is still a change to the live region", "[status_region]")
{
	// An autosave card has no Save button: its toast is the only
	// confirmation, and identical text set twice sends the browser nothing.
	fixture f;
	f.status.announce("Saved.");
	const auto first = f.toasts.raw();
	f.status.announce("Saved.");
	const auto second = f.toasts.raw();
	f.status.announce("Saved.");
	const auto third = f.toasts.raw();

	CHECK(first != second);
	CHECK(second != third);
	CHECK(f.toasts.said() == "Saved.");
	// One toast, restarted, never two.
	CHECK(f.toasts.shown().size() == 1);

	f.status.announce("Permissions saved.");
	CHECK(f.toasts.raw() == "Permissions saved.");
}

TEST_CASE("without a toast area a success says nothing and breaks nothing", "[status_region]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	auto* const                root = app.root()->addNew<Wt::WContainerWidget>();
	status_region              status;
	status.attach(root, "test-summary", false);
	status.report("No.");
	status.announce("Saved.");
	CHECK(status.summary()->isHidden());
	CHECK(root->count() == 2);
}

TEST_CASE("a success with a consequence keeps the consequence in place, until the screen next speaks",
          "[status_region]")
{
	fixture f;
	f.status.announce("Saved.", "Their previous photo was kept because a draft uses it: X.");
	// The confirmation is the toast alone.
	CHECK(f.toasts.said() == "Saved.");
	// The consequence stays in the screen, in a polite region that never fades.
	auto* const note = f.status.note();
	REQUIRE(note != nullptr);
	CHECK(note->id() == "test-summary-note");
	CHECK(note->attributeValue("role") == "status");
	CHECK(note->text().toUTF8() == "Their previous photo was kept because a draft uses it: X.");
	CHECK_FALSE(note->isHidden());

	// The same consequence again is still heard.
	f.status.announce("Saved.", "Their previous photo was kept because a draft uses it: X.");
	CHECK(note->text().toUTF8() != "Their previous photo was kept because a draft uses it: X.");

	// The next thing the screen says replaces it: a plain success, or a failure.
	f.status.announce("Saved.");
	CHECK(note->text().empty());
	f.status.announce("Saved.", "Kept.");
	f.status.report("That did not save.");
	CHECK(note->text().empty());
}

TEST_CASE("a failure takes down the toast its own region raised, and no other", "[status_region]")
{
	fixture f;
	ui::toast("Someone else's news.");
	f.status.announce("Removed Sam and their photo.");
	REQUIRE(f.toasts.shows("Removed Sam and their photo."));

	f.status.report("Removed Sam, but their photo's file could not be deleted.");

	CHECK_FALSE(f.toasts.shows("Removed Sam and their photo."));
	CHECK(f.toasts.said().empty());
	CHECK(f.toasts.shows("Someone else's news."));
	CHECK_FALSE(f.status.summary()->isHidden());
}

namespace
{
	std::string script_of(Wt::WWidget& widget)
	{
		std::stringstream html;
		Wt::WStringStream js;
		widget.htmlText(html, js);
		return js.str();
	}
} // namespace

TEST_CASE("with JavaScript a note's words are written again once the response has settled", "[status_region]")
{
	// Wt writes the note in this response's update, which may run while a
	// modal popup the same response closes still makes the page inert, or
	// into a region that is itself new: either way a screen reader may not
	// hear it. toast.js (ntrToast.note) empties it and writes its words again
	// once the popup has closed and the region has settled.
	fixture f;
	f.status.announce("Uploaded.", "Removed from the SVG: an embedded picture.");
	CHECK(f.status.note()->text().toUTF8() == "Removed from the SVG: an embedded picture.");
	CHECK(script_of(*f.root).find("ntrToast.note('test-summary-note')") != std::string::npos);
}

TEST_CASE("a success with no note asks toast.js for nothing", "[status_region]")
{
	fixture f;
	f.status.announce("Saved.");
	CHECK(script_of(*f.root).find("ntrToast.note(") == std::string::npos);
}

TEST_CASE("without JavaScript a note is simply drawn holding its words", "[status_region]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auto* const                 root = app.root()->addNew<Wt::WContainerWidget>();
	status_region               status;
	status.attach(root, "plain-summary");
	status.announce("Uploaded.", "Removed from the SVG: a link.");
	CHECK(status.note()->text().toUTF8() == "Removed from the SVG: a link.");
	CHECK(script_of(*root).find("ntrToast.note(") == std::string::npos);
}

TEST_CASE("with JavaScript a note taken down by a later report ends its rewrite", "[status_region]")
{
	// toast.js writes a note's words back after a moment; a note emptied
	// meanwhile (a failure, a clear, a success with none) must stay empty,
	// or Wt, which believes it empty, could never take the words down.
	fixture f;
	f.status.announce("Uploaded.", "Removed from the SVG: a link.");
	(void)script_of(*f.root);
	f.status.report("That did not save.");
	CHECK(f.status.note()->text().empty());
	CHECK(script_of(*f.root).find("ntrToast.unnote('test-summary-note')") != std::string::npos);
}
