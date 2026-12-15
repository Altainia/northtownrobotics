#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "admin/album_draft_editor.hpp"
#include "admin/album_state.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/page_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin_test_fixture.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"

// The album editor's grid and its photo popup (the album editor spec): the
// tiles, the position block and its four moves, the caption and words stored
// as typed, Remove and its Undo, a deleted image's stand-in, a drafter's
// withheld photo, and a refused store that moves nothing on screen.

namespace
{
	// Four photos in the live album "2025", captioned A to D.
	media::manifest_document four_photos(editor_fixture& fx)
	{
		media::manifest_document doc;
		int                      n = 0;
		for(const auto* const letter: {"a", "b", "c", "d"})
		{
			++n;
			const auto file = std::string{"img/"} + letter + ".png";
			fx.write_media_file(file);
			asset_entry asset;
			asset.key  = std::string{"album."} + letter;
			asset.path = file;
			doc.assets.push_back(asset);
			media_item_entry item;
			item.year           = 2025;
			item.album          = "2025";
			item.asset_key      = asset.key;
			item.ordinal        = n;
			item.caption        = std::string(1, static_cast<char>(letter[0] - 'a' + 'A'));
			item.words.alt_text = "Photo " + item.caption;
			doc.media_items.push_back(item);
		}
		return doc;
	}

	// An album editor over a host of the test's own: its states are a
	// vector here, a write stores into it (or answers what the test set),
	// and a rebuild draws the block again.
	struct harness
	{
		explicit harness(editor_fixture& f):
		  fx{f},
		  ctx{f.context()},
		  root{std::make_unique<Wt::WContainerWidget>()},
		  picker{root->addNew<ui::modal_dialog>("picker-dialog", "Choose an image")},
		  popups{admin::add_album_popups(root.get())},
		  parent{root->addNew<Wt::WContainerWidget>()}
		{
			editor = std::make_unique<admin::album_draft_editor>(
			  ctx, *picker, popups,
			  admin::album_draft_host{
			    .said       = [this] { return said; },
			    .kind_noun  = "page",
			    .may_write  = [this](const std::string&) { return may_write; },
			    .exists     = [] { return true; },
			    .placements = [this]() -> const std::vector<admin::placement>& { return placements; },
			    .states     = [this] { return states; },
			    .write =
			      [this](std::vector<admin::album_state> written) {
				      ++writes;
				      if(answer.has_value())
				      {
					      return *answer;
				      }
				      states = std::move(written);
				      return admin::album_write{.saved = admin::draft_save::saved};
			      },
			    .rebuilt      = [this] { build(); },
			    .report_stale = [this] { reports.push_back("stale"); },
			    .report       = [this](const std::string& m) { reports.push_back(m); },
			    .announce     = [this](const std::string& m, const std::string&) { announced.push_back(m); }});
			build();
		}

		admin::album_block block() const
		{
			return admin::album_block{
			  .prefix     = "g",
			  .names      = [] { return admin::album_names{.live = "2025", .draft = "2025"}; },
			  .photo_path = [](std::size_t n) { return "/admin/pages/p/album/1/" + std::to_string(n); }};
		}

		void build()
		{
			parent->clear();
			editor->build(parent, block());
		}

		// Photo n's own page in the parent's place: false for the 404.
		bool page(std::size_t n)
		{
			parent->clear();
			return editor->build_photo_page(
			  parent, admin::photo_page{.block       = block(),
			                            .n           = n,
			                            .back_path   = "/admin/pages/p/open/1",
			                            .back_anchor = "g-album",
			                            .go          = [this](const std::string& path, const std::string& fragment) {
                                    went = fragment.empty() ? path : path + "#" + fragment;
			                            }});
		}

		std::vector<std::string> order() const
		{
			std::vector<std::string> keys;
			if(states.empty())
			{
				return keys;
			}
			for(const auto& photo: states.front().photos)
			{
				keys.push_back(photo.key);
			}
			return keys;
		}

		editor_fixture&                            fx;
		render_context                             ctx;
		std::unique_ptr<Wt::WContainerWidget>      root;
		ui::modal_dialog*                          picker;
		admin::album_popups                        popups;
		Wt::WContainerWidget*                      parent;
		std::vector<admin::placement>              placements;
		std::vector<admin::album_state>            states;
		std::optional<admin::album_write>          answer;
		bool                                       may_write{true};
		std::string                                said;
		int                                        writes{0};
		std::vector<std::string>                   reports;
		std::vector<std::string>                   announced;
		std::string                                went;
		std::unique_ptr<admin::album_draft_editor> editor;
	};

	Wt::WWidget* tile(harness& h, int n)
	{
		return find_by_id<Wt::WWidget>(*h.root, "g-album-photo-" + std::to_string(n));
	}

