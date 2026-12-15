#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "admin_test_fixture.hpp"
#include "legacy_albums.hpp"
#include "admin/admin_routes.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_publish.hpp"
#include "admin/history_view.hpp"
#include "admin/media_worklist.hpp"
#include "admin/page_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin/sponsor_editor.hpp"
#include "media/image_source.hpp"
#include "admin/revocation.hpp"
#include "auth/capability.hpp"
#include "toast_capture.hpp"

// Publish (drafts spec §3): media, then content, then albums, then the draft
// deleted — and the undo of each step when the next one fails. The anti-goals
// are the reason for the order: nothing a drafter made reaches a visitor
// before someone with publish rights publishes it, and a published page never
// names a key the image list does not hold.

namespace
{
	long long add_text_section(editor_fixture& fx, long long page_id, int ordinal, const std::string& heading)
	{
		section_entry s;
		s.page_id = page_id;
		s.ordinal = ordinal;
		s.type    = "text";
		s.heading = heading;
		s.body    = "Body of " + heading;
		return fx.content.add_section(s);
	}

	long long add_gallery_section(editor_fixture& fx, long long page_id, int ordinal, const std::string& album)
	{
		section_entry s;
		s.page_id   = page_id;
		s.ordinal   = ordinal;
		s.type      = "gallery";
		s.heading   = "Photos";
		s.asset_key = album;
		return fx.content.add_section(s);
	}

	long long make_drafter(editor_fixture& fx, const std::string& display_name = "Ava Quill")
	{
		const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
		REQUIRE(granter.has_value());
		const auto created = fx.users.create_user("drafter", display_name, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), created->user_id, true));
		return created->user_id;
	}

	void sign_in(editor_fixture& fx, long long user_id)
	{
		REQUIRE(sign_in_for_test(fx.users, user_id, fx.session));
	}

	admin::page_snapshot live_of(editor_fixture& fx, long long page_id)
	{
		return admin::page_snapshot{*fx.content.find_page_by_id(page_id), fx.content.load_sections(page_id)};
	}

	void save_draft(editor_fixture& fx, long long page_id, const admin::page_snapshot& snap, long long by,
	                std::vector<admin::placement> placements = {}, std::vector<admin::album_change> albums = {})
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		payload.placements    = std::move(placements);
		// The old form's changes, as an old draft reads.
		payload.album_states = test_support::legacy_states(fx, albums, payload.placements);
		const auto existing  = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page_id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by,
		                       0) == admin::draft_save::saved);
	}

	media::tray_photo put_in_tray(editor_fixture& fx, const std::string& key, const std::string& file)
	{
		std::filesystem::create_directories(fx.media_root / "tray");
		{
			std::ofstream out{fx.media_root / "tray" / file, std::ios::binary};
			out << "bytes of " << file;
		}
		media::tray_photo p;
		p.key         = key;
		p.file        = file;
		p.uploaded_by = 1;
		p.uploaded_at = Wt::WDateTime::currentDateTime();
		p.width       = 64;
		p.height      = 48;
		p.id          = fx.tray.add(p);
		REQUIRE(p.id > 0);
		return p;
	}

	// One listed image, "robot.hero", so album and alt-text changes have
	// something real to name.
	void seed_listed_image(editor_fixture& fx)
	{
		fx.write_media_file("img/robot-hero.png");
		media::manifest_document doc;
		doc.assets.push_back(
		  asset_entry{.id = 0, .key = "robot.hero", .path = "img/robot-hero.png", .width = 0, .height = 0});
		// Migrated: a publish writes each place's words.
		REQUIRE(fx.seed_manifest(doc).ok);
	}

	const asset_entry* listed(const media::loaded_manifest& loaded, const std::string& key)
	{
		for(const auto& a: loaded.document.assets)
		{
			if(a.key == key)
			{
				return &a;
			}
		}
		return nullptr;
	}

	// A drafter's draft of FRC placing a tray photo in its one section.
	struct tray_draft
	{
		long long         page{0};
		long long         section{0};
		long long         drafter{0};
		long long         coach{0};
		media::tray_photo photo;
	};

	tray_draft make_tray_draft(editor_fixture& fx)
	{
		tray_draft t;
		t.page    = fx.add_page("frc", true);
		t.section = add_text_section(fx, t.page, 1, "Our robot");
		t.drafter = make_drafter(fx);
		t.coach   = fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
		t.photo   = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");

		auto snap                       = live_of(fx, t.page);
		snap.page.title                 = "FRC, drafted";
		snap.sections.front().asset_key = t.photo.key;
		save_draft(fx, t.page, snap, t.drafter,
		           {admin::placement{.where     = "section:" + std::to_string(t.section),
		                             .key       = t.photo.key,
		                             .alt_text  = "Students at the pit",
		                             .credit    = "Ava",
		                             .caption   = {},
		                             .from_tray = true}});
		sign_in(fx, t.coach);
		return t;
	}
} // namespace

TEST_CASE("publish lists the tray photo before the content names it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-order"};
	const auto                  t = make_tray_draft(fx);

	bool       listed_first = false;
	bool       content_ran  = false;
	auto       ctx          = fx.context();
	const auto result       = admin::publish_page_draft(ctx, t.page,
	                                                    {.during_content =
	                                                       [&] {
                                                     content_ran = true;
                                                     // The content naming the key is being written: the image list
                                                     // already holds it, and the site's own store has scanned it in.
                                                     const auto asset = fx.media.find_asset(t.photo.key);
                                                     listed_first =
                                                       asset.has_value() && asset->path == "img/" + t.photo.file;
                                                   },
	                                                     .before_albums = {}});

	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(content_ran);
	CHECK(listed_first);

	const auto live = live_of(fx, t.page);
	CHECK(live.page.title == "FRC, drafted");
	REQUIRE(live.sections.size() == 1);
	CHECK(live.sections.front().asset_key == t.photo.key);

	const auto        manifest = fx.manifest.load();
	const auto* const entry    = listed(manifest, t.photo.key);
	REQUIRE(entry != nullptr);
	// Listed with no words of its own: they are its place's.
	const auto place = fx.media.find_place({.kind = media::place_kind::section, .id = t.section});
	REQUIRE(place.has_value());
	CHECK(place->image_key == t.photo.key);
	CHECK(place->words.alt_text == "Students at the pit");
	CHECK(place->words.credit == "Ava");
	// Out of the tray: its row and its file.
	CHECK_FALSE(fx.tray.find_by_key(t.photo.key).has_value());
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "tray" / t.photo.file));
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, t.page).has_value());
}

TEST_CASE("a content failure unlists the tray photo, keeps the draft, changes nothing public")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-content-fails"};
	const auto                  t      = make_tray_draft(fx);
	const auto                  before = fx.drafts.find(admin::entity_kind::page, t.page);

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(
	  ctx, t.page, {.during_content = [] { throw std::runtime_error{"database is locked"}; }, .before_albums = {}});

	CHECK(result.outcome == admin::publish_outcome::content_failed);
	CHECK_FALSE(result.message.empty());

	// Nothing public: the page as it was, no history, no listed photo.
	const auto live = live_of(fx, t.page);
	CHECK(live.page.title == "Title frc");
	CHECK(live.sections.front().asset_key.empty());
	// History is recorded before the content step (as a revert does), so the
	// failed write leaves one entry — holding the live state, so reverting to
	// it changes nothing.
	const auto history = fx.revisions.history_for(admin::entity_kind::page, t.page);
	REQUIRE(history.size() == 1);
	CHECK(history.front().snapshot_json == admin::to_json(live));
	CHECK(listed(fx.manifest.load(), t.photo.key) == nullptr);
	CHECK_FALSE(fx.media.find_asset(t.photo.key).has_value());
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "img" / t.photo.file));

	// Back in the tray, row and file, and the draft untouched.
	CHECK(fx.tray.find_by_key(t.photo.key).has_value());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / t.photo.file));
	const auto after = fx.drafts.find(admin::entity_kind::page, t.page);
	REQUIRE(after.has_value());
	CHECK(after->version == before->version);
	CHECK(after->payload.snapshot_json == before->payload.snapshot_json);
	CHECK(after->payload.placements == before->payload.placements);
}

TEST_CASE("a manifest that cannot be read publishes nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-unreadable"};
	const auto                  t = make_tray_draft(fx);
	{
		std::ofstream out{fx.manifest.manifest_path()};
		out << "{ not json";
	}

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, t.page);

	CHECK(result.outcome == admin::publish_outcome::media_failed);
	CHECK(result.message.find("could not be read") != std::string::npos);
	CHECK(live_of(fx, t.page).page.title == "Title frc");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, t.page).empty());
	CHECK(fx.drafts.find(admin::entity_kind::page, t.page).has_value());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / t.photo.file));
	CHECK(fx.tray.find_by_key(t.photo.key).has_value());
}

TEST_CASE("an album step failure leaves the content live and the draft holding only album changes")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-albums-fail"};
	seed_listed_image(fx);
	const auto coach = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page  = fx.add_page("media", true);
	add_gallery_section(fx, page, 1, "2025");

	auto snap       = live_of(fx, page);
	snap.page.title = "Media, drafted";
	const std::vector<admin::album_change> albums{
	  admin::album_change{.album = "2025", .key = "robot.hero", .add = true, .caption = "At the regional"}};
	const std::vector<admin::placement> words{
	  admin::placement{.where = "album:2025", .key = "robot.hero", .alt_text = "Rex at the regional"}};
	save_draft(fx, page, snap, coach, words, albums);

	auto ctx = fx.context();
	SECTION("the step throws")
	{
		const auto result = admin::publish_page_draft(
		  ctx, page, {.during_content = {}, .before_albums = [] { throw std::runtime_error{"disk full"}; }});

		CHECK(result.outcome == admin::publish_outcome::albums_failed);
		CHECK(result.message.find("gallery") != std::string::npos);
		// The content is live.
		CHECK(live_of(fx, page).page.title == "Media, drafted");
		CHECK(live_of(fx, page).page.published);
		// No album entry was written.
		CHECK(fx.manifest.load().document.media_items.empty());
		// The draft is kept, holding the live page and the album change only.
		const auto draft = fx.drafts.find(admin::entity_kind::page, page);
		REQUIRE(draft.has_value());
		REQUIRE(draft->payload.album_states.size() == 1);
		CHECK(draft->payload.album_states.front().album == "2025");
		REQUIRE(draft->payload.album_states.front().photos.size() == 1);
		CHECK(draft->payload.album_states.front().photos.front().words.alt_text == "Rex at the regional");
		const auto kept = admin::page_from_json(draft->payload.snapshot_json);
		REQUIRE(kept.has_value());
		CHECK(kept->page.title == "Media, drafted");

		// Publish again: only the gallery changes, and the draft goes.
		const auto again = admin::publish_page_draft(ctx, page);
		CHECK(again.outcome == admin::publish_outcome::published);
		const auto items = fx.manifest.load().document.media_items;
		REQUIRE(items.size() == 1);
		CHECK(items.front().album == "2025");
		CHECK(items.front().caption == "At the regional");
		CHECK(items.front().words.alt_text == "Rex at the regional");
		CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	}
	SECTION("the step succeeds, and a removal takes the photo out of the album")
	{
		REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
		REQUIRE(fx.manifest.load().document.media_items.size() == 1);

		save_draft(fx, page, live_of(fx, page), coach, {},
		           {admin::album_change{.album = "2025", .key = "robot.hero", .add = false, .caption = {}}});
		REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
		CHECK(fx.manifest.load().document.media_items.empty());
		// The image itself stays listed.
		CHECK(listed(fx.manifest.load(), "robot.hero") != nullptr);
	}
}

TEST_CASE("history records 'Published Ava Quill's draft: changed title' when the author is not the publisher, and "
          "'Changed title' when they are")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-history"};
	const auto                  page    = fx.add_page("frc", true);
	const auto                  drafter = make_drafter(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;

	auto snap       = live_of(fx, page);
	snap.page.title = "Ava's title";
	save_draft(fx, page, snap, drafter);
	sign_in(fx, coach);
	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);

	snap.page.title = "Coach's title";
	save_draft(fx, page, snap, coach);
	const auto own = admin::publish_page_draft(ctx, page);
	REQUIRE(own.outcome == admin::publish_outcome::published);
	CHECK(own.summary == "Changed title");

	const auto history = fx.revisions.history_for(admin::entity_kind::page, page);
	REQUIRE(history.size() == 2);
	std::vector<std::string> summaries;
	for(const auto& r: history)
	{
		summaries.push_back(r.summary);
	}
	CHECK(std::ranges::find(summaries, "Published Ava Quill's draft: changed title") != summaries.end());
	CHECK(std::ranges::find(summaries, "Changed title") != summaries.end());
	// A revision holds what the page WAS, so reverting to it undoes the publish.
	for(const auto& r: history)
	{
		if(r.summary.starts_with("Published Ava"))
		{
			CHECK(r.snapshot_json.find("Title frc") != std::string::npos);
		}
	}
}

TEST_CASE("a drafter's forged publish is refused with the access sentence and writes nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-forged"};
	const auto                  t = make_tray_draft(fx);
	sign_in(fx, t.drafter);

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, t.page);

	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == admin::access_changed_message("published", "publish this site's content"));
	CHECK(live_of(fx, t.page).page.title == "Title frc");
	CHECK(fx.drafts.find(admin::entity_kind::page, t.page).has_value());
	CHECK(listed(fx.manifest.load(), t.photo.key) == nullptr);
	CHECK(std::filesystem::exists(fx.media_root / "tray" / t.photo.file));
	CHECK(fx.revisions.history_for(admin::entity_kind::page, t.page).empty());

	// Nor may a drafter take a page off the site.
	CHECK_FALSE(admin::unpublish_page(ctx, t.page));
	CHECK(fx.content.find_page_by_id(t.page)->published);
}

