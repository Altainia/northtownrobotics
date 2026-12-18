#include <unistd.h>

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WFileUpload.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "auth/display_name.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "png_fixtures.hpp"
#include "vips_fixtures.hpp"
#include "tasks/activity_feed.hpp"
#include "tasks/attachment_guard.hpp"
#include "tasks/comment_thread.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
#include "request_limit_guard.hpp"
#include "md_toolbar_check.hpp"

namespace
{
	// A real, per-test scratch directory for the attachment store
	// (<media_dir>/tasks/...), removed on both construction and
	// destruction — mirrors temp_db's own discipline (tasks_test_fixture.hpp)
	// and test_attachment_resource.cpp's sandbox.
	class temp_media_dir
	{
	public:
		explicit temp_media_dir(const std::string& stem):
		  m_path{std::filesystem::temp_directory_path() /
		         ("ntr-comment-thread-" + std::to_string(::getpid()) + "-" + stem)}
		{
			std::filesystem::remove_all(m_path);
		}
		~temp_media_dir() { std::filesystem::remove_all(m_path); }

		temp_media_dir(const temp_media_dir&)            = delete;
		temp_media_dir& operator=(const temp_media_dir&) = delete;

		const std::filesystem::path& path() const { return m_path; }

	private:
		std::filesystem::path m_path;
	};

	// A board with one coach, one live task, and a real media directory:
	// what every remove_attachment test below needs before it can take
	// anything down. A struct rather than the same six lines per case,
	// because a takedown test's subject is what happens to the row and the
	// file, not the setup.
	//
	// One temp_db stem shared by every case that uses it, which is safe for
	// the same reason temp_db exists: it removes the file on construction
	// as well as destruction, and Catch2 runs these sequentially, so no two
	// fixtures are ever alive at once.
	struct removal_fixture
	{
		temp_db        file{"task-db-attachment-removal"};
		tasks::task_db db{file.path()};
		auth::user_db  users{file.path()};
		temp_media_dir media{"removal"};

		long long coach_id{0};
		long long task_a{0};

		removal_fixture()
		{
			const auto coach = users.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system());
			REQUIRE(coach.has_value());
			coach_id = coach->user_id;
			task_a   = db.create_task(minimal_task("Rebuild the intake"), coach_id);
			REQUIRE(task_a != 0);
		}

		// Adds the row AND writes the file exactly where comment_thread's
		// store_attachment writes it: <media_dir>/tasks/<id>.<kind>. Both
		// halves matter here -- a takedown that removed only one of them is
		// the failure these tests exist to catch.
		long long attach_with_file(long long task_id, const std::string& display_name)
		{
			const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", display_name};
			const auto                       id = db.add_attachment(task_id, coach_id, accepted, "");
			REQUIRE(id != 0);

			std::filesystem::create_directories(media.path() / "tasks");
			{
				std::ofstream out{media.path() / "tasks" / (std::to_string(id) + ".jpeg"), std::ios::binary};
				out << "fake-jpeg-bytes";
			}
			return id;
		}
	};

	std::size_t count_occurrences(const std::string& haystack, const std::string& needle)
	{
		std::size_t count = 0;
		std::size_t pos   = 0;
		while((pos = haystack.find(needle, pos)) != std::string::npos)
		{
			++count;
			pos += needle.size();
		}
		return count;
	}

	// The smallest CRC-correct PNG, built from png_fixtures.hpp's shared
	// builder — matches test_attachment_guard.cpp's own valid_png_with_exif,
	// minus the eXIf chunk this file has no use for. Needed here (rather
	// than a plain string of fake bytes) because accept_attachment sniffs by
	// magic bytes, not by filename: the upload-form tests that must exercise
	// a REAL image (as opposed to seeding a row directly through
	// task_db::add_attachment) need bytes that actually pass that sniff.
	std::string valid_png()
	{
		return vips_fixtures::make_png(2, 2);
	}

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
	const auto author = users.create_user("alice", dangerous_name, auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());

	const auto task_id = db.create_task(minimal_task("Wire the drivetrain"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "hello team", {}) != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const byline = dynamic_cast<Wt::WText*>(find_by_style_class(&thread, "activity-who"));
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

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "See [the model](https://grabcad.com/model).", {}) != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	const auto html = render(thread);
	CHECK(html.find("href=\"https://grabcad.com/model\"") != std::string::npos);
}

TEST_CASE("the comment box and a comment's edit form have the Markdown toolbar", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-toolbar"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "First **draft**.", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};
	test_support::check_md_toolbar(render(thread), "comment-body", "comment-body");

	auto* const edit =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)));
	REQUIRE(edit != nullptr);
	edit->clicked().emit(Wt::WMouseEvent{});
	const auto input = "comment-edit-input-" + std::to_string(comment_id);
	test_support::check_md_toolbar(render(thread), input, input);
}

TEST_CASE("the roster attribute holds display names only, no usernames, without the viewer",
          "[comment_thread][mention_roster]")
{
	// What mention_suggest.js offers: the board's display names (the same
	// roster a posted comment is parsed against), never a username, never
	// the viewer's own name, and nobody without use_task_board (a parent).
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-roster"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto alice = users.create_user("alice_login", "Alice Nguyen", auth::role::student, auth::actor::system());
	const auto alex  = users.create_user("asmith_login", "Alex Smith", auth::role::student, auth::actor::system());
	const auto alexs =
	  users.create_user("asmithers_login", "Alex Smithers", auth::role::mentor, auth::actor::system());
	const auto pat = users.create_user("pat_login", "Pat Parent", auth::role::parent, auth::actor::system());
	REQUIRE((alice.has_value() && alex.has_value() && alexs.has_value() && pat.has_value()));
	const auto task_id    = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto comment_id = db.post_comment(task_id, alice->user_id, "note", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             alice->user_id,
	                             users,
	                             std::filesystem::path{}};

	const auto check_roster = [&](const std::string& id) {
		INFO("field " << id);
		auto* const field = dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, id));
		REQUIRE(field != nullptr);
		const auto roster = field->attributeValue("data-mention-roster").toUTF8();
		CHECK(roster == R"(["Alex Smith","Alex Smithers"])");
		CHECK(roster.find("_login") == std::string::npos);
		CHECK(roster.find("Alice Nguyen") == std::string::npos);
		CHECK(roster.find("Pat Parent") == std::string::npos);
	};
	check_roster("comment-body");

	auto* const edit =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)));
	REQUIRE(edit != nullptr);
	edit->clicked().emit(Wt::WMouseEvent{});
	check_roster("comment-edit-input-" + std::to_string(comment_id));
}

TEST_CASE("raw HTML in a body does not render as markup", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-raw-html"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "<script>alert(1)</script>", {}) != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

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

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto mentioned = users.create_user("ben", "Ben Okoro", auth::role::student, auth::actor::system());
	REQUIRE(mentioned.has_value());

	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const std::vector<tasks::roster_entry> roster{{mentioned->user_id, "Ben Okoro"}};
	REQUIRE(db.post_comment(task_id, author->user_id, "@Ben Okoro can you check this?", roster) != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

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

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	// A typo'd mention that resolves to nobody: an empty roster means
	// parse_mentions cannot match "@Nobody Here" to any account.
	REQUIRE(db.post_comment(task_id, author->user_id, "@Nobody Here, thoughts?", {}) != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	CHECK(find_by_style_class(&thread, "comment-mentions") == nullptr);
}

TEST_CASE("a mention of a removed account renders as 'a removed member'", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-removed-mention"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto author =
	  users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(author.has_value());
	const auto mentioned =
	  users.create_user("ben", "Ben Okoro", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(mentioned.has_value());

	const auto                             task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	const std::vector<tasks::roster_entry> roster{{mentioned->user_id, "Ben Okoro"}};
	REQUIRE(db.post_comment(task_id, author->user_id, "@Ben Okoro can you check this?", roster) != 0);

	REQUIRE(users.remove_user(mentioned->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             admin->user_id,
	                             users,
	                             std::filesystem::path{}};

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

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "oops, ignore this", {});
	REQUIRE(comment_id != 0);
	REQUIRE(db.delete_comment(comment_id, author->user_id, {}));

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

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

	const auto alice = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(alice.has_value());
	const auto bob = users.create_user("bob", "Bob Diaz", auth::role::student, auth::actor::system());
	REQUIRE(bob.has_value());

	const auto task_id       = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto alice_comment = db.post_comment(task_id, alice->user_id, "alice's note", {});
	const auto bob_comment   = db.post_comment(task_id, bob->user_id, "bob's note", {});
	REQUIRE(alice_comment != 0);
	REQUIRE(bob_comment != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             alice->user_id,
	                             users,
	                             std::filesystem::path{}};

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

	const auto coach = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto alice =
	  users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::user(coach->user_id));
	REQUIRE(alice.has_value());
	const auto bob = users.create_user("bob", "Bob Diaz", auth::role::student, auth::actor::user(coach->user_id));
	REQUIRE(bob.has_value());

	const auto task_id       = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto alice_comment = db.post_comment(task_id, alice->user_id, "alice's note", {});
	const auto bob_comment   = db.post_comment(task_id, bob->user_id, "bob's note", {});
	REQUIRE(alice_comment != 0);
	REQUIRE(bob_comment != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             coach->user_id,
	                             users,
	                             std::filesystem::path{}};

	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(alice_comment)) != nullptr);
	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(bob_comment)) != nullptr);
}

TEST_CASE("the attach form puts the file before Alt text", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attach-order"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const form = dynamic_cast<Wt::WContainerWidget*>(find_by_style_class(&thread, "attachment-form"));
	REQUIRE(form != nullptr);
	// The index of the fieldset's child that holds `id`.
	const auto position = [form](const std::string& id) {
		for(int i = 0; i < form->count(); ++i)
		{
			if(find_by_id(form->widget(i), id) != nullptr)
			{
				return i;
			}
		}
		return -1;
	};
	const auto file_at = position("attachment-file");
	const auto alt_at  = position("attachment-alt");
	REQUIRE(file_at >= 0);
	REQUIRE(alt_at >= 0);
	// The file is chosen first; its alt text describes what was chosen.
	CHECK(file_at < alt_at);
}

