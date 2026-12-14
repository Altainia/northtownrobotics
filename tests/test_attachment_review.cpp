#include <unistd.h>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#include "admin/attachment_review.hpp"
#include "admin_test_fixture.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/date_text.hpp"
#include "zone_scope.hpp"
#include "auth/role.hpp"
#include "tasks/attachment_guard.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"
#include "toast_capture.hpp"

namespace
{
	// editor_fixture (admin_test_fixture.hpp) plus the two things this screen
	// needs that no other admin screen does: a board with a task on it, and a
	// signed-in viewer whose capabilities decide whether the Remove control
	// is built at all.
	//
	// Extends the shared fixture rather than replacing it: render_context has
	// twenty members and three construction sites already, and a fourth
	// hand-rolled one is how one of them silently drifts.
	struct review_fixture
	{
		editor_fixture fixture{"attachment-review"};

		long long coach_id{0};
		long long student_id{0};
		long long task_a{0};

		review_fixture()
		{
			const auto coach = fixture.users.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system());
			REQUIRE(coach.has_value());
			coach_id = coach->user_id;

			const auto student =
			  fixture.users.create_user("ada", "Ada Nguyen", auth::role::student, auth::actor::system());
			REQUIRE(student.has_value());
			student_id = student->user_id;

			task_a = fixture.tasks_store.create_task(minimal_task("Rebuild the intake"), coach_id);
			REQUIRE(task_a != 0);

			// A coach by default: this screen's subject is the takedown, and
			// a viewer who cannot take anything down is the exception one
			// case below tests for explicitly.
			sign_in_as(auth::role::coach, coach_id, "Cass Reyes");
		}

		void sign_in_as(auth::role r, long long user_id, const std::string& display_name)
		{
			fixture.session.logged_in    = true;
			fixture.session.user_id      = user_id;
			fixture.session.display_name = display_name;
			fixture.session.user_role    = r;
			fixture.session.capabilities = auth::capabilities_for(r);
			// A signed-in session has a sign-in behind it; refresh_session checks.
			(void)fixture.users.create_session_token(fixture.session);
		}

		// A second task, for the cases that need a live row and an archived
		// one side by side. Not created up front: most cases want exactly one
		// task, and a stray second title in the rendered HTML is noise every
		// substring assertion then has to be careful of.
		long long add_task(const std::string& title)
		{
			const auto id = fixture.tasks_store.create_task(minimal_task(title), coach_id);
			REQUIRE(id != 0);
			return id;
		}

		void archive(long long task_id)
		{
			REQUIRE(
			  fixture.tasks_store.archive_task(task_id, fixture.tasks_store.find_task(task_id).value().version, coach_id)
			    .has_value());
		}

		// The row only. No file on disk — enough for every listing assertion,
		// and deliberately not enough for a takedown assertion, which needs
		// attach_with_file below.
		long long attach(const std::string& display_name, const std::string& alt_text,
		                 const std::string& kind = "jpeg")
		{
			return attach_to(task_a, display_name, alt_text, kind);
		}

		long long attach_to(long long task_id, const std::string& display_name, const std::string& alt_text,
		                    const std::string& kind = "jpeg")
		{
			const tasks::accepted_attachment accepted{kind, "fake-bytes", display_name};
			const auto id = fixture.tasks_store.add_attachment(task_id, student_id, accepted, alt_text);
			REQUIRE(id != 0);
			return id;
		}

		// Deletes the task row out from under an attachment, the way a hand
		// edit would, through a second independent session on the same file —
		// never through task_db's own write paths, which have no way to do
		// this. The orphan it leaves is what all_attachments() deliberately
		// surfaces with an empty title rather than hiding.
		void orphan_task(long long task_id)
		{
			Wt::Dbo::Session session;
			session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(fixture.db_path.string()));
			session.mapClass<tasks::task_record>("task");

