// status_region (widgets/status_region.hpp): a failure and a success clear
// each other, and a success repeated word for word is still a change the
// browser sees, so a screen reader hears it again.
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "widgets/status_region.hpp"

namespace
{
	// What a person reads: the text with surrounding whitespace, the
	// no-break space included, removed — as Playwright's toHaveText does.
	std::string read(const Wt::WText* text)
	{
		auto       value = text->text().toUTF8();
		const auto nbsp  = std::string{" "};
		while(value.ends_with(nbsp))
		{
			value.erase(value.size() - nbsp.size());
		}
		return value;
	}

	struct fixture
	{
		Wt::Test::WTestEnvironment env;
		Wt::WApplication           app{env};
		Wt::WContainerWidget       root;
		status_region              status;

		fixture() { status.attach(&root, "test-summary"); }
	};
} // namespace

TEST_CASE("report and announce clear each other", "[status_region]")
{
	fixture f;
	f.status.announce("Saved.");
	CHECK(read(f.status.live()) == "Saved.");
	CHECK(f.status.summary()->isHidden());

	f.status.report("That did not save.");
	CHECK(f.status.live()->text().empty());
	CHECK_FALSE(f.status.summary()->isHidden());
	CHECK(f.status.summary()->text().toUTF8() == "That did not save.");

	f.status.announce("Saved.");
	CHECK(f.status.summary()->isHidden());
	CHECK(read(f.status.live()) == "Saved.");
}

TEST_CASE("the same success twice is still a change to the live region", "[status_region]")
{
	// An autosave card has no Save button: its announcement is the only
	// confirmation, and identical text set twice sends the browser nothing.
	fixture f;
	f.status.announce("Saved.");
	const auto first = f.status.live()->text().toUTF8();
	f.status.announce("Saved.");
	const auto second = f.status.live()->text().toUTF8();
	f.status.announce("Saved.");
	const auto third = f.status.live()->text().toUTF8();

	CHECK(first != second);
	CHECK(second != third);
	CHECK(read(f.status.live()) == "Saved.");

	// A different message is set as it is.
	f.status.announce("Permissions saved.");
	CHECK(f.status.live()->text().toUTF8() == "Permissions saved.");
}
