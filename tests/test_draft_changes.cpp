#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_changes.hpp"
#include "admin/entity_snapshot.hpp"

// admin::compare: what a draft changes compared with live, over two payloads
// built here, with no database.
namespace
{
	// Every key in the image list.
	admin::item_changes compare_all(admin::entity_kind kind, const admin::draft_payload& live,
	                                const admin::draft_payload& draft)
	{
		return admin::compare(kind, live, draft, [](const std::string&) { return true; });
	}

	section_entry section(long long id, const std::string& type, const std::string& heading, const std::string& body,
	                      const std::string& key = {})
	{
		section_entry s;
		s.id        = id;
		s.page_id   = 7;
		s.type      = type;
		s.heading   = heading;
		s.body      = body;
		s.asset_key = key;
		return s;
	}

	page_entry frc_page(int nav_order = 1)
	{
		page_entry p;
		p.id               = 7;
		p.slug             = "frc";
		p.title            = "FRC";
		p.nav_label        = "FRC";
		p.meta_description = "Our FRC team.";
		p.nav_order        = nav_order;
		p.published        = true;
		return p;
	}

	admin::draft_payload page_payload(const std::vector<section_entry>& sections, int nav_order = 1)
	{
		admin::draft_payload payload;
		// to_json, not to_draft_json: it writes nav_order, which a comparison
		// must not count.
		payload.snapshot_json = admin::to_json(admin::page_snapshot{frc_page(nav_order), sections});
		return payload;
	}

	std::vector<section_entry> four_sections()
	{
		return {section(10, "text", "One", "First body."), section(11, "text", "Two", "Second body."),
		        section(12, "text", "Three", "Third body."), section(13, "text", "Four", "Fourth body.")};
	}

	std::string joined(const std::vector<diff::run>& runs, diff::op kind)
	{
		std::string out;
		for(const auto& r: runs)
		{
			if(r.kind == kind)
			{
				out += r.text;
			}
		}
		return out;
	}

	const admin::field_change* field_named(const std::vector<admin::field_change>& fields, const std::string& name)
	{
		const auto it = std::ranges::find(fields, name, &admin::field_change::field);
		return it == fields.end() ? nullptr : &*it;
	}

	admin::album_photo photo(const std::string& key, const std::string& caption = {}, const std::string& alt = {})
	{
		return admin::album_photo{.key = key, .caption = caption, .words = {.alt_text = alt}};
	}

	// A page with one gallery section (id 20) showing album "build", its live
	// album `live` and the draft's `draft`.
	std::pair<admin::draft_payload, admin::draft_payload> gallery_pair(const std::vector<admin::album_photo>& live,
	                                                                   const std::vector<admin::album_photo>& draft)
	{
		const std::vector<section_entry> sections{section(20, "gallery", "Build season", "", "build")};
		auto                             l = page_payload(sections);
		auto                             d = page_payload(sections);
		l.album_states.push_back(admin::album_state{.album = "build", .base = live, .photos = live});
		d.album_states.push_back(admin::album_state{.album = "build", .base = live, .photos = draft});
		return {l, d};
	}
} // namespace

TEST_CASE("draft_changes: identical payloads are no change")
{
	const auto payload = page_payload(four_sections());
	const auto changes = compare_all(admin::entity_kind::page, payload, payload);
	CHECK(changes.empty());
	CHECK(changes.sections.empty());
	CHECK(changes.unchanged_sections == 4);
}

TEST_CASE("draft_changes: a body word changed is one changed section with the word diff")
{
	auto draft_sections    = four_sections();
	draft_sections[2].body = "Third paragraph.";
	const auto changes =
	  compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft_sections));
	REQUIRE(changes.sections.size() == 1);
	const auto& s = changes.sections.front();
	CHECK(s.kind == admin::change_kind::changed);
	CHECK(s.section_id == 12);
	CHECK(s.position == 3);
	CHECK(s.id == "section-12");
	CHECK(s.type == "Text");
	CHECK(s.heading == "Three");
	REQUIRE(s.fields.size() == 1);
	const auto& body = s.fields.front();
	CHECK(body.field == "Body");
	CHECK(body.markdown);
	CHECK_FALSE(body.spacing_only);
	CHECK(body.before == "Third body.");
	CHECK(body.after == "Third paragraph.");
	CHECK(joined(body.text.runs, diff::op::removed) == "body.");
	CHECK(joined(body.text.runs, diff::op::added) == "paragraph.");
	CHECK(changes.unchanged_sections == 3);
	CHECK_FALSE(changes.empty());
}

