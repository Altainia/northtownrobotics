#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <Wt/WCheckBox.h>
#include <string>

#include "admin_test_fixture.hpp"
#include "md_toolbar_check.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "attendance/team_clock.hpp"
#include "widgets/date_text.hpp"
#include "admin/history_view.hpp"
#include "auth/capability.hpp"
#include "widgets/modal_dialog.hpp"
#include "content/section_types.hpp"

TEST_CASE("the page list shows Live, Not on site and Draft as text, not colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	REQUIRE(fx.drafts.save(admin::entity_kind::page, alumni, payload, std::nullopt, 1, 0) == admin::draft_save::saved);
	auto       list = admin::make_page_list(ctx);
	const auto html = render(*list);
	CHECK(html.find(">Draft<") != std::string::npos);
}

TEST_CASE("the editor shows a body field for authored types only")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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

TEST_CASE("an unknown slug yields no editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx = fx.context();

	// Routing turns null into the site's 404 rather than an empty frame.
	CHECK(admin::make_page_editor("no-such-page", ctx) == nullptr);
}

TEST_CASE("a page title containing markup is stored and rendered as text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
		const auto granter =
		  fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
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
		auto snap       = admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)};
		snap.page.title = title;
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		const auto existing   = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page_id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by, 0) ==
		        admin::draft_save::saved);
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

TEST_CASE("opening a page with a draft shows the draft's values and the banner naming who saved it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	CHECK(link.find("admin/pages/frc/preview\"") != std::string::npos);
	CHECK(link.find("Preview the draft") != std::string::npos);

	// No draft, no banner.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	auto ed2 = admin::make_page_editor("frc", ctx);
	CHECK(find_by_id<Wt::WWidget>(*ed2, "draft-banner") == nullptr);
	CHECK(value_of(*ed2, "page-title") == "Title frc");
}

TEST_CASE("Unpublish saves what is typed into the page's draft first, and refuses typing Save draft would")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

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
	CHECK(attribute_of(*ed, "save-draft", "data-clean-label") == "Saved ✓");
	CHECK(text_of(*ed, "page-editor-live").starts_with("Saved your changes to the draft. Unpublished."));
}

TEST_CASE("Save draft writes the draft, not the page")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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

	CHECK(text_of(*ed, "page-editor-live") == "Saved.");
	// "Saved ✓" until the next change: the browser shows it (form_dirty.js)
	// from the label the server sets.
	CHECK(attribute_of(*ed, "save-draft", "data-clean-label") == "Saved ✓");
	CHECK(attribute_of(*ed, "save-draft", "data-clean-disabled") == "1");
	// And the banner, now that there is a draft.
	CHECK(text_of(*ed, "draft-banner-text").starts_with("Draft — you saved this "));

	// A second save updates the same row.
	type_into(*ed, "page-title", "FRC Team 5098, again");
	click(*ed, "save-draft");
	CHECK(draft_of(fx, page).page.title == "FRC Team 5098, again");
	CHECK(fx.drafts.find(admin::entity_kind::page, page)->version == 2);
}

TEST_CASE("Save draft with a stale version reports 'Someone else saved this draft' and keeps the typed values")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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

	CHECK(text_of(*ed, "page-editor-summary") ==
	      "Someone else saved this draft since you opened it. Your changes are still here; copy anything you need, "
	      "then reload.");
	CHECK(value_of(*ed, "page-title") == "My title");
	CHECK(draft_of(fx, page).page.title == "Their title");
}

TEST_CASE("Add section keeps typed text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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

	const auto draft = draft_of(fx, page);
	REQUIRE(draft.sections.size() == 2);
	CHECK(draft.sections.front().body == "Typed and not yet saved");
	CHECK(draft.sections.back().id < 0);
	CHECK(fx.content.load_sections(page).size() == 1);
	CHECK(fx.content.load_sections(page).front().body == "Body of First");
}

TEST_CASE("Delete section removes it from the draft only")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	click(*ed, prefix + "-delete-confirm");

	const auto draft = draft_of(fx, page);
	REQUIRE(draft.sections.size() == 1);
	CHECK(draft.sections.front().id == kept);
	CHECK(find_by_id<Wt::WWidget>(*ed, prefix + "-body") == nullptr);
	// The live page keeps both until a Publish.
	CHECK(fx.content.load_sections(page).size() == 2);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
}

