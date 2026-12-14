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

namespace
{
	// Words a person typed, carrying markup.
	constexpr std::string_view hostile = "<script>alert(1)</script> & \"q\"";

	bool escaped(const std::string& html)
	{
		return html.find("<script") == std::string::npos && html.find("&lt;script&gt;") != std::string::npos &&
		       html.find("&amp;") != std::string::npos;
	}

	// The image list holding `keys`, with `section` showing `live_key` live,
	// its place described.
	void seed_section_image(changes_fixture& fx, long long section, const std::vector<std::string>& keys,
	                        const std::string& live_key)
	{
		REQUIRE(fx.seed_described(keys, {media::place_entry{.key = {.kind = media::place_kind::section, .id = section},
		                                                    .image_key = live_key,
		                                                    .words     = {.alt_text = "Live words"}}})
		          .ok);
		auto s = fx.content.load_sections(fx.page_id);
		for(auto& one: s)
		{
			if(one.id == section)
			{
				one.asset_key = live_key;
				REQUIRE(fx.content.update_section(one));
			}
		}
	}
} // namespace

TEST_CASE("changes view: everything a person typed is escaped", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	auto                       page = *fx.content.find_page("frc");
	page.title                      = "Title " + std::string{hostile};
	REQUIRE(fx.content.update_page(page));
	const std::string link = "https://example.org/?a=<script>x</script>&b=\"q\"";
	save_page_draft(fx, fx.page_id, [&](admin::page_snapshot& snap) {
		for(auto& s: snap.sections)
		{
			if(s.body == "We placed fourth at the regional.")
			{
				s.heading = "Heading " + std::string{hostile} + " <b>bold</b>";
				s.body    = "We placed [fourth](" + link + ") at the " + std::string{hostile} + " regional.";
			}
		}
	});

	const auto widget = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	// The format note names the link, and the "Of the page" line the title.
	CHECK(html.find("made a link to") != std::string::npos);
	CHECK(html.find("Of the page") != std::string::npos);
	CHECK(escaped(html));
	// A field's runs, on their own: markup typed in the Heading is words,
	// never elements (Wt's own filter would drop a <script>, but not a <b>).
	// A Markdown body's inline markup is not words at all (cmark reads it).
	const auto heading = html.find("-heading\" class=\"changes-field\"");
	REQUIRE(heading != std::string::npos);
	const auto runs = html.substr(heading, html.find("</div></div>", heading) - heading);
	CHECK(runs.find("<u>&lt;script&gt;alert(1)&lt;/script&gt; &amp; \"q\" &lt;b&gt;bold&lt;/b&gt;</u>") !=
	      std::string::npos);
	CHECK(runs.find("<b>") == std::string::npos);
	CHECK(html.find("<u>alert(1) &amp; \"q\" ") != std::string::npos);
}

TEST_CASE("changes view: a drafter never sees the words of an image they may not see", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	const auto                 sections = fx.content.load_sections(fx.page_id);
	// Listed, but nothing published shows photo.staff: not a drafter's.
	REQUIRE(fx.seed_described({"photo.staff"}).ok);
	admin::placement place;
	place.where    = "section:" + std::to_string(sections[0].id);
	place.key      = "photo.staff";
	place.alt_text = "Secret words about a coach";
	save_page_draft(fx, fx.page_id, [](admin::page_snapshot& snap) { snap.sections[0].asset_key = "photo.staff"; },
	                {place});

	fx.session.capabilities = auth::to_set(auth::capability::draft_content);
	const auto drafter      = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(drafter != nullptr);
	const auto html = render(*drafter);
	CHECK(html.find("Photo not shown to you") != std::string::npos);
	CHECK(html.find("Secret words") == std::string::npos);

	// A coach sees them.
	fx.session.capabilities = auth::to_set(auth::capability::administer_site);
	const auto coach        = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(coach != nullptr);
	const auto coach_html = render(*coach);
	CHECK(coach_html.find("Secret words") != std::string::npos);
	CHECK(coach_html.find("Photo not shown to you") == std::string::npos);
}