			Wt::Dbo::Transaction t{session};
			auto                 row = session.find<tasks::task_record>().where("id = ?").bind(task_id).resultValue();
			REQUIRE(row);
			row.remove();
			t.commit();
		}

		// The row AND the file, written exactly where comment_thread's
		// store_attachment writes it: <media_dir>/tasks/<id>.<kind>. Both
		// halves matter for a takedown — one removed without the other is the
		// failure these cases exist to catch.
		long long attach_with_file(const std::string& display_name)
		{
			const auto id = attach(display_name, "");
			std::filesystem::create_directories(fixture.media_root / "tasks");
			std::ofstream out{stored_file(id), std::ios::binary};
			out << "fake-bytes";
			return id;
		}

		std::filesystem::path stored_file(long long id) const
		{
			return fixture.media_root / "tasks" / (std::to_string(id) + ".jpeg");
		}

		std::unique_ptr<Wt::WWidget> open()
		{
			auto ctx    = fixture.context();
			auto widget = admin::make_attachment_review(ctx);
			REQUIRE(widget != nullptr);
			return widget;
		}
	};

	// The <img> a row built for an image carries. Built as a plain container
	// with an "img" tag (the shape comment_thread uses), so the alt attribute
	// is this code's own doing and a test can read it back.
	Wt::WWidget* image_in(Wt::WWidget& root, const std::string& id)
	{
		return find_by_id<Wt::WWidget>(root, id);
	}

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

	// Strips write permission from <media_root>/tasks so the unlink inside
	// task_db::remove_attachment fails with EACCES -- the same technique
	// tests/test_manifest_writer.cpp and tests/test_people_editor.cpp use to
	// force a filesystem call to fail deterministically, and the same
	// locked_tasks_dir tests/test_comment_thread.cpp uses on the store side of
	// this. The destructor restores, so a REQUIRE that throws mid-test cannot
	// leave the directory unwritable for the fixture's own teardown -- which
	// means it must be declared AFTER the fixture it locks.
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

	void require_not_root()
	{
		if(::geteuid() == 0)
		{
			FAIL("running as root (uid 0): filesystem permissions are not enforced, so the unlink cannot be "
			     "forced to fail and this screen's partial-failure message goes unexercised. Run as a "
			     "non-root user.");
		}
	}

	std::string attribute(Wt::WWidget* widget, const std::string& name)
	{
		REQUIRE(widget != nullptr);
		auto* const web = dynamic_cast<Wt::WWebWidget*>(widget);
		REQUIRE(web != nullptr);
		return web->attributeValue(name).toUTF8();
	}
} // namespace

TEST_CASE("an empty board shows an empty state, not an empty page", "[attachment_review]")
{
	// A blank screen reads as broken. Say that there is nothing to review.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	auto           widget = f.open();

	CHECK(render(*widget).find("No files have been attached") != std::string::npos);
}

TEST_CASE("every attachment is listed with its alt text and its task", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	f.attach("photo.jpg", "Ada testing the intake");

	auto       widget = f.open();
	const auto html   = render(*widget);

	CHECK(html.find("Ada testing the intake") != std::string::npos);
	CHECK(html.find("photo.jpg") != std::string::npos);
	// Which task it belongs to, without having to open it.
	CHECK(html.find("Rebuild the intake") != std::string::npos);
	// And who put it there, which is who a reviewer asks about it.
	CHECK(html.find("Ada Nguyen") != std::string::npos);
}

TEST_CASE("an image renders as an image, from the attachment route", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("photo.jpg", "Ada testing the intake");

	auto widget = f.open();

	// The same "/attachment/<id>.<kind>" convention comment_thread uses and
	// attachment_resource parses — never a file path, which would bypass the
	// membership gate that route exists to run.
	CHECK(attribute(image_in(*widget, "attachment-thumb-" + std::to_string(id)), "src") ==
	      "/attachment/" + std::to_string(id) + ".jpeg");
}

TEST_CASE("an image with no alt text renders alt=\"\" and a filename caption", "[attachment_review]")
{
	// Alt text is optional here, unlike the media manifest whose startup gate
	// refuses an empty one. This is the exact shape comment_thread already
	// uses to stay axe-clean without inventing a description: an EXPLICIT
	// alt="" (axe flags an absent attribute, and accepts an empty one beside
	// adjacent visible text) plus a figcaption naming the file.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("photo.jpg", "");

	auto widget = f.open();

	auto* const img = image_in(*widget, "attachment-thumb-" + std::to_string(id));
	REQUIRE(img != nullptr);
	CHECK(attribute(img, "alt").empty());
	// Present, not merely empty: an absent alt attribute is what axe flags.
	CHECK(render(*widget).find("alt=\"\"") != std::string::npos);
	CHECK(render(*widget).find("photo.jpg") != std::string::npos);
}

TEST_CASE("a non-image is listed too, with its text", "[attachment_review]")
{
	// A document can carry a student's name in its filename just as a
	// photograph can, and a reviewer who only sees photographs misses it.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("ada-notes.pdf", "Season notes", "pdf");

	auto       widget = f.open();
	const auto html   = render(*widget);

	CHECK(html.find("ada-notes.pdf") != std::string::npos);
	CHECK(html.find("Season notes") != std::string::npos);
	// Never an <img> for something attachment_guard did not sniff as an
	// image.
	CHECK(image_in(*widget, "attachment-thumb-" + std::to_string(id)) == nullptr);
}

