#include <catch2/generators/catch_generators.hpp>
#include <functional>
#include <iostream>
#include <sstream>

#include "admin/admin_shell.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_item_editor.hpp"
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

TEST_CASE("one image in two sections of the public page draws each section's own words", "[draft_preview][places]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.media.upsert_asset({.key = "shared.photo", .path = "img/shared.jpg", .alt_text = "The image's old words"});
	fixture.media.upsert_asset({.key = "album.photo", .path = "img/album.jpg"});
	fixture.media.upsert_media_item({.year      = 2025,
	                                 .album     = "2025",
	                                 .caption   = "In the pits",
	                                 .asset_key = "album.photo",
	                                 .ordinal   = 1,
	                                 .words     = {.alt_text = "The album photo's own words"}});

	const auto add = [&](int ordinal, const char* type, const char* key)
	{
		section_entry s;
		s.page_id   = fixture.page_id;
		s.ordinal   = ordinal;
		s.type      = type;
		s.heading   = std::string{"Section "} + std::to_string(ordinal);
		s.body      = "Words.";
		s.asset_key = key;
		return fixture.content.add_section(s);
	};
	const auto first     = add(1, "text", "shared.photo");
	const auto second    = add(2, "text", "shared.photo");
	const auto decorated = add(3, "text", "shared.photo");
	add(4, "text", "shared.photo"); // no words for this place
	add(5, "gallery", "2025");
	const auto place = [](long long id) { return media::place_key{.kind = media::place_kind::section, .id = id}; };
	fixture.media.upsert_place({.key = place(first), .image_key = "shared.photo", .words = {.alt_text = "Students at the lathe"}});
	fixture.media.upsert_place({.key = place(second), .image_key = "shared.photo", .words = {.alt_text = "The lathe, close up"}});
	fixture.media.upsert_place({.key = place(decorated), .image_key = "shared.photo", .words = {.decorative = true}});

	std::stringstream captured;
	auto* const       old = std::cerr.rdbuf(captured.rdbuf());
	std::string       html;
	{
		content_page page{*fixture.content.find_page("frc"), fixture.context()};
		html = render(page);
	}
	std::cerr.rdbuf(old);

	const auto one = html.find("alt=\"Students at the lathe\"");
	const auto two = html.find("alt=\"The lathe, close up\"");
	REQUIRE(one != std::string::npos);
	REQUIRE(two != std::string::npos);
	CHECK(one < two);
	CHECK(html.find("alt=\"\"") != std::string::npos);
	CHECK(html.find("The image's old words") == std::string::npos);
	// The place with no words: three pictures of the image, not four.
	CHECK(count(html, "img/shared.jpg") == 3);
	CHECK(html.find("alt=\"The album photo's own words\"") != std::string::npos);
	// An undescribed place is not an unresolved key.
	CHECK(captured.str().find("media: unresolved asset key") == std::string::npos);
}

TEST_CASE("a section whose words were written for another image draws nothing, and logs nothing", "[draft_preview][places]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.media.upsert_asset({.key = "image.a", .path = "img/a.jpg"});
	fixture.media.upsert_asset({.key = "image.b", .path = "img/b.jpg"});
	section_entry s;
	s.page_id   = fixture.page_id;
	s.ordinal   = 1;
	s.type      = "text";
	s.heading   = "Reverted";
	s.body      = "Words.";
	s.asset_key = "image.a";
	const auto id = fixture.content.add_section(s);
	// The place still holds what was written while the section showed B.
	fixture.media.upsert_place({.key       = {.kind = media::place_kind::section, .id = id},
	                            .image_key = "image.b",
	                            .words     = {.alt_text = "B's words"}});

	std::stringstream captured;
	auto* const       old = std::cerr.rdbuf(captured.rdbuf());
	std::string       html;
	{
		content_page page{*fixture.content.find_page("frc"), fixture.context()};
		html = render(page);
	}
	std::cerr.rdbuf(old);

	CHECK(html.find("Reverted") != std::string::npos);
	CHECK(html.find("img/a.jpg") == std::string::npos);
	CHECK(html.find("B's words") == std::string::npos);
	CHECK(captured.str().find("media: unresolved asset key") == std::string::npos);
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
		fx.media.upsert_place({.key       = {.kind = media::place_kind::section, .id = shown_id},
		                       .image_key = "shown.key",
		                       .words     = {.alt_text = "The team on the field"}});

		admin::page_snapshot snap{*fx.content.find_page("frc"), fx.content.load_sections(fx.page_id)};
		section_entry staff;
		staff.id        = -1;
		staff.page_id   = fx.page_id;
		staff.ordinal   = 3;
		staff.type      = "text";
		staff.body      = "Words beside a staff photo.";
		staff.asset_key = "staff.rivera";
		snap.sections.push_back(staff);
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		// The coach described the photo where the new section shows it.
		payload.placements = {{.where = "section:new-1", .key = "staff.rivera", .alt_text = "Coach Rivera smiling"}};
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

namespace
{
	// A robot, a sponsor and an event, each Not on site, and a tray photo.
	struct item_fixture: editor_fixture
	{
		long long robot_id{0};
		long long sponsor_id{0};
		long long event_id{0};

		item_fixture(): editor_fixture{"item-preview"}
		{
			robot_entry robot;
			robot.year      = 2026;
			robot.name      = "Live robot";
			robot.slug      = "live-robot";
			robot.published = false;
			robot_id        = content.add_robot(robot);

			sponsor_entry sponsor;
			sponsor.name      = "Live sponsor";
			sponsor.tier      = "Business";
			sponsor.published = false;
			sponsor_id        = content.add_sponsor(sponsor);

			event_entry event;
			event.title     = "Live event";
			event.starts_at = Wt::WDateTime{Wt::WDate{2099, 1, 10}, Wt::WTime{9, 0}};
			event.season    = 2099;
			event.published = false;
			event_id        = content.add_event(event);

			media::tray_photo photo;
			photo.key           = "photo.2026-12-01-1";
			photo.file          = "2026-12-01-1.jpg";
			photo.original_name = "IMG_0001.jpg";
			photo.uploaded_by   = 1;
			photo.width         = 800;
			photo.height        = 600;
			REQUIRE(tray.add(photo) > 0);
		}

		void save(admin::entity_kind kind, long long id, std::string snapshot, std::vector<admin::placement> placements = {})
		{
			admin::draft_payload payload;
			payload.snapshot_json = std::move(snapshot);
			payload.placements    = std::move(placements);
			REQUIRE(drafts.save(kind, id, payload, std::nullopt, 1, 0) == admin::draft_save::saved);
		}
	};

	std::string back_tag(const std::string& html)
	{
		const auto back = html.find("id=\"preview-back\"");
		REQUIRE(back != std::string::npos);
		return html.substr(back, html.find('>', back) - back);
	}
} // namespace

TEST_CASE("a robot's preview draws its draft on the robot page, the hero from its robot-hero placement",
          "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	auto robot                   = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.name                   = "Drafted robot";
	robot.slug                   = "drafted-slug";
	robot.hero_asset_key         = "photo.2026-12-01-1";
	fixture.save(admin::entity_kind::robot, fixture.robot_id, admin::to_json(robot),
	             {{.where = "robot-hero", .key = "photo.2026-12-01-1", .alt_text = "The robot on the field", .from_tray = true}});

	const auto widget = admin::make_robot_preview(fixture.robot_id, fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("Preview of a draft — not on the site") != std::string::npos);
	CHECK(back_tag(html).find("admin/robots/" + std::to_string(fixture.robot_id) + "\"") != std::string::npos);
	CHECK(count(html, "<h1") == 1);
	CHECK(html.find("Drafted robot (2026)") != std::string::npos);
	CHECK(html.find("Live robot") == std::string::npos);
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("alt=\"The robot on the field\"") != std::string::npos);
}

