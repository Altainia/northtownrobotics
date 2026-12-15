// test_review_flow — the review workflow in the editors (draft changes and
// review spec, "Review on the task board"): a student's Submit for review
// records a submission and makes a review task in Review; a coach's makes the
// submission and no task; Send back marks the draft, moves the task to In
// progress for the author and posts the note; Submit again moves it back;
// Publish, Discard draft and Delete archive it with their reasons.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <memory>
#include <functional>
#include <string>
#include <vector>

#include "admin_test_fixture.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_publish.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/worklist_pages.hpp"
#include "admin/page_editor.hpp"
#include "admin/live_payload.hpp"
#include "admin/review_flow.hpp"
#include "auth/capability.hpp"
#include "tasks/board_roster.hpp"
#include "tasks/review_link.hpp"
#include "toast_capture.hpp"
#include "widgets/modal_dialog.hpp"

namespace
{
	const auto page_kind = admin::entity_kind::page;

	struct people
	{
		long long coach{0};
		long long student{0};
	};

	// A coach (who grants drafting) and a student drafter; nobody signed in.
	people make_people(editor_fixture& fx)
	{
		const auto coach = fx.users.create_user("rivera", "Coach Rivera", auth::role::coach, auth::actor::system());
		REQUIRE(coach.has_value());
		const auto student = fx.users.create_user("ava", "Ava Quill", auth::role::student, auth::actor::system());
		REQUIRE(student.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(coach->user_id), student->user_id, true));
		return {.coach = coach->user_id, .student = student->user_id};
	}

	void sign_in(editor_fixture& fx, long long user_id)
	{
		REQUIRE(sign_in_for_test(fx.users, user_id, fx.session));
	}

	tasks::review_of review_of_page(long long id)
	{
		return tasks::review_of{"page", id};
	}

	// What the signed-in person's editor does at Submit for review: a typed
	// title, then the press.
	void submit_title(editor_fixture& fx, const std::string& title)
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "page-title", title);
		click(*ed, "save-draft");
		REQUIRE(fx.drafts.find(page_kind, fx.content.find_page("frc")->id).has_value());
	}

	// The draft's version now, as an editor opened now reads it (0 for none).
	int draft_version(editor_fixture& fx, long long page)
	{
		const auto draft = fx.drafts.find(page_kind, page);
		return draft.has_value() ? draft->version : 0;
	}

	bool has_comment(tasks::task_db& db, long long task_id, long long author, const std::string& body)
	{
		return std::ranges::any_of(db.comments_for(task_id), [&](const tasks::comment_entry& c) {
			return c.author_id == author && c.body == body && !c.is_deleted;
		});
	}
} // namespace

TEST_CASE("a student's Submit for review records submission 1 and makes one review task in Review")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-student-submit"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");

	const auto subs = fx.drafts.submissions(page_kind, page);
	REQUIRE(subs.size() == 1);
	CHECK(subs.front().number == 1);
	CHECK(subs.front().submitted_by == who.student);

	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());
	CHECK(task->task_status == tasks::status::review);
	CHECK(task->title == "Review: Draft of the FRC Team 5098 page");
	CHECK(task->description.find("(" + fx.context().site_url + "/admin/pages/frc/changes/submission/1)") !=
	      std::string::npos);
	CHECK_FALSE(fx.context().site_url.empty());
	CHECK(task->description.find(std::string{admin::review_access_note}) != std::string::npos);
	CHECK(task->type_id == fx.tasks_store.review_type_id().value_or(-1));
	// The author and every coach watch it.
	CHECK(fx.tasks_store.watch_for(who.student, task->id).watching());
	CHECK(fx.tasks_store.watch_for(who.coach, task->id).watching());
	CHECK(fx.tasks_store.list_tasks(false).size() == 1);
}

TEST_CASE("a coach's Submit for review records the submission and makes no task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-coach-submit"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.coach);
	submit_title(fx, "FRC, by the coach");

	const auto subs = fx.drafts.submissions(page_kind, page);
	REQUIRE(subs.size() == 1);
	CHECK(subs.front().submitted_by == who.coach);
	CHECK_FALSE(fx.tasks_store.review_task_for(review_of_page(page)).has_value());
	CHECK(fx.tasks_store.list_tasks(true).empty());
}