TEST_CASE("the Published checkbox is gone")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	fx.add_page("frc", true);
	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "page-published") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "save-page") == nullptr);
}

TEST_CASE("the bar holds Discard draft…, Preview, Save draft, Publish… in that order")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	CHECK(bar.find("Discard draft…") != std::string::npos);
	CHECK(bar.find(">Save draft<") != std::string::npos);
	// Without JavaScript Publish reads "Publish…"; the browser relabels it
	// from these.
	CHECK(bar.find(">Publish…<") != std::string::npos);
	CHECK(attribute_of(*ed, "publish-page", "data-dirty-label") == "Save & publish…");
	CHECK(attribute_of(*ed, "publish-page", "data-clean-label") == "Publish draft…");
	CHECK(attribute_of(*ed, "save-draft", "data-clean-label") == "Save draft");
	// Every control the browser relabels names the form it follows.
	CHECK(attribute_of(*ed, "save-draft", "data-dirty-for") == "page-editor-form");
	CHECK(attribute_of(*ed, "page-editor-form", "data-dirty-form") == "1");

	// No draft: no Discard, and Publish has nothing to publish until a change.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	auto ed2 = admin::make_page_editor("frc", ctx);
	CHECK(find_by_id<Wt::WWidget>(*ed2, "discard-draft") == nullptr);
	CHECK(attribute_of(*ed2, "publish-page", "data-clean-label") == "Publish…");
	CHECK(attribute_of(*ed2, "publish-page", "data-clean-disabled") == "1");
}

TEST_CASE("a drafter's bar has no Publish…")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
		CHECK(text_of(*ed, "page-state-text") == "This page is live on the site.");
	}
	{
		// Nothing to take off the site.
		auto ed = admin::make_page_editor("draft-only", ctx);
		CHECK(find_by_id<Wt::WWidget>(*ed, "unpublish-page") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*ed, "delete-page") != nullptr);
		CHECK(text_of(*ed, "page-state-text") == "This page is not on the site.");
	}

	editor_fixture other;
	sign_in_drafter(other);
	other.add_page("frc", true);
	auto ctx2 = other.context();
	auto ed   = admin::make_page_editor("frc", ctx2);
	REQUIRE(ed != nullptr);
	CHECK(render(*ed).find(">This page<") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*ed, "unpublish-page") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*ed, "delete-page") == nullptr);
}

TEST_CASE("Preview with nothing typed opens /admin/pages/<slug>/preview and keeps no copy")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	CHECK(admin::unsaved_preview_path(std::string{"frc"}) == "/admin/pages/frc/preview/unsaved");
}

TEST_CASE("Discard draft… removes the draft after its confirmation")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::WApplication app{env};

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

TEST_CASE("Discard draft… keeps a draft saved again while the question was open")
{
	const bool ajax = GENERATE(true, false);
	Wt::Test::WTestEnvironment env;
	env.setAjax(ajax);
	Wt::WApplication app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me     = fx.sign_in_as(auth::role::admin);
	const auto     frc    = fx.add_page("frc", true);
	const auto     alumni = fx.add_page("alumni", true);
	add_filled_section(fx, frc, 1, "First heading");
	add_filled_section(fx, frc, 2, "Second heading");
	const auto untouched = add_filled_section(fx, alumni, 1, "Another page's heading");
	save_draft_as(fx, frc, "Drafted", me);
	save_draft_as(fx, alumni, "Alumni draft", me);
	// Two people's unsaved copies of the page, and one of the other page.
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, frc, admin::draft_payload{}, std::nullopt));
	REQUIRE(fx.drafts.put_unsaved(me + 100, admin::entity_kind::page, frc, admin::draft_payload{}, 1));
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, alumni, admin::draft_payload{}, 1));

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
	// Everyone's unsaved copy of it goes too.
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	auto ctx2 = fx.context();
	auto ed2  = admin::make_page_editor("frc", ctx2);
	REQUIRE(ed2 != nullptr);
	click(*ed2, "delete-page");
	click(*ed2, "delete-page-confirm");
	CHECK(fx.content.find_page_by_id(page).has_value());
	CHECK(text_of(*ed2, "page-editor-summary").find("access changed") != std::string::npos);

	CHECK_FALSE(fx.signed_out);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
}