TEST_CASE("a robot's preview draws the gallery the robot has now, under a drafted slug", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	fixture.media.upsert_asset({.key = "robot.pits", .path = "img/pits.jpg", .alt_text = "In the pits"});
	fixture.media.upsert_media_item({.year = 2026, .album = "live-robot", .caption = "", .asset_key = "robot.pits", .ordinal = 1, .words = {.alt_text = "In the pits"}});
	auto robot = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.slug = "drafted-slug";
	fixture.save(admin::entity_kind::robot, fixture.robot_id, admin::to_json(robot));

	const auto html = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find(">Gallery<") != std::string::npos);
	CHECK(html.find("img/pits.jpg") != std::string::npos);
}

TEST_CASE("a robot's preview after a rename and an added photo shows the old photos and the new one",
          "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	fixture.media.upsert_asset({.key = "robot.pits", .path = "img/pits.jpg", .alt_text = "In the pits"});
	fixture.media.upsert_media_item({.year = 2026, .album = "live-robot", .caption = "", .asset_key = "robot.pits", .ordinal = 1, .words = {.alt_text = "In the pits"}});
	auto robot = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.slug = "drafted-slug";
	// The draft's album change names the draft's slug, as the editor writes it.
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(robot);
	payload.placements    = {{.where     = "album:drafted-slug",
	                          .key       = "photo.2026-12-01-1",
	                          .alt_text  = "Week one on the field",
	                          .caption   = "Week one",
	                          .from_tray = true}};
	payload.album_changes = {{.album = "drafted-slug", .key = "photo.2026-12-01-1", .add = true, .caption = "Week one"}};
	REQUIRE(fixture.drafts.save(admin::entity_kind::robot, fixture.robot_id, payload, std::nullopt, 1, 0) ==
	        admin::draft_save::saved);

	const auto html = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find(">Gallery<") != std::string::npos);
	CHECK(html.find("img/pits.jpg") != std::string::npos);
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("alt=\"Week one on the field\"") != std::string::npos);
	CHECK(html.find("Week one") != std::string::npos);
}

TEST_CASE("a robot's preview under a drafted slug whose album already has photos shows them, as publishing will",
          "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	// The live album (live-robot) is empty; the drafted slug's album holds a
	// photo, which publishing keeps (nothing moves into it).
	fixture.media.upsert_asset({.key = "robot.waiting", .path = "img/waiting.jpg", .alt_text = "Already filed"});
	fixture.media.upsert_media_item(
	  {.year = 2026, .album = "drafted-slug", .caption = "", .asset_key = "robot.waiting", .ordinal = 1, .words = {.alt_text = "Already filed"}});
	auto robot = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.slug = "drafted-slug";
	fixture.save(admin::entity_kind::robot, fixture.robot_id, admin::to_json(robot));

	const auto html = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find(">Gallery<") != std::string::npos);
	CHECK(html.find("img/waiting.jpg") != std::string::npos);
}