TEST_CASE("publishing deletes the draft and sets published")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-new-page"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("new-page", false);

	auto snap           = live_of(fx, page);
	snap.page.slug      = "outreach";
	snap.page.title     = "Outreach";
	snap.page.nav_label = "Outreach";
	section_entry added;
	added.id      = -1;
	added.ordinal = 1;
	added.type    = "text";
	added.heading = "What we do";
	snap.sections.push_back(added);
	save_draft(fx, page, snap, fx.session.user_id);

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary == "Published the new page 'outreach'");

	const auto live = live_of(fx, page);
	CHECK(live.page.published);
	CHECK(live.page.slug == "outreach");
	REQUIRE(live.sections.size() == 1);
	CHECK(live.sections.front().id > 0);
	CHECK(live.sections.front().heading == "What we do");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
}

TEST_CASE("publish writes every field but the page's place in the menu")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-keeps-order"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto home = fx.add_page("home", true);
	const auto page = fx.add_page("frc", true);
	REQUIRE(fx.content.reorder_pages({home, page}));

	// A draft written before drafts stopped carrying the order.
	auto snap           = live_of(fx, page);
	snap.page.title     = "FRC, drafted";
	snap.page.nav_order = 9;
	save_draft(fx, page, snap, fx.session.user_id);

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary.find("nav order") == std::string::npos);
	CHECK(fx.content.find_page_by_id(page)->title == "FRC, drafted");
	CHECK(fx.content.find_page_by_id(page)->nav_order == 2);
}

TEST_CASE("publish updates the page's own sections, inserts new ones, deletes removed ones, and never touches "
          "another page's section")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-sections"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto frc     = fx.add_page("frc", true);
	const auto alumni  = fx.add_page("alumni", true);
	const auto kept    = add_text_section(fx, frc, 1, "Kept");
	const auto removed = add_text_section(fx, frc, 2, "Removed");
	const auto theirs  = add_text_section(fx, alumni, 1, "Alumni's own");

	auto snap = live_of(fx, frc);
	snap.sections.erase(snap.sections.begin() + 1);
	snap.sections.front().heading = "Kept, edited";
	// A crafted (or stale) draft naming another page's section.
	section_entry foreign = fx.content.load_sections(alumni).front();
	foreign.heading       = "Hijacked";
	foreign.ordinal       = 2;
	snap.sections.push_back(foreign);
	section_entry added;
	added.id      = -1;
	added.ordinal = 3;
	added.type    = "text";
	added.heading = "Added";
	snap.sections.push_back(added);
	save_draft(fx, frc, snap, fx.session.user_id);

	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, frc).outcome == admin::publish_outcome::published);

	const auto sections = fx.content.load_sections(frc);
	REQUIRE(sections.size() == 2);
	CHECK(sections[0].id == kept);
	CHECK(sections[0].heading == "Kept, edited");
	CHECK(sections[1].heading == "Added");
	CHECK(sections[1].id != removed);
	CHECK(std::ranges::none_of(sections, [&](const section_entry& s) { return s.id == theirs || s.id == removed; }));

	const auto other = fx.content.load_sections(alumni);
	REQUIRE(other.size() == 1);
	CHECK(other.front().id == theirs);
	CHECK(other.front().heading == "Alumni's own");
	CHECK(other.front().page_id == alumni);
}

TEST_CASE("publish re-checks the page's slug and title and writes nothing when one would break the page")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-fields"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto frc = fx.add_page("frc", true);
	fx.add_page("ftc", true);
	auto ctx = fx.context();

	const auto refused_with = [&](const std::string& slug, const std::string& title, const std::string& words) {
		auto snap       = live_of(fx, frc);
		snap.page.slug  = slug;
		snap.page.title = title;
		save_draft(fx, frc, snap, fx.session.user_id);
		const auto result = admin::publish_page_draft(ctx, frc);
		CHECK(result.outcome == admin::publish_outcome::refused);
		CHECK(result.message.find(words) != std::string::npos);
		CHECK(fx.content.find_page_by_id(frc)->slug == "frc");
		CHECK(fx.drafts.find(admin::entity_kind::page, frc).has_value());
	};
	refused_with("admin", "FRC", "reserved");
	refused_with("ftc", "FRC", "another page already uses");
	refused_with("", "FRC", "needs a slug");
	refused_with("Bad Slug", "FRC", "lowercase letters");
	refused_with("frc", "", "needs a title");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, frc).empty());
}

TEST_CASE("unpublish keeps the draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-unpublish"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	auto       snap = live_of(fx, page);
	snap.page.title = "Drafted";
	save_draft(fx, page, snap, fx.session.user_id);

	auto ctx = fx.context();
	REQUIRE(admin::unpublish_page(ctx, page));
	CHECK_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());

	const auto history = fx.revisions.history_for(admin::entity_kind::page, page);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Unpublished the page 'frc'");

	// Not live any more: a second press changes nothing.
	CHECK_FALSE(admin::unpublish_page(ctx, page));
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).size() == 1);
}

TEST_CASE("describe_publish lists NEEDS-INPUT fields and other pages showing a changed album")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-describe"};
	seed_listed_image(fx);
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page  = fx.add_page("frc", true);
	const auto media = fx.add_page("media", true);
	const auto off   = fx.add_page("hidden", false);
	add_text_section(fx, page, 1, "First");
	add_text_section(fx, page, 2, "Second");
	add_gallery_section(fx, page, 3, "2025");
	add_gallery_section(fx, media, 1, "2025");
	add_gallery_section(fx, off, 1, "2025");
	const auto photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");

	auto snap                     = live_of(fx, page);
	snap.page.title               = "NEEDS-INPUT: the page's name";
	snap.sections.at(1).body      = "NEEDS-INPUT: what we did this year";
	snap.sections.at(0).asset_key = photo.key;
	save_draft(fx, page, snap, fx.session.user_id,
	           {admin::placement{.where     = "section:" + std::to_string(snap.sections.at(0).id),
	                             .key       = photo.key,
	                             .alt_text  = "Alt",
	                             .credit    = {},
	                             .caption   = {},
	                             .from_tray = true}},
	           {admin::album_change{.album = "2025", .key = "robot.hero", .add = true, .caption = {}}});

	auto       ctx     = fx.context();
	const auto preview = admin::describe_publish(ctx, page);
	// The draft changes an album too, which History names as the gallery.
	CHECK(preview.summary == "Changed title, section content and gallery");
	CHECK(std::ranges::find(preview.needs_input, "Title: the page will not be found") != preview.needs_input.end());
	CHECK(std::ranges::find(preview.needs_input, "Section 2 body: hidden from visitors") !=
	      preview.needs_input.end());
	CHECK(preview.needs_input.size() == 2);
	// Media shows album 2025 too and is live; the page being published and a
	// page not on the site are not named.
	CHECK(preview.other_pages_with_album == std::vector<std::string>{"Title media"});
	CHECK(preview.tray_photos == std::vector<admin::publish_preview::new_photo>{{photo.file, "Alt"}});
}

// ── Fix round 1 ──────────────────────────────────────────────────────────────

TEST_CASE("a History record failure publishes nothing and returns the tray photo")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-record-fails"};
	const auto                  t = make_tray_draft(fx);

	auto       ctx = fx.context();
	const auto result =
	  admin::publish_page_draft(ctx, t.page, {.during_content = {}, .before_albums = {}, .before_record = [] {
		                                          throw std::runtime_error{"database is locked"};
	                                          }});

	CHECK(result.outcome == admin::publish_outcome::content_failed);
	CHECK(live_of(fx, t.page).page.title == "Title frc");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, t.page).empty());
	CHECK(listed(fx.manifest.load(), t.photo.key) == nullptr);
	CHECK(std::filesystem::exists(fx.media_root / "tray" / t.photo.file));
	CHECK(fx.tray.find_by_key(t.photo.key).has_value());
	CHECK(fx.drafts.find(admin::entity_kind::page, t.page).has_value());
}

TEST_CASE("a page off the site published from a draft says it goes back on, then what changed")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-summary-off-site"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	auto       ctx  = fx.context();
	REQUIRE(admin::unpublish_page(ctx, page));

	auto snap       = live_of(fx, page);
	snap.page.title = "FRC, retitled";
	save_draft(fx, page, snap, fx.session.user_id);
	CHECK(admin::describe_publish(ctx, page).summary == "Published the page 'frc': changed title");
	const auto result = admin::publish_page_draft(ctx, page);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary == "Published the page 'frc': changed title");

	// Live, a draft whose only change is an album: the gallery, not "no changes".
	save_draft(fx, page, live_of(fx, page), fx.session.user_id, {},
	           {admin::album_change{.album = "2025", .key = "robot.hero", .add = false}});
	CHECK(admin::describe_publish(ctx, page).summary == "Changed gallery");
}

TEST_CASE("a page taken off the site with no draft publishes again as it stands")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-republish"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	add_text_section(fx, page, 1, "Kept");
	auto ctx = fx.context();
	REQUIRE(admin::unpublish_page(ctx, page));
	REQUIRE_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());

	CHECK(admin::describe_publish(ctx, page).summary == "Published the page 'frc'");
	const auto result = admin::publish_page_draft(ctx, page);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary == "Published the page 'frc'");
	CHECK(fx.content.find_page_by_id(page)->published);
	CHECK(fx.content.load_sections(page).size() == 1);
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).size() == 2);

	// Live and draftless: nothing to publish.
	CHECK(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::refused);
}

TEST_CASE("a draft saved again while a publish runs is kept, and the result says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-saved-meanwhile"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("frc", true);
	auto                        snap = live_of(fx, page);
	snap.page.title                  = "Published title";
	save_draft(fx, page, snap, me);

	auto ctx = fx.context();
	SECTION("before the discard")
	{
		const auto result = admin::publish_page_draft(
		  ctx, page, {.during_content = {}, .before_albums = {}, .before_record = {}, .before_discard = [&] {
			              auto newer       = live_of(fx, page);
			              newer.page.title = "Newer title";
			              save_draft(fx, page, newer, me);
		              }});
		CHECK(result.outcome == admin::publish_outcome::published);
		CHECK(result.message.find("their newer draft is still here") != std::string::npos);
		// Kept in place beside the toast: there is still a draft to review.
		CHECK(result.note ==
		      "Someone saved the draft again while it was publishing; their newer draft is still here.");
		CHECK(result.message == "Published. " + result.note);
		CHECK(live_of(fx, page).page.title == "Published title");
		const auto kept = fx.drafts.find(admin::entity_kind::page, page);
		REQUIRE(kept.has_value());
		CHECK(admin::page_from_json(kept->payload.snapshot_json)->page.title == "Newer title");
	}
	SECTION("before a failing album step")
	{
		fx.write_media_file("img/robot-hero.png");
		media::manifest_document doc;
		doc.assets.push_back(
		  asset_entry{.id = 0, .key = "robot.hero", .path = "img/robot-hero.png", .width = 0, .height = 0});
		REQUIRE(fx.seed_manifest(doc).ok);
		save_draft(fx, page, snap, me,
		           {admin::placement{.where = "album:2025", .key = "robot.hero", .alt_text = "The robot"}},
		           {admin::album_change{.album = "2025", .key = "robot.hero", .add = true, .caption = {}}});
		const auto result = admin::publish_page_draft(ctx, page,
		                                              {.during_content = {},
		                                               .before_albums =
		                                                 [&] {
			                                                 auto newer       = live_of(fx, page);
			                                                 newer.page.title = "Newer title";
			                                                 save_draft(fx, page, newer, me);
			                                                 throw std::runtime_error{"disk full"};
		                                                 },
		                                               .before_record  = {},
		                                               .before_discard = {}});
		CHECK(result.outcome == admin::publish_outcome::albums_failed);
		CHECK(result.message.find("their newer draft is still here") != std::string::npos);
		CHECK(result.message.find("The draft now holds only the gallery change") == std::string::npos);
		const auto kept = fx.drafts.find(admin::entity_kind::page, page);
		REQUIRE(kept.has_value());
		CHECK(admin::page_from_json(kept->payload.snapshot_json)->page.title == "Newer title");
		CHECK(kept->payload.album_states.empty());
	}
}

TEST_CASE("a section's words are written to its place on publish, and not when the content step fails")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-place-words"};
	seed_listed_image(fx);
	const auto me                   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page                 = fx.add_page("frc", true);
	const auto section              = add_text_section(fx, page, 1, "Robot");
	auto       snap                 = live_of(fx, page);
	snap.sections.front().asset_key = "robot.hero";
	save_draft(fx, page, snap, me,
	           {admin::placement{.where     = "section:" + std::to_string(section),
	                             .key       = "robot.hero",
	                             .alt_text  = "The robot lifting a cone",
	                             .credit    = {},
	                             .caption   = {},
	                             .from_tray = false}});
	auto                   ctx = fx.context();
	const media::place_key place{.kind = media::place_kind::section, .id = section};

	SECTION("a content failure writes no words")
	{
		const auto result = admin::publish_page_draft(
		  ctx, page, {.during_content = [] { throw std::runtime_error{"locked"}; }, .before_albums = {}});
		CHECK(result.outcome == admin::publish_outcome::content_failed);
		CHECK_FALSE(fx.media.find_place(place).has_value());
	}
	SECTION("a publish writes them to the place, never to the image")
	{
		REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
		const auto written = fx.media.find_place(place);
		REQUIRE(written.has_value());
		CHECK(written->image_key == "robot.hero");
		CHECK(written->words.alt_text == "The robot lifting a cone");
	}
}