// ── Publish and Unpublish (drafts spec §3, §2, §8) ───────────────────────────

TEST_CASE("Publish… asks first, naming what changes and every NEEDS-INPUT field, then publishes and rebuilds the nav")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page    = fx.add_page("frc", true);
	const auto     section = add_filled_section(fx, page, 1, "Our robot");
	const auto     drafter = sign_in_drafter(fx);
	{
		auto snap                  = admin::page_snapshot{*fx.content.find_page_by_id(page), fx.content.load_sections(page)};
		snap.page.title            = "FRC, drafted";
		snap.sections.front().body = "NEEDS-INPUT: this year's robot";
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page, payload, std::nullopt, drafter, 0) ==
		        admin::draft_save::saved);
	}
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");

	int  nav_rebuilds = 0;
	auto ctx          = fx.context();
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
	CHECK(text_of(*ed, "page-editor-live").starts_with("Published."));
	// "Published ✓", disabled, until the next change.
	CHECK(attribute_of(*ed, "publish-page", "data-clean-label") == "Published ✓");
	CHECK(attribute_of(*ed, "publish-page", "data-clean-disabled") == "1");
	CHECK(find_by_id<Wt::WWidget>(*ed, "draft-banner") == nullptr);
	CHECK(value_of(*ed, "page-title") == "FRC, drafted");
}

TEST_CASE("Save & publish saves what is typed first, then asks")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	auto       ctx  = fx.context();
	auto       ed   = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Nothing new: nothing to publish, and nothing asked.
	click(*ed, "publish-page");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());
	CHECK(text_of(*ed, "page-editor-summary") == "There is nothing new to publish.");

	type_into(*ed, "page-title", "Typed, then published");
	click(*ed, "publish-page");
	CHECK(draft_of(fx, page).page.title == "Typed, then published");
	CHECK(find_by_id<ui::modal_dialog>(*ed, "editor-dialog")->is_open());
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");

	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->title == "Typed, then published");
	const auto history = fx.revisions.history_for(admin::entity_kind::page, page);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Changed title");
}

TEST_CASE("without JavaScript the publish confirmation is part of the page, with its summary")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	CHECK(text_of(*ed, "page-state-text") == "This page is not on the site.");
	CHECK(find_by_id<Wt::WWidget>(*ed, "unpublish-page") == nullptr);
	CHECK(text_of(*ed, "page-editor-live").find("off the site") != std::string::npos);
}

TEST_CASE("deleting a page rebuilds the nav")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	int  nav_rebuilds  = 0;
	auto ctx           = fx.context();
	ctx.on_nav_changed = [&] { ++nav_rebuilds; };
	auto ed            = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	// Live with nothing drafted: nothing to publish.
	CHECK(attribute_of(*ed, "publish-page", "data-clean-disabled") == "1");

	click(*ed, "unpublish-page");
	click(*ed, "unpublish-confirm");
	REQUIRE_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(attribute_of(*ed, "publish-page", "data-clean-disabled") == "0");
	CHECK(attribute_of(*ed, "publish-page", "data-clean-label") == "Publish…");

	click(*ed, "publish-page");
	CHECK(text_of(*ed, "publish-summary") == "Published the page 'frc'");
	click(*ed, "publish-confirm");
	CHECK(fx.content.find_page_by_id(page)->published);
	CHECK(nav_rebuilds == 2);
}

TEST_CASE("Publish… for a page with no draft refuses a draft saved before the press")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	CHECK(text_of(*ed, "page-editor-summary").starts_with("Someone saved a draft of this page since you opened Publish"));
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

	// A draft of the page as it stands, holding `placements` and `changes`.
	void seed_draft(editor_fixture& fx, long long page_id, std::vector<admin::placement> placements,
	                std::vector<admin::album_change> changes = {})
	{
		admin::draft_payload payload;
		payload.snapshot_json =
		  admin::to_json(admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)});
		payload.placements    = std::move(placements);
		payload.album_changes = std::move(changes);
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	const auto hero = add_image_section(fx, page, 1, "frc.hero");
	const admin::placement section_placement{.where = where_of(hero), .key = "frc.hero", .alt_text = "Placed alt"};
	const admin::placement album_placement{.where = "album:2024", .key = "kickoff", .caption = "Kickoff"};
	const admin::album_change change{.album = "2024", .key = "kickoff", .add = true, .caption = "Kickoff"};
	seed_draft(fx, page, {section_placement, album_placement}, {change});

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	type_into(*ed, "page-title", "A new title");
	click(*ed, "save-draft");

	const auto draft = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(draft.has_value());
	CHECK(draft_of(fx, page).page.title == "A new title");
	CHECK(draft->payload.placements == std::vector<admin::placement>{section_placement, album_placement});
	CHECK(draft->payload.album_changes == std::vector<admin::album_change>{change});

	// And again, from the rebuilt form.
	type_into(*ed, "page-title", "Another title");
	click(*ed, "save-draft");
	CHECK(placements_of(fx, page) == std::vector<admin::placement>{section_placement, album_placement});
}