	std::string tile_name(harness& h, int n)
	{
		auto* const t = dynamic_cast<Wt::WWebWidget*>(tile(h, n));
		REQUIRE(t != nullptr);
		return t->attributeValue("aria-label").toUTF8();
	}

	void open_tile(harness& h, int n)
	{
		auto* const t = dynamic_cast<Wt::WInteractWidget*>(tile(h, n));
		REQUIRE(t != nullptr);
		t->clicked().emit(Wt::WMouseEvent{});
	}

	bool enabled(harness& h, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(*h.root, id);
		REQUIRE(button != nullptr);
		return button->isEnabled();
	}

	// Every text inside `widget`, in order.
	void texts_in(Wt::WWidget& widget, std::vector<std::string>& out)
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(&widget); text != nullptr)
		{
			out.push_back(text->text().toUTF8());
		}
		for(auto* const child: widget.children())
		{
			if(child != nullptr)
			{
				texts_in(*child, out);
			}
		}
	}

	std::vector<std::string> texts_in(Wt::WWidget& widget)
	{
		std::vector<std::string> out;
		texts_in(widget, out);
		return out;
	}
} // namespace

TEST_CASE("the album grid draws a numbered tile per photo, and a tile opens the photo popup", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};

	auto* const grid = find_by_id<Wt::WContainerWidget>(*h.root, "g-album-photos");
	REQUIRE(grid != nullptr);
	CHECK(grid->attributeValue("data-album-editor") == "g");
	CHECK(grid->attributeValue("data-drag") == "on");
	for(int n = 1; n <= 4; ++n)
	{
		INFO(n);
		REQUIRE(tile(h, n) != nullptr);
		const std::string caption(1, static_cast<char>('A' + n - 1));
		CHECK(tile_name(h, n) == caption + ", photo " + std::to_string(n) + " of 4");
		CHECK(render(*tile(h, n)).starts_with("<button"));
		// The number badge first, then the caption.
		const auto texts = texts_in(*tile(h, n));
		REQUIRE(texts.size() >= 2);
		CHECK(texts.at(0) == std::to_string(n));
		CHECK(texts.at(1) == caption);
	}
	CHECK(dynamic_cast<Wt::WWebWidget*>(tile(h, 2))->attributeValue("data-album-key") == "album.b");
	CHECK(tile(h, 5) == nullptr);

	open_tile(h, 2);
	CHECK(h.popups.photo.is_open());
	CHECK(text_of(*h.root, "album-photo-position") == "Position 2 of 4 — after “A”, before “C”");
	CHECK(find_by_id<Wt::WFormWidget>(*h.root, "album-photo-caption")->valueText().toUTF8() == "B");
	CHECK(find_by_id<Wt::WFormWidget>(*h.root, "album-photo-alt")->valueText().toUTF8() == "Photo B");
	// Opening stores nothing.
	CHECK(h.writes == 0);
}

TEST_CASE("the popup's moves store the copy, redraw the sentence and the grid, and stop at the ends",
          "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	open_tile(h, 2);

	click(*h.root, "album-photo-later");
	CHECK(h.order() == std::vector<std::string>{"album.a", "album.c", "album.b", "album.d"});
	CHECK(text_of(*h.root, "album-photo-position") == "Position 3 of 4 — after “C”, before “D”");
	CHECK(text_of(*h.root, "album-photo-status") == "Position 3 of 4.");
	CHECK(tile_name(h, 3) == "B, photo 3 of 4");
	CHECK(tile_name(h, 2) == "C, photo 2 of 4");
	CHECK(h.popups.photo.is_open());

	click(*h.root, "album-photo-later");
	CHECK(text_of(*h.root, "album-photo-position") == "Position 4 of 4 — last, after “D”");
	CHECK_FALSE(enabled(h, "album-photo-later"));
	CHECK_FALSE(enabled(h, "album-photo-last"));
	CHECK(enabled(h, "album-photo-earlier"));
	CHECK(enabled(h, "album-photo-first"));
	CHECK(h.editor->last_focus() == "album-photo-earlier");

	click(*h.root, "album-photo-earlier");
	click(*h.root, "album-photo-first");
	CHECK(h.order() == std::vector<std::string>{"album.b", "album.a", "album.c", "album.d"});
	CHECK(text_of(*h.root, "album-photo-position") == "Position 1 of 4 — first, before “A”");
	CHECK_FALSE(enabled(h, "album-photo-first"));
	CHECK_FALSE(enabled(h, "album-photo-earlier"));
	CHECK(h.editor->last_focus() == "album-photo-later");

	click(*h.root, "album-photo-last");
	CHECK(h.order() == std::vector<std::string>{"album.a", "album.c", "album.d", "album.b"});
	CHECK(tile_name(h, 4) == "B, photo 4 of 4");
}