TEST_CASE("a tray photo an earlier publish already listed is skipped, with only its place's words written")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-already-listed"};
	const auto                  me = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	// Listed by another draft's publish: in the image list, out of the tray.
	fx.write_media_file("img/2026-12-01-1.jpg");
	media::manifest_document doc;
	doc.assets.push_back(
	  asset_entry{.id = 0, .key = "photo.2026-12-01-1", .path = "img/2026-12-01-1.jpg", .width = 0, .height = 0});
	REQUIRE(fx.seed_manifest(doc).ok);
	const auto page                 = fx.add_page("frc", true);
	const auto section              = add_text_section(fx, page, 1, "Robot");
	auto       snap                 = live_of(fx, page);
	snap.sections.front().asset_key = "photo.2026-12-01-1";
	save_draft(fx, page, snap, me,
	           {admin::placement{.where     = "section:" + std::to_string(section),
	                             .key       = "photo.2026-12-01-1",
	                             .alt_text  = "Second draft's words",
	                             .credit    = {},
	                             .caption   = {},
	                             .from_tray = true}});
	auto ctx = fx.context();

	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	const auto        manifest = fx.manifest.load();
	const auto* const entry    = listed(manifest, "photo.2026-12-01-1");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/2026-12-01-1.jpg");
	CHECK(manifest.document.assets.size() == 1);
	CHECK(fx.media.find_place({.kind = media::place_kind::section, .id = section})->words.alt_text ==
	      "Second draft's words");
}

TEST_CASE("when a second tray photo cannot be listed, the first is put back in the tray")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-second-fails"};
	const auto                  me     = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page   = fx.add_page("frc", true);
	const auto                  one    = add_text_section(fx, page, 1, "One");
	const auto                  two    = add_text_section(fx, page, 2, "Two");
	const auto                  first  = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	const auto                  second = put_in_tray(fx, "photo.2026-12-01-2", "2026-12-01-2.jpg");
	// Something already sits where the second would go.
	fx.write_media_file("img/2026-12-01-2.jpg");

	auto snap                     = live_of(fx, page);
	snap.sections.at(0).asset_key = first.key;
	snap.sections.at(1).asset_key = second.key;
	const auto place              = [](long long id, const std::string& key) {
    return admin::placement{.where     = "section:" + std::to_string(id),
		                                     .key       = key,
		                                     .alt_text  = "Alt",
		                                     .credit    = {},
		                                     .caption   = {},
		                                     .from_tray = true};
	};
	save_draft(fx, page, snap, me, {place(one, first.key), place(two, second.key)});

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::media_failed);
	const auto manifest = fx.manifest.load();
	CHECK(listed(manifest, first.key) == nullptr);
	CHECK(std::filesystem::exists(fx.media_root / "tray" / first.file));
	CHECK_FALSE(std::filesystem::exists(fx.media_root / "img" / first.file));
	CHECK(std::filesystem::exists(fx.media_root / "tray" / second.file));
	CHECK(live_of(fx, page).sections.at(0).asset_key.empty());
}

TEST_CASE("publish refuses a tray photo with no description, and an album add of an unlisted image")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-plan-refusals"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("frc", true);
	add_text_section(fx, page, 1, "One");
	const auto photo = put_in_tray(fx, "photo.2026-12-01-1", "2026-12-01-1.jpg");
	auto       ctx   = fx.context();

	// The tray photo typed into the section, with no placement describing it.
	auto snap                       = live_of(fx, page);
	snap.sections.front().asset_key = photo.key;
	save_draft(fx, page, snap, me);
	auto result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message ==
	      "Nothing was published: Section 1's image photo.2026-12-01-1 has no description. Describe this image, or "
	      "tick Decorative.");

	// An album gaining a listed photo with no words for the album.
	REQUIRE(fx.seed_described({"listed.photo"}, {}).ok);
	save_draft(fx, page, live_of(fx, page), me, {},
	           {admin::album_change{.album = "2025", .key = "listed.photo", .add = true, .caption = {}}});
	result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "Nothing was published: \u201clisted.photo\u201d has no description. Describe this "
	                        "photo, or tick Decorative.");

	CHECK(live_of(fx, page).sections.front().asset_key.empty());
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));

	// An album gaining an image nothing lists: left out of the album, never
	// a refusal (an image deleted after the copy chose it).
	save_draft(fx, page, live_of(fx, page), me,
	           {admin::placement{.where = "album:2025", .key = "nowhere.image", .alt_text = "Nowhere"}},
	           {admin::album_change{.album = "2025", .key = "nowhere.image", .add = true, .caption = {}}});
	result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::published);
	CHECK_FALSE(std::ranges::any_of(fx.manifest.load().document.media_items,
	                                [](const media_item_entry& item) { return item.asset_key == "nowhere.image"; }));
}

TEST_CASE("describe_publish names an image key the draft brings in that the image list does not hold")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-not-listed"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("frc", true);
	add_text_section(fx, page, 1, "Old");
	{
		auto s      = fx.content.load_sections(page).front();
		s.asset_key = "e2e-already-missing";
		REQUIRE(fx.content.update_section(s));
	}
	add_text_section(fx, page, 2, "New");

	auto snap                     = live_of(fx, page);
	snap.sections.at(1).asset_key = "e2e-new-missing";
	const auto described_here     = [](const section_entry& s) {
    return admin::placement{.where = "section:" + std::to_string(s.id), .key = s.asset_key, .alt_text = "Words"};
	};
	save_draft(fx, page, snap, me, {described_here(snap.sections.at(0)), described_here(snap.sections.at(1))});

	auto       ctx     = fx.context();
	const auto preview = admin::describe_publish(ctx, page);
	CHECK(preview.not_listed ==
	      std::vector<std::string>{
	        "Not in the image list yet: e2e-new-missing — the section shows nothing until it is added."});
	// Still publishable.
	CHECK(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
}

// ── Fix round 2 ──────────────────────────────────────────────────────────────

TEST_CASE("a draft saved after Publish described the page as it stands is not published unseen")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-expect-no-draft"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("frc", true);
	auto                        ctx  = fx.context();
	REQUIRE(admin::unpublish_page(ctx, page));

	// The question describes the page as it stands...
	REQUIRE(admin::describe_publish(ctx, page).summary == "Published the page 'frc'");
	// ...then someone saves a draft before the press.
	auto snap       = live_of(fx, page);
	snap.page.title = "Drafted meanwhile";
	save_draft(fx, page, snap, me + 100);

	const auto result = admin::publish_page_draft(ctx, page, {}, admin::expect_no_draft);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message ==
	      "Someone saved a draft of this page since you opened Publish, so nothing was published. Review it, then "
	      "publish again.");
	CHECK_FALSE(fx.content.find_page_by_id(page)->published);
	CHECK(fx.content.find_page_by_id(page)->title == "Title frc");
	CHECK(fx.drafts.find(admin::entity_kind::page, page).has_value());

	// With no draft there, the same press publishes.
	REQUIRE(fx.drafts.discard(admin::entity_kind::page, page));
	CHECK(admin::publish_page_draft(ctx, page, {}, admin::expect_no_draft).outcome ==
	      admin::publish_outcome::published);
}

TEST_CASE("a failed republish with no draft does not claim a draft is kept")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-from-live-fails"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	auto       ctx  = fx.context();
	REQUIRE(admin::unpublish_page(ctx, page));

	const auto result = admin::publish_page_draft(
	  ctx, page, {.during_content = [] { throw std::runtime_error{"locked"}; }, .before_albums = {}});
	CHECK(result.outcome == admin::publish_outcome::content_failed);
	CHECK(result.message.find("draft") == std::string::npos);
	CHECK(result.message.find("nothing changed on the site") != std::string::npos);
	CHECK_FALSE(fx.content.find_page_by_id(page)->published);
}

// ── Robots ────────────────────────────────────────────────────────────────

namespace
{
	long long add_robot(editor_fixture& fx, const std::string& slug, bool published = true)
	{
		robot_entry r;
		r.year      = 2025;
		r.name      = "Rex";
		r.slug      = slug;
		r.season    = "Reefscape";
		r.published = published;
		return fx.content.add_robot(r);
	}

	void save_robot_draft(editor_fixture& fx, const robot_entry& snap, long long by,
	                      std::vector<admin::placement>    placements = {},
	                      std::vector<admin::album_change> albums     = {})
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		payload.placements    = std::move(placements);
		// The old form's changes, as an old draft reads.
		payload.album_states = test_support::legacy_states(fx, albums, payload.placements);
		const auto existing  = fx.drafts.find(admin::entity_kind::robot, snap.id);
		REQUIRE(fx.drafts.save(admin::entity_kind::robot, snap.id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by,
		                       0) == admin::draft_save::saved);
	}

	// "robot.hero" listed, with one photo of it in each named album.
	void seed_albums(editor_fixture& fx, const std::vector<std::string>& albums)
	{
		fx.write_media_file("img/robot-hero.png");
		media::manifest_document doc;
		doc.assets.push_back(
		  asset_entry{.id = 0, .key = "robot.hero", .path = "img/robot-hero.png", .width = 0, .height = 0});
		int ordinal = 0;
		for(const auto& album: albums)
		{
			doc.media_items.push_back(media_item_entry{.id        = 0,
			                                           .year      = 2025,
			                                           .album     = album,
			                                           .caption   = "In " + album,
			                                           .asset_key = "robot.hero",
			                                           .ordinal   = ++ordinal});
		}
		REQUIRE(fx.seed_manifest(doc).ok);
	}

	std::vector<std::string> album_keys(editor_fixture& fx, const std::string& album)
	{
		std::vector<std::string> keys;
		for(const auto& item: fx.manifest.load().document.media_items)
		{
			if(item.album == album)
			{
				keys.push_back(item.asset_key);
			}
		}
		return keys;
	}
} // namespace

TEST_CASE("publish_robot_draft writes the robot and records History")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-publish"};
	const auto                  robot   = add_robot(fx, "rex");
	const auto                  drafter = make_drafter(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	const auto photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");

	auto snap           = *fx.content.find_robot_by_id(robot);
	snap.description    = "Rex lifts.";
	snap.hero_asset_key = photo.key;
	save_robot_draft(fx, snap, drafter,
	                 {admin::placement{.where     = "robot-hero",
	                                   .key       = photo.key,
	                                   .alt_text  = "Rex at the pit",
	                                   .credit    = "Ava",
	                                   .caption   = {},
	                                   .from_tray = true}});
	sign_in(fx, coach);
	auto       ctx     = fx.context();
	const auto version = fx.drafts.find(admin::entity_kind::robot, robot)->version;

	const auto result = admin::publish_robot_draft(ctx, robot, {}, version);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.message == "Published. The robot's page on the site now shows this version.");
	CHECK(result.summary == "Published Ava Quill's draft: changed description and hero image");

	const auto live = fx.content.find_robot_by_id(robot);
	CHECK(live->description == "Rex lifts.");
	CHECK(live->hero_asset_key == photo.key);
	CHECK(live->published);
	// The tray photo is listed, and its words are written to its place.
	const auto loaded = fx.manifest.load();
	REQUIRE(listed(loaded, photo.key) != nullptr);
	CHECK(fx.media.find_place({.kind = media::place_kind::robot, .id = robot})->words.alt_text == "Rex at the pit");
	CHECK_FALSE(fx.tray.find_by_key(photo.key).has_value());

	const auto history = fx.revisions.history_for(admin::entity_kind::robot, robot);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == result.summary);
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
}

TEST_CASE("publish_robot_draft refuses a slug whose album already has photos and keeps the draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-publish-album-refused"};
	seed_albums(fx, {"rex", "taken"});
	const auto robot = add_robot(fx, "rex");
	const auto coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);

	auto snap = *fx.content.find_robot_by_id(robot);
	snap.slug = "taken";
	snap.name = "Rex II";
	save_robot_draft(fx, snap, coach);
	auto ctx = fx.context();

	const auto result = admin::publish_robot_draft(ctx, robot);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message.starts_with("The draft was not published. Photos are already filed under 'taken'"));
	// Media moves no photo between albums any more: only a slug is offered.
	CHECK(result.message.find("on Media") == std::string::npos);
	// Not half-applied: the robot, both albums, History and the draft as
	// they were.
	const auto live = fx.content.find_robot_by_id(robot);
	CHECK(live->slug == "rex");
	CHECK(live->name == "Rex");
	CHECK(album_keys(fx, "rex").size() == 1);
	CHECK(album_keys(fx, "taken").size() == 1);
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, robot).empty());
	CHECK(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
}

TEST_CASE("publish_robot_draft moves the album on a slug change, then applies the draft's album changes")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-publish-album-move"};
	seed_albums(fx, {"rex"});
	const auto robot = add_robot(fx, "rex");
	const auto coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	const auto photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");

	// The draft renames the robot and adds a photo: its album state names
	// the draft's slug, over the live album the editor showed (the old
	// slug's photos).
	auto snap = *fx.content.find_robot_by_id(robot);
	snap.slug = "rex-2025";
	{
		const admin::album_photo live{.key = "robot.hero", .caption = "In rex", .words = {}};
		admin::draft_payload     payload;
		payload.snapshot_json = admin::to_json(snap);
		payload.album_states  = {admin::album_state{
		   .album  = "rex-2025",
		   .base   = {live},
		   .photos = {live, {.key = photo.key, .caption = "Week one", .words = {.alt_text = "Rex on the field"}}}}};
		REQUIRE(fx.drafts.save(admin::entity_kind::robot, robot, payload, std::nullopt, coach, 0) ==
		        admin::draft_save::saved);
	}
	auto ctx = fx.context();

	const auto result = admin::publish_robot_draft(ctx, robot);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(fx.content.find_robot_by_id(robot)->slug == "rex-2025");
	// The old photo moved with the robot, and the new one joined it.
	CHECK(album_keys(fx, "rex").empty());
	CHECK(album_keys(fx, "rex-2025") == std::vector<std::string>{"robot.hero", photo.key});
}