TEST_CASE("draft_changes: a section added, removed, moved, and moved and edited")
{
	SECTION("added: a negative id, every field it has added")
	{
		auto draft = four_sections();
		draft.push_back(section(-1, "text", "Five", "Fifth body."));
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		REQUIRE(changes.sections.size() == 1);
		const auto& s = changes.sections.front();
		CHECK(s.kind == admin::change_kind::added);
		CHECK(s.section_id == -1);
		CHECK(s.position == 5);
		CHECK(s.id == "section-new-1");
		const auto* heading = field_named(s.fields, "Heading");
		const auto* body    = field_named(s.fields, "Body");
		REQUIRE(heading != nullptr);
		REQUIRE(body != nullptr);
		CHECK(heading->before.empty());
		CHECK(heading->after == "Five");
		CHECK(joined(body->text.runs, diff::op::added) == "Fifth body.");
		CHECK(joined(body->text.runs, diff::op::same).empty());
	}
	SECTION("removed: where it was, its fields removed")
	{
		auto draft = four_sections();
		draft.erase(draft.begin() + 1);
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		REQUIRE(changes.sections.size() == 1);
		const auto& s = changes.sections.front();
		CHECK(s.kind == admin::change_kind::removed);
		CHECK(s.section_id == 11);
		CHECK(s.position == 2);
		CHECK(s.heading == "Two");
		const auto* body = field_named(s.fields, "Body");
		REQUIRE(body != nullptr);
		CHECK(body->after.empty());
		CHECK(joined(body->text.runs, diff::op::removed) == "Second body.");
		CHECK(changes.unchanged_sections == 3);
	}
	SECTION("moved from 2 to 4")
	{
		auto draft = four_sections();
		std::rotate(draft.begin() + 1, draft.begin() + 2, draft.end());
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		REQUIRE(changes.sections.size() == 1);
		const auto& s = changes.sections.front();
		CHECK(s.kind == admin::change_kind::moved);
		CHECK(s.section_id == 11);
		CHECK(s.moved_from == 2);
		CHECK(s.position == 4);
		CHECK(s.fields.empty());
		CHECK(changes.unchanged_sections == 3);
	}
	SECTION("moved and edited")
	{
		auto draft = four_sections();
		std::rotate(draft.begin() + 1, draft.begin() + 2, draft.end());
		draft[3].body      = "Second body, edited.";
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		REQUIRE(changes.sections.size() == 1);
		const auto& s = changes.sections.front();
		CHECK(s.kind == admin::change_kind::moved);
		CHECK(s.moved_from == 2);
		CHECK(s.position == 4);
		REQUIRE(s.fields.size() == 1);
		CHECK(s.fields.front().field == "Body");
	}
	SECTION("sections in the page's order, a removed one where it was")
	{
		auto draft = four_sections();
		draft.erase(draft.begin() + 1);
		draft[0].body      = "First body, edited.";
		draft[2].body      = "Fourth body, edited.";
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		REQUIRE(changes.sections.size() == 3);
		CHECK(changes.sections[0].section_id == 10);
		CHECK(changes.sections[1].section_id == 11);
		CHECK(changes.sections[2].section_id == 13);
		// Where each is drawn among the draft's three sections.
		CHECK(changes.sections[0].sections_before == 0);
		CHECK(changes.sections[1].sections_before == 1);
		CHECK(changes.sections[2].sections_before == 2);
	}
	SECTION("a removed section sits after the kept, unmoved one before it")
	{
		// Live 10 11 12 13; the draft drops 12 and moves 11 to the end: 10 13 11.
		auto draft = four_sections();
		draft.erase(draft.begin() + 2);
		std::rotate(draft.begin() + 1, draft.begin() + 2, draft.end());
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		const admin::section_changes* removed = nullptr;
		for(const auto& c: changes.sections)
		{
			if(c.kind == admin::change_kind::removed)
			{
				removed = &c;
			}
		}
		REQUIRE(removed != nullptr);
		CHECK(removed->section_id == 12);
		// 11 moved, so 12 follows 10, the first of the draft's sections.
		CHECK(removed->sections_before == 1);
	}
	SECTION("a removed first section is drawn before everything")
	{
		auto draft = four_sections();
		draft.erase(draft.begin());
		const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
		REQUIRE(changes.sections.size() == 1);
		CHECK(changes.sections[0].sections_before == 0);
	}
}

