#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <vector>

#include "widgets/member_area_focus.hpp"

// Where the focus goes when northtown_app's header controls leave the page
// under it: the decisions populate_member_area and the mail icon's
// focus_away make, without the app.

TEST_CASE("the mail icon hiding sends the focus to the bell when it is shown, else to the heading",
          "[member_area][focus]")
{
	CHECK(ui::focus_after_mail_hides(true) == ui::focus_target{"notification-toggle"});
	CHECK(ui::focus_after_mail_hides(false) == ui::focus_target{});
}

TEST_CASE("the control holding the focus is found by its own id or anything inside it", "[member_area][focus]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	auto* const area  = app.root()->addNew<Wt::WContainerWidget>();
	auto* const tasks = area->addNew<Wt::WAnchor>();
	tasks->setId("member-tasks");
	auto* const mail   = area->addNew<Wt::WContainerWidget>();
	auto* const toggle = mail->addNew<Wt::WPushButton>("Mail");
	toggle->setId("mail-toggle");
	auto* const row = mail->addNew<Wt::WContainerWidget>()->addNew<Wt::WAnchor>();
	row->setId("mail-row-1");
	auto* const elsewhere = app.root()->addNew<Wt::WPushButton>("Save");
	elsewhere->setId("save");

	const std::vector<ui::header_control> controls{{"member-tasks", tasks}, {"mail-toggle", mail}};

	CHECK(ui::control_holding("member-tasks", controls) == std::optional<std::string>{"member-tasks"});
	CHECK(ui::control_holding("mail-toggle", controls) == std::optional<std::string>{"mail-toggle"});
	// A row of the open panel belongs to the icon whose panel it is.
	CHECK(ui::control_holding("mail-row-1", controls) == std::optional<std::string>{"mail-toggle"});
	// Focus outside the area, or none reported: nobody's.
	CHECK_FALSE(ui::control_holding("save", controls).has_value());
	CHECK_FALSE(ui::control_holding("", controls).has_value());
	CHECK_FALSE(ui::control_holding("no-such-element", controls).has_value());
}

TEST_CASE("after a rebuild the focus goes to the same control when it is shown, else to the heading",
          "[member_area][focus]")
{
	const std::vector<std::string> mentor_header{"member-tasks", "notification-toggle"};

	// Focus was elsewhere: nothing moves.
	CHECK_FALSE(ui::focus_after_rebuild(std::nullopt, mentor_header).has_value());

	// A coach demoted to mentor keeps Tasks and the bell.
	CHECK(ui::focus_after_rebuild(std::string{"member-tasks"}, mentor_header) ==
	      std::optional<ui::focus_target>{ui::focus_target{"member-tasks"}});
	CHECK(ui::focus_after_rebuild(std::string{"notification-toggle"}, mentor_header) ==
	      std::optional<ui::focus_target>{ui::focus_target{"notification-toggle"}});

	// But loses Admin: the heading.
	CHECK(ui::focus_after_rebuild(std::string{"member-admin"}, mentor_header) ==
	      std::optional<ui::focus_target>{ui::focus_target{}});
	// (The mail icon follows its own rule: see the next case.)

	// Signed out: an empty header, so the heading.
	CHECK(ui::focus_after_rebuild(std::string{"notification-toggle"}, {}) ==
	      std::optional<ui::focus_target>{ui::focus_target{}});
}

TEST_CASE("a rebuild that drops the mail icon under the focus follows the icon's own rule", "[member_area][focus]")
{
	// The bell beside it when shown, as focus_after_mail_hides says.
	const std::vector<std::string> with_bell{"member-tasks", "notification-toggle"};
	CHECK(ui::focus_after_rebuild(std::string{"mail-toggle"}, with_bell) ==
	      std::optional<ui::focus_target>{ui::focus_after_mail_hides(true)});

	// No bell: the heading.
	const std::vector<std::string> no_bell{"member-admin"};
	CHECK(ui::focus_after_rebuild(std::string{"mail-toggle"}, no_bell) ==
	      std::optional<ui::focus_target>{ui::focus_after_mail_hides(false)});

	// Still shown: the icon itself.
	const std::vector<std::string> with_mail{"mail-toggle", "notification-toggle"};
	CHECK(ui::focus_after_rebuild(std::string{"mail-toggle"}, with_mail) ==
	      std::optional<ui::focus_target>{ui::focus_target{"mail-toggle"}});
}


TEST_CASE("the Documents link keeps the focus through a rebuild, for every signed-in role", "[member_area][focus]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	auto* const area      = app.root()->addNew<Wt::WContainerWidget>();
	auto* const documents = area->addNew<Wt::WAnchor>();
	documents->setId("member-documents");
	const std::vector<ui::header_control> controls{{"member-documents", documents}};

	CHECK(ui::control_holding("member-documents", controls) == std::optional<std::string>{"member-documents"});

	// A coach demoted to parent keeps Documents, their only link now, and
	// the bell, which every signed-in role has (document highlights).
	const std::vector<std::string> parent_header{"member-documents", "notification-toggle"};
	CHECK(ui::focus_after_rebuild(std::string{"member-documents"}, parent_header) ==
	      std::optional<ui::focus_target>{ui::focus_target{"member-documents"}});
	// The focus on the bell stays on the parent's bell.
	CHECK(ui::focus_after_rebuild(std::string{"notification-toggle"}, parent_header) ==
	      std::optional<ui::focus_target>{ui::focus_target{"notification-toggle"}});
	// Signed out, it goes: the heading.
	CHECK(ui::focus_after_rebuild(std::string{"member-documents"}, {}) ==
	      std::optional<ui::focus_target>{ui::focus_target{}});
}