TEST_CASE("publish_robot_draft refuses a stale expected_version")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-publish-stale"};
	const auto                  robot = add_robot(fx, "rex");
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto snap = *fx.content.find_robot_by_id(robot);
	snap.name = "Rex, asked about";
	save_robot_draft(fx, snap, coach);
	const auto asked = fx.drafts.find(admin::entity_kind::robot, robot)->version;
	// Saved again after the confirmation was drawn.
	snap.name = "Rex, saved since";
	save_robot_draft(fx, snap, coach);
	auto ctx = fx.context();

	const auto result = admin::publish_robot_draft(ctx, robot, {}, asked);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(fx.content.find_robot_by_id(robot)->name == "Rex");
	const auto kept = fx.drafts.find(admin::entity_kind::robot, robot);
	REQUIRE(kept.has_value());
	CHECK(admin::robot_from_json(kept->payload.snapshot_json)->name == "Rex, saved since");

	// A robot described as it stands (no draft) is not published once a draft exists.
	const auto none = admin::publish_robot_draft(ctx, robot, {}, admin::expect_no_draft);
	CHECK(none.outcome == admin::publish_outcome::refused);
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, robot).empty());
}

TEST_CASE("unpublish_robot takes it off, and a robot off the site with no draft publishes again as it stands")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-unpublish"};
	const auto                  robot = add_robot(fx, "rex");
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto ctx = fx.context();

	REQUIRE(admin::unpublish_robot(ctx, robot));
	CHECK_FALSE(fx.content.find_robot_by_id(robot)->published);
	CHECK_FALSE(fx.content.find_robot("rex").has_value());
	const auto history = fx.revisions.history_for(admin::entity_kind::robot, robot);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Unpublished the robot 'Rex'");
	// Already off: nothing to do.
	CHECK_FALSE(admin::unpublish_robot(ctx, robot));

	const auto again = admin::publish_robot_draft(ctx, robot, {}, admin::expect_no_draft);
	REQUIRE(again.outcome == admin::publish_outcome::published);
	CHECK(again.summary == "Published the robot 'Rex'");
	CHECK(fx.content.find_robot("rex").has_value());
}

TEST_CASE("a drafter may not unpublish or publish a robot")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-drafter-refused"};
	const auto                  robot   = add_robot(fx, "rex");
	const auto                  drafter = make_drafter(fx);
	auto                        snap    = *fx.content.find_robot_by_id(robot);
	snap.name                           = "Rex, drafted";
	save_robot_draft(fx, snap, drafter);
	sign_in(fx, drafter);
	auto ctx = fx.context();

	CHECK_FALSE(admin::unpublish_robot(ctx, robot));
	CHECK(admin::publish_robot_draft(ctx, robot).outcome == admin::publish_outcome::refused);
	CHECK(fx.content.find_robot_by_id(robot)->name == "Rex");
	CHECK(fx.content.find_robot_by_id(robot)->published);
}

TEST_CASE("describe_robot_publish says what a robot's publish will do")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-describe"};
	const auto                  robot = add_robot(fx, "rex", false);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	const auto photo    = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto       snap     = *fx.content.find_robot_by_id(robot);
	snap.awards         = "NEEDS-INPUT: the awards";
	snap.hero_asset_key = photo.key;
	save_robot_draft(fx, snap, coach,
	                 {admin::placement{.where     = "robot-hero",
	                                   .key       = photo.key,
	                                   .alt_text  = "Rex at the pit",
	                                   .credit    = "Ava",
	                                   .caption   = {},
	                                   .from_tray = true}});
	auto ctx = fx.context();

	const auto preview = admin::describe_robot_publish(ctx, robot);
	CHECK(preview.summary == "Published the new robot 'Rex'");
	CHECK(preview.needs_input == std::vector<std::string>{"Awards: hidden from visitors"});
	REQUIRE(preview.tray_photos.size() == 1);
	CHECK(preview.tray_photos.front().alt_text == "Rex at the pit");
}

TEST_CASE("a robot's publish summary says it goes back on the site, and names a gallery-only change")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-summary-gallery"};
	const auto                  robot = add_robot(fx, "rex");
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	const auto drafter = make_drafter(fx);
	sign_in(fx, coach);
	auto ctx = fx.context();
	REQUIRE(admin::unpublish_robot(ctx, robot));

	// Off the site, a draft that only adds a gallery photo.
	const auto photo   = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	const auto gallery = [&](const robot_entry& snap, long long by) {
		save_robot_draft(fx, snap, by,
		                 {admin::placement{.where     = "album:rex",
		                                   .key       = photo.key,
		                                   .alt_text  = "Rex on the field",
		                                   .credit    = {},
		                                   .caption   = {},
		                                   .from_tray = true}},
		                 {admin::album_change{.album = "rex", .key = photo.key, .add = true}});
	};
	gallery(*fx.content.find_robot_by_id(robot), coach);
	CHECK(admin::describe_robot_publish(ctx, robot).summary == "Published the robot 'Rex': changed gallery");
	auto result = admin::publish_robot_draft(ctx, robot);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary == "Published the robot 'Rex': changed gallery");
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, robot).front().summary ==
	      "Published the robot 'Rex': changed gallery");

	// Off the site again, someone else's draft: whose, and that it goes on.
	REQUIRE(admin::unpublish_robot(ctx, robot));
	auto renamed = *fx.content.find_robot_by_id(robot);
	renamed.name = "Rex II";
	save_robot_draft(fx, renamed, drafter);
	CHECK(admin::describe_robot_publish(ctx, robot).summary ==
	      "Published Ava Quill's draft of the robot 'Rex II': changed name");
	REQUIRE(admin::publish_robot_draft(ctx, robot).outcome == admin::publish_outcome::published);

	// Live, with only a field-free change: the gallery, not "no changes".
	const auto second = put_in_tray(fx, "photo.2026-12-02-2", "2026-12-02-2.jpg");
	save_robot_draft(fx, *fx.content.find_robot_by_id(robot), coach,
	                 {admin::placement{.where     = "album:rex",
	                                   .key       = second.key,
	                                   .alt_text  = "Rex in the pit",
	                                   .credit    = {},
	                                   .caption   = {},
	                                   .from_tray = true}},
	                 {admin::album_change{.album = "rex", .key = second.key, .add = true}});
	CHECK(admin::describe_robot_publish(ctx, robot).summary == "Changed gallery");
}

TEST_CASE("describe_robot_publish lists the live pages whose robot links a slug change retires")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"robot-describe-old-links"};
	const auto                  robot = add_robot(fx, "rex");
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	const auto link_section = [&](long long page, const std::string& body) {
		section_entry s;
		s.page_id = page;
		s.ordinal = 1;
		s.type    = "text";
		s.body    = body;
		fx.content.add_section(s);
	};
	link_section(fx.add_page("robots", true), "- [Rex](/robots/rex)\n- [Tim](/robots/tim-2016)\n");
	link_section(fx.add_page("other", true), "- [Tim](/robots/tim-2016)\n");
	link_section(fx.add_page("hidden", false), "- [Rex](/robots/rex)\n");
	auto ctx = fx.context();

	auto snap = *fx.content.find_robot_by_id(robot);
	snap.name = "Rex, renamed";
	save_robot_draft(fx, snap, coach);
	CHECK(admin::describe_robot_publish(ctx, robot).pages_linking_old_address.empty());

	snap.slug = "rex-2025";
	save_robot_draft(fx, snap, coach);
	CHECK(admin::describe_robot_publish(ctx, robot).pages_linking_old_address ==
	      std::vector<std::string>{"Title robots"});
}

// ── Sponsors ──────────────────────────────────────────────────────────────

namespace
{
	long long add_sponsor(editor_fixture& fx, bool published = true)
	{
		sponsor_entry s;
		s.name       = "Acme";
		s.tier       = "Business";
		s.url        = "https://acme.example.org";
		s.sort_order = 1;
		s.published  = published;
		return fx.content.add_sponsor(s);
	}

	void save_sponsor_draft(editor_fixture& fx, const sponsor_entry& snap, long long by,
	                        std::vector<admin::placement> placements = {})
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		payload.placements    = std::move(placements);
		const auto existing   = fx.drafts.find(admin::entity_kind::sponsor, snap.id);
		REQUIRE(fx.drafts.save(admin::entity_kind::sponsor, snap.id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by,
		                       0) == admin::draft_save::saved);
	}

	admin::placement logo_placement(const media::tray_photo& photo)
	{
		return admin::placement{.where     = "sponsor-logo",
		                        .key       = photo.key,
		                        .alt_text  = "The Acme logo",
		                        .credit    = {},
		                        .caption   = {},
		                        .from_tray = true};
	}
} // namespace

TEST_CASE("publish_sponsor_draft writes the sponsor, its tier and tray logo, and records History")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-publish"};
	const auto                  sponsor = add_sponsor(fx);
	const auto                  drafter = make_drafter(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	const auto photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");

	auto snap           = *fx.content.find_sponsor_by_id(sponsor);
	snap.tier           = "Education";
	snap.logo_asset_key = photo.key;
	save_sponsor_draft(fx, snap, drafter, {logo_placement(photo)});
	sign_in(fx, coach);
	auto       ctx     = fx.context();
	const auto version = fx.drafts.find(admin::entity_kind::sponsor, sponsor)->version;
	// Not on the sponsors page's Education tier before the publish.
	CHECK(fx.content.load_sponsors_by_tier("Education", true).empty());

	const auto result = admin::publish_sponsor_draft(ctx, sponsor, {}, version);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.message == "Published. The sponsors page now shows this version.");
	CHECK(result.summary == "Published Ava Quill's draft: changed tier (now Education) and logo");

	const auto live = fx.content.find_sponsor_by_id(sponsor);
	CHECK(live->tier == "Education");
	// The first in a tier that had none.
	CHECK(live->sort_order == 1);
	CHECK(live->logo_asset_key == photo.key);
	CHECK(live->published);
	CHECK(fx.content.load_sponsors_by_tier("Education", true).size() == 1);
	// The tray photo is listed, and its words are written to its place.
	const auto loaded = fx.manifest.load();
	REQUIRE(listed(loaded, photo.key) != nullptr);
	CHECK(fx.media.find_place({.kind = media::place_kind::sponsor, .id = sponsor})->words.alt_text ==
	      "The Acme logo");
	CHECK_FALSE(fx.tray.find_by_key(photo.key).has_value());

	const auto history = fx.revisions.history_for(admin::entity_kind::sponsor, sponsor);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == result.summary);
	// What it replaced, not what it made.
	CHECK(admin::sponsor_from_json(history.front().snapshot_json)->tier == "Business");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::sponsor, sponsor).has_value());
}

TEST_CASE("a sponsor's publish keeps its place in the list, and a new tier puts it last there")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-publish-order"};
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	const auto    acme = add_sponsor(fx);
	sponsor_entry other;
	other.name        = "Beacon";
	other.tier        = "Business";
	other.sort_order  = 2;
	other.published   = true;
	const auto beacon = fx.content.add_sponsor(other);
	other.name        = "NASA";
	other.tier        = "Foundations";
	other.sort_order  = 5;
	fx.content.add_sponsor(other);
	sign_in(fx, coach);
	auto ctx = fx.context();

	// An old draft still holding an order: the list's order stands.
	admin::draft_payload payload;
	payload.snapshot_json =
	  R"({"entity_kind":"sponsor","name":"Acme Tooling","tier":"Business",)"
	  R"("url":"https://acme.example.org","logo_asset_key":"","sort_order":9,"published":true})";
	REQUIRE(fx.drafts.save(admin::entity_kind::sponsor, acme, payload, std::nullopt, coach, 0) ==
	        admin::draft_save::saved);
	auto result =
	  admin::publish_sponsor_draft(ctx, acme, {}, fx.drafts.find(admin::entity_kind::sponsor, acme)->version);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary.find("order") == std::string::npos);
	CHECK(fx.content.find_sponsor_by_id(acme)->name == "Acme Tooling");
	CHECK(fx.content.find_sponsor_by_id(acme)->sort_order == 1);

	// Beacon to Foundations: after NASA.
	auto moved = *fx.content.find_sponsor_by_id(beacon);
	moved.tier = "Foundations";
	save_sponsor_draft(fx, moved, coach);
	result =
	  admin::publish_sponsor_draft(ctx, beacon, {}, fx.drafts.find(admin::entity_kind::sponsor, beacon)->version);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(fx.content.find_sponsor_by_id(beacon)->sort_order == 6);
	CHECK(fx.content.load_sponsors_by_tier("Foundations", false).back().id == beacon);
}

