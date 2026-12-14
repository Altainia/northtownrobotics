#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/admin_routes.hpp"
#include "admin/draft_changes_view.hpp"
#include "admin/live_payload.hpp"
#include "admin_test_fixture.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"

// The changes view (draft changes and review spec, "Text: inline, word by
// word"): /admin/<kind>/<item>/changes, /changes/draft and
// /changes/submission/<n>.
namespace
{
	std::size_t count(const std::string& haystack, const std::string& needle)
	{
		std::size_t found = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
		{
			++found;
		}
		return found;
	}

	// A published page with three text sections, the middle one's body the
	// one a draft changes.
	struct changes_fixture: editor_fixture
	{
		long long page_id{0};
		long long user_id{0};

		changes_fixture(): editor_fixture{"draft-changes-view"}
		{
			user_id = sign_in_as(auth::role::coach, "coach", "Coach Rivera");
			page_id = add_page("frc", true);
			for(int i = 1; i <= 3; ++i)
			{
				const auto id = add_section(page_id, i, "text");
				auto       s  = content.load_sections(page_id);
				for(auto& one: s)
				{
					if(one.id == id)
					{
						one.heading = "Heading " + std::to_string(i);
						one.body    = i == 2 ? "We placed fourth at the regional." : "Body " + std::to_string(i) + ".";
						REQUIRE(content.update_section(one));
					}
				}
			}
		}

		void draft_third_place()
		{
			save_page_draft(*this, page_id, [](admin::page_snapshot& snap) {
				for(auto& s: snap.sections)
				{
					if(s.body == "We placed fourth at the regional.")
					{
						s.body = "We placed third at the regional.";
					}
				}
			});
		}
	};

	admin::changes_which draft_view()
	{
		return {.of = admin::changes_of::draft};
	}
} // namespace

TEST_CASE("changes view: one body word changed is struck and added inline, the rest folded",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();

	const auto widget = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("Changes in the draft") != std::string::npos);
	CHECK(count(html, "class=\"changes-section") == 1);
	CHECK(html.find("<s>fourth</s>") != std::string::npos);
	CHECK(html.find("<u>third</u>") != std::string::npos);
	CHECK(html.find("removed: ") != std::string::npos);
	CHECK(html.find("added: ") != std::string::npos);
	CHECK(html.find("Section 2 · Text · “Heading 2”") != std::string::npos);
	CHECK(html.find(">Body<") != std::string::npos);
	// The unchanged sections fold where they are, one before and one after.
	CHECK(count(html, "1 section unchanged — Show") == 2);
	CHECK(html.find("<details") != std::string::npos);
	// The change carries its anchor.
	CHECK(html.find("id=\"" +
	                admin::change_anchor("section-" + std::to_string(fx.content.load_sections(fx.page_id)[1].id)) +
	                "-body\"") != std::string::npos);
	CHECK(html.find("This draft changes nothing.") == std::string::npos);
}

TEST_CASE("changes view: the comment hook is asked for each change", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();

	std::vector<std::string> asked;
	const auto               widget = admin::make_page_changes(
    "frc", fx.context(), draft_view(), [&](Wt::WContainerWidget*, const std::string& id) { asked.push_back(id); });
	REQUIRE(widget != nullptr);
	REQUIRE(asked.size() == 1);
	CHECK(asked.front().ends_with("-body"));
}

TEST_CASE("changes view: a draft that changes nothing says so", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	save_page_draft(fx, fx.page_id);

	const auto widget = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("This draft changes nothing.") != std::string::npos);
	CHECK(html.find("changes-section") == std::string::npos);
}

TEST_CASE("changes view: /changes shows the viewer's own working copy first", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();
	auto ctx  = fx.context();
	auto copy = admin::live_payload(ctx, admin::entity_kind::page, fx.page_id);
	REQUIRE(copy.has_value());
	auto snap = admin::page_from_json(copy->snapshot_json);
	REQUIRE(snap.has_value());
	snap->page.title    = "Title frc again";
	copy->snapshot_json = admin::to_draft_json(*snap);
	REQUIRE(fx.drafts.store_working(fx.user_id, admin::entity_kind::page, fx.page_id, *copy, {}, 0).outcome ==
	        admin::store_outcome::stored);

	const auto mine = admin::make_page_changes("frc", ctx, {.of = admin::changes_of::mine});
	REQUIRE(mine != nullptr);
	const auto html = render(*mine);
	CHECK(html.find("Changes in your unsaved edits") != std::string::npos);
	CHECK(html.find("<u> again</u>") != std::string::npos);
	CHECK(html.find("<s>fourth</s>") == std::string::npos);

	// /changes/draft is still the draft.
	const auto draft = admin::make_page_changes("frc", ctx, draft_view());
	REQUIRE(draft != nullptr);
	CHECK(render(*draft).find("<s>fourth</s>") != std::string::npos);
}

