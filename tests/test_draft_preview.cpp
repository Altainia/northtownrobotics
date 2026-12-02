#include "admin/admin_shell.hpp"
#include "admin/draft_preview.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin_test_fixture.hpp"
#include "auth/capability.hpp"
#include "pages/content_page.hpp"

namespace
{
	// A published page with one live text section, and the tray photo a draft
	// of it places.
	struct preview_fixture: editor_fixture
	{
		long long page_id{0};
		long long live_section_id{0};

		preview_fixture(): editor_fixture{"draft-preview"}
		{
			page_entry p;
			p.slug      = "frc";
			p.title     = "Live title";
			p.nav_label = "FRC";
			p.nav_order = 1;
			p.published = true;
			page_id     = content.add_page(p);

			section_entry s;
			s.page_id       = page_id;
			s.ordinal       = 0;
			s.type          = "text";
			s.heading       = "Live heading";
			s.body          = "Live body words.";
			live_section_id = content.add_section(s);

			media::tray_photo photo;
			photo.key           = "photo.2026-12-01-1";
			photo.file          = "2026-12-01-1.jpg";
			photo.original_name = "IMG_0001.jpg";
			photo.uploaded_by   = 1;
			photo.width         = 800;
			photo.height        = 600;
			REQUIRE(tray.add(photo) > 0);
		}

		void save_draft()
		{
			admin::page_snapshot snap;
			snap.page       = *content.find_page("frc");
			snap.page.title = "Drafted title";

			// Out of ordinal order on purpose: the preview sorts.
			section_entry added;
			added.id        = -1;
			added.page_id   = page_id;
			added.ordinal   = 1;
			added.type      = "text";
			added.heading   = "A new section";
			added.body      = "Words with a photo beside them.";
			added.asset_key = "photo.2026-12-01-1";
			snap.sections.push_back(added);

			section_entry kept;
			kept.id      = live_section_id;
			kept.page_id = page_id;
			kept.ordinal = 0;
			kept.type    = "text";
			kept.heading = "Drafted heading";
			kept.body    = "Drafted body words.";
			snap.sections.push_back(kept);

			admin::draft_payload payload;
			payload.snapshot_json = admin::to_json(snap);
			admin::placement place;
			place.where     = "section:new-1";
			place.key       = "photo.2026-12-01-1";
			place.alt_text  = "Two students at the lathe";
			place.from_tray = true;
			payload.placements.push_back(place);
			REQUIRE(drafts.save(admin::entity_kind::page, page_id, payload, std::nullopt, 1, 0) == admin::draft_save::saved);
		}
	};

	std::size_t count(const std::string& haystack, const std::string& needle)
	{
		std::size_t found = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
		{
			++found;
		}
		return found;
	}
} // namespace

TEST_CASE("renders the draft's title, sections and a tray photo inside the 'Preview of a draft — not on the site' frame",
          "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	fixture.save_draft();

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// The frame: a note with its own heading, before the page.
	CHECK(html.find("role=\"note\"") != std::string::npos);
	const auto note = html.find("Preview of a draft — not on the site");
	REQUIRE(note != std::string::npos);
	CHECK(html.rfind("<h2", note) != std::string::npos);
	CHECK(html.find("Back to the editor") != std::string::npos);
	// ui::page_link: a bookmark URL (relative to the deployment in a test).
	const auto back = html.find("id=\"preview-back\"");
	REQUIRE(back != std::string::npos);
	const auto back_tag = html.substr(back, html.find('>', back) - back);
	CHECK(back_tag.find("admin/pages/frc\"") != std::string::npos);
	CHECK(html.find("wtd=") == std::string::npos);

	// The draft, not the live page: its title is the one h1, after the note.
	CHECK(count(html, "<h1") == 1);
	const auto title = html.find("Drafted title");
	REQUIRE(title != std::string::npos);
	CHECK(note < title);
	CHECK(html.find("Live title") == std::string::npos);
	CHECK(html.find("Live body words.") == std::string::npos);

	// Sections in ordinal order.
	const auto first  = html.find("Drafted body words.");
	const auto second = html.find("Words with a photo beside them.");
	REQUIRE(first != std::string::npos);
	REQUIRE(second != std::string::npos);
	CHECK(first < second);

	// The tray photo, from the tray's address, with the placement's alt text.
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("Two students at the lathe") != std::string::npos);
}

TEST_CASE("with no draft renders the live page with 'There is no draft; this is the live page'", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("role=\"note\"") != std::string::npos);
	CHECK(html.find("There is no draft; this is the live page") != std::string::npos);
	CHECK(html.find("Preview of a draft") == std::string::npos);
	CHECK(html.find("Live title") != std::string::npos);
	CHECK(html.find("Live body words.") != std::string::npos);
	CHECK(count(html, "<h1") == 1);
}

