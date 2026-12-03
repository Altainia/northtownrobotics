#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin_test_fixture.hpp"
#include "admin/draft_editor_frame.hpp"
#include "widgets/modal_dialog.hpp"

#include <Wt/WAnchor.h>

namespace
{
	admin::frame_words page_words()
	{
		return {.kind_noun    = "page",
		        .this_heading = "This page",
		        .delete_label = "Delete page…",
		        .publish_id   = "publish-page",
		        .this_id      = "this-page"};
	}

	admin::draft_entry a_draft(long long saved_by)
	{
		admin::draft_entry draft;
		draft.saved_by = saved_by;
		draft.saved_at = Wt::WDateTime::currentDateTime();
		draft.version  = 3;
		return draft;
	}

	// A form, the screen's confirmation popup and the frame over them, as
	// an editor's constructor builds them.
	struct frame_fixture
	{
		editor_fixture              fx{"draft-editor-frame"};
		render_context              ctx{fx.context()};
		Wt::WContainerWidget*       form;
		ui::modal_dialog*           dialog;
		std::unique_ptr<admin::draft_editor_frame> frame;
		int                         previews{0};

		explicit frame_fixture(Wt::WApplication& app, admin::frame_words words = page_words()):
		  form{app.root()->addNew<Wt::WContainerWidget>()},
		  dialog{app.root()->addNew<ui::modal_dialog>("editor-dialog", "Confirm")},
		  frame{std::make_unique<admin::draft_editor_frame>(form, "page-editor-form", std::move(words), *dialog, ctx)}
		{
		}

		admin::frame_state state(bool publisher, bool with_draft) const
		{
			return {.live         = true,
			        .draft        = with_draft ? std::optional{a_draft(fx.session.user_id)} : std::nullopt,
			        .publisher    = publisher,
			        .may_delete   = true,
			        .preview_path = "/admin/pages/frc/preview"};
		}

		void add_bar(const admin::frame_state& state)
		{
			frame->add_bar(form, state, [] {}, [] {}, [](int) {}, [this] { ++previews; });
		}
	};
}

TEST_CASE("bar for a drafter has Save draft and Preview, no Publish")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	f.add_bar(f.state(false, true));

	auto* const save = find_by_id<Wt::WPushButton>(*f.form, "save-draft");
	REQUIRE(save != nullptr);
	CHECK(save->text().toUTF8() == "Save draft");
	CHECK(f.frame->save_button() == save);
	// The one action a drafter's screen is for.
	CHECK(save->hasStyleClass("button-primary"));
	// A button the server answers (preview-unsaved spec), never a link the
	// browser follows: a press asks whether anything is unsaved.
	auto* const preview = find_by_id<Wt::WPushButton>(*f.form, "preview-draft");
	REQUIRE(preview != nullptr);
	CHECK(preview->text().toUTF8() == "Preview");
	CHECK(preview->hasStyleClass("button-secondary"));
	CHECK(find_by_id<Wt::WAnchor>(*f.form, "preview-draft") == nullptr);
	preview->clicked().emit(Wt::WMouseEvent{});
	CHECK(f.previews == 1);
	CHECK(find_by_id<Wt::WPushButton>(*f.form, "publish-page") == nullptr);
	CHECK(f.frame->publish_button() == nullptr);
}

TEST_CASE("bar for a publisher with a draft labels Publish draft…")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	f.add_bar(f.state(true, true));

	auto* const publish = find_by_id<Wt::WPushButton>(*f.form, "publish-page");
	REQUIRE(publish != nullptr);
	CHECK(f.frame->publish_button() == publish);
	// The server's own text is what a browser without JavaScript keeps;
	// the clean label is what form_dirty.js shows with it.
	CHECK(publish->text().toUTF8() == "Publish…");
	CHECK(publish->attributeValue("data-clean-label").toUTF8() == "Publish draft…");
	CHECK(publish->attributeValue("data-dirty-label").toUTF8() == "Save & publish…");
	CHECK(find_by_id<Wt::WPushButton>(*f.form, "discard-draft") != nullptr);
	CHECK(f.frame->save_button()->hasStyleClass("button-secondary"));
}

TEST_CASE("banner absent without a draft")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	f.frame->add_banner(f.form, f.state(true, false));

	CHECK(find_by_id<Wt::WWidget>(*f.form, "draft-banner") == nullptr);
	CHECK(f.form->count() == 0);
}

TEST_CASE("banner for an unreadable draft says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	auto state             = f.state(true, true);
	state.draft_unreadable = true;
	// Never "older" for a draft that could not be read.
	state.draft_older = true;
	f.frame->add_banner(f.form, state);

	CHECK(text_of(*f.form, "draft-banner-text") ==
	      "The saved draft could not be read, so this shows the live page. Save draft replaces it.");
	CHECK(find_by_id<Wt::WWidget>(*f.form, "draft-banner-older") == nullptr);
	CHECK(find_by_id<Wt::WAnchor>(*f.form, "draft-banner-preview") != nullptr);
}