TEST_CASE(
  "publish_sponsor_draft refuses a blank name or a changed website that is not an address, keeping the draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-publish-refused"};
	const auto                  sponsor = add_sponsor(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);

	auto snap = *fx.content.find_sponsor_by_id(sponsor);
	snap.url  = "javascript:fetch('/admin')";
	save_sponsor_draft(fx, snap, coach);
	auto ctx    = fx.context();
	auto result = admin::publish_sponsor_draft(ctx, sponsor);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "The draft was not published: the sponsor's website is not a web address.");

	snap.url  = "https://acme.example.org";
	snap.name = "   ";
	save_sponsor_draft(fx, snap, coach);
	result = admin::publish_sponsor_draft(ctx, sponsor);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "The draft was not published: the sponsor needs a name.");

	CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme");
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, sponsor).empty());
	CHECK(fx.drafts.find(admin::entity_kind::sponsor, sponsor).has_value());
}

TEST_CASE("publish_sponsor_draft keeps a website the live sponsor already had, address or not")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-publish-legacy-url"};
	sponsor_entry               s;
	s.name = "Seeded";
	s.tier = "Business";
	s.url  = "NEEDS-INPUT: their website";
	s.id   = fx.content.add_sponsor(s);
	const auto coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);

	auto snap = *fx.content.find_sponsor_by_id(s.id);
	snap.name = "Seeded Inc";
	save_sponsor_draft(fx, snap, coach);
	auto ctx = fx.context();
	REQUIRE(admin::publish_sponsor_draft(ctx, s.id).outcome == admin::publish_outcome::published);
	CHECK(fx.content.find_sponsor_by_id(s.id)->name == "Seeded Inc");
	CHECK(fx.content.find_sponsor_by_id(s.id)->url == "NEEDS-INPUT: their website");
}

TEST_CASE("publish_sponsor_draft refuses a stale expected_version")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-publish-stale"};
	const auto                  sponsor = add_sponsor(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto snap = *fx.content.find_sponsor_by_id(sponsor);
	snap.name = "Acme, asked about";
	save_sponsor_draft(fx, snap, coach);
	const auto asked = fx.drafts.find(admin::entity_kind::sponsor, sponsor)->version;
	// Saved again after the confirmation was drawn.
	snap.name = "Acme, saved since";
	save_sponsor_draft(fx, snap, coach);
	auto ctx = fx.context();

	const auto result = admin::publish_sponsor_draft(ctx, sponsor, {}, asked);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme");
	const auto kept = fx.drafts.find(admin::entity_kind::sponsor, sponsor);
	REQUIRE(kept.has_value());
	CHECK(admin::sponsor_from_json(kept->payload.snapshot_json)->name == "Acme, saved since");

	const auto none = admin::publish_sponsor_draft(ctx, sponsor, {}, admin::expect_no_draft);
	CHECK(none.outcome == admin::publish_outcome::refused);
	CHECK(fx.revisions.history_for(admin::entity_kind::sponsor, sponsor).empty());
}

TEST_CASE("unpublish_sponsor takes it off, and a sponsor off the site with no draft publishes again as it stands")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-unpublish"};
	const auto                  sponsor = add_sponsor(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto ctx = fx.context();

	REQUIRE(admin::unpublish_sponsor(ctx, sponsor));
	CHECK_FALSE(fx.content.find_sponsor_by_id(sponsor)->published);
	CHECK(fx.content.load_sponsors_by_tier("Business", true).empty());
	const auto history = fx.revisions.history_for(admin::entity_kind::sponsor, sponsor);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Unpublished the sponsor 'Acme'");
	CHECK_FALSE(admin::unpublish_sponsor(ctx, sponsor));

	const auto again = admin::publish_sponsor_draft(ctx, sponsor, {}, admin::expect_no_draft);
	REQUIRE(again.outcome == admin::publish_outcome::published);
	CHECK(again.summary == "Published the sponsor 'Acme'");
	CHECK(fx.content.load_sponsors_by_tier("Business", true).size() == 1);
}

TEST_CASE("a drafter may not unpublish or publish a sponsor")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-drafter-refused"};
	const auto                  sponsor = add_sponsor(fx);
	const auto                  drafter = make_drafter(fx);
	auto                        snap    = *fx.content.find_sponsor_by_id(sponsor);
	snap.name                           = "Acme, drafted";
	save_sponsor_draft(fx, snap, drafter);
	sign_in(fx, drafter);
	auto ctx = fx.context();

	CHECK_FALSE(admin::unpublish_sponsor(ctx, sponsor));
	CHECK(admin::publish_sponsor_draft(ctx, sponsor).outcome == admin::publish_outcome::refused);
	CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme");
	CHECK(fx.content.find_sponsor_by_id(sponsor)->published);
}

TEST_CASE("describe_sponsor_publish says what a sponsor's publish will do")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"sponsor-describe"};
	const auto                  sponsor = add_sponsor(fx, false);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	const auto photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto       snap  = *fx.content.find_sponsor_by_id(sponsor);
	// A draft publish_sponsor_draft would publish: a website changed to
	// another address, and a name still holding its marker.
	snap.name           = "NEEDS-INPUT: the sponsor's name";
	snap.url            = "https://acme.example.com/new";
	snap.logo_asset_key = photo.key;
	save_sponsor_draft(fx, snap, coach, {logo_placement(photo)});
	auto ctx = fx.context();

	const auto preview = admin::describe_sponsor_publish(ctx, sponsor);
	CHECK(preview.summary == "Published the new sponsor 'NEEDS-INPUT: the sponsor's name'");
	CHECK(preview.needs_input == std::vector<std::string>{"Name: the sponsor is not listed"});
	REQUIRE(preview.tray_photos.size() == 1);
	CHECK(preview.tray_photos.front().alt_text == "The Acme logo");
}

// ── Events ────────────────────────────────────────────────────────────────────

namespace
{
	long long add_event(editor_fixture& fx, bool published = true)
	{
		event_entry e;
		e.title     = "Kickoff";
		e.starts_at = Wt::WDateTime{Wt::WDate{2099, 1, 10}, Wt::WTime{9, 0}};
		e.season    = 2099;
		e.location  = "The gym";
		e.published = published;
		return fx.content.add_event(e);
	}

	void save_event_draft(editor_fixture& fx, const event_entry& snap, long long by)
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		const auto existing   = fx.drafts.find(admin::entity_kind::event, snap.id);
		REQUIRE(fx.drafts.save(admin::entity_kind::event, snap.id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by,
		                       0) == admin::draft_save::saved);
	}

	// Whether a visitor's Upcoming Events (from 2000) shows the event titled `title`.
	bool upcoming_shows(editor_fixture& fx, const std::string& title)
	{
		const auto events = fx.content.load_upcoming_events(Wt::WDateTime{Wt::WDate{2000, 1, 1}, Wt::WTime{0, 0}});
		return std::ranges::any_of(events, [&](const event_entry& e) { return e.title == title; });
	}

	bool schedule_shows(editor_fixture& fx, const std::string& title)
	{
		for(const auto& [season, events]: fx.content.load_events_by_season())
		{
			if(std::ranges::any_of(events, [&](const event_entry& e) { return e.title == title; }))
			{
				return true;
			}
		}
		return false;
	}
} // namespace

TEST_CASE("publish_event_draft writes the event and records History")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-publish"};
	const auto                  event   = add_event(fx);
	const auto                  drafter = make_drafter(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;

	auto snap      = *fx.content.find_event_by_id(event);
	snap.title     = "Season kickoff";
	snap.starts_at = Wt::WDateTime{Wt::WDate{2099, 1, 17}, Wt::WTime{10, 0}};
	snap.location  = "The cafeteria";
	save_event_draft(fx, snap, drafter);
	sign_in(fx, coach);
	auto       ctx     = fx.context();
	const auto version = fx.drafts.find(admin::entity_kind::event, event)->version;
	// The draft is nowhere a visitor looks before the publish.
	CHECK_FALSE(upcoming_shows(fx, "Season kickoff"));
	CHECK_FALSE(schedule_shows(fx, "Season kickoff"));

	const auto result = admin::publish_event_draft(ctx, event, {}, version);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.message == "Published. The schedule and Upcoming Events now show this version.");
	CHECK(result.summary == "Published Ava Quill's draft: changed title, date, start time and location");

	const auto live = fx.content.find_event_by_id(event);
	CHECK(live->title == "Season kickoff");
	CHECK(live->location == "The cafeteria");
	CHECK(live->published);
	CHECK(upcoming_shows(fx, "Season kickoff"));
	CHECK(schedule_shows(fx, "Season kickoff"));

	const auto history = fx.revisions.history_for(admin::entity_kind::event, event);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == result.summary);
	// What it replaced, not what it made.
	CHECK(admin::event_from_json(history.front().snapshot_json)->title == "Kickoff");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::event, event).has_value());
}

TEST_CASE("a new event is in neither Upcoming Events nor the schedule until it is published")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-publish-new"};
	const auto                  event = add_event(fx, false);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto ctx = fx.context();
	CHECK_FALSE(upcoming_shows(fx, "Kickoff"));
	CHECK_FALSE(schedule_shows(fx, "Kickoff"));

	const auto result = admin::publish_event_draft(ctx, event, {}, admin::expect_no_draft);
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.summary == "Published the new event 'Kickoff'");
	CHECK(upcoming_shows(fx, "Kickoff"));
	CHECK(schedule_shows(fx, "Kickoff"));
}

TEST_CASE("publish_event_draft refuses a blank title, no start, or an end before the start, keeping the draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-publish-refused"};
	const auto                  event = add_event(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto ctx = fx.context();

	auto snap         = *fx.content.find_event_by_id(event);
	snap.ends_at      = Wt::WDateTime{Wt::WDate{2099, 1, 10}, Wt::WTime{8, 0}};
	snap.has_end_time = true;
	save_event_draft(fx, snap, coach);
	auto result = admin::publish_event_draft(ctx, event);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "The draft was not published: the event would end before it starts.");

	// An end date that is not after the start date.
	snap.ends_at      = Wt::WDateTime{Wt::WDate{2099, 1, 10}, Wt::WTime{0, 0}};
	snap.has_end_time = false;
	snap.has_end_date = true;
	save_event_draft(fx, snap, coach);
	result = admin::publish_event_draft(ctx, event);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "The draft was not published: the end date is not after the start date.");

	snap.ends_at      = Wt::WDateTime{};
	snap.has_end_date = false;
	snap.starts_at    = Wt::WDateTime{};
	save_event_draft(fx, snap, coach);
	result = admin::publish_event_draft(ctx, event);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "The draft was not published: the event needs a date.");

	snap.starts_at = Wt::WDateTime{Wt::WDate{2099, 1, 10}, Wt::WTime{9, 0}};
	snap.title     = "   ";
	save_event_draft(fx, snap, coach);
	result = admin::publish_event_draft(ctx, event);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "The draft was not published: the event needs a title.");

	CHECK(fx.content.find_event_by_id(event)->title == "Kickoff");
	CHECK(fx.revisions.history_for(admin::entity_kind::event, event).empty());
	CHECK(fx.drafts.find(admin::entity_kind::event, event).has_value());
}

TEST_CASE("publish_event_draft refuses a stale expected_version and keeps the newer draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-publish-stale"};
	const auto                  event = add_event(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto snap     = *fx.content.find_event_by_id(event);
	snap.location = "Asked about";
	save_event_draft(fx, snap, coach);
	const auto asked = fx.drafts.find(admin::entity_kind::event, event)->version;
	// Saved again after the confirmation was drawn.
	snap.location = "Saved since";
	save_event_draft(fx, snap, coach);
	auto ctx = fx.context();

	const auto result = admin::publish_event_draft(ctx, event, {}, asked);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(fx.content.find_event_by_id(event)->location == "The gym");
	const auto kept = fx.drafts.find(admin::entity_kind::event, event);
	REQUIRE(kept.has_value());
	CHECK(admin::event_from_json(kept->payload.snapshot_json)->location == "Saved since");

	const auto none = admin::publish_event_draft(ctx, event, {}, admin::expect_no_draft);
	CHECK(none.outcome == admin::publish_outcome::refused);
	CHECK(fx.revisions.history_for(admin::entity_kind::event, event).empty());
}

TEST_CASE("unpublish_event takes it off Upcoming Events and the schedule, and it publishes again as it stands")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-unpublish"};
	const auto                  event = add_event(fx);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto ctx = fx.context();

	REQUIRE(admin::unpublish_event(ctx, event));
	CHECK_FALSE(fx.content.find_event_by_id(event)->published);
	CHECK_FALSE(upcoming_shows(fx, "Kickoff"));
	CHECK_FALSE(schedule_shows(fx, "Kickoff"));
	const auto history = fx.revisions.history_for(admin::entity_kind::event, event);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary == "Unpublished the event 'Kickoff'");
	CHECK_FALSE(admin::unpublish_event(ctx, event));

	const auto again = admin::publish_event_draft(ctx, event, {}, admin::expect_no_draft);
	REQUIRE(again.outcome == admin::publish_outcome::published);
	CHECK(again.summary == "Published the event 'Kickoff'");
	CHECK(upcoming_shows(fx, "Kickoff"));
}

TEST_CASE("a drafter may not unpublish or publish an event")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-drafter-refused"};
	const auto                  event   = add_event(fx);
	const auto                  drafter = make_drafter(fx);
	auto                        snap    = *fx.content.find_event_by_id(event);
	snap.title                          = "Kickoff, drafted";
	save_event_draft(fx, snap, drafter);
	sign_in(fx, drafter);
	auto ctx = fx.context();

	CHECK_FALSE(admin::unpublish_event(ctx, event));
	CHECK(admin::publish_event_draft(ctx, event).outcome == admin::publish_outcome::refused);
	CHECK(fx.content.find_event_by_id(event)->title == "Kickoff");
	CHECK(fx.content.find_event_by_id(event)->published);
}