TEST_CASE("a section's placement goes when its key is typed over, and stays while the key does")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	      std::vector<admin::placement>{kept, {.where = where_of(first), .key = "replaced.key", .alt_text = "Replaced alt"}});
}

TEST_CASE("Delete section erases that section's placements and keeps the others")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto page   = fx.add_page("frc", true);
	const auto doomed = add_image_section(fx, page, 1, "doomed.key");
	const auto kept   = add_image_section(fx, page, 2, "kept.key");
	const admin::placement keep{.where = where_of(kept), .key = "kept.key", .alt_text = "Kept alt"};
	const admin::placement album{.where = "album:2024", .key = "kickoff", .caption = "Kickoff"};
	seed_draft(fx, page, {{.where = where_of(doomed), .key = "doomed.key", .alt_text = "Doomed alt"}, keep, album},
	           {{.album = "2024", .key = "kickoff"}});

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto prefix = "section-" + std::to_string(doomed);
	click(*ed, prefix + "-delete");
	click(*ed, prefix + "-delete-confirm");

	CHECK(draft_of(fx, page).sections.size() == 1);
	CHECK(placements_of(fx, page) == std::vector<admin::placement>{keep, album});
	CHECK(fx.drafts.find(admin::entity_kind::page, page)->payload.album_changes.size() == 1);
}

TEST_CASE("without JavaScript a tray photo's key, then its alt text, saves a placement")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto page = fx.add_page("frc", true);
	const auto hero = add_image_section(fx, page, 1, "");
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	save_page_draft(fx, page, [](admin::page_snapshot& snap) { snap.page.title = "Drafted title"; }, {}, {}, coach,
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
	const bool ajax = GENERATE(true, false);
	Wt::Test::WTestEnvironment env;
	env.setAjax(ajax);
	Wt::WApplication app{env};

	editor_fixture fx;
	fx.write_media_file("img/frc-hero.png");
	{
		media::manifest_document doc;
		doc.assets.push_back(asset_entry{.id = 0, .key = "frc.hero", .path = "img/frc-hero.png",
		                                 .alt_text = "The old hero", .credit = {}, .width = 0, .height = 0});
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

	save_page_draft(
	  fx, page, [&](admin::page_snapshot& snap) { snap.sections.at(1).asset_key = photo.key; },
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	const auto [slug, title, sentence] =
	  GENERATE(typed{"", "Title", "the page needs a slug."}, typed{"admin", "Title", "'admin' is a reserved path prefix."},
	           typed{"Frc Page", "Title", "a slug may contain lowercase letters, digits and hyphens only."},
	           typed{"frc", "", "the page needs a title."},
	           typed{"home", "Title", "another page already uses the slug 'home'."});

	auto state       = live_snapshot(fx, page);
	state.page.slug  = slug;
	state.page.title = title;
	auto       ctx     = fx.context();
	const auto refusal = admin::page_draft_refusal(ctx, state, {}, admin::page_draft_base_of(ctx, page, std::nullopt));
	CHECK(refusal.sentence == sentence);
	REQUIRE_FALSE(refusal.marks.empty());
	CHECK(refusal.marks.front().field ==
	      (sentence == "the page needs a title." ? admin::draft_field::title : admin::draft_field::slug));
	CHECK(refusal.led("The draft was not saved") == "The draft was not saved: " + sentence);
	CHECK(editor_refusal(fx, state) == refusal.led("The draft was not saved"));

	// The page's own slug and title, unchanged, are nothing to refuse.
	CHECK_FALSE(admin::page_draft_refusal(ctx, live_snapshot(fx, page), {},
	                                      admin::page_draft_base_of(ctx, page, std::nullopt)));
}

TEST_CASE("page_draft_refusal refuses a drafter's key and a tray photo without alt text as Save draft does")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	sign_in_drafter(fx);
	const auto page    = fx.add_page("frc", true);
	const auto section = add_image_section(fx, page, 1, "frc.hero");
	const auto photo   = tray_photo_for_check();
	REQUIRE(fx.tray.add(photo) != 0);
	auto       ctx  = fx.context();
	const auto base = admin::page_draft_base_of(ctx, page, std::nullopt);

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
		// Add and Delete section ask the same key question.
		CHECK(admin::page_section_keys_refusal(ctx, state, base).sentence == refusal.sentence);

		// A key the readable saved draft already holds there is kept too.
		auto with_draft = base;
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
		// Not Add or Delete section's question.
		CHECK_FALSE(admin::page_section_keys_refusal(ctx, state, base));

		// With its alt text written where it is used, it may be saved.
		const std::vector<admin::placement> placed{
		  {.where = where_of(section), .key = photo.key, .alt_text = "Students at the library", .from_tray = true}};
		CHECK_FALSE(admin::page_draft_refusal(ctx, state, placed, base));
	}
}

