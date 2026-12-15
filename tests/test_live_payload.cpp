#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>

#include "admin/album_state.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/live_payload.hpp"
#include "admin/page_editor.hpp"
#include "admin/event_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin/sponsor_editor.hpp"
#include "admin_test_fixture.hpp"
#include "auth/role.hpp"

// admin::live_payload: the payload of an item as it is live, which is what
// the editor builds as its base when there is no draft.
namespace
{
	media::place_entry described(media::place_kind kind, long long id, const std::string& image,
	                             const std::string& alt)
	{
		return {.key = {.kind = kind, .id = id}, .image_key = image, .words = {.alt_text = alt}};
	}

	// `payload` stored as this person's working copy, with a raw field only a
	// stored copy can hold (neither of these editors has a picker that does
	// not read), so the form drawn from it serializes to something other than
	// the stored copy and the next store is a real comparison with the base.
	void store_as_copy(editor_fixture& fx, admin::entity_kind kind, long long id, admin::draft_payload payload)
	{
		payload.raw_fields["test-marker"] = "not from the form";
		REQUIRE(fx.drafts.store_working(fx.session.user_id, kind, id, payload, {}, 0).outcome ==
		        admin::store_outcome::stored);
	}

	// The editor, drawn over that copy, stores what its form holds
	// (working_copy.js's request): the store ends the copy only when the form
	// serializes to the editor's own base, which it builds over live.
	bool editor_takes_as_its_base(editor_fixture& fx, Wt::WWidget& editor, const std::string& form_id,
	                              admin::entity_kind kind, long long id)
	{
		auto* const form = find_by_id<admin::working_form>(editor, form_id);
		REQUIRE(form != nullptr);
		form->store_requested().emit(1);
		return !fx.drafts.find_unsaved(fx.session.user_id, kind, id).has_value();
	}
} // namespace

TEST_CASE("live_payload: a page with no draft is the editor's base")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-page"};
	fx.sign_in_as(auth::role::coach);
	const auto page           = fx.add_page("frc", true);
	const auto text           = fx.add_section(page, 1, "text");
	const auto plain          = fx.add_section(page, 2, "text");
	auto       section        = fx.content.load_sections(page);
	section.front().heading   = "Build";
	section.front().body      = "We **build**.";
	section.front().asset_key = "photo.build";
	REQUIRE(fx.content.update_section(section.front()));
	REQUIRE(
	  fx.seed_described({"photo.build"}, {described(media::place_kind::section, text, "photo.build", "A build")})
	    .ok);
	(void)plain;

	auto       ctx    = fx.context();
	const auto loaded = admin::live_payload(ctx, admin::entity_kind::page, page);
	REQUIRE(loaded.has_value());

	// The editor's base, from the pieces its read builds it from: the live
	// page and its sections in a draft's snapshot form, the live words of
	// each image place.
	const admin::page_draft_base base{
	  .page_id = page, .live_sections = fx.content.load_sections(page), .draft_sections = std::nullopt};
	const admin::page_snapshot snap{*fx.content.find_page_by_id(page), base.live_sections};
	CHECK(loaded->snapshot_json == admin::to_draft_json(snap));
	const auto words = admin::with_live_words(ctx, {}, admin::page_image_places(snap));
	REQUIRE(words.size() == 1);
	CHECK(words.front().alt_text == "A build");
	CHECK(loaded->placements == words);
	CHECK(loaded->album_states.empty());
	CHECK(loaded->raw_fields.empty());

	// And the editor itself, over a working copy holding exactly that,
	// finds it its base.
	store_as_copy(fx, admin::entity_kind::page, page, *loaded);
	auto ed = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(editor_takes_as_its_base(fx, *ed, "page-editor-form", admin::entity_kind::page, page));
}