TEST_CASE("Send back marks the draft, moves the task to the author and posts the note; Submit moves it back")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	{
		auto       ctx = fx.context();
		const auto refusal =
		  admin::send_back(ctx, page_kind, page, "Please spell out the team number.", draft_version(fx, page));
		CHECK_FALSE(refusal.has_value());
	}
	const auto sent = fx.drafts.sent_back_of(page_kind, page);
	REQUIRE(sent.has_value());
	CHECK(sent->by == who.coach);
	const auto moved = fx.tasks_store.find_task(task->id);
	REQUIRE(moved.has_value());
	CHECK(moved->task_status == tasks::status::in_progress);
	CHECK(moved->assignee_ids == std::vector<long long>{who.student});
	CHECK(has_comment(fx.tasks_store, task->id, who.coach, "Please spell out the team number."));

	// Drafts waiting for review says so.
	{
		auto       ctx  = fx.context();
		const auto rows = admin::collect_draft_rows(ctx);
		REQUIRE(rows.size() == 1);
		CHECK(rows.front().sent_back);
		Wt::WContainerWidget list;
		admin::add_drafts_list(&list, rows, fx.formats);
		CHECK(text_of(list, "draft-sent-back-page-" + std::to_string(page)) == "Sent back");
	}

	// The editor's banner says who sent it back and links the task.
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		const auto html = render(*ed);
		CHECK(html.find("Sent back by Coach Rivera — ") != std::string::npos);
		CHECK(find_by_id<Wt::WWidget>(*ed, "sent-back-note") != nullptr);
		CHECK(find_by_id<Wt::WAnchor>(*ed, "sent-back-task") != nullptr);
	}

	// The student submits again: back to Review, no longer sent back.
	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098, spelled out");
	CHECK(fx.tasks_store.find_task(task->id)->task_status == tasks::status::review);
	CHECK_FALSE(fx.drafts.sent_back_of(page_kind, page).has_value());
	CHECK(fx.drafts.submissions(page_kind, page).size() == 2);
	CHECK(fx.tasks_store.find_task(task->id)->description.find("/changes/submission/2") != std::string::npos);
}

TEST_CASE("the editor's Send back… asks with a note and sends it back, in its popup and without JavaScript")
{
	const bool                 scripted = GENERATE(true, false);
	Wt::Test::WTestEnvironment env;
	env.setAjax(scripted);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-editor"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "send-back");
	CHECK(render(*ed).find("Send this draft back to Ava Quill?") != std::string::npos);
	// In the popup with scripts; in place at the top of the form without.
	auto* const host = find_by_id<Wt::WContainerWidget>(*ed, "editor-confirm-host");
	REQUIRE(host != nullptr);
	CHECK((find_by_id<Wt::WWidget>(*host, "send-back-note") != nullptr) == !scripted);
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed, "send-back-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open() == scripted);
	REQUIRE(find_by_id<Wt::WWidget>(*ed, "send-back-confirm-safe") != nullptr);
	type_into(*ed, "send-back-note", "One more look, please.");
	click(*ed, "send-back-confirm-action");

	CHECK(fx.drafts.sent_back_of(page_kind, page).has_value());
	CHECK(fx.tasks_store.find_task(task->id)->task_status == tasks::status::in_progress);
	CHECK(has_comment(fx.tasks_store, task->id, who.coach, "One more look, please."));
	CHECK(test_support::toast_said() == "Sent back to Ava Quill.");
	CHECK(find_by_id<Wt::WWidget>(*ed, "sent-back-note") != nullptr);
}

TEST_CASE("Send back… is offered to a coach only for a draft a student submitted")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-offered"};
	const auto                  who = make_people(fx);
	fx.add_page("frc", true);

	sign_in(fx, who.coach);
	submit_title(fx, "FRC, by the coach");
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		CHECK(find_by_id<Wt::WWidget>(*ed, "send-back") == nullptr);
	}
	sign_in(fx, who.student);
	submit_title(fx, "FRC, by the student");
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		// Never to the drafter.
		CHECK(find_by_id<Wt::WWidget>(*ed, "send-back") == nullptr);
	}
	sign_in(fx, who.coach);
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		CHECK(find_by_id<Wt::WWidget>(*ed, "send-back") != nullptr);
	}
}