TEST_CASE("a robot's preview with no draft, or an unreadable one, draws the live row and says so", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);

	// Not on the site: the note never calls it live.
	auto html = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find("There is no draft; this is the robot as saved — it is not on the site") != std::string::npos);
	CHECK(html.find("live page") == std::string::npos);
	CHECK(html.find("Live robot (2026)") != std::string::npos);

	// On the site: a robot, not a page.
	auto robot      = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.published = true;
	REQUIRE(fixture.content.update_robot(robot));
	html = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find("There is no draft; this is the robot as it is on the site") != std::string::npos);

	fixture.save(admin::entity_kind::robot, fixture.robot_id, "{not json");
	std::stringstream captured;
	auto* const       old = std::cerr.rdbuf(captured.rdbuf());
	html                  = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	std::cerr.rdbuf(old);
	CHECK(html.find("The draft could not be read; this is the robot as it is on the site") != std::string::npos);
	CHECK(html.find("Live robot (2026)") != std::string::npos);
}

TEST_CASE("a sponsor's and an event's preview with no draft name the kind, and a Not-on-site page is not called live",
          "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	CHECK(render(*admin::make_sponsor_preview(fixture.sponsor_id, fixture.context()))
	        .find("There is no draft; this is the sponsor as saved — it is not on the site") != std::string::npos);
	CHECK(render(*admin::make_event_preview(fixture.event_id, fixture.context()))
	        .find("There is no draft; this is the event as saved — it is not on the site") != std::string::npos);

	fixture.add_page("off-site", false);
	const auto html = render(*admin::make_page_preview("off-site", fixture.context()));
	CHECK(html.find("There is no draft; this is the page as saved — it is not on the site") != std::string::npos);
	CHECK(html.find("live page") == std::string::npos);
}

TEST_CASE("a drafter's robot preview draws a hero they may not see as words", "[draft_preview][items][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.media.upsert_asset({.key = "staff.rivera", .path = "img/staff.png", .alt_text = "Coach Rivera smiling"});
	fixture.media.upsert_place({.key       = {.kind = media::place_kind::robot, .id = fixture.robot_id},
	                            .image_key = "staff.rivera",
	                            .words     = {.alt_text = "Coach Rivera smiling"}});
	auto robot           = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.hero_asset_key = "staff.rivera";
	fixture.save(admin::entity_kind::robot, fixture.robot_id, admin::to_json(robot));

	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	auto html                    = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find("An image a coach set here.") != std::string::npos);
	CHECK(html.find("Coach Rivera") == std::string::npos);
	CHECK(html.find("staff.png") == std::string::npos);

	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	html                         = render(*admin::make_robot_preview(fixture.robot_id, fixture.context()));
	CHECK(html.find("alt=\"Coach Rivera smiling\"") != std::string::npos);
}

TEST_CASE("a drafter's sponsor preview draws a logo they may not see as words", "[draft_preview][items][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.media.upsert_asset({.key = "staff.rivera", .path = "img/staff.png", .alt_text = "Coach Rivera smiling"});
	fixture.media.upsert_place({.key       = {.kind = media::place_kind::sponsor, .id = fixture.sponsor_id},
	                            .image_key = "staff.rivera",
	                            .words     = {.alt_text = "Coach Rivera smiling"}});
	auto sponsor           = *fixture.content.find_sponsor_by_id(fixture.sponsor_id);
	sponsor.logo_asset_key = "staff.rivera";
	fixture.save(admin::entity_kind::sponsor, fixture.sponsor_id, admin::to_json(sponsor));

	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	auto html                    = render(*admin::make_sponsor_preview(fixture.sponsor_id, fixture.context()));
	CHECK(html.find("An image a coach set here.") != std::string::npos);
	CHECK(html.find("Coach Rivera") == std::string::npos);
	CHECK(html.find("staff.png") == std::string::npos);
	CHECK(html.find("<img") == std::string::npos);

	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	html                         = render(*admin::make_sponsor_preview(fixture.sponsor_id, fixture.context()));
	CHECK(html.find("alt=\"Coach Rivera smiling\"") != std::string::npos);
}

TEST_CASE("a sponsor's preview draws the sponsors section with the draft in its tier", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	auto sponsor                 = *fixture.content.find_sponsor_by_id(fixture.sponsor_id);
	sponsor.name                 = "Drafted sponsor";
	sponsor.tier                 = "Education";
	sponsor.logo_asset_key       = "photo.2026-12-01-1";
	fixture.save(admin::entity_kind::sponsor, fixture.sponsor_id, admin::to_json(sponsor),
	             {{.where = "sponsor-logo", .key = "photo.2026-12-01-1", .alt_text = "The drafted logo", .from_tray = true}});

	const auto widget = admin::make_sponsor_preview(fixture.sponsor_id, fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("Preview of a draft — not on the site") != std::string::npos);
	CHECK(back_tag(html).find("admin/sponsors/" + std::to_string(fixture.sponsor_id) + "\"") != std::string::npos);
	CHECK(count(html, "<h1") == 1);
	const auto education = html.find(">Education<");
	const auto drafted   = html.find("Drafted sponsor");
	REQUIRE(education != std::string::npos);
	REQUIRE(drafted != std::string::npos);
	CHECK(education < drafted);
	CHECK(html.find("Live sponsor") == std::string::npos);
	CHECK(html.find("/unlisted/tray/2026-12-01-1.jpg") != std::string::npos);
	CHECK(html.find("alt=\"The drafted logo\"") != std::string::npos);
}