TEST_CASE("posting refreshes the thread and clears the form", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-post"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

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

TEST_CASE("submitting a blank comment shows an error and posts nothing", "[comment_thread]")
{
	// A form that swallows a failed submission with no explanation is
	// worse than one that visibly refuses — task_editor::save() sets a
	// field error for the identical "nothing typed" case, and this is the
	// same shape of failure for the comment form.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-blank"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	// The textarea starts empty; pressing Post with nothing typed is the
	// blank-submission case.
	auto* const post_button = dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-post"));
	REQUIRE(post_button != nullptr);
	post_button->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.comments_for(task_id).empty());

	auto* const error = dynamic_cast<Wt::WText*>(find_by_id(&thread, "comment-body-error"));
	REQUIRE(error != nullptr);
	CHECK(error->text().toUTF8() == "A comment can't be empty.");
}

TEST_CASE("clicking Save writes the edited body for an authorised actor", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-save-click"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "original text", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const edit_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)));
	REQUIRE(edit_button != nullptr);
	edit_button->clicked().emit(Wt::WMouseEvent{});

	auto* const edit_input =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(edit_input != nullptr);
	edit_input->setText("edited text");

	auto* const save_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-save-" + std::to_string(comment_id)));
	REQUIRE(save_button != nullptr);
	save_button->clicked().emit(Wt::WMouseEvent{});

	const auto comments = db.comments_for(task_id);
	REQUIRE(comments.size() == 1);
	CHECK(comments.front().body == "edited text");
}

TEST_CASE("a stale Save keeps the edit form open with what was typed, and says why", "[comment_thread]")
{
	// The failure Important #4 refuses to ship: a member has the edit form
	// open (it captured today's version when it was built), someone else
	// saves an edit first, and THEN this member clicks Save. The old code
	// discarded edit_comment's std::expected entirely -- the typed text
	// vanished with no message, indistinguishable from having been
	// overwritten. Constructing the race directly (rather than a second,
	// concurrent comment_thread) is legitimate here: what matters is that
	// perform_edit is handed a version the form captured earlier, not one
	// re-read at the moment of the click -- see build_edit_form's own
	// comment on expected_version.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-stale-save"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto other = users.create_user("bob", "Bob Diaz", auth::role::coach, auth::actor::system());
	REQUIRE(other.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "original text", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const edit_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)));
	REQUIRE(edit_button != nullptr);
	edit_button->clicked().emit(Wt::WMouseEvent{});

	// Someone else's edit lands first, on the version the form above just
	// captured -- exactly the race the "form sat open" scenario produces.
	const auto loaded = db.comments_for(task_id).front();
	REQUIRE(db.edit_comment(comment_id, "bob got here first", loaded.version, other->user_id, {}).has_value());

	auto* const edit_input =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(edit_input != nullptr);
	edit_input->setText("alice's own change, still unsaved");

	auto* const save_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-save-" + std::to_string(comment_id)));
	REQUIRE(save_button != nullptr);
	save_button->clicked().emit(Wt::WMouseEvent{});

	// Nothing alice typed overwrote bob's edit.
	CHECK(db.comments_for(task_id).front().body == "bob got here first");

	// The edit form is still open, still showing what alice typed --
	// not bob's version, not the blank field a fresh open would show.
	auto* const reopened_input =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(reopened_input != nullptr);
	CHECK(reopened_input->text().toUTF8() == "alice's own change, still unsaved");

	// And it says why, in the field's own error element.
	auto* const error =
	  dynamic_cast<Wt::WText*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id) + "-error"));
	REQUIRE(error != nullptr);
	CHECK_FALSE(error->text().toUTF8().empty());
}

TEST_CASE("saving a blank comment edit keeps the form open with what was typed", "[comment_thread]")
{
	// The same recovery, for the OTHER silent-discard case the write-time
	// guard already refuses but this widget used to say nothing about:
	// blanking a comment's body during an edit.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-blank-save"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "original text", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const edit_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)));
	REQUIRE(edit_button != nullptr);
	edit_button->clicked().emit(Wt::WMouseEvent{});

	auto* const edit_input =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(edit_input != nullptr);
	edit_input->setText("   \n\t ");

	auto* const save_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-save-" + std::to_string(comment_id)));
	REQUIRE(save_button != nullptr);
	save_button->clicked().emit(Wt::WMouseEvent{});

	// The stored body is untouched.
	CHECK(db.comments_for(task_id).front().body == "original text");

	// The form is still open, still showing (whitespace-only) what alice
	// typed, with the same "can't be empty" message post() already gives
	// a blank NEW comment.
	auto* const reopened_input =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(reopened_input != nullptr);
	CHECK(reopened_input->text().toUTF8() == "   \n\t ");

	auto* const error =
	  dynamic_cast<Wt::WText*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id) + "-error"));
	REQUIRE(error != nullptr);
	CHECK(error->text().toUTF8() == "A comment can't be empty.");
}

TEST_CASE("clicking Delete soft-deletes the comment for an authorised actor", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-delete-click"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "original text", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const delete_button =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-" + std::to_string(comment_id)));
	REQUIRE(delete_button != nullptr);
	delete_button->clicked().emit(Wt::WMouseEvent{});
	// Delete asks first; the confirmation's own button deletes.
	CHECK_FALSE(db.comments_for(task_id).front().is_deleted);
	auto* const confirm = dynamic_cast<Wt::WPushButton*>(
	  find_by_id(&thread, "comment-delete-confirm-" + std::to_string(comment_id) + "-action"));
	REQUIRE(confirm != nullptr);
	confirm->clicked().emit(Wt::WMouseEvent{});

	const auto comments = db.comments_for(task_id);
	REQUIRE(comments.size() == 1);
	CHECK(comments.front().is_deleted);
	CHECK(comments.front().body.empty());
}

TEST_CASE("the write-time guard, not just the render-time one, refuses an unauthorised edit and delete",
          "[comment_thread]")
{
	// Bob is neither the author nor a manage_tasks holder, so render-time
	// already refuses him a button — "a member sees Edit only on their own
	// comment" pins that separately. perform_edit_for_test/
	// perform_delete_for_test reach the EXACT SAME private path a real
	// click runs (they call perform_edit/perform_delete directly, nothing
	// more), bypassing only the absent button — not the guard inside it —
	// which is what proves the refusal happens at write time rather than
	// merely being a control the render never handed him.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-write-guard"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto alice = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(alice.has_value());
	const auto bob = users.create_user("bob", "Bob Diaz", auth::role::student, auth::actor::system());
	REQUIRE(bob.has_value());

	const auto task_id    = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto comment_id = db.post_comment(task_id, alice->user_id, "alice's note", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             bob->user_id,
	                             users,
	                             std::filesystem::path{}};

	REQUIRE(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)) == nullptr);
	REQUIRE(find_by_id(&thread, "comment-delete-" + std::to_string(comment_id)) == nullptr);

	thread.perform_edit_for_test(comment_id, "bob's malicious edit");
	thread.perform_delete_for_test(comment_id);

	const auto comments = db.comments_for(task_id);
	REQUIRE(comments.size() == 1);
	CHECK(comments.front().body == "alice's note");
	CHECK_FALSE(comments.front().is_deleted);
}

TEST_CASE("a comment edit mentions only accounts that hold use_task_board now", "[comment_thread][edit_mentions]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-edit-mentions"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto alice = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	const auto bob   = users.create_user("bob", "Bob Diaz", auth::role::student, auth::actor::system());
	const auto pat   = users.create_user("pat", "Pat Parent", auth::role::parent, auth::actor::system());
	REQUIRE((alice.has_value() && bob.has_value() && pat.has_value()));

	const auto task_id    = db.create_task(minimal_task("Order parts"), alice->user_id);
	const auto comment_id = db.post_comment(task_id, alice->user_id, "note", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             alice->user_id,
	                             users,
	                             std::filesystem::path{}};

	thread.perform_edit_for_test(comment_id, "note for @Bob Diaz and @Pat Parent");

	CHECK(db.mentioned_in(comment_id) == std::vector<long long>{bob->user_id});
	CHECK(db.notifications_for(bob->user_id, true, 0, 0).size() == 1);
	CHECK(db.notifications_for(pat->user_id, true, 0, 0).empty());
}

TEST_CASE("a coach editing a member's comment tells the member once, even when it mentions them",
          "[comment_thread][edit_mentions]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-edit-author"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto coach   = users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
	const auto student = users.create_user("sam", "Sam Lee", auth::role::student, auth::actor::system());
	REQUIRE((coach.has_value() && student.has_value()));

	const auto task_id    = db.create_task(minimal_task("Order parts"), coach->user_id);
	const auto comment_id = db.post_comment(task_id, student->user_id, "note", {});
	REQUIRE(comment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             coach->user_id,
	                             users,
	                             std::filesystem::path{}};
	thread.perform_edit_for_test(comment_id, "note, cc @Sam Lee");

	const auto rows = db.notifications_for(student->user_id, true, 0, 0);
	REQUIRE(rows.size() == 1);
	CHECK(rows.front().kind == "comment_edited");
	CHECK(rows.front().actor_id == coach->user_id);
}

// ── Task 15: attachments on the thread, and the alt rule ───────────────────

// ── task_db: add_attachment / attachments_for / delete_attachment ─────────

TEST_CASE("add_attachment stores a row that attachments_for returns", "[task_db][attachment]")
{
	temp_db        file{"task-db-attachment-add"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"pdf", "fake-pdf-bytes", "drawing.pdf"};
	const auto id = db.add_attachment(task_id, author->user_id, accepted, "The exploded assembly drawing");
	REQUIRE(id != 0);

	const auto attachments = db.attachments_for(task_id);
	REQUIRE(attachments.size() == 1);
	CHECK(attachments.front().id == id);
	CHECK(attachments.front().task_id == task_id);
	CHECK(attachments.front().uploader_id == author->user_id);
	CHECK(attachments.front().display_name == "drawing.pdf");
	CHECK(attachments.front().kind == "pdf");
	CHECK(attachments.front().byte_size == static_cast<long long>(accepted.bytes.size()));
	CHECK(attachments.front().alt_text == "The exploded assembly drawing");
	CHECK(attachments.front().stored_name == std::to_string(id) + ".pdf");
	CHECK_FALSE(attachments.front().is_image());
}

TEST_CASE("add_attachment's alt_text may be empty, deliberately", "[task_db][attachment]")
{
	temp_db        file{"task-db-attachment-empty-alt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", "photo.jpg"};
	const auto                       id = db.add_attachment(task_id, author->user_id, accepted, "");
	REQUIRE(id != 0);

	const auto attachments = db.attachments_for(task_id);
	REQUIRE(attachments.size() == 1);
	CHECK(attachments.front().alt_text.empty());
	CHECK(attachments.front().is_image());
}

