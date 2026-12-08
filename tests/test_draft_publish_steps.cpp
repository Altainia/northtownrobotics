#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "admin_test_fixture.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_publish_steps.hpp"
#include "auth/capability.hpp"

// The publish sequence's shared steps (Part B: one sequence for every kind),
// driven without a page: plan_media reads only the keys it is handed and the
// payload, media_step's undo puts the image list back, and run_publish runs a
// kind's ops in the one order.

namespace
{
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

	void seed_listed_image(editor_fixture& fx)
	{
		fx.write_media_file("img/robot-hero.png");
		media::manifest_document doc;
		doc.assets.push_back(asset_entry{.id = 0, .key = "robot.hero", .path = "img/robot-hero.png",
		                                 .alt_text = "The robot", .credit = {}, .width = 0, .height = 0});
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

	admin::placement hero_placement(const std::string& key, const std::string& alt, bool from_tray)
	{
		return admin::placement{.where     = "robot-hero",
		                        .key       = key,
		                        .alt_text  = alt,
		                        .credit    = "Ava",
		                        .caption   = {},
		                        .from_tray = from_tray};
	}

	long long sign_in_coach(editor_fixture& fx)
	{
		const auto coach = fx.users.create_user("coach", "Coach Rivera", auth::role::coach, auth::actor::system());
		REQUIRE(coach.has_value());
		REQUIRE(sign_in_for_test(fx.users, coach->user_id, fx.session));
		return coach->user_id;
	}

	// A kind that is not a page: one robot-shaped item whose content is a
	// string the test holds, and whose hero is a tray photo.
	struct fake_kind
	{
		long long                      id{42};
		admin::draft_entry             draft;
		std::string                    live{"before"};
		std::function<void()>          on_write;
		std::vector<std::string>       calls;

		admin::publish_kind_ops ops(const std::string& hero_key)
		{
			admin::publish_kind_ops o;
			o.read = [this](std::string&) -> std::optional<admin::publish_source>
			{
				calls.emplace_back("read");
				return admin::publish_source{.draft = draft, .from_live = false};
			};
			o.field_refusal = [this]
			{
				calls.emplace_back("field_refusal");
				return std::string{};
			};
			o.used_keys = [this, hero_key]
			{
				calls.emplace_back("used_keys");
				return std::set<std::string>{hero_key};
			};
			o.history = [this]
			{
				calls.emplace_back("history");
				return admin::publish_history{.before_json = "{\"live\":\"" + live + "\"}",
				                              .summary     = "Published the robot"};
			};
			o.write_content = [this](const admin::publish_hooks& hooks)
			{
				calls.emplace_back("write_content");
				if(on_write)
				{
					on_write();
				}
				if(hooks.during_content)
				{
					hooks.during_content();
				}
				live = "after";
			};
			o.live_json = [this] { return "{\"live\":\"" + live + "\"}"; };
			o.after_content = [this]
			{
				calls.emplace_back("after_content");
				return std::string{};
			};
			o.words = {.draft_saved_since        = "saved since",
			           .content_failed           = "content failed",
			           .content_failed_from_live = "content failed, from live",
			           .albums_failed_lead       = "albums failed: ",
			           .published                = "Published the robot."};
			return o;
		}
	};

	// A robot draft placing tray photo `photo` as its hero.
	fake_kind make_kind(editor_fixture& fx, const media::tray_photo& photo, long long by)
	{
		fake_kind k;
		admin::draft_payload payload;
		payload.snapshot_json = "{}";
		payload.placements    = {hero_placement(photo.key, "The robot at the pit", true)};
		REQUIRE(fx.drafts.save(admin::entity_kind::robot, k.id, payload, std::nullopt, by, 0) ==
		        admin::draft_save::saved);
		k.draft = *fx.drafts.find(admin::entity_kind::robot, k.id);
		return k;
	}
} // namespace

TEST_CASE("plan_media lists a tray photo used only by used_keys")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-plan"};
	const auto                 photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto                       ctx   = fx.context();

	admin::draft_payload payload;
	payload.placements = {hero_placement(photo.key, "The robot at the pit", true)};
	const media::manifest_document doc;

	// The robot's hero is the only use: no section, no album change.
	const auto plan = admin::plan_media(ctx, payload, {photo.key}, doc);
	CHECK(plan.refusal.empty());
	REQUIRE(plan.tray.size() == 1);
	CHECK(plan.tray.front().photo.key == photo.key);
	CHECK(plan.tray.front().words.alt_text == "The robot at the pit");
	CHECK(plan.tray.front().words.credit == "Ava");

	// The same placement with its key no longer used puts nothing on the site.
	const auto unused = admin::plan_media(ctx, payload, {}, doc);
	CHECK(unused.refusal.empty());
	CHECK(unused.tray.empty());
}

