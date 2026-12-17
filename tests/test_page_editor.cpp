#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <filesystem>
#include <set>
#include <string>

#include "admin_test_fixture.hpp"
#include "md_toolbar_check.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/section_list.hpp"
#include "attendance/team_clock.hpp"
#include "widgets/date_text.hpp"
#include "admin/history_view.hpp"
#include "admin/page_order.hpp"
#include "admin/draft_publish.hpp"
#include "auth/capability.hpp"
#include "widgets/modal_dialog.hpp"
#include "content/section_types.hpp"
#include "put_copy.hpp"
#include "toast_capture.hpp"

#include <Wt/Dbo/backend/Sqlite3.h>

TEST_CASE("the page list shows Live, Not on site and Draft as text, not colour")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.add_page("home", true);
	const auto alumni = fx.add_page("alumni", false);

	auto ctx = fx.context();
	{
		auto       list = admin::make_page_list(ctx);
		const auto html = render(*list);

		CHECK(html.find("home") != std::string::npos);
		CHECK(html.find("alumni") != std::string::npos);
		// The words. A green dot alone fails WCAG 1.4.1 and is invisible to
		// a screen reader.
		CHECK(html.find(">Live<") != std::string::npos);
		CHECK(html.find(">Not on site<") != std::string::npos);
		CHECK(html.find(">Draft<") == std::string::npos);
	}

	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(admin::page_snapshot{*fx.content.find_page_by_id(alumni), {}});
	REQUIRE(fx.drafts.save(admin::entity_kind::page, alumni, payload, std::nullopt, 1, 0) ==
	        admin::draft_save::saved);
	auto       list = admin::make_page_list(ctx);
	const auto html = render(*list);
	CHECK(html.find(">Draft<") != std::string::npos);
}

TEST_CASE("the editor shows a body field for authored types only")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page     = fx.add_page("frc", true);
	const auto     authored = fx.add_section(page, 1, "text");
	const auto     rendered = fx.add_section(page, 2, "staff");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The text section gets a body field; the staff section does not,
	// because staff renders from the media store and has nothing in
	// Section.body. Offering the field would invite a coach to type copy
	// that appears nowhere.
	//
	// Built from the ids the database actually issued. Spelling them
	// "section-1-" and "section-2-" would pass on a fresh database whether the
	// editor keyed on the row id or on the ordinal, which are the same two
	// numbers here and diverge the moment anything is reordered or deleted.
	CHECK(html.find("section-" + std::to_string(authored) + "-body") != std::string::npos);
	CHECK(html.find("section-" + std::to_string(rendered) + "-body") == std::string::npos);

	// The body is a Markdown field, with the toolbar (ui::md_editor).
	const auto body = "section-" + std::to_string(authored) + "-body";
	test_support::check_md_toolbar(html, body, body);
}

TEST_CASE("a gallery section labels its asset_key field as an album")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page = fx.add_page("media", true);
	fx.add_section(page, 1, "gallery");
	fx.add_section(page, 2, "hero");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("media", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The one column overload in the model: render_gallery hands
	// section.asset_key to media_db::load_album. Labelling it "Asset key"
	// would be actively misleading, and typing a real asset key into it
	// yields an empty gallery with no error at all.
	CHECK(html.find("Album") != std::string::npos);
	CHECK(html.find("Asset key") != std::string::npos);
}

TEST_CASE("the editor offers every registered section type")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// Driven from the registry, so a type added there appears here without
	// touching this file — which is the point of having a registry.
	for(const auto& info: content::section_types)
	{
		INFO("type label: " << info.label);
		CHECK(html.find(std::string{info.label}) != std::string::npos);
	}
}

TEST_CASE("the page editor draws Page details under the id a worklist's Edit lands on")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.add_page("frc", true);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	auto* const details = find_by_id<Wt::WWidget>(*ed, std::string{admin::page_details_anchor});
	REQUIRE(details != nullptr);
	const auto html = render(*details);
	CHECK(html.find("Page details") != std::string::npos);
	CHECK(html.find("page-slug") != std::string::npos);
}

TEST_CASE("an unknown slug yields no editor")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	auto           ctx = fx.context();

	// Routing turns null into the site's 404 rather than an empty frame.
	CHECK(admin::make_page_editor("no-such-page", ctx) == nullptr);
}

TEST_CASE("a page title containing markup is stored and rendered as text")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	page_entry     p;
	p.slug      = "frc";
	p.title     = "<script>alert(1)</script>Robotics";
	p.nav_label = "FRC";
	p.published = true;
	p.id        = fx.content.add_page(p);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// WText sanitises inside setText() against whatever format is current
	// at that instant, so setText()-then-setTextFormat(Plain) silently drops
	// flagged content from the STORED string. This branch's predecessor
	// shipped that ordering four times. The title survives intact and
	// escaped.
	CHECK(html.find("&lt;script&gt;") != std::string::npos);
	CHECK(html.find("<script>alert(1)</script>") == std::string::npos);

	const auto reloaded = fx.content.find_page_by_id(p.id);
	REQUIRE(reloaded.has_value());
	CHECK(reloaded->title == "<script>alert(1)</script>Robotics");
}

TEST_CASE("a change summary names what actually changed")
{
	admin::page_snapshot before;
	before.page.slug      = "frc";
	before.page.title     = "FRC";
	before.page.published = false;

	admin::page_snapshot after = before;
	after.page.title           = "FRC Team 5098";
	after.page.published       = true;

	// The history screen is only useful if a row says what happened. "Edited
	// page" on every row is a log, not a history.
	const auto summary = admin::describe_page_change(before, after);
	CHECK(summary.find("title") != std::string::npos);
	CHECK(summary.find("published") != std::string::npos);

	// An unchanged snapshot still produces a non-empty summary rather than
	// an empty cell — a save that changed nothing is worth seeing.
	CHECK_FALSE(admin::describe_page_change(before, before).empty());
}

// ── Drafts (drafts spec §3, §7) ───────────────────────────────────────────────
//
// The editor no longer writes the live page: Save draft, Add section and
// Delete section all write the page's one draft row, and the live page changes
// only at Publish (Task 9). Each case below was confirmed to fail with the
// behaviour it covers removed.

namespace
{
	// A section with content in it, so a snapshot assertion has something to
	// look for.
	long long add_filled_section(editor_fixture& fx, long long page_id, int ordinal, const std::string& heading)
	{
		section_entry s;
		s.page_id = page_id;
		s.ordinal = ordinal;
		s.type    = "text";
		s.heading = heading;
		s.body    = "Body of " + heading;
		return fx.content.add_section(s);
	}

	// A student holding the "May draft site content" grant, signed in.
	long long sign_in_drafter(editor_fixture& fx, const std::string& display_name = "Ava Quill")
	{
		const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
		REQUIRE(granter.has_value());
		const auto created = fx.users.create_user("drafter", display_name, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), created->user_id, true));
		REQUIRE(sign_in_for_test(fx.users, created->user_id, fx.session));
		REQUIRE(auth::can(fx.session.capabilities, auth::capability::draft_content));
		return created->user_id;
	}

	// The page's draft, parsed. Fails the test when there is none.
	admin::page_snapshot draft_of(editor_fixture& fx, long long page_id)
	{
		const auto draft = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(draft.has_value());
		const auto snap = admin::page_from_json(draft->payload.snapshot_json);
		REQUIRE(snap.has_value());
		return *snap;
	}

	// Writes a draft of `page_id` with `title`, as another person's Save draft
	// would.
	void save_draft_as(editor_fixture& fx, long long page_id, const std::string& title, long long by)
	{
		auto snap = admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)};
		snap.page.title = title;
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		const auto existing   = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page_id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by,
		                       0) == admin::draft_save::saved);
	}

	std::string attribute_of(Wt::WWidget& root, const std::string& id, const std::string& name)
	{
		auto* const widget = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(widget != nullptr);
		return widget->attributeValue(name).toUTF8();
	}

	std::string html_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const widget = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(widget != nullptr);
		return render(*widget);
	}

	std::string value_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->valueText().toUTF8();
	}
} // namespace

namespace
{
	// working_copy.js's store request, as the browser sends it.
	void store_typing(Wt::WWidget& ed, const std::string& form_id = "page-editor-form")
	{
		auto* const form = find_by_id<admin::working_form>(ed, form_id);
		REQUIRE(form != nullptr);
		form->store_requested().emit(1);
	}

	std::optional<admin::page_snapshot> copy_of(editor_fixture& fx, long long owner, long long page_id)
	{
		const auto copy = fx.drafts.find_unsaved(owner, admin::entity_kind::page, page_id);
		if(!copy.has_value())
		{
			return std::nullopt;
		}
		return admin::page_from_json(copy->payload.snapshot_json);
	}

	// A trigger on the fixture's database refusing every copy write.
	struct refuse_copies
	{
		Wt::Dbo::Session other;

		explicit refuse_copies(const std::filesystem::path& db)
		{
			other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db.string()));
			Wt::Dbo::Transaction t{other};
			other.execute("create trigger refuse_copy_insert before insert on unsaved_copy "
			              "begin select raise(abort, 'refused'); end");
			other.execute("create trigger refuse_copy_update before update on unsaved_copy "
			              "begin select raise(abort, 'refused'); end");
		}

		~refuse_copies()
		{
			Wt::Dbo::Transaction t{other};
			other.execute("drop trigger refuse_copy_insert");
			other.execute("drop trigger refuse_copy_update");
		}
	};
} // namespace

TEST_CASE("opening a page with a draft shows the draft's values and the banner naming who saved it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page    = fx.add_page("frc", true);
	const auto     drafter = sign_in_drafter(fx);
	save_draft_as(fx, page, "Drafted title", drafter);

	// A coach opens it.
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	CHECK(value_of(*ed, "page-title") == "Drafted title");
	const auto banner = text_of(*ed, "draft-banner-text");
	CHECK(banner.starts_with("Draft — Ava Quill saved this "));
	CHECK(banner.find("The live page has not changed.") != std::string::npos);
	CHECK(attribute_of(*ed, "draft-banner", "role") == "status");
	const auto link = html_of(*ed, "draft-banner-preview");
	CHECK(link.find("admin/pages/frc/preview/draft\"") != std::string::npos);
	CHECK(link.find("Preview the draft") != std::string::npos);

	// No draft, no banner.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	auto ed2 = admin::make_page_editor("frc", ctx);
	CHECK(find_by_id<Wt::WWidget>(*ed2, "draft-banner") == nullptr);
	CHECK(value_of(*ed2, "page-title") == "Title frc");
}

TEST_CASE("Unpublish submits what is typed into the page's draft first, and refuses typing Submit would")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Typing Save draft refuses: nothing is unpublished, the typing kept.
	type_into(*ed, "page-title", "");
	click(*ed, "unpublish-page");
	click(*ed, "unpublish-confirm");
	CHECK(fx.content.find_page_by_id(page)->published);
	CHECK(text_of(*ed, "page-editor-summary") == "Nothing was unpublished: the page needs a title.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());

	type_into(*ed, "page-title", "FRC, typed before Unpublish");
	click(*ed, "unpublish-page");
	click(*ed, "unpublish-confirm");
	CHECK_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(draft_of(fx, page).page.title == "FRC, typed before Unpublish");
	CHECK(value_of(*ed, "page-title") == "FRC, typed before Unpublish");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page).has_value());
	CHECK(test_support::toast_said().starts_with("Saved your changes to the draft. Unpublished."));
}

TEST_CASE("Submit for review writes the draft, not the page")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "page-title", "FRC Team 5098");
	click(*ed, "save-draft");

	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK(draft_of(fx, page).page.title == "FRC Team 5098");
	// Nothing happened to the live page, so nothing is in its history.
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());

	CHECK(test_support::toast_said() == "Submitted for review.");
	// And the banner, now that there is a draft.
	CHECK(text_of(*ed, "draft-banner-text").starts_with("Draft — you saved this "));

	// A second save updates the same row.
	type_into(*ed, "page-title", "FRC Team 5098, again");
	click(*ed, "save-draft");
	CHECK(draft_of(fx, page).page.title == "FRC Team 5098, again");
	CHECK(fx.drafts.find(admin::entity_kind::page, page)->version == 2);
}

TEST_CASE("Submit for review over a draft saved since says the page changed, and keeps the typed values")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Someone else's Save draft lands after this editor was opened.
	save_draft_as(fx, page, "Their title", me + 100);

	type_into(*ed, "page-title", "My title");
	click(*ed, "save-draft");

	CHECK(
	  text_of(*ed, "page-editor-summary") ==
	  "This page changed since you started editing. Discard your changes to start again from the current version.");
	CHECK(value_of(*ed, "page-title") == "My title");
	CHECK(draft_of(fx, page).page.title == "Their title");
}

TEST_CASE("Add section keeps typed text")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_filled_section(fx, page, 1, "First");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto body_id = "section-" + std::to_string(section) + "-body";
	type_into(*ed, body_id, "Typed and not yet saved");
	click(*ed, "add-section");

	CHECK(value_of(*ed, body_id) == "Typed and not yet saved");
	// The new section, named by its draft-only id.
	CHECK(find_by_id<Wt::WFormWidget>(*ed, "section-new-1-type") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "section-new-1") != nullptr);

	// Into this person's working copy, with the typing; no draft yet.
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	const auto draft = copy_of(fx, fx.session.user_id, page);
	REQUIRE(draft.has_value());
	REQUIRE(draft->sections.size() == 2);
	CHECK(draft->sections.front().body == "Typed and not yet saved");
	CHECK(draft->sections.back().id < 0);
	CHECK(fx.content.load_sections(page).size() == 1);
	CHECK(fx.content.load_sections(page).front().body == "Body of First");
}

TEST_CASE("Delete section removes it from this person's copy only")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto page   = fx.add_page("frc", true);
	const auto kept   = add_filled_section(fx, page, 1, "Kept");
	const auto doomed = add_filled_section(fx, page, 2, "Doomed");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto prefix = "section-" + std::to_string(doomed);
	// Confirmed first: the press alone deletes nothing.
	click(*ed, prefix + "-delete");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page).has_value());
	click(*ed, prefix + "-delete-confirm");

	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	const auto draft = copy_of(fx, fx.session.user_id, page);
	REQUIRE(draft.has_value());
	REQUIRE(draft->sections.size() == 1);
	CHECK(draft->sections.front().id == kept);
	CHECK(find_by_id<Wt::WWidget>(*ed, prefix + "-body") == nullptr);
	// The live page keeps both until a Publish.
	CHECK(fx.content.load_sections(page).size() == 2);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
}

TEST_CASE("the Published checkbox is gone")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	fx.add_page("frc", true);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "page-published") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "save-page") == nullptr);
}

TEST_CASE("the bar holds Discard my changes…, Discard draft…, Preview, Submit for review, Publish… in that order")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto bar = html_of(*ed, "editor-bar");
	CHECK(bar.find("editor-bar") != std::string::npos);
	const auto discard = bar.find("id=\"discard-draft\"");
	const auto preview = bar.find("id=\"preview-draft\"");
	const auto save    = bar.find("id=\"save-draft\"");
	const auto publish = bar.find("id=\"publish-page\"");
	REQUIRE(discard != std::string::npos);
	REQUIRE(preview != std::string::npos);
	REQUIRE(save != std::string::npos);
	REQUIRE(publish != std::string::npos);
	CHECK(discard < preview);
	CHECK(preview < save);
	CHECK(save < publish);
	const auto mine = bar.find("id=\"discard-mine\"");
	REQUIRE(mine != std::string::npos);
	CHECK(mine < discard);
	CHECK(bar.find("Discard draft…") != std::string::npos);
	CHECK(bar.find(">Submit for review<") != std::string::npos);
	CHECK(bar.find(">Publish draft…<") != std::string::npos);
	// Stored as it goes: the form is the working copy's, never form_dirty.js's
	// baselines.
	CHECK(attribute_of(*ed, "page-editor-form", "data-working-copy") == "1");
	CHECK(attribute_of(*ed, "page-editor-form", "data-dirty-form").empty());
	CHECK(attribute_of(*ed, "save-draft", "data-dirty-for").empty());

	// No draft: no Discard draft…, and Publish… reads so.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	auto ed2 = admin::make_page_editor("frc", ctx);
	CHECK(find_by_id<Wt::WWidget>(*ed2, "discard-draft") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed2, "publish-page")->text().toUTF8() == "Publish…");
}