TEST_CASE("live_payload: a gallery's live album is a state whose base and photos are the album")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-gallery"};
	fx.sign_in_as(auth::role::coach);
	const auto page    = fx.add_page("frc", true);
	auto       gallery = fx.content.load_sections(page);
	fx.add_section(page, 1, "gallery");
	gallery                   = fx.content.load_sections(page);
	gallery.front().asset_key = "build";
	REQUIRE(fx.content.update_section(gallery.front()));

	media::manifest_document doc;
	for(const std::string key: {"photo.a", "photo.b"})
	{
		fx.write_media_file("img/" + key + ".png");
		doc.assets.push_back(asset_entry{.id = 0, .key = key, .path = "img/" + key + ".png", .width = 0, .height = 0});
	}
	doc.media_items.push_back(
	  media_item_entry{.album = "build", .caption = "First", .asset_key = "photo.a", .ordinal = 1});
	doc.media_items.push_back(
	  media_item_entry{.album = "build", .caption = "Second", .asset_key = "photo.b", .ordinal = 2});
	REQUIRE(fx.seed_manifest(doc).ok);

	auto       ctx    = fx.context();
	const auto loaded = admin::live_payload(ctx, admin::entity_kind::page, page);
	REQUIRE(loaded.has_value());
	REQUIRE(loaded->album_states.size() == 1);
	const auto& state = loaded->album_states.front();
	CHECK(state.album == "build");
	REQUIRE(state.photos.size() == 2);
	CHECK(state.photos[0].key == "photo.a");
	CHECK(state.photos[0].caption == "First");
	CHECK(state.photos[1].key == "photo.b");
	CHECK(state.base == state.photos);

	// The editor prunes a state equal to live: the copy is still its base.
	store_as_copy(fx, admin::entity_kind::page, page, *loaded);
	auto ed = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	CHECK(editor_takes_as_its_base(fx, *ed, "page-editor-form", admin::entity_kind::page, page));
}

TEST_CASE("live_payload: given the draft, the live album of every album the draft shows")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-draft-albums"};
	fx.sign_in_as(auth::role::coach);
	const auto page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");

	media::manifest_document doc;
	fx.write_media_file("img/photo.a.png");
	doc.assets.push_back(asset_entry{.id = 0, .key = "photo.a", .path = "img/photo.a.png", .width = 0, .height = 0});
	doc.media_items.push_back(
	  media_item_entry{.album = "build-2025", .caption = "First", .asset_key = "photo.a", .ordinal = 1});
	REQUIRE(fx.seed_manifest(doc).ok);

	// A draft adding a gallery section of an album live shows nowhere.
	admin::page_snapshot snap{*fx.content.find_page_by_id(page), fx.content.load_sections(page)};
	section_entry        gallery;
	gallery.id        = -1;
	gallery.page_id   = page;
	gallery.type      = "gallery";
	gallery.asset_key = "build-2025";
	snap.sections.push_back(gallery);
	const admin::draft_payload draft{.snapshot_json = admin::to_draft_json(snap)};

	auto ctx = fx.context();
	CHECK(admin::live_payload(ctx, admin::entity_kind::page, page)->album_states.empty());
	const auto loaded = admin::live_payload(ctx, admin::entity_kind::page, page, &draft);
	REQUIRE(loaded.has_value());
	REQUIRE(loaded->album_states.size() == 1);
	CHECK(loaded->album_states.front().album == "build-2025");
	REQUIRE(loaded->album_states.front().photos.size() == 1);
	CHECK(loaded->album_states.front().photos.front().key == "photo.a");
}

TEST_CASE("live_payload: a robot with no draft is the editor's base")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-robot"};
	fx.sign_in_as(auth::role::coach);
	robot_entry r;
	r.name           = "Tim";
	r.slug           = "tim-2026";
	r.year           = 2026;
	r.description    = "A robot.";
	r.hero_asset_key = "robot.tim";
	r.published      = false;
	r.id             = fx.content.add_robot(r);
	REQUIRE(fx.seed_described({"robot.tim"}, {described(media::place_kind::robot, r.id, "robot.tim", "Tim")}).ok);

	auto       ctx    = fx.context();
	const auto loaded = admin::live_payload(ctx, admin::entity_kind::robot, r.id);
	REQUIRE(loaded.has_value());

	const admin::item_draft_base<robot_entry> base{.live = *fx.content.find_robot_by_id(r.id)};
	CHECK(loaded->snapshot_json == admin::to_draft_json(base.live));
	const auto words = admin::with_live_words(ctx, {}, admin::item_image_places(base.live));
	REQUIRE(words.size() == 1);
	CHECK(loaded->placements == words);
	// Its gallery: the album its slug names, empty here.
	REQUIRE(loaded->album_states.size() == 1);
	CHECK(loaded->album_states.front().album == "tim-2026");
	CHECK(loaded->album_states.front().photos.empty());

	store_as_copy(fx, admin::entity_kind::robot, r.id, *loaded);
	auto ed = admin::make_robot_editor(r.id, ctx);
	REQUIRE(ed != nullptr);
	CHECK(editor_takes_as_its_base(fx, *ed, "robot-editor-form", admin::entity_kind::robot, r.id));
}