TEST_CASE("one photo is the only one in its album, and cannot move", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	auto doc = four_photos(fx);
	doc.media_items.resize(1);
	REQUIRE(fx.seed_manifest(doc).ok);
	harness h{fx};
	open_tile(h, 1);
	CHECK(text_of(*h.root, "album-photo-position") == "The only photo in this album");
	for(const auto* const id: {"album-photo-first", "album-photo-earlier", "album-photo-later", "album-photo-last"})
	{
		INFO(id);
		CHECK_FALSE(enabled(h, id));
	}
}

TEST_CASE("the popup's caption and words are stored as typed, and the tile's name follows", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	open_tile(h, 2);

	auto* const form = find_by_id<admin::working_form>(*h.root, "album-photo-form");
	REQUIRE(form != nullptr);
	CHECK(form->attributeValue("data-working-copy") == "1");
	// Closing the popup asks nothing: what is typed is stored.
	CHECK(form->attributeValue("data-dialog-ignore") == "1");

	type_into(*h.root, "album-photo-caption", "Bee <b>&</b> “quoted”");
	type_into(*h.root, "album-photo-alt", "The bee at the pit");
	form->store_requested().emit(1);
	REQUIRE(h.states.size() == 1);
	const auto& stored = h.states.front().photos.at(1);
	CHECK(stored.key == "album.b");
	CHECK(stored.caption == "Bee <b>&</b> “quoted”");
	CHECK(stored.words.alt_text == "The bee at the pit");
	CHECK(tile_name(h, 2) == "Bee <b>&</b> “quoted”, photo 2 of 4");
	// Plain text: Wt escapes it.
	CHECK(render(*tile(h, 2)).find("<b>") == std::string::npos);
	CHECK(h.popups.photo.is_open());
}

TEST_CASE("Remove from album asks, the photo leaves the grid, and Undo puts it back", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	open_tile(h, 2);

	click(*h.root, "album-photo-remove");
	CHECK(h.popups.confirm.is_open());
	CHECK(text_of(*h.root, "album-confirm-title") == "Remove B from this album?");
	CHECK(text_of(*h.root, "album-remove-explanation") == "It stays on the site until the page is published.");
	CHECK(find_by_id<Wt::WPushButton>(*h.root, "album-remove-safe")->text().toUTF8() == "Keep it");
	CHECK(find_by_id<Wt::WPushButton>(*h.root, "album-remove-action")->text().toUTF8() == "Remove");
	CHECK(h.writes == 0);

	click(*h.root, "album-remove-action");
	CHECK(h.order() == std::vector<std::string>{"album.a", "album.c", "album.d"});
	CHECK_FALSE(h.popups.photo.is_open());
	CHECK(tile(h, 4) == nullptr);
	CHECK(tile_name(h, 2) == "C, photo 2 of 3");
	auto* const removed = find_by_id<Wt::WWidget>(*h.root, "g-album-removed");
	REQUIRE(removed != nullptr);
	CHECK(render(*removed).find("1 photo removed, still on the site until published") != std::string::npos);
	auto* const undo = find_by_id<Wt::WPushButton>(*h.root, "g-album-undo-1");
	REQUIRE(undo != nullptr);
	CHECK(undo->text().toUTF8() == "Undo");
	CHECK(undo->attributeValue("aria-label") == "Undo removing B");

	click(*h.root, "g-album-undo-1");
	CHECK(h.order() == std::vector<std::string>{"album.a", "album.b", "album.c", "album.d"});
	CHECK(find_by_id<Wt::WWidget>(*h.root, "g-album-removed") == nullptr);
	CHECK(tile_name(h, 2) == "B, photo 2 of 4");
}

TEST_CASE("a photo whose image was deleted is a stand-in tile with its key", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	auto    live = admin::album_photos_of(fx.manifest.load().document.media_items, "2025");
	auto    with = live;
	with.push_back({.key = "gone.key"});
	h.states = {{.album = "2025", .base = live, .photos = with}};
	h.build();

	REQUIRE(tile(h, 5) != nullptr);
	const auto html = render(*tile(h, 5));
	CHECK(html.find("gone.key") != std::string::npos);
	CHECK(html.find("This image was deleted") != std::string::npos);
	CHECK(html.find("<img") == std::string::npos);
	CHECK(tile_name(h, 5) == "gone.key, photo 5 of 5");
	// Added in the copy and deleted: the button is described by its own
	// visible words, each written once.
	CHECK(dynamic_cast<Wt::WWebWidget*>(tile(h, 5))->attributeValue("aria-describedby") ==
	      "g-album-photo-5-gone g-album-photo-5-added");
	CHECK(text_of(*h.root, "g-album-photo-5-gone") == "This image was deleted");
	CHECK(text_of(*h.root, "g-album-photo-5-added") == "Added, not on the site yet");
	const auto once = [&html](std::string_view words) {
		const auto first = html.find(words);
		return first != std::string::npos && html.find(words, first + 1) == std::string::npos;
	};
	CHECK(once("This image was deleted"));
	CHECK(once("Added, not on the site yet"));
}