TEST_CASE("add_attachment returns 0 when the task does not exist", "[task_db][attachment]")
{
	temp_db        file{"task-db-attachment-no-task"};
	tasks::task_db db{file.path()};

	const tasks::accepted_attachment accepted{"pdf", "bytes", "drawing.pdf"};
	CHECK(db.add_attachment(999, 1, accepted, "") == 0);
}

TEST_CASE("attachments_for returns every attachment on the task, oldest first", "[task_db][attachment]")
{
	temp_db        file{"task-db-attachment-order"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment first{"pdf", "one", "first.pdf"};
	const tasks::accepted_attachment second{"csv", "two", "second.csv"};
	const auto                       first_id  = db.add_attachment(task_id, author->user_id, first, "");
	const auto                       second_id = db.add_attachment(task_id, author->user_id, second, "");
	REQUIRE(first_id != 0);
	REQUIRE(second_id != 0);

	const auto attachments = db.attachments_for(task_id);
	REQUIRE(attachments.size() == 2);
	CHECK(attachments.front().id == first_id);
	CHECK(attachments.back().id == second_id);
}

// ── task_db: all_attachments (board-wide review query) ────────────────────
//
// NEWEST first -- the opposite of attachments_for's oldest-first, which
// matches a comment thread's reading order. A review screen wants the most
// recently uploaded photograph at the top.

TEST_CASE("an empty board has no attachments to review", "[task_db][attachment_review]")
{
	temp_db        file{"task-db-attachment-review-empty"};
	tasks::task_db db{file.path()};

	CHECK(db.all_attachments().empty());
}

TEST_CASE("every attachment on the board is listed, newest first", "[task_db][attachment_review]")
{
	temp_db        file{"task-db-attachment-review-order"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_a = db.create_task(minimal_task("Rebuild the intake"), author->user_id);
	const auto task_b = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment old_photo{"jpeg", "one", "old.jpg"};
	const tasks::accepted_attachment new_photo{"jpeg", "two", "new.jpg"};
	const auto                       first  = db.add_attachment(task_a, author->user_id, old_photo, "");
	const auto                       second = db.add_attachment(task_b, author->user_id, new_photo, "");
	REQUIRE(first != 0);
	REQUIRE(second != 0);

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 2);
	CHECK(all[0].id == second);
	CHECK(all[1].id == first);
}

TEST_CASE("an attachment carries its task's title", "[task_db][attachment_review]")
{
	// The whole point of the screen: a reviewer must be able to tell which
	// task a photograph belongs to without opening it.
	temp_db        file{"task-db-attachment-review-title"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_a = db.create_task(minimal_task("Rebuild the intake"), author->user_id);

	const tasks::accepted_attachment photo{"jpeg", "bytes", "photo.jpg"};
	REQUIRE(db.add_attachment(task_a, author->user_id, photo, "") != 0);

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].task_id == task_a);
	CHECK(all[0].task_title == "Rebuild the intake");
}

TEST_CASE("attachments on ARCHIVED tasks are listed too", "[task_db][attachment_review]")
{
	// The single most important case in this file. Archived tasks are where
	// old photographs accumulate, and a takedown request reaches for
	// exactly those. A review screen that hid them would be useless for its
	// own purpose.
	temp_db        file{"task-db-attachment-review-archived"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::coach, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_a = db.create_task(minimal_task("Rebuild the intake"), author->user_id);

	const tasks::accepted_attachment photo{"jpeg", "bytes", "photo.jpg"};
	REQUIRE(db.add_attachment(task_a, author->user_id, photo, "") != 0);
	REQUIRE(db.archive_task(task_a, db.find_task(task_a).value().version, author->user_id).has_value());

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].task_archived);
}

TEST_CASE("the archived flag distinguishes the two", "[task_db][attachment_review]")
{
	// Without this, a flag hardcoded to true or false passes the test
	// above.
	temp_db        file{"task-db-attachment-review-flag"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::coach, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_a = db.create_task(minimal_task("Rebuild the intake"), author->user_id);
	const auto task_b = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment archived_photo{"jpeg", "one", "archived.jpg"};
	const tasks::accepted_attachment live_photo{"jpeg", "two", "live.jpg"};
	REQUIRE(db.add_attachment(task_a, author->user_id, archived_photo, "") != 0);
	REQUIRE(db.add_attachment(task_b, author->user_id, live_photo, "") != 0);
	REQUIRE(db.archive_task(task_a, db.find_task(task_a).value().version, author->user_id).has_value());

	int archived = 0;
	int live     = 0;
	for(const auto& a: db.all_attachments())
	{
		a.task_archived ? ++archived : ++live;
	}
	CHECK(archived == 1);
	CHECK(live == 1);
}

TEST_CASE("alt text and filename come back verbatim", "[task_db][attachment_review]")
{
	// Both are person-identifying text a reviewer is reading the screen to
	// find. Silently trimming or normalising either would hide the thing
	// they are looking for.
	temp_db        file{"task-db-attachment-review-alt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_a = db.create_task(minimal_task("Rebuild the intake"), author->user_id);

	const tasks::accepted_attachment photo{"jpeg", "bytes", "ada at competition.jpg"};
	REQUIRE(db.add_attachment(task_a, author->user_id, photo, "Ada testing the intake") != 0);

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].display_name == "ada at competition.jpg");
	CHECK(all[0].alt_text == "Ada testing the intake");
}

TEST_CASE("an attachment with no alt text comes back with none", "[task_db][attachment_review]")
{
	// Allowed here, unlike the media manifest. The page has to render it.
	temp_db        file{"task-db-attachment-review-no-alt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_a = db.create_task(minimal_task("Rebuild the intake"), author->user_id);

	const tasks::accepted_attachment photo{"jpeg", "bytes", "photo.jpg"};
	REQUIRE(db.add_attachment(task_a, author->user_id, photo, "") != 0);

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].alt_text.empty());
}