// ── Unsaved copies (preview-unsaved spec): Preview keeps the typing ──────────

namespace
{
	admin::draft_payload page_titled(editor_fixture& fx, long long page_id, const std::string& title)
	{
		auto snap       = admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)};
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
	Wt::WApplication app{env};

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
	CHECK_FALSE(fx.drafts.find_unsaved(drafter, admin::entity_kind::page, page)->base_version.has_value());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	if(scripted)
	{
		CHECK(app.internalPath() == "/admin/pages/frc/preview/unsaved");
	}
}

TEST_CASE("opening the page editor with a copy loads it and shows the note")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, page, page_titled(fx, page, "Kept"), version));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(value_of(*ed, "page-title") == "Kept");
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::page, page);
	CHECK(text_of(*ed, "unsaved-note-text") ==
	      "You have unsaved changes from " +
	        ui::short_when(copy->saved_at, ctx.formats, attendance::team_zone().value_or(nullptr)) +
	        ". They're not in the draft yet.");
	// Under the banner, above the form's own fields.
	const auto html = render(*ed);
	CHECK(html.find("id=\"draft-banner\"") < html.find("id=\"unsaved-note\""));
	CHECK(html.find("id=\"unsaved-note\"") < html.find("id=\"page-title\""));
	CHECK(draft_of(fx, page).page.title == "Drafted");

	// Discard them: the copy goes, the draft stays.
	click(*ed, "discard-unsaved");
	click(*ed, "discard-unsaved-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(draft_of(fx, page).page.title == "Drafted");
	CHECK(value_of(*ed, "page-title") == "Drafted");
}

TEST_CASE("Save draft of a page from a stale copy is refused and keeps the copy; a fresh one saves and discards it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, page, page_titled(fx, page, "Kept"), version));
	save_draft_as(fx, page, "Newer", me);

	auto ctx = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		click(*ed, "save-draft");
		CHECK(text_of(*ed, "page-editor-summary") == admin::stale_draft_sentence(true, true));
		CHECK(value_of(*ed, "page-title") == "Kept");
		CHECK(title_of_copy(fx, page) == "Kept");
		CHECK(draft_of(fx, page).page.title == "Newer");

		// Add section writes the draft too, and is refused the same way.
		click(*ed, "add-section");
		CHECK(text_of(*ed, "page-editor-summary") == admin::stale_draft_sentence(true, true));
		CHECK(title_of_copy(fx, page) == "Kept");
	}

	// A copy on the current draft saves, and goes.
	const auto current = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, page, page_titled(fx, page, "Kept again"), current));
	auto ed = admin::make_page_editor("frc", ctx);
	click(*ed, "save-draft");
	CHECK(draft_of(fx, page).page.title == "Kept again");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
	CHECK(find_by_id<Wt::WWidget>(*ed, "unsaved-note") == nullptr);
}