TEST_CASE("an event's preview draws the schedule, and Upcoming Events while the event is upcoming",
          "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	auto event                   = *fixture.content.find_event_by_id(fixture.event_id);
	event.title                  = "Drafted event";
	fixture.save(admin::entity_kind::event, fixture.event_id, admin::to_json(event));

	auto html = render(*admin::make_event_preview(fixture.event_id, fixture.context()));
	CHECK(html.find("Preview of a draft — not on the site") != std::string::npos);
	CHECK(back_tag(html).find("admin/events/" + std::to_string(fixture.event_id) + "\"") != std::string::npos);
	CHECK(count(html, "<h1") == 1);
	CHECK(html.find("Live event") == std::string::npos);
	CHECK(html.find(">Upcoming Events<") != std::string::npos);
	CHECK(html.find(">2099 Season<") != std::string::npos);
	CHECK(count(html, "Drafted event") == 2);

	// In the past: the schedule only.
	event.starts_at = Wt::WDateTime{Wt::WDate{2001, 1, 10}, Wt::WTime{9, 0}};
	event.season    = 2001;
	fixture.drafts.discard(admin::entity_kind::event, fixture.event_id);
	fixture.save(admin::entity_kind::event, fixture.event_id, admin::to_json(event));
	html = render(*admin::make_event_preview(fixture.event_id, fixture.context()));
	CHECK(html.find(">Upcoming Events<") == std::string::npos);
	CHECK(html.find(">2001 Season<") != std::string::npos);
	CHECK(count(html, "Drafted event") == 1);
}

TEST_CASE("an item preview is not built for an unknown id or a viewer without the grants", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::draft_content);
	CHECK(admin::make_robot_preview(fixture.robot_id, fixture.context()) != nullptr);
	CHECK(admin::make_sponsor_preview(fixture.sponsor_id, fixture.context()) != nullptr);
	CHECK(admin::make_event_preview(fixture.event_id, fixture.context()) != nullptr);
	CHECK(admin::make_robot_preview(9999, fixture.context()) == nullptr);
	CHECK(admin::make_sponsor_preview(9999, fixture.context()) == nullptr);
	CHECK(admin::make_event_preview(9999, fixture.context()) == nullptr);

	for(const auto& caps: {auth::capability_set{}, auth::to_set(auth::capability::upload_photos)})
	{
		fixture.session.capabilities = caps;
		CHECK(admin::make_robot_preview(fixture.robot_id, fixture.context()) == nullptr);
		CHECK(admin::make_sponsor_preview(fixture.sponsor_id, fixture.context()) == nullptr);
		CHECK(admin::make_event_preview(fixture.event_id, fixture.context()) == nullptr);
	}
}

