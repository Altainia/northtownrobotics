#include <iostream>
#include <sstream>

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
	fixture.media.upsert_media_item({.year = 2026, .album = "live-robot", .caption = "", .asset_key = "robot.pits", .ordinal = 1});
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
	fixture.media.upsert_media_item({.year = 2026, .album = "live-robot", .caption = "", .asset_key = "robot.pits", .ordinal = 1});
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
	  {.year = 2026, .album = "drafted-slug", .caption = "", .asset_key = "robot.waiting", .ordinal = 1});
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