TEST_CASE("draft_changes: a page's nav_order is not a change")
{
	const auto changes =
	  compare_all(admin::entity_kind::page, page_payload(four_sections(), 1), page_payload(four_sections(), 5));
	CHECK(changes.empty());
	CHECK(changes.fields.empty());
}

TEST_CASE("draft_changes: a page's own fields by their names")
{
	auto live = page_payload(four_sections());
	auto p    = frc_page();
	p.title   = "FRC team";
	p.slug    = "frc-team";
	auto draft =
	  admin::draft_payload{.snapshot_json = admin::to_draft_json(admin::page_snapshot{p, four_sections()})};
	const auto               changes = compare_all(admin::entity_kind::page, live, draft);
	std::vector<std::string> names;
	for(const auto& f: changes.fields)
	{
		names.push_back(f.field);
	}
	CHECK(names == std::vector<std::string>{"Title", "Address"});
}

TEST_CASE("draft_changes: an album's photos as cards in album order, with the moves and the rest counted")
{
	// Live:  s1 b rm c s2 w rp u1 u2
	// Draft: s2 b c s1 w' rp2 u1 u2 ad
	const std::vector<admin::album_photo> live{
	  photo("s1", "Kickoff"),  photo("b"),  photo("rm", "Gone"), photo("c"), photo("s2", "Robot reveal"),
	  photo("w", "Old words"), photo("rp"), photo("u1"),         photo("u2")};
	const std::vector<admin::album_photo> draft{photo("s2", "Robot reveal"),
	                                            photo("b"),
	                                            photo("c"),
	                                            photo("s1", "Kickoff"),
	                                            photo("w", "New words"),
	                                            photo("rp2", "Fresh"),
	                                            photo("u1"),
	                                            photo("u2"),
	                                            photo("ad", "Added", "An added photo")};
	const auto [l, d]  = gallery_pair(live, draft);
	const auto changes = compare_all(admin::entity_kind::page, l, d);

	REQUIRE(changes.sections.size() == 1);
	const auto& s = changes.sections.front();
	CHECK(s.kind == admin::change_kind::changed);
	CHECK(s.fields.empty());
	REQUIRE(s.album.has_value());
	const auto& album = *s.album;
	CHECK(album.album == "build");
	CHECK(album.heading == "Build season");
	CHECK(album.unchanged == 4);
	CHECK(album.final_keys == std::vector<std::string>{"s2", "b", "c", "s1", "w", "rp2", "u1", "u2", "ad"});

	REQUIRE(album.photos.size() == 4);
	const auto& removed = album.photos[0];
	CHECK(removed.kind == admin::change_kind::removed);
	CHECK(removed.before_key == "rm");
	CHECK(removed.after_key.empty());
	CHECK(removed.position == 3);
	CHECK(removed.count == 9);
	CHECK(removed.id == admin::album_photo_id("section-20-album", "rm", 1));
	REQUIRE(field_named(removed.words, "Caption") != nullptr);
	CHECK(field_named(removed.words, "Caption")->before == "Gone");

	const auto& words = album.photos[1];
	CHECK(words.kind == admin::change_kind::words_changed);
	CHECK(words.before_key == "w");
	CHECK(words.after_key == "w");
	CHECK(words.position == 5);
	CHECK(words.count == 9);
	REQUIRE(words.words.size() == 1);
	CHECK(words.words.front().field == "Caption");
	CHECK(words.words.front().before == "Old words");
	CHECK(words.words.front().after == "New words");

	const auto& replaced = album.photos[2];
	CHECK(replaced.kind == admin::change_kind::replaced);
	CHECK(replaced.before_key == "rp");
	CHECK(replaced.after_key == "rp2");
	CHECK(replaced.position == 6);
	CHECK(replaced.id == admin::album_photo_id("section-20-album", "rp2", 1));
	// Each side's own words, for the pictures' alt text.
	REQUIRE(replaced.before_words.has_value());
	REQUIRE(replaced.after_words.has_value());

	const auto& added = album.photos[3];
	CHECK(added.kind == admin::change_kind::added);
	CHECK(added.before_key.empty());
	CHECK(added.after_key == "ad");
	CHECK(added.position == 9);
	CHECK(added.count == 9);
	REQUIRE(field_named(added.words, "Alt text") != nullptr);
	CHECK(field_named(added.words, "Alt text")->after == "An added photo");
	CHECK(field_named(added.words, "Credit") == nullptr);
	CHECK(field_named(added.words, "Decorative") == nullptr);
	REQUIRE(added.after_words.has_value());
	CHECK(added.after_words->alt_text == "An added photo");
	CHECK_FALSE(added.before_words.has_value());

	REQUIRE(album.moves.size() == 2);
	CHECK(album.moves[0].key == "s2");
	CHECK(album.moves[0].label == "Robot reveal");
	CHECK(album.moves[0].from == 5);
	CHECK(album.moves[0].to == 1);
	CHECK(album.moves[1].key == "s1");
	CHECK(album.moves[1].from == 1);
	CHECK(album.moves[1].to == 4);

	std::set<std::string> ids;
	for(const auto& p: album.photos)
	{
		ids.insert(p.id);
	}
	CHECK(ids.size() == album.photos.size());
}

