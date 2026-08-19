#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/comment_thread.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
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

	Wt::WWidget* find_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		if(widget->hasStyleClass(style_class))
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_style_class(container->widget(i), style_class))
				{
					return found;
				}
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("a comment renders its author's display name as plain text", "[comment_thread]")
{
	// WText defaults to XHTML format; if setText() ran before
	// setTextFormat(Plain), the byline would be parsed and passed through
	// Wt's XSS filter while still in XHTML mode, silently dropping the
	// script tag from the STORED text, not merely the render. A dangerous
	// name is the only content that makes the two orderings observably
	// differ. Mirrors test_members_section.cpp's identical pin.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-name"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const std::string dangerous_name = "<script>alert(1)</script>Alice";
	const auto        author         = users.create_user("alice", dangerous_name, auth::role::student, 0);
	REQUIRE(author.has_value());

	const auto task_id = db.create_task(minimal_task("Wire the drivetrain"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "hello team", {}) != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	auto* const byline = dynamic_cast<Wt::WText*>(find_by_style_class(&thread, "comment-byline"));
	REQUIRE(byline != nullptr);
	CHECK(byline->text().toUTF8().find("<script>") != std::string::npos);
}

TEST_CASE("a markdown link in a body renders as an anchor", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-link"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "See [the model](https://grabcad.com/model).", {}) != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	const auto html = render(thread);
	CHECK(html.find("href=\"https://grabcad.com/model\"") != std::string::npos);
}

TEST_CASE("raw HTML in a body does not render as markup", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-raw-html"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "<script>alert(1)</script>", {}) != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	const auto html = render(thread);
	CHECK(html.find("<script>") == std::string::npos);
}

TEST_CASE("the Mentioned line lists resolved names", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-mentions"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(author.has_value());
	const auto mentioned = users.create_user("ben", "Ben Okoro", auth::role::student, 0);
	REQUIRE(mentioned.has_value());

	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const std::vector<tasks::roster_entry> roster{{mentioned->user_id, "Ben Okoro"}};
	REQUIRE(db.post_comment(task_id, author->user_id, "@Ben Okoro can you check this?", roster) != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	auto* const mentions_text = dynamic_cast<Wt::WText*>(find_by_style_class(&thread, "comment-mentions"));
	REQUIRE(mentions_text != nullptr);
	CHECK(mentions_text->text().toUTF8() == "Mentioned: Ben Okoro");
}

TEST_CASE("the Mentioned line is absent when nothing resolved", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-no-mentions"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	// A typo'd mention that resolves to nobody: an empty roster means
	// parse_mentions cannot match "@Nobody Here" to any account.
	REQUIRE(db.post_comment(task_id, author->user_id, "@Nobody Here, thoughts?", {}) != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	CHECK(find_by_style_class(&thread, "comment-mentions") == nullptr);
}

TEST_CASE("a mention of a removed account renders as 'a removed member'", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-removed-mention"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, admin->user_id);
	REQUIRE(author.has_value());
	const auto mentioned = users.create_user("ben", "Ben Okoro", auth::role::student, admin->user_id);
	REQUIRE(mentioned.has_value());

	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	const std::vector<tasks::roster_entry> roster{{mentioned->user_id, "Ben Okoro"}};
	REQUIRE(db.post_comment(task_id, author->user_id, "@Ben Okoro can you check this?", roster) != 0);

	REQUIRE(users.remove_user(mentioned->user_id, admin->user_id) == auth::admin_error::none);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                             auth::capabilities_for(auth::role::coach), admin->user_id, users};

	auto* const mentions_text = dynamic_cast<Wt::WText*>(find_by_style_class(&thread, "comment-mentions"));
	REQUIRE(mentions_text != nullptr);
	CHECK(mentions_text->text().toUTF8() == "Mentioned: a removed member");
}

TEST_CASE("a deleted comment keeps its place and loses its controls", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-deleted"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "oops, ignore this", {});
	REQUIRE(comment_id != 0);
	REQUIRE(db.delete_comment(comment_id, author->user_id));

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	// The row is still in the list...
	REQUIRE(find_by_id(&thread, "comment-" + std::to_string(comment_id)) != nullptr);
	// ...but its controls are gone, even though the author is the viewer
	// and would otherwise see them.
	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)) == nullptr);
	CHECK(find_by_id(&thread, "comment-delete-" + std::to_string(comment_id)) == nullptr);

	const auto html = render(thread);
	CHECK(html.find("Comment deleted") != std::string::npos);
	CHECK(html.find("oops, ignore this") == std::string::npos);
}

TEST_CASE("a member sees Edit only on their own comment", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-own-edit"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto alice = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(alice.has_value());
	const auto bob = users.create_user("bob", "Bob Diaz", auth::role::student, 0);
	REQUIRE(bob.has_value());

	const auto task_id       = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto alice_comment = db.post_comment(task_id, alice->user_id, "alice's note", {});
	const auto bob_comment   = db.post_comment(task_id, bob->user_id, "bob's note", {});
	REQUIRE(alice_comment != 0);
	REQUIRE(bob_comment != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), alice->user_id, users};

	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(alice_comment)) != nullptr);
	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(bob_comment)) == nullptr);
}

TEST_CASE("a manage_tasks holder sees Edit on every comment", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-coach-edit"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto coach = users.create_user("coach", "Coach Rivera", auth::role::coach, 0);
	REQUIRE(coach.has_value());
	const auto alice = users.create_user("alice", "Alice Nguyen", auth::role::student, coach->user_id);
	REQUIRE(alice.has_value());
	const auto bob = users.create_user("bob", "Bob Diaz", auth::role::student, coach->user_id);
	REQUIRE(bob.has_value());

	const auto task_id       = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto alice_comment = db.post_comment(task_id, alice->user_id, "alice's note", {});
	const auto bob_comment   = db.post_comment(task_id, bob->user_id, "bob's note", {});
	REQUIRE(alice_comment != 0);
	REQUIRE(bob_comment != 0);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                             auth::capabilities_for(auth::role::coach), coach->user_id, users};

	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(alice_comment)) != nullptr);
	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(bob_comment)) != nullptr);
}

TEST_CASE("posting refreshes the thread and clears the form", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-post"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, 0);
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db, task_id,
	                             tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                             auth::capabilities_for(auth::role::student), author->user_id, users};

	REQUIRE(db.comments_for(task_id).empty());

	auto* const input = dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"));
	REQUIRE(input != nullptr);
	input->setText("Freshly posted");

	auto* const post_button = dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-post"));
	REQUIRE(post_button != nullptr);
	post_button->clicked().emit(Wt::WMouseEvent{});

	const auto comments = db.comments_for(task_id);
	REQUIRE(comments.size() == 1);
	CHECK(comments.front().body == "Freshly posted");

	// The list rebuilt around the new comment...
	CHECK(find_by_style_class(&thread, "comment-body") != nullptr);

	// ...and the form's textarea is a fresh, empty control, not the same
	// one still holding what was typed.
	auto* const input_after = dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"));
	REQUIRE(input_after != nullptr);
	CHECK(input_after->text().toUTF8().empty());
}