TEST_CASE("a drafter's bar has no Publish…")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	fx.add_page("frc", true);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "save-draft") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "preview-draft") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "publish-page") == nullptr);
}

TEST_CASE("Unpublish… and Delete page… sit under 'This page' after Sections, for a coach only")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	fx.add_page("frc", true);
	fx.add_page("draft-only", false);
	auto ctx = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		const auto html      = render(*ed);
		const auto sections  = html.find(">Sections<");
		const auto this_page = html.find(">This page<");
		const auto bar       = html.find("id=\"editor-bar\"");
		REQUIRE(sections != std::string::npos);
		REQUIRE(this_page != std::string::npos);
		CHECK(sections < bar);
		CHECK(bar < this_page);
		const auto unpublish = html.find("id=\"unpublish-page\"");
		const auto remove    = html.find("id=\"delete-page\"");
		REQUIRE(unpublish != std::string::npos);
		REQUIRE(remove != std::string::npos);
		CHECK(this_page < unpublish);
		CHECK(unpublish < remove);
		CHECK(html.find("Unpublish…") != std::string::npos);
		CHECK(html.find("Delete page…") != std::string::npos);
		CHECK(text_of(*ed, "page-state-text") == "Live");
	}
	{
		// Nothing to take off the site.
		auto ed = admin::make_page_editor("draft-only", ctx);
		CHECK(find_by_id<Wt::WWidget>(*ed, "unpublish-page") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*ed, "delete-page") != nullptr);
		CHECK(text_of(*ed, "page-state-text") == "Not on site");
	}

	editor_fixture other;
	sign_in_drafter(other);
	other.add_page("frc", true);
	auto ctx2 = other.context();
	auto ed   = admin::make_page_editor("frc", ctx2);
	REQUIRE(ed != nullptr);
	// Nothing in it a drafter may do, so no block; the title row still says
	// whether the page is live.
	CHECK(render(*ed).find(">This page<") == std::string::npos);
	CHECK(text_of(*ed, "page-state-text") == "Live");
	CHECK(find_by_id<Wt::WWidget>(*ed, "unpublish-page") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "delete-page") == nullptr);
}

TEST_CASE("Preview with nothing typed opens /admin/pages/<slug>/preview and keeps no copy")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// A button the server answers, never a link the browser follows.
	REQUIRE(find_by_id<Wt::WPushButton>(*ed, "preview-draft") != nullptr);
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/pages/frc/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page).has_value());
	CHECK(admin::preview_path("frc") == "/admin/pages/frc/preview");
	CHECK(admin::editor_path("frc") == "/admin/pages/frc");
}

TEST_CASE("Discard draft… removes the draft after its confirmation")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "discard-draft");
	// Asked first, in the screen's popup.
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed, "editor-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(render(*dialog).find("Discard this draft? The live page is not affected.") != std::string::npos);
	CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());

	// Keep editing keeps it.
	click(*ed, "confirm-keep");
	CHECK_FALSE(dialog->is_open());
	CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());

	click(*ed, "discard-draft");
	click(*ed, "discard-draft-confirm");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	// Back to the live page's values.
	CHECK(value_of(*ed, "page-title") == "Title frc");
	CHECK(find_by_id<Wt::WWidget>(*ed, "draft-banner") == nullptr);
	CHECK(fx.content.find_page_by_id(page).has_value());
}

TEST_CASE("without JavaScript a confirmation is part of the page, not a popup")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "discard-draft");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());
	const auto box = html_of(*ed, "editor-confirm");
	CHECK(box.find("Discard this draft? The live page is not affected.") != std::string::npos);
	click(*ed, "discard-draft-confirm");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
}

TEST_CASE("Discard draft… says it takes the presser's own changes with it, when they have some")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me + 100);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed, "editor-dialog");
	REQUIRE(dialog != nullptr);

	// No changes of their own: the question says nothing about them.
	click(*ed, "discard-draft");
	REQUIRE(dialog->is_open());
	CHECK(text_of(*ed, "editor-confirm-question") == "Discard this draft? The live page is not affected.");
	click(*ed, "confirm-keep");

	// Typed since (and stored as typed): the question says those go too.
	type_into(*ed, "page-title", "Mine, not submitted");
	store_typing(*ed);
	REQUIRE(copy_of(fx, me, page).has_value());
	click(*ed, "discard-draft");
	REQUIRE(dialog->is_open());
	CHECK(
	  text_of(*ed, "editor-confirm-question") ==
	  "Discard this draft? The live page is not affected. Your changes that aren't submitted are discarded too.");
	click(*ed, "discard-draft-confirm");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("Discard draft… keeps a draft saved again while the question was open")
{
	const bool                 ajax = GENERATE(true, false);
	Wt::Test::WTestEnvironment env;
	env.setAjax(ajax);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "discard-draft");
	// A student's Save draft lands while the coach's box is open.
	save_draft_as(fx, page, "Saved again", me + 100);
	click(*ed, "discard-draft-confirm");

	const auto kept = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(kept.has_value());
	CHECK(kept->version == 2);
	CHECK(text_of(*ed, "page-editor-summary") == "Someone saved this draft again, so it was not discarded.");
	// Rebuilt showing the newer draft.
	CHECK(value_of(*ed, "page-title") == "Saved again");
}

TEST_CASE("a reserved slug is refused and no draft is written")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	const auto page = fx.add_page("frc", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Wt's httpd answers under /admin/ before a request reaches the
	// application, so a page slugged "admin" is unreachable however it got
	// there. Refused at Save draft, so it never reaches a Publish.
	type_into(*ed, "page-slug", "admin");
	type_into(*ed, "page-title", "Should not be written either");
	click(*ed, "save-draft");

	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(text_of(*ed, "page-slug-error").find("reserved") != std::string::npos);
	CHECK(fx.content.find_page_by_id(page)->slug == "frc");
}

TEST_CASE("a duplicate slug and a slug carrying a separator are both refused")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	const auto frc = fx.add_page("frc", true);
	fx.add_page("home", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "page-slug", "home");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, frc).has_value());
	CHECK_FALSE(text_of(*ed, "page-slug-error").empty());

	type_into(*ed, "page-slug", "frc/../admin");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, frc).has_value());
	CHECK_FALSE(text_of(*ed, "page-slug-error").empty());
}

TEST_CASE("an unrecognised section type survives a Save draft it was no part of")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	fx.add_section(page, 1, "timeline_from_a_future_task");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	CHECK(render(*ed).find("not one this site can render") != std::string::npos);

	type_into(*ed, "page-title", "Saved for an unrelated reason");
	click(*ed, "save-draft");

	// A picker defaulted to the first registry entry would rewrite it to
	// "hero" here, on a save made for a completely unrelated reason.
	const auto draft = draft_of(fx, page);
	REQUIRE(draft.sections.size() == 1);
	CHECK(draft.sections.front().type == "timeline_from_a_future_task");
}

TEST_CASE("New page, for a drafter, makes a page not on the site with an empty draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	auto ctx  = fx.context();
	auto list = admin::make_page_list(ctx);
	click(*list, "new-page");

	const auto created = fx.content.find_page("new-page");
	REQUIRE(created.has_value());
	CHECK_FALSE(created->published);
	const auto draft = draft_of(fx, created->id);
	CHECK(draft.page.title == "Untitled page");
	CHECK(draft.sections.empty());
}

// ── Delete page, and mid-session revocation ───────────────────────────────────

TEST_CASE("deleting a page records the sections the delete cascades away, and removes its draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me     = fx.sign_in_as(auth::role::admin);
	const auto     frc    = fx.add_page("frc", true);
	const auto     alumni = fx.add_page("alumni", true);
	add_filled_section(fx, frc, 1, "First heading");
	add_filled_section(fx, frc, 2, "Second heading");
	const auto untouched = add_filled_section(fx, alumni, 1, "Another page's heading");
	save_draft_as(fx, frc, "Drafted", me);
	save_draft_as(fx, alumni, "Alumni draft", me);
	// Two people's working copies of the page, and one of the other page.
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::page, frc, admin::draft_payload{}));
	REQUIRE(test_support::put_copy(fx.drafts, me + 100, admin::entity_kind::page, frc, admin::draft_payload{}));
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::page, alumni, admin::draft_payload{}));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "delete-page");
	// Asked first.
	CHECK(fx.content.find_page_by_id(frc).has_value());
	click(*ed, "delete-page-confirm");

	CHECK_FALSE(fx.content.find_page_by_id(frc).has_value());
	CHECK(fx.content.load_sections(frc).empty());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, frc).has_value());
	// Everyone's working copy of it goes too.
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, frc).has_value());
	CHECK_FALSE(fx.drafts.find_unsaved(me + 100, admin::entity_kind::page, frc).has_value());
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::page, alumni).has_value());

	// Scoped to this page: the other page, its section and its draft stay.
	REQUIRE(fx.content.find_page_by_id(alumni).has_value());
	const auto other = fx.content.load_sections(alumni);
	REQUIRE(other.size() == 1);
	CHECK(other.front().id == untouched);
	CHECK(fx.drafts.find(admin::entity_kind::page, alumni).has_value());

	const auto history = fx.revisions.history_for(admin::entity_kind::page, frc);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary.find("Deleted the page 'frc'") != std::string::npos);
	// Recorded before the cascade emptied the sections.
	CHECK(history.front().snapshot_json.find("First heading") != std::string::npos);
	CHECK(history.front().snapshot_json.find("Second heading") != std::string::npos);
	CHECK(history.front().snapshot_json.find("Title frc") != std::string::npos);
}

TEST_CASE("a demotion between the render and the press deletes no page and changes no draft")
{
	// Both destructive controls on this screen, in one case: they are
	// separate handlers, and a guard added to one and forgotten on the other
	// is the likeliest way this ships half-done.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);
	const auto     page      = fx.add_page("frc", true);
	const auto     section   = add_filled_section(fx, page, 1, "A heading");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Only the ROW changes: this tab's session struct still says admin,
	// exactly as it does in production until the next navigation.
	fx.demote(editor_id, auth::role::student);

	const auto prefix = "section-" + std::to_string(section);
	click(*ed, prefix + "-delete");
	click(*ed, prefix + "-delete-confirm");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(text_of(*ed, "page-editor-summary").find("access changed") != std::string::npos);
	// The refusal rebuilds the screen from the session the re-read corrected,
	// so neither destructive control is offered afterwards.
	CHECK(find_by_id<Wt::WPushButton>(*ed, prefix + "-delete") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-page") == nullptr);

	// Save draft, the same way.
	type_into(*ed, "page-title", "Not written");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());

	// The page's own Delete, against a render made while the session still
	// said admin.
	fx.session.user_role    = auth::role::admin;
	fx.session.capabilities = auth::capabilities_for(auth::role::admin);
	auto ctx2               = fx.context();
	auto ed2                = admin::make_page_editor("frc", ctx2);
	REQUIRE(ed2 != nullptr);
	click(*ed2, "delete-page");
	click(*ed2, "delete-page-confirm");
	CHECK(fx.content.find_page_by_id(page).has_value());
	CHECK(text_of(*ed2, "page-editor-summary").find("access changed") != std::string::npos);

	CHECK_FALSE(fx.signed_out);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
}

// ── Publish and Unpublish (drafts spec §3, §2, §8) ───────────────────────────

TEST_CASE(
  "Publish… asks first, naming what changes and every NEEDS-INPUT field, then publishes and rebuilds the nav")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page    = fx.add_page("frc", true);
	const auto     section = add_filled_section(fx, page, 1, "Our robot");
	const auto     drafter = sign_in_drafter(fx);
	{
		auto snap       = admin::page_snapshot{*fx.content.find_page_by_id(page), fx.content.load_sections(page)};
		snap.page.title = "FRC, drafted";
		snap.sections.front().body = "NEEDS-INPUT: this year's robot";
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page, payload, std::nullopt, drafter, 0) ==
		        admin::draft_save::saved);
	}
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");

	int  nav_rebuilds  = 0;
	auto ctx           = fx.context();
	ctx.on_nav_changed = [&] { ++nav_rebuilds; };
	auto ed            = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "publish-page");
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed, "editor-dialog");
	REQUIRE(dialog->is_open());
	const auto asked = render(*dialog);
	CHECK(text_of(*ed, "publish-summary") == "Published Ava Quill's draft: changed title and section content");
	CHECK(asked.find("These fields still say NEEDS-INPUT:") != std::string::npos);
	CHECK(asked.find("Section 1 body: hidden from visitors") != std::string::npos);
	// Asked, not done.
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK(nav_rebuilds == 0);

	click(*ed, "publish-confirm");
	CHECK_FALSE(dialog->is_open());
	CHECK(fx.content.find_page_by_id(page)->title == "FRC, drafted");
	CHECK(fx.content.load_sections(page).front().id == section);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(nav_rebuilds == 1);
	CHECK(test_support::toast_said().starts_with("Published."));
	CHECK(find_by_id<Wt::WWidget>(*ed, "draft-banner") == nullptr);
	CHECK(value_of(*ed, "page-title") == "FRC, drafted");
}

TEST_CASE("Publish… asks about what is typed, and hands it to the draft only on Publish")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Nothing new: nothing to publish, and nothing asked.
	click(*ed, "publish-page");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());
	CHECK(text_of(*ed, "page-editor-summary") == "There is nothing new to publish.");

	type_into(*ed, "page-title", "Typed, then published");
	click(*ed, "publish-page");
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed, "editor-dialog");
	CHECK(dialog->is_open());
	// The question describes what is typed, and nothing is handed over yet:
	// the copy is still this person's alone.
	CHECK(text_of(*ed, "publish-summary") == "Changed title");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	REQUIRE(copy_of(fx, me, page).has_value());
	CHECK(copy_of(fx, me, page)->page.title == "Typed, then published");
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");

	// Keep editing: still no draft, the copy and the typing kept.
	click(*ed, "confirm-keep");
	CHECK_FALSE(dialog->is_open());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(copy_of(fx, me, page)->page.title == "Typed, then published");
	CHECK(value_of(*ed, "page-title") == "Typed, then published");

	click(*ed, "publish-page");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "Typed, then published");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	const auto history = fx.revisions.history_for(admin::entity_kind::page, page);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Changed title");
}

TEST_CASE("Publish… cancelled leaves someone else's submitted draft as it was")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page    = fx.add_page("frc", true);
	const auto     drafter = sign_in_drafter(fx);
	save_draft_as(fx, page, "Drafted title", drafter);
	const auto submitted = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(submitted.has_value());
	const auto me  = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	auto       ctx = fx.context();
	auto       ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "page-title", "The coach's title");
	click(*ed, "publish-page");
	REQUIRE(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());
	click(*ed, "confirm-keep");

	const auto after = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(after.has_value());
	CHECK(after->version == submitted->version);
	CHECK(after->saved_by == drafter);
	CHECK(draft_of(fx, page).page.title == "Drafted title");
	CHECK(copy_of(fx, me, page)->page.title == "The coach's title");

	// Published: the coach's copy goes in over the draft, then live.
	click(*ed, "publish-page");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "The coach's title");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("without JavaScript, typing posted with the publish confirmation is stored and published")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "page-title", "Typed first");
	click(*ed, "publish-page");
	REQUIRE(find_by_id<Wt::WPushButton>(*ed, "publish-confirm") != nullptr);
	// More typed into the page before its Publish is pressed: the post
	// carries it, and it is what goes live.
	type_into(*ed, "page-title", "Typed again");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "Typed again");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("without JavaScript the publish confirmation is part of the page, with its summary")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "publish-page");
	const auto box = html_of(*ed, "editor-confirm");
	CHECK(box.find("Changed title") != std::string::npos);
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "Drafted");
}