TEST_CASE("live_payload: a sponsor with no draft is the editor's base")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-sponsor"};
	fx.sign_in_as(auth::role::coach);
	sponsor_entry s;
	s.name           = "Acme";
	s.tier           = "gold";
	s.url            = "https://acme.example";
	s.logo_asset_key = "sponsor.acme";
	s.id             = fx.content.add_sponsor(s);
	REQUIRE(
	  fx.seed_described({"sponsor.acme"}, {described(media::place_kind::sponsor, s.id, "sponsor.acme", "Acme")}).ok);

	auto       ctx    = fx.context();
	const auto loaded = admin::live_payload(ctx, admin::entity_kind::sponsor, s.id);
	REQUIRE(loaded.has_value());

	const admin::item_draft_base<sponsor_entry> base{.live = *fx.content.find_sponsor_by_id(s.id)};
	CHECK(loaded->snapshot_json == admin::to_draft_json(base.live));
	const auto words = admin::with_live_words(ctx, {}, admin::item_image_places(base.live));
	REQUIRE(words.size() == 1);
	CHECK(words.front().alt_text == "Acme");
	CHECK(loaded->placements == words);
	CHECK(loaded->album_states.empty());

	store_as_copy(fx, admin::entity_kind::sponsor, s.id, *loaded);
	auto ed = admin::make_sponsor_editor(s.id, ctx);
	REQUIRE(ed != nullptr);
	CHECK(editor_takes_as_its_base(fx, *ed, "sponsor-editor-form", admin::entity_kind::sponsor, s.id));
}

TEST_CASE("live_payload: an event with no draft is the editor's base")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-event"};
	fx.sign_in_as(auth::role::coach);
	event_entry e;
	e.title        = "Kickoff";
	e.location     = "The gym";
	e.description  = "The season starts.";
	e.season       = 2027;
	e.starts_at    = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{9, 0}};
	e.ends_at      = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{15, 0}};
	e.has_end_time = true;
	e.id           = fx.content.add_event(e);

	auto       ctx    = fx.context();
	const auto loaded = admin::live_payload(ctx, admin::entity_kind::event, e.id);
	REQUIRE(loaded.has_value());

	const admin::item_draft_base<event_entry> base{.live = *fx.content.find_event_by_id(e.id)};
	CHECK(loaded->snapshot_json == admin::to_draft_json(base.live));
	CHECK(loaded->placements.empty());
	CHECK(loaded->album_states.empty());

	store_as_copy(fx, admin::entity_kind::event, e.id, *loaded);
	auto ed = admin::make_event_editor(e.id, ctx);
	REQUIRE(ed != nullptr);
	CHECK(editor_takes_as_its_base(fx, *ed, "event-editor-form", admin::entity_kind::event, e.id));
}

TEST_CASE("live_payload: an item that does not exist has none")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"live-payload-missing"};
	auto                       ctx = fx.context();
	CHECK_FALSE(admin::live_payload(ctx, admin::entity_kind::page, 404).has_value());
	CHECK_FALSE(admin::live_payload(ctx, admin::entity_kind::robot, 404).has_value());
	CHECK_FALSE(admin::live_payload(ctx, admin::entity_kind::sponsor, 404).has_value());
	CHECK_FALSE(admin::live_payload(ctx, admin::entity_kind::event, 404).has_value());
}