TEST_CASE("an archived task's attachment is listed and marked", "[attachment_review]")
{
	// Deliberate: archived tasks are where old photographs accumulate, and a
	// takedown request reaches for exactly those.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	f.attach("photo.jpg", "");
	REQUIRE(f.fixture.tasks_store
	          .archive_task(f.task_a, f.fixture.tasks_store.find_task(f.task_a).value().version, f.coach_id)
	          .has_value());

	auto       widget = f.open();
	const auto html   = render(*widget);

	CHECK(html.find("photo.jpg") != std::string::npos);
	CHECK(html.find("Archived") != std::string::npos);
}

TEST_CASE("a live task's attachment is NOT marked archived", "[attachment_review]")
{
	// The other half of the case above, and the half that was missing:
	// without it, `if(entry.task_archived)` hardcoded to true passes every
	// assertion in this file, on the one screen whose entire job is telling
	// old rows from current ones.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	f.attach("photo.jpg", "");

	auto       widget = f.open();
	const auto html   = render(*widget);

	REQUIRE(html.find("photo.jpg") != std::string::npos);
	CHECK(html.find("Archived") == std::string::npos);
}

TEST_CASE("the archived marker marks the archived row and only that one", "[attachment_review]")
{
	// Both rows on screen at once, so a marker that is right for one row and
	// wrong for the other cannot hide behind a whole-page substring search.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     task_b = f.add_task("Order parts");
	f.attach_to(f.task_a, "old.jpg", "");
	f.attach_to(task_b, "current.jpg", "");
	f.archive(f.task_a);

	auto       widget = f.open();
	const auto html   = render(*widget);

	REQUIRE(html.find("old.jpg") != std::string::npos);
	REQUIRE(html.find("current.jpg") != std::string::npos);
	// Exactly one. The intro paragraph says "archived tasks" in lower case,
	// so the capital is the marker's alone.
	CHECK(count_occurrences(html, "Archived") == 1);
}

TEST_CASE("an attachment whose task has gone still renders a link with a name", "[attachment_review]")
{
	// all_attachments() lists an orphaned attachment with an EMPTY title
	// rather than hiding it — deliberately, since that is precisely the
	// photograph a takedown request has the hardest time finding. Rendered
	// verbatim that is an <a> with no text: an axe `link-name` violation, and
	// a link a coach can neither see nor click.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("photo.jpg", "");
	f.orphan_task(f.task_a);

	REQUIRE(f.fixture.tasks_store.all_attachments().size() == 1);
	REQUIRE(f.fixture.tasks_store.all_attachments().front().task_title.empty());

	auto widget = f.open();

	auto* const link = find_by_id<Wt::WAnchor>(*widget, "attachment-task-" + std::to_string(id));
	REQUIRE(link != nullptr);
	// A name, whatever it says. An empty one is the violation.
	CHECK_FALSE(link->text().toUTF8().empty());
	// And it names WHICH task, so the row can still be traced.
	CHECK(link->text().toUTF8().find(std::to_string(f.task_a)) != std::string::npos);
	// The row itself is still listed, marker and all.
	CHECK(render(*widget).find("photo.jpg") != std::string::npos);
}

TEST_CASE("removing takes the row off the screen and the file off disk", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");
	REQUIRE(std::filesystem::exists(f.stored_file(id)));

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));
	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	CHECK(render(*widget).find("photo.jpg") == std::string::npos);
	CHECK(f.fixture.tasks_store.all_attachments().empty());
	// The row alone is not the takedown. The file is the thing somebody
	// asked to have removed.
	CHECK_FALSE(std::filesystem::exists(f.stored_file(id)));
}

TEST_CASE("a takedown whose unlink fails says so, and names the file still being served", "[attachment_review]")
{
	// The screen half of the finding pinned in tests/test_comment_thread.cpp.
	// The row goes; the bytes do not. attachment_resource serves
	// /attachment/<id>.<kind> straight off disk without reading the row, so
	// "The file was removed." would be false in the one case it matters --
	// and the row that was this screen's only way to LIST that file has just
	// gone, so nobody can reach it from here to try again.
	require_not_root();

	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("ada-at-competition.jpg");
	REQUIRE(std::filesystem::exists(f.stored_file(id)));

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));

	const locked_tasks_dir locked{f.fixture.media_root / "tasks"};
	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	const auto summary = text_of(*widget, "attachment-review-summary");
	// The error summary, not the live region: this is a failure, and
	// report() clears the live region so the two cannot stand side by side.
	CHECK(summary.find("takedown is NOT complete") != std::string::npos);
	// The path, because finishing the job by hand is the only route left.
	CHECK(summary.find(f.stored_file(id).string()) != std::string::npos);
	CHECK(test_support::toast_said().empty());

	// The file really is still there, and the row really is gone -- without
	// both, the message above would be describing a state that did not
	// happen.
	CHECK(std::filesystem::exists(f.stored_file(id)));
	CHECK(f.fixture.tasks_store.all_attachments().empty());
}