TEST_CASE("Unpublish… asks, then takes the page off the site and keeps its draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	int  nav_rebuilds  = 0;
	auto ctx           = fx.context();
	ctx.on_nav_changed = [&] { ++nav_rebuilds; };
	auto ed            = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "unpublish-page");
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed, "editor-dialog");
	REQUIRE(dialog->is_open());
	CHECK(render(*dialog).find("Take Title frc off the site? It stays here and can be published again.") !=
	      std::string::npos);
	CHECK(fx.content.find_page_by_id(page)->published);

	click(*ed, "unpublish-confirm");
	CHECK_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(nav_rebuilds == 1);
	CHECK(text_of(*ed, "page-state-text") == "Not on site");
	CHECK(find_by_id<Wt::WWidget>(*ed, "unpublish-page") == nullptr);
	CHECK(test_support::toast_said().find("off the site") != std::string::npos);
}

TEST_CASE("deleting a page rebuilds the nav")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	fx.add_page("frc", true);
	int  nav_rebuilds  = 0;
	auto ctx           = fx.context();
	ctx.on_nav_changed = [&] { ++nav_rebuilds; };
	auto ed            = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "delete-page");
	click(*ed, "delete-page-confirm");
	CHECK(nav_rebuilds == 1);
}

TEST_CASE("a page unpublished with no draft can be published again from the editor")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page         = fx.add_page("frc", true);
	int        nav_rebuilds = 0;
	auto       ctx          = fx.context();
	ctx.on_nav_changed      = [&] { ++nav_rebuilds; };
	auto ed                 = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	// Live with nothing drafted: nothing to publish.
	click(*ed, "publish-page");
	CHECK(text_of(*ed, "page-editor-summary") == "There is nothing new to publish.");

	click(*ed, "unpublish-page");
	click(*ed, "unpublish-confirm");
	REQUIRE_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "publish-page")->text().toUTF8() == "Publish…");

	click(*ed, "publish-page");
	CHECK(text_of(*ed, "publish-summary") == "Published the page 'frc'");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->published);
	CHECK(nav_rebuilds == 2);
}

TEST_CASE("Publish… for a page with no draft refuses a draft saved before the press")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", false);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "publish-page");
	REQUIRE(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());
	save_draft_as(fx, page, "Drafted meanwhile", me + 100);
	click(*ed, "publish-confirm");

	CHECK_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(text_of(*ed, "page-editor-summary")
	        .starts_with("Someone saved a draft of this page since you opened Publish"));
}

// ── Placements across saves (drafts spec §4) ────────────────────────────────

namespace
{
	long long add_image_section(editor_fixture& fx, long long page_id, int ordinal, const std::string& key)
	{
		section_entry s;
		s.page_id   = page_id;
		s.ordinal   = ordinal;
		s.type      = "hero";
		s.asset_key = key;
		return fx.content.add_section(s);
	}

	std::string where_of(long long section)
	{
		return "section:" + std::to_string(section);
	}

	// A draft of the page as it stands, holding `placements` and `states`.
	void seed_draft(editor_fixture& fx, long long page_id, std::vector<admin::placement> placements,
	                std::vector<admin::album_state> states = {})
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(
		  admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)});
		payload.placements   = std::move(placements);
		payload.album_states = std::move(states);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page_id, payload, std::nullopt, 1, 0) ==
		        admin::draft_save::saved);
	}

	std::vector<admin::placement> placements_of(editor_fixture& fx, long long page_id)
	{
		const auto draft = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(draft.has_value());
		return draft->payload.placements;
	}
} // namespace

TEST_CASE("Save draft keeps the draft's placements and album changes")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto             page = fx.add_page("frc", true);
	const auto             hero = add_image_section(fx, page, 1, "frc.hero");
	const admin::placement section_placement{.where = where_of(hero), .key = "frc.hero", .alt_text = "Placed alt"};
	// A gallery section shows album 2024, so its state is kept.
	section_entry gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 2;
	gallery.type      = "gallery";
	gallery.asset_key = "2024";
	fx.content.add_section(gallery);
	const admin::album_state album{
	  .album  = "2024",
	  .base   = {},
	  .photos = {{.key = "kickoff", .caption = "Kickoff", .words = {.alt_text = "Kick"}}}};
	seed_draft(fx, page, {section_placement}, {album});

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "page-title", "A new title");
	click(*ed, "save-draft");

	const auto draft = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(draft.has_value());
	CHECK(draft_of(fx, page).page.title == "A new title");
	CHECK(draft->payload.placements == std::vector<admin::placement>{section_placement});
	CHECK(draft->payload.album_states == std::vector<admin::album_state>{album});

	// And again, from the rebuilt form.
	type_into(*ed, "page-title", "Another title");
	click(*ed, "save-draft");
	CHECK(placements_of(fx, page) == std::vector<admin::placement>{section_placement});
	CHECK(fx.drafts.find(admin::entity_kind::page, page)->payload.album_states ==
	      std::vector<admin::album_state>{album});
}

TEST_CASE("a section's placement goes when its key is typed over, and stays while the key does")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page  = fx.add_page("frc", true);
	const auto first = add_image_section(fx, page, 1, "first.key");
	const auto other = add_image_section(fx, page, 2, "other.key");
	// Listed, so each has something to describe.
	REQUIRE(fx.seed_described({"first.key", "other.key", "replaced.key"}).ok);
	const admin::placement kept{.where = where_of(other), .key = "other.key", .alt_text = "Other alt"};
	seed_draft(fx, page, {{.where = where_of(first), .key = "first.key", .alt_text = "First alt"}, kept});

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(first);
	type_into(*ed, prefix + "-asset-key", "replaced.key");
	click(*ed, "save-draft");
	// The alt text was written for first.key, not for whatever replaced it:
	// the new image has no words, so the draft is not saved until it does.
	CHECK(text_of(*ed, prefix + "-alt-error") == "Describe this image, or tick Decorative.");
	CHECK(value_of(*ed, prefix + "-alt").empty());
	type_into(*ed, prefix + "-alt", "Replaced alt");
	click(*ed, "save-draft");
	CHECK(placements_of(fx, page) ==
	      std::vector<admin::placement>{
	        kept, {.where = where_of(first), .key = "replaced.key", .alt_text = "Replaced alt"}});
}

TEST_CASE("Delete section erases that section's placements and keeps the others")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto             page   = fx.add_page("frc", true);
	const auto             doomed = add_image_section(fx, page, 1, "doomed.key");
	const auto             kept   = add_image_section(fx, page, 2, "kept.key");
	const admin::placement keep{.where = where_of(kept), .key = "kept.key", .alt_text = "Kept alt"};
	section_entry          gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 3;
	gallery.type      = "gallery";
	gallery.asset_key = "2024";
	fx.content.add_section(gallery);
	const admin::album_state album{
	  .album = "2024", .base = {}, .photos = {{.key = "kickoff", .caption = "Kickoff"}}};
	seed_draft(fx, page, {{.where = where_of(doomed), .key = "doomed.key", .alt_text = "Doomed alt"}, keep},
	           {album});

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(doomed);
	click(*ed, prefix + "-delete");
	click(*ed, prefix + "-delete-confirm");

	// In this person's copy, the draft as it was.
	const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page);
	REQUIRE(copy.has_value());
	CHECK(admin::page_from_json(copy->payload.snapshot_json)->sections.size() == 2);
	CHECK(copy->payload.placements == std::vector<admin::placement>{keep});
	CHECK(copy->payload.album_states == std::vector<admin::album_state>{album});
	CHECK(draft_of(fx, page).sections.size() == 3);
}

TEST_CASE("without JavaScript a tray photo's key, then its alt text, saves a placement")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto        page = fx.add_page("frc", true);
	const auto        hero = add_image_section(fx, page, 1, "");
	media::tray_photo photo;
	photo.key         = "photo.2026-12-01-1";
	photo.file        = "2026-12-01-1.jpg";
	photo.uploaded_by = 1;
	REQUIRE(fx.tray.add(photo) != 0);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(hero);
	// No placement and no tray key yet: nothing to describe.
	CHECK(find_by_id<Wt::WWidget>(*ed, prefix + "-placement")->isHidden());

	// A form post sets the value; no change event runs without JavaScript.
	find_by_id<Wt::WFormWidget>(*ed, prefix + "-asset-key")->setValueText("photo.2026-12-01-1");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, prefix + "-alt-error") == "Describe this image, or tick Decorative.");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	// The fields to write it in are on the page now.
	CHECK_FALSE(find_by_id<Wt::WWidget>(*ed, prefix + "-placement")->isHidden());

	find_by_id<Wt::WFormWidget>(*ed, prefix + "-alt")->setValueText("Students at the library");
	find_by_id<Wt::WFormWidget>(*ed, prefix + "-credit")->setValueText("Photo: Ava");
	click(*ed, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	const auto placed = placements_of(fx, page);
	REQUIRE(placed.size() == 1);
	CHECK(placed.front().where == where_of(hero));
	CHECK(placed.front().key == "photo.2026-12-01-1");
	CHECK(placed.front().alt_text == "Students at the library");
	CHECK(placed.front().credit == "Photo: Ava");
	CHECK(placed.front().from_tray);

	// Rebuilt from the draft: the words are in the fields, and an edit there
	// is what the next save keeps.
	CHECK(value_of(*ed, prefix + "-alt") == "Students at the library");
	find_by_id<Wt::WFormWidget>(*ed, prefix + "-alt")->setValueText("Two students at the library");
	click(*ed, "save-draft");
	CHECK(placements_of(fx, page).front().alt_text == "Two students at the library");
}

TEST_CASE("after a History revert the editor's banner says the draft was started from an older version")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     coach = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto     page  = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Original");

	// An earlier state to revert to.
	const auto earlier = fx.revisions.record(
	  admin::entity_kind::page, page,
	  admin::to_json(admin::page_snapshot{*fx.content.find_page_by_id(page), fx.content.load_sections(page)}), coach,
	  "Changed title");
	// A draft started from the page as it is now.
	save_page_draft(
	  fx, page, [](admin::page_snapshot& snap) { snap.page.title = "Drafted title"; }, {}, {}, coach,
	  fx.revisions.latest_revision_id(admin::entity_kind::page, page).value_or(0));

	auto ctx = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		CHECK(find_by_id<Wt::WWidget>(*ed, "draft-banner-older") == nullptr);
	}

	auto history = admin::make_history_view(ctx);
	REQUIRE(history != nullptr);
	click(*history, "revert-" + std::to_string(earlier));
	// The revert left the draft alone.
	REQUIRE(fx.drafts.find(admin::entity_kind::page, page).has_value());

	auto ed = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(text_of(*ed, "draft-banner-older") ==
	      "The page has changed since this draft was started. Publishing the draft replaces the current page.");
	CHECK(html_of(*ed, "draft-banner").find("draft-banner-older") != std::string::npos);
	CHECK(value_of(*ed, "page-title") == "Drafted title");
}

TEST_CASE("the publish confirmation shows each new photo's alt text and credit, and rewrites no image's words")
{
	const bool                 ajax = GENERATE(true, false);
	Wt::Test::WTestEnvironment env;
	env.setAjax(ajax);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.write_media_file("img/frc-hero.png");
	{
		media::manifest_document doc;
		doc.assets.push_back(
		  asset_entry{.id = 0, .key = "frc.hero", .path = "img/frc-hero.png", .width = 0, .height = 0});
		REQUIRE(fx.seed_manifest(doc).ok);
	}
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	const auto hero = add_image_section(fx, page, 1, "frc.hero");
	const auto pit  = add_image_section(fx, page, 2, "");
	const auto home = fx.add_page("home", true);
	add_image_section(fx, home, 1, "frc.hero");
	media::tray_photo photo;
	photo.key         = "photo.2026-12-01-1";
	photo.file        = "2026-12-01-1.jpg";
	photo.uploaded_by = 1;
	REQUIRE(fx.tray.add(photo) != 0);

	save_page_draft(fx, page, [&](admin::page_snapshot& snap) { snap.sections.at(1).asset_key = photo.key; },
	                {admin::placement{.where = where_of(hero), .key = "frc.hero", .alt_text = "The new hero"},
	                 admin::placement{.where     = where_of(pit),
	                                  .key       = photo.key,
	                                  .alt_text  = "Students at the library",
	                                  .credit    = "Photo: Ava",
	                                  .from_tray = true}});

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "publish-page");
	const auto asked =
	  ajax ? render(*find_by_id<ui::modal_dialog>(*ed, "editor-dialog")) : html_of(*ed, "editor-confirm");

	// One place, one set of words: nothing another place shows changes, so
	// there is no list of rewritten alt text.
	CHECK(asked.find("Alt text that will change:") == std::string::npos);
	CHECK(asked.find("publish-alt-changes") == std::string::npos);
	// Visible words beside the thumbnail, not only its alt attribute.
	CHECK(asked.find("Alt text: Students at the library") != std::string::npos);
	CHECK(asked.find("Credit: Photo: Ava") != std::string::npos);
}

// ── One draft check per kind (preview of unsaved changes, Task 2) ─────────────
//
// page_draft_refusal is Save draft's check with no form, which the preview of
// unsaved changes also asks: each case gives the function and the editor the
// same typing and expects the same words.

namespace
{
	// What the editor's Save draft reports for `state`, typed into a fresh
	// editor's page fields and its first section's key.
	std::string editor_refusal(editor_fixture& fx, const admin::page_snapshot& state, long long section = 0)
	{
		auto ctx = fx.context();
		auto ed  = admin::make_page_editor(fx.content.find_page_by_id(state.page.id)->slug, ctx);
		REQUIRE(ed != nullptr);
		type_into(*ed, "page-slug", state.page.slug);
		type_into(*ed, "page-title", state.page.title);
		if(section != 0)
		{
			const auto found = std::ranges::find(state.sections, section, &section_entry::id);
			REQUIRE(found != state.sections.end());
			type_into(*ed, "section-" + std::to_string(section) + "-asset-key", found->asset_key);
		}
		click(*ed, "save-draft");
		if(fx.drafts.find(admin::entity_kind::page, state.page.id).has_value())
		{
			return {};
		}
		return text_of(*ed, "page-editor-summary");
	}

	admin::page_snapshot live_snapshot(editor_fixture& fx, long long page_id)
	{
		return admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)};
	}

	media::tray_photo tray_photo_for_check()
	{
		media::tray_photo photo;
		photo.key         = "photo.2026-12-02-7";
		photo.file        = "2026-12-02-7.jpg";
		photo.uploaded_by = 1;
		return photo;
	}
} // namespace

TEST_CASE("page_draft_refusal refuses a page's fields as Save draft does, in the same words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::admin);
	const auto page = fx.add_page("frc", true);
	fx.add_page("home", true);

	struct typed
	{
		std::string slug;
		std::string title;
		std::string sentence;
	};
	const auto [slug, title, sentence] = GENERATE(
	  typed{"", "Title", "the page needs a slug."}, typed{"admin", "Title", "'admin' is a reserved path prefix."},
	  typed{"Frc Page", "Title", "a slug may contain lowercase letters, digits and hyphens only."},
	  typed{"frc", "", "the page needs a title."},
	  typed{"home", "Title", "another page already uses the slug 'home'."});

	auto state         = live_snapshot(fx, page);
	state.page.slug    = slug;
	state.page.title   = title;
	auto       ctx     = fx.context();
	const auto refusal = admin::page_draft_refusal(
	  ctx, state, {}, admin::page_draft_base{.page_id = page, .live_sections = fx.content.load_sections(page)});
	CHECK(refusal.sentence == sentence);
	REQUIRE_FALSE(refusal.marks.empty());
	CHECK(refusal.marks.front().field ==
	      (sentence == "the page needs a title." ? admin::draft_field::title : admin::draft_field::slug));
	CHECK(refusal.led("The draft was not saved") == "The draft was not saved: " + sentence);
	CHECK(editor_refusal(fx, state) == refusal.led("The draft was not saved"));

	// The page's own slug and title, unchanged, are nothing to refuse.
	CHECK_FALSE(admin::page_draft_refusal(
	  ctx, live_snapshot(fx, page), {},
	  admin::page_draft_base{.page_id = page, .live_sections = fx.content.load_sections(page)}));
}