TEST_CASE("a drafter's photo they may not see is a numbered stand-in, not a button", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	auto                       doc = four_photos(fx);
	fx.write_media_file("img/staff.png");
	asset_entry staff;
	staff.key  = "staff.secret";
	staff.path = "img/staff.png";
	doc.assets.push_back(staff);
	REQUIRE(fx.seed_manifest(doc).ok);
	// The album is on a published page: its photos are a drafter's to see.
	const auto    page = fx.add_page("home", true);
	section_entry gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 1;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	fx.content.add_section(gallery);

	const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
	REQUIRE(granter.has_value());
	const auto drafter = fx.users.create_user("drafter", "Ava Quill", auth::role::student, auth::actor::system());
	REQUIRE(drafter.has_value());
	REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), drafter->user_id, true));
	REQUIRE(sign_in_for_test(fx.users, drafter->user_id, fx.session));

	harness    h{fx};
	const auto live = admin::album_photos_of(fx.manifest.load().document.media_items, "2025");
	auto       with = live;
	// A coach's copy put a staff photo second, with a caption.
	with.insert(with.begin() + 1, {.key = "staff.secret", .caption = "A secret caption"});
	h.states = {{.album = "2025", .base = live, .photos = with}};
	h.build();

	REQUIRE(tile(h, 2) != nullptr);
	const auto html = render(*tile(h, 2));
	CHECK(html.find("Photo not shown to you") != std::string::npos);
	CHECK_FALSE(html.starts_with("<button"));
	for(const auto* const secret: {"staff.secret", "A secret caption", "staff.png", "<img", "data-album-key"})
	{
		INFO(secret);
		CHECK(html.find(secret) == std::string::npos);
	}
	CHECK(tile_name(h, 1) == "A, photo 1 of 5");
	CHECK(tile_name(h, 3) == "B, photo 3 of 5");

	// Its neighbour's sentence names it by what the drafter may know.
	open_tile(h, 3);
	CHECK(text_of(*h.root, "album-photo-position") ==
	      "Position 3 of 5 — after “Photo not shown to you”, before “C”");
	CHECK(render(*find_by_id<Wt::WWidget>(*h.root, "album-photo-dialog")).find("secret") == std::string::npos);
}

TEST_CASE("a refused store moves nothing on screen and says why in the popup", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	open_tile(h, 2);

	h.answer = admin::album_write{.saved = admin::draft_save::stale, .refusal = std::string{admin::other_tab_words}};
	click(*h.root, "album-photo-later");
	CHECK(h.writes == 1);
	CHECK(text_of(*h.root, "album-photo-status") == admin::other_tab_words);
	CHECK(text_of(*h.root, "album-photo-position") == "Position 2 of 4 — after “A”, before “C”");
	CHECK(tile_name(h, 2) == "B, photo 2 of 4");

	SECTION("a press refused before it stores says the editor's sentence")
	{
		h.answer.reset();
		h.may_write = false;
		h.said      = "You are no longer permitted to edit drafts.";
		click(*h.root, "album-photo-later");
		CHECK(h.writes == 1);
		CHECK(text_of(*h.root, "album-photo-status") == "You are no longer permitted to edit drafts.");
	}
}

TEST_CASE("the page editor builds the album popups, and a move in it stores the working copy", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	const auto    page = fx.add_page("album-page", true);
	section_entry gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 1;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	const auto id     = fx.content.add_section(gallery);
	const auto prefix = "section-" + std::to_string(id);

	auto       ctx    = fx.context();
	const auto editor = admin::make_page_editor("album-page", ctx);
	REQUIRE(editor != nullptr);
	REQUIRE(find_by_id<ui::modal_dialog>(*editor, "album-photo-dialog") != nullptr);
	auto* const t = find_by_id<Wt::WInteractWidget>(*editor, prefix + "-album-photo-1");
	REQUIRE(t != nullptr);
	t->clicked().emit(Wt::WMouseEvent{});
	click(*editor, "album-photo-later");

	const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page);
	REQUIRE(copy.has_value());
	REQUIRE(copy->payload.album_states.size() == 1);
	const auto& photos = copy->payload.album_states.front().photos;
	REQUIRE(photos.size() == 4);
	CHECK(photos.at(0).key == "album.b");
	CHECK(photos.at(1).key == "album.a");
	CHECK(find_by_id<Wt::WWebWidget>(*editor, prefix + "-album-photo-2")->attributeValue("aria-label") ==
	      "A, photo 2 of 4");
}