TEST_CASE("delete_attachment removes the row, and refuses an unknown id", "[task_db][attachment]")
{
	temp_db        file{"task-db-attachment-delete"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", "photo.jpg"};
	const auto                       id = db.add_attachment(task_id, author->user_id, accepted, "");
	REQUIRE(id != 0);

	// An empty media_dir: this half of the test cares only about the row,
	// exactly as before this task's fix added the file-unlink half below —
	// delete_attachment must still work for a caller with nothing on disk
	// to clean up.
	CHECK(db.delete_attachment(id, author->user_id, std::filesystem::path{}));
	CHECK(db.attachments_for(task_id).empty());
	// Already gone, and an id that never existed: both refuse.
	CHECK_FALSE(db.delete_attachment(id, author->user_id, std::filesystem::path{}));
	CHECK_FALSE(db.delete_attachment(999999, author->user_id, std::filesystem::path{}));
}

TEST_CASE("delete_attachment unlinks the stored file, not only the row", "[task_db][attachment]")
{
	// The narrower bug inside Important #8: every rollback path in
	// comment_thread.cpp's store_attachment used to remove the file
	// itself, by hand, before calling delete_attachment — meaning
	// delete_attachment's OWN contract (per its old header comment,
	// "Deletes the ROW only") left the file leaked for any caller that
	// forgot, including any future one. This is delete_attachment's own
	// unlink, exercised directly against a real file on disk — not through
	// comment_thread, whose own two call sites already removed the file
	// themselves before this fix and so would never have shown this gap.
	temp_db        file{"task-db-attachment-delete-file"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"delete-unlink"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", "photo.jpg"};
	const auto                       id = db.add_attachment(task_id, author->user_id, accepted, "");
	REQUIRE(id != 0);

	// The stored file, written exactly the way comment_thread's
	// store_attachment writes it: <media_dir>/tasks/<id>.<kind>.
	std::filesystem::create_directories(media.path() / "tasks");
	const auto stored_path = media.path() / "tasks" / (std::to_string(id) + ".jpeg");
	{
		std::ofstream out{stored_path, std::ios::binary};
		out << "fake-jpeg-bytes";
	}
	REQUIRE(std::filesystem::exists(stored_path));

	CHECK(db.delete_attachment(id, author->user_id, media.path()));
	CHECK(db.attachments_for(task_id).empty());
	CHECK_FALSE(std::filesystem::exists(stored_path));
}

TEST_CASE("delete_attachment succeeds even when the stored file is already missing", "[task_db][attachment]")
{
	// "handle the file-already-missing case without throwing" — Important
	// #8's own wording. A row can outlive its file for reasons unrelated
	// to this method (a hand-run cleanup, a prior partial failure, disk
	// maintenance); the row is this method's real subject, and a missing
	// file must never make an otherwise-successful row deletion look like
	// it failed.
	temp_db        file{"task-db-attachment-delete-missing-file"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"delete-missing"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", "photo.jpg"};
	const auto                       id = db.add_attachment(task_id, author->user_id, accepted, "");
	REQUIRE(id != 0);

	// media/tasks/ itself does not even exist -- not just the file.
	REQUIRE_FALSE(std::filesystem::exists(media.path() / "tasks"));

	// The CHECK itself is the no-throw proof: an uncaught exception here
	// would fail this test with "unexpected exception," not merely make
	// the assertion false.
	CHECK(db.delete_attachment(id, author->user_id, media.path()));
	CHECK(db.attachments_for(task_id).empty());
}

// ── task_db: remove_attachment (the takedown) ─────────────────────────────
//
// A DIFFERENT entry point from delete_attachment above, not a replacement.
// delete_attachment is the mid-upload rollback path comment_thread.cpp
// calls twice: no actor decision to make, no reason to record, and a task
// that cannot be archived yet. remove_attachment is the deliberate act --
// it names an actor, records why on the task's timeline, and can be told
// to reach into an archived task.

TEST_CASE("removing an attachment deletes the row and the file", "[task_db][attachment_removal]")
{
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(std::filesystem::exists(f.media.path() / "tasks" / (std::to_string(id) + ".jpeg")));

	CHECK(f.db.remove_attachment(id, f.coach_id, "", /*allow_archived=*/false, f.media.path()).row_removed);

	CHECK(f.db.all_attachments().empty());
	// A takedown that left the bytes served at /attachment/<id>.<kind>
	// would not be a takedown. The row going is only half of it.
	CHECK_FALSE(std::filesystem::exists(f.media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

TEST_CASE("an archived task's attachment is refused without the opt-in", "[task_db][attachment_removal]")
{
	// The default stays what delete_attachment already does. Only a caller
	// that names the exception gets it.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(f.db.archive_task(f.task_a, f.db.find_task(f.task_a).value().version, f.coach_id).has_value());

	CHECK_FALSE(f.db.remove_attachment(id, f.coach_id, "", /*allow_archived=*/false, f.media.path()).row_removed);
	CHECK(f.db.all_attachments().size() == 1);
	CHECK(std::filesystem::exists(f.media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

TEST_CASE("an archived task's attachment IS removed with the opt-in", "[task_db][attachment_removal]")
{
	// The blocker this task exists to lift. A takedown request does not
	// care that a task was archived, and archived tasks are where the
	// oldest photographs live.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(f.db.archive_task(f.task_a, f.db.find_task(f.task_a).value().version, f.coach_id).has_value());

	CHECK(f.db.remove_attachment(id, f.coach_id, "", /*allow_archived=*/true, f.media.path()).row_removed);
	CHECK(f.db.all_attachments().empty());
	CHECK_FALSE(std::filesystem::exists(f.media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

TEST_CASE("a removal records an attachment_removed event on the task", "[task_db][attachment_removal]")
{
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(f.db.remove_attachment(id, f.coach_id, "", false, f.media.path()).row_removed);

	const auto events = f.db.events_for(f.task_a);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "attachment_removed");
	CHECK(events.back().actor_id == f.coach_id);
}

TEST_CASE("the filename is recorded, because the row is about to be gone", "[task_db][attachment_removal]")
{
	// After the removal there is nothing left naming what was taken down --
	// no soft delete, unlike a comment. The timeline entry is the only
	// record that the file ever existed.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "ada-at-competition.jpg");
	REQUIRE(f.db.remove_attachment(id, f.coach_id, "", false, f.media.path()).row_removed);

	const auto changes = f.db.events_for(f.task_a).back().changes;
	REQUIRE_FALSE(changes.empty());
	CHECK(changes[0].field_name == "attachment");
	CHECK(changes[0].old_value == "ada-at-competition.jpg");
}

TEST_CASE("a reason is recorded when given", "[task_db][attachment_removal]")
{
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(
	  f.db.remove_attachment(id, f.coach_id, "Parent asked us to remove it", false, f.media.path()).row_removed);

	bool found = false;
	for(const auto& c: f.db.events_for(f.task_a).back().changes)
	{
		found = found || (c.field_name == "reason" && c.new_value == "Parent asked us to remove it");
	}
	CHECK(found);
}

TEST_CASE("no reason row is written when none is given", "[task_db][attachment_removal]")
{
	// An empty reason row would read as "removed for no stated reason" in
	// the timeline, which is a different claim from saying nothing.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(f.db.remove_attachment(id, f.coach_id, "", false, f.media.path()).row_removed);

	for(const auto& c: f.db.events_for(f.task_a).back().changes)
	{
		CHECK(c.field_name != "reason");
	}
}

TEST_CASE("removing a missing attachment reports failure and records nothing", "[task_db][attachment_removal]")
{
	removal_fixture f;

	const auto before = f.db.events_for(f.task_a).size();
	CHECK_FALSE(f.db.remove_attachment(999999, f.coach_id, "why", false, f.media.path()).row_removed);
	CHECK(f.db.events_for(f.task_a).size() == before);
}

TEST_CASE("a REFUSED removal leaves no event behind either", "[task_db][attachment_removal]")
{
	// The other half of "records nothing": the refusal that happens on a
	// row that DOES exist, on a task that is archived and was not opted
	// into. The unknown-id case above returns before either the guard or
	// the write, so it cannot tell a guard that runs after the event write
	// from one that runs before it. This can: an implementation that
	// recorded the event first and refused second would leave the task's
	// timeline claiming a takedown that never happened, and there is no
	// undo to correct it with.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(f.db.archive_task(f.task_a, f.db.find_task(f.task_a).value().version, f.coach_id).has_value());

	const auto before = f.db.events_for(f.task_a).size();
	CHECK_FALSE(f.db.remove_attachment(id, f.coach_id, "Parent asked", false, f.media.path()).row_removed);
	CHECK(f.db.events_for(f.task_a).size() == before);
	for(const auto& e: f.db.events_for(f.task_a))
	{
		CHECK(e.event_type != "attachment_removed");
	}
}

TEST_CASE("a whitespace-only reason is no reason at all", "[task_db][attachment_removal]")
{
	// is_blank, not empty. "   " is a reason nobody gave, and a reason row
	// holding spaces renders as "Reason:" followed by nothing -- the same
	// "removed for no stated reason" claim the empty-string case exists to
	// avoid. The check lives in the store because remove_attachment is what
	// decides whether the row exists at all.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	REQUIRE(f.db.remove_attachment(id, f.coach_id, "   \t  ", false, f.media.path()).row_removed);

	for(const auto& c: f.db.events_for(f.task_a).back().changes)
	{
		CHECK(c.field_name != "reason");
	}
}

TEST_CASE("a removal is ONE transaction, so the row and its event are one fact", "[task_db][attachment_removal]")
{
	// The atomicity gate. Everything else in this file is blind to WHERE
	// the commit falls: move the event write from just before t.commit() to
	// just after it, into a transaction of its own, and every other case
	// here still passes -- the removal happens, the event is there, the
	// file is gone. What changes is that they stop being one fact. In that
	// window the row is durably deleted and the only surviving record of
	// what was taken down has not been written, and there is no soft delete
	// to recover it from: this is the one path in the feature that destroys
	// a student's photograph permanently.
	//
	// transactions_opened() counts OUTERMOST transactions only -- a nested
	// Wt::Dbo::Transaction never reaches the connection at all, which is
	// exactly what makes the count meaningful here (see
	// db/immediate_sqlite3.hpp). One call, one transaction. Two means the
	// window is open.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");

	const auto before = f.db.transactions_opened();
	REQUIRE(
	  f.db.remove_attachment(id, f.coach_id, "Parent asked us to remove it", false, f.media.path()).row_removed);
	CHECK(f.db.transactions_opened() - before == 1);

	// And the two things that transaction was for both actually happened --
	// without this, a method that opened one transaction and wrote nothing
	// in it would pass the count above.
	CHECK(f.db.all_attachments().empty());
	CHECK(f.db.events_for(f.task_a).back().event_type == "attachment_removed");
}

// ── The unlink that FAILS ─────────────────────────────────────────────────
//
// The case that made remove_attachment's return type a struct. The two tests
// below are a matched pair, and the pair is the point: the SAME forced
// failure is reported by remove_attachment and deliberately swallowed by
// delete_attachment, because the row is the subject of one and the bytes are
// the subject of the other.

namespace
{
	// Strips write permission from <media_dir>/tasks so std::filesystem::
	// remove() on a file inside it fails with EACCES -- deterministically,
	// with no race and no seam in production code. The same technique
	// tests/test_manifest_writer.cpp and tests/test_people_editor.cpp already
	// use to force copy_file() and directory_iterator() to fail; search
	// either for `perms::owner_read`.
	//
	// The restore is a destructor rather than a line at the bottom of the
	// test, exactly as test_people_editor.cpp's own permission_restorer
	// explains: a REQUIRE that throws mid-test would otherwise leave the
	// directory unwritable for the fixture's own remove_all() teardown and
	// for every test after it. Declare it AFTER the fixture so it destructs
	// BEFORE the fixture's teardown, not after.
	struct locked_tasks_dir
	{
		std::filesystem::path dir;

		explicit locked_tasks_dir(std::filesystem::path d): dir{std::move(d)}
		{
			std::error_code ec;
			std::filesystem::permissions(dir, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
			                             std::filesystem::perm_options::replace, ec);
			REQUIRE_FALSE(ec);
		}

		~locked_tasks_dir()
		{
			std::error_code ec;
			std::filesystem::permissions(dir, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace,
			                             ec);
		}
	};

	// Filesystem permissions are not enforced for uid 0, so under root the
	// remove() below simply succeeds and the test would pass while proving
	// nothing at all. Fail loudly instead -- the same refusal
	// test_manifest_writer.cpp makes for its own permission-stripping case.
	void require_not_root()
	{
		if(::geteuid() == 0)
		{
			FAIL("running as root (uid 0): filesystem permissions are not enforced, so remove() cannot be "
			     "forced to fail by stripping write permission from <media_dir>/tasks, and the failed-unlink "
			     "reporting in task_db::remove_attachment goes completely unexercised. Run as a non-root "
			     "user.");
		}
	}
} // namespace

TEST_CASE("a takedown whose unlink fails says so, and names the file that is still served",
          "[task_db][attachment_removal]")
{
	// The finding this test pins: remove_attachment used to swallow the
	// error_code and return true, so the screen announced "The file was
	// removed" while attachment_resource kept serving the bytes -- it
	// resolves <media_dir>/tasks/<id>.<kind> straight off disk and never
	// reads the task_attachment row, so the row's removal does nothing to
	// stop it. And because the row WAS gone, /admin/media/tasks could no
	// longer list that file: the only screen that could find it stopped
	// showing it.
	require_not_root();

	removal_fixture f;

	const auto id   = f.attach_with_file(f.task_a, "ada-at-competition.jpg");
	const auto file = f.media.path() / "tasks" / (std::to_string(id) + ".jpeg");
	REQUIRE(std::filesystem::exists(file));

	const locked_tasks_dir locked{f.media.path() / "tasks"};

	const auto outcome = f.db.remove_attachment(id, f.coach_id, "", /*allow_archived=*/false, f.media.path());

	// The row still goes, and is still reported as gone. The transaction is
	// committed before the unlink is even attempted, and rolling it back
	// would also un-write the timeline entry -- the one durable record that
	// a takedown was attempted.
	CHECK(outcome.row_removed);
	CHECK(f.db.all_attachments().empty());
	CHECK(f.db.events_for(f.task_a).back().event_type == "attachment_removed");

	// And the half that did not happen is reported, with enough for an
	// operator to finish it by hand.
	CHECK(outcome.file_remains);
	CHECK(outcome.file_path == file);
	CHECK_FALSE(outcome.file_error.empty());
	CHECK(std::filesystem::exists(file));
}

TEST_CASE("an ALREADY-MISSING file is still not a failure", "[task_db][attachment_removal]")
{
	// The boundary the test above must not have moved. remove() returns
	// false with `ec` left CLEAR when the path does not exist, and that is
	// the outcome a takedown wanted anyway -- so file_remains stays false.
	// Without this, "report a failed unlink" could have been implemented as
	// "report whenever remove() returns false", which would make every
	// takedown of a hand-deleted file look broken.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	std::filesystem::remove(f.media.path() / "tasks" / (std::to_string(id) + ".jpeg"));

	const auto outcome = f.db.remove_attachment(id, f.coach_id, "", false, f.media.path());
	CHECK(outcome.row_removed);
	CHECK_FALSE(outcome.file_remains);
	CHECK(outcome.file_error.empty());
}

TEST_CASE("an empty media_dir is still not a failure", "[task_db][attachment_removal]")
{
	// The other half of the same boundary, and the one every OTHER test in
	// this file would trip over if it moved: several call remove_attachment
	// with a media_dir holding no file, and tests/test_task_editor.cpp
	// passes temp_directory_path() itself. "" / "tasks" / "<id>.jpeg" does
	// not exist, which is the same clear-`ec` case as above.
	removal_fixture f;

	const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", "photo.jpg"};
	const auto                       id = f.db.add_attachment(f.task_a, f.coach_id, accepted, "");
	REQUIRE(id != 0);

	const auto outcome = f.db.remove_attachment(id, f.coach_id, "", false, std::filesystem::path{});
	CHECK(outcome.row_removed);
	CHECK_FALSE(outcome.file_remains);
}

TEST_CASE("delete_attachment deliberately does NOT report the same failure", "[task_db][attachment_removal]")
{
	// The negative control, and the reason the two entry points do not
	// share one implementation. delete_attachment is comment_thread.cpp's
	// mid-upload ROLLBACK: the row is its subject, the file it is unlinking
	// is one whose own upload just failed, and neither caller has anywhere
	// to put a partial-failure report. It swallows the identical error_code
	// on purpose and keeps returning a plain bool. If this test ever starts
	// failing because delete_attachment grew the same reporting, that is a
	// behaviour change to argue for on its own merits, not a consistency
	// fix.
	require_not_root();

	removal_fixture f;

	const auto id   = f.attach_with_file(f.task_a, "photo.jpg");
	const auto file = f.media.path() / "tasks" / (std::to_string(id) + ".jpeg");

	const locked_tasks_dir locked{f.media.path() / "tasks"};

	CHECK(f.db.delete_attachment(id, f.coach_id, f.media.path()));
	CHECK(f.db.all_attachments().empty());
	// Same orphan, reported by nobody -- which is correct HERE.
	CHECK(std::filesystem::exists(file));
}

TEST_CASE("comment_thread's rollback path still works", "[task_db][attachment_removal]")
{
	// delete_attachment stays exactly as it was -- two mid-upload rollback
	// paths depend on it, and neither has an actor decision to make.
	// remove_attachment is an addition, never a replacement.
	removal_fixture f;

	const auto id = f.attach_with_file(f.task_a, "photo.jpg");
	CHECK(f.db.delete_attachment(id, f.coach_id, f.media.path()));
	CHECK(f.db.all_attachments().empty());
	CHECK_FALSE(std::filesystem::exists(f.media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

// ── comment_thread: rendering ───────────────────────────────────────────────

TEST_CASE("an image with no alt text renders alt=\"\", never a missing attribute",
          "[comment_thread][attachment][a11y]")
{
	// Assert the attribute is PRESENT and EMPTY. A test checking only that
	// alt text is optional would pass against markup that omits the
	// attribute entirely — the axe image-alt failure this rule exists to
	// avoid. This is also the required mutation-check kill: removing the
	// alt attribute entirely must make this fail (see task-15-report.md).
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-alt-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"jpeg", "fake-jpeg-bytes", "chassis-bracket-v3.jpg"};
	REQUIRE(db.add_attachment(task_id, author->user_id, accepted, "") != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	const auto html = render(thread);
	CHECK(html.find("alt=\"\"") != std::string::npos);
}

TEST_CASE("an image with alt text renders it", "[comment_thread][attachment][a11y]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-alt-set"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"png", "fake-png-bytes", "field-map.png"};
	REQUIRE(db.add_attachment(task_id, author->user_id, accepted, "A hand-drawn map of the competition field") != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	const auto html = render(thread);
	CHECK(html.find("alt=\"A hand-drawn map of the competition field\"") != std::string::npos);
}

TEST_CASE("every attachment renders a figcaption naming the file", "[comment_thread][attachment][a11y]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-figcaption"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment image_accepted{"jpeg", "fake-jpeg-bytes", "chassis-bracket-v3.jpg"};
	REQUIRE(db.add_attachment(task_id, author->user_id, image_accepted, "") != 0);
	const tasks::accepted_attachment doc_accepted{"pdf", "fake-pdf-bytes", "drivetrain-notes.pdf"};
	REQUIRE(db.add_attachment(task_id, author->user_id, doc_accepted, "") != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	const auto html = render(thread);
	// One figcaption per attachment, never optional — task.hpp's comment on
	// task_attachment_record::alt_text: this is what makes alt="" honest
	// rather than a loophole.
	CHECK(count_occurrences(html, "<figcaption") == 2);
	CHECK(html.find("chassis-bracket-v3.jpg") != std::string::npos);
	CHECK(html.find("drivetrain-notes.pdf") != std::string::npos);
}

TEST_CASE("a non-image renders as a download link, not an img", "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-non-image"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	const tasks::accepted_attachment accepted{"step", "fake-step-bytes", "bracket.step"};
	const auto                       attachment_id = db.add_attachment(task_id, author->user_id, accepted, "");
	REQUIRE(attachment_id != 0);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	const auto html = render(thread);
	CHECK(html.find("<img") == std::string::npos);
	CHECK(html.find("/attachment/" + std::to_string(attachment_id) + ".step") != std::string::npos);
	CHECK(html.find("bracket.step") != std::string::npos);
}

// ── comment_thread: the upload form ─────────────────────────────────────────

TEST_CASE("the upload form does not require alt text to submit", "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-upload-no-alt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"upload-no-alt"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             media.path()};

	const auto error = thread.upload_attachment_for_test("assembly-notes.txt", "Torque to 4 in-lb.", "");
	CHECK(error.empty());

	const auto attachments = db.attachments_for(task_id);
	REQUIRE(attachments.size() == 1);
	CHECK(attachments.front().alt_text.empty());
	CHECK(attachments.front().display_name == "assembly-notes.txt");

	// The bytes were actually written under <media_dir>/tasks/<id>.<kind> —
	// never a filename taken from the client.
	const auto expected_path = media.path() / "tasks" / (std::to_string(attachments.front().id) + ".txt");
	REQUIRE(std::filesystem::exists(expected_path));
	std::ifstream     written{expected_path, std::ios::binary};
	std::stringstream contents;
	contents << written.rdbuf();
	CHECK(contents.str() == "Torque to 4 in-lb.");
}

TEST_CASE("whitespace-only alt text is treated as absent, and renders alt=\"\"",
          "[comment_thread][attachment][a11y]")
{
	// A present-but-blank attribute (alt="   ") does not trip axe's
	// image-alt rule, but it is not the honest alt="" marker this
	// project's rule describes, and a screen reader announces nothing
	// useful from it. The trim happens at the write path (store_attachment),
	// so this drives the real upload path rather than seeding the row
	// directly through task_db.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-whitespace-alt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"whitespace-alt"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             media.path()};

	const auto error = thread.upload_attachment_for_test("chassis-bracket-v3.png", valid_png(), "   \t  ");
	CHECK(error.empty());

	const auto attachments = db.attachments_for(task_id);
	REQUIRE(attachments.size() == 1);
	// Stored as the true empty string, not the whitespace the uploader typed.
	CHECK(attachments.front().alt_text.empty());

	const auto html = render(thread);
	CHECK(html.find("alt=\"\"") != std::string::npos);
	// Never the whitespace itself, present or otherwise.
	CHECK(html.find("alt=\"   ") == std::string::npos);
	CHECK(html.find("alt=\" ") == std::string::npos);
}

TEST_CASE("a refused upload explains which rule it broke", "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-refused"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"upload-refused"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             media.path()};

	const auto before = db.attachments_for(task_id).size();

	// Not an image (sniff() will not match plain text) and ".exe" is not on
	// the allow-list — attachment_error::disallowed_type.
	const auto error = thread.upload_attachment_for_test("virus.exe", "just some plain bytes", "");
	CHECK_FALSE(error.empty());
	CHECK(error.find("allow-list") != std::string::npos);

	// Nothing was attached: the refusal is visible, not silent.
	CHECK(db.attachments_for(task_id).size() == before);
}

TEST_CASE("the refusal reads 'This file is larger than the board's limit of N MB.'",
          "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment        env;
	Wt::WApplication                  app{env};
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(media::template_max_request_kb * 1024LL);

	temp_db        file{"comment-thread-attachment-board-limit"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"upload-board-limit"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	auto settings              = db.settings();
	settings.max_attachment_mb = 2;
	REQUIRE(db.update_settings(settings, 1).has_value());

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             media.path()};

	// The form says the limits before anything is chosen.
	const auto form = render(thread);
	CHECK(form.find("Images (JPEG, PNG, WebP or SVG) up to 40 MB") != std::string::npos);
	CHECK(form.find("Other files (PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL or F3D) up to 2 MB.") !=
	      std::string::npos);

	// A type not on the list, and a name that claims an image the bytes are not.
	CHECK(thread.upload_attachment_for_test("setup.exe", "MZ", "") ==
	      "That file's type isn't on the allow-list for task attachments (PDF, Word, Excel, PowerPoint, CSV, Text, "
	      "STEP, STL, F3D, JPEG, PNG, WebP, SVG). Nothing was attached.");
	CHECK(thread.upload_attachment_for_test("photo.JPG", "not a picture", "") ==
	      "That file's name says it is an image (JPEG, PNG, WebP or SVG), but its contents are not one. "
	      "Nothing was attached.");

	const std::size_t two_mb = 2u * 1024u * 1024u;
	CHECK(thread.upload_attachment_for_test("bracket.step", std::string(two_mb + 1, 's'), "") ==
	      "This file is larger than the board's limit of 2 MB.");
	CHECK(db.attachments_for(task_id).empty());

	// At the limit, it goes.
	CHECK(thread.upload_attachment_for_test("bracket.step", std::string(two_mb, 's'), "").empty());
	CHECK(db.attachments_for(task_id).size() == 1);

	// The setting is read again at each upload.
	settings                   = db.settings();
	settings.max_attachment_mb = 1;
	REQUIRE(db.update_settings(settings, 1).has_value());
	CHECK(thread.upload_attachment_for_test("bracket.step", std::string(two_mb, 's'), "") ==
	      "This file is larger than the board's limit of 1 MB.");
}

TEST_CASE("the board's limit is never more than the server's ceiling", "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	// A server whose max-request-size was lowered after the board's limit was set.
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(5120LL * 1024);

	temp_db        file{"comment-thread-attachment-ceiling"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"upload-ceiling"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             media.path()};
	CHECK(thread.upload_attachment_for_test("bracket.step", std::string(3u * 1024u * 1024u + 1, 's'), "") ==
	      "This file is larger than the board's limit of 3 MB.");
}

TEST_CASE("a file the server refused before the board saw it names the server's limit, never the board's",
          "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-too-large"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"upload-too-large"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	test_support::request_limit_guard limit_guard;

	// fileTooLarge carries a size and nothing else: Wt refused the request,
	// so whether it was an image (the board's limit never applies) or a
	// file the board's limit would have refused, the server's is the limit
	// that refused it.
	const auto too_large = [&](int board_limit_mb, std::int64_t max_request_bytes) {
		media::set_max_request_bytes(max_request_bytes);
		auto settings              = db.settings();
		settings.max_attachment_mb = board_limit_mb;
		REQUIRE(db.update_settings(settings, 1).has_value());
		tasks::comment_thread thread{db,
		                             task_id,
		                             auth::capabilities_for(auth::role::student),
		                             fixed_actor(auth::capabilities_for(auth::role::student)),
		                             author->user_id,
		                             users,
		                             media.path()};
		auto* const           upload = dynamic_cast<Wt::WFileUpload*>(find_by_id(&thread, "attachment-file"));
		REQUIRE(upload != nullptr);
		upload->fileTooLarge().emit(max_request_bytes + 1);
		auto* const error = dynamic_cast<Wt::WText*>(find_by_id(&thread, "attachment-error"));
		REQUIRE(error != nullptr);
		CHECK_FALSE(error->isHidden());
		return error->text().toUTF8();
	};

	// A board limit below the ceiling (an image, or a file the board's 2 MB
	// would have refused: either way the server's 50 MB refused it).
	CHECK(too_large(2, media::template_max_request_kb * 1024LL) ==
	      "That file is larger than the server accepts (50 MB). Nothing was attached.");
	// A server whose limit is below 1 MB says it in KB.
	CHECK(too_large(3, 128LL * 1024) ==
	      "That file is larger than the server accepts (128 KB). Nothing was attached.");
}

TEST_CASE("an SVG attachment says what the cleaner removed, as the site's uploads do",
          "[comment_thread][attachment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-attachment-svg-notes"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	temp_media_dir media{"upload-svg-notes"};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             author->user_id,
	                             users,
	                             media.path()};

	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
	                        "width=\"10\" height=\"10\">"
	                        "<image width=\"1\" height=\"1\" xlink:href=\"data:image/png;base64,AAAA\"/>"
	                        "<rect width=\"1\" height=\"1\"/></svg>";
	CHECK(thread.upload_attachment_for_test("layout.svg", svg, "").empty());
	const auto attachments = db.attachments_for(task_id);
	REQUIRE(attachments.size() == 1);
	CHECK(attachments.front().kind == "svg");
	CHECK(attachments.front().is_image());
	const auto html = render(thread);
	CHECK(html.find("Removed from the SVG: an embedded picture.") != std::string::npos);
	CHECK(html.find("/attachment/" + std::to_string(attachments.front().id) + ".svg") != std::string::npos);
}

// ── An archived task's thread is read-only ────────────────────────────────

TEST_CASE("an archived task's thread offers no post form and no attachment form", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-archived"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::coach, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	REQUIRE(db.post_comment(task_id, author->user_id, "said before archiving", {}) != 0);
	REQUIRE(db.archive_task(task_id, db.find_task(task_id).value().version, author->user_id).has_value());

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	CHECK(find_by_id(&thread, "comment-body") == nullptr);
	CHECK(find_by_id(&thread, "comment-post") == nullptr);
	CHECK(find_by_id(&thread, "attachment-submit") == nullptr);

	// The conversation itself still reads in full — frozen is not hidden.
	CHECK(render(thread).find("said before archiving") != std::string::npos);
}

TEST_CASE("an archived task's comments lose their edit and delete controls", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-archived-controls"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::coach, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "said before archiving", {});
	REQUIRE(comment_id != 0);
	REQUIRE(db.archive_task(task_id, db.find_task(task_id).value().version, author->user_id).has_value());

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	// A coach, on their own comment: every moderation gate this widget has
	// would otherwise say yes.
	CHECK(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)) == nullptr);
	CHECK(find_by_id(&thread, "comment-delete-" + std::to_string(comment_id)) == nullptr);
}

TEST_CASE("an edit driven past the missing control is still refused on an archived task", "[comment_thread]")
{
	// The control is gone, so nobody can click it — but perform_edit must
	// refuse on its own, exactly as the write-time may_moderate() recheck
	// does. A guard that lives only in the rendering is not a guard.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-archived-edit"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::coach, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "said before archiving", {});
	REQUIRE(comment_id != 0);
	REQUIRE(db.archive_task(task_id, db.find_task(task_id).value().version, author->user_id).has_value());

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	thread.perform_edit_for_test(comment_id, "rewritten after archiving");
	thread.perform_delete_for_test(comment_id);

	const auto after = db.comments_for(task_id).front();
	CHECK(after.body == "said before archiving");
	CHECK_FALSE(after.is_deleted);
}

TEST_CASE("an attachment upload driven past the missing form is refused on an archived task", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-archived-upload"};
	temp_media_dir media{"archived-upload"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::coach, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);
	REQUIRE(db.archive_task(task_id, db.find_task(task_id).value().version, author->user_id).has_value());

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::coach),
	                             fixed_actor(auth::capabilities_for(auth::role::coach)),
	                             author->user_id,
	                             users,
	                             media.path()};

	const auto refusal = thread.upload_attachment_for_test("drawing.png", valid_png(), "a drawing");
	CHECK_FALSE(refusal.empty());
	CHECK(db.attachments_for(task_id).empty());
}

// ── The Activity feed ──────────────────────────────────────────────────────

namespace
{
	// Two writes a few milliseconds apart, so their order is the clock's and
	// not the tie-break's.
	void tick()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds{5});
	}

	struct feed_fixture
	{
		temp_db        file;
		tasks::task_db db{file.path()};
		auth::user_db  users{file.path()};
		long long      author_id{0};
		long long      task_id{0};

		explicit feed_fixture(const std::string& stem): file{stem}
		{
			const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
			REQUIRE(author.has_value());
			author_id = author->user_id;
			task_id   = db.create_task(minimal_task("Order parts"), author_id);
			REQUIRE(task_id != 0);
		}

		tasks::comment_thread thread(display::date_format formats = {})
		{
			return tasks::comment_thread{db,
			                             task_id,
			                             auth::capabilities_for(auth::role::student),
			                             fixed_actor(auth::capabilities_for(auth::role::student)),
			                             author_id,
			                             users,
			                             std::filesystem::path{},
			                             {},
			                             formats};
		}

		// Drawn for a screen that hands it its confirmation popup.
		tasks::comment_thread thread(ui::confirm_popup* popup)
		{
			return tasks::comment_thread{db,
			                             task_id,
			                             auth::capabilities_for(auth::role::student),
			                             fixed_actor(auth::capabilities_for(auth::role::student)),
			                             author_id,
			                             users,
			                             std::filesystem::path{},
			                             {},
			                             {},
			                             nullptr,
			                             ui::own_links::same_tab,
			                             popup};
		}
	};

	std::size_t at_or_end(const std::string& html, const std::string& needle)
	{
		const auto at = html.find(needle);
		return at == std::string::npos ? html.size() + 1 : at;
	}
} // namespace

TEST_CASE("events, comments and attachments are one list, oldest first", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-order"};

	tick();
	REQUIRE(f.db.post_comment(f.task_id, f.author_id, "First thoughts on the parts", {}) != 0);
	tick();
	const tasks::accepted_attachment doc{"pdf", "fake-pdf-bytes", "parts-list.pdf"};
	REQUIRE(f.db.add_attachment(f.task_id, f.author_id, doc, "") != 0);
	tick();
	const auto loaded = f.db.find_task(f.task_id).value();
	REQUIRE(f.db.move_task(f.task_id, tasks::status::in_progress, 0, loaded.version, f.author_id).has_value());

	auto       thread = f.thread();
	const auto html   = render(thread);

	const auto created  = at_or_end(html, "created this task");
	const auto comment  = at_or_end(html, "First thoughts on the parts");
	const auto attached = at_or_end(html, "parts-list.pdf");
	const auto moved    = at_or_end(html, "moved this to In progress");
	CHECK(created < comment);
	CHECK(comment < attached);
	CHECK(attached < moved);
	CHECK(moved < html.size());
	// One list holds them all.
	CHECK(count_occurrences(html, "<ol") == 1);
	CHECK(count_occurrences(html, "<ul") == 0);
}

TEST_CASE("an attachment is its own item: file name, caption, uploader and time", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-attachment"};

	const tasks::accepted_attachment doc{"pdf", "fake-pdf-bytes", "drivetrain-notes.pdf"};
	const auto                       id = f.db.add_attachment(f.task_id, f.author_id, doc, "");
	REQUIRE(id != 0);

	auto        thread = f.thread();
	auto* const item = dynamic_cast<Wt::WContainerWidget*>(find_by_id(&thread, "attachment-" + std::to_string(id)));
	REQUIRE(item != nullptr);
	const auto html = render(*item);
	CHECK(html.find("drivetrain-notes.pdf") != std::string::npos);
	CHECK(html.find("<figcaption") != std::string::npos);
	CHECK(html.find("Alice Nguyen") != std::string::npos);
	CHECK(html.find("attached a file") != std::string::npos);
	const auto when = tasks::activity_time(f.db.attachments_for(f.task_id).front().created_at, {}, nullptr,
	                                       tasks::current_year(nullptr));
	CHECK(html.find(when) != std::string::npos);
}

TEST_CASE("there is no separate Attachments list", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-no-attachment-list"};

	const tasks::accepted_attachment doc{"pdf", "fake-pdf-bytes", "drivetrain-notes.pdf"};
	REQUIRE(f.db.add_attachment(f.task_id, f.author_id, doc, "") != 0);

	auto       thread = f.thread();
	const auto html   = render(thread);
	CHECK(html.find(">Attachments<") == std::string::npos);
	CHECK(html.find("attachment-list") == std::string::npos);
	CHECK(count_occurrences(html, "drivetrain-notes.pdf") == 2); // the link and its caption, once each
}

TEST_CASE("Attach a file is inside the comment box", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-attach-in-box"};

	auto        thread = f.thread();
	auto* const box    = dynamic_cast<Wt::WContainerWidget*>(find_by_style_class(&thread, "comment-box"));
	REQUIRE(box != nullptr);
	CHECK(find_by_id(box, "comment-body") != nullptr);
	CHECK(find_by_id(box, "attachment-file") != nullptr);
	CHECK(find_by_id(box, "attachment-submit") != nullptr);
	CHECK(find_by_id(box, "comment-post") != nullptr);
	CHECK(render(*box).find("Attach a file") != std::string::npos);
}

TEST_CASE("a task with no activity says so", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-feed-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	// Every task has its "created" event; a task with nothing at all is one
	// whose rows are not there.
	tasks::comment_thread thread{db,
	                             999,
	                             auth::capabilities_for(auth::role::student),
	                             fixed_actor(auth::capabilities_for(auth::role::student)),
	                             1,
	                             users,
	                             std::filesystem::path{}};
	CHECK(render(thread).find("No activity yet.") != std::string::npos);
}

TEST_CASE("Edit and Delete are small, below the comment, and Delete is the danger style, set apart",
          "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-controls"};

	const auto comment_id = f.db.post_comment(f.task_id, f.author_id, "A plain comment", {});
	REQUIRE(comment_id != 0);

	auto        thread = f.thread();
	auto* const edit   = find_by_id(&thread, "comment-edit-" + std::to_string(comment_id));
	auto* const del    = find_by_id(&thread, "comment-delete-" + std::to_string(comment_id));
	REQUIRE(edit != nullptr);
	REQUIRE(del != nullptr);
	CHECK(edit->hasStyleClass("activity-action"));
	CHECK_FALSE(edit->hasStyleClass("button-primary"));
	CHECK_FALSE(edit->hasStyleClass("button-destructive"));
	CHECK(del->hasStyleClass("activity-action"));
	CHECK(del->hasStyleClass("button-destructive"));
	CHECK(del->hasStyleClass("activity-delete"));
	CHECK_FALSE(del->hasStyleClass("button-primary"));
	// After the comment's text, in a row of their own.
	CHECK(edit->parent()->hasStyleClass("comment-actions"));
	CHECK(del->parent() == edit->parent());
	const auto html = render(thread);
	CHECK(html.find("A plain comment") < html.find("comment-edit-" + std::to_string(comment_id)));
}

TEST_CASE("without a popup, Delete asks in place, naming what goes, and Cancel leaves it",
          "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	feed_fixture     f{"comment-thread-feed-delete-confirm"};

	const auto comment_id = f.db.post_comment(f.task_id, f.author_id, "Keep me", {});
	REQUIRE(comment_id != 0);
	const auto suffix = std::to_string(comment_id);

	auto thread = f.thread();
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-" + suffix))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});

	CHECK_FALSE(f.db.comments_for(f.task_id).front().is_deleted);
	const auto asking = render(thread);
	CHECK(asking.find("Delete this comment?") != std::string::npos);
	CHECK(asking.find("Its text is removed for everyone") != std::string::npos);
	auto* const keep =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-confirm-" + suffix + "-safe"));
	auto* const sure =
	  dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-confirm-" + suffix + "-action"));
	REQUIRE(keep != nullptr);
	REQUIRE(sure != nullptr);
	CHECK(keep->text().toUTF8() == "Cancel");
	CHECK(sure->text().toUTF8() == "Delete comment");
	CHECK(sure->hasStyleClass("button-destructive"));
	CHECK_FALSE(keep->hasStyleClass("button-destructive"));

	keep->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(f.db.comments_for(f.task_id).front().is_deleted);
	CHECK(find_by_id(&thread, "comment-delete-confirm-" + suffix + "-action") == nullptr);
	CHECK(find_by_id(&thread, "comment-delete-" + suffix) != nullptr);

	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-" + suffix))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-confirm-" + suffix + "-action"))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});
	CHECK(f.db.comments_for(f.task_id).front().is_deleted);
}

TEST_CASE("with JavaScript, Delete asks in the screen's popup, and only its Delete comment deletes",
          "[comment_thread][activity][confirm]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-delete-popup"};

	const auto comment_id = f.db.post_comment(f.task_id, f.author_id, "Keep me", {});
	REQUIRE(comment_id != 0);
	const auto suffix = std::to_string(comment_id);

	ui::confirm_popup popup{"task-confirm"};
	auto              thread = f.thread(&popup);
	auto* const       opener = dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-" + suffix));
	REQUIRE(opener != nullptr);
	opener->clicked().emit(Wt::WMouseEvent{});

	auto* const dialog = dynamic_cast<ui::modal_dialog*>(popup.findById("task-confirm"));
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Delete this comment?");
	CHECK(render(*dialog).find("Its text is removed for everyone") != std::string::npos);
	// Nothing in place: the question is the popup's.
	CHECK(find_by_id(&thread, "comment-delete-confirm-" + suffix + "-action") == nullptr);
	CHECK_FALSE(f.db.comments_for(f.task_id).front().is_deleted);

	auto* const keep = dynamic_cast<Wt::WPushButton*>(popup.findById("comment-delete-confirm-" + suffix + "-safe"));
	REQUIRE(keep != nullptr);
	CHECK(keep->text().toUTF8() == "Cancel");
	keep->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(dialog->is_open());
	CHECK_FALSE(f.db.comments_for(f.task_id).front().is_deleted);

	opener->clicked().emit(Wt::WMouseEvent{});
	auto* const sure =
	  dynamic_cast<Wt::WPushButton*>(popup.findById("comment-delete-confirm-" + suffix + "-action"));
	REQUIRE(sure != nullptr);
	CHECK(sure->text().toUTF8() == "Delete comment");
	CHECK(sure->hasStyleClass("button-destructive"));
	sure->clicked().emit(Wt::WMouseEvent{});
	CHECK(f.db.comments_for(f.task_id).front().is_deleted);
	CHECK_FALSE(dialog->is_open());
}

TEST_CASE("times are in the reader's order and clock", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-formats"};

	REQUIRE(f.db.post_comment(f.task_id, f.author_id, "Timed", {}) != 0);
	const auto posted = f.db.comments_for(f.task_id).front().created_at;

	const display::date_format month_12h{display::date_order::month_first, false};
	const display::date_format day_24h{display::date_order::day_first, true};

	auto       twelve  = f.thread(month_12h);
	auto       twenty  = f.thread(day_24h);
	const auto html_12 = render(twelve);
	const auto html_24 = render(twenty);

	const auto year = tasks::current_year(nullptr);
	CHECK(html_12.find(tasks::activity_time(posted, month_12h, nullptr, year)) != std::string::npos);
	CHECK(html_24.find(tasks::activity_time(posted, day_24h, nullptr, year)) != std::string::npos);
	CHECK((html_12.find(" am<") != std::string::npos || html_12.find(" pm<") != std::string::npos));
	CHECK(html_24.find(" am<") == std::string::npos);
	CHECK(html_24.find(" pm<") == std::string::npos);
}

TEST_CASE("a removed account reads as a removed member, in comments and in events", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-feed-removed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, auth::actor::system());
	const auto gone =
	  users.create_user("rchen", "Riley Chen", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(admin.has_value());
	REQUIRE(gone.has_value());
	const auto task_id = db.create_task(minimal_task("Solder the harness"), gone->user_id);
	REQUIRE(db.post_comment(task_id, gone->user_id, "Started on it", {}) != 0);
	REQUIRE(users.remove_user(gone->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::admin),
	                             fixed_actor(auth::capabilities_for(auth::role::admin)),
	                             admin->user_id,
	                             users,
	                             std::filesystem::path{}};
	const auto            html = render(thread);
	CHECK(html.find("Riley Chen") == std::string::npos);
	CHECK(count_occurrences(html, std::string{auth::removed_member_name}) >= 2);
}

TEST_CASE("refresh shows a new event and keeps what is typed", "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-refresh"};

	const auto comment_id = f.db.post_comment(f.task_id, f.author_id, "Editable", {});
	REQUIRE(comment_id != 0);

	auto thread = f.thread();
	dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"))->setText("Half a thought");
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + std::to_string(comment_id)))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});
	auto* const edit =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(edit != nullptr);
	edit->setText("Editable, and edited");

	// Someone moves the task; the page that did it asks the feed to redraw.
	const auto loaded = f.db.find_task(f.task_id).value();
	REQUIRE(f.db.move_task(f.task_id, tasks::status::review, 0, loaded.version, f.author_id).has_value());
	CHECK(render(thread).find("moved this to Review") == std::string::npos);
	thread.refresh();

	CHECK(render(thread).find("moved this to Review") != std::string::npos);
	auto* const box = dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"));
	REQUIRE(box != nullptr);
	CHECK(box->text().toUTF8() == "Half a thought");
	auto* const edit_after =
	  dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-edit-input-" + std::to_string(comment_id)));
	REQUIRE(edit_after != nullptr);
	CHECK(edit_after->text().toUTF8() == "Editable, and edited");
}