TEST_CASE("an unpublished page with a draft previews normally", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	auto page                    = *fixture.content.find_page("frc");
	page.published               = false;
	REQUIRE(fixture.content.update_page(page));
	fixture.save_draft();

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Drafted title") != std::string::npos);
}

TEST_CASE("is not built for a viewer without draft_content or administer_site", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.save_draft();

	fixture.session.capabilities = {};
	CHECK(admin::make_page_preview("frc", fixture.context()) == nullptr);
	fixture.session.capabilities = auth::to_set(auth::capability::upload_photos);
	CHECK(admin::make_page_preview("frc", fixture.context()) == nullptr);
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	CHECK(admin::make_page_preview("nope", fixture.context()) == nullptr);
}

TEST_CASE("the preview is routed at /admin/pages/<slug>/preview and nothing longer", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	fixture.save_draft();

	const auto widget = admin::render_admin_screen("/admin/pages/frc/preview", fixture.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Drafted title") != std::string::npos);
	CHECK(admin::render_admin_screen("/admin/pages/frc/preview/x", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen("/admin/pages/frc/other", fixture.context()) == nullptr);
}

TEST_CASE("one image placed in two sections is drawn with each section's own alt text", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);

	admin::page_snapshot snap;
	snap.page = *fixture.content.find_page("frc");
	for(const long long id: {fixture.live_section_id, -1LL})
	{
		section_entry s;
		s.id        = id;
		s.page_id   = fixture.page_id;
		s.ordinal   = id < 0 ? 1 : 0;
		s.type      = "text";
		s.heading   = "Section " + std::to_string(id);
		s.body      = "Words.";
		s.asset_key = "photo.2026-12-01-1";
		snap.sections.push_back(s);
	}
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(snap);
	const std::vector<std::pair<std::string, std::string>> uses{
	  // The kept section's first, so the new one's is found by its own
	  // "section:new-<n>" (there is no fallback to the first).
	  {"section:" + std::to_string(fixture.live_section_id), "Alt in the kept one"},
	  {"section:new-1", "Alt in the new section"}};
	for(const auto& [where, alt]: uses)
	{
		admin::placement p;
		p.where     = where;
		p.key       = "photo.2026-12-01-1";
		p.alt_text  = alt;
		p.from_tray = true;
		payload.placements.push_back(p);
	}
	REQUIRE(fixture.drafts.save(admin::entity_kind::page, fixture.page_id, payload, std::nullopt, 1, 0) == admin::draft_save::saved);

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	const auto kept = html.find("Alt in the kept one");
	const auto made = html.find("Alt in the new section");
	REQUIRE(kept != std::string::npos);
	REQUIRE(made != std::string::npos);
	CHECK(kept < made);
}

TEST_CASE("a draft that cannot be read previews the live page and says so", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	admin::draft_payload payload;
	payload.snapshot_json = "{not json";
	REQUIRE(fixture.drafts.save(admin::entity_kind::page, fixture.page_id, payload, std::nullopt, 1, 0)
	        == admin::draft_save::saved);

	std::stringstream captured;
	auto* const       old    = std::cerr.rdbuf(captured.rdbuf());
	const auto        widget = admin::make_page_preview("frc", fixture.context());
	std::cerr.rdbuf(old);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("The draft could not be read; this is the live page") != std::string::npos);
	CHECK(html.find("Live body words.") != std::string::npos);
	CHECK(captured.str().find("could not be parsed") != std::string::npos);
}

TEST_CASE("a preview draws the contact form and the member sign-in as inert stand-ins", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	for(const auto* type: {"contact_form", "members_gate"})
	{
		section_entry s;
		s.page_id = fixture.page_id;
		s.ordinal = 5;
		s.type    = type;
		fixture.content.add_section(s);
	}

	// Live (no draft) and drafted alike: a preview is never a working form.
	for(const bool with_draft: {false, true})
	{
		if(with_draft)
		{
			admin::page_snapshot snap{*fixture.content.find_page("frc"), fixture.content.load_sections(fixture.page_id)};
			admin::draft_payload payload;
			payload.snapshot_json = admin::to_json(snap);
			REQUIRE(fixture.drafts.save(admin::entity_kind::page, fixture.page_id, payload, std::nullopt, 1, 0) ==
			        admin::draft_save::saved);
		}
		const auto widget = admin::make_page_preview("frc", fixture.context());
		REQUIRE(widget != nullptr);
		const auto html = render(*widget);
		INFO("with a draft: " << with_draft);
		CHECK(html.find("The contact form appears here.") != std::string::npos);
		CHECK(html.find("The member sign-in appears here.") != std::string::npos);
		// No form fields at all, and the page keeps its own title as its h1.
		CHECK(html.find("<input") == std::string::npos);
		CHECK(html.find("<textarea") == std::string::npos);
		CHECK(html.find("My account") == std::string::npos);
		CHECK(count(html, "<h1") == 1);
	}
}