TEST_CASE("page_draft_refusal refuses a drafter's key and a tray photo without alt text as Save draft does")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "frc.hero");
	const auto photo   = tray_photo_for_check();
	REQUIRE(fx.tray.add(photo) != 0);
	auto       ctx  = fx.context();
	const auto base = admin::page_draft_base{.page_id = page, .live_sections = fx.content.load_sections(page)};

	// What the live section already shows is kept, described as it is.
	const std::vector<admin::placement> live_words{
	  {.where = where_of(section), .key = "frc.hero", .alt_text = "The FRC robot"}};
	CHECK_FALSE(admin::page_draft_refusal(ctx, live_snapshot(fx, page), live_words, base));

	SECTION("a key the drafter may not use")
	{
		auto state                       = live_snapshot(fx, page);
		state.sections.front().asset_key = "staff.coach-rivera";
		const auto refusal               = admin::page_draft_refusal(ctx, state, {}, base);
		CHECK(refusal.sentence == "Section 1's image key is not one you can use.");
		REQUIRE(refusal.marks.size() == 1);
		CHECK(refusal.marks.front().field == admin::draft_field::image);
		CHECK(refusal.marks.front().section_id == section);
		CHECK_FALSE(refusal.marks.front().needs_alt_text);
		CHECK(editor_refusal(fx, state, section) == refusal.led("The draft was not saved"));

		// A key the readable saved draft already holds there is kept too.
		auto with_draft           = base;
		with_draft.draft_sections = state.sections;
		CHECK_FALSE(admin::page_draft_refusal(ctx, state, {}, with_draft));
	}

	SECTION("a tray photo with no alt text")
	{
		auto state                       = live_snapshot(fx, page);
		state.sections.front().asset_key = photo.key;
		const auto refusal               = admin::page_draft_refusal(ctx, state, {}, base);
		CHECK(refusal.sentence == "Describe this image, or tick Decorative.");
		REQUIRE(refusal.marks.size() == 1);
		CHECK(refusal.marks.front().needs_alt_text);
		CHECK(editor_refusal(fx, state, section) == refusal.led("The draft was not saved"));

		// With its alt text written where it is used, it may be saved.
		const std::vector<admin::placement> placed{
		  {.where = where_of(section), .key = photo.key, .alt_text = "Students at the library", .from_tray = true}};
		CHECK_FALSE(admin::page_draft_refusal(ctx, state, placed, base));
	}
}

TEST_CASE("a tray photo deleted between Submit's checks and its save is refused there, and nothing is written")
{
	// The race docs/known-issues.md once listed: a drafter's Submit passes
	// its checks with a tray photo; a coach's Delete on the Photos tab takes
	// the photo before the save; the save, which looks for each accepted tray
	// photo again under its own lock, refuses and writes nothing.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "frc.hero");
	const auto photo   = tray_photo_for_check();
	const auto row     = fx.tray.add(photo);
	REQUIRE(row != 0);
	auto       ctx  = fx.context();
	const auto base = admin::page_draft_base{.page_id = page, .live_sections = fx.content.load_sections(page)};

	auto state                       = live_snapshot(fx, page);
	state.sections.front().asset_key = photo.key;
	const std::vector<admin::placement> placed{
	  {.where = where_of(section), .key = photo.key, .alt_text = "Students at the library", .from_tray = true}};
	const auto checked = admin::page_draft_refusal(ctx, state, placed, base);
	REQUIRE_FALSE(checked);
	// What the check accepted for being in the tray, and only that: the live
	// image it kept is not a tray photo.
	CHECK(checked.tray_keys == std::set<std::string>{photo.key});

	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(state);
	payload.placements    = placed;
	const auto revision   = fx.drafts.item_revision(admin::entity_kind::page, page);

	SECTION("the photo still in the tray: saved")
	{
		CHECK(fx.drafts.save(admin::entity_kind::page, page, payload, std::nullopt, fx.session.user_id, 0,
		                     checked.tray_keys) == admin::draft_save::saved);
		CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());
	}

	SECTION("the photo deleted in between: refused, nothing written")
	{
		REQUIRE(fx.tray.remove(row));
		CHECK(fx.drafts.save(admin::entity_kind::page, page, payload, std::nullopt, fx.session.user_id, 0,
		                     checked.tray_keys) == admin::draft_save::photo_gone);
		CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
		CHECK(fx.drafts.item_revision(admin::entity_kind::page, page) == revision);
		CHECK(admin::tray_keys_gone(ctx, checked.tray_keys) == std::set<std::string>{photo.key});
	}

	SECTION("a coach's draft is not asked: anyone who edits content may name any key")
	{
		fx.sign_in_as(auth::role::admin);
		auto coach = fx.context();
		CHECK(admin::page_draft_refusal(coach, state, placed, base).tray_keys.empty());
	}
}

TEST_CASE("the page editor's Submit hands its tray photos to the save, which refuses one gone from the tray")
{
	// The checks read a tray that holds the photo (fixture.tray_override);
	// the save, under its lock, finds it gone from photo_tray: the Delete
	// that lands between the two. Refused, nothing written.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto     page    = fx.add_page("frc", true);
	const auto     section = add_image_section(fx, page, 1, "frc.hero");
	media::tray_db elsewhere{fx.db_path.string() + "-elsewhere.sqlite3"};
	const auto     photo = tray_photo_for_check();
	REQUIRE(elsewhere.add(photo) != 0);
	fx.tray_override = &elsewhere;

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);
	type_into(*ed, prefix + "-asset-key", photo.key);
	// The first press asks for the photo's words, and shows where to write them.
	click(*ed, "save-draft");
	type_into(*ed, prefix + "-alt", "Students at the library");
	click(*ed, "save-draft");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(text_of(*ed, "page-editor-summary") ==
	      "The draft was not saved. That photo is no longer in the tray. Choose it again.");
	std::filesystem::remove(fx.db_path.string() + "-elsewhere.sqlite3");
}

// ── Working copies (working-copy spec): Preview shows the typing ──────────

namespace
{
	admin::draft_payload page_titled(editor_fixture& fx, long long page_id, const std::string& title)
	{
		auto snap = admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)};
		snap.page.title = title;
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		return payload;
	}

	std::string title_of_copy(editor_fixture& fx, long long page_id)
	{
		const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page_id);
		REQUIRE(copy.has_value());
		const auto snap = admin::page_from_json(copy->payload.snapshot_json);
		REQUIRE(snap.has_value());
		return snap->page.title;
	}
} // namespace

TEST_CASE("Preview with typed changes to a page stores a copy and does not write the draft")
{
	const bool scripted = GENERATE(true, false);
	CAPTURE(scripted);
	Wt::Test::WTestEnvironment env;
	env.setAjax(scripted);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Kept heading");
	const auto drafter = sign_in_drafter(fx);
	auto       ctx     = fx.context();
	auto       ed      = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "page-title", "Typed title");
	click(*ed, "preview-draft");

	CHECK(title_of_copy(fx, page) == "Typed title");
	CHECK(fx.drafts.find_unsaved(drafter, admin::entity_kind::page, page)->base_item_revision ==
	      fx.drafts.item_revision(admin::entity_kind::page, page));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	if(scripted)
	{
		// The preview shows the viewer's own copy at /preview.
		CHECK(app.internalPath() == "/admin/pages/frc/preview");
	}
}

TEST_CASE("opening the page editor with a copy loads it and shows the note")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::page, page, page_titled(fx, page, "Kept")));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(value_of(*ed, "page-title") == "Kept");
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::page, page);
	CHECK(text_of(*ed, "unsaved-note-text") ==
	      "Your changes from " +
	        ui::short_when(copy->saved_at, ctx.formats, attendance::team_zone().value_or(nullptr)) +
	        " aren't submitted yet.");
	// Under the banner, above the form's own fields.
	const auto html = render(*ed);
	CHECK(html.find("id=\"draft-banner\"") < html.find("id=\"unsaved-note\""));
	CHECK(html.find("id=\"unsaved-note\"") < html.find("id=\"page-title\""));
	CHECK(draft_of(fx, page).page.title == "Drafted");

	// Discard my changes: the copy goes, the draft stays.
	click(*ed, "discard-mine");
	click(*ed, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(draft_of(fx, page).page.title == "Drafted");
	CHECK(value_of(*ed, "page-title") == "Drafted");
}

TEST_CASE("Submit of a page from a stale copy is refused and keeps the copy; a fresh one submits and ends it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::page, page, page_titled(fx, page, "Kept")));
	save_draft_as(fx, page, "Newer", me);

	auto ctx = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		click(*ed, "save-draft");
		CHECK(text_of(*ed, "page-editor-summary") == admin::stale_copy_sentence("page"));
		CHECK(value_of(*ed, "page-title") == "Kept");
		CHECK(title_of_copy(fx, page) == "Kept");
		CHECK(draft_of(fx, page).page.title == "Newer");
	}

	// A copy begun on the current draft submits, and goes.
	REQUIRE(fx.drafts.discard_unsaved(me, admin::entity_kind::page, page));
	const auto current = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(
	  test_support::put_copy(fx.drafts, me, admin::entity_kind::page, page, page_titled(fx, page, "Kept again")));
	auto ed = admin::make_page_editor("frc", ctx);
	click(*ed, "save-draft");
	CHECK(draft_of(fx, page).page.title == "Kept again");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note") == nullptr);
}

TEST_CASE("a loaded page copy typed back to the draft goes when Preview finds nothing unsaved")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::page, page, page_titled(fx, page, "Kept")));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	type_into(*ed, "page-title", "Drafted");
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/pages/frc/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("a page copy that cannot be read is said so, and Discard my changes removes it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture       fx;
	const auto           me   = fx.sign_in_as(auth::role::coach);
	const auto           page = fx.add_page("frc", true);
	admin::draft_payload broken;
	broken.snapshot_json = "{not json";
	REQUIRE(test_support::put_copy(fx.drafts, me, admin::entity_kind::page, page, broken));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	CHECK(text_of(*ed, "unsaved-note-text").ends_with(" could not be read, so this shows what is saved."));
	CHECK(value_of(*ed, "page-title") == "Title frc");
	click(*ed, "discard-mine");
	click(*ed, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("a page copy made with no draft is stale once the page was published since")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		type_into(*ed, "page-title", "Typed title");
		click(*ed, "preview-draft");
	}
	REQUIRE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());

	// Someone publishes a change since (their draft, now gone): the page's
	// revision moves on.
	fx.drafts.raise_item_revision(admin::entity_kind::page, page);

	auto ed = admin::make_page_editor("frc", ctx);
	CHECK(value_of(*ed, "page-title") == "Typed title");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "page-editor-summary") == admin::stale_copy_sentence("page"));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(title_of_copy(fx, page) == "Typed title");
	CHECK(value_of(*ed, "page-title") == "Typed title");

	// Publish refuses it the same way.
	click(*ed, "publish-page");
	CHECK(text_of(*ed, "page-editor-summary") == admin::stale_copy_sentence("page"));
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");

	// Discard my changes starts again from what is saved.
	click(*ed, "discard-mine");
	click(*ed, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(value_of(*ed, "page-title") == "Title frc");
}

// ── Alt text per use: every place in a draft is described ───────────────────

namespace
{
	media::place_entry section_words(long long section, const std::string& image, const std::string& alt)
	{
		return media::place_entry{.key       = {.kind = media::place_kind::section, .id = section},
		                          .image_key = image,
		                          .words     = {.alt_text = alt, .credit = {}, .decorative = false}};
	}

	void tick(Wt::WWidget& root, const std::string& id)
	{
		auto* const box = find_by_id<Wt::WCheckBox>(root, id);
		REQUIRE(box != nullptr);
		box->setChecked(true);
	}
} // namespace

TEST_CASE("places_refusal asks every image place for a description, and Decorative is one")
{
	const std::vector<admin::image_place> places{
	  {.where = "section:4", .key = "frc.hero", .place = {.kind = media::place_kind::section, .id = 4}},
	  {.where = "robot-hero", .key = "robot.hero", .place = {.kind = media::place_kind::robot, .id = 2}}};

	SECTION("no placement at all: both marked, the first reported")
	{
		const auto refusal = admin::places_refusal({}, places);
		REQUIRE(refusal);
		CHECK(refusal.sentence == "Describe this image, or tick Decorative.");
		CHECK(refusal.stands_alone);
		CHECK(refusal.led("Nothing was published") ==
		      "Nothing was published. Describe this image, or tick Decorative.");
		REQUIRE(refusal.marks.size() == 2);
		CHECK(refusal.marks.front().section_id == 4);
		CHECK(refusal.marks.front().needs_alt_text);
		CHECK(refusal.marks.front().message == "Describe this image, or tick Decorative.");
		CHECK(refusal.marks.back().section_id == 0);
	}
	SECTION("described, decorative, or written for another image")
	{
		const std::vector<admin::placement> placed{
		  {.where = "section:4", .key = "frc.hero", .alt_text = "Students at the pit"},
		  {.where = "robot-hero", .key = "robot.hero", .decorative = true}};
		CHECK_FALSE(admin::places_refusal(placed, places));

		const std::vector<admin::placement> other_image{
		  {.where = "section:4", .key = "another.key", .alt_text = "Words for another picture"},
		  {.where = "robot-hero", .key = "robot.hero", .decorative = true}};
		const auto refusal = admin::places_refusal(other_image, places);
		REQUIRE(refusal.marks.size() == 1);
		CHECK(refusal.marks.front().section_id == 4);

		const std::vector<admin::placement> blank{{.where = "section:4", .key = "frc.hero", .alt_text = "   "},
		                                          {.where = "robot-hero", .key = "robot.hero", .decorative = true}};
		CHECK(admin::places_refusal(blank, places));
	}
}

TEST_CASE("Save draft refuses a section image with no description on its Alt text, and Decorative passes")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_described({"frc.hero"}).ok);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "frc.hero");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);
	// A listed image, not a tray photo: its fields show all the same.
	CHECK_FALSE(find_by_id<Wt::WWidget>(*ed, prefix + "-placement")->isHidden());
	CHECK(render(*ed).find("Describe what this image shows here.") != std::string::npos);
	CHECK(find_by_id<Wt::WCheckBox>(*ed, prefix + "-decorative") != nullptr);

	type_into(*ed, "page-title", "FRC, drafted");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, prefix + "-alt-error") == "Describe this image, or tick Decorative.");
	CHECK(text_of(*ed, "page-editor-summary").find("Describe this image, or tick Decorative.") != std::string::npos);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());

	tick(*ed, prefix + "-decorative");
	click(*ed, "save-draft");
	REQUIRE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	const auto placed = placements_of(fx, page);
	REQUIRE(placed.size() == 1);
	CHECK(placed.front().where == where_of(section));
	CHECK(placed.front().key == "frc.hero");
	CHECK(placed.front().decorative);
	CHECK(placed.front().alt_text.empty());
}

TEST_CASE("each section's image fields start from its own place's words, never another's")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page  = fx.add_page("frc", true);
	const auto first = add_image_section(fx, page, 1, "frc.hero");
	const auto again = add_image_section(fx, page, 2, "frc.hero");
	const auto moved = add_image_section(fx, page, 3, "other.key");
	REQUIRE(
	  fx.seed_described({"frc.hero", "other.key"}, {section_words(first, "frc.hero", "Our team at the regional"),
	                                                section_words(again, "frc.hero", "Tim lifting a crate"),
	                                                // Written for another picture than the one it shows now.
	                                                section_words(moved, "frc.hero", "Words for frc.hero")})
	    .ok);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(value_of(*ed, "section-" + std::to_string(first) + "-alt") == "Our team at the regional");
	CHECK(value_of(*ed, "section-" + std::to_string(again) + "-alt") == "Tim lifting a crate");
	CHECK(value_of(*ed, "section-" + std::to_string(moved) + "-alt").empty());

	// Nothing typed: nothing differs, though the words are in the fields, so
	// Preview keeps no working copy.
	click(*ed, "preview-draft");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page).has_value());
}