TEST_CASE("opening, cancelling and deleting a comment keep a comment typed in the box",
          "[comment_thread][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	feed_fixture               f{"comment-thread-feed-keep-draft"};

	const auto comment_id = f.db.post_comment(f.task_id, f.author_id, "Old one", {});
	const auto suffix     = std::to_string(comment_id);

	auto thread = f.thread();
	dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"))->setText("A draft");
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-edit-" + suffix))->clicked().emit(Wt::WMouseEvent{});
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-cancel-" + suffix))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-" + suffix))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});
	dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-delete-confirm-" + suffix + "-action"))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});

	CHECK(f.db.comments_for(f.task_id).front().is_deleted);
	CHECK(dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"))->text().toUTF8() == "A draft");
}

TEST_CASE("posting a comment after the sign-in ended writes nothing and touches no widget", "[comment_thread]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id = db.create_task(minimal_task("Order parts"), author->user_id);

	tasks::comment_thread thread{db,
	                             task_id,
	                             auth::capabilities_for(auth::role::student),
	                             signed_out_actor(),
	                             author->user_id,
	                             users,
	                             std::filesystem::path{}};

	auto* const input = dynamic_cast<Wt::WTextArea*>(find_by_id(&thread, "comment-body"));
	REQUIRE(input != nullptr);
	input->setText("Never posted");
	auto* const post_button = dynamic_cast<Wt::WPushButton*>(find_by_id(&thread, "comment-post"));
	REQUIRE(post_button != nullptr);
	post_button->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.comments_for(task_id).empty());
	// The same box, still holding the text: nothing was rebuilt.
	CHECK(find_by_id(&thread, "comment-body") == input);
	CHECK(input->text().toUTF8() == "Never posted");
}