TEST_CASE("the reason field says who will read it and that it is permanent", "[attachment_review]")
{
	// "(optional)" alone was the whole label, and it hid two facts a coach
	// needs before typing. What lands here goes on the task's timeline as a
	// task_field_change row, and task_editor::rebuild_history() is
	// unconditional -- so EVERY use_task_board holder reads it, not only
	// coaches. And nothing in this codebase deletes a task_field_change or a
	// task_event: unlike a comment, which soft-deletes, this cannot be
	// edited or withdrawn afterwards by any screen. A coach honouring a
	// request about a student reaches for that student's name here by
	// reflex, which would publish a new permanent disclosure while removing
	// one.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("photo.jpg", "");

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));

	const auto html = render(*widget);
	CHECK(html.find("every member of the task board can read this") != std::string::npos);
	CHECK(html.find("cannot be edited or removed") != std::string::npos);
	CHECK(html.find("do not name a student here") != std::string::npos);
}

TEST_CASE("a viewer who stops holding take_down_attachments between the render and the confirm cannot remove",
          "[attachment_review]")
{
	// The screen reads permissions off the LIVE auth::session_data it holds
	// by reference, not off a capability_set copied at construction. Against
	// the copy this test cannot fail: re-running permissions_for() over a
	// frozen number yields the frozen number, and the board settings --
	// permissions_for()'s only other input -- do not mention
	// take_down_attachments at all, by design.
	//
	// The row is left alone here on purpose — this account really is a
	// student now, and the point is that the SESSION changing is enough. The
	// mirror case, where the row changes and the session does not, is the
	// revocation test at the end of this file.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");

	auto widget = f.open();
	// The confirm step is open, built while the viewer was still a coach.
	click(*widget, "attachment-remove-" + std::to_string(id));

	f.sign_in_as(auth::role::student, f.student_id, "Ada Nguyen");

	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	CHECK(text_of(*widget, "attachment-review-summary").find("no longer permitted") != std::string::npos);
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);
	CHECK(std::filesystem::exists(f.stored_file(id)));
}

TEST_CASE("removal asks for confirmation first", "[attachment_review]")
{
	// The file is unlinked and there is no undo, unlike a comment's soft
	// delete or a person's Unpublish. Pressing Remove once must not be
	// enough.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");

	auto widget = f.open();
	// The warning belongs to the confirm step, not to the resting screen —
	// otherwise this case passes on a screen with no confirm step at all.
	REQUIRE(render(*widget).find("cannot be undone") == std::string::npos);

	click(*widget, "attachment-remove-" + std::to_string(id));

	CHECK(std::filesystem::exists(f.stored_file(id)));
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);
	CHECK(render(*widget).find("cannot be undone") != std::string::npos);
}

TEST_CASE("cancelling the confirm step leaves the file alone", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));
	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-safe");

	CHECK(std::filesystem::exists(f.stored_file(id)));
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attachment-review-confirm");
	REQUIRE(dialog != nullptr);
	CHECK_FALSE(dialog->is_open());
}

TEST_CASE("the reason reaches the task's timeline", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));
	type_into(*widget, "attachment-remove-reason-" + std::to_string(id), "Parent asked us to");
	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	// events_for is oldest first, so the takedown is the last one.
	const auto events = f.fixture.tasks_store.events_for(f.task_a);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "attachment_removed");

	bool found = false;
	for(const auto& c: events.back().changes)
	{
		found = found || (c.field_name == "reason" && c.new_value == "Parent asked us to");
	}
	CHECK(found);
}

TEST_CASE("an archived task's attachment can be removed here", "[attachment_review]")
{
	// This screen is the caller that passes allow_archived. Without it the
	// page cannot serve its own purpose: the oldest photographs are on the
	// oldest, archived tasks.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");
	REQUIRE(f.fixture.tasks_store
	          .archive_task(f.task_a, f.fixture.tasks_store.find_task(f.task_a).value().version, f.coach_id)
	          .has_value());

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));
	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	CHECK(f.fixture.tasks_store.all_attachments().empty());
	CHECK_FALSE(std::filesystem::exists(f.stored_file(id)));
}