TEST_CASE("Publish archives the review task with Published, and a later Send back finds no draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-publish"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page, {}, std::nullopt);
	REQUIRE(result.outcome == admin::publish_outcome::published);

	const auto closed = fx.tasks_store.find_task(task->id);
	REQUIRE(closed.has_value());
	CHECK(closed->is_archived);
	CHECK(closed->task_status == tasks::status::done);
	CHECK(has_comment(fx.tasks_store, task->id, who.coach, "Published"));

	// Review Focus 5: a Send back racing the publish (the publish's close
	// first) leaves the task archived and is refused.
	admin::close(ctx, page_kind, page, admin::review_reason_published, who.coach);
	const auto refusal = admin::send_back(ctx, page_kind, page, "Too late", draft_version(fx, page));
	REQUIRE(refusal.has_value());
	CHECK(*refusal == "There is no draft to send back.");
	CHECK(fx.tasks_store.find_task(task->id)->is_archived);
	CHECK_FALSE(fx.tasks_store.review_task_for(review_of_page(page)).has_value());
	CHECK_FALSE(has_comment(fx.tasks_store, task->id, who.coach, "Too late"));
}

TEST_CASE("Discard draft archives the review task with Draft discarded")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-discard"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	click(*ed, "discard-draft");
	click(*ed, "discard-draft-confirm");
	CHECK_FALSE(fx.drafts.find(page_kind, page).has_value());
	CHECK(fx.tasks_store.find_task(task->id)->is_archived);
	CHECK(has_comment(fx.tasks_store, task->id, who.coach, "Draft discarded"));
}

TEST_CASE("Delete archives the review task with Deleted, and a submit after the delete makes no task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-delete"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		click(*ed, "delete-page");
		click(*ed, "delete-page-confirm");
	}
	CHECK_FALSE(fx.content.find_page_by_id(page).has_value());
	CHECK(fx.tasks_store.find_task(task->id)->is_archived);
	CHECK(has_comment(fx.tasks_store, task->id, who.coach, "Deleted"));

	// A Submit whose item went meanwhile: no task is made for it.
	const auto           other = fx.add_page("later", true);
	admin::draft_payload payload;
	payload.snapshot_json = "{}";
	REQUIRE(fx.drafts.save(page_kind, other, payload, std::nullopt, who.student, 0) == admin::draft_save::saved);
	fx.content.delete_page(other);
	sign_in(fx, who.student);
	auto ctx = fx.context();
	CHECK_FALSE(admin::after_submit(ctx, page_kind, other, who.student).has_value());
	CHECK_FALSE(fx.tasks_store.review_task_for(review_of_page(other)).has_value());
}

TEST_CASE("Send back of a draft submitted before reviews existed makes its task for the draft's author")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-old-draft"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	// A draft with no submission and no task: saved as before this shipped.
	save_page_draft(fx, page, [](admin::page_snapshot& s) { s.page.title = "FRC, old"; }, {}, {}, who.student);

	sign_in(fx, who.coach);
	auto ctx = fx.context();
	CHECK_FALSE(admin::send_back(ctx, page_kind, page, "", draft_version(fx, page)).has_value());
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());
	CHECK(task->task_status == tasks::status::in_progress);
	CHECK(task->assignee_ids == std::vector<long long>{who.student});
	CHECK(task->title == "Review: Draft of the FRC, old page");
	// A blank note posts nothing.
	CHECK(fx.tasks_store.comments_for(task->id).empty());

	// A student may not send back.
	sign_in(fx, who.student);
	auto       student_ctx = fx.context();
	const auto refusal     = admin::send_back(student_ctx, page_kind, page, "", draft_version(fx, page));
	REQUIRE(refusal.has_value());
	CHECK_FALSE(refusal->empty());
}