TEST_CASE("Save draft accepts a section image whose key the image list lacks, with no words")
{
	// Nothing to describe: the image is missing. The Missing-descriptions
	// worklist names the place once the image arrives.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_described({}).ok);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "no.such.image");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "page-title", "FRC, drafted");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "section-" + std::to_string(section) + "-alt-error").empty());
	REQUIRE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(placements_of(fx, page).empty());
}

TEST_CASE("an untouched draft saved before per-place words is no change, and Publish keeps the place's live words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me      = fx.sign_in_as(auth::role::coach);
	const auto     page    = fx.add_page("frc", true);
	const auto     section = add_image_section(fx, page, 1, "frc.hero");
	REQUIRE(fx.seed_described({"frc.hero"}, {section_words(section, "frc.hero", "Live words")}).ok);

	// Saved before every place had to be described: no placement for it.
	auto snap       = admin::page_snapshot{*fx.content.find_page_by_id(page), fx.content.load_sections(page)};
	snap.page.title = "FRC, drafted";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(snap);
	REQUIRE(fx.drafts.save(admin::entity_kind::page, page, payload, std::nullopt, me, 0) ==
	        admin::draft_save::saved);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	// Untouched, Preview stores no copy of it.
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/pages/frc/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());

	ed = admin::make_page_editor("frc", ctx);
	click(*ed, "publish-page");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "FRC, drafted");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	const auto place = fx.media.find_place({.kind = media::place_kind::section, .id = section});
	REQUIRE(place.has_value());
	CHECK(place->words.alt_text == "Live words");
}

// ── The working copy (working-copy spec) ─────────────────────────────────────


TEST_CASE("an opened page editor stores nothing while nothing is changed, with or without a draft", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");
	fx.add_section(page, 2, "hero");

	auto ctx = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		store_typing(*ed);
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	}
	save_draft_as(fx, page, "Drafted title", me + 100);
	{
		auto ed = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		store_typing(*ed);
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	}
}

TEST_CASE("typing is stored as this person's working copy, never the draft, and typing it back ends the copy",
          "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	// Plain text, never a live region: a store is not announced.
	CHECK(text_of(*ed, "editor-bar-status") == "All changes saved");
	CHECK(attribute_of(*ed, "editor-bar-status", "role").empty());
	CHECK(attribute_of(*ed, "editor-bar-status", "aria-live").empty());
	CHECK(find_by_id<Wt::WWidget>(*ed, "discard-mine")->isHidden());

	type_into(*ed, "page-title", "Typed title");
	store_typing(*ed);
	const auto copy = copy_of(fx, me, page);
	REQUIRE(copy.has_value());
	CHECK(copy->page.title == "Typed title");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK_FALSE(find_by_id<Wt::WWidget>(*ed, "discard-mine")->isHidden());
	// Nothing said on the screen.
	CHECK(text_of(*ed, "page-editor-summary").empty());

	type_into(*ed, "page-title", "Title frc");
	store_typing(*ed);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(find_by_id<Wt::WWidget>(*ed, "discard-mine")->isHidden());
}

TEST_CASE("reopening the page editor restores the copy with the note and Discard my changes…", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		type_into(*ed, "page-title", "Typed title");
		store_typing(*ed);
	}
	auto ed = admin::make_page_editor("frc", ctx);
	CHECK(value_of(*ed, "page-title") == "Typed title");
	const auto stored = fx.drafts.find_unsaved(me, admin::entity_kind::page, page);
	REQUIRE(stored.has_value());
	CHECK(text_of(*ed, "unsaved-note-text") ==
	      admin::working_note_words(
	        ui::short_when(stored->saved_at, display::date_format{}, attendance::team_zone().value_or(nullptr))));
	CHECK(text_of(*ed, "unsaved-note-text").ends_with(" aren't submitted yet."));
	CHECK_FALSE(find_by_id<Wt::WWidget>(*ed, "discard-mine")->isHidden());
	// Opened over the copy, nothing changed: the copy stays as it is.
	store_typing(*ed);
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::page, page)->copy_version == stored->copy_version);
}

TEST_CASE("Submit for review hands the copy to the draft and ends it", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	CHECK(find_by_id<Wt::WPushButton>(*ed, "save-draft")->text().toUTF8() == "Submit for review");
	type_into(*ed, "page-title", "Submitted title");
	store_typing(*ed);
	click(*ed, "save-draft");
	CHECK(draft_of(fx, page).page.title == "Submitted title");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(test_support::toast_said() == "Submitted for review.");

	// Typed and submitted at once (no store between): the press stores the
	// form first, and no copy is left behind.
	type_into(*ed, "page-title", "Typed then submitted");
	click(*ed, "save-draft");
	CHECK(draft_of(fx, page).page.title == "Typed then submitted");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	// A store landing after the Submit finds the form as submitted: nothing.
	store_typing(*ed);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());

	// Nothing changed: nothing to submit.
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "page-editor-summary") == "There are no changes to submit.");
}

TEST_CASE("Submit for review refuses a copy whose page moved on since, keeping it", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	type_into(*ed, "page-title", "My title");
	store_typing(*ed);
	// Someone else submits meanwhile.
	save_draft_as(fx, page, "Their title", me + 100);

	click(*ed, "save-draft");
	CHECK(
	  text_of(*ed, "page-editor-summary") ==
	  "This page changed since you started editing. Discard your changes to start again from the current version.");
	CHECK(draft_of(fx, page).page.title == "Their title");
	CHECK(copy_of(fx, me, page)->page.title == "My title");
	CHECK(value_of(*ed, "page-title") == "My title");
}

TEST_CASE("a copy begun after the page moved on under an open editor is stale too", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	// Submitted by someone else before this tab typed anything.
	save_draft_as(fx, page, "Their title", me + 100);
	type_into(*ed, "page-title", "My title");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "page-editor-summary").starts_with("This page changed since you started editing."));
	CHECK(draft_of(fx, page).page.title == "Their title");
}

TEST_CASE("Discard my changes… asks, then ends the copy and shows what is saved", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	type_into(*ed, "page-title", "Typed title");
	store_typing(*ed);
	click(*ed, "discard-mine");
	CHECK(text_of(*ed, "editor-confirm-question") == "Discard your changes? The live page is not affected.");
	CHECK(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	click(*ed, "discard-mine-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(value_of(*ed, "page-title") == "Title frc");
	CHECK(test_support::toast_said() == "Discarded your changes. This is the live page.");
}

TEST_CASE("Publish… publishes this person's copy", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	type_into(*ed, "page-title", "Published title");
	store_typing(*ed);
	click(*ed, "publish-page");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "Published title");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
}

TEST_CASE("someone else's Submit between Publish…'s press and its confirm is refused as stale, keeping the copy",
          "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	type_into(*ed, "page-title", "My title");
	store_typing(*ed);
	click(*ed, "publish-page");
	// The question is open; someone else submits meanwhile.
	save_draft_as(fx, page, "Their title", me + 100);
	click(*ed, "publish-confirm");

	CHECK(
	  text_of(*ed, "page-editor-summary") ==
	  "This page changed since you started editing. Discard your changes to start again from the current version.");
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK(draft_of(fx, page).page.title == "Their title");
	CHECK(copy_of(fx, me, page)->page.title == "My title");
}

TEST_CASE("a refused Publish… leads with Nothing was published, at the press and at the confirm", "[working]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	// At the press: the copy is checked as Submit checks it, in Publish's words.
	type_into(*ed, "page-title", "");
	click(*ed, "publish-page");
	CHECK(text_of(*ed, "page-editor-summary") == "Nothing was published: the page needs a title.");
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");

	// At the confirm: the typing posted with it is checked again, the same way.
	type_into(*ed, "page-title", "A title");
	click(*ed, "publish-page");
	type_into(*ed, "page-title", "");
	click(*ed, "publish-confirm");
	CHECK(text_of(*ed, "page-editor-summary") == "Nothing was published: the page needs a title.");
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(copy_of(fx, me, page).has_value());
}

TEST_CASE("a second tab's store finds the other tab's copy and stores nothing more", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           one  = admin::make_page_editor("frc", ctx);
	auto           two  = admin::make_page_editor("frc", ctx);

	type_into(*one, "page-title", "From tab one");
	store_typing(*one);
	type_into(*two, "page-title", "From tab two");
	store_typing(*two);
	CHECK(text_of(*two, "page-editor-summary") ==
	      "You're editing this in another tab or window. Reload this page to continue here.");
	CHECK(copy_of(fx, me, page)->page.title == "From tab one");

	// It has stopped: a later store, or a press, writes nothing either.
	type_into(*two, "page-title", "Tab two again");
	click(*two, "save-draft");
	CHECK(copy_of(fx, me, page)->page.title == "From tab one");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
}

TEST_CASE("a failed store is reported, and the next store writes the typing", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);
	// Try again is the script's, hidden until a store fails.
	CHECK(attribute_of(*ed, "working-retry", "hidden") == "hidden");

	type_into(*ed, "page-title", "Typed title");
	auto* const summary = find_by_id<Wt::WText>(*ed, "page-editor-summary");
	REQUIRE(summary != nullptr);
	{
		refuse_copies refusing{fx.db_path};
		// The person is typing in the title when the browser's store fails:
		// said, as an alert, but the focus stays in the field.
		app.setFocus("page-title", 0, 0);
		store_typing(*ed);
		CHECK(text_of(*ed, "page-editor-summary") ==
		      "Your last changes couldn't be saved. They're still on this page; we'll try again.");
		CHECK_FALSE(summary->isHidden());
		CHECK(summary->attributeValue("role").toUTF8() == "alert");
		CHECK(app.focus() == "page-title");
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
		// Failing again is said again, and still leaves the focus alone.
		store_typing(*ed);
		CHECK(text_of(*ed, "page-editor-summary").starts_with("Your last changes couldn't be saved."));
		CHECK(app.focus() == "page-title");
		// A press's own store failing is the screen's ordinary report:
		// focused.
		click(*ed, "save-draft");
		CHECK(app.focus() == "page-editor-summary");
	}
	CHECK(value_of(*ed, "page-title") == "Typed title");
	store_typing(*ed);
	CHECK(copy_of(fx, me, page)->page.title == "Typed title");
	// Saved after all: the failure is no longer said, so "All changes saved"
	// never sits under "couldn't be saved".
	CHECK(summary->isHidden());

	// The same after a failure nobody pressed for, recovered by the next
	// store (unchanged now, since what failed is what is stored).
	{
		refuse_copies refusing{fx.db_path};
		type_into(*ed, "page-title", "Typed again");
		store_typing(*ed);
		CHECK_FALSE(summary->isHidden());
	}
	store_typing(*ed);
	CHECK(summary->isHidden());
	CHECK(copy_of(fx, me, page)->page.title == "Typed again");

	// A press's own refusal is not a store's failure: a store leaves it.
	type_into(*ed, "page-title", "");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "page-editor-summary") == "The draft was not saved: the page needs a title.");
	type_into(*ed, "page-title", "Typed once more");
	store_typing(*ed);
	CHECK_FALSE(summary->isHidden());
}

TEST_CASE("a store after the sign-in ended retires the tab and writes nothing", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	type_into(*ed, "page-title", "Typed by nobody");
	fx.remove_account(me);
	store_typing(*ed);
	CHECK(fx.signed_out);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

// The working-copy spec's rule: every store re-checks the sign-in, so typing
// a tab sends after its sign-in ended (another browser's claim, a password
// change, a Sign out) retires the tab and is never written under nobody.
TEST_CASE("a store after the sign-in ended elsewhere retires the tab and writes no copy", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	auto           ed   = admin::make_page_editor("frc", ctx);

	type_into(*ed, "page-title", "Typed after the sign-in ended");
	// The account is still there; this tab's sign-in is not.
	fx.session.token_hash = "ended-elsewhere";
	store_typing(*ed);
	CHECK(fx.signed_out);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
}

TEST_CASE("without JavaScript a press stores the form first, and an unchanged form keeps no copy", "[working]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		click(*ed, "preview-draft");
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	}
	auto ed = admin::make_page_editor("frc", ctx);
	type_into(*ed, "page-title", "Typed without scripts");
	click(*ed, "add-section");
	CHECK(copy_of(fx, me, page)->page.title == "Typed without scripts");
	CHECK(copy_of(fx, me, page)->sections.size() == 1);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
}

TEST_CASE("a takedown found by a store leaves the photo out of the typing and keeps the rest", "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me      = fx.sign_in_as(auth::role::coach);
	const auto     page    = fx.add_page("frc", true);
	const auto     section = fx.add_section(page, 1, "hero");
	auto           ctx     = fx.context();
	auto           ed      = admin::make_page_editor("frc", ctx);

	const auto prefix = "section-" + std::to_string(section);
	type_into(*ed, prefix + "-asset-key", "staff.rivera");
	type_into(*ed, "page-title", "Typed title");
	store_typing(*ed);
	REQUIRE(copy_of(fx, me, page)->sections.front().asset_key == "staff.rivera");

	// A person-photo takedown, while this tab is open.
	REQUIRE(fx.drafts.strip_key_from_unsaved("staff.rivera"));
	type_into(*ed, "page-title", "Typed again");
	// Found by a store nobody pressed for: said as an alert, and the focus
	// stays where the person is typing.
	app.setFocus("page-title", 0, 0);
	store_typing(*ed);
	CHECK(app.focus() == "page-title");
	CHECK(find_by_id<Wt::WText>(*ed, "page-editor-summary")->attributeValue("role").toUTF8() == "alert");
	const auto copy = copy_of(fx, me, page);
	REQUIRE(copy.has_value());
	CHECK(copy->page.title == "Typed again");
	CHECK(copy->sections.front().asset_key.empty());
	CHECK(value_of(*ed, prefix + "-asset-key").empty());
	CHECK(value_of(*ed, "page-title") == "Typed again");
	CHECK(text_of(*ed, "page-editor-summary") ==
	      "A photo in your changes was removed from the site, so it was taken out here too.");
}

TEST_CASE("a gallery section's Display select is stored with the copy, submitted to the draft and read back",
          "[working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me      = fx.sign_in_as(auth::role::coach);
	const auto     page    = fx.add_page("media", true);
	const auto     gallery = fx.add_section(page, 1, "gallery");
	const auto     hero    = fx.add_section(page, 2, "hero");
	const auto     prefix  = "section-" + std::to_string(gallery);

	auto ctx = fx.context();
	{
		auto ed = admin::make_page_editor("media", ctx);
		REQUIRE(ed != nullptr);
		auto* const display = find_by_id<Wt::WComboBox>(*ed, prefix + "-display");
		REQUIRE(display != nullptr);
		REQUIRE(display->count() == 3);
		CHECK(display->itemText(0).toUTF8() == "Automatic");
		CHECK(display->itemText(1).toUTF8() == "Grid");
		CHECK(display->itemText(2).toUTF8() == "Strip");
		CHECK(display->currentIndex() == 0);
		// Its help button says what Automatic chooses.
		CHECK(text_of(*ed, prefix + "-display-help-text").find("Automatic picks by how many") != std::string::npos);
		// Only a gallery has one.
		CHECK(find_by_id<Wt::WComboBox>(*ed, "section-" + std::to_string(hero) + "-display") == nullptr);

		// Nothing chosen: nothing stored.
		store_typing(*ed);
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());

		display->setCurrentIndex(2);
		store_typing(*ed);
		const auto copy = copy_of(fx, me, page);
		REQUIRE(copy.has_value());
		CHECK(copy->sections.at(0).gallery_display == "strip");
	}

	// Reopened over the copy, the choice is shown; Submit carries it to the
	// draft.
	auto ed = admin::make_page_editor("media", ctx);
	CHECK(find_by_id<Wt::WComboBox>(*ed, prefix + "-display")->currentIndex() == 2);
	click(*ed, "save-draft");
	const auto draft = draft_of(fx, page);
	const auto found = std::ranges::find(draft.sections, gallery, &section_entry::id);
	REQUIRE(found != draft.sections.end());
	CHECK(found->gallery_display == "strip");
	// The live page is untouched until Publish.
	CHECK(fx.content.load_sections(page).at(0).gallery_display == "automatic");
}