TEST_CASE("a viewer without take_down_attachments sees no Remove control", "[attachment_review]")
{
	// Belt to the route's braces: /admin is gated on administer_site, and
	// coach and admin are the only roles holding both that and
	// use_task_board — but the control's own guard must not depend on that
	// coincidence holding forever.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("photo.jpg", "");
	f.sign_in_as(auth::role::student, f.student_id, "Ada Nguyen");

	auto widget = f.open();

	// Still listed — looking is not taking down.
	CHECK(render(*widget).find("photo.jpg") != std::string::npos);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "attachment-remove-" + std::to_string(id)) == nullptr);
}

TEST_CASE("a failed removal does not leave the previous success standing beside it", "[attachment_review]")
{
	// The live region sits outside the container build() clears, precisely so
	// a message survives the rebuild that produced it. That is also how an
	// error summary ends up rendered next to "The file was removed." from the
	// press before it — a pair that reads as though the removal both worked
	// and did not.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     first  = f.attach_with_file("first.jpg");
	const auto     second = f.attach_with_file("second.jpg");

	auto widget = f.open();

	// One that succeeds, leaving the live region populated.
	click(*widget, "attachment-remove-" + std::to_string(first));
	click(*widget, "attachment-remove-confirm-" + std::to_string(first) + "-action");
	REQUIRE_FALSE(test_support::toast_said().empty());

	// Then one that loses the race: the confirm step is open when somebody
	// else takes the same file down.
	click(*widget, "attachment-remove-" + std::to_string(second));
	REQUIRE(
	  f.fixture.tasks_store.remove_attachment(second, f.coach_id, "", /*allow_archived=*/false, f.fixture.media_root)
	    .row_removed);
	click(*widget, "attachment-remove-confirm-" + std::to_string(second) + "-action");

	CHECK(text_of(*widget, "attachment-review-summary").find("no longer there") != std::string::npos);
	CHECK(test_support::toast_said().empty());
}

// ── Mid-session revocation ────────────────────────────────────────────────────

TEST_CASE("a coach demoted in the database cannot take a file down", "[attachment_review]")
{
	// Distinct from the case above, which changes the SESSION and leaves the
	// row alone. This one changes the ROW and leaves the session alone, which
	// is what another administrator's demotion actually looks like from
	// inside an already-open tab — and against a screen that only re-derives
	// permissions_for() over the frozen session it cannot fail.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");

	auto widget = f.open();
	// The confirm step is open, built while the row still said coach.
	click(*widget, "attachment-remove-" + std::to_string(id));

	f.fixture.demote(f.coach_id, auth::role::student);

	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	CHECK(text_of(*widget, "attachment-review-summary").find("access changed") != std::string::npos);
	// Nothing destroyed: the row and the bytes are both still there. There is
	// no undo for either, so this is the whole point of the check.
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);
	CHECK(std::filesystem::exists(f.stored_file(id)));
	CHECK_FALSE(f.fixture.signed_out);
}

TEST_CASE("a demotion takes the Remove control off the next render", "[attachment_review]")
{
	// What a demoted coach actually sees. handle_path refreshes the session
	// before it dispatches, so the next internal navigation renders under the
	// account's current authority.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach("photo.jpg", "A robot");

	{
		auto widget = f.open();
		REQUIRE(find_by_id<Wt::WPushButton>(*widget, "attachment-remove-" + std::to_string(id)) != nullptr);
	}

	f.fixture.demote(f.coach_id, auth::role::student);
	REQUIRE(f.fixture.users.refresh_session(f.fixture.session) == auth::refresh_result::refreshed);

	auto widget = f.open();
	CHECK(find_by_id<Wt::WPushButton>(*widget, "attachment-remove-" + std::to_string(id)) == nullptr);
}

TEST_CASE("a coach removed in the database is signed out, not refused", "[attachment_review]")
{
	// A refusal implies there is still somebody to refuse. Once the row is
	// gone there is not, and a tab left signed in as a deleted account —
	// merely unable to take files down — still believes it may do everything
	// else this session was ever granted.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("photo.jpg");

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));

	f.fixture.remove_account(f.coach_id);

	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);
	CHECK(std::filesystem::exists(f.stored_file(id)));
	CHECK(f.fixture.signed_out);
	CHECK_FALSE(f.fixture.session.logged_in);
	CHECK(f.fixture.session.capabilities == 0);
}

// ── The orphan report ────────────────────────────────────────────────────
//
// docs/known-issues.md's "Nothing scans media/tasks/ for orphans", closed on
// the screen a coach doing a takedown is already looking at. Detection only:
// there is deliberately no control here that removes an orphan, and the cases
// below pin that absence as hard as they pin the detection, because the
// media::scan precedent (which DOES prune rows on a clean scan) invites
// exactly the opposite instinct. See tasks/attachment_orphans.hpp.

