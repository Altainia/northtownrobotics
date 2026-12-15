#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/admin_routes.hpp"
#include "admin/draft_changes.hpp"
#include "admin/draft_changes_view.hpp"
#include "admin/live_payload.hpp"
#include "admin/review_comment.hpp"
#include "tasks/mentions.hpp"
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
	CHECK(count(html, "1 section unchanged — <span class=\"changes-fold-show\">Show</span>"
	                  "<span class=\"changes-fold-hide\">Hide</span>") == 2);
	// A box holding only changed words is tagged "Changed".
	CHECK(html.find(">Changed<") != std::string::npos);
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

TEST_CASE("changes view: a submission's address under the page's former slug still opens it",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();
	auto       ctx   = fx.context();
	const auto draft = fx.drafts.find(admin::entity_kind::page, fx.page_id);
	REQUIRE(draft.has_value());
	const auto live = admin::live_payload(ctx, admin::entity_kind::page, fx.page_id, &draft->payload);
	REQUIRE(live.has_value());
	REQUIRE(fx.drafts.save(admin::entity_kind::page, fx.page_id, draft->payload, draft->version, fx.user_id, 0, {},
	                       admin::submission_record{.live = *live, .submitter = fx.user_id}) ==
	        admin::draft_save::saved);

	// The page's slug changes after the link was written.
	auto page = fx.content.find_page_by_id(fx.page_id);
	REQUIRE(page.has_value());
	page->slug = "frc-team";
	REQUIRE(fx.content.update_page(*page));
	REQUIRE_FALSE(fx.content.find_page("frc").has_value());

	const auto old = admin::make_page_changes("frc", ctx, {.of = admin::changes_of::submission, .number = 1});
	REQUIRE(old != nullptr);
	CHECK(render(*old).find("<u>third</u>") != std::string::npos);
	// Only a submission's address: the draft's follows the slug of now.
	CHECK(admin::make_page_changes("frc", ctx, draft_view()) == nullptr);
	CHECK(admin::make_page_changes("frc", ctx, {.of = admin::changes_of::submission, .number = 2}) == nullptr);
	CHECK(admin::make_page_changes("fr", ctx, {.of = admin::changes_of::submission, .number = 1}) == nullptr);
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

TEST_CASE("changes view: a hostile item name is escaped on the \"Of the …\" line", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	const std::string          name = "Tim " + std::string{hostile};

	robot_entry robot;
	robot.slug         = "tim";
	robot.name         = name;
	robot.season       = "2024";
	robot.description  = "A robot.";
	const auto r_id    = fx.content.add_robot(robot);
	auto       r_copy  = robot;
	r_copy.id          = r_id;
	r_copy.description = "A fast robot.";

	sponsor_entry sponsor;
	sponsor.name      = name;
	sponsor.tier      = "gold";
	sponsor.url       = "https://acme.example";
	const auto s_id   = fx.content.add_sponsor(sponsor);
	auto       s_copy = sponsor;
	s_copy.id         = s_id;
	s_copy.url        = "https://acme.example/robots";

	event_entry event;
	event.title       = name;
	event.location    = "The gym";
	event.season      = 2027;
	event.all_day     = true;
	event.starts_at   = Wt::WDateTime{Wt::WDate{2027, 1, 9}};
	const auto e_id   = fx.content.add_event(event);
	auto       e_copy = event;
	e_copy.id         = e_id;
	e_copy.location   = "The cafeteria";

	const auto check = [&](admin::entity_kind kind, long long id, const std::string& json, const std::string& noun) {
		admin::draft_payload payload;
		payload.snapshot_json = json;
		REQUIRE(fx.drafts.save(kind, id, payload, std::nullopt, fx.user_id, 0) == admin::draft_save::saved);
		const auto widget = admin::make_item_changes(kind, id, fx.context(), draft_view());
		REQUIRE(widget != nullptr);
		const auto html = render(*widget);
		INFO(html);
		const auto line = html.find("id=\"changes-subject\"");
		REQUIRE(line != std::string::npos);
		const auto subject = html.substr(line, html.find("</p>", line) - line);
		CHECK(subject.find("Of the " + noun + " “Tim &lt;script&gt;alert(1)&lt;/script&gt; &amp; ") !=
		      std::string::npos);
		CHECK(subject.find("<script") == std::string::npos);
		CHECK(escaped(html));
	};
	check(admin::entity_kind::robot, r_id, admin::to_json(r_copy), "robot");
	check(admin::entity_kind::sponsor, s_id, admin::to_json(s_copy), "sponsor");
	check(admin::entity_kind::event, e_id, admin::to_json(e_copy), "event");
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

TEST_CASE("changes view: a working copy that cannot be read, with no draft, is said alone", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	admin::draft_payload       broken;
	broken.snapshot_json = "not a snapshot";
	REQUIRE(fx.drafts.store_working(fx.user_id, admin::entity_kind::page, fx.page_id, broken, {}, 0).outcome ==
	        admin::store_outcome::stored);
	REQUIRE_FALSE(fx.drafts.find(admin::entity_kind::page, fx.page_id).has_value());

	const auto widget = admin::make_page_changes("frc", fx.context(), {.of = admin::changes_of::mine});
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(html.find(">Your unsaved edits could not be read.<") != std::string::npos);
	CHECK(html.find("showing the draft") == std::string::npos);
	CHECK(html.find("There is no draft; nothing differs from the site.") != std::string::npos);
}

// ── Images and albums as cards (draft changes and review spec, "Albums and
// images: changes first") ───────────────────────────────────────────────────
namespace
{
	// A robot showing `live_hero`, with a draft showing `draft_hero` placed
	// with `draft_alt`. The image list holds `keys`, the live hero's place
	// described "Old hero words".
	long long robot_with_hero_draft(changes_fixture& fx, const std::vector<std::string>& keys,
	                                const std::string& live_hero, const std::string& draft_hero,
	                                const std::string& draft_alt, bool published = true)
	{
		robot_entry r;
		r.slug           = "tim";
		r.name           = "Tim";
		r.season         = "2024";
		r.hero_asset_key = live_hero;
		r.published      = published;
		const auto id    = fx.content.add_robot(r);
		REQUIRE(fx.seed_described(keys, {media::place_entry{.key       = {.kind = media::place_kind::robot, .id = id},
		                                                    .image_key = live_hero,
		                                                    .words     = {.alt_text = "Old hero words"}}})
		          .ok);
		auto draft           = r;
		draft.id             = id;
		draft.hero_asset_key = draft_hero;
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(draft);
		admin::placement place;
		place.where    = "robot-hero";
		place.key      = draft_hero;
		place.alt_text = draft_alt;
		payload.placements.push_back(place);
		REQUIRE(fx.drafts.save(admin::entity_kind::robot, id, payload, std::nullopt, fx.user_id, 0) ==
		        admin::draft_save::saved);
		return id;
	}

	admin::album_photo album_photo(const std::string& key, const std::string& caption = {},
	                               const std::string& alt = {})
	{
		return admin::album_photo{.key = key, .caption = caption, .words = {.alt_text = alt}};
	}
} // namespace

TEST_CASE("changes view: a replaced hero is drawn before and after, side by side, with its words' changes",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	const auto id = robot_with_hero_draft(fx, {"photo.a", "photo.b"}, "photo.a", "photo.b", "New hero words");

	const auto widget = admin::make_item_changes(admin::entity_kind::robot, id, fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(count(html, "class=\"changes-pair") == 1);
	CHECK(html.find("img/photo.a.png") != std::string::npos);
	CHECK(html.find("img/photo.b.png") != std::string::npos);
	CHECK(html.find("On the site") != std::string::npos);
	CHECK(html.find("In the draft") != std::string::npos);
	CHECK(html.find(">Replaced<") != std::string::npos);
	CHECK(html.find("<s>Old</s>") != std::string::npos);
	CHECK(html.find("<u>New</u>") != std::string::npos);
	// Each side's picture described by its own place's words.
	CHECK(html.find("alt=\"Old hero words\"") != std::string::npos);
	CHECK(html.find("alt=\"New hero words\"") != std::string::npos);
	// Each picture opens the full-screen viewer, built once with the view.
	CHECK(count(html, "id=\"changes-photo-dialog\"") == 1);
	CHECK(html.find("This image was deleted") == std::string::npos);
}

namespace
{
	// The tags of every box's heading, in order.
	std::vector<std::string> box_tags(const std::string& html)
	{
		std::vector<std::string> out;
		for(auto at = html.find("class=\"changes-box-heading\""); at != std::string::npos;
		    at      = html.find("class=\"changes-box-heading\"", at + 1))
		{
			const auto end     = html.find("</h2>", at);
			const auto heading = html.substr(at, end - at);
			const auto close   = heading.rfind("</span>");
			const auto open    = heading.rfind('>', close);
			out.push_back(heading.substr(open + 1, close - open - 1));
		}
		return out;
	}
} // namespace

TEST_CASE("changes view: a box holding one kind of change is tagged by that kind", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	// Only the hero replaced: the robot's details box holds one Replaced card.
	const auto id = robot_with_hero_draft(fx, {"photo.a", "photo.b"}, "photo.a", "photo.b", "New hero words");

	const auto widget = admin::make_item_changes(admin::entity_kind::robot, id, fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(box_tags(html) == std::vector<std::string>{"Replaced"});
}

TEST_CASE("changes view: a section whose only change is an added image is tagged Added", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	REQUIRE(fx.seed_described({"photo.new"}, {}).ok);
	const auto       first = fx.content.load_sections(fx.page_id)[0].id;
	admin::placement place;
	place.where    = "section:" + std::to_string(first);
	place.key      = "photo.new";
	place.alt_text = "A new photo";
	save_page_draft(fx, fx.page_id,
	                [&](admin::page_snapshot& snap) {
		                for(auto& s: snap.sections)
		                {
			                if(s.id == first)
			                {
				                s.asset_key = "photo.new";
			                }
		                }
	                },
	                {place});

	const auto widget = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(box_tags(html) == std::vector<std::string>{"Added"});
}

TEST_CASE("changes view: an image the image list no longer has says it was deleted", "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	// photo.gone is live but not listed: deleted since.
	const auto id = robot_with_hero_draft(fx, {"photo.b"}, "photo.gone", "photo.b", "New hero words");

	const auto widget = admin::make_item_changes(admin::entity_kind::robot, id, fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(html.find("This image was deleted") != std::string::npos);
	CHECK(html.find("img/photo.b.png") != std::string::npos);
	CHECK(html.find("photo.gone.png") == std::string::npos);
}

TEST_CASE("changes view: a drafter sees a withheld image as the stand-in on both sides, with no words",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	// An unpublished robot: nothing published shows either photo.
	const auto id           = robot_with_hero_draft(fx, {"photo.a", "photo.staff"}, "photo.a", "photo.staff",
	                                                "Secret words about a coach", false);
	fx.session.capabilities = auth::to_set(auth::capability::draft_content);

	const auto widget = admin::make_item_changes(admin::entity_kind::robot, id, fx.context(), draft_view());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(count(html, "class=\"changes-pair") == 1);
	CHECK(count(html, "Photo not shown to you") == 2);
	CHECK(html.find("photo.a.png") == std::string::npos);
	CHECK(html.find("photo.staff.png") == std::string::npos);
	CHECK(html.find("Secret words") == std::string::npos);
	CHECK(html.find("Old hero words") == std::string::npos);
}

namespace
{
	// A gallery section (the first) whose album "build" a draft changes:
	// Live:  s1 b rm c s2 w rp u1 u2
	// Draft: s2 b c s1 w' rp2 u1 u2 ad
	// Answers the gallery section.
	section_entry seed_album_draft(changes_fixture& fx)
	{
		const std::vector<admin::album_photo> live{album_photo("s1", "Kickoff"),
		                                           album_photo("b"),
		                                           album_photo("rm", "Gone"),
		                                           album_photo("c"),
		                                           album_photo("s2", "Robot reveal"),
		                                           album_photo("w", "Old words"),
		                                           album_photo("rp"),
		                                           album_photo("u1"),
		                                           album_photo("u2")};
		const std::vector<admin::album_photo> drafted{album_photo("s2", "Robot reveal"),
		                                              album_photo("b"),
		                                              album_photo("c"),
		                                              album_photo("s1", "Kickoff"),
		                                              album_photo("w", "New words"),
		                                              album_photo("rp2", "Fresh"),
		                                              album_photo("u1"),
		                                              album_photo("u2"),
		                                              album_photo("ad", "Added", "An added photo")};

		media::manifest_document doc;
		for(const auto* key: {"s1", "b", "rm", "c", "s2", "w", "rp", "rp2", "u1", "u2", "ad"})
		{
			fx.write_media_file(std::string{"img/"} + key + ".png");
			doc.assets.push_back(asset_entry{.id = 0, .key = key, .path = std::string{"img/"} + key + ".png"});
		}
		int ordinal = 0;
		for(const auto& p: live)
		{
			doc.media_items.push_back(media_item_entry{.id        = 0,
			                                           .year      = 2025,
			                                           .album     = "build",
			                                           .caption   = p.caption,
			                                           .asset_key = p.key,
			                                           .ordinal   = ++ordinal,
			                                           .words     = {.decorative = true}});
		}
		REQUIRE(fx.seed_manifest(doc).ok);
		const auto sections = fx.content.load_sections(fx.page_id);
		auto       gallery  = sections[0];
		gallery.type        = "gallery";
		gallery.heading     = "Build season";
		gallery.asset_key   = "build";
		REQUIRE(fx.content.update_section(gallery));
		auto live_state = live;
		for(auto& p: live_state)
		{
			p.words.decorative = true;
		}
		auto draft_state = drafted;
		for(auto& p: draft_state)
		{
			if(p.words.alt_text.empty())
			{
				p.words.decorative = true;
			}
		}
		save_page_draft(fx, fx.page_id, {}, {},
		                {admin::album_state{.album = "build", .base = live_state, .photos = draft_state}});

		return gallery;
	}
} // namespace

TEST_CASE("changes view: an album's changes as cards in album order, the moves, and the whole album",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	const auto                 gallery = seed_album_draft(fx);

	std::vector<std::string> asked;
	const auto               widget = admin::make_page_changes(
    "frc", fx.context(), draft_view(), [&](Wt::WContainerWidget*, const std::string& id) { asked.push_back(id); });
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(html.find("Gallery · “Build season” — 4 changes, 2 moved, 4 unchanged") != std::string::npos);
	// The cards, in album order, each with its heading and kind.
	const auto removed  = html.find("was photo 3 of 9");
	const auto words    = html.find("Photo 5 of 9 — same picture");
	const auto replaced = html.find("Photo 6 of 9<");
	const auto added    = html.find("Photo 9 of 9<");
	REQUIRE(removed != std::string::npos);
	REQUIRE(words != std::string::npos);
	REQUIRE(replaced != std::string::npos);
	REQUIRE(added != std::string::npos);
	CHECK(removed < words);
	CHECK(words < replaced);
	CHECK(replaced < added);
	CHECK(count(html, "class=\"changes-photo-card") == 4);
	CHECK(html.find(">Removed<") != std::string::npos);
	CHECK(html.find(">Words changed<") != std::string::npos);
	CHECK(html.find(">Replaced<") != std::string::npos);
	CHECK(html.find(">Added<") != std::string::npos);
	CHECK(count(html, "class=\"changes-pair") == 1);
	CHECK(html.find("<u>An added photo</u>") != std::string::npos);
	// One line for the moves.
	CHECK(html.find("Photo 5 → 1 (“Robot reveal”), photo 1 → 4 (“Kickoff”)") != std::string::npos);
	// The album as it will be, in its own region named by its heading, the
	// changed tiles marked and labelled.
	CHECK(html.find(">The whole album as it will be<") != std::string::npos);
	CHECK(html.find("role=\"region\"") != std::string::npos);
	CHECK(count(html, "class=\"changes-strip-tile") == 9);
	CHECK(count(html, "data-change=\"moved\"") == 2);
	CHECK(count(html, "data-change=\"words-changed\"") == 1);
	CHECK(count(html, "data-change=\"replaced\"") == 1);
	CHECK(count(html, "data-change=\"added\"") == 1);
	CHECK(count(html, "data-change=") == 5);
	// The ids of the cards (never a key), one comment hook per card, and
	// one for the moves.
	const auto album_id = "section-" + std::to_string(gallery.id) + "-album";
	CHECK(html.find("id=\"" + admin::change_anchor(admin::album_photo_id(album_id, "rp2", 1)) + "\"") !=
	      std::string::npos);
	CHECK(asked.size() == 5);
	CHECK(std::ranges::count(asked, album_id + "-moves") == 1);
	// Each picture described by its own side's words: the added photo's
	// alt text.
	CHECK(html.find("alt=\"An added photo\"") != std::string::npos);
}

TEST_CASE("changes view: a drafter's album card never names a withheld key, and left-out photos are counted",
          "[draft_changes_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	// The live album shows "a" on the published page (visible to a drafter);
	// the draft adds "staff.jane-smith" (listed, shown by nothing published)
	// and "secret.unlisted", which the image list lacks.
	media::manifest_document doc;
	for(const auto* key: {"a", "staff.jane-smith"})
	{
		fx.write_media_file(std::string{"img/"} + key + ".png");
		doc.assets.push_back(asset_entry{.id = 0, .key = key, .path = std::string{"img/"} + key + ".png"});
	}
	doc.media_items.push_back(media_item_entry{.id        = 0,
	                                           .year      = 2025,
	                                           .album     = "build",
	                                           .caption   = "",
	                                           .asset_key = "a",
	                                           .ordinal   = 1,
	                                           .words     = {.decorative = true}});
	REQUIRE(fx.seed_manifest(doc).ok);
	auto gallery      = fx.content.load_sections(fx.page_id)[0];
	gallery.type      = "gallery";
	gallery.heading   = "Build season";
	gallery.asset_key = "build";
	REQUIRE(fx.content.update_section(gallery));
	const std::vector<admin::album_photo> live{
	  admin::album_photo{.key = "a", .caption = {}, .words = {.decorative = true}}};
	auto drafted = live;
	drafted.push_back(
	  admin::album_photo{.key = "staff.jane-smith", .caption = "Jane", .words = {.alt_text = "Jane at work"}});
	drafted.push_back(admin::album_photo{.key = "secret.unlisted", .caption = {}, .words = {.decorative = true}});
	save_page_draft(fx, fx.page_id, {}, {}, {admin::album_state{.album = "build", .base = live, .photos = drafted}});

	fx.session.capabilities = auth::to_set(auth::capability::draft_content);
	std::vector<std::string> asked;
	const auto               drafter = admin::make_page_changes(
    "frc", fx.context(), draft_view(), [&](Wt::WContainerWidget*, const std::string& id) { asked.push_back(id); });
	REQUIRE(drafter != nullptr);
	const auto html = render(*drafter);
	INFO(html);
	CHECK(html.find("Photo 2 of 2") != std::string::npos);
	CHECK(html.find("Photo not shown to you") != std::string::npos);
	CHECK(html.find("jane") == std::string::npos);
	CHECK(html.find("Jane") == std::string::npos);
	CHECK(html.find("staff") == std::string::npos);
	CHECK(html.find("secret") == std::string::npos);
	CHECK(html.find("1 photo the draft adds") != std::string::npos);
	for(const auto& id: asked)
	{
		CHECK(id.find("jane") == std::string::npos);
	}

	// A coach is told the left-out key.
	fx.session.capabilities = auth::to_set(auth::capability::administer_site);
	const auto coach        = admin::make_page_changes("frc", fx.context(), draft_view());
	REQUIRE(coach != nullptr);
	CHECK(render(*coach).find("secret.unlisted") != std::string::npos);
}

// ── "Comment on this change" (Task 11) ──────────────────────────────────────

namespace
{
	// The item's draft submitted as Submit for review does: a submission
	// numbered after the last, with the live payload it was compared with.
	int submit_draft(changes_fixture& fx, admin::entity_kind kind, long long id)
	{
		const auto ctx   = fx.context();
		const auto draft = fx.drafts.find(kind, id);
		REQUIRE(draft.has_value());
		const auto live = admin::live_payload(ctx, kind, id, &draft->payload);
		REQUIRE(live.has_value());
		REQUIRE(fx.drafts.save(kind, id, draft->payload, draft->version, fx.user_id, 0, {},
		                       admin::submission_record{.live = *live, .submitter = fx.user_id}) ==
		        admin::draft_save::saved);
		return fx.drafts.submissions(kind, id).back().number;
	}

	// The path segment /tasks/<id>/comment/<n>/<segment> names a change by.
	std::string segment_of(const std::string& change_id)
	{
		return admin::change_anchor(change_id).substr(std::string_view{"change-"}.size());
	}

	tasks::review_of page_review(const changes_fixture& fx)
	{
		return tasks::review_of{"page", fx.page_id};
	}
} // namespace

TEST_CASE("review comment: the view asks about exactly the changes a quote is made for", "[review_comment]")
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
		                snap.page.title = "A new title";
	                },
	                {place});

	auto                     ctx = fx.context();
	std::vector<std::string> asked;
	REQUIRE(admin::make_page_changes("frc", ctx, draft_view(), [&](Wt::WContainerWidget*, const std::string& id) {
		        asked.push_back(id);
	        }) != nullptr);
	const auto draft = fx.drafts.find(admin::entity_kind::page, fx.page_id);
	REQUIRE(draft.has_value());
	const auto live = admin::live_payload(ctx, admin::entity_kind::page, fx.page_id, &draft->payload);
	REQUIRE(live.has_value());
	std::vector<std::string> targets;
	for(const auto& t:
	    admin::comment_targets(admin::changes_for_view(ctx, admin::entity_kind::page, *live, draft->payload)))
	{
		targets.push_back(t.id);
		CHECK_FALSE(t.quote.empty());
		// No photo's words, ever.
		CHECK(t.quote.find("New words") == std::string::npos);
	}
	std::ranges::sort(asked);
	std::ranges::sort(targets);
	CHECK(asked == targets);
	CHECK(asked.size() == 4);
}

TEST_CASE("review comment: a text change is quoted by its field and words, linked into its submission's view",
          "[review_comment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();
	const auto number = submit_draft(fx, admin::entity_kind::page, fx.page_id);
	REQUIRE(number == 1);
	auto       ctx  = fx.context();
	const auto body = "section-" + std::to_string(fx.content.load_sections(fx.page_id)[1].id) + "-body";

	const auto prefill = admin::review_comment_prefill(ctx, page_review(fx), 1, segment_of(body));
	REQUIRE(prefill.has_value());
	CHECK(*prefill == "> Section 2, Body — removed “fourth”, added “third”\n\n[See this change]"
	                  "(https://northtownrobotics.com/admin/pages/frc/changes/submission/1#" +
	                    admin::change_anchor(body) + ")");

	// Anything else is the 404: a submission the page has not had, a change
	// it does not have, a kind that does not read, another item.
	CHECK_FALSE(admin::review_comment_prefill(ctx, page_review(fx), 2, segment_of(body)).has_value());
	CHECK_FALSE(admin::review_comment_prefill(ctx, page_review(fx), 1, "section-999-body").has_value());
	CHECK_FALSE(admin::review_comment_prefill(ctx, page_review(fx), 1, "").has_value());
	CHECK_FALSE(admin::review_comment_prefill(ctx, {"nonsense", fx.page_id}, 1, segment_of(body)).has_value());
	CHECK_FALSE(admin::review_comment_prefill(ctx, {"page", fx.page_id + 50}, 1, segment_of(body)).has_value());

	// Someone on the board who may not open the changes is not quoted them.
	fx.session.capabilities = auth::capabilities_for(auth::role::student);
	CHECK_FALSE(admin::review_comment_prefill(fx.context(), page_review(fx), 1, segment_of(body)).has_value());
}

TEST_CASE("review comment: a long text change is cut, and Markdown in it is quoted as typed", "[review_comment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	std::string                longer;
	for(int i = 0; i < 80; ++i)
	{
		longer += "word" + std::to_string(i) + " ";
	}
	save_page_draft(fx, fx.page_id, [&](admin::page_snapshot& snap) {
		snap.sections[1].body = longer + "*not* [a](link)\nsecond line";
	});
	submit_draft(fx, admin::entity_kind::page, fx.page_id);
	const auto body    = "section-" + std::to_string(fx.content.load_sections(fx.page_id)[1].id) + "-body";
	const auto prefill = admin::review_comment_prefill(fx.context(), page_review(fx), 1, segment_of(body));
	REQUIRE(prefill.has_value());
	const auto quote = prefill->substr(0, prefill->find("\n\n"));
	INFO(quote);
	CHECK(quote.starts_with("> Section 2, Body — "));
	CHECK(quote.find("…”") != std::string::npos);
	CHECK(quote.find('\n') == std::string::npos);
}

TEST_CASE("review comment: a long quote is cut between words inside its quote marks, which it keeps",
          "[review_comment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	// Words a cut inside would show: "w12x" cut is "w12" or "w1", never a
	// whole word.
	std::string longer;
	for(int i = 0; i < 120; ++i)
	{
		longer += "w" + std::to_string(i) + "x ";
	}
	save_page_draft(fx, fx.page_id, [&](admin::page_snapshot& snap) { snap.sections[1].body = longer; });
	submit_draft(fx, admin::entity_kind::page, fx.page_id);
	const auto body    = "section-" + std::to_string(fx.content.load_sections(fx.page_id)[1].id) + "-body";
	const auto prefill = admin::review_comment_prefill(fx.context(), page_review(fx), 1, segment_of(body));
	REQUIRE(prefill.has_value());
	const auto quote = prefill->substr(0, prefill->find("\n\n"));
	INFO(quote);
	const std::string_view close = "…”";
	REQUIRE(quote.ends_with(close));
	const auto open = quote.rfind("added “");
	REQUIRE(open != std::string::npos);
	const auto words = quote.substr(open + std::string_view{"added “"}.size(),
	                                quote.size() - close.size() - open - std::string_view{"added “"}.size());
	REQUIRE_FALSE(words.empty());
	CHECK(words.back() != ' ');
	// Cut after a whole word, never inside one.
	const auto last = words.substr(words.rfind(' ') + 1);
	CHECK(last.starts_with("w"));
	CHECK(longer.find(" " + last + " ") != std::string::npos);
	std::size_t points = 0;
	for(const char c: quote)
	{
		points += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
	}
	CHECK(points <= admin::quote_limit + 2);
}

TEST_CASE("review comment: a photo is quoted by its position, never by its caption or description",
          "[review_comment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	const auto                 gallery = seed_album_draft(fx);
	submit_draft(fx, admin::entity_kind::page, fx.page_id);
	auto       ctx      = fx.context();
	const auto album_id = "section-" + std::to_string(gallery.id) + "-album";

	const auto quote = [&](const std::string& id) {
		const auto prefill = admin::review_comment_prefill(ctx, page_review(fx), 1, segment_of(id));
		REQUIRE(prefill.has_value());
		return prefill->substr(0, prefill->find("\n\n"));
	};
	const auto replaced = quote(admin::album_photo_id(album_id, "rp2", 1));
	CHECK(replaced == "> Photo 6 of 9, replaced");
	CHECK(quote(admin::album_photo_id(album_id, "w", 1)) == "> Photo 5 of 9, words changed");
	CHECK(quote(admin::album_photo_id(album_id, "ad", 1)) == "> Photo 9 of 9, added");
	CHECK(quote(admin::album_photo_id(album_id, "rm", 1)) == "> Photo 3 of 9, removed");
	const auto moves = quote(album_id + "-moves");
	CHECK(moves == "> Photos moved: 5 → 1, 1 → 4");
	for(const auto& q: {replaced, moves})
	{
		for(const auto* words: {"Fresh", "New words", "Old words", "An added photo", "Kickoff", "Robot reveal", "rp2"})
		{
			CHECK(q.find(words) == std::string::npos);
		}
	}
}

TEST_CASE("review comment: the view links each change to the review task's comment box", "[review_comment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	fx.draft_third_place();
	submit_draft(fx, admin::entity_kind::page, fx.page_id);
	const auto body     = "section-" + std::to_string(fx.content.load_sections(fx.page_id)[1].id) + "-body";
	const auto sub_view = admin::changes_which{.of = admin::changes_of::submission, .number = 1};

	// No review task: nothing to comment on.
	CHECK(render(*admin::make_page_changes("frc", fx.context(), sub_view)).find("Comment on this change") ==
	      std::string::npos);

	const auto task =
	  fx.tasks_store.submit_review(page_review(fx), "Review: Draft of the FRC page", "", fx.user_id, {fx.user_id});
	REQUIRE(task.has_value());
	const auto path = admin::comment_path(task->id, 1, body);
	CHECK(path == "/tasks/" + std::to_string(task->id) + "/comment/1/" + segment_of(body));
	// A page link, as the test environment spells one: relative.
	const auto href = "href=\"" + path.substr(1) + "\"";

	const auto submission_html = render(*admin::make_page_changes("frc", fx.context(), sub_view));
	CHECK(submission_html.find("Comment on this change") != std::string::npos);
	CHECK(submission_html.find(href) != std::string::npos);

	// The draft view is the latest submission while the draft equals it.
	const auto draft_html = render(*admin::make_page_changes("frc", fx.context(), draft_view()));
	CHECK(draft_html.find(href) != std::string::npos);

	// Once the draft differs, its view has nothing a submission can quote.
	save_page_draft(fx, fx.page_id, [](admin::page_snapshot& snap) { snap.sections[0].body = "Body 1, changed."; });
	CHECK(render(*admin::make_page_changes("frc", fx.context(), draft_view())).find("Comment on this change") ==
	      std::string::npos);
	CHECK(render(*admin::make_page_changes("frc", fx.context(), sub_view)).find(href) != std::string::npos);
}

TEST_CASE("review comment: a name in quoted words reads as typed but mentions nobody when posted",
          "[review_comment]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	changes_fixture            fx;
	save_page_draft(fx, fx.page_id, [](admin::page_snapshot& snap) {
		snap.sections[1].body = "We placed fourth at the regional, thanks to @Coach Rivera and @Sam.";
	});
	submit_draft(fx, admin::entity_kind::page, fx.page_id);
	const auto body    = "section-" + std::to_string(fx.content.load_sections(fx.page_id)[1].id) + "-body";
	const auto prefill = admin::review_comment_prefill(fx.context(), page_review(fx), 1, segment_of(body));
	REQUIRE(prefill.has_value());
	INFO(*prefill);
	// "@" then U+2060 WORD JOINER: drawn as "@Sam", matched by no name.
	CHECK(prefill->find("@\u2060Coach Rivera") != std::string::npos);
	CHECK(prefill->find("@\u2060Sam") != std::string::npos);
	const std::vector<tasks::roster_entry> roster{{.id = fx.user_id, .display_name = "Coach Rivera"},
	                                              {.id = 77, .display_name = "Sam"}};
	CHECK(tasks::parse_mentions(*prefill, roster, 999).empty());
	// The same words typed would have mentioned both.
	CHECK(tasks::parse_mentions("@Coach Rivera and @Sam", roster, 999).size() == 2);
}