TEST_CASE("a robot's preview is routed at /admin/robots/<id>/preview and nothing longer", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	auto robot                   = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.name                   = "Routed robot";
	fixture.save(admin::entity_kind::robot, fixture.robot_id, admin::to_json(robot));

	const auto base   = "/admin/robots/" + std::to_string(fixture.robot_id);
	const auto widget = admin::render_admin_screen(base + "/preview", fixture.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Routed robot") != std::string::npos);
	CHECK(admin::render_admin_screen(base + "/preview/x", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen(base + "/previews", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen("/admin/robots/999999/preview", fixture.context()) == nullptr);
}

TEST_CASE("a sponsor's preview is routed at /admin/sponsors/<id>/preview and nothing longer", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	auto sponsor                 = *fixture.content.find_sponsor_by_id(fixture.sponsor_id);
	sponsor.name                 = "Routed sponsor";
	fixture.save(admin::entity_kind::sponsor, fixture.sponsor_id, admin::to_json(sponsor));

	const auto base   = "/admin/sponsors/" + std::to_string(fixture.sponsor_id);
	const auto widget = admin::render_admin_screen(base + "/preview", fixture.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Routed sponsor") != std::string::npos);
	CHECK(admin::render_admin_screen(base + "/preview/x", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen(base + "/previews", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen("/admin/sponsors/999999/preview", fixture.context()) == nullptr);
}

TEST_CASE("an event's preview is routed at /admin/events/<id>/preview and nothing longer", "[draft_preview][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.session.capabilities = auth::to_set(auth::capability::administer_site);
	auto event                   = *fixture.content.find_event_by_id(fixture.event_id);
	event.title                  = "Routed event";
	fixture.save(admin::entity_kind::event, fixture.event_id, admin::to_json(event));

	const auto base   = "/admin/events/" + std::to_string(fixture.event_id);
	const auto widget = admin::render_admin_screen(base + "/preview", fixture.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Routed event") != std::string::npos);
	CHECK(render(*widget).find("Preview of a draft — not on the site") != std::string::npos);
	CHECK(admin::render_admin_screen(base + "/preview/x", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen(base + "/previews", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen("/admin/events/999999/preview", fixture.context()) == nullptr);
	// The editor is still at the bare id.
	const auto editor = admin::render_admin_screen(base, fixture.context());
	REQUIRE(editor != nullptr);
	CHECK(render(*editor).find("id=\"event-editor-form\"") != std::string::npos);
}

// ── The preview of unsaved changes ────────────────────────────────────────────

namespace
{
	// A student holding "Allow drafting site content", signed in, so a press's
	// sign-in re-check passes.
	long long sign_in_drafter(editor_fixture& fx)
	{
		const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
		REQUIRE(granter.has_value());
		const auto drafter = fx.users.create_user("drafter", "Ava Quill", auth::role::student, auth::actor::system());
		REQUIRE(drafter.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), drafter->user_id, true));
		REQUIRE(sign_in_for_test(fx.users, drafter->user_id, fx.session));
		return drafter->user_id;
	}

	// The page "frc" as it stands, changed by `edit`: what Preview keeps.
	admin::draft_payload page_copy(preview_fixture& fx, const std::function<void(admin::page_snapshot&)>& edit)
	{
		admin::page_snapshot snap{*fx.content.find_page("frc"), fx.content.load_sections(fx.page_id)};
		edit(snap);
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		return payload;
	}

	template<typename Entry>
	admin::draft_payload item_copy(const Entry& entry)
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(entry);
		return payload;
	}

	std::string page_from_json_title(preview_fixture& fx)
	{
		return admin::page_from_json(fx.drafts.find(admin::entity_kind::page, fx.page_id)->payload.snapshot_json)->page.title;
	}

	std::string attribute_of(const std::string& html, const std::string& id, const std::string& attribute)
	{
		const auto at = html.find("id=\"" + id + "\"");
		if(at == std::string::npos)
		{
			return {};
		}
		const auto open  = html.rfind('<', at);
		const auto close = html.find('>', at);
		const auto tag   = html.substr(open, close - open);
		const auto name  = tag.find(" " + attribute + "=\"");
		if(name == std::string::npos)
		{
			return {};
		}
		const auto value = name + attribute.size() + 3;
		return tag.substr(value, tag.find('"', value) - value);
	}
} // namespace

TEST_CASE("preview of a copy renders the copy, not the draft", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	fixture.save_draft();
	const auto version = fixture.drafts.find(admin::entity_kind::page, fixture.page_id)->version;
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Typed title"; }),
	                                   version));

	const auto widget = admin::render_admin_screen("/admin/pages/frc/preview/unsaved", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	const auto bar   = html.find("You're previewing unsaved changes.");
	const auto title = html.find("Typed title");
	REQUIRE(bar != std::string::npos);
	REQUIRE(title != std::string::npos);
	CHECK(bar < title);
	CHECK(html.find("Drafted title") == std::string::npos);
	CHECK(html.find("Preview of a draft") == std::string::npos);
	CHECK(count(html, "<h1") == 1);

	// Back to editing: a page link to the editor, exempt from the leave
	// question; Save draft; Publish… for a coach.
	CHECK(attribute_of(html, "unsaved-back", "href").ends_with("admin/pages/frc"));
	CHECK(attribute_of(html, "unsaved-back", "data-dirty-exempt") == "1");
	CHECK(html.find("Back to editing") != std::string::npos);
	CHECK(html.find("id=\"unsaved-save\"") != std::string::npos);
	CHECK(html.find("id=\"unsaved-publish\"") != std::string::npos);

	// form_dirty.js's form: dirty, its typing kept, and the leave function.
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty-form") == "1");
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty") == "1");
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty-kept") == "1");
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty-discard") == "ntrUnsavedLeave");

	// Nothing longer, and nothing for an unknown page.
	CHECK(admin::render_admin_screen("/admin/pages/frc/preview/unsaved/x", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen("/admin/pages/nope/preview/unsaved", fixture.context()) == nullptr);
	CHECK(admin::render_admin_screen("/admin/pages//preview/unsaved", fixture.context()) == nullptr);
}

TEST_CASE("preview of a robot's, a sponsor's and an event's copy renders the copy", "[draft_preview][unsaved][items]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	const auto   me = fixture.sign_in_as(auth::role::admin);

	auto robot = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.name = "Typed robot";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::robot, fixture.robot_id, item_copy(robot), std::nullopt));
	auto sponsor = *fixture.content.find_sponsor_by_id(fixture.sponsor_id);
	sponsor.name = "Typed sponsor";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::sponsor, fixture.sponsor_id, item_copy(sponsor),
	                                   std::nullopt));
	auto event  = *fixture.content.find_event_by_id(fixture.event_id);
	event.title = "Typed event";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::event, fixture.event_id, item_copy(event), std::nullopt));

	const std::vector<std::pair<std::string, std::string>> cases{
	  {"/admin/robots/" + std::to_string(fixture.robot_id), "Typed robot"},
	  {"/admin/sponsors/" + std::to_string(fixture.sponsor_id), "Typed sponsor"},
	  {"/admin/events/" + std::to_string(fixture.event_id), "Typed event"}};
	for(const auto& [base, typed]: cases)
	{
		INFO(base);
		const auto widget = admin::render_admin_screen(base + "/preview/unsaved", fixture.context());
		REQUIRE(widget != nullptr);
		const auto html = render(*widget);
		CHECK(html.find("You're previewing unsaved changes.") != std::string::npos);
		CHECK(html.find(typed) != std::string::npos);
		CHECK(attribute_of(html, "unsaved-back", "href").ends_with(base.substr(1)));
		CHECK(admin::render_admin_screen(base + "/preview/unsaved/x", fixture.context()) == nullptr);
	}
	CHECK(admin::render_admin_screen("/admin/robots/999999/preview/unsaved", fixture.context()) == nullptr);
}