TEST_CASE("changes view: a sponsor's and an event's fields", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;

	sponsor_entry sponsor;
	sponsor.name          = "Acme";
	sponsor.tier          = "gold";
	sponsor.url           = "https://acme.example";
	const auto sponsor_id = fx.content.add_sponsor(sponsor);
	auto       drafted    = sponsor;
	drafted.id            = sponsor_id;
	drafted.url           = "https://acme.example/robots";
	admin::draft_payload sponsor_payload;
	sponsor_payload.snapshot_json = admin::to_json(drafted);
	REQUIRE(fx.drafts.save(admin::entity_kind::sponsor, sponsor_id, sponsor_payload, std::nullopt, fx.user_id, 0) ==
	        admin::draft_save::saved);
	const auto sponsor_view =
	  admin::make_item_changes(admin::entity_kind::sponsor, sponsor_id, fx.context(), draft_view());
	REQUIRE(sponsor_view != nullptr);
	const auto sponsor_html = render(*sponsor_view);
	INFO(sponsor_html);
	CHECK(sponsor_html.find("Of the sponsor “Acme”") != std::string::npos);
	CHECK(sponsor_html.find("Sponsor details") != std::string::npos);
	CHECK(sponsor_html.find(">Website<") != std::string::npos);
	CHECK(sponsor_html.find("<u>") != std::string::npos);

	event_entry event;
	event.title         = "Kickoff";
	event.location      = "The gym";
	event.season        = 2027;
	event.all_day       = true;
	event.starts_at     = Wt::WDateTime{Wt::WDate{2027, 1, 9}};
	const auto event_id = fx.content.add_event(event);
	auto       changed  = event;
	changed.id          = event_id;
	changed.location    = "The cafeteria";
	admin::draft_payload event_payload;
	event_payload.snapshot_json = admin::to_json(changed);
	REQUIRE(fx.drafts.save(admin::entity_kind::event, event_id, event_payload, std::nullopt, fx.user_id, 0) ==
	        admin::draft_save::saved);
	const auto event_view =
	  admin::make_item_changes(admin::entity_kind::event, event_id, fx.context(), draft_view());
	REQUIRE(event_view != nullptr);
	const auto event_html = render(*event_view);
	INFO(event_html);
	CHECK(event_html.find("Of the event “Kickoff”") != std::string::npos);
	CHECK(event_html.find(">Location<") != std::string::npos);
	CHECK(event_html.find("<s>gym</s>") != std::string::npos);
	CHECK(event_html.find("<u>cafeteria</u>") != std::string::npos);
	CHECK(event_html.find("id=\"changes-back\" href=\"admin/events/" + std::to_string(event_id) + "\"") !=
	      std::string::npos);
}

TEST_CASE("changes view: one comment hook per change a reviewer would comment on", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	const auto                 sections = fx.content.load_sections(fx.page_id);
	seed_section_image(fx, sections[1].id, {"photo.a", "photo.b"}, "photo.a");
	admin::placement place;
	place.where    = "section:" + std::to_string(sections[1].id);
	place.key      = "photo.b";
	place.alt_text = "New words";
	save_page_draft(fx, fx.page_id,
	                [&](admin::page_snapshot& snap) {
		                // The third section moved first and its body edited; the second's
		                // image replaced, with new words.
		                for(auto& s: snap.sections)
		                {
			                if(s.id == sections[2].id)
			                {
				                s.ordinal = -1;
				                s.body    = "Body 3, edited.";
			                }
			                if(s.id == sections[1].id)
			                {
				                s.asset_key = "photo.b";
			                }
		                }
		                std::ranges::sort(snap.sections, {}, &section_entry::ordinal);
	                },
	                {place});

	std::vector<std::string> asked;
	const auto               widget = admin::make_page_changes(
    "frc", fx.context(), draft_view(), [&](Wt::WContainerWidget*, const std::string& id) { asked.push_back(id); });
	REQUIRE(widget != nullptr);
	INFO(render(*widget));
	const auto moved = "section-" + std::to_string(sections[2].id);
	const auto image = "section-" + std::to_string(sections[1].id) + "-image";
	CHECK(std::ranges::count(asked, moved) == 1);
	CHECK(std::ranges::count(asked, moved + "-body") == 1);
	CHECK(std::ranges::count(asked, image) == 1);
	CHECK(asked.size() == 3);
}

TEST_CASE("changes view: a working copy that cannot be read is said, and the draft shown", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();
	admin::draft_payload broken;
	broken.snapshot_json = "not a snapshot";
	REQUIRE(fx.drafts.store_working(fx.user_id, admin::entity_kind::page, fx.page_id, broken, {}, 0).outcome ==
	        admin::store_outcome::stored);

	const auto widget = admin::make_page_changes("frc", fx.context(), {.of = admin::changes_of::mine});
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("Your unsaved edits could not be read; showing the draft.") != std::string::npos);
	CHECK(html.find("Changes in the draft") != std::string::npos);
	CHECK(html.find("<s>fourth</s>") != std::string::npos);
}