TEST_CASE("the public page still draws the real contact form", "[draft_preview]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	section_entry   s;
	s.page_id = fixture.page_id;
	s.ordinal = 5;
	s.type    = "contact_form";
	fixture.content.add_section(s);

	content_page page{*fixture.content.find_page("frc"), fixture.context()};
	const auto   html = render(page);
	CHECK(html.find("The contact form appears here.") == std::string::npos);
	CHECK(html.find("<textarea") != std::string::npos);
}

namespace
{
	// frc's live page shows "shown.key"; a coach's draft of it adds a section
	// naming "staff.rivera", a staff photo no published page shows.
	void coach_set_staff_photo(preview_fixture& fx)
	{
		fx.write_media_file("img/shown.png");
		fx.write_media_file("img/staff.png");
		media::manifest_document doc;
		doc.assets.push_back(asset_entry{.id = 0, .key = "shown.key", .path = "img/shown.png",
		                                 .alt_text = "The team on the field", .credit = {}, .width = 0, .height = 0});
		doc.assets.push_back(asset_entry{.id = 0, .key = "staff.rivera", .path = "img/staff.png",
		                                 .alt_text = "Coach Rivera smiling", .credit = {}, .width = 0, .height = 0});
		staff_entry rivera;
		rivera.name      = "Coach Rivera";
		rivera.published = true;
		rivera.asset_key = "staff.rivera";
		doc.staff        = {rivera};
		REQUIRE(fx.seed_manifest(doc).ok);

		section_entry shown;
		shown.page_id   = fx.page_id;
		shown.ordinal   = 2;
		shown.type      = "text";
		shown.body      = "Live words beside a photo.";
		shown.asset_key = "shown.key";
		const auto shown_id = fx.content.add_section(shown);

		admin::page_snapshot snap{*fx.content.find_page("frc"), fx.content.load_sections(fx.page_id)};
		section_entry staff;
		staff.id        = -1;
		staff.page_id   = fx.page_id;
		staff.ordinal   = 3;
		staff.type      = "text";
		staff.body      = "Words beside a staff photo.";
		staff.asset_key = "staff.rivera";
		snap.sections.push_back(staff);
		(void)shown_id;
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, fx.page_id, payload, std::nullopt, 1, 0) ==
		        admin::draft_save::saved);
	}
} // namespace

TEST_CASE("a drafter's preview draws an image they may not see as words, with no picture and no alt text",
          "[draft_preview][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	coach_set_staff_photo(fixture);
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("Words beside a staff photo.") != std::string::npos);
	CHECK(html.find("An image a coach set here.") != std::string::npos);
	CHECK(html.find("Coach Rivera smiling") == std::string::npos);
	CHECK(html.find("staff.png") == std::string::npos);
	// What the live page shows, a drafter sees.
	CHECK(html.find("alt=\"The team on the field\"") != std::string::npos);
}

TEST_CASE("a staff photo a coach placed in a draft is still words in a drafter's preview",
          "[draft_preview][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	coach_set_staff_photo(fixture);
	// The coach's draft also places it: alt text as used there.
	auto draft = fixture.drafts.find(admin::entity_kind::page, fixture.page_id);
	REQUIRE(draft.has_value());
	auto payload       = draft->payload;
	payload.placements = {{.where = "section:new-1", .key = "staff.rivera", .alt_text = "Coach Rivera, placed"}};
	REQUIRE(fixture.drafts.save(admin::entity_kind::page, fixture.page_id, payload, draft->version, 1, 0) ==
	        admin::draft_save::saved);
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("An image a coach set here.") != std::string::npos);
	CHECK(html.find("Coach Rivera") == std::string::npos);
	CHECK(html.find("staff.png") == std::string::npos);
}

TEST_CASE("a coach's preview draws every image", "[draft_preview][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	coach_set_staff_photo(fixture);
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);

	const auto widget = admin::make_page_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("alt=\"Coach Rivera smiling\"") != std::string::npos);
	CHECK(html.find("An image a coach set here.") == std::string::npos);
}