TEST_CASE("a comment or a file on a task archived meanwhile says it was archived")
{
	// post_comment and add_attachment return 0 for an archived task as for
	// a blank body or a missing task; the thread told them apart by
	// assuming, and said "can't be empty" over the text still in the box,
	// and "no longer exists" of a task that does (review #20).
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	removal_fixture            f;
	tasks::comment_thread      thread{
    f.db, f.task_a, auth::capabilities_for(auth::role::coach), live_actor(), f.coach_id, f.users, f.media.path()};

	// Another tab archives it after this one rendered.
	REQUIRE(f.db.archive_task(f.task_a, f.db.find_task(f.task_a)->version, f.coach_id).has_value());

	thread.set_body_for_test("Typed before the archive");
	thread.post_for_test();
	CHECK(f.db.comments_for(f.task_a).empty());
	auto* const error = dynamic_cast<Wt::WText*>(find_by_id(&thread, "comment-body-error"));
	REQUIRE(error != nullptr);
	CHECK(error->text().toUTF8() == "This task was archived, so the comment was not posted.");

	CHECK(thread.upload_attachment_for_test("drawing.png", valid_png(), "a drawing") ==
	      "This task was archived, so nothing was attached.");
}

TEST_CASE("has_draft follows the new-comment box")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	removal_fixture            f;
	tasks::comment_thread      thread{
    f.db, f.task_a, auth::capabilities_for(auth::role::coach), live_actor(), f.coach_id, f.users, f.media.path()};
	int settled = 0;
	thread.settled().connect([&settled] { ++settled; });

	CHECK_FALSE(thread.has_draft());
	thread.set_body_for_test("  ");
	CHECK_FALSE(thread.has_draft());
	thread.set_body_for_test("hi");
	CHECK(thread.has_draft());

	thread.post_for_test();
	CHECK_FALSE(thread.has_draft());
	CHECK(settled == 1);
}