TEST_CASE("a drafter's copy with a key they may not see is withheld", "[draft_preview][unsaved][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	fixture.media.upsert_asset({.key = "staff.rivera", .path = "img/staff.png", .alt_text = "Coach Rivera smiling"});
	const auto me        = sign_in_drafter(fixture);
	auto       robot     = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.hero_asset_key = "staff.rivera";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::robot, fixture.robot_id, item_copy(robot), std::nullopt));

	const auto widget = admin::make_unsaved_preview(admin::entity_kind::robot, fixture.robot_id, fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("You're previewing unsaved changes.") != std::string::npos);
	CHECK(html.find("An image a coach set here.") != std::string::npos);
	CHECK(html.find("Coach Rivera") == std::string::npos);
	CHECK(html.find("staff.png") == std::string::npos);
	// A drafter saves; publishing is a coach's.
	CHECK(html.find("id=\"unsaved-save\"") != std::string::npos);
	CHECK(html.find("id=\"unsaved-publish\"") == std::string::npos);
}

TEST_CASE("Save draft from the preview refuses what the editor refuses", "[draft_preview][unsaved][drafter]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	SECTION("a robot hero a drafter may not see")
	{
		item_fixture fixture;
		fixture.media.upsert_asset({.key = "staff.rivera", .path = "img/staff.png", .alt_text = "Coach Rivera smiling"});
		const auto me        = sign_in_drafter(fixture);
		auto       robot     = *fixture.content.find_robot_by_id(fixture.robot_id);
		robot.hero_asset_key = "staff.rivera";
		REQUIRE(
		  fixture.drafts.put_unsaved(me, admin::entity_kind::robot, fixture.robot_id, item_copy(robot), std::nullopt));
		const auto ctx    = fixture.context();
		const auto widget = admin::make_unsaved_preview(admin::entity_kind::robot, fixture.robot_id, ctx);
		REQUIRE(widget != nullptr);

		click(*widget, "unsaved-save");

		// The editor's own check, in the editor's words.
		const auto expected = admin::item_draft_refusal(
		  ctx, robot, {}, *admin::item_draft_base_of<robot_entry>(ctx, fixture.robot_id, std::nullopt));
		REQUIRE(expected);
		CHECK(text_of(*widget, "unsaved-preview-summary") == expected.led("The draft was not saved"));
		CHECK(text_of(*widget, "unsaved-preview-summary") == "The draft was not saved: the hero image key is not one you can use.");
		CHECK_FALSE(fixture.drafts.find(admin::entity_kind::robot, fixture.robot_id).has_value());
		CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::robot, fixture.robot_id).has_value());
		CHECK(render(*widget).find("You're previewing unsaved changes.") != std::string::npos);
	}
	SECTION("a page with no title")
	{
		preview_fixture fixture;
		const auto      me = sign_in_drafter(fixture);
		REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
		                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title.clear(); }),
		                                   std::nullopt));
		const auto widget = admin::make_unsaved_preview("frc", fixture.context());
		REQUIRE(widget != nullptr);
		click(*widget, "unsaved-save");
		CHECK(text_of(*widget, "unsaved-preview-summary") == "The draft was not saved: the page needs a title.");
		CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, fixture.page_id).has_value());
		CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
	}
}

TEST_CASE("Save draft from the preview saves the copy as the draft and discards only that copy",
          "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	const auto   me = sign_in_drafter(fixture);
	auto         sponsor = *fixture.content.find_sponsor_by_id(fixture.sponsor_id);
	sponsor.name         = "Typed sponsor";
	sponsor.url          = "example.com";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::sponsor, fixture.sponsor_id, item_copy(sponsor),
	                                   std::nullopt));
	const auto widget = admin::make_unsaved_preview(admin::entity_kind::sponsor, fixture.sponsor_id, fixture.context());
	REQUIRE(widget != nullptr);

	click(*widget, "unsaved-save");

	const auto draft = fixture.drafts.find(admin::entity_kind::sponsor, fixture.sponsor_id);
	REQUIRE(draft.has_value());
	const auto saved = admin::sponsor_from_json(draft->payload.snapshot_json);
	REQUIRE(saved.has_value());
	CHECK(saved->name == "Typed sponsor");
	// Completed as the editor completes it.
	CHECK(saved->url == "https://example.com");
	CHECK(draft->saved_by == me);
	CHECK_FALSE(fixture.drafts.find_unsaved(me, admin::entity_kind::sponsor, fixture.sponsor_id).has_value());
	CHECK(text_of(*widget, "unsaved-preview-live") == "Saved as the draft.");
	const auto html = render(*widget);
	CHECK(html.find("You're previewing unsaved changes.") == std::string::npos);
	CHECK(html.find("Preview of a draft — not on the site") != std::string::npos);
	CHECK(html.find("id=\"unsaved-save\"") == std::string::npos);
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty") == "0");
}