TEST_CASE("a drop moves the photo, redraws the grid, focuses the moved tile and says where it went",
          "[album-editor][album-drag]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};

	h.popups.drop.dropped().emit("g", "album.a", 2);
	CHECK(h.writes == 1);
	CHECK(h.order() == std::vector<std::string>{"album.b", "album.c", "album.a", "album.d"});
	CHECK(tile_name(h, 3) == "A, photo 3 of 4");
	CHECK(h.editor->last_focus() == "g-album-photo-3");
	REQUIRE_FALSE(h.announced.empty());
	CHECK(h.announced.back() == "Moved A to position 3 of 4.");

	SECTION("a drop where it already is stores nothing and says nothing")
	{
		h.announced.clear();
		h.popups.drop.dropped().emit("g", "album.a", 2);
		CHECK(h.writes == 1);
		CHECK(h.announced.empty());
	}
	SECTION("an index past either end is clamped")
	{
		h.popups.drop.dropped().emit("g", "album.d", 99);
		CHECK(h.order() == std::vector<std::string>{"album.b", "album.c", "album.a", "album.d"});
		CHECK(h.writes == 1);
		h.popups.drop.dropped().emit("g", "album.d", -1);
		CHECK(h.order() == std::vector<std::string>{"album.d", "album.b", "album.c", "album.a"});
		CHECK(h.announced.back() == "Moved D to position 1 of 4.");
	}
	SECTION("an unknown grid or a key not in the album is ignored")
	{
		h.popups.drop.dropped().emit("zz", "album.a", 0);
		h.popups.drop.dropped().emit("g", "album.zz", 0);
		h.popups.drop.dropped().emit("g", "", 0);
		CHECK(h.writes == 1);
		CHECK(h.order() == std::vector<std::string>{"album.b", "album.c", "album.a", "album.d"});
	}
	SECTION("a refused store moves nothing on screen and says why")
	{
		h.answer =
		  admin::album_write{.saved = admin::draft_save::stale, .refusal = std::string{admin::other_tab_words}};
		h.popups.drop.dropped().emit("g", "album.b", 3);
		CHECK(tile_name(h, 1) == "B, photo 1 of 4");
		REQUIRE_FALSE(h.reports.empty());
		CHECK(h.reports.back() == admin::other_tab_words);
	}
}

TEST_CASE("a viewer who may not change the album gets data-drag off, and a drop is ignored",
          "[album-editor][album-drag]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	// A student without the drafting grant, over an album a published page
	// shows (so each photo is one they may see: only the grant is missing).
	fx.sign_in_as(auth::role::student);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	const auto    page = fx.add_page("home", true);
	section_entry gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 1;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	fx.content.add_section(gallery);
	harness h{fx};
	REQUIRE(tile_name(h, 1) == "A, photo 1 of 4");

	auto* const grid = find_by_id<Wt::WContainerWidget>(*h.root, "g-album-photos");
	REQUIRE(grid != nullptr);
	CHECK(grid->attributeValue("data-drag") == "off");
	h.popups.drop.dropped().emit("g", "album.a", 2);
	CHECK(h.writes == 0);
}

TEST_CASE("a drafter's drop of a photo they may not see is ignored", "[album-editor][album-drag]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	auto                       doc = four_photos(fx);
	fx.write_media_file("img/staff.png");
	asset_entry staff;
	staff.key  = "staff.secret";
	staff.path = "img/staff.png";
	doc.assets.push_back(staff);
	REQUIRE(fx.seed_manifest(doc).ok);
	const auto    page = fx.add_page("home", true);
	section_entry gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 1;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	fx.content.add_section(gallery);
	const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
	REQUIRE(granter.has_value());
	const auto drafter = fx.users.create_user("drafter", "Ava Quill", auth::role::student, auth::actor::system());
	REQUIRE(drafter.has_value());
	REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), drafter->user_id, true));
	REQUIRE(sign_in_for_test(fx.users, drafter->user_id, fx.session));

	harness    h{fx};
	const auto live = admin::album_photos_of(fx.manifest.load().document.media_items, "2025");
	auto       with = live;
	with.insert(with.begin() + 1, {.key = "staff.secret", .caption = "A secret caption"});
	h.states = {{.album = "2025", .base = live, .photos = with}};
	h.build();

	h.popups.drop.dropped().emit("g", "staff.secret", 4);
	CHECK(h.writes == 0);
	// One the drafter sees moves past it, counting it.
	h.popups.drop.dropped().emit("g", "album.a", 2);
	CHECK(h.writes == 1);
	CHECK(h.order() == std::vector<std::string>{"staff.secret", "album.b", "album.a", "album.c", "album.d"});

	// Its own page is the 404 to them, by its place in the album.
	CHECK_FALSE(h.page(1));
	CHECK(h.page(2));
	CHECK(render(*h.parent).find("secret") == std::string::npos);
}

// ── The photo's own page, without JavaScript ────────────────────────────────

