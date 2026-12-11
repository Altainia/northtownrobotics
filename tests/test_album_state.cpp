#include <catch2/catch_test_macros.hpp>

#include "admin/album_state.hpp"

using admin::album_photo;
using admin::album_state;

namespace
{
	album_photo photo(std::string key, std::string caption = {}, std::string alt = {}, bool decorative = false)
	{
		return album_photo{.key     = std::move(key),
		                   .caption = std::move(caption),
		                   .words   = media::place_words{.alt_text = std::move(alt), .decorative = decorative}};
	}

	admin::live_album_reader reader(std::map<std::string, std::vector<album_photo>> albums)
	{
		return [albums = std::move(albums)](const std::string& name) {
			const auto it = albums.find(name);
			return it == albums.end() ? std::vector<album_photo>{} : it->second;
		};
	}

	std::vector<std::string> keys_of(const std::vector<album_photo>& v)
	{
		std::vector<std::string> out;
		for(const auto& p: v)
		{
			out.push_back(p.key);
		}
		return out;
	}

	const auto all_listed = [](const std::string&) { return true; };
} // namespace

TEST_CASE("album states round-trip through JSON", "[album_state]")
{
	std::vector<album_state> s;
	s.push_back(album_state{.album  = "2014",
	                        .base   = {photo("a", "A \"quoted\" <b>", "Alt a")},
	                        .photos = {photo("b", "", "", true), photo("a", "A \"quoted\" <b>", "Alt a")}});
	album_photo credited  = photo("c", "Sea", "Alt c");
	credited.words.credit = "Jo";
	s.push_back(album_state{.album = "frc-2026", .base = {}, .photos = {credited}});
	const auto read = admin::read_album_json(admin::album_states_to_json(s));
	CHECK_FALSE(read.is_legacy);
	CHECK(read.states == s);
	CHECK(read.legacy.empty());

	const auto empty = admin::read_album_json(admin::album_states_to_json({}));
	CHECK(empty.states.empty());
	CHECK_FALSE(empty.is_legacy);
}

TEST_CASE("the old array form reads as legacy changes", "[album_state]")
{
	const auto read = admin::read_album_json(R"([{"album":"2014","key":"a","add":true,"caption":"A"}])");
	CHECK(read.is_legacy);
	CHECK(read.states.empty());
	REQUIRE(read.legacy.size() == 1);
	CHECK(read.legacy.front() == admin::album_change{"2014", "a", true, "A"});
}

TEST_CASE("malformed album JSON is empty, never a throw", "[album_state]")
{
	for(const char* bad: {"", "{", "42", R"({"albums":7})", R"({"albums":[{"album":3}]})", "not json", "null"})
	{
		CHECK_NOTHROW(admin::read_album_json(bad));
		const auto read = admin::read_album_json(bad);
		CHECK(read.states.empty());
		CHECK(read.legacy.empty());
	}
}

TEST_CASE("an old draft becomes a state over the live album", "[album_state]")
{
	std::vector<admin::album_change> changes{{"2014", "y", false, ""}, {"2014", "z", true, "Zed"}};
	std::vector<admin::placement>    placements{
    admin::placement{.where = "album:2014", .key = "z", .alt_text = "Zed at kickoff", .from_tray = true},
    admin::placement{.where = "section:4", .key = "s", .alt_text = "S"}};
	const auto states = admin::states_from_legacy(changes, placements, reader({{"2014", {photo("x"), photo("y")}}}));
	REQUIRE(states.size() == 1);
	CHECK(states.front().album == "2014");
	CHECK(states.front().base == std::vector{photo("x"), photo("y")});
	CHECK(states.front().photos == std::vector{photo("x"), photo("z", "Zed", "Zed at kickoff")});
	REQUIRE(placements.size() == 1);
	CHECK(placements.front().where == "section:4");
}