TEST_CASE("media_step undo unlists the tray photo, and touches no other image")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-undo"};
	seed_listed_image(fx);
	const auto photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto       ctx   = fx.context();

	admin::media_plan plan;
	plan.tray.push_back({photo, {.alt_text = "Students at the pit", .credit = "Ava", .decorative = false}});

	std::string why;
	const auto  step = admin::media_step::apply(ctx, plan, why);
	REQUIRE(step.has_value());
	CHECK(why.empty());
	{
		const auto loaded = fx.manifest.load();
		REQUIRE(listed(loaded, photo.key) != nullptr);
		CHECK(listed(loaded, "robot.hero")->alt_text == "The robot");
	}

	step->undo();
	const auto loaded = fx.manifest.load();
	CHECK(listed(loaded, photo.key) == nullptr);
	REQUIRE(listed(loaded, "robot.hero") != nullptr);
	CHECK(listed(loaded, "robot.hero")->alt_text == "The robot");
	// Back in the tray: its row and its file.
	CHECK(fx.tray.find_by_key(photo.key).has_value());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
}

TEST_CASE("write_place_words writes only the places it is given, and refuses an unmigrated image list")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-place-words"};
	const media::place_key     mine{.kind = media::place_kind::sponsor, .id = 1};
	const media::place_key     other{.kind = media::place_kind::sponsor, .id = 2};
	const media::place_key     gone{.kind = media::place_kind::section, .id = 9};
	auto                       ctx = fx.context();

	SECTION("unmigrated: refused with the sentence, nothing written")
	{
		seed_listed_image(fx);
		const auto before = fx.manifest.load().on_disk_text;
		const auto error  = admin::write_place_words(
		  ctx, {{mine, "robot.hero", {.alt_text = "Mine", .credit = {}, .decorative = false}}}, nullptr);
		CHECK(error == media::unmigrated_sentence);
		CHECK(fx.manifest.load().on_disk_text == before);
	}
	SECTION("migrated: its own places, a removal, and what each held before")
	{
		REQUIRE(fx.seed_described(
		            {"robot.hero"},
		            {{.key = other, .image_key = "robot.hero", .words = {.alt_text = "Other's", .credit = {}, .decorative = false}},
		             {.key = gone, .image_key = "robot.hero", .words = {.alt_text = "Gone's", .credit = {}, .decorative = false}}})
		          .ok);
		std::vector<admin::place_write> previous;
		const std::vector<admin::place_write> writes{
		  {mine, "robot.hero", {.alt_text = {}, .credit = "Ava", .decorative = true}}, {gone, {}, {}}};
		REQUIRE(admin::write_place_words(ctx, writes, &previous).empty());
		const auto places = fx.manifest.load().document.places;
		REQUIRE(places.size() == 2);
		CHECK(std::ranges::find(places, other, &media::place_entry::key)->words.alt_text == "Other's");
		CHECK(std::ranges::find(places, mine, &media::place_entry::key)->words.decorative);
		CHECK(std::ranges::find(places, gone, &media::place_entry::key) == places.end());
		CHECK(previous == std::vector<admin::place_write>{
		                    {mine, {}, {}},
		                    {gone, "robot.hero", {.alt_text = "Gone's", .credit = {}, .decorative = false}}});
	}
}

TEST_CASE("places_after_revert gives a removed place's words only to the one restored section showing its image")
{
	// Pure. A revert gives every section a new id; one removed place on an
	// image moves to the restored section showing that image, unless two
	// restored sections show it, when which one it described cannot be told.
	media::manifest_document doc;
	doc.assets.push_back(asset_entry{.id = 0, .key = "robot.hero", .path = "img/robot-hero.png", .alt_text = {},
	                                 .credit = {}, .width = 0, .height = 0});
	const media::place_key old_place{.kind = media::place_kind::section, .id = 7};
	doc.places.push_back({.key = old_place, .image_key = "robot.hero",
	                      .words = {.alt_text = "The pit", .credit = {}, .decorative = false}});
	const auto image_section = [](long long id) {
		section_entry s;
		s.id        = id;
		s.page_id   = 1;
		s.type      = "hero";
		s.asset_key = "robot.hero";
		return s;
	};

	SECTION("one restored section: it takes the words")
	{
		const auto planned = admin::places_after_revert(doc, {7}, {image_section(20)});
		CHECK(planned.undescribed == 0);
		CHECK(planned.writes ==
		      std::vector<admin::place_write>{
		        {old_place, {}, {}},
		        {{.kind = media::place_kind::section, .id = 20},
		         "robot.hero",
		         {.alt_text = "The pit", .credit = {}, .decorative = false}}});
	}
	SECTION("two restored sections on the one image: neither takes them, both are undescribed")
	{
		const auto planned = admin::places_after_revert(doc, {7}, {image_section(20), image_section(21)});
		CHECK(planned.undescribed == 2);
		CHECK(planned.writes == std::vector<admin::place_write>{{old_place, {}, {}}});
	}
}