TEST_CASE("draft_changes: two photos swapped side by side are both moves")
{
	const auto [l, d]  = gallery_pair({photo("a"), photo("b"), photo("c")}, {photo("b"), photo("a"), photo("c")});
	const auto changes = compare_all(admin::entity_kind::page, l, d);
	REQUIRE(changes.sections.size() == 1);
	REQUIRE(changes.sections.front().album.has_value());
	const auto& album = *changes.sections.front().album;
	CHECK(album.photos.empty());
	REQUIRE(album.moves.size() == 2);
	CHECK(album.moves[0].key == "b");
	CHECK(album.moves[0].from == 2);
	CHECK(album.moves[0].to == 1);
	CHECK(album.moves[1].key == "a");
	CHECK(album.unchanged == 1);
}

TEST_CASE("draft_changes: the same key twice in one album gives two cards with their own ids")
{
	// Publish keeps a key's first occurrence in a state: the draft's second
	// x is left out, so live's second x is removed.
	const auto [l, d] = gallery_pair({photo("x", "One"), photo("x", "Two")}, {photo("x", "Uno"), photo("x", "Two")});
	const auto changes = compare_all(admin::entity_kind::page, l, d);
	REQUIRE(changes.sections.size() == 1);
	REQUIRE(changes.sections.front().album.has_value());
	const auto& album = *changes.sections.front().album;
	REQUIRE(album.photos.size() == 2);
	CHECK(album.photos[0].kind == admin::change_kind::words_changed);
	CHECK(album.photos[0].words.front().before == "One");
	CHECK(album.photos[0].words.front().after == "Uno");
	CHECK(album.photos[0].id == admin::album_photo_id("section-20-album", "x", 1));
	CHECK(album.photos[1].kind == admin::change_kind::removed);
	CHECK(album.photos[1].id == admin::album_photo_id("section-20-album", "x", 2));
	CHECK(album.final_keys == std::vector<std::string>{"x"});
	CHECK(album.moves.empty());
}

TEST_CASE("draft_changes: a key twice live and once in the draft: the second is removed")
{
	const auto [l, d]  = gallery_pair({photo("x"), photo("y"), photo("x")}, {photo("x"), photo("y")});
	const auto changes = compare_all(admin::entity_kind::page, l, d);
	REQUIRE(changes.sections.size() == 1);
	REQUIRE(changes.sections.front().album.has_value());
	const auto& album = *changes.sections.front().album;
	REQUIRE(album.photos.size() == 1);
	CHECK(album.photos[0].kind == admin::change_kind::removed);
	CHECK(album.photos[0].before_key == "x");
	CHECK(album.photos[0].position == 3);
	CHECK(album.photos[0].count == 3);
	CHECK(album.photos[0].id == admin::album_photo_id("section-20-album", "x", 2));
	CHECK(album.unchanged == 2);
}