TEST_CASE("without JavaScript each tile is a link to its photo's own page", "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};

	for(int n = 1; n <= 4; ++n)
	{
		INFO(n);
		const auto html = render(*tile(h, n));
		INFO(html);
		CHECK(html.starts_with("<a"));
		// A page link: relative to the application's root, no session id.
		CHECK(html.find("href=\"admin/pages/p/album/1/" + std::to_string(n) + "\"") != std::string::npos);
		CHECK(html.find("wtd") == std::string::npos);
	}
	CHECK(tile_name(h, 2) == "B, photo 2 of 4");
	// No Remove beside a tile: that is the photo page's.
	CHECK(render(*find_by_id<Wt::WWidget>(*h.root, "g-album-photos")).find("Remove") == std::string::npos);
}

TEST_CASE("a photo's page shows where it sits, its caption and words, Remove and the way back",
          "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};

	REQUIRE(h.page(2));
	CHECK(text_of(*h.root, "album-photo-heading") == "B");
	CHECK(text_of(*h.root, "album-photo-key") == "album.b");
	CHECK(text_of(*h.root, "album-photo-position") == "Position 2 of 4 — after “A”, before “C”");
	for(const auto* const id: {"album-photo-first", "album-photo-earlier", "album-photo-later", "album-photo-last",
	                           "album-photo-save", "album-photo-remove"})
	{
		INFO(id);
		CHECK(enabled(h, id));
	}
	CHECK(find_by_id<Wt::WFormWidget>(*h.root, "album-photo-caption")->valueText().toUTF8() == "B");
	CHECK(find_by_id<Wt::WFormWidget>(*h.root, "album-photo-alt")->valueText().toUTF8() == "Photo B");
	REQUIRE(find_by_id<Wt::WFormWidget>(*h.root, "album-photo-decorative") != nullptr);
	REQUIRE(find_by_id<Wt::WFormWidget>(*h.root, "album-photo-credit") != nullptr);
	// No popup's pieces: no Done, and no form stored as typed.
	CHECK(find_by_id<Wt::WWidget>(*h.root, "album-photo-done") == nullptr);
	CHECK(render(*find_by_id<Wt::WWidget>(*h.root, "album-photo-page")).find("data-working-copy") ==
	      std::string::npos);
	const auto back = render(*find_by_id<Wt::WWidget>(*h.root, "album-photo-back"));
	CHECK(back.find("Back to the editor") != std::string::npos);
	CHECK(back.find("href=\"admin/pages/p/open/1#g-album\"") != std::string::npos);
	CHECK(h.writes == 0);

	// Past the end, nothing: the screen's 404.
	CHECK_FALSE(h.page(5));
	CHECK_FALSE(h.page(0));
}

TEST_CASE("the photo page's moves store the copy and go to the photo's new place", "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};

	REQUIRE(h.page(2));
	click(*h.root, "album-photo-earlier");
	CHECK(h.order() == std::vector<std::string>{"album.b", "album.a", "album.c", "album.d"});
	CHECK(h.went == "/admin/pages/p/album/1/1");

	REQUIRE(h.page(1));
	CHECK_FALSE(enabled(h, "album-photo-first"));
	CHECK_FALSE(enabled(h, "album-photo-earlier"));
	click(*h.root, "album-photo-last");
	CHECK(h.order() == std::vector<std::string>{"album.a", "album.c", "album.d", "album.b"});
	CHECK(h.went == "/admin/pages/p/album/1/4");

	SECTION("a refused move stays, and says why on the page")
	{
		REQUIRE(h.page(4));
		h.went.clear();
		h.answer =
		  admin::album_write{.saved = admin::draft_save::stale, .refusal = std::string{admin::other_tab_words}};
		click(*h.root, "album-photo-first");
		CHECK(h.went.empty());
		CHECK(text_of(*h.root, "album-photo-status") == admin::other_tab_words);
	}
}

TEST_CASE("the photo page's Save stores the caption and words", "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	// The host's rebuild draws the page again, as the screen's does.
	REQUIRE(h.page(3));

	type_into(*h.root, "album-photo-caption", "Cee");
	type_into(*h.root, "album-photo-alt", "The C photo");
	click(*h.root, "album-photo-save");
	REQUIRE(h.states.size() == 1);
	CHECK(h.states.front().photos.at(2).caption == "Cee");
	CHECK(h.states.front().photos.at(2).words.alt_text == "The C photo");
	REQUIRE_FALSE(h.announced.empty());
	CHECK(h.announced.back() == "Saved.");
	CHECK(h.went.empty());

	// Saved again with nothing changed: nothing stored.
	REQUIRE(h.page(3));
	click(*h.root, "album-photo-save");
	CHECK(h.writes == 1);
}