TEST_CASE("run_publish records History before writing content")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-history-first"};
	const auto                 coach = sign_in_coach(fx);
	const auto                 photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto                       kind  = make_kind(fx, photo, coach);
	auto                       ctx   = fx.context();

	bool recorded_first = false;
	bool listed_first   = false;
	kind.on_write       = [&]
	{
		const auto history = fx.revisions.history_for(admin::entity_kind::robot, kind.id);
		recorded_first     = history.size() == 1 && history.front().summary == "Published the robot";
		listed_first       = listed(fx.manifest.load(), photo.key) != nullptr;
	};

	const auto result =
	  admin::run_publish(ctx, admin::entity_kind::robot, kind.id, kind.draft.version, {}, kind.ops(photo.key));
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(result.message == "Published the robot.");
	CHECK(result.summary == "Published the robot");
	CHECK(recorded_first);
	CHECK(listed_first);
	CHECK(kind.calls == std::vector<std::string>{"read", "field_refusal", "used_keys", "history", "write_content",
	                                             "after_content"});
	// The tray row left once content named it, and the draft is gone.
	CHECK_FALSE(fx.tray.find_by_key(photo.key).has_value());
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, kind.id).has_value());
}

TEST_CASE("run_publish undoes media when write_content throws")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-content-throws"};
	const auto                 coach = sign_in_coach(fx);
	const auto                 photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto                       kind  = make_kind(fx, photo, coach);
	auto                       ctx   = fx.context();

	kind.on_write = [] { throw std::runtime_error{"the robot row was not updated"}; };

	const auto result = admin::run_publish(ctx, admin::entity_kind::robot, kind.id, std::nullopt, {}, kind.ops(photo.key));
	REQUIRE(result.outcome == admin::publish_outcome::content_failed);
	CHECK(result.message == "content failed");
	CHECK(kind.live == "before");
	// The photo is back in the tray, not in the image list, and nothing ran
	// after the content step.
	CHECK(listed(fx.manifest.load(), photo.key) == nullptr);
	CHECK(fx.tray.find_by_key(photo.key).has_value());
	CHECK(std::filesystem::exists(fx.media_root / "tray" / photo.file));
	CHECK(std::ranges::find(kind.calls, "after_content") == kind.calls.end());
	// The draft is kept, and History's entry stays (a truthful no-op).
	CHECK(fx.drafts.find(admin::entity_kind::robot, kind.id).has_value());
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, kind.id).size() == 1);
}

TEST_CASE("run_publish refuses a draft saved again since the confirmation, before any step")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-stale"};
	const auto                 coach = sign_in_coach(fx);
	const auto                 photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto                       kind  = make_kind(fx, photo, coach);
	auto                       ctx   = fx.context();

	auto stale = admin::run_publish(ctx, admin::entity_kind::robot, kind.id, kind.draft.version + 1, {},
	                                kind.ops(photo.key));
	CHECK(stale.outcome == admin::publish_outcome::refused);
	CHECK(stale.message == "Someone saved this draft again after you asked to publish it, so nothing was published. "
	                       "Look it over, then publish again.");

	auto none = admin::run_publish(ctx, admin::entity_kind::robot, kind.id, admin::expect_no_draft, {},
	                               kind.ops(photo.key));
	CHECK(none.outcome == admin::publish_outcome::refused);
	CHECK(none.message == "saved since");

	CHECK(kind.calls == std::vector<std::string>{"read", "read"});
	CHECK(fx.tray.find_by_key(photo.key).has_value());
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, kind.id).empty());
}