TEST_CASE("draft_changes: a photo whose key the image list lacks is not counted on the page")
{
	// Live: a b. Draft: a b gone new — "gone" was deleted from the image
	// list since the copy began, "new" never reached it; b too is gone now.
	const auto [l, d]  = gallery_pair({photo("a"), photo("b")}, {photo("a"), photo("b"), photo("new")});
	const auto listed  = [](const std::string& key) { return key == "a"; };
	const auto changes = admin::compare(admin::entity_kind::page, l, d, listed);
	REQUIRE(changes.sections.size() == 1);
	REQUIRE(changes.sections.front().album.has_value());
	const auto& album = *changes.sections.front().album;
	REQUIRE(album.photos.size() == 1);
	CHECK(album.photos[0].kind == admin::change_kind::removed);
	CHECK(album.photos[0].before_key == "b");
	CHECK(album.photos[0].position == 2);
	CHECK(album.photos[0].count == 2);
	CHECK(album.final_keys == std::vector<std::string>{"a"});
	CHECK(album.left_out == std::vector<std::string>{"new"});
}

TEST_CASE("draft_changes: a gallery added, or pointed at another album, shows that album's photos")
{
	// live_payload given the draft holds the live album of every album
	// either side names: here "build-2025", which no draft state names.
	auto live = page_payload(four_sections());
	live.album_states.push_back(admin::album_state{.album  = "build-2025",
	                                               .base   = {photo("p1", "One"), photo("p2")},
	                                               .photos = {photo("p1", "One"), photo("p2")}});
	live.album_states.push_back(
	  admin::album_state{.album = "build-2024", .base = {photo("p0")}, .photos = {photo("p0")}});

	SECTION("a new gallery section: every photo added")
	{
		auto sections = four_sections();
		sections.push_back(section(-1, "gallery", "This year", "", "build-2025"));
		const auto changes = compare_all(admin::entity_kind::page, live, page_payload(sections));
		REQUIRE(changes.sections.size() == 1);
		REQUIRE(changes.sections.front().album.has_value());
		const auto& album = *changes.sections.front().album;
		REQUIRE(album.photos.size() == 2);
		CHECK(album.photos[0].kind == admin::change_kind::added);
		CHECK(album.photos[0].after_key == "p1");
		CHECK(album.photos[0].id == admin::album_photo_id("section-new-1-album", "p1", 1));
		CHECK(album.photos[1].after_key == "p2");
	}
	SECTION("a gallery pointed at another album: the old against the new")
	{
		auto was           = four_sections();
		was[3]             = section(13, "gallery", "Gallery", "", "build-2024");
		auto now           = was;
		now[3].asset_key   = "build-2025";
		live.snapshot_json = page_payload(was).snapshot_json;
		const auto changes = compare_all(admin::entity_kind::page, live, page_payload(now));
		REQUIRE(changes.sections.size() == 1);
		REQUIRE(changes.sections.front().album.has_value());
		const auto& album = *changes.sections.front().album;
		CHECK(album.album == "build-2025");
		CHECK(album.final_keys == std::vector<std::string>{"p1", "p2"});
		REQUIRE(album.photos.size() == 2);
		CHECK(album.photos[0].kind == admin::change_kind::replaced);
		CHECK(album.photos[0].before_key == "p0");
		CHECK(album.photos[1].kind == admin::change_kind::added);
	}
}

TEST_CASE("draft_changes: a section made a gallery reports its Display")
{
	auto was               = four_sections();
	auto now               = was;
	now[0].type            = "gallery";
	now[0].asset_key       = "build";
	now[0].gallery_display = "strip";
	const auto changes     = compare_all(admin::entity_kind::page, page_payload(was), page_payload(now));
	REQUIRE(changes.sections.size() == 1);
	const auto* display = field_named(changes.sections.front().fields, "Display");
	REQUIRE(display != nullptr);
	CHECK(display->before.empty());
	CHECK(display->after == "Strip");
}

TEST_CASE("draft_changes: a list lost is a formatting change, not spacing")
{
	auto was           = four_sections();
	was[0].body        = "Intro\n- a\n- b";
	auto now           = was;
	now[0].body        = "Intro - a - b";
	const auto changes = compare_all(admin::entity_kind::page, page_payload(was), page_payload(now));
	REQUIRE(changes.sections.size() == 1);
	const auto* body = field_named(changes.sections.front().fields, "Body");
	REQUIRE(body != nullptr);
	CHECK_FALSE(body->text.format_notes.empty());
	CHECK_FALSE(body->spacing_only);
}