TEST_CASE("a change summary names a gallery's display")
{
	admin::page_snapshot before;
	before.page.slug = "media";
	section_entry gallery;
	gallery.id   = 1;
	gallery.type = "gallery";
	before.sections.push_back(gallery);
	auto after                        = before;
	after.sections[0].gallery_display = "grid";
	CHECK(admin::describe_page_change(before, after) == "Changed section content");
}

// Wt calls a widget's virtual load() when the widget joins a loaded tree; an
// editor declaring its own load() silently overrides it and never loads (Wt
// logs "improper load() implementation").
TEST_CASE("the page editor loads as a Wt widget once it joins the page")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	auto* const editor = ed.get();
	app.root()->addWidget(std::move(ed));
	CHECK(editor->loaded());
}

TEST_CASE("each section block carries the id Used in lands on", "[anchors]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page    = fx.add_page("frc", true);
	const auto     section = fx.add_section(page, 1, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	// The disclosure's wrapper (accordion spec §3), its fields inside.
	auto* const block = find_by_id<Wt::WWidget>(*ed, "section-" + std::to_string(section));
	REQUIRE(block != nullptr);
	CHECK(render(*block).find("<details") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*block, "section-" + std::to_string(section) + "-body") != nullptr);
}

TEST_CASE("every page detail and section field has its help")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	const auto     text = fx.add_section(page, 1, "text");
	const auto     gal  = fx.add_section(page, 2, "gallery");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto expect_help = [&](const std::string& id, const std::string& words) {
		INFO(id);
		CHECK(find_by_id<Wt::WPushButton>(*ed, id + "-help-button") != nullptr);
		CHECK(text_of(*ed, id + "-help-text") == words);
		CHECK(attribute_of(*ed, id, "aria-describedby").find(id + "-help-text") != std::string::npos);
	};
	expect_help("page-slug",
	            "The last part of this page's address: northtownrobotics.com/<slug>. Lower-case letters, "
	            "digits and hyphens. Changing it changes the address, and old links to the page stop working.");
	expect_help("page-title",
	            "The page's main heading, and the name shown in the browser tab and in search results.");
	expect_help("page-nav-label", "The page's name in the site's menu. Leave it blank to use the title.");
	expect_help("page-meta-description",
	            "One or two sentences that search engines may show under the page's name in their results. "
	            "Visitors don't see it on the page.");
	// The order is the Pages list's (toasts and drag batch §6): no field.
	CHECK(find_by_id<Wt::WWidget>(*ed, "page-nav-order") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "page-nav-order-help-button") == nullptr);

	for(const auto id: {text, gal})
	{
		const auto p = "section-" + std::to_string(id);
		expect_help(
		  p + "-type",
		  "What kind of section this is. The type decides which fields it has and how it looks on the page.");
		expect_help(p + "-heading",
		            "The section's heading on the page. Leave it blank for a section that needs none. It also names "
		            "the section in this list.");
		CHECK(find_by_id<Wt::WPushButton>(*ed, p + "-ordinal-help-button") == nullptr);
	}
	const auto tp = "section-" + std::to_string(text);
	expect_help(tp + "-body", "The section's text. Use the toolbar for bold, links, lists and headings.");
	const auto gp = "section-" + std::to_string(gal);
	CHECK(find_by_id<Wt::WPushButton>(*ed, gp + "-asset-key-help-button") != nullptr);
	CHECK(text_of(*ed, gp + "-asset-key-help-text") ==
	      "The album's name. This gallery shows its photos, which you add, order and describe below.");
	// The "?" alone says it: no paragraph repeating it, and the field is
	// described by its error and the help, once each.
	CHECK(find_by_id<Wt::WWidget>(*ed, gp + "-asset-key-help") == nullptr);
	CHECK(attribute_of(*ed, gp + "-asset-key", "aria-describedby") ==
	      gp + "-asset-key-error " + gp + "-asset-key-help-text");
	expect_help(gp + "-display",
	            "How the gallery's photos are laid out: Automatic picks by how many there are, Grid shows them all, "
	            "Strip shows one row to scroll through.");
	CHECK(find_by_id<Wt::WWidget>(*ed, gp + "-display-help") == nullptr);
}

// ── Sections as an accordion (accordion spec §3) ─────────────────────────────

namespace
{
	// The words a section's <summary> holds, tags removed: the heading (or
	// type) and the hidden suffix after it.
	std::string summary_words(Wt::WWidget& root, const std::string& wrapper)
	{
		const auto html  = html_of(root, wrapper);
		const auto open  = html.find("<summary");
		const auto close = html.find("</summary>");
		REQUIRE(open != std::string::npos);
		REQUIRE(close != std::string::npos);
		const auto  inner = html.substr(html.find('>', open) + 1, close - html.find('>', open) - 1);
		std::string words;
		bool        in_tag = false;
		for(const char c: inner)
		{
			if(c == '<')
			{
				in_tag = true;
			}
			else if(c == '>')
			{
				in_tag = false;
			}
			else if(!in_tag)
			{
				words += c;
			}
		}
		return words;
	}

	bool drawn_open(Wt::WWidget& root, const std::string& wrapper)
	{
		return html_of(root, wrapper).find(R"(<details class="section-block" open="open">)") != std::string::npos;
	}

	// What a widget has queued for the browser.
	std::string queued_js(Wt::WWidget& root, const std::string& id)
	{
		auto* const widget = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(widget != nullptr);
		std::stringstream html;
		Wt::WStringStream js;
		widget->htmlText(html, js);
		return js.str();
	}

	admin::section_list_bridge& bridge_of(Wt::WWidget& root)
	{
		auto* const bridge = find_by_id<admin::section_list_bridge>(root, "section-list-bridge");
		REQUIRE(bridge != nullptr);
		return *bridge;
	}

	int build_of(Wt::WWidget& root)
	{
		return std::stoi(attribute_of(root, "section-list", "data-section-build"));
	}
} // namespace

TEST_CASE("a section is a closed disclosure named by its heading", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto intro   = add_filled_section(fx, page, 1, "Intro");
	const auto gallery = fx.add_section(page, 2, "gallery");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto first = "section-" + std::to_string(intro);
	CHECK(html_of(*ed, first).find(R"(<details class="section-block">)") != std::string::npos);
	CHECK_FALSE(drawn_open(*ed, first));
	CHECK(summary_words(*ed, first) == "Intro, Text, section 1 of 2");
	CHECK(html_of(*ed, first).find(R"(class="visually-hidden")") != std::string::npos);
	CHECK(attribute_of(*ed, first, "data-section-index") == "0");
	CHECK(attribute_of(*ed, first, "data-drag") == "on");
	CHECK(summary_words(*ed, "section-" + std::to_string(gallery)) ==
	      "Gallery (no heading), Gallery, section 2 of 2");
	CHECK(html_of(*ed, "section-list").find("data-section-list") != std::string::npos);
	CHECK_FALSE(attribute_of(*ed, "section-list", "data-section-build").empty());

	// The Order field is gone: the list's order is the order.
	CHECK(find_by_id<Wt::WWidget>(*ed, first + "-ordinal") == nullptr);
	CHECK(render(*ed).find("-ordinal") == std::string::npos);
}

TEST_CASE("a section's summary is text, and an unknown type says so", "[accordion]")
{
	section_entry s;
	s.type    = "text";
	s.heading = "  <b>x</b>  ";
	CHECK(admin::section_summary(s) == "<b>x</b>");
	s.heading = "";
	s.type    = "gallery";
	CHECK(admin::section_summary(s) == "Gallery (no heading)");
	s.type = "no-such-type";
	CHECK(admin::section_summary(s) == "Unrecognized section (no heading)");
	CHECK(admin::section_summary_suffix(s, 2, 3) == ", Unrecognized section, section 2 of 3");

	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx;
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_filled_section(fx, page, 1, "<b>x</b>");
	auto                        ctx     = fx.context();
	auto                        ed      = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = html_of(*ed, "section-" + std::to_string(section));
	CHECK(html.find("&lt;b&gt;x&lt;/b&gt;") != std::string::npos);
	CHECK(html.find("<b>x</b>") == std::string::npos);
}

TEST_CASE("moves reorder through the working copy", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page   = fx.add_page("frc", true);
	const auto intro  = add_filled_section(fx, page, 1, "Intro");
	const auto middle = add_filled_section(fx, page, 2, "Middle");
	const auto end    = add_filled_section(fx, page, 3, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto p        = [](long long id) { return "section-" + std::to_string(id); };
	const auto disabled = [&](const std::string& id) {
		auto* const button = find_by_id<Wt::WPushButton>(*ed, id);
		REQUIRE(button != nullptr);
		return button->isDisabled();
	};
	CHECK(disabled(p(intro) + "-first"));
	CHECK(disabled(p(intro) + "-earlier"));
	CHECK_FALSE(disabled(p(intro) + "-later"));
	CHECK_FALSE(disabled(p(intro) + "-last"));
	CHECK_FALSE(disabled(p(end) + "-first"));
	CHECK_FALSE(disabled(p(end) + "-earlier"));
	CHECK(disabled(p(end) + "-later"));
	CHECK(disabled(p(end) + "-last"));

	// What is typed goes with the move.
	type_into(*ed, p(middle) + "-heading", "Middle, typed");
	click(*ed, p(intro) + "-later");
	const auto copy = copy_of(fx, fx.session.user_id, page);
	REQUIRE(copy.has_value());
	REQUIRE(copy->sections.size() == 3);
	CHECK(copy->sections[0].id == middle);
	CHECK(copy->sections[0].heading == "Middle, typed");
	CHECK(copy->sections[1].id == intro);
	CHECK(copy->sections[1].ordinal == 2);
	CHECK(copy->sections[2].id == end);
	CHECK(test_support::toast_said() == "Moved Intro to position 2 of 3.");
	// Redrawn in the new order, the moved section open.
	CHECK(attribute_of(*ed, p(intro), "data-section-index") == "1");
	CHECK(summary_words(*ed, p(intro)) == "Intro, Text, section 2 of 3");
	CHECK(drawn_open(*ed, p(intro)));
	CHECK_FALSE(drawn_open(*ed, p(end)));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());

	click(*ed, p(intro) + "-last");
	const auto last = copy_of(fx, fx.session.user_id, page);
	REQUIRE(last.has_value());
	CHECK(last->sections[2].id == intro);
	CHECK(test_support::toast_said() == "Moved Intro to position 3 of 3.");

	click(*ed, p(intro) + "-first");
	const auto back = copy_of(fx, fx.session.user_id, page);
	REQUIRE(back.has_value());
	CHECK(back->sections[0].id == intro);
}

TEST_CASE("the open sections stay open across a rebuild", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page   = fx.add_page("frc", true);
	const auto opened = add_filled_section(fx, page, 1, "Opened");
	const auto closed = add_filled_section(fx, page, 2, "Closed");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto p = [](long long id) { return "section-" + std::to_string(id); };
	bridge_of(*ed).toggled().emit(p(opened), 1);
	bridge_of(*ed).toggled().emit(p(closed), 1);
	bridge_of(*ed).toggled().emit(p(closed), 0);
	// Not a section of this list: nothing.
	bridge_of(*ed).toggled().emit("section-999999", 1);
	click(*ed, "add-section");

	CHECK(drawn_open(*ed, p(opened)));
	CHECK_FALSE(drawn_open(*ed, p(closed)));
	// A new section is open too.
	CHECK(drawn_open(*ed, "section-new-1"));
}

TEST_CASE("a drop the server does not act on puts the browser's drag back", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Intro");
	add_filled_section(fx, page, 2, "Middle");
	add_filled_section(fx, page, 3, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// What the browser is told: the lifted section (still outlined) takes the
	// focus back on its summary, and its outline goes. Read once per drop:
	// rendering hands the statements over.
	const auto put_back = [&] {
		const auto js = queued_js(*ed, "section-list-bridge");
		CHECK(js.find("[data-section-list] > .is-drag-origin > details > summary") != std::string::npos);
		CHECK(js.find("preventScroll:true") != std::string::npos);
		CHECK(js.find("classList.remove('is-drag-origin')") != std::string::npos);
	};

	SECTION("a drop from an older list")
	{
		const auto old_build = build_of(*ed);
		click(*ed, "add-section");
		REQUIRE(build_of(*ed) != old_build);
		(void)queued_js(*ed, "section-list-bridge");
		bridge_of(*ed).dropped().emit(0, 2, old_build);
		CHECK(text_of(*ed, "page-editor-summary") == "This list changed since it was shown. Nothing was moved.");
		put_back();
	}
	SECTION("a place outside the list")
	{
		(void)queued_js(*ed, "section-list-bridge");
		bridge_of(*ed).dropped().emit(0, 9, build_of(*ed));
		put_back();
		CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page).has_value());
	}
	SECTION("a drop onto its own place")
	{
		(void)queued_js(*ed, "section-list-bridge");
		bridge_of(*ed).dropped().emit(1, 1, build_of(*ed));
		put_back();
	}
}

TEST_CASE("a stale drop is refused", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page  = fx.add_page("frc", true);
	const auto intro = add_filled_section(fx, page, 1, "Intro");
	add_filled_section(fx, page, 2, "Middle");
	add_filled_section(fx, page, 3, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	const auto old_build = build_of(*ed);
	click(*ed, "section-" + std::to_string(intro) + "-later");
	const auto stored = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page);
	REQUIRE(stored.has_value());
	CHECK(build_of(*ed) != old_build);

	bridge_of(*ed).dropped().emit(0, 2, old_build);
	const auto after = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page);
	REQUIRE(after.has_value());
	CHECK(after->payload.snapshot_json == stored->payload.snapshot_json);
	CHECK(text_of(*ed, "page-editor-summary") == "This list changed since it was shown. Nothing was moved.");

	// The current build's drop moves.
	bridge_of(*ed).dropped().emit(0, 2, build_of(*ed));
	const auto dropped = copy_of(fx, fx.session.user_id, page);
	REQUIRE(dropped.has_value());
	CHECK(dropped->sections[2].heading == "Middle");
}

TEST_CASE("a drop moves the section and refocuses its summary", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page   = fx.add_page("frc", true);
	const auto intro  = add_filled_section(fx, page, 1, "Intro");
	const auto middle = add_filled_section(fx, page, 2, "Middle");
	const auto end    = add_filled_section(fx, page, 3, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Intro lifted from the top and dropped last.
	bridge_of(*ed).dropped().emit(0, 2, build_of(*ed));
	const auto copy = copy_of(fx, fx.session.user_id, page);
	REQUIRE(copy.has_value());
	REQUIRE(copy->sections.size() == 3);
	CHECK(copy->sections[0].id == middle);
	CHECK(copy->sections[1].id == end);
	CHECK(copy->sections[2].id == intro);
	CHECK(copy->sections[2].ordinal == 3);
	CHECK(test_support::toast_said() == "Moved Intro to position 3 of 3.");
	const auto prefix = "section-" + std::to_string(intro);
	CHECK(attribute_of(*ed, prefix, "data-section-index") == "2");
	// The focus goes to the moved section's summary, in place: the bar the
	// drag lifted was rebuilt under it. (Read once, before anything else
	// renders: rendering hands the statements over.)
	const auto js = queued_js(*ed, prefix);
	CHECK(js.find("summary") != std::string::npos);
	CHECK(js.find("preventScroll:true") != std::string::npos);
	// Dragged by its closed bar, it stays closed.
	CHECK_FALSE(drawn_open(*ed, prefix));
}

TEST_CASE("a section's summary follows its heading field in the browser", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto intro   = add_filled_section(fx, page, 1, "Intro");
	const auto gallery = fx.add_section(page, 2, "gallery");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	// What section_drag.js shows once the heading is erased.
	CHECK(attribute_of(*ed, "section-" + std::to_string(intro), "data-section-untitled") == "Text (no heading)");
	CHECK(attribute_of(*ed, "section-" + std::to_string(gallery), "data-section-untitled") ==
	      "Gallery (no heading)");
}

TEST_CASE("a refusal opens its section", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_described({"frc.hero"}).ok);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "frc.hero");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);

	type_into(*ed, "page-title", "FRC, drafted");
	click(*ed, "save-draft");
	REQUIRE(text_of(*ed, prefix + "-alt-error") == "Describe this image, or tick Decorative.");
	// Read once: rendering hands the statements over.
	const auto js = queued_js(*ed, prefix);
	CHECK(js.find("#" + prefix + " details") != std::string::npos);
	CHECK(js.find("open=true") != std::string::npos);

	// And it is in the open set: the next rebuild draws it open.
	click(*ed, "add-section");
	CHECK(drawn_open(*ed, prefix));
}