TEST_CASE("run_publish runs after_content when the album step fails, and keeps its sentence")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-albums-fail"};
	const auto                 coach = sign_in_coach(fx);
	seed_listed_image(fx);
	auto ctx = fx.context();

	fake_kind            kind;
	admin::draft_payload payload;
	payload.snapshot_json = "{}";
	payload.album_changes = {admin::album_change{.album = "rex", .key = "robot.hero", .add = true, .caption = {}}};
	payload.placements    = {admin::placement{.where = "album:rex", .key = "robot.hero", .alt_text = "Rex at the pit"}};
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, kind.id, payload, std::nullopt, coach, 0) ==
	        admin::draft_save::saved);
	kind.draft = *fx.drafts.find(admin::entity_kind::robot, kind.id);

	auto ops          = kind.ops("robot.hero");
	ops.after_content = [&kind]
	{
		kind.calls.emplace_back("after_content");
		return std::string{"The gallery moved to rex."};
	};
	const auto result = admin::run_publish(
	  ctx, admin::entity_kind::robot, kind.id, std::nullopt,
	  {.during_content = {}, .before_albums = [] { throw std::runtime_error{"disk full"}; }}, ops);
	REQUIRE(result.outcome == admin::publish_outcome::albums_failed);
	CHECK(result.message == "albums failed: something went wrong saving the image list. The draft now holds only the "
	                        "gallery change; publish it again. The gallery moved to rex.");
	CHECK(kind.calls.back() == "after_content");
	// The draft holds the live item and the album change only.
	const auto kept = fx.drafts.find(admin::entity_kind::robot, kind.id);
	REQUIRE(kept.has_value());
	CHECK(kept->payload.snapshot_json == "{\"live\":\"after\"}");
	CHECK(kept->payload.album_changes.size() == 1);
	// And its placements, so publishing it again describes the photo.
	CHECK(kept->payload.placements == payload.placements);
}

TEST_CASE("run_publish runs after_content before the album step")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-after-before-albums"};
	const auto                 coach = sign_in_coach(fx);
	seed_listed_image(fx);
	auto ctx = fx.context();

	fake_kind            kind;
	admin::draft_payload payload;
	payload.snapshot_json = "{}";
	payload.album_changes = {admin::album_change{.album = "rex", .key = "robot.hero", .add = true, .caption = {}}};
	payload.placements    = {admin::placement{.where = "album:rex", .key = "robot.hero", .alt_text = "Rex at the pit"}};
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, kind.id, payload, std::nullopt, coach, 0) ==
	        admin::draft_save::saved);
	kind.draft = *fx.drafts.find(admin::entity_kind::robot, kind.id);

	// A robot draft's album changes name its new slug: the album must have
	// moved there before they are applied.
	bool moved_first = false;
	const auto result = admin::run_publish(
	  ctx, admin::entity_kind::robot, kind.id, std::nullopt,
	  {.during_content = {},
	   .before_albums  = [&] { moved_first = std::ranges::find(kind.calls, "after_content") != kind.calls.end(); }},
	  kind.ops("robot.hero"));
	REQUIRE(result.outcome == admin::publish_outcome::published);
	CHECK(moved_first);
}

TEST_CASE("an after_content that throws is a sentence in the result, never an exception")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-after-throws"};
	const auto                 coach = sign_in_coach(fx);
	const auto                 photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto                       kind  = make_kind(fx, photo, coach);
	auto                       ctx   = fx.context();

	auto ops                       = kind.ops(photo.key);
	ops.after_content              = []() -> std::string { throw std::runtime_error{"the album move broke"}; };
	ops.words.after_content_failed = "The gallery could not be moved.";

	admin::publish_result result;
	REQUIRE_NOTHROW(result = admin::run_publish(ctx, admin::entity_kind::robot, kind.id, std::nullopt, {}, ops));
	// The content is live, so it is published, and says what did not happen.
	CHECK(result.outcome == admin::publish_outcome::published);
	CHECK(result.message == "Published the robot. The gallery could not be moved.");
	CHECK(kind.live == "after");
	CHECK_FALSE(fx.drafts.find(admin::entity_kind::robot, kind.id).has_value());
}

TEST_CASE("a history() that throws undoes the media step and writes nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx{"steps-history-throws"};
	const auto                 coach = sign_in_coach(fx);
	const auto                 photo = put_in_tray(fx, "photo.2026-12-02-1", "2026-12-02-1.jpg");
	auto                       kind  = make_kind(fx, photo, coach);
	auto                       ctx   = fx.context();

	auto ops    = kind.ops(photo.key);
	ops.history = []() -> admin::publish_history { throw std::runtime_error{"the live row could not be read"}; };

	admin::publish_result result;
	REQUIRE_NOTHROW(result = admin::run_publish(ctx, admin::entity_kind::robot, kind.id, std::nullopt, {}, ops));
	CHECK(result.outcome == admin::publish_outcome::content_failed);
	CHECK(result.message == "content failed");
	CHECK(kind.live == "before");
	CHECK(std::ranges::find(kind.calls, "write_content") == kind.calls.end());
	// The photo is back in the tray, and the draft and History are as they were.
	CHECK(listed(fx.manifest.load(), photo.key) == nullptr);
	CHECK(fx.tray.find_by_key(photo.key).has_value());
	CHECK(fx.drafts.find(admin::entity_kind::robot, kind.id).has_value());
	CHECK(fx.revisions.history_for(admin::entity_kind::robot, kind.id).empty());
}