TEST_CASE("a store in agreement says so in one quiet line", "[attachment_review]")
{
	// The ordinary state, and it must read as ordinary. A screen that shouts
	// about agreement teaches a coach to skip the section on the day it says
	// something else.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	f.attach_with_file("intake.jpg");

	auto widget = f.open();

	CHECK(text_of(*widget, "attachment-orphans-clean").find("in agreement") != std::string::npos);
	CHECK(text_of(*widget, "attachment-orphans-summary").empty());
	CHECK(find_by_id<Wt::WWidget>(*widget, "attachment-orphans-files") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "attachment-orphans-rows") == nullptr);
}

TEST_CASE("a board with no attachments and no folder is in agreement, not broken", "[attachment_review]")
{
	// media/tasks/ is created by the first upload rather than provisioned
	// (CLAUDE.md), so its absence is the normal state of a deployment that has
	// never used attachments -- not a fault to report.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	REQUIRE_FALSE(std::filesystem::exists(f.fixture.media_root / "tasks"));

	auto widget = f.open();

	CHECK(text_of(*widget, "attachment-orphans-clean").find("in agreement") != std::string::npos);
	CHECK(text_of(*widget, "attachment-orphans-summary").empty());
}

TEST_CASE("a file with no row is named on screen, with its full path", "[attachment_review]")
{
	// The severe direction: attachment_resource resolves this straight off
	// disk without reading a row, so it is live to every board member with
	// nothing in the database recording that it exists.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	f.attach_with_file("intake.jpg");
	std::filesystem::create_directories(f.fixture.media_root / "tasks");
	const auto stray = f.fixture.media_root / "tasks" / "999.jpeg";
	{
		std::ofstream out{stray, std::ios::binary};
		out << "fake-bytes";
	}

	auto widget = f.open();

	CHECK(text_of(*widget, "attachment-orphans-clean").empty());
	CHECK(text_of(*widget, "attachment-orphans-summary").find("1 thing does not match up") != std::string::npos);

	const auto page = render(*widget);
	// The full path, because settling this is a job done by hand on the
	// server -- the same reason the failed-takedown message carries one.
	CHECK(page.find(stray.string()) != std::string::npos);
	// ABOVE the list, not below it. A file whose row is gone is still being
	// served to the whole board, and a coach who came here to take something
	// down has to meet that before scrolling past every healthy row. Pinned
	// rather than left to the comment: moving the call below the list keeps
	// every other assertion in this file green.
	CHECK(page.find("Files on disk") < page.find("Attachments</h2>"));
	CHECK(page.find("still being served") != std::string::npos);
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "attachment-orphans-files") != nullptr);

	// Looking did not delete it. This is the whole position of the feature.
	CHECK(std::filesystem::exists(stray));
}

TEST_CASE("a row whose file is gone is named on screen, and the row survives", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	// attach() writes the row and no file, which is exactly the half a hand
	// edit (or a restore) leaves behind.
	const auto id = f.attach("lost.jpg", "");
	std::filesystem::create_directories(f.fixture.media_root / "tasks");

	auto widget = f.open();

	CHECK(text_of(*widget, "attachment-orphans-summary").find("1 thing does not match up") != std::string::npos);
	const auto page = render(*widget);
	CHECK(page.find("attachment " + std::to_string(id)) != std::string::npos);
	CHECK(page.find(f.stored_file(id).string()) != std::string::npos);
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "attachment-orphans-rows") != nullptr);

	// Reported, never pruned. media::scan removes rows the manifest no longer
	// names because the manifest is ITS source of truth; here the row is the
	// source of truth and the file is derived, so the same move would be
	// backwards -- and a database restored from a backup would lose rows for
	// files that had simply not been restored yet.
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);
}

TEST_CASE("a file under a name nothing here writes is reported rather than skipped", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	f.attach_with_file("intake.jpg");
	const auto stray = f.fixture.media_root / "tasks" / "half-an-upload.tmp";
	{
		std::ofstream out{stray, std::ios::binary};
		out << "partial";
	}

	auto widget = f.open();

	const auto page = render(*widget);
	CHECK(page.find("half-an-upload.tmp") != std::string::npos);
	CHECK(page.find("nothing on this site can") != std::string::npos);
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "attachment-orphans-unrecognised") != nullptr);
	CHECK(std::filesystem::exists(stray));
}