TEST_CASE("Send back is offered and accepted only for an author who can still draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-author"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	const auto parent = fx.users.create_user("pat", "Pat Parent", auth::role::parent, auth::actor::system());
	REQUIRE(parent.has_value());
	const auto other_coach = fx.users.create_user("lee", "Coach Lee", auth::role::coach, auth::actor::system());
	REQUIRE(other_coach.has_value());
	const auto former = fx.users.create_user("max", "Max Former", auth::role::student, auth::actor::system());
	REQUIRE(former.has_value());

	const std::string refused = "The person who submitted this draft can no longer draft.";

	// A draft with no submission, saved by `author` (the author_of fallback).
	const auto expect_refused = [&](long long author, const std::string& what) {
		INFO(what);
		fx.drafts.discard(page_kind, page);
		save_page_draft(fx, page, [](admin::page_snapshot& s) { s.page.title = "FRC, old"; }, {}, {}, author);
		sign_in(fx, who.coach);
		{
			auto ctx = fx.context();
			auto ed  = admin::make_page_editor("frc", ctx);
			CHECK(find_by_id<Wt::WWidget>(*ed, "send-back") == nullptr);
			CHECK_FALSE(admin::review_state_of(ctx, page_kind, page, true).send_back_to.has_value());
		}
		auto       ctx     = fx.context();
		const auto refusal = admin::send_back(ctx, page_kind, page, "a note", draft_version(fx, page));
		REQUIRE(refusal.has_value());
		CHECK(*refusal == refused);
		CHECK_FALSE(fx.drafts.sent_back_of(page_kind, page).has_value());
		CHECK_FALSE(fx.tasks_store.review_task_for(review_of_page(page)).has_value());
	};

	// A parent (after the auth v2 migration: no drafting, no task board).
	expect_refused(parent->user_id, "a parent author");
	// A coach: their own work is never sent back.
	expect_refused(other_coach->user_id, "a coach author");
	// A student whose drafting grant has been removed.
	expect_refused(former->user_id, "a student without drafting");

	// A student who drafts: offered, and sent back.
	fx.drafts.discard(page_kind, page);
	save_page_draft(fx, page, [](admin::page_snapshot& s) { s.page.title = "FRC, old"; }, {}, {}, who.student);
	sign_in(fx, who.coach);
	auto ctx = fx.context();
	CHECK(admin::review_state_of(ctx, page_kind, page, true).send_back_to ==
	      std::optional<std::string>{"Ava Quill"});
	CHECK_FALSE(admin::send_back(ctx, page_kind, page, "", draft_version(fx, page)).has_value());
	CHECK(fx.drafts.sent_back_of(page_kind, page).has_value());
}

namespace
{
	// Sets the seam for one test and clears it however the test ends.
	struct seam_guard
	{
		explicit seam_guard(std::function<void()> f) { admin::testing::review_before_task_write = std::move(f); }
		~seam_guard() { admin::testing::review_before_task_write = nullptr; }
		seam_guard(const seam_guard&)            = delete;
		seam_guard& operator=(const seam_guard&) = delete;
	};

	// Every task, archived ones included, whose title starts "Review:".
	std::vector<tasks::task_entry> review_tasks(tasks::task_db& db)
	{
		std::vector<tasks::task_entry> out;
		for(auto& t: db.list_tasks(true))
		{
			if(t.title.starts_with("Review:"))
			{
				out.push_back(std::move(t));
			}
		}
		return out;
	}
} // namespace

TEST_CASE("a draft discarded while Submit writes its review task leaves no live review task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-submit-race"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	{
		// A coach's Discard draft lands between the checks and the task write:
		// its close found no task to archive.
		const seam_guard seam{[&] { REQUIRE(fx.drafts.discard(page_kind, page)); }};
		auto             ctx = fx.context();
		auto             ed  = admin::make_page_editor("frc", ctx);
		type_into(*ed, "page-title", "FRC Team 5098");
		click(*ed, "save-draft");
	}
	CHECK_FALSE(fx.drafts.find(page_kind, page).has_value());
	CHECK_FALSE(fx.tasks_store.review_task_for(review_of_page(page)).has_value());
	const auto all = review_tasks(fx.tasks_store);
	REQUIRE(all.size() == 1);
	CHECK(all.front().is_archived);
	CHECK(has_comment(fx.tasks_store, all.front().id, who.student, "Draft discarded"));
}

TEST_CASE("a draft discarded while Send back moves its task leaves no live review task, and says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-race"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	auto ctx = fx.context();
	{
		const seam_guard seam{[&] { REQUIRE(fx.drafts.discard(page_kind, page)); }};
		const auto refusal = admin::send_back(ctx, page_kind, page, "Please fix the title.", draft_version(fx, page));
		REQUIRE(refusal.has_value());
		CHECK(*refusal == "There is no draft to send back.");
	}
	// Never left In progress for a draft that is gone: archived.
	CHECK_FALSE(fx.tasks_store.review_task_for(review_of_page(page)).has_value());
	const auto now = fx.tasks_store.find_task(task->id);
	REQUIRE(now.has_value());
	CHECK(now->is_archived);
	CHECK_FALSE(fx.drafts.sent_back_of(page_kind, page).has_value());
	CHECK_FALSE(has_comment(fx.tasks_store, task->id, who.coach, "Please fix the title."));
}