TEST_CASE("has_draft sees an open edit that differs from the stored comment")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	removal_fixture            f;
	const auto                 comment = f.db.post_comment(f.task_a, f.coach_id, "stored", {});
	REQUIRE(comment != 0);
	tasks::comment_thread thread{
	  f.db, f.task_a, auth::capabilities_for(auth::role::coach), live_actor(), f.coach_id, f.users, f.media.path()};
	int settled = 0;
	thread.settled().connect([&settled] { ++settled; });

	thread.open_edit_for_test(comment);
	CHECK_FALSE(thread.has_draft());
	thread.set_edit_body_for_test("changed");
	CHECK(thread.has_draft());
	thread.set_edit_body_for_test("stored");
	CHECK_FALSE(thread.has_draft());
	thread.set_edit_body_for_test("changed");
	thread.perform_edit_for_test(comment, "changed");
	CHECK_FALSE(thread.has_draft());
	CHECK(settled == 1);
}

TEST_CASE("cancelling an edit and deleting a comment settle the thread")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	removal_fixture            f;
	const auto                 comment = f.db.post_comment(f.task_a, f.coach_id, "stored", {});
	REQUIRE(comment != 0);
	tasks::comment_thread thread{
	  f.db, f.task_a, auth::capabilities_for(auth::role::coach), live_actor(), f.coach_id, f.users, f.media.path()};
	int settled = 0;
	thread.settled().connect([&settled] { ++settled; });

	thread.open_edit_for_test(comment);
	thread.cancel_edit_for_test(comment);
	CHECK(settled == 1);
	CHECK_FALSE(thread.has_draft());

	thread.perform_delete_for_test(comment);
	CHECK(settled == 2);
}