TEST_CASE("the orphan report offers no way to delete anything, and says so", "[attachment_review]")
{
	// The absence of a control is the design, not an unfinished edge, so it is
	// pinned: a coach shown a list of problems will reasonably look for a
	// button beside it, and its absence has to be an answer rather than a gap.
	// If a cleanup control is ever added it will be a deliberate decision with
	// its own confirm step -- and this case failing is what will say so.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     stray = f.fixture.media_root / "tasks";
	std::filesystem::create_directories(stray);
	{
		std::ofstream out{stray / "999.jpeg", std::ios::binary};
		out << "fake-bytes";
	}

	auto widget = f.open();

	const auto page = render(*widget);
	CHECK(page.find("Nothing here is cleaned up automatically") != std::string::npos);
	CHECK(page.find("no control that will do") != std::string::npos);
	// The board is empty, so the ONLY buttons a takedown-capable coach could
	// see on this screen are the per-attachment Remove controls -- of which
	// there are none. Any button at all here would be a new one, beside the
	// orphan list. (The screen's two popups, closed, hold their own Close
	// and close-question buttons, which are not on the page until opened.)
	auto* const confirm = find_by_id<ui::modal_dialog>(*widget, "attachment-review-confirm");
	auto* const look    = find_by_id<ui::modal_dialog>(*widget, "attachments-task-dialog");
	REQUIRE(confirm != nullptr);
	REQUIRE(look != nullptr);
	CHECK(count_occurrences(page, "<button") - count_occurrences(render(*confirm), "<button") -
	        count_occurrences(render(*look), "<button") ==
	      0);
	CHECK(std::filesystem::exists(stray / "999.jpeg"));
}

TEST_CASE("a takedown whose unlink fails leaves an orphan the same screen then names", "[attachment_review]")
{
	// The end-to-end shape of the worst of the three orphans
	// docs/known-issues.md records, now closing on itself. The row is
	// committed, the unlink fails, and remove_now() ends in build() -- so the
	// file it could not delete is listed by name on the very press that
	// reported the failure, which is the one moment the row that used to name
	// it has just gone.
	require_not_root();

	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id = f.attach_with_file("ada-at-competition.jpg");

	auto widget = f.open();
	click(*widget, "attachment-remove-" + std::to_string(id));

	// r-x: the directory can still be LISTED (so the orphan scan runs) but not
	// written (so the unlink fails). That is the state a uid mismatch on a
	// bind mount, or a read-only remount, actually produces.
	const locked_tasks_dir locked{f.fixture.media_root / "tasks"};
	click(*widget, "attachment-remove-confirm-" + std::to_string(id) + "-action");

	CHECK(text_of(*widget, "attachment-review-summary").find("takedown is NOT complete") != std::string::npos);
	// And the file is now in the orphan report, by name, on this same render.
	CHECK(text_of(*widget, "attachment-orphans-summary").find("does not match up") != std::string::npos);
	CHECK(render(*widget).find(f.stored_file(id).string()) != std::string::npos);
	CHECK(std::filesystem::exists(f.stored_file(id)));
}

TEST_CASE("an attachment's time is in the reader's format and the team's zone", "[attachment_review]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	team_zone_in_scope          zone{"America/Chicago"};

	review_fixture f;
	f.fixture.formats = display::date_format{display::date_order::day_first, true};
	f.attach("photo.jpg", "Ada testing the intake");
	const auto all = f.fixture.tasks_store.all_attachments();
	REQUIRE(all.size() == 1);

	auto       widget = f.open();
	const auto html   = render(*widget);

	const auto expected =
	  ui::short_when(all.front().created_at, f.fixture.formats, std::chrono::locate_zone("America/Chicago"));
	REQUIRE(!expected.empty());
	CHECK(html.find(" · " + expected + "<") != std::string::npos);
}

// ── Confirmation popups and the quick look ───────────────────────────────

TEST_CASE("Remove asks in the screen's popup, with the reason field, and only its action removes",
          "[attachment_review][confirm]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id      = f.attach_with_file("photo.jpg");
	const auto     id_text = std::to_string(id);

	auto widget = f.open();
	click(*widget, "attachment-remove-" + id_text);

	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attachment-review-confirm");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Remove this file?");
	const auto html = render(*dialog);
	CHECK(html.find("cannot be undone") != std::string::npos);
	CHECK(find_by_id<Wt::WFormWidget>(*dialog, "attachment-remove-reason-" + id_text) != nullptr);
	auto* const safe   = find_by_id<Wt::WPushButton>(*dialog, "attachment-remove-confirm-" + id_text + "-safe");
	auto* const action = find_by_id<Wt::WPushButton>(*dialog, "attachment-remove-confirm-" + id_text + "-action");
	REQUIRE(safe != nullptr);
	REQUIRE(action != nullptr);
	CHECK(safe->text().toUTF8() == "Cancel");
	CHECK(action->text().toUTF8() == "Confirm removal");
	CHECK(action->hasStyleClass("button-destructive"));
	// The row keeps its Remove: nothing is asked in place.
	CHECK(find_by_id<Wt::WWidget>(*widget, "attachment-remove-confirm-box-" + id_text) == nullptr);
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);

	click(*widget, "attachment-remove-confirm-" + id_text + "-action");
	CHECK_FALSE(dialog->is_open());
	CHECK(f.fixture.tasks_store.all_attachments().empty());
}