TEST_CASE("after_submit and close act for their caller's actor and never end the sign-in themselves")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-no-recheck"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	// The submit was written while signed in; the sign-in ends before the
	// review task is: the task is still made, and nothing is retired here.
	sign_in(fx, who.student);
	admin::draft_payload payload;
	payload.snapshot_json = "{}";
	REQUIRE(fx.drafts.save(page_kind, page, payload, std::nullopt, who.student, 0) == admin::draft_save::saved);
	fx.session.token_hash = "ended-elsewhere";
	{
		auto ctx = fx.context();
		CHECK_FALSE(admin::after_submit(ctx, page_kind, page, who.student).has_value());
	}
	CHECK_FALSE(fx.signed_out);
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	// Discard draft committed while signed in; the close after it still
	// archives the task, for the coach who discarded.
	sign_in(fx, who.coach);
	REQUIRE(fx.drafts.discard(page_kind, page));
	fx.session.token_hash = "ended-elsewhere";
	{
		auto ctx = fx.context();
		admin::close(ctx, page_kind, page, admin::review_reason_discarded, who.coach);
	}
	CHECK_FALSE(fx.signed_out);
	CHECK(fx.tasks_store.find_task(task->id)->is_archived);
	CHECK(has_comment(fx.tasks_store, task->id, who.coach, "Draft discarded"));
}

TEST_CASE("a Send back whose task step fails puts the earlier mark back with its own sender and time")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-put-mark-back"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);
	const auto other = fx.users.create_user("lee", "Coach Lee", auth::role::coach, auth::actor::system());
	REQUIRE(other.has_value());

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	REQUIRE(fx.tasks_store.review_task_for(review_of_page(page)).has_value());
	// Sent back three days ago by Coach Lee.
	const auto then = Wt::WDateTime::currentDateTime().addDays(-3);
	REQUIRE(fx.drafts.set_sent_back(page_kind, page, other->user_id, draft_version(fx, page), then) ==
	        admin::sent_back_write::marked);

	sign_in(fx, who.coach);
	auto ctx = fx.context();
	{
		// The task step fails: the database refuses every change to a task.
		const seam_guard seam{[&] {
			Wt::Dbo::Session raw;
			raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(fx.db_path.string()));
			Wt::Dbo::Transaction t{raw};
			raw.execute("create trigger refuse_task before update on task begin select raise(abort, 'refused'); end");
			t.commit();
		}};
		const auto       refusal = admin::send_back(ctx, page_kind, page, "", draft_version(fx, page));
		REQUIRE(refusal.has_value());
		CHECK(*refusal ==
		      "The review task could not be updated, so the draft was not sent back. Try again in a moment.");
	}
	const auto back = fx.drafts.sent_back_of(page_kind, page);
	REQUIRE(back.has_value());
	CHECK(back->by == other->user_id);
	CHECK(back->at.toTime_t() == then.toTime_t());

	// Nothing the failed step queued reaches the database later: the next
	// read of the board (the editor's rebuild asks for the task) finds the
	// task as it was, in Review, assigned to nobody, and nobody told.
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(fx.db_path.string()));
		Wt::Dbo::Transaction t{raw};
		raw.execute("drop trigger refuse_task");
		t.commit();
	}
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());
	CHECK(task->task_status == tasks::status::review);
	CHECK(task->assignee_ids.empty());
	// A later write on the same store commits only its own change.
	REQUIRE(fx.tasks_store.post_comment(task->id, who.coach, "Looking now.",
	                                    tasks::board_roster(fx.users, who.coach)) != 0);
	const auto again = fx.tasks_store.find_task(task->id);
	REQUIRE(again.has_value());
	CHECK(again->task_status == tasks::status::review);
	CHECK(again->assignee_ids.empty());
	for(const auto& n: fx.tasks_store.notifications_for(who.student, true, 0, 50))
	{
		CHECK(n.kind != "assigned");
	}
}