TEST_CASE("the photo page's Remove asks in place, then stores and goes back to the editor",
          "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};
	REQUIRE(h.page(2));

	click(*h.root, "album-photo-remove");
	CHECK(text_of(*h.root, "album-remove-question") == "Remove B from this album?");
	CHECK(text_of(*h.root, "album-remove-explanation") == "It stays on the site until the page is published.");
	CHECK(h.writes == 0);

	SECTION("Keep it takes the question away")
	{
		click(*h.root, "album-remove-safe");
		CHECK(find_by_id<Wt::WWidget>(*h.root, "album-remove-action") == nullptr);
		CHECK(h.writes == 0);
	}
	SECTION("Remove stores and goes back")
	{
		click(*h.root, "album-remove-action");
		CHECK(h.order() == std::vector<std::string>{"album.a", "album.c", "album.d"});
		CHECK(h.went == "/admin/pages/p/open/1#g-album");
		REQUIRE_FALSE(h.announced.empty());
		CHECK(h.announced.back() ==
		      "Removed from the album in your changes. It leaves the site when the page is published.");
	}
}

TEST_CASE("the page editor draws a gallery photo's own page, and the 404 for anything else",
          "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	const auto    page = fx.add_page("album-page", true);
	section_entry gallery;
	gallery.page_id   = page;
	gallery.ordinal   = 1;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	const auto    id  = fx.content.add_section(gallery);
	section_entry text;
	text.page_id       = page;
	text.ordinal       = 2;
	text.type          = "text";
	text.body          = "Words";
	const auto text_id = fx.content.add_section(text);
	const auto seg     = std::to_string(id);
	auto       ctx     = fx.context();

	// The editor's tiles link to it.
	{
		const auto editor = admin::make_page_editor("album-page", ctx);
		REQUIRE(editor != nullptr);
		const auto tile_html = render(*find_by_id<Wt::WWidget>(*editor, "section-" + seg + "-album-photo-2"));
		CHECK(tile_html.find("admin/pages/album-page/album/" + seg + "/2\"") != std::string::npos);
	}

	const auto screen = admin::make_page_editor("album-page", ctx, admin::album_photo_ref{.section = seg, .n = 2});
	REQUIRE(screen != nullptr);
	CHECK(text_of(*screen, "album-photo-position") == "Position 2 of 4 — after “A”, before “C”");
	// The photo, not the form: no fields of the page's, no bar.
	CHECK(find_by_id<Wt::WWidget>(*screen, "page-slug") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "save-draft") == nullptr);
	// Back to the editor with the gallery's section drawn open, scrolled to
	// its album.
	CHECK(render(*find_by_id<Wt::WWidget>(*screen, "album-photo-back"))
	        .find("href=\"admin/pages/album-page/open/" + seg + "#section-" + seg + "-album\"") !=
	      std::string::npos);

	type_into(*screen, "album-photo-caption", "Bee");
	click(*screen, "album-photo-save");
	const auto copy = fx.drafts.find_unsaved(fx.session.user_id, admin::entity_kind::page, page);
	REQUIRE(copy.has_value());
	REQUIRE(copy->payload.album_states.size() == 1);
	CHECK(copy->payload.album_states.front().photos.at(1).caption == "Bee");
	// The page's own fields are kept as they were.
	CHECK(copy->payload.snapshot_json.find("\"album-page\"") != std::string::npos);

	CHECK(admin::make_page_editor("album-page", ctx, admin::album_photo_ref{.section = seg, .n = 5}) == nullptr);
	CHECK(admin::make_page_editor("album-page", ctx,
	                              admin::album_photo_ref{.section = std::to_string(text_id), .n = 1}) == nullptr);
	CHECK(admin::make_page_editor("album-page", ctx, admin::album_photo_ref{.section = "999", .n = 1}) == nullptr);
	CHECK(admin::make_page_editor("album-page", ctx, admin::album_photo_ref{.section = "new-1", .n = 1}) == nullptr);
	CHECK(admin::make_page_editor("no-such-page", ctx, admin::album_photo_ref{.section = seg, .n = 1}) == nullptr);
}