TEST_CASE("an attachment upload settles the thread, accepted or refused")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	removal_fixture            f;
	tasks::comment_thread      thread{
    f.db, f.task_a, auth::capabilities_for(auth::role::coach), live_actor(), f.coach_id, f.users, f.media.path()};
	int settled = 0;
	thread.settled().connect([&settled] { ++settled; });

	CHECK(thread.upload_attachment_for_test("virus.exe", "plain bytes", "") != "");
	CHECK(settled == 1);
	CHECK(thread.upload_attachment_for_test("drawing.png", valid_png(), "a drawing") == "");
	CHECK(settled == 2);
}

TEST_CASE("a refused post, edit or delete still settles the thread")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	removal_fixture            f;
	const auto                 comment = f.db.post_comment(f.task_a, f.coach_id, "stored", {});
	REQUIRE(comment != 0);
	tasks::comment_thread thread{
	  f.db, f.task_a, auth::capabilities_for(auth::role::coach), live_actor(), f.coach_id, f.users, f.media.path()};
	int settled = 0;
	thread.settled().connect([&settled] { ++settled; });

	// Blank body: refused.
	thread.post_for_test();
	CHECK(settled == 1);

	// A blank edit is refused and the form stays open.
	thread.open_edit_for_test(comment);
	thread.perform_edit_for_test(comment, "   ");
	CHECK(settled == 2);

	// An edit of a comment that is gone: refused by the authority re-check.
	thread.perform_edit_for_test(comment + 1000, "x", 1);
	CHECK(settled == 3);

	// Delete of a comment that is gone: refused.
	thread.perform_delete_for_test(comment + 1000);
	CHECK(settled == 4);
}

TEST_CASE("an account that loses use_task_board between render and press cannot post, edit, delete or attach",
          "[comment_thread]")
{
	// Made a parent in another tab: the sign-in is still live, so the
	// re-check answers, but with capabilities that no longer reach the board.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-board-lost"};
	temp_media_dir media{"board-lost"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto author = users.create_user("alice", "Alice Nguyen", auth::role::student, auth::actor::system());
	REQUIRE(author.has_value());
	const auto task_id    = db.create_task(minimal_task("Order parts"), author->user_id);
	const auto comment_id = db.post_comment(task_id, author->user_id, "said while a student", {});
	REQUIRE(comment_id != 0);

	auto                  now   = auth::capabilities_for(auth::role::student);
	const ui::actor_check check = [&now] { return std::optional<auth::capability_set>{now}; };
	tasks::comment_thread thread{db, task_id, now, check, author->user_id, users, media.path()};

	now = auth::capabilities_for(auth::role::parent);

	thread.set_body_for_test("Posted as a parent");
	thread.post_for_test();
	CHECK(db.comments_for(task_id).size() == 1);
	auto* const body_error = dynamic_cast<Wt::WText*>(find_by_id(&thread, "comment-body-error"));
	REQUIRE(body_error != nullptr);
	CHECK(body_error->text().toUTF8() ==
	      "You no longer have access to the task board, so the comment was not posted.");

	thread.perform_edit_for_test(comment_id, "rewritten as a parent");
	CHECK(db.comments_for(task_id).front().body == "said while a student");
	CHECK(render(thread).find("You no longer have access to the task board, so your change was not saved.") !=
	      std::string::npos);

	thread.perform_delete_for_test(comment_id);
	CHECK_FALSE(db.comments_for(task_id).front().is_deleted);
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&thread, "comment-thread-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() ==
	      "You no longer have access to the task board, so the comment was not deleted.");
	// Focused in place (ui::focus_in_place, in the browser after this
	// update), never with setFocus: the Delete that held the focus was
	// removed in the same redraw.
	CHECK_FALSE(summary->hasFocus());

	CHECK(thread.upload_attachment_for_test("drawing.png", valid_png(), "a drawing") ==
	      "You no longer have access to the task board, so nothing was attached.");
	CHECK(db.attachments_for(task_id).empty());
}

TEST_CASE("a copy's Activity links to its source", "[comment_thread][copy]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"comment-thread-copied"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     coach = users.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto source = db.create_task(minimal_task("Pack the crate"), coach->user_id);
	const auto copy =
	  db.copy_task(tasks::copy_request{.source_id = source, .title = "Copy of Pack the crate"}, coach->user_id);
	REQUIRE(copy.has_value());
	const auto held  = auth::capabilities_for(auth::role::coach);
	const auto label = ">#" + std::to_string(source) + "<";

	SECTION("on the task page")
	{
		tasks::comment_thread thread{db, *copy, held, fixed_actor(held), coach->user_id, users, {}};
		const auto            html = render(thread);
		CHECK(html.find("copied this from") != std::string::npos);
		const auto at = html.find("activity-task-link");
		REQUIRE(at != std::string::npos);
		const auto open = html.rfind('<', at);
		const auto tag  = html.substr(open, html.find('>', at) - open + 1);
		// The test environment has no deployment path: the address is relative.
		CHECK(tag.find("tasks/" + std::to_string(source) + "\"") != std::string::npos);
		CHECK(tag.find("target=") == std::string::npos);
		CHECK(html.find(label) != std::string::npos);
	}
	SECTION("in the quick look, in a new tab")
	{
		tasks::comment_thread thread{db, *copy, held, fixed_actor(held), coach->user_id,        users,
		                             {}, {},    {},   nullptr,           ui::own_links::new_tab};
		const auto            html = render(thread);
		const auto            at   = html.find("activity-task-link");
		REQUIRE(at != std::string::npos);
		const auto open = html.rfind('<', at);
		const auto tag  = html.substr(open, html.find('>', at) - open + 1);
		// The test environment has no deployment path: the address is relative.
		CHECK(tag.find("tasks/" + std::to_string(source) + "\"") != std::string::npos);
		CHECK(tag.find("target=\"_blank\"") != std::string::npos);
		CHECK(html.find("#" + std::to_string(source)) != std::string::npos);
	}
}