TEST_CASE("describe_event_publish says what an event's publish will do")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"event-describe"};
	const auto                  event = add_event(fx, false);
	const auto                  coach =
	  fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
	sign_in(fx, coach);
	auto snap        = *fx.content.find_event_by_id(event);
	snap.description = "NEEDS-INPUT: what the kickoff covers";
	save_event_draft(fx, snap, coach);
	auto ctx = fx.context();

	const auto preview = admin::describe_event_publish(ctx, event);
	CHECK(preview.summary == "Published the new event 'Kickoff'");
	CHECK(preview.needs_input == std::vector<std::string>{"Description: hidden from visitors"});
	CHECK(preview.tray_photos.empty());
	CHECK(preview.not_listed.empty());

	snap.title    = "NEEDS-INPUT: the event's title";
	snap.location = "NEEDS-INPUT: where";
	save_event_draft(fx, snap, coach);
	CHECK(admin::describe_event_publish(ctx, event).needs_input ==
	      std::vector<std::string>{"Title: the event is not listed", "Location: hidden from visitors",
	                               "Description: hidden from visitors"});
}

// ── Alt text per use: publishing writes only its own places ────────────────

namespace
{
	media::place_key section_place(long long id)
	{
		return {.kind = media::place_kind::section, .id = id};
	}

	media::place_entry described(media::place_key key, const std::string& image, const std::string& alt)
	{
		return {.key = key, .image_key = image, .words = {.alt_text = alt, .credit = {}, .decorative = false}};
	}

	std::optional<media::place_entry> place_in_manifest(editor_fixture& fx, media::place_key key)
	{
		for(const auto& p: fx.manifest.load().document.places)
		{
			if(p.key == key)
			{
				return p;
			}
		}
		return std::nullopt;
	}
} // namespace

TEST_CASE("Publish refuses a draft with an image place nothing describes, and writes nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-old-draft"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_text_section(fx, page, 1, "Robot");
	{
		auto live              = fx.content.load_sections(page);
		live.front().asset_key = "robot.hero";
		fx.content.update_section(live.front());
	}
	// The place has no words live either: nothing describes it.
	REQUIRE(fx.seed_described({"robot.hero"}).ok);

	// Saved before every place had to be described: no placement for it.
	auto snap       = live_of(fx, page);
	snap.page.title = "FRC, drafted";
	save_draft(fx, page, snap, me);
	const auto before = fx.drafts.find(admin::entity_kind::page, page);

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "Nothing was published: Section 1's image robot.hero has no description. Describe this "
	                        "image, or tick Decorative.");
	CHECK(live_of(fx, page).page.title == "Title frc");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
	REQUIRE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(fx.drafts.find(admin::entity_kind::page, page)->version == before->version);
	CHECK_FALSE(place_in_manifest(fx, section_place(section)).has_value());
}

TEST_CASE("live words written for another image do not describe a place at Publish")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-old-draft-other-image"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_text_section(fx, page, 1, "Robot");
	{
		auto live              = fx.content.load_sections(page);
		live.front().asset_key = "robot.hero";
		fx.content.update_section(live.front());
	}
	// The place's live words are for robot.hero; the draft shows pit.photo.
	REQUIRE(fx.seed_described({"robot.hero", "pit.photo"},
	                          {described(section_place(section), "robot.hero", "Words for the hero")})
	          .ok);
	auto snap                       = live_of(fx, page);
	snap.sections.front().asset_key = "pit.photo";
	save_draft(fx, page, snap, me);

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::refused);
	CHECK(result.message == "Nothing was published: Section 1's image pit.photo has no description. Describe this "
	                        "image, or tick Decorative.");
	CHECK(live_of(fx, page).sections.front().asset_key == "robot.hero");
	CHECK(place_in_manifest(fx, section_place(section))->words.alt_text == "Words for the hero");
}

TEST_CASE("a draft with no placement for a place whose live words describe its image publishes, keeping them")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-old-draft-live-words"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_text_section(fx, page, 1, "Robot");
	{
		auto live              = fx.content.load_sections(page);
		live.front().asset_key = "robot.hero";
		fx.content.update_section(live.front());
	}
	REQUIRE(fx.seed_described({"robot.hero"}, {described(section_place(section), "robot.hero", "Live words")}).ok);

	auto snap       = live_of(fx, page);
	snap.page.title = "FRC, drafted";
	save_draft(fx, page, snap, me);

	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	CHECK(live_of(fx, page).page.title == "FRC, drafted");
	CHECK(place_in_manifest(fx, section_place(section))->words.alt_text == "Live words");
}

TEST_CASE("a draft's new section publishes its words under the id the publish gave it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-new-section-words"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("frc", true);
	REQUIRE(fx.seed_described({"robot.hero"}).ok);

	auto          snap = live_of(fx, page);
	section_entry added;
	added.id        = -1;
	added.page_id   = page;
	added.ordinal   = 1;
	added.type      = "text";
	added.heading   = "New";
	added.asset_key = "robot.hero";
	snap.sections.push_back(added);
	save_draft(
	  fx, page, snap, me,
	  {admin::placement{
	    .where = "section:new-1", .key = "robot.hero", .alt_text = "Tim lifting a crate", .credit = "Ava"}});

	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	const auto sections = fx.content.load_sections(page);
	REQUIRE(sections.size() == 1);
	const auto place = place_in_manifest(fx, section_place(sections.front().id));
	REQUIRE(place.has_value());
	CHECK(place->image_key == "robot.hero");
	CHECK(place->words.alt_text == "Tim lifting a crate");
	CHECK(place->words.credit == "Ava");
	CHECK(fx.manifest.load().document.places.size() == 1);
	// The site's own store has it too.
	CHECK(fx.media.find_place(section_place(sections.front().id)).has_value());
}

TEST_CASE("a section the publish deletes loses its place; the page's other places are its own")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-dropped-section"};
	const auto                  me     = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page   = fx.add_page("frc", true);
	const auto                  kept   = add_text_section(fx, page, 1, "Kept");
	const auto                  doomed = add_text_section(fx, page, 2, "Doomed");
	const auto                  home   = fx.add_page("home", true);
	const auto                  other  = add_text_section(fx, home, 1, "Home");
	for(const auto on: {page, home})
	{
		for(auto s: fx.content.load_sections(on))
		{
			s.asset_key = "robot.hero";
			REQUIRE(fx.content.update_section(s));
		}
	}
	REQUIRE(fx.seed_described({"robot.hero"}, {described(section_place(kept), "robot.hero", "Kept words"),
	                                           described(section_place(doomed), "robot.hero", "Doomed words"),
	                                           described(section_place(other), "robot.hero", "Home words")})
	          .ok);

	auto snap = live_of(fx, page);
	std::erase_if(snap.sections, [doomed](const section_entry& s) { return s.id == doomed; });
	save_draft(fx, page, snap, me,
	           {admin::placement{.where    = "section:" + std::to_string(kept),
	                             .key      = "robot.hero",
	                             .alt_text = "Kept, re-described"}});

	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	CHECK(place_in_manifest(fx, section_place(kept))->words.alt_text == "Kept, re-described");
	CHECK_FALSE(place_in_manifest(fx, section_place(doomed)).has_value());
	CHECK(place_in_manifest(fx, section_place(other))->words.alt_text == "Home words");
}

TEST_CASE("a place write that fails after the content step keeps History and the content, and says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-places-fail"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_text_section(fx, page, 1, "Robot");
	REQUIRE(fx.seed_described({"robot.hero"}).ok);

	auto snap                       = live_of(fx, page);
	snap.page.title                 = "FRC, drafted";
	snap.sections.front().asset_key = "robot.hero";
	const admin::placement words{
	  .where = "section:" + std::to_string(section), .key = "robot.hero", .alt_text = "Rex at the pit"};
	save_draft(fx, page, snap, me, {words});

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(
	  ctx, page,
	  {.during_content = {}, .before_albums = {}, .before_places = [] { throw std::runtime_error{"disk"}; }});
	CHECK(result.outcome == admin::publish_outcome::places_failed);
	CHECK(result.message.find("descriptions") != std::string::npos);
	CHECK(live_of(fx, page).page.title == "FRC, drafted");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).size() == 1);
	CHECK_FALSE(place_in_manifest(fx, section_place(section)).has_value());
	// The draft keeps the words, so publishing again writes them.
	const auto kept = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(kept.has_value());
	CHECK(kept->payload.placements == std::vector<admin::placement>{words});
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	CHECK(place_in_manifest(fx, section_place(section))->words.alt_text == "Rex at the pit");
}

TEST_CASE("a place write that fails keeps a new section's words in the draft under the id it was given")
{
	// The draft written back after a failed place step names each place as
	// the live page now does: "section:new-1" has become the section's id,
	// so publishing again writes the words to that section, not to nothing.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-places-fail-new-section"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("frc", true);
	REQUIRE(fx.seed_described({"robot.hero"}).ok);

	auto          snap = live_of(fx, page);
	section_entry added;
	added.id        = -1;
	added.page_id   = page;
	added.ordinal   = 1;
	added.type      = "text";
	added.heading   = "New";
	added.asset_key = "robot.hero";
	snap.sections.push_back(added);
	save_draft(fx, page, snap, me,
	           {admin::placement{.where = "section:new-1", .key = "robot.hero", .alt_text = "Tim lifting a crate"}});

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(
	  ctx, page,
	  {.during_content = {}, .before_albums = {}, .before_places = [] { throw std::runtime_error{"disk"}; }});
	REQUIRE(result.outcome == admin::publish_outcome::places_failed);
	const auto sections = fx.content.load_sections(page);
	REQUIRE(sections.size() == 1);
	const auto id = sections.front().id;
	REQUIRE(id > 0);
	CHECK_FALSE(place_in_manifest(fx, section_place(id)).has_value());

	const auto kept = fx.drafts.find(admin::entity_kind::page, page);
	REQUIRE(kept.has_value());
	REQUIRE(kept->payload.placements.size() == 1);
	CHECK(kept->payload.placements.front().where == "section:" + std::to_string(id));
	CHECK(kept->payload.placements.front().alt_text == "Tim lifting a crate");
	// The draft rewritten from live holds no place in the menu: that is the
	// Pages list's alone.
	CHECK(kept->payload.snapshot_json.find("nav_order") == std::string::npos);

	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	CHECK(fx.content.load_sections(page).size() == 1);
	CHECK(place_in_manifest(fx, section_place(id))->words.alt_text == "Tim lifting a crate");
}

TEST_CASE("a failed place write names only the images whose words it would have changed")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-places-fail-names"};
	const auto                  me    = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page  = fx.add_page("frc", true);
	const auto                  same  = add_text_section(fx, page, 1, "Same");
	const auto                  old   = add_text_section(fx, page, 2, "Old");
	const auto                  fresh = add_text_section(fx, page, 3, "Fresh");
	{
		auto live            = fx.content.load_sections(page);
		live.at(0).asset_key = "robot.hero";
		live.at(1).asset_key = "pit.photo";
		for(const auto& s: live)
		{
			REQUIRE(fx.content.update_section(s));
		}
	}
	REQUIRE(fx.seed_described({"robot.hero", "pit.photo", "new.photo"},
	                          {described(section_place(same), "robot.hero", "Same words"),
	                           described(section_place(old), "pit.photo", "Old words")})
	          .ok);

	auto snap                     = live_of(fx, page);
	snap.sections.at(2).asset_key = "new.photo";
	const auto at                 = [](long long id) { return "section:" + std::to_string(id); };
	save_draft(fx, page, snap, me,
	           {admin::placement{.where = at(same), .key = "robot.hero", .alt_text = "Same words"},
	            admin::placement{.where = at(old), .key = "pit.photo", .alt_text = "New words"},
	            admin::placement{.where = at(fresh), .key = "new.photo", .alt_text = "Fresh words"}});

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(
	  ctx, page,
	  {.during_content = {}, .before_albums = {}, .before_places = [] { throw std::runtime_error{"disk"}; }});
	REQUIRE(result.outcome == admin::publish_outcome::places_failed);
	CHECK(result.message ==
	      "Published, but the images' descriptions were not saved, so the image new.photo is not shown yet, and the "
	      "image pit.photo still shows its previous description. Something went wrong saving the images' "
	      "descriptions. The draft now holds only the descriptions; publish it again.");
	CHECK(result.message.find("robot.hero") == std::string::npos);
}

TEST_CASE("an album add with Decorative publishes a decorative album photo")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-album-decorative"};
	const auto                  me   = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page = fx.add_page("media", true);
	add_gallery_section(fx, page, 1, "2024");
	REQUIRE(fx.seed_described({"robot.hero"}).ok);

	save_draft(fx, page, live_of(fx, page), me,
	           {admin::placement{.where = "album:2024", .key = "robot.hero", .credit = "Ava", .decorative = true}},
	           {admin::album_change{.album = "2024", .key = "robot.hero", .add = true}});

	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	const auto items = fx.manifest.load().document.media_items;
	REQUIRE(items.size() == 1);
	CHECK(items.front().album == "2024");
	CHECK(items.front().words.decorative);
	CHECK(items.front().words.alt_text.empty());
	CHECK(items.front().words.credit == "Ava");
}