TEST_CASE("Save draft from the preview keeps a copy another tab stored since", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	item_fixture fixture;
	const auto   me    = sign_in_drafter(fixture);
	auto         event = *fixture.content.find_event_by_id(fixture.event_id);
	event.title        = "Typed once";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::event, fixture.event_id, item_copy(event), std::nullopt));
	const auto widget = admin::make_unsaved_preview(admin::entity_kind::event, fixture.event_id, fixture.context());
	REQUIRE(widget != nullptr);

	// Another tab keeps newer typing after this preview loaded.
	const auto first = fixture.drafts.find_unsaved(me, admin::entity_kind::event, fixture.event_id)->saved_at;
	event.title      = "Typed twice";
	do
	{
		REQUIRE(
		  fixture.drafts.put_unsaved(me, admin::entity_kind::event, fixture.event_id, item_copy(event), std::nullopt));
	} while(fixture.drafts.find_unsaved(me, admin::entity_kind::event, fixture.event_id)->saved_at == first);

	click(*widget, "unsaved-save");

	// What this preview showed is the draft; the newer copy stays.
	CHECK(admin::event_from_json(fixture.drafts.find(admin::entity_kind::event, fixture.event_id)->payload.snapshot_json)->title ==
	      "Typed once");
	const auto kept = fixture.drafts.find_unsaved(me, admin::entity_kind::event, fixture.event_id);
	REQUIRE(kept.has_value());
	CHECK(admin::event_from_json(kept->payload.snapshot_json)->title == "Typed twice");
}

TEST_CASE("Save draft from a stale copy is refused and keeps the copy", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	fixture.save_draft();
	const auto base = fixture.drafts.find(admin::entity_kind::page, fixture.page_id)->version;
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Typed title"; }),
	                                   base));
	// Someone saves the draft again after the copy was made.
	save_page_draft(fixture, fixture.page_id, [](admin::page_snapshot& s) { s.page.title = "Newer title"; });

	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);

	SECTION("Save draft")
	{
		click(*widget, "unsaved-save");
	}
	SECTION("Publish…")
	{
		click(*widget, "unsaved-publish");
	}

	CHECK(text_of(*widget, "unsaved-preview-summary") == admin::stale_copy_sentence("page"));
	CHECK(page_from_json_title(fixture) == "Newer title");
	CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
	CHECK(fixture.content.find_page("frc")->title == "Live title");
	CHECK(render(*widget).find("Typed title") != std::string::npos);
}

TEST_CASE("another person's copy is never shown", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      other = fixture.users.create_user("other", "Other Coach", auth::role::admin, auth::actor::system());
	REQUIRE(other.has_value());
	REQUIRE(fixture.drafts.put_unsaved(other->user_id, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Their typing"; }),
	                                   std::nullopt));
	fixture.sign_in_as(auth::role::admin);

	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("Their typing") == std::string::npos);
	CHECK(html.find("There are no unsaved changes to preview.") != std::string::npos);
	CHECK(html.find("id=\"unsaved-save\"") == std::string::npos);
	// Theirs is untouched.
	CHECK(fixture.drafts.find_unsaved(other->user_id, admin::entity_kind::page, fixture.page_id).has_value());
}

TEST_CASE("no copy → the draft preview with the note", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	fixture.sign_in_as(auth::role::admin);
	fixture.save_draft();

	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	const auto note = html.find("There are no unsaved changes to preview.");
	const auto draft = html.find("Preview of a draft — not on the site");
	REQUIRE(note != std::string::npos);
	REQUIRE(draft != std::string::npos);
	CHECK(note < draft);
	CHECK(html.find("Drafted title") != std::string::npos);
	CHECK(html.find("You're previewing unsaved changes.") == std::string::npos);
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty") == "0");

	// Not for a viewer who may not preview at all.
	fixture.session.capabilities = auth::to_set(auth::capability::upload_photos);
	CHECK(admin::make_unsaved_preview("frc", fixture.context()) == nullptr);
	CHECK(admin::make_unsaved_preview(admin::entity_kind::robot, 1, fixture.context()) == nullptr);
}

TEST_CASE("an unreadable copy previews the draft and says so", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	admin::draft_payload broken;
	broken.snapshot_json = "{not json";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id, broken, std::nullopt));

	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(text_of(*widget, "unsaved-bar-text").find("could not be read") != std::string::npos);
	CHECK(html.find("There is no draft; this is the live page") != std::string::npos);
	CHECK(html.find("id=\"unsaved-save\"") == std::string::npos);
	CHECK(attribute_of(html, "unsaved-preview", "data-dirty") == "0");
}

TEST_CASE("Publish… from the preview saves the copy, asks, and publishes it", "[draft_preview][unsaved]")
{
	const bool scripted = GENERATE(true, false);
	CAPTURE(scripted);
	Wt::Test::WTestEnvironment env;
	env.setAjax(scripted);
	Wt::WApplication app{env};

	item_fixture fixture;
	const auto   me = fixture.sign_in_as(auth::role::admin);
	auto         robot = *fixture.content.find_robot_by_id(fixture.robot_id);
	robot.name         = "Published robot";
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::robot, fixture.robot_id, item_copy(robot), std::nullopt));
	const auto widget = admin::make_unsaved_preview(admin::entity_kind::robot, fixture.robot_id, fixture.context());
	REQUIRE(widget != nullptr);

	click(*widget, "unsaved-publish");
	// Saved first: the draft holds the copy, and the copy is gone.
	REQUIRE(fixture.drafts.find(admin::entity_kind::robot, fixture.robot_id).has_value());
	CHECK_FALSE(fixture.drafts.find_unsaved(me, admin::entity_kind::robot, fixture.robot_id).has_value());
	CHECK(fixture.content.find_robot_by_id(fixture.robot_id)->name == "Live robot");
	// The editor's question.
	CHECK(render(*widget).find(admin::item_words<robot_entry>().publish_new) != std::string::npos);
	CHECK(render(*widget).find("id=\"publish-details\"") != std::string::npos);

	click(*widget, "publish-confirm");
	const auto live = fixture.content.find_robot_by_id(fixture.robot_id);
	CHECK(live->name == "Published robot");
	CHECK(live->published);
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::robot, fixture.robot_id).has_value());
	CHECK(text_of(*widget, "unsaved-preview-summary").empty());
	CHECK_FALSE(text_of(*widget, "unsaved-preview-live").empty());
}