TEST_CASE("changes view: /changes/draft with no draft, and a submission that does not exist, are the 404",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	auto                       ctx = fx.context();
	CHECK(admin::make_page_changes("frc", ctx, draft_view()) == nullptr);
	CHECK(admin::make_page_changes("nope", ctx, {.of = admin::changes_of::mine}) == nullptr);

	// A submission: the stored submitted payload against the stored live one.
	const auto live = admin::live_payload(ctx, admin::entity_kind::page, fx.page_id);
	REQUIRE(live.has_value());
	auto submitted = *live;
	auto snap      = admin::page_from_json(submitted.snapshot_json);
	REQUIRE(snap.has_value());
	snap->sections[1].body  = "We placed third at the regional.";
	submitted.snapshot_json = admin::to_draft_json(*snap);
	REQUIRE(fx.drafts.save(admin::entity_kind::page, fx.page_id, submitted, std::nullopt, fx.user_id, 0, {},
	                       admin::submission_record{.live = *live, .submitter = fx.user_id}) ==
	        admin::draft_save::saved);

	CHECK(admin::make_page_changes("frc", ctx, {.of = admin::changes_of::submission, .number = 7}) == nullptr);
	const auto first = admin::make_page_changes("frc", ctx, {.of = admin::changes_of::submission, .number = 1});
	REQUIRE(first != nullptr);
	const auto html = render(*first);
	CHECK(html.find("Changes submitted ") != std::string::npos);
	CHECK(html.find(" by Coach Rivera") != std::string::npos);
	CHECK(html.find("<s>fourth</s>") != std::string::npos);
}

TEST_CASE("changes view: a viewer without draft_content or administer_site gets the 404", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();
	fx.session.capabilities = auth::to_set(auth::capability::upload_photos);
	auto ctx                = fx.context();
	CHECK(admin::make_page_changes("frc", ctx, draft_view()) == nullptr);
	CHECK(admin::make_page_changes("frc", ctx, {.of = admin::changes_of::mine}) == nullptr);

	fx.session.capabilities = auth::to_set(auth::capability::draft_content);
	CHECK(admin::make_page_changes("frc", fx.context(), draft_view()) != nullptr);
}

TEST_CASE("changes view: a robot's fields", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	robot_entry                r;
	r.slug            = "tim";
	r.name            = "Tim";
	r.season          = "2024";
	r.description     = "A fast robot.";
	r.published       = true;
	const auto id     = fx.content.add_robot(r);
	auto       draft  = r;
	draft.id          = id;
	draft.description = "A very fast robot.";
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(draft);
	REQUIRE(fx.drafts.save(admin::entity_kind::robot, id, payload, std::nullopt, fx.user_id, 0) ==
	        admin::draft_save::saved);

	const auto widget = admin::make_item_changes(admin::entity_kind::robot, id, fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("<u>very </u>") != std::string::npos);
	CHECK(html.find(">Description<") != std::string::npos);
	CHECK(admin::make_item_changes(admin::entity_kind::robot, id + 100, fx.context(), draft_view()) == nullptr);
}

TEST_CASE("changes view: paths, anchors and the drafter's route gate", "[draft_changes_view]")
{
	using admin::changes_of;
	CHECK(admin::changes_path(admin::entity_kind::page, "frc", {.of = changes_of::mine}) ==
	      "/admin/pages/frc/changes");
	CHECK(admin::changes_path(admin::entity_kind::robot, "4", {.of = changes_of::draft}) ==
	      "/admin/robots/4/changes/draft");
	CHECK(admin::changes_path(admin::entity_kind::event, "9", {.of = changes_of::submission, .number = 3}) ==
	      "/admin/events/9/changes/submission/3");
	CHECK(admin::changes_path(admin::entity_kind::sponsor, "2", {.of = changes_of::mine}) ==
	      "/admin/sponsors/2/changes");

	CHECK(admin::change_anchor("section-12-body") == "change-section-12-body");
	// A raw image key is kept apart and spelled only in id-safe characters.
	const auto odd = admin::change_anchor("section-12-album-photo x/é_1-2");
	CHECK(odd.find(' ') == std::string::npos);
	CHECK(odd.find('/') == std::string::npos);
	CHECK(odd != admin::change_anchor("section-12-album-photo_x/é_1-2"));
	for(const char c: odd)
	{
		CHECK(((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
		       c == '.'));
	}

	using admin::admin_access;
	CHECK(admin::may_open(admin_access::drafter, "/admin/pages/frc/changes"));
	CHECK(admin::may_open(admin_access::drafter, "/admin/pages/frc/changes/draft"));
	CHECK(admin::may_open(admin_access::drafter, "/admin/robots/4/changes/submission/12"));
	CHECK_FALSE(admin::may_open(admin_access::drafter, "/admin/robots/4/changes/submission/0"));
	CHECK_FALSE(admin::may_open(admin_access::drafter, "/admin/robots/4/changes/submission/"));
	CHECK_FALSE(admin::may_open(admin_access::drafter, "/admin/pages/frc/changes/x"));
	CHECK_FALSE(admin::may_open(admin_access::uploader, "/admin/pages/frc/changes"));

	CHECK(admin::parse_changes_tail("/changes").has_value());
	CHECK(admin::parse_changes_tail("/changes/submission/2")->number == 2);
	CHECK_FALSE(admin::parse_changes_tail("/changes/").has_value());
	CHECK_FALSE(admin::parse_changes_tail("/changes/submission/02").has_value());
}