TEST_CASE("an old draft whose album moved on since", "[album_state]")
{
	// y was removed live and z added live (caption "Old") after the draft
	// was saved.
	std::vector<admin::album_change> changes{{"2014", "y", false, ""}, {"2014", "z", true, ""}};
	std::vector<admin::placement>    placements{
    admin::placement{.where = "album:2014", .key = "z", .alt_text = "A", .caption = "New"}};
	const auto states =
	  admin::states_from_legacy(changes, placements, reader({{"2014", {photo("x"), photo("z", "Old")}}}));
	REQUIRE(states.size() == 1);
	CHECK(states.front().photos == std::vector{photo("x"), photo("z", "New", "A")});
	CHECK(placements.empty());
}

TEST_CASE("an old draft's placement for a key no add names is left alone", "[album_state]")
{
	std::vector<admin::album_change> changes{{"2014", "y", false, ""}};
	std::vector<admin::placement> placements{admin::placement{.where = "album:2014", .key = "q", .alt_text = "Q"}};
	const auto states = admin::states_from_legacy(changes, placements, reader({{"2014", {photo("y")}}}));
	REQUIRE(states.size() == 1);
	CHECK(states.front().photos.empty());
	CHECK(placements.size() == 1);
}

TEST_CASE("the publish merge keeps the copy's order", "[album_state]")
{
	const album_state s{
	  .album = "a", .base = {photo("a"), photo("b"), photo("c")}, .photos = {photo("c"), photo("a"), photo("b")}};
	CHECK(keys_of(admin::merge_album_state(s, {photo("a"), photo("b"), photo("c")}, all_listed)) ==
	      std::vector<std::string>{"c", "a", "b"});
}

TEST_CASE("the publish merge drops a key no longer listed", "[album_state]")
{
	const album_state s{.album = "a", .base = {photo("a")}, .photos = {photo("a"), photo("gone")}};
	const auto        listed = [](const std::string& key) { return key != "gone"; };
	CHECK(keys_of(admin::merge_album_state(s, {photo("a")}, listed)) == std::vector<std::string>{"a"});
}

TEST_CASE("the publish merge appends a key added live since base", "[album_state]")
{
	const album_state s{.album = "a", .base = {photo("a")}, .photos = {photo("a")}};
	const auto merged = admin::merge_album_state(s, {photo("n", "New live", "Live alt"), photo("a")}, all_listed);
	CHECK(merged == std::vector{photo("a"), photo("n", "New live", "Live alt")});
}

TEST_CASE("the publish merge drops a key removed live since base that the copy did not change", "[album_state]")
{
	const album_state s{
	  .album = "a", .base = {photo("a"), photo("b", "B")}, .photos = {photo("b", "B"), photo("a")}};
	CHECK(keys_of(admin::merge_album_state(s, {photo("a")}, all_listed)) == std::vector<std::string>{"a"});
}

TEST_CASE("the publish merge keeps a key removed live since base when the copy changed it", "[album_state]")
{
	const album_state s{
	  .album = "a", .base = {photo("a"), photo("b", "B")}, .photos = {photo("b", "B2"), photo("a", "", "New alt")}};
	CHECK(admin::merge_album_state(s, {}, all_listed) == std::vector{photo("b", "B2"), photo("a", "", "New alt")});
}

TEST_CASE("the publish merge, all four rules at once", "[album_state]")
{
	// base: a b c d. The copy: d (unchanged), gone (unlisted), b (caption
	// changed), c (unchanged), a (unchanged), t (new). Live since: c and b
	// removed, n added.
	const album_state s{.album  = "a",
	                    .base   = {photo("a"), photo("b"), photo("c"), photo("d")},
	                    .photos = {photo("d"), photo("gone"), photo("b", "B"), photo("c"), photo("a"), photo("t")}};
	const auto        live   = std::vector{photo("a"), photo("d"), photo("n", "N")};
	const auto        listed = [](const std::string& key) { return key != "gone"; };
	CHECK(admin::merge_album_state(s, live, listed) ==
	      std::vector{photo("d"), photo("b", "B"), photo("a"), photo("t"), photo("n", "N")});
}