TEST_CASE("draft_changes: a photo moved and re-captioned is a words card and a move")
{
	const auto [l, d]  = gallery_pair({photo("a", "A"), photo("b", "B"), photo("c", "C")},
	                                  {photo("c", "C, captioned anew"), photo("a", "A"), photo("b", "B")});
	const auto changes = compare_all(admin::entity_kind::page, l, d);
	REQUIRE(changes.sections.size() == 1);
	REQUIRE(changes.sections.front().album.has_value());
	const auto& album = *changes.sections.front().album;
	REQUIRE(album.photos.size() == 1);
	CHECK(album.photos.front().kind == admin::change_kind::words_changed);
	CHECK(album.photos.front().after_key == "c");
	CHECK(album.photos.front().position == 1);
	REQUIRE(album.moves.size() == 1);
	CHECK(album.moves.front().key == "c");
	CHECK(album.moves.front().label == "C, captioned anew");
	CHECK(album.moves.front().from == 3);
	CHECK(album.moves.front().to == 1);
	CHECK(album.unchanged == 2);
}

TEST_CASE("draft_changes: a whitespace-only body change is spacing only")
{
	auto draft         = four_sections();
	draft[0].body      = "First\n  body.\n";
	const auto changes = compare_all(admin::entity_kind::page, page_payload(four_sections()), page_payload(draft));
	REQUIRE(changes.sections.size() == 1);
	REQUIRE(changes.sections.front().fields.size() == 1);
	CHECK(changes.sections.front().fields.front().field == "Body");
	CHECK(changes.sections.front().fields.front().spacing_only);
}

TEST_CASE("draft_changes: a snapshot key with no drawing of its own is a generic field")
{
	const admin::draft_payload live{
	  .snapshot_json = R"({"entity_kind":"sponsor","name":"Acme","tier":"Gold","url":"https://acme.example",)"
	                   R"("logo_asset_key":"","sort_order":1,"published":true,"ribbon_color":"blue"})"};
	const admin::draft_payload draft{
	  .snapshot_json = R"({"entity_kind":"sponsor","name":"Acme","tier":"Gold","url":"https://acme.example",)"
	                   R"("logo_asset_key":"","sort_order":1,"published":false,"ribbon_color":"green"})"};
	const auto changes = compare_all(admin::entity_kind::sponsor, live, draft);
	REQUIRE(changes.fields.size() == 1);
	CHECK(changes.fields.front().field == "Ribbon color");
	CHECK(changes.fields.front().before == "blue");
	CHECK(changes.fields.front().after == "green");
	CHECK_FALSE(changes.fields.front().markdown);
}

TEST_CASE("draft_changes: a sponsor's order is the list's, never a change, even in an old draft")
{
	const admin::draft_payload live{
	  .snapshot_json = R"({"entity_kind":"sponsor","name":"Acme","tier":"Business","url":"https://acme.example",)"
	                   R"("logo_asset_key":"","published":true})"};
	const admin::draft_payload draft{
	  .snapshot_json = R"({"entity_kind":"sponsor","name":"Acme","tier":"Business","url":"https://acme.example",)"
	                   R"("logo_asset_key":"","sort_order":7,"published":true})"};
	CHECK(compare_all(admin::entity_kind::sponsor, live, draft).fields.empty());
}

TEST_CASE("draft_changes: a robot with an empty live has every field it holds added")
{
	robot_entry r;
	r.id             = 3;
	r.year           = 2026;
	r.name           = "Tim";
	r.slug           = "tim-2026";
	r.season         = "Reefscape";
	r.description    = "A **fast** robot.";
	r.hero_asset_key = "robot.tim";
	admin::draft_payload draft{.snapshot_json = admin::to_json(r)};
	draft.placements.push_back(admin::placement{.where = "robot-hero", .key = "robot.tim", .alt_text = "Tim"});

	const auto            changes = compare_all(admin::entity_kind::robot, admin::draft_payload{}, draft);
	std::set<std::string> names;
	for(const auto& f: changes.fields)
	{
		names.insert(f.field);
		CHECK(f.before.empty());
		CHECK_FALSE(f.after.empty());
		CHECK(joined(f.text.runs, diff::op::same).empty());
		CHECK(joined(f.text.runs, diff::op::removed).empty());
		CHECK_FALSE(joined(f.text.runs, diff::op::added).empty());
	}
	CHECK(names == std::set<std::string>{"Name", "Address", "Season", "Description", "Year"});
	CHECK(field_named(changes.fields, "Description")->markdown);
	REQUIRE(changes.image.has_value());
	CHECK(changes.image->kind == admin::change_kind::added);
	CHECK(changes.image->after_key == "robot.tim");
	CHECK(changes.image->id == "robot-hero-image");
	REQUIRE(field_named(changes.image->words, "Alt text") != nullptr);
	CHECK(field_named(changes.image->words, "Alt text")->after == "Tim");
}