TEST_CASE("publishing one sponsor's logo words leaves another sponsor's words for the same logo")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-sponsor-own-words"};
	const auto                  me    = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  acme  = add_sponsor(fx);
	const auto                  other = add_sponsor(fx);
	for(const auto id: {acme, other})
	{
		auto s           = *fx.content.find_sponsor_by_id(id);
		s.logo_asset_key = "shared.logo";
		REQUIRE(fx.content.update_sponsor(s));
	}
	const media::place_key acme_place{.kind = media::place_kind::sponsor, .id = acme};
	const media::place_key other_place{.kind = media::place_kind::sponsor, .id = other};
	REQUIRE(fx.seed_described({"shared.logo"}, {described(acme_place, "shared.logo", "The Acme logo"),
	                                            described(other_place, "shared.logo", "The Beta logo")})
	          .ok);

	save_sponsor_draft(
	  fx, *fx.content.find_sponsor_by_id(acme), me,
	  {admin::placement{.where = "sponsor-logo", .key = "shared.logo", .alt_text = "Acme, in blue"}});
	auto ctx = fx.context();
	REQUIRE(admin::publish_sponsor_draft(ctx, acme).outcome == admin::publish_outcome::published);
	CHECK(place_in_manifest(fx, acme_place)->words.alt_text == "Acme, in blue");
	CHECK(place_in_manifest(fx, other_place)->words.alt_text == "The Beta logo");
}

// ── Fix round 1: an image list with an error elsewhere ─────────────────────

namespace
{
	// A migrated image list holding robot.hero, with `place` described as
	// `alt`, and an entry whose file is gone: a validation error that blocks
	// any save, written by hand as a coach's hand edit would leave it.
	void seed_with_missing_file(editor_fixture& fx, media::place_key place, const std::string& alt)
	{
		REQUIRE(fx.seed_described({"robot.hero"}, {described(place, "robot.hero", alt)}).ok);
		auto doc = fx.manifest.load().document;
		doc.assets.push_back(
		  asset_entry{.id = 0, .key = "gone.photo", .path = "img/gone.png", .width = 0, .height = 0});
		std::ofstream out{fx.manifest.manifest_path(), std::ios::trunc};
		out << media::serialise_manifest(doc);
		out.close();
		REQUIRE_FALSE(fx.manifest.load().errors.empty());
		REQUIRE_FALSE(fx.manifest.load().parse_failed);
	}
} // namespace

TEST_CASE("an image list with an error elsewhere does not stop a publish that changes no words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-errors-no-words"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_text_section(fx, page, 1, "Robot");
	{
		auto live              = fx.content.load_sections(page);
		live.front().asset_key = "robot.hero";
		REQUIRE(fx.content.update_section(live.front()));
	}
	seed_with_missing_file(fx, section_place(section), "Rex at the pit");
	const auto before = fx.manifest.load().on_disk_text;

	auto snap       = live_of(fx, page);
	snap.page.title = "FRC, retitled";
	save_draft(fx, page, snap, me,
	           {admin::placement{
	             .where = "section:" + std::to_string(section), .key = "robot.hero", .alt_text = "Rex at the pit"}});

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::published);
	CHECK(live_of(fx, page).page.title == "FRC, retitled");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(fx.manifest.load().on_disk_text == before);
}

TEST_CASE("an image list with an error refuses, before anything is written, a publish that changes words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-errors-words"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_text_section(fx, page, 1, "Robot");
	{
		auto live              = fx.content.load_sections(page);
		live.front().asset_key = "robot.hero";
		REQUIRE(fx.content.update_section(live.front()));
	}
	seed_with_missing_file(fx, section_place(section), "Rex at the pit");
	const auto before = fx.manifest.load().on_disk_text;

	auto snap       = live_of(fx, page);
	snap.page.title = "FRC, retitled";
	save_draft(fx, page, snap, me,
	           {admin::placement{.where    = "section:" + std::to_string(section),
	                             .key      = "robot.hero",
	                             .alt_text = "Rex lifting a crate"}});
	const auto version = fx.drafts.find(admin::entity_kind::page, page)->version;

	auto       ctx    = fx.context();
	const auto result = admin::publish_page_draft(ctx, page);
	CHECK(result.outcome == admin::publish_outcome::media_failed);
	CHECK(result.message.find("has errors") != std::string::npos);
	CHECK(result.message.find("nothing was published") != std::string::npos);
	CHECK(live_of(fx, page).page.title == "Title frc");
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
	REQUIRE(fx.drafts.find(admin::entity_kind::page, page).has_value());
	CHECK(fx.drafts.find(admin::entity_kind::page, page)->version == version);
	CHECK(fx.manifest.load().on_disk_text == before);

	// A new section's words are a change too.
	auto          added = live_of(fx, page);
	section_entry fresh;
	fresh.id        = -1;
	fresh.page_id   = page;
	fresh.ordinal   = 2;
	fresh.type      = "text";
	fresh.heading   = "New";
	fresh.asset_key = "robot.hero";
	added.sections.push_back(fresh);
	save_draft(fx, page, added, me,
	           {admin::placement{
	              .where = "section:" + std::to_string(section), .key = "robot.hero", .alt_text = "Rex at the pit"},
	            admin::placement{.where = "section:new-1", .key = "robot.hero", .alt_text = "Rex again"}});
	CHECK(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::media_failed);
	CHECK(fx.content.load_sections(page).size() == 1);
	CHECK(fx.manifest.load().on_disk_text == before);
}

TEST_CASE(
  "an image list with an error elsewhere: a robot or sponsor publish that changes no words goes ahead, one that does is refused")
{
	// The robot hero's and sponsor logo's own place, robot:<id> and
	// sponsor:<id>, asked the same question as a page's sections.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-errors-items"};
	const auto                  me  = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	auto                        ctx = fx.context();

	SECTION("a robot")
	{
		const auto robot = add_robot(fx, "rex");
		{
			auto live           = *fx.content.find_robot_by_id(robot);
			live.hero_asset_key = "robot.hero";
			REQUIRE(fx.content.update_robot(live));
		}
		seed_with_missing_file(fx, {.kind = media::place_kind::robot, .id = robot}, "Rex at the pit");
		const auto before = fx.manifest.load().on_disk_text;

		auto snap        = *fx.content.find_robot_by_id(robot);
		snap.description = "Rex lifts.";
		save_robot_draft(fx, snap, me,
		                 {admin::placement{.where = "robot-hero", .key = "robot.hero", .alt_text = "Rex at the pit"}});
		CHECK(admin::publish_robot_draft(ctx, robot).outcome == admin::publish_outcome::published);
		CHECK(fx.content.find_robot_by_id(robot)->description == "Rex lifts.");
		CHECK(fx.manifest.load().on_disk_text == before);

		snap.description = "Rex lifts higher.";
		save_robot_draft(
		  fx, snap, me,
		  {admin::placement{.where = "robot-hero", .key = "robot.hero", .alt_text = "Rex lifting a crate"}});
		const auto refused = admin::publish_robot_draft(ctx, robot);
		CHECK(refused.outcome == admin::publish_outcome::media_failed);
		CHECK(refused.message.find("has errors") != std::string::npos);
		CHECK(fx.content.find_robot_by_id(robot)->description == "Rex lifts.");
		CHECK(fx.drafts.find(admin::entity_kind::robot, robot).has_value());
		CHECK(fx.manifest.load().on_disk_text == before);
	}
	SECTION("a sponsor")
	{
		const auto sponsor = add_sponsor(fx);
		{
			auto live           = *fx.content.find_sponsor_by_id(sponsor);
			live.logo_asset_key = "robot.hero";
			REQUIRE(fx.content.update_sponsor(live));
		}
		seed_with_missing_file(fx, {.kind = media::place_kind::sponsor, .id = sponsor}, "The Acme logo");
		const auto before = fx.manifest.load().on_disk_text;

		auto snap = *fx.content.find_sponsor_by_id(sponsor);
		snap.name = "Acme Tools";
		save_sponsor_draft(
		  fx, snap, me, {admin::placement{.where = "sponsor-logo", .key = "robot.hero", .alt_text = "The Acme logo"}});
		CHECK(admin::publish_sponsor_draft(ctx, sponsor).outcome == admin::publish_outcome::published);
		CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme Tools");
		CHECK(fx.manifest.load().on_disk_text == before);

		snap.name = "Acme Tools and Dies";
		save_sponsor_draft(
		  fx, snap, me,
		  {admin::placement{.where = "sponsor-logo", .key = "robot.hero", .alt_text = "The new Acme logo"}});
		const auto refused = admin::publish_sponsor_draft(ctx, sponsor);
		CHECK(refused.outcome == admin::publish_outcome::media_failed);
		CHECK(refused.message.find("has errors") != std::string::npos);
		CHECK(fx.content.find_sponsor_by_id(sponsor)->name == "Acme Tools");
		CHECK(fx.manifest.load().on_disk_text == before);
	}
}

TEST_CASE("Publish accepts a section, robot hero and sponsor logo whose key the image list lacks, with no words")
{
	// Nothing to describe, and nothing is written for them.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"publish-missing-key"};
	const auto                  me = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	REQUIRE(fx.seed_described({}).ok);
	auto ctx = fx.context();

	SECTION("a page section")
	{
		const auto page                 = fx.add_page("frc", true);
		const auto section              = add_text_section(fx, page, 1, "Robot");
		auto       snap                 = live_of(fx, page);
		snap.page.title                 = "FRC, drafted";
		snap.sections.front().asset_key = "no.such.image";
		save_draft(fx, page, snap, me);
		CHECK(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
		CHECK(fx.content.load_sections(page).front().asset_key == "no.such.image");
		CHECK_FALSE(place_in_manifest(fx, section_place(section)).has_value());
	}
	SECTION("a robot hero")
	{
		const auto robot    = add_robot(fx, "rex");
		auto       snap     = *fx.content.find_robot_by_id(robot);
		snap.hero_asset_key = "no.such.hero";
		save_robot_draft(fx, snap, me);
		CHECK(admin::publish_robot_draft(ctx, robot).outcome == admin::publish_outcome::published);
		CHECK(fx.content.find_robot_by_id(robot)->hero_asset_key == "no.such.hero");
		CHECK(fx.manifest.load().document.places.empty());
	}
	SECTION("a sponsor logo")
	{
		const auto sponsor  = add_sponsor(fx);
		auto       snap     = *fx.content.find_sponsor_by_id(sponsor);
		snap.logo_asset_key = "no.such.logo";
		save_sponsor_draft(fx, snap, me);
		CHECK(admin::publish_sponsor_draft(ctx, sponsor).outcome == admin::publish_outcome::published);
		CHECK(fx.manifest.load().document.places.empty());
	}
}

// ── Alt text per use: a deleted place takes its words ──────────────────────

namespace
{
	media::place_entry described_as(media::place_kind kind, long long id, const std::string& alt)
	{
		return {.key       = {.kind = kind, .id = id},
		        .image_key = "robot.hero",
		        .words     = {.alt_text = alt, .credit = {}, .decorative = false}};
	}

	long long add_image_section(editor_fixture& fx, long long page_id, int ordinal)
	{
		section_entry s;
		s.page_id   = page_id;
		s.ordinal   = ordinal;
		s.type      = "hero";
		s.heading   = "Hero " + std::to_string(ordinal);
		s.asset_key = "robot.hero";
		return fx.content.add_section(s);
	}

	bool has_place(editor_fixture& fx, media::place_kind kind, long long id)
	{
		return place_in_manifest(fx, {.kind = kind, .id = id}).has_value();
	}

	// A robot's or sponsor's live row showing robot.hero, as its place says.
	long long showing_image(editor_fixture& fx, media::place_kind kind, long long id)
	{
		if(kind == media::place_kind::robot)
		{
			auto robot           = *fx.content.find_robot_by_id(id);
			robot.hero_asset_key = "robot.hero";
			REQUIRE(fx.content.update_robot(robot));
		}
		else
		{
			auto sponsor           = *fx.content.find_sponsor_by_id(id);
			sponsor.logo_asset_key = "robot.hero";
			REQUIRE(fx.content.update_sponsor(sponsor));
		}
		return id;
	}
} // namespace

TEST_CASE("deleting a page removes its sections' places, and leaves another page's")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"delete-page-places"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page  = fx.add_page("frc", true);
	const auto one   = add_image_section(fx, page, 1);
	const auto two   = add_image_section(fx, page, 2);
	const auto home  = fx.add_page("home", true);
	const auto other = add_image_section(fx, home, 1);
	REQUIRE(fx.seed_described({"robot.hero"}, {described_as(media::place_kind::section, one, "One"),
	                                           described_as(media::place_kind::section, two, "Two"),
	                                           described_as(media::place_kind::section, other, "Home")})
	          .ok);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "delete-page");
	click(*ed, "delete-page-confirm");

	CHECK_FALSE(fx.content.find_page_by_id(page).has_value());
	CHECK_FALSE(has_place(fx, media::place_kind::section, one));
	CHECK_FALSE(has_place(fx, media::place_kind::section, two));
	CHECK(place_in_manifest(fx, section_place(other))->words.alt_text == "Home");
}

TEST_CASE("deleting a robot or a sponsor removes its place, and leaves another's")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"delete-item-places"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");

	SECTION("a robot")
	{
		const auto doomed = showing_image(fx, media::place_kind::robot, add_robot(fx, "rex"));
		const auto kept   = showing_image(fx, media::place_kind::robot, add_robot(fx, "tim"));
		REQUIRE(fx.seed_described({"robot.hero"}, {described_as(media::place_kind::robot, doomed, "Rex"),
		                                           described_as(media::place_kind::robot, kept, "Tim")})
		          .ok);
		auto ctx = fx.context();
		auto ed  = admin::make_robot_editor(doomed, ctx);
		REQUIRE(ed != nullptr);
		click(*ed, "delete-robot");
		click(*ed, "delete-robot-confirm");
		CHECK_FALSE(fx.content.find_robot_by_id(doomed).has_value());
		CHECK_FALSE(has_place(fx, media::place_kind::robot, doomed));
		CHECK(has_place(fx, media::place_kind::robot, kept));
	}
	SECTION("a sponsor")
	{
		const auto doomed = showing_image(fx, media::place_kind::sponsor, add_sponsor(fx));
		const auto kept   = showing_image(fx, media::place_kind::sponsor, add_sponsor(fx));
		REQUIRE(fx.seed_described({"robot.hero"}, {described_as(media::place_kind::sponsor, doomed, "Acme"),
		                                           described_as(media::place_kind::sponsor, kept, "Other")})
		          .ok);
		auto ctx = fx.context();
		auto ed  = admin::make_sponsor_editor(doomed, ctx);
		REQUIRE(ed != nullptr);
		click(*ed, "delete-sponsor");
		click(*ed, "delete-sponsor-confirm");
		CHECK_FALSE(fx.content.find_sponsor_by_id(doomed).has_value());
		CHECK_FALSE(has_place(fx, media::place_kind::sponsor, doomed));
		CHECK(has_place(fx, media::place_kind::sponsor, kept));
	}
}