TEST_CASE("moving a photo", "[album_state]")
{
	const auto start = std::vector{photo("a"), photo("b"), photo("c"), photo("d")};
	auto       v     = start;
	admin::move_photo(v, 0, 2);
	CHECK(keys_of(v) == std::vector<std::string>{"b", "c", "a", "d"});
	v = start;
	admin::move_photo(v, 3, 0);
	CHECK(keys_of(v) == std::vector<std::string>{"d", "a", "b", "c"});
	v = start;
	admin::move_photo(v, 1, 1);
	CHECK(v == start);
	admin::move_photo(v, 5, 0);
	CHECK(v == start);
	admin::move_photo(v, 0, 9);
	CHECK(v == start);
}

TEST_CASE("the position sentence", "[album_state]")
{
	const auto v = std::vector{photo("k1", "Kickoff"),
	                           photo("k2", "Build"),
	                           photo("k3", "Pit crew"),
	                           photo("k4", "Drive team"),
	                           photo("k5", "Awards"),
	                           photo("k6", "Bus"),
	                           photo("k7"),
	                           photo("k8", "End")};
	CHECK(admin::position_sentence(v, 3) == "Position 4 of 8 — after “Pit crew”, before “Awards”");
	CHECK(admin::position_sentence(v, 0) == "Position 1 of 8 — first, before “Build”");
	CHECK(admin::position_sentence(v, 7) == "Position 8 of 8 — last, after “k7”");
	CHECK(admin::position_sentence(std::vector{photo("only")}, 0) == "The only photo in this album");
	CHECK(admin::position_sentence(v, 8).empty());
	const auto quoted = std::vector{photo("a", "He said \"hi\" <b>"), photo("b")};
	CHECK(admin::position_sentence(quoted, 1) == "Position 2 of 2 — last, after “He said \"hi\" <b>”");
	CHECK(admin::album_photo_name(photo("key.only")) == "key.only");
	CHECK(admin::album_photo_name(photo("k", "Cap")) == "Cap");
}

TEST_CASE("which photos need words", "[album_state]")
{
	const album_state s{.album = "a", .base = {photo("a", "A", "Alt"), photo("b", "B", "Alt b")}, .photos = {}};
	CHECK(admin::photo_needs_words(s, photo("new")));
	CHECK(admin::photo_needs_words(s, photo("a", "A", "Changed")));
	CHECK_FALSE(admin::photo_needs_words(s, photo("a", "Caption only", "Alt")));
	CHECK_FALSE(admin::photo_needs_words(s, photo("b", "B", "Alt b")));
}

TEST_CASE("pruning states", "[album_state]")
{
	const auto live = reader({{"same", {photo("a"), photo("b")}}, {"moved", {photo("a"), photo("b")}}});
	std::vector<album_state> states{
	  album_state{.album = "same", .base = {photo("a"), photo("b")}, .photos = {photo("a"), photo("b")}},
	  album_state{.album = "moved", .base = {photo("a"), photo("b")}, .photos = {photo("b"), photo("a")}},
	  album_state{.album = "hidden", .base = {}, .photos = {photo("z")}}};
	admin::prune_album_states(states, {"same", "moved"}, live);
	REQUIRE(states.size() == 1);
	CHECK(states.front().album == "moved");
}

TEST_CASE("finding or making an album's state", "[album_state]")
{
	std::vector<album_state> states;
	auto&                    made = admin::state_for(states, "2014", {photo("x")});
	CHECK(made.base == std::vector{photo("x")});
	CHECK(made.photos == std::vector{photo("x")});
	made.photos.push_back(photo("y"));
	auto& again = admin::state_for(states, "2014", {photo("other")});
	CHECK(again.photos.size() == 2);
	CHECK(states.size() == 1);
}

TEST_CASE("an album's photos from its manifest entries", "[album_state]")
{
	std::vector<media_item_entry> items;
	items.push_back({.id = 3, .year = 2014, .album = "a", .caption = "C", .asset_key = "c", .ordinal = 2});
	items.push_back({.id = 1, .year = 2014, .album = "b", .caption = "", .asset_key = "other", .ordinal = 1});
	items.push_back({.id        = 2,
	                 .year      = 2014,
	                 .album     = "a",
	                 .caption   = "",
	                 .asset_key = "a",
	                 .ordinal   = 1,
	                 .words     = {.alt_text = "Alt"}});
	CHECK(admin::album_photos_of(items, "a") == std::vector{photo("a", "", "Alt"), photo("c", "C")});
}