TEST_CASE("banner names the kind: a robot's live robot has not changed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app,
	                             {.kind_noun    = "robot",
	                              .this_heading = "This robot",
	                              .delete_label = "Delete robot…",
	                              .publish_id   = "publish-robot",
	                              .this_id      = "this-robot"}};

	auto state        = f.state(true, true);
	state.draft_older = true;
	f.frame->add_banner(f.form, state);

	const auto words = text_of(*f.form, "draft-banner-text");
	CHECK(words.starts_with("Draft — you saved this "));
	CHECK(words.ends_with(". The live robot has not changed."));
	CHECK(text_of(*f.form, "draft-banner-older") ==
	      "The robot has changed since this draft was started. Publishing the draft replaces the current robot.");
}

TEST_CASE("ask without Ajax fills #editor-confirm with the question, Keep editing and the confirm button")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	frame_fixture    f{app};

	auto* const host = f.frame->add_confirm_host(f.form);
	REQUIRE(host->id() == "editor-confirm-host");

	int confirmed = 0;
	f.frame->ask({.title         = "Delete thing",
	              .question      = "Delete the thing?",
	              .confirm_label = "Delete thing",
	              .confirm_id    = "delete-thing-confirm",
	              .action        = [&confirmed] { ++confirmed; }});

	CHECK_FALSE(f.dialog->is_open());
	auto* const box = find_by_id<Wt::WContainerWidget>(*host, "editor-confirm");
	REQUIRE(box != nullptr);
	CHECK(box->attributeValue("role").toUTF8() == "group");
	CHECK(text_of(*box, "editor-confirm-question") == "Delete the thing?");
	auto* const keep = find_by_id<Wt::WPushButton>(*box, "confirm-keep");
	REQUIRE(keep != nullptr);
	CHECK(keep->text().toUTF8() == "Keep editing");
	auto* const yes = find_by_id<Wt::WPushButton>(*box, "delete-thing-confirm");
	REQUIRE(yes != nullptr);
	CHECK(yes->text().toUTF8() == "Delete thing");

	click(*host, "delete-thing-confirm");
	CHECK(confirmed == 1);
	// Asked and answered: the box is gone.
	CHECK(host->count() == 0);
}

TEST_CASE("a popup closed without its confirm forgets the question, so a late confirm press does nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	int confirmed = 0;
	f.frame->ask({.title         = "Delete thing",
	              .question      = "Delete the thing?",
	              .confirm_label = "Delete thing",
	              .confirm_id    = "delete-thing-confirm",
	              .action        = [&confirmed] { ++confirmed; }});
	REQUIRE(f.dialog->is_open());
	auto* const yes = find_by_id<Wt::WPushButton>(*f.dialog->content(), "delete-thing-confirm");
	REQUIRE(yes != nullptr);

	// Closed some other way (Escape, Close, outside): the question goes.
	f.dialog->close();
	yes->clicked().emit(Wt::WMouseEvent{});
	CHECK(confirmed == 0);
}

TEST_CASE("this block for a drafter has no Unpublish or Delete")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	f.frame->add_this_block(f.form, f.state(false, true), [] {}, [] {}, "Unpublish?", "Delete?");

	REQUIRE(find_by_id<Wt::WContainerWidget>(*f.form, "this-page") != nullptr);
	CHECK(text_of(*f.form, "page-state-text") == "This page is live on the site.");
	CHECK(find_by_id<Wt::WPushButton>(*f.form, "unpublish-page") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*f.form, "delete-page") == nullptr);
}

TEST_CASE("this block for a publisher asks before Unpublish and Delete")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	frame_fixture              f{app};

	int deleted = 0;
	f.frame->add_this_block(f.form, f.state(true, false), [] {}, [&deleted] { ++deleted; }, "Unpublish?",
	                        "Delete the page 'frc'?");
	REQUIRE(find_by_id<Wt::WPushButton>(*f.form, "unpublish-page") != nullptr);
	REQUIRE(find_by_id<Wt::WPushButton>(*f.form, "delete-page") != nullptr);

	click(*f.form, "delete-page");
	REQUIRE(f.dialog->is_open());
	CHECK(f.dialog->title() == "Delete page");
	CHECK(text_of(*f.dialog, "editor-confirm-question") == "Delete the page 'frc'?");
	CHECK(deleted == 0);
	click(*f.dialog, "delete-page-confirm");
	CHECK(deleted == 1);
	CHECK_FALSE(f.dialog->is_open());
}