TEST_CASE("draft_changes: a section's image replaced, and words kept from live when the draft has none")
{
	auto live_sections         = four_sections();
	live_sections[0].asset_key = "photo.a";
	auto live                  = page_payload(live_sections);
	live.placements.push_back(admin::placement{.where = "section:10", .key = "photo.a", .alt_text = "Old words"});

	SECTION("the same image with no placement in the draft keeps its live words: no change")
	{
		const auto changes = compare_all(admin::entity_kind::page, live, page_payload(live_sections));
		CHECK(changes.empty());
	}
	SECTION("another image: replaced, with its words' change")
	{
		auto draft_sections         = live_sections;
		draft_sections[0].asset_key = "photo.b";
		auto draft                  = page_payload(draft_sections);
		draft.placements.push_back(
		  admin::placement{.where = "section:10", .key = "photo.b", .alt_text = "New words", .decorative = false});
		const auto changes = compare_all(admin::entity_kind::page, live, draft);
		REQUIRE(changes.sections.size() == 1);
		REQUIRE(changes.sections.front().image.has_value());
		const auto& image = *changes.sections.front().image;
		CHECK(image.kind == admin::change_kind::replaced);
		CHECK(image.before_key == "photo.a");
		CHECK(image.after_key == "photo.b");
		CHECK(image.id == "section-10-image");
		REQUIRE(field_named(image.words, "Alt text") != nullptr);
		CHECK(field_named(image.words, "Alt text")->before == "Old words");
		CHECK(field_named(image.words, "Alt text")->after == "New words");
	}
	SECTION("Decorative ticked: a words change")
	{
		auto draft = page_payload(live_sections);
		draft.placements.push_back(
		  admin::placement{.where = "section:10", .key = "photo.a", .alt_text = "", .decorative = true});
		const auto changes = compare_all(admin::entity_kind::page, live, draft);
		REQUIRE(changes.sections.size() == 1);
		REQUIRE(changes.sections.front().image.has_value());
		const auto& image = *changes.sections.front().image;
		CHECK(image.kind == admin::change_kind::words_changed);
		REQUIRE(field_named(image.words, "Decorative") != nullptr);
		CHECK(field_named(image.words, "Decorative")->before == "No");
		CHECK(field_named(image.words, "Decorative")->after == "Yes");
		CHECK(field_named(image.words, "Alt text") != nullptr);
	}
}

TEST_CASE("draft_changes: an event's fields by their names")
{
	event_entry e;
	e.title        = "Kickoff";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2027, 1, 9}, Wt::WTime{9, 0}};
	e.location     = "Gym";
	e.season       = 2027;
	auto after     = e;
	after.all_day  = true;
	after.location = "Cafeteria";
	const auto changes =
	  compare_all(admin::entity_kind::event, admin::draft_payload{.snapshot_json = admin::to_json(e)},
	              admin::draft_payload{.snapshot_json = admin::to_json(after)});
	std::vector<std::string> names;
	for(const auto& f: changes.fields)
	{
		names.push_back(f.field);
	}
	CHECK(names == std::vector<std::string>{"All day", "Location"});
	CHECK(field_named(changes.fields, "All day")->before == "No");
	CHECK(field_named(changes.fields, "All day")->after == "Yes");
}

TEST_CASE("draft_changes: an album photo's id never holds its key, and is the same for the same photo")
{
	const auto id = admin::album_photo_id("section-20-album", "staff.jane-smith", 1);
	CHECK(id.starts_with("section-20-album-"));
	CHECK(id.find("jane") == std::string::npos);
	CHECK(id.find("staff") == std::string::npos);
	CHECK(id == admin::album_photo_id("section-20-album", "staff.jane-smith", 1));
	CHECK(id != admin::album_photo_id("section-20-album", "staff.jane-smith", 2));
	CHECK(id != admin::album_photo_id("section-20-album", "staff.jane-smitH", 1));
}