TEST_CASE("the publish merge takes live's caption and words for a photo the copy did not touch", "[album_state]")
{
	// Another draft fixed photo b's alt text and published since this copy
	// began; this copy changed only photo a's caption.
	const album_state s{.album  = "a",
	                    .base   = {photo("a", "A", "Alt a"), photo("b", "B", "Names a student")},
	                    .photos = {photo("a", "A2", "Alt a"), photo("b", "B", "Names a student")}};
	const auto        live = std::vector{photo("a", "A", "Alt a"), photo("b", "B fixed", "A robot on the field")};
	CHECK(admin::merge_album_state(s, live, all_listed) ==
	      std::vector{photo("a", "A2", "Alt a"), photo("b", "B fixed", "A robot on the field")});
}

TEST_CASE("the publish merge keeps the copy's words for a photo the copy changed", "[album_state]")
{
	const album_state s{.album = "a", .base = {photo("b", "B", "Old")}, .photos = {photo("b", "B", "Mine")}};
	// Its words are the copy's; its caption, untouched here, is live's.
	CHECK(admin::merge_album_state(s, {photo("b", "B live", "Theirs")}, all_listed) ==
	      std::vector{photo("b", "B live", "Mine")});
}

TEST_CASE("the publish merge keeps the copy's order for an untouched photo whose words changed live",
          "[album_state]")
{
	const album_state s{
	  .album = "a", .base = {photo("a"), photo("b", "", "Old")}, .photos = {photo("b", "", "Old"), photo("a")}};
	CHECK(admin::merge_album_state(s, {photo("a"), photo("b", "", "New")}, all_listed) ==
	      std::vector{photo("b", "", "New"), photo("a")});
}

TEST_CASE("pruning drops a state that only lags live", "[album_state]")
{
	// Equal to its base, while live changed a caption since: nothing of the
	// copy's own is left, so the state goes rather than putting it back.
	const auto               live = reader({{"a", {photo("a", "Live")}}});
	std::vector<album_state> states{album_state{.album = "a", .base = {photo("a")}, .photos = {photo("a")}}};
	admin::prune_album_states(states, {"a"}, live);
	CHECK(states.empty());
}

TEST_CASE("an album's state is rebased on the live album when found", "[album_state]")
{
	// base a b c; the copy moved c first, changed b's caption and removed a.
	// Live since: c's words fixed, d added, b removed.
	std::vector<album_state> states{album_state{.album  = "x",
	                                            .base   = {photo("a"), photo("b"), photo("c", "", "Old")},
	                                            .photos = {photo("c", "", "Old"), photo("b", "B2")}}};
	const auto               live = std::vector{photo("a"), photo("c", "", "Fixed"), photo("d")};
	auto&                    s    = admin::state_for(states, "x", live);
	CHECK(s.base == live);
	CHECK(s.photos == std::vector{photo("c", "", "Fixed"), photo("b", "B2"), photo("d")});
	// What it means is unchanged: the same merge as before the rebase.
	CHECK(admin::merge_album_state(s, live, all_listed) == s.photos);
}

TEST_CASE("pruning with no live album to read keeps every shown state", "[album_state]")
{
	std::vector<album_state> states{
	  album_state{.album = "a", .base = {photo("a"), photo("b")}, .photos = {photo("b"), photo("a")}},
	  album_state{.album = "gone", .base = {}, .photos = {photo("z")}}};
	admin::prune_album_states(states, {"a"}, admin::live_album_reader{});
	REQUIRE(states.size() == 1);
	CHECK(states.front().album == "a");
}

TEST_CASE("the publish merge takes live's words for a photo whose caption alone the copy changed", "[album_state]")
{
	const album_state s{.album  = "a",
	                    .base   = {photo("b", "B", "Names a student")},
	                    .photos = {photo("b", "B mine", "Names a student")}};
	CHECK(admin::merge_album_state(s, {photo("b", "B", "A robot on the field")}, all_listed) ==
	      std::vector{photo("b", "B mine", "A robot on the field")});
}