TEST_CASE("without JavaScript a refusal draws its section open", "[accordion]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_described({"frc.hero"}).ok);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "frc.hero");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);
	CHECK_FALSE(drawn_open(*ed, prefix));
	// No drag without scripts.
	CHECK(attribute_of(*ed, prefix, "data-drag") == "off");

	type_into(*ed, "page-title", "FRC, drafted");
	click(*ed, "save-draft");
	REQUIRE(text_of(*ed, prefix + "-alt-error") == "Describe this image, or tick Decorative.");
	CHECK(drawn_open(*ed, prefix));
	// The field typed into is still the one drawn.
	CHECK(value_of(*ed, "page-title") == "FRC, drafted");
}

TEST_CASE("without JavaScript a press inside a section keeps it open", "[accordion]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_filled_section(fx, page, 1, "Intro");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);
	CHECK_FALSE(drawn_open(*ed, prefix));
	// The Markdown field's own Preview, which posts and rebuilds nothing.
	click(*ed, prefix + "-body-preview-button");
	CHECK(drawn_open(*ed, prefix));
}

TEST_CASE("a closed section's typing is stored", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_filled_section(fx, page, 1, "Intro");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);
	CHECK_FALSE(drawn_open(*ed, prefix));

	type_into(*ed, prefix + "-heading", "Typed while closed");
	store_typing(*ed);
	CHECK_FALSE(drawn_open(*ed, prefix));
	const auto copy = copy_of(fx, fx.session.user_id, page);
	REQUIRE(copy.has_value());
	CHECK(copy->sections.front().heading == "Typed while closed");
}

TEST_CASE("with JavaScript a section's client-only buttons make no round trip", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_filled_section(fx, page, 1, "Intro");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto p = "section-" + std::to_string(section);
	// The Markdown toolbar, its tabs and the help buttons are answered in
	// the browser alone: nothing on the server listens to them.
	for(const auto& id: {p + "-body-bold", p + "-body-write-tab", p + "-body-preview-tab",
	                     p + "-heading-help-button", p + "-type-help-button"})
	{
		INFO(id);
		auto* const button = find_by_id<Wt::WPushButton>(*ed, id);
		REQUIRE(button != nullptr);
		CHECK_FALSE(button->clicked().isConnected());
	}
	// A press that posts still keeps its section open.
	CHECK(find_by_id<Wt::WPushButton>(*ed, p + "-later") != nullptr);
}

TEST_CASE("a section's actions are one group named by its number", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page  = fx.add_page("frc", true);
	const auto intro = add_filled_section(fx, page, 1, "Intro");
	add_filled_section(fx, page, 2, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = html_of(*ed, "section-" + std::to_string(intro));
	CHECK(html.find(R"(aria-label="Section 1 actions")") != std::string::npos);
	CHECK(html.find("Move section 1") == std::string::npos);
}

TEST_CASE("after a move the focus stays on the button pressed, or its neighbour at an end", "[accordion]")
{
	using admin::section_move_focus;
	// In the middle of a list of four, every button stays enabled.
	CHECK(section_move_focus("earlier", 1, 4) == "earlier");
	CHECK(section_move_focus("later", 2, 4) == "later");
	// Reaching the top disables First and Move earlier.
	CHECK(section_move_focus("first", 0, 4) == "later");
	CHECK(section_move_focus("earlier", 0, 4) == "later");
	// Reaching the bottom disables Move later and Last.
	CHECK(section_move_focus("later", 3, 4) == "earlier");
	CHECK(section_move_focus("last", 3, 4) == "earlier");
}

TEST_CASE("a section's bar says the type chosen, once redrawn", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto section = fx.add_section(page, 1, "text");
	fx.add_section(page, 2, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(section);
	CHECK(summary_words(*ed, prefix) == "Text (no heading), Text, section 1 of 2");
	// A known type has nothing for section_drag.js to say instead of the
	// first option's label.
	CHECK_FALSE(html_of(*ed, prefix).find("data-section-unrecognized") != std::string::npos);

	auto* const type = find_by_id<Wt::WComboBox>(*ed, prefix + "-type");
	REQUIRE(type != nullptr);
	const auto gallery =
	  std::ranges::find(content::section_types, std::string_view{"gallery"}, &content::section_type_info::id) -
	  content::section_types.begin();
	type->setCurrentIndex(static_cast<int>(gallery));
	click(*ed, "add-section");
	CHECK(summary_words(*ed, prefix) == "Gallery (no heading), Gallery, section 1 of 3");
	CHECK(attribute_of(*ed, prefix, "data-section-untitled") == "Gallery (no heading)");
}

TEST_CASE("an unrecognized section tells the browser what its first option means", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	const auto section = fx.add_section(page, 1, "no-such-type");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(attribute_of(*ed, "section-" + std::to_string(section), "data-section-unrecognized") ==
	      "Unrecognized section");
}

TEST_CASE("each section says whether it was drawn open", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page   = fx.add_page("frc", true);
	const auto opened = add_filled_section(fx, page, 1, "Opened");
	const auto closed = add_filled_section(fx, page, 2, "Closed");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto p = [](long long id) { return "section-" + std::to_string(id); };
	CHECK(attribute_of(*ed, p(opened), "data-section-open") == "0");

	// What section_drag.js compares a toggle with, so a section the server
	// drew open is not reported back.
	bridge_of(*ed).toggled().emit(p(opened), 1);
	click(*ed, "add-section");
	CHECK(attribute_of(*ed, p(opened), "data-section-open") == "1");
	CHECK(attribute_of(*ed, p(closed), "data-section-open") == "0");
	CHECK(attribute_of(*ed, "section-new-1", "data-section-open") == "1");
}

TEST_CASE("a new section open before Publish is drawn open under its published id", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Intro");
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "add-section");
	REQUIRE(drawn_open(*ed, "section-new-1"));
	type_into(*ed, "section-new-1-heading", "Added and open");
	store_typing(*ed);
	click(*ed, "publish-page");
	click(*ed, "publish-confirm");

	const auto sections = fx.content.load_sections(page);
	const auto added    = std::ranges::find(sections, std::string{"Added and open"}, &section_entry::heading);
	REQUIRE(added != sections.end());
	CHECK(drawn_open(*ed, "section-" + std::to_string(added->id)));
	CHECK_FALSE(drawn_open(*ed, "section-" + std::to_string(sections.front().id)));
}

TEST_CASE("a Publish whose descriptions are not saved says so, ends the copy and keeps a new section open",
          "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Intro");
	REQUIRE(fx.seed_described({"frc.hero"}).ok);
	int  nav_rebuilds  = 0;
	auto ctx           = fx.context();
	ctx.on_nav_changed = [&] { ++nav_rebuilds; };
	auto ed            = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "add-section");
	REQUIRE(drawn_open(*ed, "section-new-1"));
	type_into(*ed, "section-new-1-heading", "Added and open");
	type_into(*ed, "section-new-1-asset-key", "frc.hero");
	// A key typed and left: the server shows the place's fields for it.
	find_by_id<Wt::WFormWidget>(*ed, "section-new-1-asset-key")->changed().emit();
	type_into(*ed, "section-new-1-alt", "Tim lifting a crate");
	store_typing(*ed);
	click(*ed, "publish-page");
	{
		// The content is written to the database; the image list's save,
		// the descriptions, is refused.
		const read_only_media locked{fx.media_root};
		click(*ed, "publish-confirm");
	}

	const auto sections = fx.content.load_sections(page);
	const auto added    = std::ranges::find(sections, std::string{"Added and open"}, &section_entry::heading);
	REQUIRE(added != sections.end());
	CHECK(text_of(*ed, "page-editor-summary").starts_with("Published, but the images' descriptions were not saved"));
	CHECK_FALSE(copy_of(fx, me, page).has_value());
	CHECK(drawn_open(*ed, "section-" + std::to_string(added->id)));
	CHECK(nav_rebuilds == 1);
}

TEST_CASE("the Slug help names the site's own address", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	fx.add_page("frc", true);
	auto ctx     = fx.context();
	ctx.site_url = "https://staging.example.org/";
	auto ed      = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(text_of(*ed, "page-slug-help-text") ==
	      "The last part of this page's address: staging.example.org/<slug>. Lower-case letters, digits and "
	      "hyphens. Changing it changes the address, and old links to the page stop working.");
}

TEST_CASE("without JavaScript a move button's press opens its section", "[accordion]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page  = fx.add_page("frc", true);
	const auto intro = add_filled_section(fx, page, 1, "Intro");
	add_filled_section(fx, page, 2, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(intro);
	CHECK_FALSE(drawn_open(*ed, prefix));
	click(*ed, prefix + "-later");
	CHECK(drawn_open(*ed, prefix));
	CHECK(attribute_of(*ed, prefix, "data-section-index") == "1");
}

TEST_CASE("the focus after a move in an empty list is still a button's name", "[accordion]")
{
	using admin::section_move_focus;
	CHECK(section_move_focus("later", 0, 0) == "earlier");
	CHECK(section_move_focus("first", 0, 0) == "later");
	CHECK(section_move_focus("earlier", 0, 1) == "later");
}

// The drop's own re-check, before anything else: without it the move's store
// would find the sign-in ended and the put-back would still be sent.
TEST_CASE("a drop after the sign-in ended is refused at its own re-check, putting nothing back", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Intro");
	add_filled_section(fx, page, 2, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	(void)queued_js(*ed, "section-list-bridge");
	const auto build      = build_of(*ed);
	fx.session.token_hash = "ended-elsewhere";
	bridge_of(*ed).dropped().emit(0, 1, build);
	CHECK(fx.signed_out);
	CHECK(queued_js(*ed, "section-list-bridge").find("is-drag-origin") == std::string::npos);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("a drop whose store fails puts the browser's drag back", "[accordion]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	add_filled_section(fx, page, 1, "Intro");
	add_filled_section(fx, page, 2, "End");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto put_back = [&] {
		const auto js = queued_js(*ed, "section-list-bridge");
		CHECK(js.find("[data-section-list] > .is-drag-origin > details > summary") != std::string::npos);
		CHECK(js.find("classList.remove('is-drag-origin')") != std::string::npos);
	};

	SECTION("the store fails")
	{
		(void)queued_js(*ed, "section-list-bridge");
		{
			refuse_copies refusing{fx.db_path};
			bridge_of(*ed).dropped().emit(0, 1, build_of(*ed));
		}
		put_back();
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	}
	SECTION("another tab holds the copy")
	{
		auto other = admin::make_page_editor("frc", ctx);
		type_into(*other, "page-title", "From the other tab");
		store_typing(*other);
		(void)queued_js(*ed, "section-list-bridge");
		bridge_of(*ed).dropped().emit(0, 1, build_of(*ed));
		put_back();
		CHECK(copy_of(fx, me, page)->page.title == "From the other tab");
	}
}

TEST_CASE("the editor's open address draws that section open, and only that one", "[accordion]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page   = fx.add_page("frc", true);
	const auto first  = add_filled_section(fx, page, 1, "First");
	const auto second = add_filled_section(fx, page, 2, "Second");
	const auto p      = [](long long id) { return "section-" + std::to_string(id); };
	auto       ctx    = fx.context();

	{
		auto ed = admin::make_page_editor("frc", ctx, std::nullopt, std::to_string(second));
		REQUIRE(ed != nullptr);
		CHECK(drawn_open(*ed, p(second)));
		CHECK_FALSE(drawn_open(*ed, p(first)));
		CHECK(attribute_of(*ed, p(second), "data-section-open") == "1");
	}
	// A section the page does not have (or no longer has) opens nothing;
	// the editor is still the editor.
	for(const auto* missing: {"999", "new-1"})
	{
		INFO(missing);
		auto ed = admin::make_page_editor("frc", ctx, std::nullopt, std::string{missing});
		REQUIRE(ed != nullptr);
		CHECK_FALSE(drawn_open(*ed, p(first)));
		CHECK_FALSE(drawn_open(*ed, p(second)));
	}
	CHECK(admin::make_page_editor("no-such-page", ctx, std::nullopt, std::to_string(first)) == nullptr);
}

// ── The Pages list sets the menu order (toasts and drag batch §6) ─────────────

namespace
{
	// The list as drawn: #pages-admin-list's data-pages-build.
	std::string pages_stamp(Wt::WWidget& list)
	{
		return attribute_of(list, "pages-admin-list", "data-pages-build");
	}

	// What pages_drag.js sends for a drop: the page, the place it takes in the
	// list as drawn and that list's stamp.
	void drop_page(Wt::WWidget& list, long long page, int index, const std::string& build)
	{
		auto* const bridge = find_by_id<admin::pages_drop_bridge>(list, "pages-drop-bridge");
		REQUIRE(bridge != nullptr);
		bridge->dropped().emit(std::to_string(page), index, build);
	}

	std::vector<long long> page_order_of(editor_fixture& fx)
	{
		std::vector<long long> ids;
		for(const auto& p: fx.content.load_pages(false))
		{
			ids.push_back(p.id);
		}
		return ids;
	}

	void order_pages(editor_fixture& fx, const std::vector<long long>& ids)
	{
		REQUIRE(fx.content.reorder_pages(ids));
	}
} // namespace

TEST_CASE("place_page puts a page between the pages drawn either side of its place", "[page_order]")
{
	// Drawn 1,2,3,4; page 4 to the front.
	CHECK(admin::place_page({1, 2, 3, 4}, {1, 2, 3, 4}, 4, 0) == std::vector<long long>{4, 1, 2, 3});
	// Page 1 between 3 and 4.
	CHECK(admin::place_page({1, 2, 3, 4}, {1, 2, 3, 4}, 1, 2) == std::vector<long long>{2, 3, 1, 4});
	// Page 1 last.
	CHECK(admin::place_page({1, 2, 3, 4}, {1, 2, 3, 4}, 1, 3) == std::vector<long long>{2, 3, 4, 1});
	// A page added since (5, at the end) and one moved elsewhere (2 after 4)
	// refuse nothing: the place is still after 3.
	CHECK(admin::place_page({1, 3, 4, 2, 5}, {1, 2, 3, 4}, 1, 2) == std::vector<long long>{3, 1, 4, 2, 5});
	// A neighbour gone, the neighbours swapped, the page gone, a place past
	// the end: stale.
	CHECK_FALSE(admin::place_page({1, 2, 4}, {1, 2, 3, 4}, 1, 2).has_value());
	CHECK_FALSE(admin::place_page({1, 2, 4, 3}, {1, 2, 3, 4}, 1, 2).has_value());
	CHECK_FALSE(admin::place_page({2, 3, 4}, {1, 2, 3, 4}, 1, 2).has_value());
	CHECK_FALSE(admin::place_page({1, 2, 3, 4}, {1, 2, 3, 4}, 1, 4).has_value());
	// A page not drawn cannot be moved by a drop on that drawing.
	CHECK_FALSE(admin::place_page({1, 2, 3, 4, 5}, {1, 2, 3, 4}, 5, 0).has_value());

	CHECK(admin::page_list_stamp({5, 6, 9}) == "5,6,9");
	CHECK(admin::parse_page_stamp("5,6,9") == std::vector<long long>{5, 6, 9});
	CHECK(admin::parse_page_stamp("") == std::vector<long long>{});
	CHECK_FALSE(admin::parse_page_stamp("5,,6").has_value());
	CHECK_FALSE(admin::parse_page_stamp("5,-6").has_value());
	CHECK_FALSE(admin::parse_page_stamp("5,5").has_value());
	CHECK_FALSE(admin::parse_page_stamp("5,x").has_value());
}

TEST_CASE(
  "the page list says the menu order, has no Navigation order column, and pills a live page not in the menu",
  "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home    = fx.add_page("home", true);
	const auto hidden  = fx.add_page("hidden", false);
	const auto marked  = fx.add_page("marked", true);
	auto       labeled = *fx.content.find_page_by_id(marked);
	labeled.nav_label  = "NEEDS-INPUT: a label";
	REQUIRE(fx.content.update_page(labeled));
	order_pages(fx, {home, hidden, marked});

	auto       ctx  = fx.context();
	auto       list = admin::make_page_list(ctx);
	const auto html = render(*list);
	CHECK(text_of(*list, "pages-order-note") == "Pages on the site appear in the main navigation in this order.");
	CHECK(html.find("Navigation order") == std::string::npos);
	CHECK(html.find("page-row-order") == std::string::npos);
	CHECK(pages_stamp(*list) == admin::page_list_stamp({home, hidden, marked}));

	const auto state = [&](long long id) { return html_of(*list, "pages-row-" + std::to_string(id)); };
	// "Not in the menu" is a pill, and only for a page on the site: a page
	// Not on site is never in the menu, and its own pill says so.
	CHECK(state(home).find("Not in the menu") == std::string::npos);
	CHECK(state(hidden).find("Not in the menu") == std::string::npos);
	CHECK(state(hidden).find(">Not on site<") != std::string::npos);
	CHECK(state(marked).find("state-pill state-pill-not-in-menu") != std::string::npos);
	CHECK(state(marked).find(">Not in the menu<") != std::string::npos);

	// A coach's every row has a grip and both moves, the ends disabled.
	for(const auto id: {home, hidden, marked})
	{
		const auto key = std::to_string(id);
		CHECK(find_by_id<Wt::WPushButton>(*list, "pages-grip-" + key) != nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "pages-up-" + key) != nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "pages-down-" + key) != nullptr);
	}
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*list, "pages-up-" + std::to_string(home))->isEnabled());
	CHECK(find_by_id<Wt::WPushButton>(*list, "pages-down-" + std::to_string(home))->isEnabled());
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*list, "pages-down-" + std::to_string(marked))->isEnabled());
	CHECK(html.find(">Move Title hidden up</span>") != std::string::npos);
}