TEST_CASE("a page deleted while the preview's Publish confirmation is open is said, not dereferenced",
          "[draft_preview][unsaved]")
{
	const bool scripted = GENERATE(true, false);
	CAPTURE(scripted);
	Wt::Test::WTestEnvironment env;
	env.setAjax(scripted);
	Wt::WApplication app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Typed title"; }),
	                                   std::nullopt));
	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);

	click(*widget, "unsaved-publish");
	REQUIRE(render(*widget).find("id=\"publish-confirm\"") != std::string::npos);
	// Another administrator deletes the page while the question is open.
	REQUIRE(fixture.content.delete_page(fixture.page_id));

	click(*widget, "publish-confirm");
	CHECK(text_of(*widget, "unsaved-preview-summary") == "This page no longer exists, so nothing was published.");
	(void)render(*widget);
}

TEST_CASE("a page deleted before a refused Publish… is said, not drawn", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Typed title"; }),
	                                   std::nullopt));
	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);

	// Publishing rights gone and the page with them.
	fixture.demote(me, auth::role::student);
	REQUIRE(fixture.content.delete_page(fixture.page_id));

	click(*widget, "unsaved-publish");
	CHECK(text_of(*widget, "unsaved-preview-summary") == "This page no longer exists, so nothing was published.");
	(void)render(*widget);
}

TEST_CASE("the leave signal discards only the viewer's own copy, and only for an address on this site",
          "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      other = fixture.users.create_user("other", "Other Coach", auth::role::admin, auth::actor::system());
	REQUIRE(other.has_value());
	const auto me = fixture.sign_in_as(auth::role::admin);
	const auto typed =
	  page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Typed title"; });
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id, typed, std::nullopt));
	REQUIRE(fixture.drafts.put_unsaved(other->user_id, admin::entity_kind::page, fixture.page_id, typed, std::nullopt));
	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);

	// Not a web address, or another site's: ignored, the copy kept.
	// Nor one whose host does not read, which links:: cannot place.
	for(const auto* href: {"javascript:alert(1)", "/about", "mailto:a@b.c", "https://evil.example/about",
	                       "https://northtownrobotics.com:pw@evil.example/", "https://", "http:///"})
	{
		INFO(href);
		admin::testing::press_unsaved_leave(*widget, href);
		CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
	}
	// This site's address carrying a space or a control byte (a line break
	// would reach the redirect's header as written): ignored too.
	for(const std::string href: {std::string{"https://northtownrobotics.com/about\r\nSet-Cookie: x=1"},
	                             std::string{" https://northtownrobotics.com/about"},
	                             std::string{"https://northtownrobotics.com/about\t"},
	                             std::string{"https://northtownrobotics.com/a\x7f"},
	                             std::string{"https://northtownrobotics.com/a b"}})
	{
		INFO(href);
		admin::testing::press_unsaved_leave(*widget, href);
		CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
	}

	// This site's address: the viewer's copy goes, the other person's stays.
	admin::testing::press_unsaved_leave(*widget, "https://northtownrobotics.com/about");
	CHECK_FALSE(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
	CHECK(fixture.drafts.find_unsaved(other->user_id, admin::entity_kind::page, fixture.page_id).has_value());
}

TEST_CASE("the leave signal keeps a copy another tab stored since", "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Once"; }),
	                                   std::nullopt));
	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);
	const auto first = fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id)->saved_at;
	do
	{
		REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
		                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Twice"; }),
		                                   std::nullopt));
	} while(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id)->saved_at == first);

	admin::testing::press_unsaved_leave(*widget, "https://northtownrobotics.com/");
	CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
}

TEST_CASE("Save draft from the preview of a copy made with no draft is refused once the page was published since",
          "[draft_preview][unsaved]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	preview_fixture fixture;
	const auto      me = fixture.sign_in_as(auth::role::admin);
	// Made when the page had no draft, from its newest revision then (none).
	REQUIRE(fixture.drafts.put_unsaved(me, admin::entity_kind::page, fixture.page_id,
	                                   page_copy(fixture, [](admin::page_snapshot& s) { s.page.title = "Typed title"; }),
	                                   std::nullopt, 0));
	// Someone publishes (or unpublishes, or reverts) since: the page's
	// revision moves on.
	fixture.drafts.raise_item_revision(admin::entity_kind::page, fixture.page_id);

	const auto widget = admin::make_unsaved_preview("frc", fixture.context());
	REQUIRE(widget != nullptr);

	SECTION("Save draft")
	{
		click(*widget, "unsaved-save");
	}
	SECTION("Publish…")
	{
		click(*widget, "unsaved-publish");
	}

	CHECK(text_of(*widget, "unsaved-preview-summary") == admin::stale_copy_sentence("page"));
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, fixture.page_id).has_value());
	CHECK(fixture.drafts.find_unsaved(me, admin::entity_kind::page, fixture.page_id).has_value());
	CHECK(fixture.content.find_page("frc")->title == "Live title");
	CHECK(render(*widget).find("Typed title") != std::string::npos);
}