TEST_CASE("without JavaScript, Remove asks in the row, with the same ids", "[attachment_review][confirm]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     id      = f.attach_with_file("photo.jpg");
	const auto     id_text = std::to_string(id);

	auto widget = f.open();
	click(*widget, "attachment-remove-" + id_text);
	auto* const box = find_by_id<Wt::WWidget>(*widget, "attachment-remove-confirm-box-" + id_text);
	REQUIRE(box != nullptr);
	CHECK(render(*box).find("Remove this file?") != std::string::npos);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "attachment-remove-" + id_text) == nullptr);

	click(*widget, "attachment-remove-confirm-" + id_text + "-safe");
	CHECK(find_by_id<Wt::WWidget>(*widget, "attachment-remove-confirm-box-" + id_text) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*widget, "attachment-remove-" + id_text) != nullptr);
	CHECK(f.fixture.tasks_store.all_attachments().size() == 1);

	click(*widget, "attachment-remove-" + id_text);
	type_into(*widget, "attachment-remove-reason-" + id_text, "Asked to");
	click(*widget, "attachment-remove-confirm-" + id_text + "-action");
	CHECK(f.fixture.tasks_store.all_attachments().empty());
}

TEST_CASE("a live task's name opens it in the quick look; an archived one's is a plain link",
          "[attachment_review][quick_look]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     live_attachment = f.attach("live.jpg", "");
	const auto     old_task        = f.add_task("Old intake");
	const auto     old_attachment  = f.attach_to(old_task, "old.jpg", "");
	f.archive(old_task);

	auto        widget = f.open();
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attachments-task-dialog");
	REQUIRE(dialog != nullptr);
	CHECK_FALSE(dialog->is_open());

	// The archived task's name: the task page, and nothing opens in place.
	auto* const old_link = find_by_id<Wt::WAnchor>(*widget, "attachment-task-" + std::to_string(old_attachment));
	REQUIRE(old_link != nullptr);
	CHECK(old_link->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(old_task)));
	CHECK(render(*old_link).find("data-in-place") == std::string::npos);
	old_link->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(dialog->is_open());

	// A live task's name: still the task page's address, for a modified
	// click, a new tab and no JavaScript; a plain click opens the quick look.
	auto* const live_link = find_by_id<Wt::WAnchor>(*widget, "attachment-task-" + std::to_string(live_attachment));
	REQUIRE(live_link != nullptr);
	CHECK(live_link->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(f.task_a)));
	CHECK(render(*live_link).find("data-in-place") != std::string::npos);

	// A modified click is the browser's: nothing opens here.
	Wt::JavaScriptEvent ctrl{};
	ctrl.modifiers = Wt::KeyboardModifier::Control;
	live_link->clicked().emit(Wt::WMouseEvent{ctrl});
	CHECK_FALSE(dialog->is_open());

	live_link->clicked().emit(Wt::WMouseEvent{});
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Rebuild the intake");
	CHECK(find_by_id<Wt::WWidget>(*dialog, "save-task") != nullptr);
}

TEST_CASE("a task archived since the page was drawn says so in words that fit this page",
          "[attachment_review][quick_look]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	review_fixture f;
	const auto     attachment = f.attach("live.jpg", "");

	auto        widget = f.open();
	auto* const link   = find_by_id<Wt::WAnchor>(*widget, "attachment-task-" + std::to_string(attachment));
	REQUIRE(link != nullptr);

	// Archived after the page was drawn: the page still offers the link.
	f.archive(f.task_a);
	link->clicked().emit(Wt::WMouseEvent{});

	// This page lists archived tasks, so "no longer on the board" is wrong here.
	// Said in place: the link the reader pressed leads nowhere.
	const auto said = text_of(*widget, "attachment-review-summary");
	CHECK(said == "Rebuild the intake is archived or was deleted.");
	CHECK(said.find("board") == std::string::npos);
}