TEST_CASE("a loaded page copy typed back to the draft goes when Preview finds nothing unsaved")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	save_draft_as(fx, page, "Drafted", me);
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, page, page_titled(fx, page, "Kept"), version));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	type_into(*ed, "page-title", "Drafted");
	click(*ed, "preview-draft");
	CHECK(app.internalPath() == "/admin/pages/frc/preview");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("a page copy that cannot be read is said so, and Discard them removes it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	admin::draft_payload broken;
	broken.snapshot_json = "{not json";
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, page, broken, std::nullopt));

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	CHECK(text_of(*ed, "unsaved-note-text").ends_with(", but they could not be read."));
	CHECK(value_of(*ed, "page-title") == "Title frc");
	click(*ed, "discard-unsaved");
	click(*ed, "discard-unsaved-confirm");
	CHECK_FALSE(fx.drafts.find_unsaved(me, admin::entity_kind::page, page).has_value());
}

TEST_CASE("a page copy made with no draft is stale once the page was published since; Discard them then says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     me   = fx.sign_in_as(auth::role::coach);
	const auto     page = fx.add_page("frc", true);
	auto           ctx  = fx.context();
	{
		auto ed = admin::make_page_editor("frc", ctx);
		type_into(*ed, "page-title", "Typed title");
		click(*ed, "preview-draft");
	}
	const auto copy = fx.drafts.find_unsaved(me, admin::entity_kind::page, page);
	REQUIRE(copy.has_value());
	CHECK_FALSE(copy->base_version.has_value());
	// No revision yet: the page's newest is "none".
	CHECK(copy->base_revision == std::optional<long long>{0});

	// Someone publishes a change since (their draft, now gone).
	fx.revisions.record(admin::entity_kind::page, page, "{}", me, "Published");

	auto ed = admin::make_page_editor("frc", ctx);
	CHECK(value_of(*ed, "page-title") == "Typed title");
	click(*ed, "save-draft");
	CHECK(text_of(*ed, "page-editor-summary") == admin::stale_draft_sentence(false, true, false));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(title_of_copy(fx, page) == "Typed title");
	CHECK(value_of(*ed, "page-title") == "Typed title");

	// Another tab of this person previews newer typing; this tab's Discard
	// them keeps it, and says so.
	const auto before = fx.drafts.find_unsaved(me, admin::entity_kind::page, page)->saved_at;
	while(Wt::WDateTime::currentDateTime() == before)
	{
	}
	REQUIRE(fx.drafts.put_unsaved(me, admin::entity_kind::page, page, page_titled(fx, page, "Newer title"),
	                              std::nullopt, 0));
	click(*ed, "discard-unsaved");
	click(*ed, "discard-unsaved-confirm");
	CHECK(title_of_copy(fx, page) == "Newer title");
	CHECK(value_of(*ed, "page-title") == "Newer title");
	CHECK(text_of(*ed, "page-editor-live") == "Your newer unsaved changes from another tab are shown.");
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
		CHECK(refusal.led("Nothing was published") == "Nothing was published. Describe this image, or tick Decorative.");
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

		const std::vector<admin::placement> blank{
		  {.where = "section:4", .key = "frc.hero", .alt_text = "   "},
		  {.where = "robot-hero", .key = "robot.hero", .decorative = true}};
		CHECK(admin::places_refusal(blank, places));
	}
}

TEST_CASE("Save draft refuses a section image with no description on its Alt text, and Decorative passes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.sign_in_as(auth::role::coach);
	const auto page  = fx.add_page("frc", true);
	const auto first = add_image_section(fx, page, 1, "frc.hero");
	const auto again = add_image_section(fx, page, 2, "frc.hero");
	const auto moved = add_image_section(fx, page, 3, "other.key");
	REQUIRE(fx.seed_described({"frc.hero", "other.key"},
	                          {section_words(first, "frc.hero", "Our team at the regional"),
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
	// Preview keeps no unsaved copy.
	click(*ed, "preview-draft");
	CHECK_FALSE(fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page).has_value());
}

TEST_CASE("Save draft accepts a section image whose key the image list lacks, with no words")
{
	// Nothing to describe: the image is missing. The Missing-descriptions
	// worklist names the place once the image arrives.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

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
	REQUIRE(fx.drafts.save(admin::entity_kind::page, page, payload, std::nullopt, me, 0) == admin::draft_save::saved);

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