TEST_CASE("the robot editor draws a gallery photo's own page, and the 404 past its end",
          "[album-editor][photo-page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	editor_fixture   fx;
	fx.sign_in_as(auth::role::coach);
	auto doc = four_photos(fx);
	for(auto& item: doc.media_items)
	{
		item.album = "tim-2025";
	}
	REQUIRE(fx.seed_manifest(doc).ok);
	robot_entry robot;
	robot.year = 2025;
	robot.name = "Tim";
	robot.slug = "tim-2025";
	robot.id   = fx.content.add_robot(robot);
	auto ctx   = fx.context();

	{
		const auto editor = admin::make_robot_editor(robot.id, ctx);
		REQUIRE(editor != nullptr);
		const auto tile_html = render(*find_by_id<Wt::WWidget>(*editor, "robot-gallery-album-photo-3"));
		CHECK(tile_html.find("admin/robots/" + std::to_string(robot.id) + "/album/3\"") != std::string::npos);
	}

	const auto screen = admin::make_robot_editor(robot.id, ctx, admin::album_photo_ref{.section = {}, .n = 4});
	REQUIRE(screen != nullptr);
	CHECK(text_of(*screen, "album-photo-position") == "Position 4 of 4 — last, after “C”");
	CHECK(find_by_id<Wt::WWidget>(*screen, "robot-name") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "save-draft") == nullptr);
	CHECK(render(*find_by_id<Wt::WWidget>(*screen, "album-photo-back"))
	        .find("admin/robots/" + std::to_string(robot.id) + "\"") != std::string::npos);
	CHECK(admin::make_robot_editor(robot.id, ctx, admin::album_photo_ref{.section = {}, .n = 5}) == nullptr);
}

TEST_CASE("the grid is the copy merged with the live album now, as Publish would leave it", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	auto doc = four_photos(fx);
	REQUIRE(fx.seed_manifest(doc).ok);
	harness h{fx};
	// The copy began on a b c d and moved d first; B's caption changed.
	const auto base = admin::album_photos_of(doc.media_items, "2025");
	auto       mine = base;
	admin::move_photo(mine, 3, 0);
	mine[2].caption = "B mine";
	h.states        = {{.album = "2025", .base = base, .photos = mine}};

	// Live since: c removed, a's caption fixed, and a new photo e added.
	std::erase_if(doc.media_items, [](const media_item_entry& i) { return i.asset_key == "album.c"; });
	doc.media_items[0].caption = "A fixed";
	fx.write_media_file("img/e.png");
	doc.assets.push_back(asset_entry{.key = "album.e", .path = "img/e.png"});
	media_item_entry e;
	e.year           = 2025;
	e.album          = "2025";
	e.asset_key      = "album.e";
	e.ordinal        = 9;
	e.caption        = "E";
	e.words.alt_text = "Photo E";
	doc.media_items.push_back(e);
	REQUIRE(fx.manifest.save(doc, fx.manifest.load().on_disk_text).ok);
	h.build();

	CHECK(tile_name(h, 1) == "D, photo 1 of 4");
	CHECK(tile_name(h, 2) == "A fixed, photo 2 of 4");
	CHECK(tile_name(h, 3) == "B mine, photo 3 of 4");
	CHECK(tile_name(h, 4) == "E, photo 4 of 4");
	CHECK(tile(h, 5) == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*h.root, "g-album-removed") == nullptr);

	// A move counts in what the grid shows, and stores the rebased state.
	open_tile(h, 4);
	click(*h.root, "album-photo-first");
	CHECK(h.order() == std::vector<std::string>{"album.e", "album.d", "album.a", "album.b"});
	CHECK(h.states.front().base == admin::album_photos_of(fx.manifest.load().document.media_items, "2025"));
	CHECK(tile_name(h, 3) == "A fixed, photo 3 of 4");
}

TEST_CASE("a removed photo whose image was deleted since cannot be put back", "[album-editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	auto doc = four_photos(fx);
	REQUIRE(fx.seed_manifest(doc).ok);
	harness h{fx};
	open_tile(h, 2);
	click(*h.root, "album-photo-remove");
	click(*h.root, "album-remove-action");
	REQUIRE(find_by_id<Wt::WPushButton>(*h.root, "g-album-undo-1") != nullptr);

	// The image is deleted from the image list while the Undo is on screen
	// (its album entry with it), and the copy's base still holds its words.
	std::erase_if(doc.media_items, [](const media_item_entry& i) { return i.asset_key == "album.b"; });
	std::erase_if(doc.assets, [](const asset_entry& a) { return a.key == "album.b"; });
	REQUIRE(fx.manifest.save(doc, fx.manifest.load().on_disk_text).ok);
	h.states.front().base = admin::album_photos_of(four_photos(fx).media_items, "2025");
	const auto writes     = h.writes;

	click(*h.root, "g-album-undo-1");
	CHECK(h.writes == writes);
	CHECK_FALSE(std::ranges::contains(h.order(), std::string{"album.b"}));
	REQUIRE_FALSE(h.reports.empty());
	CHECK(h.reports.back() == "That image was deleted from the site, so it cannot be put back in the album.");
}

TEST_CASE("the album block carries the id Used in lands on", "[album-editor][anchors]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fx;
	fx.sign_in_as(auth::role::coach);
	REQUIRE(fx.seed_manifest(four_photos(fx)).ok);
	harness h{fx};

	auto* const album = find_by_id<Wt::WContainerWidget>(*h.root, "g-album");
	REQUIRE(album != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*album, "g-album-photos") != nullptr);
}