TEST_CASE(
  "a coach's drop renumbers every page live, records History and rebuilds the nav, raising no item revision",
  "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home     = fx.add_page("home", true);
	const auto about    = fx.add_page("about", true);
	const auto sponsors = fx.add_page("sponsors", true);
	order_pages(fx, {home, about, sponsors});
	const auto revision_before = fx.drafts.item_revision(admin::entity_kind::page, sponsors);

	int  nav_rebuilds  = 0;
	auto ctx           = fx.context();
	ctx.on_nav_changed = [&] { ++nav_rebuilds; };
	auto list          = admin::make_page_list(ctx);
	drop_page(*list, sponsors, 0, pages_stamp(*list));

	CHECK(page_order_of(fx) == std::vector<long long>{sponsors, home, about});
	CHECK(fx.content.find_page_by_id(sponsors)->nav_order == 1);
	CHECK(fx.content.find_page_by_id(home)->nav_order == 2);
	CHECK(fx.content.find_page_by_id(about)->nav_order == 3);
	CHECK(nav_rebuilds == 1);
	CHECK(test_support::toast_said() == "Moved Title sponsors to position 1 of 3.");
	// Redrawn in the new order.
	CHECK(pages_stamp(*list) == admin::page_list_stamp({sponsors, home, about}));

	const auto history = fx.revisions.history_for(admin::entity_kind::page, sponsors);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Reordered the pages");
	CHECK(history.front().actor_id == fx.session.user_id);
	// No one's draft or working copy is "changed since".
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, sponsors) == revision_before);
	CHECK_FALSE(fx.revisions.latest_revision_id(admin::entity_kind::page, sponsors).has_value());

	// Move down, then up: one step each, in the list as drawn.
	click(*list, "pages-down-" + std::to_string(sponsors));
	CHECK(page_order_of(fx) == std::vector<long long>{home, sponsors, about});
	CHECK(test_support::toast_said() == "Moved Title sponsors down.");
	click(*list, "pages-up-" + std::to_string(sponsors));
	CHECK(page_order_of(fx) == std::vector<long long>{sponsors, home, about});
	CHECK(test_support::toast_said() == "Moved Title sponsors up.");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, sponsors).size() == 3);
}

TEST_CASE("a drop back in its own place says nothing and writes nothing", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home  = fx.add_page("home", true);
	const auto about = fx.add_page("about", true);
	order_pages(fx, {home, about});

	auto ctx  = fx.context();
	auto list = admin::make_page_list(ctx);
	toasts.clear();
	drop_page(*list, about, 1, pages_stamp(*list));
	CHECK(page_order_of(fx) == std::vector<long long>{home, about});
	CHECK(toasts.shown().empty());
	CHECK(toasts.said().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::page, about).empty());
	CHECK(render(*list).find("role=\"alert\"") == std::string::npos);
}

TEST_CASE("a move History cannot record moves nothing", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home  = fx.add_page("home", true);
	const auto about = fx.add_page("about", true);
	order_pages(fx, {home, about});
	{
		Wt::Dbo::Transaction t{fx.content.session_for_test()};
		fx.content.session_for_test().execute(
		  "CREATE TRIGGER no_history BEFORE INSERT ON content_revision BEGIN SELECT RAISE(ABORT, 'no history'); END");
	}

	auto ctx  = fx.context();
	auto list = admin::make_page_list(ctx);
	toasts.clear();
	drop_page(*list, about, 0, pages_stamp(*list));
	CHECK(page_order_of(fx) == std::vector<long long>{home, about});
	CHECK(render(*list).find(std::string{admin::order_not_saved_sentence}) != std::string::npos);
	CHECK(toasts.shown().empty());
}

TEST_CASE("a move whose order cannot be written leaves no History row", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home  = fx.add_page("home", true);
	const auto about = fx.add_page("about", true);
	order_pages(fx, {home, about});
	{
		Wt::Dbo::Transaction t{fx.content.session_for_test()};
		fx.content.session_for_test().execute(
		  "CREATE TRIGGER no_order BEFORE UPDATE OF nav_order ON page BEGIN SELECT RAISE(ABORT, 'no order'); END");
	}

	auto ctx  = fx.context();
	auto list = admin::make_page_list(ctx);
	toasts.clear();
	drop_page(*list, about, 0, pages_stamp(*list));
	CHECK(page_order_of(fx) == std::vector<long long>{home, about});
	CHECK(render(*list).find(std::string{admin::order_not_saved_sentence}) != std::string::npos);
	CHECK(toasts.shown().empty());
	// Recorded first, as a revert is, then withdrawn: nothing was reordered.
	CHECK(fx.revisions.history_for(admin::entity_kind::page, about).empty());
}

TEST_CASE("a move found stale after History was recorded leaves no History row", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home     = fx.add_page("home", true);
	const auto about    = fx.add_page("about", true);
	const auto sponsors = fx.add_page("sponsors", true);
	order_pages(fx, {home, about, sponsors});
	{
		// Someone else swaps home and about between History and the write,
		// so the place the drop names (between them) is gone.
		Wt::Dbo::Transaction t{fx.content.session_for_test()};
		fx.content.session_for_test().execute(
		  "CREATE TRIGGER swap_after_history AFTER INSERT ON content_revision BEGIN "
		  "UPDATE page SET nav_order = 9 WHERE id = " +
		  std::to_string(home) + "; END");
	}

	auto ctx  = fx.context();
	auto list = admin::make_page_list(ctx);
	toasts.clear();
	drop_page(*list, sponsors, 1, pages_stamp(*list));
	CHECK(render(*list).find(std::string{admin::stale_list_sentence}) != std::string::npos);
	CHECK(toasts.shown().empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::page, sponsors).empty());
}

TEST_CASE("a drop on a list changed since is refused, and a page added since refuses nothing", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home     = fx.add_page("home", true);
	const auto about    = fx.add_page("about", true);
	const auto sponsors = fx.add_page("sponsors", true);
	order_pages(fx, {home, about, sponsors});

	auto ctx   = fx.context();
	auto list  = admin::make_page_list(ctx);
	auto build = pages_stamp(*list);

	// Another tab swapped the pages either side of the place.
	order_pages(fx, {about, home, sponsors});
	drop_page(*list, sponsors, 1, build);
	CHECK(page_order_of(fx) == std::vector<long long>{about, home, sponsors});
	CHECK(render(*list).find(std::string{admin::stale_list_sentence}) != std::string::npos);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, sponsors).empty());

	// Drawn again; then someone adds a page at the end.
	build              = pages_stamp(*list);
	const auto contact = fx.add_page("contact", false);
	order_pages(fx, {about, home, sponsors, contact});
	drop_page(*list, sponsors, 0, build);
	CHECK(page_order_of(fx) == std::vector<long long>{sponsors, about, home, contact});

	// Ids that do not read: redrawn, nothing moved.
	drop_page(*list, sponsors, 1, "garbage");
	CHECK(page_order_of(fx) == std::vector<long long>{sponsors, about, home, contact});
}

TEST_CASE("a drafter moves only pages not on the site, and the others keep their order", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     home    = fx.add_page("home", true);
	const auto     about   = fx.add_page("about", true);
	const auto     draft   = fx.add_page("outreach", false);
	const auto     contact = fx.add_page("contact", true);
	order_pages(fx, {home, about, draft, contact});
	sign_in_drafter(fx);

	auto ctx  = fx.context();
	auto list = admin::make_page_list(ctx);
	for(const auto id: {home, about, contact})
	{
		const auto key = std::to_string(id);
		CHECK(find_by_id<Wt::WPushButton>(*list, "pages-grip-" + key) == nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "pages-up-" + key) == nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*list, "pages-down-" + key) == nullptr);
	}
	const auto key = std::to_string(draft);
	CHECK(find_by_id<Wt::WPushButton>(*list, "pages-grip-" + key) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*list, "pages-up-" + key) != nullptr);

	// Their page to the front: the live pages' own order is unchanged.
	drop_page(*list, draft, 0, pages_stamp(*list));
	CHECK(page_order_of(fx) == std::vector<long long>{draft, home, about, contact});
	CHECK(fx.revisions.history_for(admin::entity_kind::page, draft).front().summary == "Reordered the pages");

	// A forged move of a live page: refused, nothing moved.
	drop_page(*list, about, 0, pages_stamp(*list));
	CHECK(page_order_of(fx) == std::vector<long long>{draft, home, about, contact});
	CHECK(render(*list).find(std::string{admin::live_page_move_sentence}) != std::string::npos);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, about).empty());
}

TEST_CASE("a page published between a drafter's drawing and their drop is refused", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     home  = fx.add_page("home", true);
	const auto     draft = fx.add_page("outreach", false);
	order_pages(fx, {home, draft});
	sign_in_drafter(fx);

	auto       ctx   = fx.context();
	auto       list  = admin::make_page_list(ctx);
	const auto build = pages_stamp(*list);
	auto       live  = *fx.content.find_page_by_id(draft);
	live.published   = true;
	REQUIRE(fx.content.update_page(live));

	drop_page(*list, draft, 0, build);
	CHECK(page_order_of(fx) == std::vector<long long>{home, draft});
	CHECK(render(*list).find(std::string{admin::live_page_move_sentence}) != std::string::npos);
	// Redrawn: the page has no grip now.
	CHECK(find_by_id<Wt::WPushButton>(*list, "pages-grip-" + std::to_string(draft)) == nullptr);
}

TEST_CASE("a drafter's new page moved, then published, is still the new page in History", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     home = fx.add_page("home", true);
	sign_in_drafter(fx);
	auto ctx = fx.context();
	{
		auto list = admin::make_page_list(ctx);
		click(*list, "new-page");
	}
	const auto created = fx.content.find_page("new-page");
	REQUIRE(created.has_value());
	{
		auto list = admin::make_page_list(ctx);
		drop_page(*list, created->id, 0, pages_stamp(*list));
	}
	CHECK(page_order_of(fx) == std::vector<long long>{created->id, home});
	// The draft holds no order, so the page's draft is not "changed since".
	CHECK(fx.drafts.find(admin::entity_kind::page, created->id)->payload.snapshot_json.find("nav_order") ==
	      std::string::npos);

	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	auto       coach_ctx = fx.context();
	const auto result    = admin::publish_page_draft(coach_ctx, created->id);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary == "Published the new page 'new-page'");
	CHECK(page_order_of(fx) == std::vector<long long>{created->id, home});
}

TEST_CASE("a working copy is no change across a reorder, and holds no order", "[page_order][working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     home = fx.add_page("home", true);
	const auto     frc  = fx.add_page("frc", true);
	order_pages(fx, {home, frc});
	auto ctx = fx.context();

	// Opened, untouched, before a reorder and after: nothing stored.
	{
		auto ed = admin::make_page_editor("frc", ctx);
		store_typing(*ed);
		order_pages(fx, {frc, home});
		store_typing(*ed);
		CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, frc).has_value());
	}

	// A copy stored before a coach's reorder still submits after it.
	auto ed = admin::make_page_editor("frc", ctx);
	type_into(*ed, "page-title", "Typed");
	store_typing(*ed);
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::page, frc);
	REQUIRE(copy.has_value());
	CHECK(copy->payload.snapshot_json.find("nav_order") == std::string::npos);
	{
		auto list = admin::make_page_list(ctx);
		drop_page(*list, home, 0, pages_stamp(*list));
	}
	REQUIRE(page_order_of(fx) == std::vector<long long>{home, frc});
	click(*ed, "save-draft");
	CHECK(draft_of(fx, frc).page.title == "Typed");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, frc).has_value());
}

TEST_CASE("an old draft holding nav_order is read with the order ignored", "[page_order][working]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     home = fx.add_page("home", true);
	const auto     frc  = fx.add_page("frc", true);
	order_pages(fx, {home, frc});
	// Written as drafts were before: the whole snapshot, an order in it.
	save_page_draft(fx, frc, [](admin::page_snapshot& s) {
		s.page.title     = "Drafted";
		s.page.nav_order = 9;
	});
	REQUIRE(
	  admin::page_from_json(fx.drafts.find(admin::entity_kind::page, frc)->payload.snapshot_json)->page.nav_order ==
	  9);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	CHECK(value_of(*ed, "page-title") == "Drafted");
	// Untouched: no change.
	store_typing(*ed);
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, frc).has_value());

	const auto preview = admin::describe_publish(ctx, frc);
	CHECK(preview.summary.find("nav order") == std::string::npos);
	const auto result = admin::publish_page_draft(ctx, frc);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(fx.content.find_page_by_id(frc)->nav_order == 2);
	CHECK(fx.content.find_page_by_id(frc)->title == "Drafted");
}

TEST_CASE("the publish question says where a page not on the site will appear in the menu", "[page_order]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto home    = fx.add_page("home", true);
	const auto hidden  = fx.add_page("hidden", false);
	const auto first   = fx.add_page("first", false);
	const auto about   = fx.add_page("about", true);
	const auto outside = fx.add_page("outside", false);
	order_pages(fx, {first, home, hidden, outside, about});
	auto unlabeled      = *fx.content.find_page_by_id(outside);
	unlabeled.nav_label = "";
	REQUIRE(fx.content.update_page(unlabeled));
	auto ctx = fx.context();

	// After the menu's page before it, past a page that is not in the menu.
	CHECK(admin::describe_publish(ctx, hidden).menu_position == "It will appear in the menu after Nav home.");
	CHECK(admin::describe_publish(ctx, first).menu_position == "It will appear first in the menu.");
	// Live already, or not going in the menu: nothing said.
	CHECK(admin::describe_publish(ctx, about).menu_position.empty());
	CHECK(admin::describe_publish(ctx, outside).menu_position.empty());

	// Said in the confirmation, after its summary.
	auto ed = admin::make_page_editor("hidden", ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "publish-page");
	CHECK(text_of(*ed, "publish-menu-position") == "It will appear in the menu after Nav home.");
}