TEST_CASE("a Submit landing between Send back's mark and its task step leaves the task in Review")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-resubmit-race"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	sign_in(fx, who.coach);
	auto       ctx    = fx.context();
	const auto opened = draft_version(fx, page);
	{
		// The student's Submit (its save, which clears the coach's mark, and
		// its review step) lands after the mark, before the task moves.
		bool             once = false;
		const seam_guard seam{[&] {
			if(once)
			{
				return;
			}
			once             = true;
			const auto draft = fx.drafts.find(page_kind, page);
			REQUIRE(draft.has_value());
			const auto live = admin::live_payload(ctx, page_kind, page, &draft->payload);
			REQUIRE(live.has_value());
			REQUIRE(fx.drafts.save(page_kind, page, draft->payload, draft->version, who.student, 0, {},
			                       admin::submission_record{.live = *live, .submitter = who.student}) ==
			        admin::draft_save::saved);
			CHECK_FALSE(admin::after_submit(ctx, page_kind, page, who.student).has_value());
		}};
		const auto       refusal = admin::send_back(ctx, page_kind, page, "Please fix the title.", opened);
		REQUIRE(refusal.has_value());
		CHECK(*refusal == "The draft changed since you opened it. Nothing was sent back.");
	}
	CHECK_FALSE(fx.drafts.sent_back_of(page_kind, page).has_value());
	const auto now = fx.tasks_store.find_task(task->id);
	REQUIRE(now.has_value());
	CHECK(now->task_status == tasks::status::review);
	CHECK(now->assignee_ids.empty());
	CHECK_FALSE(has_comment(fx.tasks_store, task->id, who.coach, "Please fix the title."));
}

TEST_CASE("a Send back over a draft submitted again since the coach opened it is refused and says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-changed"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);

	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098");
	const auto task = fx.tasks_store.review_task_for(review_of_page(page));
	REQUIRE(task.has_value());

	// The coach opens the editor; the student submits again meanwhile.
	sign_in(fx, who.coach);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	sign_in(fx, who.student);
	submit_title(fx, "FRC Team 5098, again");
	sign_in(fx, who.coach);
	click(*ed, "send-back");
	click(*ed, "send-back-confirm-action");

	CHECK(render(*ed).find("The draft changed since you opened it. Nothing was sent back.") != std::string::npos);
	CHECK_FALSE(fx.drafts.sent_back_of(page_kind, page).has_value());
	CHECK(fx.tasks_store.find_task(task->id)->task_status == tasks::status::review);
}

TEST_CASE("a coach is told why a draft whose author can no longer draft cannot be sent back")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"review-send-back-unavailable"};
	const auto                  who  = make_people(fx);
	const auto                  page = fx.add_page("frc", true);
	const auto parent = fx.users.create_user("pat", "Pat Parent", auth::role::parent, auth::actor::system());
	REQUIRE(parent.has_value());
	const auto other_coach = fx.users.create_user("lee", "Coach Lee", auth::role::coach, auth::actor::system());
	REQUIRE(other_coach.has_value());

	const auto note_for = [&](long long author) {
		fx.drafts.discard(page_kind, page);
		save_page_draft(fx, page, [](admin::page_snapshot& s) { s.page.title = "FRC, old"; }, {}, {}, author);
		sign_in(fx, who.coach);
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		return find_by_id<Wt::WWidget>(*ed, "send-back-unavailable") != nullptr ? text_of(*ed, "send-back-unavailable")
		                                                                        : std::string{};
	};

	// A parent who drafted before the auth v2 migration.
	CHECK(note_for(parent->user_id) == "Pat Parent can no longer draft, so this draft cannot be sent back.");
	// A coach's own work is never sent back, and there is nothing to explain.
	CHECK(note_for(other_coach->user_id).empty());
	// A student who drafts: Send back… instead.
	CHECK(note_for(who.student).empty());

	// Never to the drafter themselves.
	save_page_draft(fx, page, [](admin::page_snapshot& s) { s.page.title = "FRC, newer"; }, {}, {}, parent->user_id);
	sign_in(fx, who.student);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	CHECK(find_by_id<Wt::WWidget>(*ed, "send-back-unavailable") == nullptr);
}

TEST_CASE("the review task's description links the changes absolutely, and relatively with no site address")
{
	CHECK(admin::review_description("https://example.org/", "/admin/pages/frc/changes/submission/2") ==
	      "[See what this draft changes](https://example.org/admin/pages/frc/changes/submission/2)\n\n" +
	        std::string{admin::review_access_note});
	CHECK(admin::review_description("", "/admin/pages/frc/changes/draft") ==
	      "[See what this draft changes](/admin/pages/frc/changes/draft)\n\n" +
	        std::string{admin::review_access_note});
}