TEST_CASE("a delete whose place cannot be removed still deletes, and says the words were left")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"delete-item-places-refused"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto doomed = showing_image(fx, media::place_kind::robot, add_robot(fx, "rex"));
	REQUIRE(
	  fx.seed_described({"robot.hero", "gone.image"}, {described_as(media::place_kind::robot, doomed, "Rex")}).ok);
	// An error elsewhere in the image list: a listed file removed by hand.
	std::filesystem::remove(fx.media_root / "img" / "gone.image.png");
	REQUIRE_FALSE(fx.manifest.load().errors.empty());

	auto ctx = fx.context();
	auto ed  = admin::make_robot_editor(doomed, ctx);
	REQUIRE(ed != nullptr);
	click(*ed, "delete-robot");
	click(*ed, "delete-robot-confirm");
	CHECK_FALSE(fx.content.find_robot_by_id(doomed).has_value());
	CHECK(has_place(fx, media::place_kind::robot, doomed));
	const auto html = render(*ed);
	CHECK(html.find("Deleted the robot") != std::string::npos);
	CHECK(
	  html.find("Its image descriptions could not be removed from the image list, but nothing shows them now.") !=
	  std::string::npos);
}

TEST_CASE("deleting a page or robot with no image over an unreadable image list says nothing of descriptions")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"delete-no-image-places"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	add_text_section(fx, page, 1, "Words only");
	const auto robot = add_robot(fx, "rex");
	REQUIRE(fx.seed_described({"robot.hero"}).ok);
	{
		std::ofstream out{fx.media_root / "manifest.json", std::ios::trunc};
		out << "{ not json";
	}
	REQUIRE(fx.manifest.load().parse_failed);

	auto ctx = fx.context();
	SECTION("a page")
	{
		auto ed = admin::make_page_editor("frc", ctx);
		REQUIRE(ed != nullptr);
		click(*ed, "delete-page");
		click(*ed, "delete-page-confirm");
		CHECK_FALSE(fx.content.find_page_by_id(page).has_value());
		CHECK(render(*ed).find("could not be removed") == std::string::npos);
		CHECK(app.internalPath() == admin::path_for(admin::screen::pages));
	}
	SECTION("a robot")
	{
		auto ed = admin::make_robot_editor(robot, ctx);
		REQUIRE(ed != nullptr);
		click(*ed, "delete-robot");
		click(*ed, "delete-robot-confirm");
		CHECK_FALSE(fx.content.find_robot_by_id(robot).has_value());
		CHECK(render(*ed).find("could not be removed") == std::string::npos);
		CHECK(app.internalPath() == admin::path_for(admin::screen::robots));
	}
}

TEST_CASE("a History revert gives a page's sections new ids: an unchanged image keeps its words under the new id")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revert-page-places"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_image_section(fx, page, 1);
	REQUIRE(fx.seed_described({"robot.hero"}, {described_as(media::place_kind::section, section, "The pit")}).ok);
	const auto rev =
	  fx.revisions.record(admin::entity_kind::page, page, admin::to_json(live_of(fx, page)), me, "Changed title");
	auto edited  = *fx.content.find_page_by_id(page);
	edited.title = "Changed";
	REQUIRE(fx.content.update_page(edited));

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	REQUIRE(view != nullptr);
	click(*view, "revert-" + std::to_string(rev));

	const auto sections = fx.content.load_sections(page);
	REQUIRE(sections.size() == 1);
	CHECK(sections.front().id != section);
	CHECK(sections.front().asset_key == "robot.hero");
	CHECK_FALSE(has_place(fx, media::place_kind::section, section));
	const auto moved = place_in_manifest(fx, section_place(sections.front().id));
	REQUIRE(moved.has_value());
	CHECK(moved->image_key == "robot.hero");
	CHECK(moved->words.alt_text == "The pit");
	CHECK(live_images{fx.media}.words_for(section_place(sections.front().id), "robot.hero").has_value());

	const auto loaded = fx.manifest.load();
	CHECK(
	  admin::find_undescribed_places(admin::collect_image_references(fx.content, loaded.document), loaded.document)
	    .empty());
	const auto html = render(*view) + test_support::toast_said();
	CHECK(html.find("restored to revision") != std::string::npos);
	CHECK(html.find("now need") == std::string::npos);
}

TEST_CASE("a History revert to a different image does not carry the old image's words, and says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revert-page-places-other-image"};
	const auto                  me      = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page    = fx.add_page("frc", true);
	const auto                  section = add_image_section(fx, page, 1);
	REQUIRE(fx.seed_described({"robot.hero", "other.image"},
	                          {described_as(media::place_kind::section, section, "The pit")})
	          .ok);
	auto snap                       = live_of(fx, page);
	snap.sections.front().asset_key = "other.image";
	const auto rev = fx.revisions.record(admin::entity_kind::page, page, admin::to_json(snap), me, "Changed image");

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	REQUIRE(view != nullptr);
	click(*view, "revert-" + std::to_string(rev));

	const auto sections = fx.content.load_sections(page);
	REQUIRE(sections.size() == 1);
	CHECK(sections.front().asset_key == "other.image");
	CHECK_FALSE(has_place(fx, media::place_kind::section, section));
	CHECK_FALSE(has_place(fx, media::place_kind::section, sections.front().id));

	const auto loaded = fx.manifest.load();
	const auto undescribed =
	  admin::find_undescribed_places(admin::collect_image_references(fx.content, loaded.document), loaded.document);
	REQUIRE(undescribed.size() == 1);
	CHECK(undescribed.front().owner_id == sections.front().id);
	// The confirmation is a toast; what the coach must still do stays in
	// place, in the screen's note, rather than fading with it.
	CHECK(toasts.said().ends_with("so it can be put back."));
	CHECK(toasts.said().find("needs a description") == std::string::npos);
	auto* const note = find_by_id<Wt::WText>(*view, "history-summary-note");
	REQUIRE(note != nullptr);
	CHECK(note->text().toUTF8() == "1 image on this page now needs a description: Missing descriptions lists it.");
	CHECK(note->attributeValue("role") == "status");
	CHECK_FALSE(note->isHidden());
}

TEST_CASE("a History revert with two removed places on one image gives neither's words to anything")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revert-page-places-ambiguous"};
	const auto                  me     = fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto                  page   = fx.add_page("frc", true);
	const auto                  first  = add_image_section(fx, page, 1);
	const auto                  second = add_image_section(fx, page, 2);
	REQUIRE(fx.seed_described({"robot.hero"}, {described_as(media::place_kind::section, first, "First words"),
	                                           described_as(media::place_kind::section, second, "Second words")})
	          .ok);
	// The snapshot keeps one of the two sections: which place's words it
	// should take cannot be told.
	auto snap = live_of(fx, page);
	snap.sections.pop_back();
	const auto rev =
	  fx.revisions.record(admin::entity_kind::page, page, admin::to_json(snap), me, "Added a section");

	auto ctx  = fx.context();
	auto view = admin::make_history_view(ctx);
	REQUIRE(view != nullptr);
	click(*view, "revert-" + std::to_string(rev));

	const auto sections = fx.content.load_sections(page);
	REQUIRE(sections.size() == 1);
	CHECK_FALSE(has_place(fx, media::place_kind::section, first));
	CHECK_FALSE(has_place(fx, media::place_kind::section, second));
	CHECK_FALSE(has_place(fx, media::place_kind::section, sections.front().id));

	const auto loaded = fx.manifest.load();
	const auto undescribed =
	  admin::find_undescribed_places(admin::collect_image_references(fx.content, loaded.document), loaded.document);
	REQUIRE(undescribed.size() == 1);
	CHECK(undescribed.front().owner_id == sections.front().id);
	CHECK((render(*view) + test_support::toast_said()).find("1 image on this page now needs a description") !=
	      std::string::npos);
}

// ── The item revision (working-copy spec, "What raises the item revision") ──
// A publish, an unpublish, a History revert and a re-point each move the item
// on, so a working copy begun before is stale; stale_copy_refusal says so in
// the spec's words, and nothing before.

namespace
{
	// The signed-in person's working copy of the page, typed from live.
	admin::unsaved_copy start_page_copy(editor_fixture& fx, long long page)
	{
		admin::draft_payload base;
		base.snapshot_json = admin::to_json(live_of(fx, page));
		auto snap          = live_of(fx, page);
		snap.page.title    = "Typed in the copy";
		admin::draft_payload typed;
		typed.snapshot_json = admin::to_json(snap);
		REQUIRE(fx.drafts.store_working(fx.session.user_id, admin::entity_kind::page, page, typed, base, 0).outcome ==
		        admin::store_outcome::stored);
		const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page);
		REQUIRE(copy.has_value());
		return *copy;
	}

	constexpr auto stale_page = "This page changed since you started editing. Discard your changes to start again "
	                            "from the current version.";
} // namespace

TEST_CASE("an unpublish moves the page on, and a copy begun before is stale", "[item_revision]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revision-unpublish"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", true);
	const auto copy = start_page_copy(fx, page);
	const auto was  = fx.drafts.item_revision(admin::entity_kind::page, page);
	CHECK_FALSE(admin::stale_copy_refusal(fx.drafts, copy, "page").has_value());

	auto ctx = fx.context();
	REQUIRE(admin::unpublish_page(ctx, page));
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, page) == was + 1);
	CHECK(admin::stale_copy_refusal(fx.drafts, copy, "page") == std::optional<std::string>{stale_page});

	// Already off: nothing written, nothing raised.
	REQUIRE_FALSE(admin::unpublish_page(ctx, page));
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, page) == was + 1);
}

TEST_CASE("a publish moves the page on, and a copy begun before is stale", "[item_revision]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revision-publish"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	// Off the site with no draft: Publish puts it back as it stands, so no
	// draft's discard raises the revision for it.
	const auto page = fx.add_page("frc", false);
	const auto copy = start_page_copy(fx, page);
	const auto was  = fx.drafts.item_revision(admin::entity_kind::page, page);
	CHECK_FALSE(admin::stale_copy_refusal(fx.drafts, copy, "page").has_value());

	auto ctx = fx.context();
	REQUIRE(admin::publish_page_draft(ctx, page).outcome == admin::publish_outcome::published);
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, page) == was + 1);
	CHECK(admin::stale_copy_refusal(fx.drafts, copy, "page") == std::optional<std::string>{stale_page});
}

TEST_CASE("a publish whose content step fails does not move the page on", "[item_revision]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revision-publish-fails"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto page = fx.add_page("frc", false);
	const auto copy = start_page_copy(fx, page);
	const auto was  = fx.drafts.item_revision(admin::entity_kind::page, page);

	auto                 ctx = fx.context();
	admin::publish_hooks hooks;
	hooks.during_content = [] { throw std::runtime_error{"the content write fails"}; };
	REQUIRE(admin::publish_page_draft(ctx, page, hooks).outcome == admin::publish_outcome::content_failed);
	CHECK(fx.drafts.item_revision(admin::entity_kind::page, page) == was);
	CHECK_FALSE(admin::stale_copy_refusal(fx.drafts, copy, "page").has_value());
}

TEST_CASE("a robot's unpublish and publish move it on, and its refusal says robot", "[item_revision]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fx{"revision-items"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto robot = add_robot(fx, "rex");
	auto       ctx   = fx.context();

	admin::draft_payload base;
	base.snapshot_json = admin::to_json(*fx.content.find_robot_by_id(robot));
	auto typed_robot   = *fx.content.find_robot_by_id(robot);
	typed_robot.name   = "Rex, typed";
	admin::draft_payload typed;
	typed.snapshot_json = admin::to_json(typed_robot);
	REQUIRE(fx.drafts.store_working(fx.session.user_id, admin::entity_kind::robot, robot, typed, base, 0).outcome ==
	        admin::store_outcome::stored);
	const auto copy = *fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::robot, robot);
	CHECK_FALSE(admin::stale_copy_refusal(fx.drafts, copy, "robot").has_value());

	const auto was = fx.drafts.item_revision(admin::entity_kind::robot, robot);
	REQUIRE(admin::unpublish_robot(ctx, robot));
	CHECK(fx.drafts.item_revision(admin::entity_kind::robot, robot) == was + 1);
	CHECK(admin::stale_copy_refusal(fx.drafts, copy, "robot") ==
	      std::optional<std::string>{"This robot changed since you started editing. Discard your changes to start "
	                                 "again from the current version."});
	REQUIRE(admin::publish_robot_draft(ctx, robot, {}, admin::expect_no_draft).outcome ==
	        admin::publish_outcome::published);
	CHECK(fx.drafts.item_revision(admin::entity_kind::robot, robot) == was + 2);
}
