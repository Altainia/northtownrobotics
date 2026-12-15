#include <Wt/WFileUpload.h>
#include <Wt/WAnchor.h>
#include <Wt/WComboBox.h>
#include <Wt/WImage.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WStringStream.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <vips/vips.h>
#include <algorithm>
#include <chrono>
#include <tuple>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "admin/image_picker.hpp"
#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "admin/page_editor.hpp"
#include "admin/people_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin/sponsor_editor.hpp"
#include "admin/upload_form.hpp"
#include "admin_test_fixture.hpp"
#include "legacy_albums.hpp"
#include "auth/capability.hpp"
#include "media/image_shrink.hpp"
#include "paths.hpp"
#include "png_fixtures.hpp"
#include "request_limit_guard.hpp"
#include "widgets/modal_dialog.hpp"
#include "put_copy.hpp"
#include "toast_capture.hpp"

// The image picker (admin/image_picker.hpp), driven through the controls a
// coach presses: the robot editor's Choose image… button for the field case,
// and a bare dialog for the picker on its own.

namespace
{
	// The placement step's Done, the place described first: its words start
	// empty (an image has none of its own, and another place's are never
	// copied in), and an undescribed place is refused.
	void describe_and_done(Wt::WWidget& root, const std::string& words = "Described where it is used")
	{
		auto* const alt = find_by_id<Wt::WFormWidget>(root, "placement-alt");
		if(alt != nullptr && alt->valueText().empty())
		{
			type_into(root, "placement-alt", words);
		}
		click(root, "placement-done");
	}

	// The robot editor places its hero (drafts spec §4): a choice goes on to
	// the placement step, whose Done sets the field.
	void finish_placement(Wt::WWidget& root)
	{
		if(find_by_id<Wt::WPushButton>(root, "placement-done") != nullptr)
		{
			describe_and_done(root);
		}
	}
	// A tile is a <button> container, not a WPushButton, so the fixture's
	// click() cannot press it.
	void press(Wt::WWidget& root, const std::string& id)
	{
		auto* const widget = find_by_id<Wt::WInteractWidget>(root, id);
		REQUIRE(widget != nullptr);
		widget->clicked().emit(Wt::WMouseEvent{});
	}

	// What a typed search does: the value, then the input event.
	void search(Wt::WWidget& root, const std::string& query)
	{
		auto* const box = find_by_id<Wt::WLineEdit>(root, "picker-search");
		REQUIRE(box != nullptr);
		box->setValueText(Wt::WString::fromUTF8(query));
		box->textInput().emit();
	}

	bool tile_visible(Wt::WWidget& root, const std::string& id)
	{
		auto* const tile = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(tile != nullptr);
		// The tile's <li> is what the filter hides.
		return !tile->parent()->isHidden();
	}

	// The tile whose key is `key`, by its text: tiles are ordered by key, but a
	// test that assumes an index would pass against a picker that ignored the
	// order.
	std::string tile_for(Wt::WWidget& root, const std::string& key)
	{
		for(int i = 0; i < 20; ++i)
		{
			const auto  id   = "picker-tile-" + std::to_string(i);
			auto* const tile = find_by_id<Wt::WWidget>(root, id);
			if(tile == nullptr)
			{
				break;
			}
			if(render(*tile).find(">" + key + "<") != std::string::npos)
			{
				return id;
			}
		}
		FAIL("no tile for " << key);
		return {};
	}

	media::manifest_document two_images(editor_fixture& fixture)
	{
		fixture.write_media_file("img/robot.png");
		fixture.write_media_file("img/sponsor.png");
		media::manifest_document document;
		asset_entry              robot;
		robot.key  = "robot.tim.hero";
		robot.path = "img/robot.png";
		asset_entry sponsor;
		sponsor.key     = "sponsor.atlas";
		sponsor.path    = "img/sponsor.png";
		document.assets = {sponsor, robot};
		return document;
	}

	std::string valid_png()
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		return builder.bytes;
	}

	// A dialog on its own, for the picker cases that need no editor.
	struct bare_picker
	{
		Wt::WContainerWidget root;
		ui::modal_dialog*    dialog{root.addNew<ui::modal_dialog>("picker-dialog", "Pick")};
	};
} // namespace

TEST_CASE("choosing a tile and Use fills the field and saves nothing", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	robot_entry robot;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.year           = 2025;
	robot.hero_asset_key = "old.key";
	robot.id             = fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(editor != nullptr);

	// Beside the field, named for what it chooses.
	const auto html = render(*editor);
	CHECK(html.find("aria-label=\"Choose image: Hero image for Unnamed Robot (2025)\"") != std::string::npos);

	// A typed edit elsewhere, not yet saved.
	type_into(*editor, "robot-season", "Typed but not saved");

	click(*editor, "robot-hero-asset-key-choose");
	auto* const dialog = find_by_id<ui::modal_dialog>(*editor, "picker-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(text_of(*editor, "picker-dialog-title") == "Hero image for Unnamed Robot (2025)");
	// An image has no words of its own: a tile's picture is alt="", with
	// its key and file name as text beside it.
	CHECK(render(*dialog).find("alt=\"Tim lifting a cone\"") == std::string::npos);

	// Nothing to Use until a tile is pressed.
	auto* const use_before = find_by_id<Wt::WPushButton>(*editor, "picker-use");
	REQUIRE(use_before != nullptr);
	CHECK(use_before->parent()->isHidden());

	const auto tile = tile_for(*editor, "robot.tim.hero");
	CHECK(render(*find_by_id<Wt::WWidget>(*editor, tile)).find("alt=\"\"") != std::string::npos);
	CHECK(render(*find_by_id<Wt::WWidget>(*editor, tile)).find(">robot.png<") != std::string::npos);
	press(*editor, tile);
	CHECK(render(*find_by_id<Wt::WWidget>(*editor, tile)).find("aria-pressed=\"true\"") != std::string::npos);
	auto* const use = find_by_id<Wt::WPushButton>(*editor, "picker-use");
	REQUIRE(use != nullptr);
	CHECK(use->text().toUTF8() == "Use robot.tim.hero");

	bool        changed = false;
	auto* const field   = find_by_id<Wt::WLineEdit>(*editor, "robot-hero-asset-key");
	REQUIRE(field != nullptr);
	field->changed().connect([&changed] { changed = true; });

	click(*editor, "picker-use");
	// The hero is placed (drafts spec §4): its alt text as used here, which
	// starts empty (never filled in from the image or another place), then
	// Done.
	CHECK(dialog->is_open());
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "placement-alt")->valueText().empty());
	type_into(*editor, "placement-alt", "Tim lifting a cone");
	click(*editor, "placement-done");
	CHECK_FALSE(dialog->is_open());
	CHECK(field->valueText().toUTF8() == "robot.tim.hero");
	// Marked changed as a typed edit would be.
	CHECK(changed);
	// The other field's typed value is untouched.
	CHECK(find_by_id<Wt::WLineEdit>(*editor, "robot-season")->valueText().toUTF8() == "Typed but not saved");

	// And nothing was saved: the stored row is as it was, and no revision.
	const auto stored = fixture.content.find_robot_by_id(robot.id);
	REQUIRE(stored.has_value());
	CHECK(stored->hero_asset_key == "old.key");
	CHECK(stored->season.empty());
	CHECK(fixture.revisions.recent(10).empty());
}

TEST_CASE("the search filters by key, by file name and by the words of a place that shows the image", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: opening the picker re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	auto document = two_images(fixture);
	// The sponsor logo is shown in an album, described there: the words a
	// search can find it by. The image's own old alt text is not.
	media_item_entry shown;
	shown.asset_key      = "sponsor.atlas";
	shown.album          = "2025";
	shown.year           = 2025;
	shown.ordinal        = 1;
	shown.words.alt_text = "The Atlas Tube logo at the reveal";
	document.media_items.push_back(shown);
	REQUIRE(fixture.seed_manifest(document).ok);
	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

	const auto robot   = tile_for(host.root, "robot.tim.hero");
	const auto sponsor = tile_for(host.root, "sponsor.atlas");
	CHECK(tile_visible(host.root, robot));
	CHECK(tile_visible(host.root, sponsor));

	// By key, case-insensitively.
	search(host.root, "ROBOT.tim");
	CHECK(tile_visible(host.root, robot));
	CHECK_FALSE(tile_visible(host.root, sponsor));

	// By a place's words.
	search(host.root, "tube logo at the");
	CHECK_FALSE(tile_visible(host.root, robot));
	CHECK(tile_visible(host.root, sponsor));
	CHECK(text_of(host.root, "picker-matches") == "1 of 2 images match.");

	// By file name.
	search(host.root, "ROBOT.PNG");
	CHECK(tile_visible(host.root, robot));
	CHECK_FALSE(tile_visible(host.root, sponsor));

	// Never by the image's own alt text: an image has none.
	search(host.root, "lifting a cone");
	CHECK_FALSE(tile_visible(host.root, robot));
	CHECK(render(host.root).find("Search by key, file name or description") != std::string::npos);

	// Cleared, everything is back.
	search(host.root, "  ");
	CHECK(tile_visible(host.root, robot));
	CHECK(tile_visible(host.root, sponsor));
}

TEST_CASE("a search with no matches, and an empty image list, each say so in a sentence", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	SECTION("no matches")
	{
		editor_fixture fixture;
		// Signed in: opening the picker re-checks the sign-in.
		fixture.sign_in_as(auth::role::admin);
		REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
		auto        ctx = fixture.context();
		bare_picker host;
		admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

		search(host.root, "zebra");
		CHECK(text_of(host.root, "picker-matches") == "No image's key, file name or description contains \"zebra\".");
		CHECK_FALSE(tile_visible(host.root, "picker-tile-0"));
		CHECK_FALSE(tile_visible(host.root, "picker-tile-1"));
	}

	SECTION("an empty image list")
	{
		editor_fixture fixture;
		// Signed in: opening the picker re-checks the sign-in.
		fixture.sign_in_as(auth::role::admin);
		REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
		auto        ctx = fixture.context();
		bare_picker host;
		admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

		CHECK(text_of(host.root, "picker-empty").find("The image list is empty") != std::string::npos);
		// No grid, and no search box over nothing.
		CHECK(find_by_id<Wt::WWidget>(host.root, "picker-tile-0") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(host.root, "picker-search") == nullptr);
	}
}

TEST_CASE("reopening after a refused upload shows no error and empty fields", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto        ctx = fixture.context();
	bare_picker host;
	bool        fired = false;
	const auto  open  = [&] {
    admin::open_image_picker(*host.dialog, ctx, {.title = "Pick", .initial_tab = admin::picker_tab::add},
		                           [&fired](const std::string&) { fired = true; });
	};

	open();
	type_into(host.root, "picker-upload-key", "half.typed");
	auto* const picker = find_by_id<admin::image_picker>(host.root, "image-picker");
	REQUIRE(picker != nullptr);
	picker->receive_upload(std::string{"not an image at all"});
	CHECK_FALSE(text_of(host.root, "picker-summary").empty());
	// A refusal stays in the popup and chooses nothing.
	CHECK(host.dialog->is_open());
	CHECK_FALSE(fired);

	host.dialog->close();
	CHECK_FALSE(fired);
	open();
	CHECK(text_of(host.root, "picker-summary").empty());
	CHECK(find_by_id<Wt::WLineEdit>(host.root, "picker-upload-key")->valueText().empty());
	// The upload form asks for no words: each place describes the image.
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-upload-alt") == nullptr);
}

TEST_CASE("a successful upload in the picker fires chosen with the new key", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto        ctx = fixture.context();
	bare_picker host;
	std::string chosen;
	admin::open_image_picker(*host.dialog, ctx,
	                         {.title           = "Add an image for \"new.photo\"",
	                          .prefill_key     = "new.photo",
	                          .initial_tab     = admin::picker_tab::add,
	                          .show_choose_tab = false},
	                         [&chosen](const std::string& key) { chosen = key; });

	// Opened on Add with the key filled in, and no Choose tab at all.
	CHECK(find_by_id<Wt::WLineEdit>(host.root, "picker-upload-key")->valueText().toUTF8() == "new.photo");
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-tab-choose") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-search") == nullptr);

	find_by_id<admin::image_picker>(host.root, "image-picker")->receive_upload(valid_png());

	CHECK(chosen == "new.photo");
	CHECK_FALSE(host.dialog->is_open());
	// It really is in the image list now.
	const auto loaded = fixture.manifest.load();
	CHECK(std::ranges::any_of(loaded.document.assets, [](const asset_entry& a) { return a.key == "new.photo"; }));
}

TEST_CASE("the picker's tabs are a tablist, and each tab selects its panel", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: opening the picker re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

	const auto html = render(*host.dialog);
	CHECK(html.find("role=\"tablist\"") != std::string::npos);
	auto* const choose = find_by_id<Wt::WWidget>(host.root, "picker-tab-choose");
	auto* const add    = find_by_id<Wt::WWidget>(host.root, "picker-tab-add");
	REQUIRE(choose != nullptr);
	REQUIRE(add != nullptr);
	CHECK(render(*choose).find("aria-selected=\"true\"") != std::string::npos);
	CHECK(render(*choose).find("aria-controls=\"picker-panel-choose\"") != std::string::npos);
	CHECK(render(*add).find("aria-selected=\"false\"") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-panel-add")->isHidden());

	click(host.root, "picker-tab-add");
	CHECK(render(*find_by_id<Wt::WWidget>(host.root, "picker-tab-add")).find("aria-selected=\"true\"") !=
	      std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-panel-choose")->isHidden());
	CHECK_FALSE(find_by_id<Wt::WWidget>(host.root, "picker-panel-add")->isHidden());
}

TEST_CASE("an unfinished upload's tile says so instead of drawing a broken image", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: opening the picker re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	std::filesystem::create_directories(fixture.media_root / "pending");
	fixture.write_media_file("pending/half.png");
	media::manifest_document document;
	asset_entry              half;
	half.key  = "half.done";
	half.path = "pending/half.png";
	document.assets.push_back(half);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

	const auto tile = render(*find_by_id<Wt::WWidget>(host.root, tile_for(host.root, "half.done")));
	CHECK(tile.find("<img") == std::string::npos);
	CHECK(tile.find("pending/") == std::string::npos);
	CHECK(tile.find("no picture yet") != std::string::npos);
}

TEST_CASE("a page section gets a picker only when its key names an image", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	const auto page    = fixture.add_page("picker-page", true);
	const auto hero    = fixture.add_section(page, 1, "hero");
	const auto gallery = fixture.add_section(page, 2, "gallery");

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("picker-page", ctx);
	REQUIRE(editor != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*editor, "section-" + std::to_string(hero) + "-asset-key-choose") != nullptr);
	// A gallery's asset_key is an album name, not an image.
	CHECK(find_by_id<Wt::WWidget>(*editor, "section-" + std::to_string(gallery) + "-asset-key") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*editor, "section-" + std::to_string(gallery) + "-asset-key-choose") ==
	      nullptr);
}

TEST_CASE("without JavaScript Choose image… is a sentence", "[picker]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	robot_entry robot;
	robot.name = "Unnamed Robot";
	robot.slug = "unnamed-robot";
	robot.id   = fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(editor != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*editor, "robot-hero-asset-key-choose") == nullptr);
	CHECK(render(*editor).find("Choosing an image needs JavaScript") != std::string::npos);
}

TEST_CASE("Add image on a missing key uploads under that key and the row leaves the list", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	const auto page = fixture.add_page("wants-photos", true);
	for(const auto& [ordinal, key]: {std::pair{1, "first.photo"}, std::pair{2, "second.photo"}})
	{
		section_entry section;
		section.page_id   = page;
		section.ordinal   = ordinal;
		section.type      = "hero";
		section.asset_key = key;
		fixture.content.add_section(section);
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-unresolved") == "2");
	auto* const add = find_by_id<Wt::WPushButton>(*screen, "dashboard-missing-add-1");
	REQUIRE(add != nullptr);
	CHECK(add->text().toUTF8() == "Add image");
	CHECK(render(*add).find("aria-label=\"Add image for first.photo\"") != std::string::npos);

	click(*screen, "dashboard-missing-add-1");
	// Opened on Add, the key already in, with Choose beside it.
	CHECK(find_by_id<Wt::WLineEdit>(*screen, "picker-upload-key")->valueText().toUTF8() == "first.photo");
	REQUIRE(find_by_id<Wt::WWidget>(*screen, "picker-tab-choose") != nullptr);
	CHECK(render(*find_by_id<Wt::WWidget>(*screen, "picker-tab-add")).find("aria-selected=\"true\"") !=
	      std::string::npos);
	find_by_id<admin::image_picker>(*screen, "image-picker")->receive_upload(valid_png());

	CHECK(text_of(*screen, "count-unresolved") == "1");
	const auto missing = render(*find_by_id<Wt::WWidget>(*screen, "dashboard-missing"));
	CHECK(missing.find("first.photo") == std::string::npos);
	CHECK(missing.find("second.photo") != std::string::npos);
	// Used the moment it exists, so it is not unused either.
	CHECK(text_of(*screen, "count-unused").empty());
	// Shown only once described (alt text per use): the section has no words
	// yet, so the sentence says so, and Missing descriptions counts it.
	CHECK((render(*screen) + test_support::toast_said())
	        .find("The places that refer to it show it once each is described") != std::string::npos);
	CHECK(text_of(*screen, "count-undescribed") == "1");
}

TEST_CASE("Choose on a missing key re-points every reference after a summary", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	auto             document = two_images(fixture);
	media_item_entry item;
	item.year      = 2024;
	item.album     = "2024";
	item.asset_key = "gallery.gone";
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	robot_entry robot;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.year           = 2025;
	robot.hero_asset_key = "robot.gone";
	robot.id             = fixture.content.add_robot(robot);
	const auto    page   = fixture.add_page("wants-photos", true);
	section_entry section;
	section.page_id   = page;
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "robot.gone";
	section.id        = fixture.content.add_section(section);
	// The second key: a gallery entry alone uses it.
	robot_entry other    = robot;
	other.slug           = "other-robot";
	other.name           = "Other Robot";
	other.hero_asset_key = "gallery.gone";
	other.id             = fixture.content.add_robot(other);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-unresolved") == "2");
	// Sorted by key: gallery.gone, then robot.gone.
	click(*screen, "dashboard-missing-add-2");
	click(*screen, "picker-tab-choose");
	// Sorted by key: robot.tim.hero is the first tile.
	press(*screen, "picker-tile-0");
	click(*screen, "picker-use");

	// The question, over the picker, and nothing changed yet. The picker
	// is back on its grid underneath, the tile still picked.
	auto* const question = find_by_id<ui::modal_dialog>(*screen, "repoint-confirmation");
	REQUIRE(question != nullptr);
	CHECK(question->is_open());
	CHECK(find_by_id<ui::modal_dialog>(*screen, "review-dialog")->is_open());
	CHECK(question->title() == "Use \"robot.tim.hero\" for all of these?");
	CHECK(render(*question).find("2 places refer to \"robot.gone\", and will show \"robot.tim.hero\" instead:") !=
	      std::string::npos);
	const auto uses = render(*find_by_id<Wt::WWidget>(*screen, "repoint-uses"));
	CHECK(uses.find("Robot: Unnamed Robot (2025)") != std::string::npos);
	CHECK(uses.find("Page: Title wants-photos, section 1") != std::string::npos);
	CHECK(fixture.content.find_robot_by_id(robot.id)->hero_asset_key == "robot.gone");
	CHECK(find_by_id<Wt::WWidget>(*screen, "picker-review")->isHidden());
	CHECK_FALSE(find_by_id<Wt::WWidget>(*screen, "picker-panel-choose")->isHidden());

	// Cancel closes only the question: the grid, the tile still picked.
	click(*screen, "repoint-confirm-safe");
	CHECK_FALSE(question->is_open());
	CHECK(find_by_id<ui::modal_dialog>(*screen, "review-dialog")->is_open());
	CHECK(find_by_id<Wt::WPushButton>(*screen, "picker-use")->text().toUTF8() == "Use robot.tim.hero");
	CHECK(fixture.content.find_robot_by_id(robot.id)->hero_asset_key == "robot.gone");
	click(*screen, "picker-use");

	auto* const confirm = find_by_id<Wt::WPushButton>(*screen, "repoint-confirm-action");
	REQUIRE(confirm != nullptr);
	CHECK(confirm->text().toUTF8() == "Use robot.tim.hero for all of these");
	CHECK(confirm->hasStyleClass("button-primary"));
	click(*screen, "repoint-confirm-action");
	CHECK_FALSE(question->is_open());
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "review-dialog")->is_open());

	CHECK(fixture.content.find_robot_by_id(robot.id)->hero_asset_key == "robot.tim.hero");
	CHECK(fixture.content.load_sections(page)[0].asset_key == "robot.tim.hero");
	CHECK(text_of(*screen, "count-unresolved") == "1");
	const auto missing = render(*find_by_id<Wt::WWidget>(*screen, "dashboard-missing"));
	CHECK(missing.find("robot.gone") == std::string::npos);
	// The chosen image is used now, so it has left the unused list.
	CHECK(text_of(*screen, "count-unused") == "1");
	const auto unused_page =
	  admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::unused)}, ctx);
	CHECK(render(*find_by_id<Wt::WWidget>(*unused_page, "dashboard-unused")).find("robot.tim.hero") ==
	      std::string::npos);
	CHECK((render(*screen) + test_support::toast_said())
	        .find("Changed 2 places to use \"robot.tim.hero\" instead of \"robot.gone\"") != std::string::npos);

	// The gallery-only key: the summary says it cannot be changed here,
	// and there is nothing to confirm.
	click(*screen, "dashboard-missing-add-1");
	click(*screen, "picker-tab-choose");
	press(*screen, "picker-tile-0");
	click(*screen, "picker-use");
	CHECK(find_by_id<Wt::WWidget>(*screen, "repoint-nothing") == nullptr);
	CHECK(find_by_id<ui::modal_dialog>(*screen, "repoint-confirmation")->is_open());
	CHECK(find_by_id<Wt::WPushButton>(*screen, "repoint-confirm-action") != nullptr);
	const auto gallery = text_of(*screen, "repoint-gallery");
	CHECK(gallery.find("1 album photo also uses \"gallery.gone\"") != std::string::npos);
	// Album photos change in the album's own editor now, never on Media.
	CHECK(gallery.find("on Media") == std::string::npos);
	CHECK(gallery.find("the album's editor") != std::string::npos);
	click(*screen, "repoint-confirm-action");
	CHECK(fixture.content.find_robot_by_id(other.id)->hero_asset_key == "robot.tim.hero");
	// The gallery entry still uses it, so the row stays, its uses redrawn.
	CHECK(text_of(*screen, "count-unresolved") == "1");
	const auto still = render(*find_by_id<Wt::WWidget>(*screen, "dashboard-missing"));
	CHECK(still.find("gallery.gone") != std::string::npos);
	CHECK(still.find("Robot: Other Robot") == std::string::npos);
	CHECK((render(*screen) + test_support::toast_said()).find("stays in the list until nothing refers to it") !=
	      std::string::npos);
	CHECK((render(*screen) + test_support::toast_said()).find("1 album photo still uses \"gallery.gone\"") !=
	      std::string::npos);
	CHECK(render(*screen).find("on Media") == std::string::npos);
}

TEST_CASE("the re-point summary says what is true of working copies, naming nobody", "[picker][unsaved]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);

	robot_entry robot;
	robot.name = "Tim";
	robot.slug = "tim";
	robot.year = 2025;
	robot.id   = fixture.content.add_robot(robot);
	// Someone's copy alone names "robot.gone".
	robot.hero_asset_key = "robot.gone";
	admin::draft_payload copy;
	copy.snapshot_json = admin::to_json(robot);
	REQUIRE(test_support::put_copy(fixture.drafts, 4242, admin::entity_kind::robot, robot.id, copy));

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	REQUIRE(screen != nullptr);
	// A key only a copy names is not Missing: only its owner can change it.
	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-missing-add-1") == nullptr);
	CHECK(render(*screen).find("robot.gone") == std::string::npos);

	// Beside a live use: the live robot is re-pointed, the copy sentence
	// added, and the copy left as its owner typed it.
	robot_entry live = robot;
	live.slug        = "other";
	live.name        = "Other";
	live.id          = fixture.content.add_robot(live);
	const auto again = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	click(*again, "dashboard-missing-add-1");
	click(*again, "picker-tab-choose");
	press(*again, "picker-tile-0");
	click(*again, "picker-use");
	CHECK(text_of(*again, "repoint-copies") ==
	      "Someone's unsaved changes use it; it can be removed once they save or discard them.");
	REQUIRE(find_by_id<Wt::WPushButton>(*again, "repoint-confirm-action") != nullptr);
	click(*again, "repoint-confirm-action");
	CHECK(fixture.content.find_robot_by_id(live.id)->hero_asset_key == "robot.tim.hero");
	CHECK(admin::robot_from_json(
	        fixture.drafts.find_unsaved(4242, admin::entity_kind::robot, robot.id)->payload.snapshot_json)
	        ->hero_asset_key == "robot.gone");
}

// The picker's Add tab adds. A key another robot or sponsor already uses is
// refused, never replaced everywhere it appears (/admin/media's own upload,
// which does replace, is accept_upload's default and pinned in
// test_media_editor.cpp's re-upload case).
TEST_CASE("the picker's Add tab refuses a key that is already an image", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto  before = fixture.manifest.load().on_disk_text;
	auto        ctx    = fixture.context();
	bare_picker host;
	bool        fired = false;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick", .initial_tab = admin::picker_tab::add},
	                         [&fired](const std::string&) { fired = true; });

	type_into(host.root, "picker-upload-key", "robot.tim.hero");
	find_by_id<admin::image_picker>(host.root, "image-picker")->receive_upload(valid_png());

	CHECK(text_of(host.root, "picker-summary") ==
	      "That key is already an image — choose it on the Choose tab, or use a different key.");
	CHECK(host.dialog->is_open());
	CHECK_FALSE(fired);
	CHECK(fixture.manifest.load().on_disk_text == before);
	std::ifstream in{fixture.media_root / "img" / "robot.png", std::ios::binary};
	CHECK(std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}} == "a real file");
}

// The key is checked at Upload's press, before anything is sent: a taken or
// blank key is refused on the Key field, and nothing says "Sending…".
TEST_CASE("the picker's Add tab checks the key at the press, before the file is sent", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick", .initial_tab = admin::picker_tab::add},
	                         [](const std::string&) {});

	SECTION("a key that is already an image")
	{
		type_into(host.root, "picker-upload-key", "robot.tim.hero");
		click(host.root, "picker-upload-submit");
		CHECK(text_of(host.root, "picker-upload-key-error") ==
		      "That key is already an image — choose it on the Choose tab, or use a different key.");
	}
	SECTION("no key")
	{
		click(host.root, "picker-upload-submit");
		CHECK(text_of(host.root, "picker-upload-key-error") ==
		      "Give the image a key — a short name like robot.tim.hero that the page content refers to.");
	}
	CHECK(find_by_id<Wt::WFormWidget>(host.root, "picker-upload-key")->attributeValue("aria-invalid") == "true");
	CHECK(text_of(host.root, "picker-upload-progress-status").empty());
}

// R12 end to end: what the picker fills in is what the editor's own Save
// stores.
TEST_CASE("a key chosen in the robot editor's picker is what Save draft stores, with its placement", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	robot_entry robot;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.year           = 2025;
	robot.hero_asset_key = "old.key";
	robot.id             = fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(editor != nullptr);

	click(*editor, "robot-hero-asset-key-choose");
	press(*editor, tile_for(*editor, "robot.tim.hero"));
	click(*editor, "picker-use");
	type_into(*editor, "placement-alt", "Tim lifting a cone, on the robot's page");
	click(*editor, "placement-done");
	click(*editor, "save-draft");

	const auto draft = fixture.drafts.find(admin::entity_kind::robot, robot.id);
	REQUIRE(draft.has_value());
	CHECK(admin::robot_from_json(draft->payload.snapshot_json)->hero_asset_key == "robot.tim.hero");
	REQUIRE(draft->payload.placements.size() == 1);
	CHECK(draft->payload.placements.front().where == "robot-hero");
	CHECK(draft->payload.placements.front().alt_text == "Tim lifting a cone, on the robot's page");
	// A draft: the live robot is unchanged until it is published.
	CHECK(fixture.content.find_robot_by_id(robot.id)->hero_asset_key == "old.key");
}

namespace
{
	const std::string svg_with_picture = "<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"#x\"/>"
	                                     "<rect width=\"2\" height=\"2\"/></svg>";

	// The live region's text: add_live_region gives it only its class.
	std::string live_text(Wt::WWidget& widget)
	{
		// A confirmation is a toast: what the page's toasts last said.
		(void)widget;
		return test_support::toast_said();
	}
} // namespace

TEST_CASE("an upload whose SVG lost something tells the caller, before chosen", "[picker][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto                     ctx = fixture.context();
	bare_picker              host;
	std::vector<std::string> heard;
	const auto               open = [&](const std::string& key) {
    admin::open_image_picker(
      *host.dialog, ctx,
      {.title       = "Pick",
		                 .prefill_key = key,
		                 .initial_tab = admin::picker_tab::add,
		                 .removed = [&heard](const std::string& removed) { heard.push_back("removed: " + removed); }},
      [&heard](const std::string& chosen) { heard.push_back("chosen: " + chosen); });
	};

	open("sponsor.new");
	find_by_id<admin::image_picker>(host.root, "image-picker")->receive_upload(svg_with_picture);
	CHECK(heard ==
	      std::vector<std::string>{"removed: Removed from the SVG: an embedded picture.", "chosen: sponsor.new"});

	// Nothing removed, nothing said: a PNG never has notes.
	heard.clear();
	open("photo.new");
	find_by_id<admin::image_picker>(host.root, "image-picker")->receive_upload(valid_png());
	CHECK(heard == std::vector<std::string>{"chosen: photo.new"});
}

TEST_CASE("the robot editor announces what an SVG uploaded from its picker lost", "[picker][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	robot_entry robot;
	robot.name = "Unnamed Robot";
	robot.slug = "unnamed-robot-2025";
	robot.year = 2025;
	robot.id   = fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(editor != nullptr);

	click(*editor, "robot-hero-asset-key-choose");
	click(*editor, "picker-tab-add");
	type_into(*editor, "picker-upload-key", "robot.drawing");
	find_by_id<admin::image_picker>(*editor, "image-picker")->receive_upload(svg_with_picture);
	// The hero's placement step, then Done.
	describe_and_done(*editor);

	CHECK(find_by_id<Wt::WLineEdit>(*editor, "robot-hero-asset-key")->valueText().toUTF8() == "robot.drawing");
	// The confirmation fades; what the SVG lost is a note that stays.
	CHECK(live_text(*editor) == "Added robot.drawing to the image list.");
	CHECK(render(*editor).find("Removed from the SVG: an embedded picture.") != std::string::npos);
}

TEST_CASE("Add image on a missing key says what an uploaded SVG lost", "[picker][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	section_entry section;
	section.page_id   = fixture.add_page("wants-a-logo", true);
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "team.logo";
	fixture.content.add_section(section);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	REQUIRE(screen != nullptr);
	click(*screen, "dashboard-missing-add-1");
	find_by_id<admin::image_picker>(*screen, "image-picker")->receive_upload(svg_with_picture);

	CHECK(
	  live_text(*screen) ==
	  "Uploaded the image for \"team.logo\". The places that refer to it show it once each is described: Missing "
	  "descriptions lists those that are not.");
	CHECK(render(*screen).find("Removed from the SVG: an embedded picture.") != std::string::npos);
}

// ── Unlisted files in the Choose tab ────────────────────────────────────

namespace
{
	// A file no image-list entry names, holding `bytes`.
	void plant(editor_fixture& fixture, const std::string& relative, const std::string& bytes)
	{
		const auto full = fixture.media_root / relative;
		std::filesystem::create_directories(full.parent_path());
		std::ofstream out{full, std::ios::binary};
		out << bytes;
	}

	// The unlisted tile for `relative`, by its text, for tile_for's reason.
	std::string unlisted_tile_for(Wt::WWidget& root, const std::string& relative)
	{
		for(int i = 0; i < 20; ++i)
		{
			const auto  id   = "picker-unlisted-" + std::to_string(i);
			auto* const tile = find_by_id<Wt::WWidget>(root, id);
			if(tile == nullptr)
			{
				break;
			}
			if(render(*tile).find(">" + relative + "<") != std::string::npos)
			{
				return id;
			}
		}
		FAIL("no unlisted tile for " << relative);
		return {};
	}

	Wt::WComboBox* adopt_select(Wt::WWidget& root)
	{
		auto* const select = find_by_id<Wt::WComboBox>(root, "picker-adopt-key-select");
		REQUIRE(select != nullptr);
		return select;
	}

	std::string other_key(Wt::WWidget& root)
	{
		auto* const other = find_by_id<Wt::WLineEdit>(root, "picker-adopt-key-other");
		REQUIRE(other != nullptr);
		return other->valueText().toUTF8();
	}

	bool shown(Wt::WWidget& root, const std::string& id)
	{
		auto* const widget = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(widget != nullptr);
		return !widget->isHidden();
	}

	// The robot editor on a robot whose hero names `hero`, with the picker open.
	struct robot_picker
	{
		long long                    robot_id{0};
		std::unique_ptr<Wt::WWidget> editor;
	};

	robot_picker open_robot_picker(editor_fixture& fixture, const render_context& ctx, const std::string& hero)
	{
		robot_entry robot;
		robot.name           = "Unnamed Robot";
		robot.slug           = "unnamed-robot-2025";
		robot.year           = 2025;
		robot.hero_asset_key = hero;
		robot.id             = fixture.content.add_robot(robot);
		robot_picker out{.robot_id = robot.id, .editor = admin::make_robot_editor(robot.id, ctx)};
		REQUIRE(out.editor != nullptr);
		click(*out.editor, "robot-hero-asset-key-choose");
		return out;
	}

	bool listed(editor_fixture& fixture, const std::string& key, const std::string& path)
	{
		const auto loaded = fixture.manifest.load();
		return std::ranges::any_of(loaded.document.assets,
		                           [&](const asset_entry& a) { return a.key == key && a.path == path; });
	}
} // namespace

TEST_CASE("the Choose tab lists unlisted image files under 'Files not in the image list yet'",
          "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());
	plant(fixture, "img/notes.txt", "not an image at all");
	plant(fixture, "pending/half.png", valid_png());

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

	CHECK(text_of(host.root, "picker-unlisted-heading") == "Files not in the image list yet");
	// The copy says where an adopted, never-used file ends up.
	CHECK(text_of(host.root, "picker-unlisted-help").find("Unused images list") != std::string::npos);

	// img/ and pending/ both; only what sniffs as an image.
	const auto loose =
	  render(*find_by_id<Wt::WWidget>(host.root, unlisted_tile_for(host.root, "img/loose-photo.png")));
	CHECK(loose.find("aria-pressed=\"false\"") != std::string::npos);
	CHECK(loose.find("src=\"/unlisted/img/loose-photo.png\"") != std::string::npos);
	CHECK(loose.find("alt=\"\"") != std::string::npos);
	unlisted_tile_for(host.root, "pending/half.png");
	CHECK(render(*find_by_id<Wt::WWidget>(host.root, "picker-unlisted")).find("notes.txt") == std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-unlisted-2") == nullptr);
	// Inside the Choose panel, below the image list's grid.
	auto* const group = find_by_id<Wt::WWidget>(host.root, "picker-unlisted");
	CHECK(group->parent() == find_by_id<Wt::WWidget>(host.root, "picker-panel-choose"));
}

TEST_CASE("the unlisted group is not built for a session that may not edit content", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::mentor);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-unlisted") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-unlisted-0") == nullptr);
}

TEST_CASE("an empty image list still offers its unlisted files", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});
	CHECK_FALSE(text_of(host.root, "picker-empty").empty());
	unlisted_tile_for(host.root, "img/loose-photo.png");
}

TEST_CASE(
  "picking an unlisted file shows the adopt form, prefilled with the field's key when that key has no image",
  "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	auto       ctx    = fixture.context();
	const auto opened = open_robot_picker(fixture, ctx, "robot.waiting");
	auto&      editor = *opened.editor;

	press(editor, unlisted_tile_for(editor, "img/loose-photo.png"));
	// The panel gives way to the form, as it does to a review step.
	CHECK(shown(editor, "picker-adopt"));
	CHECK_FALSE(shown(editor, "picker-panel-choose"));
	CHECK_FALSE(shown(editor, "picker-panel-add"));
	CHECK(render(*find_by_id<Wt::WWidget>(editor, "picker-adopt")).find("src=\"/unlisted/img/loose-photo.png\"") !=
	      std::string::npos);

	// robot.waiting is a missing key — this robot refers to it — so it is
	// that key's own option, not "Another key…".
	CHECK(adopt_select(editor)->currentText().toUTF8().starts_with("robot.waiting — "));
	// No words are asked: each place that shows the image describes it.
	CHECK(find_by_id<Wt::WWidget>(editor, "picker-adopt-alt") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(editor, "picker-adopt-credit") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(editor, "picker-adopt-submit")->text().toUTF8() == "Add and use");
	CHECK(find_by_id<Wt::WPushButton>(editor, "picker-adopt-back")->text().toUTF8() == "Back");
}

TEST_CASE("a prefill naming a listed key starts on Another key… with the filename's slug", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/Loose Photo.png", valid_png());

	auto       ctx    = fixture.context();
	const auto opened = open_robot_picker(fixture, ctx, "robot.tim.hero");
	auto&      editor = *opened.editor;

	press(editor, unlisted_tile_for(editor, "img/Loose Photo.png"));
	// Never the taken key.
	CHECK(adopt_select(editor)->currentText().toUTF8() == "Another key…");
	CHECK(other_key(editor) == "loose-photo");
}

TEST_CASE("Add and use adopts and fires chosen(key)", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	SECTION("from the robot editor, the field holds the key")
	{
		auto       ctx    = fixture.context();
		const auto opened = open_robot_picker(fixture, ctx, "robot.waiting");
		auto&      editor = *opened.editor;
		press(editor, unlisted_tile_for(editor, "img/loose-photo.png"));
		click(editor, "picker-adopt-submit");
		finish_placement(editor);

		CHECK_FALSE(find_by_id<ui::modal_dialog>(editor, "picker-dialog")->is_open());
		CHECK(find_by_id<Wt::WLineEdit>(editor, "robot-hero-asset-key")->valueText().toUTF8() == "robot.waiting");
		CHECK(listed(fixture, "robot.waiting", "img/loose-photo.png"));
		// Only the field: the robot is saved by its own Save.
		CHECK(fixture.content.find_robot_by_id(opened.robot_id)->hero_asset_key == "robot.waiting");
		const auto loaded = fixture.manifest.load();
		const auto entry =
		  std::ranges::find_if(loaded.document.assets, [](const asset_entry& a) { return a.key == "robot.waiting"; });
		REQUIRE(entry != loaded.document.assets.end());
		// The image has no words; the hero's place has them.
	}

	SECTION("from a bare picker, the filename's key")
	{
		auto        ctx = fixture.context();
		bare_picker host;
		std::string chosen;
		admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"},
		                         [&chosen](const std::string& key) { chosen = key; });
		press(host.root, unlisted_tile_for(host.root, "img/loose-photo.png"));
		click(host.root, "picker-adopt-submit");

		CHECK(chosen == "loose-photo");
		CHECK_FALSE(host.dialog->is_open());
		CHECK(listed(fixture, "loose-photo", "img/loose-photo.png"));
	}
}

TEST_CASE("with on_adopted set, Add and use calls it and not chosen", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	auto                     ctx = fixture.context();
	bare_picker              host;
	std::vector<std::string> heard;
	admin::open_image_picker(
	  *host.dialog, ctx,
	  {.title = "Pick", .on_adopted = [&heard](const std::string& key) { heard.push_back("adopted: " + key); }},
	  [&heard](const std::string& key) { heard.push_back("chosen: " + key); });
	press(host.root, unlisted_tile_for(host.root, "img/loose-photo.png"));
	click(host.root, "picker-adopt-submit");
	CHECK(heard == std::vector<std::string>{"adopted: loose-photo"});
	CHECK_FALSE(host.dialog->is_open());

	// Use is still chosen().
	heard.clear();
	admin::open_image_picker(
	  *host.dialog, ctx,
	  {.title = "Pick", .on_adopted = [&heard](const std::string& key) { heard.push_back("adopted: " + key); }},
	  [&heard](const std::string& key) { heard.push_back("chosen: " + key); });
	press(host.root, tile_for(host.root, "robot.tim.hero"));
	click(host.root, "picker-use");
	CHECK(heard == std::vector<std::string>{"chosen: robot.tim.hero"});
}

TEST_CASE("a refused adopt (no key, a taken key) stays open with the refusal in the picker's status",
          "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	const auto     user = fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());
	const auto before = fixture.manifest.load().on_disk_text;

	auto        ctx = fixture.context();
	bare_picker host;
	bool        fired = false;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [&fired](const std::string&) { fired = true; });
	press(host.root, unlisted_tile_for(host.root, "img/loose-photo.png"));

	SECTION("no key")
	{
		type_into(host.root, "picker-adopt-key-other", "  ");
		click(host.root, "picker-adopt-submit");
		CHECK(text_of(host.root, "picker-summary") == "Choose a key, or pick Another key… and type one.");
	}

	SECTION("a taken key")
	{
		type_into(host.root, "picker-adopt-key-other", "robot.tim.hero");
		click(host.root, "picker-adopt-submit");
		CHECK(text_of(host.root, "picker-summary") ==
		      "The image list already has an image called \"robot.tim.hero\". Choose a different key, or remove "
		      "that image first.");
	}

	SECTION("a session demoted since the popup opened")
	{
		fixture.demote(user, auth::role::mentor);
		click(host.root, "picker-adopt-submit");
		CHECK(text_of(host.root, "picker-summary").starts_with("Nothing was added: you are no longer permitted"));
	}

	CHECK(host.dialog->is_open());
	CHECK(shown(host.root, "picker-adopt"));
	CHECK_FALSE(fired);
	CHECK(fixture.manifest.load().on_disk_text == before);
}

TEST_CASE("Back returns to the Choose tab", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick", .initial_tab = admin::picker_tab::add},
	                         [](const std::string&) {});
	click(host.root, "picker-tab-choose");
	const auto tile = unlisted_tile_for(host.root, "img/loose-photo.png");
	press(host.root, tile);
	REQUIRE(shown(host.root, "picker-adopt"));
	// The tablist, which holds the tabs.
	REQUIRE(find_by_id<Wt::WWidget>(host.root, "picker-tab-choose")->parent()->isHidden());

	click(host.root, "picker-adopt-back");
	CHECK_FALSE(shown(host.root, "picker-adopt"));
	CHECK_FALSE(find_by_id<Wt::WWidget>(host.root, "picker-tab-choose")->parent()->isHidden());
	CHECK(shown(host.root, "picker-panel-choose"));
	CHECK_FALSE(shown(host.root, "picker-panel-add"));
	CHECK(render(*find_by_id<Wt::WWidget>(host.root, "picker-tab-choose")).find("aria-selected=\"true\"") !=
	      std::string::npos);
	CHECK(host.dialog->is_open());
	// Nothing was adopted.
	CHECK_FALSE(listed(fixture, "loose-photo", "img/loose-photo.png"));
}

// ── finish_step (the album flow's hook, Task 7) ─────────────────────────

namespace
{
	// What the dialog has queued for the browser: a widget never rendered
	// sends its doJavaScript() with its first render. open() queues no
	// clean call of its own, so one in here came from mark_clean().
	std::string queued_js(ui::modal_dialog& dialog)
	{
		std::stringstream html;
		Wt::WStringStream js;
		dialog.htmlText(html, js);
		return js.str();
	}

	// A finish step that records the key and offers one Confirm button.
	struct step_recorder
	{
		std::vector<std::string> keys;
		admin::picker_review     step;

		std::function<void(const admin::picker_review&, const std::string&)> hook()
		{
			return [this](const admin::picker_review& s, const std::string& key) {
				keys.push_back(key);
				step               = s;
				auto* const button = s.host->addNew<Wt::WPushButton>("Finish");
				button->setId("test-finish");
				button->clicked().connect(s.confirm);
			};
		}
	};
} // namespace

TEST_CASE("finish_step runs in place of closing, after Use, an upload and an adopt", "[picker][finish-step]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());

	auto          ctx = fixture.context();
	bare_picker   host;
	step_recorder recorder;
	std::string   chosen;
	const auto    open = [&](admin::picker_tab tab) {
    chosen.clear();
    recorder.keys.clear();
    admin::open_image_picker(*host.dialog, ctx,
		                            {.title = "Pick", .initial_tab = tab, .finish_step = recorder.hook()},
		                            [&chosen](const std::string& key) { chosen = key; });
	};
	const auto step_shown = [&] {
		CHECK(host.dialog->is_open());
		CHECK(chosen.empty());
		CHECK(shown(host.root, "picker-review"));
		CHECK_FALSE(shown(host.root, "picker-panel-choose"));
		CHECK_FALSE(shown(host.root, "picker-panel-add"));
		CHECK_FALSE(shown(host.root, "picker-adopt"));
	};

	SECTION("Use: the step, and no mark_clean — nothing was written")
	{
		open(admin::picker_tab::choose);
		press(host.root, tile_for(host.root, "robot.tim.hero"));
		click(host.root, "picker-use");
		CHECK(recorder.keys == std::vector<std::string>{"robot.tim.hero"});
		step_shown();
		CHECK_FALSE(recorder.step.key_is_new);
		CHECK(queued_js(*host.dialog).find("ntrDialog.clean(") == std::string::npos);

		// Confirm closes, and chosen() fires then.
		click(host.root, "test-finish");
		CHECK_FALSE(host.dialog->is_open());
		CHECK(chosen == "robot.tim.hero");
	}

	SECTION("an upload: mark_clean, then the step")
	{
		open(admin::picker_tab::add);
		type_into(host.root, "picker-upload-key", "new.photo");
		find_by_id<admin::image_picker>(host.root, "image-picker")->receive_upload(valid_png());
		CHECK(recorder.keys == std::vector<std::string>{"new.photo"});
		step_shown();
		CHECK(recorder.step.key_is_new);
		CHECK(queued_js(*host.dialog).find("ntrDialog.clean('picker-dialog')") != std::string::npos);
	}

	SECTION("an adopt: mark_clean, then the step; Back shows the file adopted")
	{
		open(admin::picker_tab::choose);
		press(host.root, unlisted_tile_for(host.root, "img/loose-photo.png"));
		click(host.root, "picker-adopt-submit");
		CHECK(recorder.keys == std::vector<std::string>{"loose-photo"});
		step_shown();
		CHECK(recorder.step.key_is_new);
		CHECK(queued_js(*host.dialog).find("ntrDialog.clean('picker-dialog')") != std::string::npos);
		CHECK(listed(fixture, "loose-photo", "img/loose-photo.png"));

		// Back: the Choose tab, drawn again — the file is an image now.
		recorder.step.back();
		CHECK_FALSE(shown(host.root, "picker-review"));
		CHECK(shown(host.root, "picker-panel-choose"));
		CHECK(find_by_id<Wt::WWidget>(host.root, "picker-unlisted") == nullptr);
		tile_for(host.root, "loose-photo");
	}
}

TEST_CASE("with review and finish_step both set, Use reviews first", "[picker][finish-step]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: opening the picker re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto          ctx = fixture.context();
	bare_picker   host;
	step_recorder recorder;
	std::string   chosen;
	admin::open_image_picker(*host.dialog, ctx,
	                         {.title = "Pick",
	                          .review =
	                            [](const admin::picker_review& step, const std::string&) {
		                            auto* const button = step.host->addNew<Wt::WPushButton>("Confirm");
		                            button->setId("test-review-confirm");
		                            button->clicked().connect(step.confirm);
	                            },
	                          .finish_step = recorder.hook()},
	                         [&chosen](const std::string& key) { chosen = key; });

	press(host.root, tile_for(host.root, "sponsor.atlas"));
	click(host.root, "picker-use");
	CHECK(recorder.keys.empty());
	click(host.root, "test-review-confirm");
	CHECK(recorder.keys == std::vector<std::string>{"sponsor.atlas"});
	CHECK(host.dialog->is_open());
	// The review's step is hidden, the finish step shown.
	CHECK(find_by_id<Wt::WWidget>(host.root, "test-review-confirm")->parent()->isHidden());
	CHECK_FALSE(find_by_id<Wt::WWidget>(host.root, "test-finish")->parent()->isHidden());
	click(host.root, "test-finish");
	CHECK(chosen == "sponsor.atlas");
}

TEST_CASE("adopting from a missing key's picker resolves the row with no re-point review", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());
	section_entry section;
	section.page_id   = fixture.add_page("wants-a-photo", true);
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "team.photo";
	fixture.content.add_section(section);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-unresolved") == "1");
	const auto unlisted_path = std::string{admin::worklist_path(admin::worklist::unlisted)};
	REQUIRE(render(*find_by_id<Wt::WWidget>(*admin::render_admin_screen(unlisted_path, ctx), "dashboard-unlisted"))
	          .find("img/loose-photo.png") != std::string::npos);

	click(*screen, "dashboard-missing-add-1");
	click(*screen, "picker-tab-choose");
	press(*screen, unlisted_tile_for(*screen, "img/loose-photo.png"));
	// The missing key, selected: this file is what it is waiting for.
	CHECK(adopt_select(*screen)->currentText().toUTF8().starts_with("team.photo — "));
	click(*screen, "picker-adopt-submit");

	// No summary: adopting under the key is the resolution.
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "review-dialog")->is_open());
	CHECK(listed(fixture, "team.photo", "img/loose-photo.png"));
	CHECK(text_of(*screen, "count-unresolved").empty());
	// The place has no words yet (alt text per use), so it shows the image
	// once described.
	CHECK((render(*screen) + test_support::toast_said())
	        .find("Added the file to the image list as \"team.photo\". The places that refer to it "
	              "show it once each is described") != std::string::npos);
	// And the file has left the unlisted list: its tile is gone, and so is
	// its row on the unlisted page.
	CHECK(text_of(*screen, "count-orphans").empty());
	CHECK(find_by_id<Wt::WWidget>(*admin::render_admin_screen(unlisted_path, ctx), "dashboard-unlisted-empty") !=
	      nullptr);
}

namespace
{
	int count_ids(Wt::WWidget& root, const std::string& id)
	{
		int n = root.id() == id ? 1 : 0;
		for(auto* const child: root.children())
		{
			if(child != nullptr)
			{
				n += count_ids(*child, id);
			}
		}
		return n;
	}
} // namespace

TEST_CASE("a finish step reached again after Back is the only one", "[picker][finish-step]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/first-loose.png", valid_png());
	plant(fixture, "img/second-loose.png", valid_png());

	auto          ctx = fixture.context();
	bare_picker   host;
	step_recorder recorder;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick", .finish_step = recorder.hook()},
	                         [](const std::string&) {});

	SECTION("Use, Back, Use")
	{
		press(host.root, tile_for(host.root, "robot.tim.hero"));
		click(host.root, "picker-use");
		recorder.step.back();
		press(host.root, tile_for(host.root, "sponsor.atlas"));
		click(host.root, "picker-use");
		CHECK(recorder.keys == std::vector<std::string>{"robot.tim.hero", "sponsor.atlas"});
	}
	SECTION("adopt, Back, adopt another file")
	{
		press(host.root, unlisted_tile_for(host.root, "img/first-loose.png"));
		click(host.root, "picker-adopt-submit");
		recorder.step.back();
		press(host.root, unlisted_tile_for(host.root, "img/second-loose.png"));
		click(host.root, "picker-adopt-submit");
		CHECK(recorder.keys == std::vector<std::string>{"first-loose", "second-loose"});
	}
	CHECK(count_ids(host.root, "test-finish") == 1);
}

TEST_CASE("the robot editor announces an adopted SVG's removals as an addition, not an upload", "[picker][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/drawing.svg", svg_with_picture);

	auto       ctx    = fixture.context();
	const auto opened = open_robot_picker(fixture, ctx, "");
	auto&      editor = *opened.editor;
	press(editor, unlisted_tile_for(editor, "img/drawing.svg"));
	click(editor, "picker-adopt-submit");
	finish_placement(editor);

	CHECK(find_by_id<Wt::WLineEdit>(editor, "robot-hero-asset-key")->valueText().toUTF8() == "drawing");
	const auto said = live_text(editor);
	CHECK(said == "Added drawing to the image list.");
	CHECK(render(editor).find("Removed from the SVG: an embedded picture.") != std::string::npos);
	CHECK(said.find("Uploaded") == std::string::npos);
}

TEST_CASE("adopting under another missing key says that key is resolved, and its row leaves", "[picker][unlisted]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());
	const auto page = fixture.add_page("wants-two", true);
	for(const auto& [ordinal, key]: {std::pair{1, "team.logo"}, std::pair{2, "team.photo"}})
	{
		section_entry section;
		section.page_id   = page;
		section.ordinal   = ordinal;
		section.type      = "hero";
		section.asset_key = key;
		fixture.content.add_section(section);
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{admin::worklist_path(admin::worklist::missing)}, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-unresolved") == "2");

	// Sorted by key: team.logo, then team.photo. Opened on team.photo.
	click(*screen, "dashboard-missing-add-2");
	click(*screen, "picker-tab-choose");
	press(*screen, unlisted_tile_for(*screen, "img/loose-photo.png"));
	auto* const select = adopt_select(*screen);
	REQUIRE(select->currentText().toUTF8().starts_with("team.photo — "));
	int logo = -1;
	for(int i = 0; i < select->count(); ++i)
	{
		if(select->itemText(i).toUTF8().starts_with("team.logo — "))
		{
			logo = i;
		}
	}
	REQUIRE(logo > 0);
	select->setCurrentIndex(logo);
	click(*screen, "picker-adopt-submit");

	CHECK(listed(fixture, "team.logo", "img/loose-photo.png"));
	// Its section has no words for it, so it is not shown yet: the sentence
	// is shown_now's, never "every place shows it".
	CHECK((render(*screen) + test_support::toast_said())
	        .find("Added the file to the image list as \"team.logo\". The places that refer to it show "
	              "it once each is described: Missing descriptions lists those that are not. "
	              "\"team.photo\" is still missing.") != std::string::npos);
	CHECK(render(*screen).find("shows it now") == std::string::npos);
	CHECK(render(*screen).find("Nothing refers to it yet") == std::string::npos);
	CHECK(text_of(*screen, "count-unresolved") == "1");
	const auto missing = render(*find_by_id<Wt::WWidget>(*screen, "dashboard-missing"));
	CHECK(missing.find("team.logo") == std::string::npos);
	CHECK(missing.find("team.photo") != std::string::npos);
}

// ── A gallery section's album, from the page editor (spec §4) ─────────────

namespace
{
	// two_images, plus the album "2025": sponsor.atlas at ordinal 2,
	// robot.tim.hero at ordinal 1, and robot.tim.hero again in "2024".
	media::manifest_document album_2025(editor_fixture& fixture)
	{
		auto document = two_images(fixture);
		for(const auto& [key, album, ordinal]:
		    {std::tuple{"sponsor.atlas", "2025", 2}, {"robot.tim.hero", "2025", 1}, {"robot.tim.hero", "2024", 1}})
		{
			media_item_entry item;
			item.asset_key = key;
			item.album     = album;
			item.caption   = std::string{"Caption for "} + key;
			item.year      = 2025;
			item.ordinal   = ordinal;
			// The photo's words in this album, as the place it is.
			item.words.alt_text =
			  std::string_view{key} == "sponsor.atlas" ? "The Atlas Tube logo" : "Tim lifting a cone";
			document.media_items.push_back(item);
		}
		return document;
	}

	struct album_editor
	{
		long long                    section_id{0};
		std::string                  prefix;
		std::unique_ptr<Wt::WWidget> editor;
	};

	// A page with one section of `type` whose asset_key is `album`, in its editor.
	album_editor open_album_editor(editor_fixture& fixture, const render_context& ctx, const std::string& type,
	                               const std::string& album)
	{
		section_entry section;
		section.page_id   = fixture.add_page("album-page", true);
		section.ordinal   = 1;
		section.type      = type;
		section.asset_key = album;
		album_editor out;
		out.section_id = fixture.content.add_section(section);
		out.prefix     = "section-" + std::to_string(out.section_id);
		out.editor     = admin::make_page_editor("album-page", ctx);
		REQUIRE(out.editor != nullptr);
		return out;
	}

	// The rendered album list, failing (not crashing) when there is none.
	std::string album_list_html(Wt::WWidget& root, const std::string& prefix)
	{
		auto* const list = find_by_id<Wt::WWidget>(root, prefix + "-album-photos");
		REQUIRE(list != nullptr);
		return render(*list);
	}

	// The grid tile for `key` pressed: the photo popup opens on it.
	void open_photo(Wt::WWidget& root, const std::string& prefix, const std::string& key)
	{
		for(int n = 1; n <= 30; ++n)
		{
			auto* const tile = find_by_id<Wt::WInteractWidget>(root, prefix + "-album-photo-" + std::to_string(n));
			if(tile != nullptr && tile->attributeValue("data-album-key").toUTF8() == key)
			{
				tile->clicked().emit(Wt::WMouseEvent{});
				return;
			}
		}
		FAIL("no tile for " << key);
	}

	int this_year()
	{
		const auto local = std::chrono::current_zone()->to_local(std::chrono::system_clock::now());
		return static_cast<int>(std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(local)}.year());
	}

	const media_item_entry* item_in(editor_fixture& fixture, const std::string& key, const std::string& album,
	                                media::manifest_document& holder)
	{
		holder = fixture.manifest.load().document;
		for(const auto& item: holder.media_items)
		{
			if(item.asset_key == key && item.album == album)
			{
				return &item;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("a saved gallery section shows its album's photos in ordinal order, with alt text", "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx = fixture.context();
	const auto ed  = open_album_editor(fixture, ctx, "gallery", "2025");

	auto* const list = find_by_id<Wt::WWidget>(*ed.editor, ed.prefix + "-album-photos");
	REQUIRE(list != nullptr);
	const auto html   = render(*list);
	const auto first  = html.find("data-album-key=\"robot.tim.hero\"");
	const auto second = html.find("data-album-key=\"sponsor.atlas\"");
	REQUIRE(first != std::string::npos);
	REQUIRE(second != std::string::npos);
	CHECK(first < second);
	CHECK(html.find("Caption for sponsor.atlas") != std::string::npos);
	// Only this album: robot.tim.hero once, not its 2024 entry as well.
	CHECK(html.find("data-album-key=\"robot.tim.hero\"", first + 1) == std::string::npos);
	// Its words in this album are the photo popup's.
	open_photo(*ed.editor, ed.prefix, "robot.tim.hero");
	CHECK(find_by_id<Wt::WFormWidget>(*ed.editor, "album-photo-alt")->valueText().toUTF8() == "Tim lifting a cone");

	// Captions and order are edited here, in the draft: no link to Media.
	CHECK(find_by_id<Wt::WWidget>(*ed.editor, ed.prefix + "-album-edit-link") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed.editor, ed.prefix + "-album-add") != nullptr);

	SECTION("the list follows the album field's value")
	{
		type_into(*ed.editor, ed.prefix + "-asset-key", " 2024 ");
		find_by_id<Wt::WFormWidget>(*ed.editor, ed.prefix + "-asset-key")->changed().emit();
		const auto now = album_list_html(*ed.editor, ed.prefix);
		CHECK(now.find("data-album-key=\"robot.tim.hero\"") != std::string::npos);
		CHECK(now.find("data-album-key=\"sponsor.atlas\"") == std::string::npos);
	}
}

TEST_CASE("an empty album says so", "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx = fixture.context();
	const auto ed  = open_album_editor(fixture, ctx, "gallery", "Robot reveal");

	const auto html = album_list_html(*ed.editor, ed.prefix);
	CHECK(html.find("No photos in this album yet.") != std::string::npos);
	CHECK(html.find("<img") == std::string::npos);
}

TEST_CASE("only a section saved as a gallery has album controls", "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx = fixture.context();
	const auto ed  = open_album_editor(fixture, ctx, "hero", "");

	const auto none = [&] {
		CHECK(find_by_id<Wt::WWidget>(*ed.editor, ed.prefix + "-album-photos") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*ed.editor, ed.prefix + "-album-add") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*ed.editor, ed.prefix + "-album-edit-link") == nullptr);
	};

	SECTION("a non-gallery section has none")
	{
		none();
	}

	SECTION("a section whose type was changed but not saved has none")
	{
		auto* const type = find_by_id<Wt::WComboBox>(*ed.editor, ed.prefix + "-type");
		REQUIRE(type != nullptr);
		int gallery = -1;
		for(int i = 0; i < type->count(); ++i)
		{
			if(type->itemText(i).toUTF8() == "Gallery")
			{
				gallery = i;
			}
		}
		REQUIRE(gallery >= 0);
		type->setCurrentIndex(gallery);
		type->changed().emit();
		none();
	}
}

TEST_CASE("a session that may not edit content gets the photo list but no Add image", "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::mentor);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx = fixture.context();
	const auto ed  = open_album_editor(fixture, ctx, "gallery", "2025");
	CHECK(album_list_html(*ed.editor, ed.prefix).find("Caption for robot.tim.hero") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*ed.editor, ed.prefix + "-album-add") == nullptr);
}

TEST_CASE("Add image to this album with a blank album field says so on the Album field and opens no picker",
          "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx = fixture.context();
	const auto ed  = open_album_editor(fixture, ctx, "gallery", "2025");

	type_into(*ed.editor, ed.prefix + "-asset-key", "   ");
	click(*ed.editor, ed.prefix + "-album-add");
	// On the field the name is typed in, never the summary at the top.
	CHECK(text_of(*ed.editor, ed.prefix + "-asset-key-error") == "Name the album first, then add images to it.");
	CHECK(text_of(*ed.editor, "page-editor-summary").empty());
	auto* const field = find_by_id<Wt::WFormWidget>(*ed.editor, ed.prefix + "-asset-key");
	REQUIRE(field != nullptr);
	CHECK(field->attributeValue("aria-invalid") == "true");
	auto* const dialog = find_by_id<ui::modal_dialog>(*ed.editor, "picker-dialog");
	REQUIRE(dialog != nullptr);
	CHECK_FALSE(dialog->is_open());
	CHECK(find_by_id<Wt::WWidget>(*ed.editor, "image-picker") == nullptr);
}

namespace
{
	// What an album change was written to: the signed-in person's working
	// copy (an album change is a store, working-copy spec), else the draft.
	std::optional<admin::draft_payload> stored_payload(editor_fixture& fixture, long long page_id)
	{
		if(const auto copy = fixture.drafts.find_unsaved(fixture.session.user_id, admin::entity_kind::page, page_id))
		{
			return copy->payload;
		}
		if(const auto draft = fixture.drafts.find(admin::entity_kind::page, page_id))
		{
			return draft->payload;
		}
		return std::nullopt;
	}

	// The page's stored changes, failing (not crashing) when there are none.
	admin::draft_payload album_draft(editor_fixture& fixture)
	{
		const auto stored = stored_payload(fixture, fixture.content.find_page("album-page")->id);
		REQUIRE(stored.has_value());
		return *stored;
	}

	// `key`'s entry in the state of `album`, or null.
	const admin::album_photo* state_photo(const admin::draft_payload& payload, const std::string& album,
	                                      const std::string& key)
	{
		const auto state = std::ranges::find(payload.album_states, album, &admin::album_state::album);
		if(state == payload.album_states.end())
		{
			return nullptr;
		}
		const auto photo = std::ranges::find(state->photos, key, &admin::album_photo::key);
		return photo == state->photos.end() ? nullptr : &*photo;
	}

	// Whether the state of `album` removes `key`: its base holds it and its
	// photos do not.
	bool state_removes(const admin::draft_payload& payload, const std::string& album, const std::string& key)
	{
		const auto state = std::ranges::find(payload.album_states, album, &admin::album_state::album);
		return state != payload.album_states.end() &&
		       std::ranges::contains(state->base, key, &admin::album_photo::key) &&
		       !std::ranges::contains(state->photos, key, &admin::album_photo::key);
	}

	// The tile of the album grid whose key is `key`, with its list item,
	// rendered.
	std::string album_row_html(Wt::WWidget& root, const std::string& prefix, const std::string& key)
	{
		const auto html  = album_list_html(root, prefix);
		const auto found = html.find("data-album-key=\"" + key + "\"");
		REQUIRE(found != std::string::npos);
		const auto start = html.rfind("<li", found);
		const auto end   = html.find("</li>", found);
		REQUIRE(start != std::string::npos);
		REQUIRE(end != std::string::npos);
		return html.substr(start, end - start);
	}

	// The photos the copy removes, listed under the grid, rendered; empty
	// when there are none.
	std::string removed_html(Wt::WWidget& root, const std::string& prefix)
	{
		auto* const removed = find_by_id<Wt::WWidget>(root, prefix + "-album-removed");
		return removed == nullptr ? std::string{} : render(*removed);
	}

	// Without JavaScript: `key` removed on its photo's own page (Remove from
	// album, then Remove), a screen of its own, as a person reaches it from
	// the tile's link. An editor built before it holds an older copy: build
	// a fresh one to go on.
	void remove_on_photo_page(const render_context& ctx, const std::string& slug, const std::string& prefix,
	                          const std::string& key)
	{
		const auto segment = prefix.substr(std::string_view{"section-"}.size());
		for(std::size_t n = 1; n <= 30; ++n)
		{
			const auto page = admin::make_page_editor(slug, ctx, admin::album_photo_ref{.section = segment, .n = n});
			if(page == nullptr || text_of(*page, "album-photo-key") != key)
			{
				continue;
			}
			click(*page, "album-photo-remove");
			click(*page, "album-remove-action");
			return;
		}
		FAIL("no photo page for " << key);
	}

	// With JavaScript: the photo popup's Remove from album, then Remove.
	void remove_in_popup(Wt::WWidget& root, const std::string& prefix, const std::string& key)
	{
		open_photo(root, prefix, key);
		click(root, "album-photo-remove");
		click(root, "album-remove-action");
	}

	constexpr const char* draft_added = "Added to your changes. It goes on the site when the page is published.";
} // namespace

TEST_CASE("Add image to this album records the photo in the album state and does not write the manifest",
          "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	const auto     user = fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	plant(fixture, "img/loose-photo.png", valid_png());
	auto       ctx    = fixture.context();
	const auto ed     = open_album_editor(fixture, ctx, "gallery", "Robot reveal");
	auto&      root   = *ed.editor;
	const auto before = fixture.manifest.load().on_disk_text;
	click(root, ed.prefix + "-album-add");
	auto* const dialog = find_by_id<ui::modal_dialog>(root, "picker-dialog");
	REQUIRE(dialog->is_open());

	SECTION("after Use: the placement step with a caption; Done records the change and the placement")
	{
		press(root, tile_for(root, "sponsor.atlas"));
		click(root, "picker-use");
		CHECK(shown(root, "picker-review"));
		// alt="" and empty: an image has no words of its own to offer.
		CHECK(find_by_id<Wt::WImage>(root, "placement-picture")->alternateText().empty());
		CHECK(find_by_id<Wt::WFormWidget>(root, "placement-alt")->valueText().empty());
		REQUIRE(find_by_id<Wt::WLineEdit>(root, "placement-caption") != nullptr);
		CHECK(text_of(root, "placement-lead").empty());

		type_into(root, "placement-caption", "Logo at the reveal");
		describe_and_done(root, "The Atlas Tube logo");

		CHECK_FALSE(dialog->is_open());
		// Nothing on the site: the image list is as it was.
		CHECK(fixture.manifest.load().on_disk_text == before);
		const auto payload = album_draft(fixture);
		// The photo's words go in its entry in the album's state, never a
		// placement.
		REQUIRE(payload.album_states.size() == 1);
		CHECK(payload.album_states.front().album == "Robot reveal");
		REQUIRE_FALSE(payload.album_states.front().photos.empty());
		const auto& added = payload.album_states.front().photos.back();
		CHECK(added.key == "sponsor.atlas");
		CHECK(added.caption == "Logo at the reveal");
		CHECK(added.words.alt_text == "The Atlas Tube logo");
		CHECK(payload.placements.empty());

		CHECK(test_support::toast_said() == draft_added);
		CHECK(test_support::toast_said().find("on the site now") == std::string::npos);
		const auto row = album_row_html(root, ed.prefix, "sponsor.atlas");
		CHECK(row.find("Added, not on the site yet") != std::string::npos);
		CHECK(row.find("Logo at the reveal") != std::string::npos);
		// The live page itself is untouched.
		CHECK(fixture.content.load_sections(fixture.content.find_page("album-page")->id).front().asset_key ==
		      "Robot reveal");
	}

	SECTION("an image already in the album is refused inside the popup")
	{
		{
			// sponsor.atlas already in the album, as /admin/media would put it.
			auto             doc = fixture.manifest.load();
			media_item_entry item;
			item.asset_key      = "sponsor.atlas";
			item.album          = "Robot reveal";
			item.year           = 2025;
			item.ordinal        = 99;
			item.words.alt_text = "A robot reveal photo";
			doc.document.media_items.push_back(item);
			REQUIRE(fixture.manifest.save(doc.document, doc.on_disk_text).ok);
		}
		const auto listed = fixture.manifest.load().on_disk_text;
		press(root, tile_for(root, "sponsor.atlas"));
		click(root, "picker-use");
		describe_and_done(root);
		CHECK(dialog->is_open());
		CHECK(text_of(root, "picker-summary") == "That image is already in this album.");
		CHECK(fixture.manifest.load().on_disk_text == listed);
		CHECK_FALSE(
		  fixture.drafts.find(admin::entity_kind::page, fixture.content.find_page("album-page")->id).has_value());
	}

	SECTION("a session that may no longer draft is refused")
	{
		press(root, tile_for(root, "sponsor.atlas"));
		click(root, "picker-use");
		fixture.demote(user, auth::role::mentor);
		describe_and_done(root);
		CHECK(dialog->is_open());
		CHECK(text_of(root, "picker-summary").starts_with("Nothing was added: you are no longer permitted"));
		CHECK(fixture.manifest.load().on_disk_text == before);
		CHECK_FALSE(
		  fixture.drafts.find(admin::entity_kind::page, fixture.content.find_page("album-page")->id).has_value());
	}

	SECTION("after an upload, the step says the image is in the list now, and the album change is drafted")
	{
		click(root, "picker-tab-add");
		type_into(root, "picker-upload-key", "reveal.photo");
		find_by_id<admin::image_picker>(root, "image-picker")->receive_upload(valid_png());
		CHECK(text_of(root, "placement-lead") == "reveal.photo is now in the image list.");
		REQUIRE(find_by_id<Wt::WLineEdit>(root, "placement-caption") != nullptr);
		describe_and_done(root);
		CHECK_FALSE(dialog->is_open());
		media::manifest_document holder;
		CHECK(item_in(fixture, "reveal.photo", "Robot reveal", holder) == nullptr);
		CHECK(album_draft(fixture).album_states.front().photos.back().key == "reveal.photo");
	}

	SECTION("after an adopt, the lead names the adopted key")
	{
		press(root, unlisted_tile_for(root, "img/loose-photo.png"));
		click(root, "picker-adopt-submit");
		CHECK(text_of(root, "placement-lead") == "loose-photo is now in the image list.");
	}
}

TEST_CASE("removing a photo from the album records a remove", "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx    = fixture.context();
	const auto ed     = open_album_editor(fixture, ctx, "gallery", "2025");
	auto&      root   = *ed.editor;
	const auto before = fixture.manifest.load().on_disk_text;

	remove_in_popup(root, ed.prefix, "robot.tim.hero");
	CHECK(fixture.manifest.load().on_disk_text == before);
	{
		const auto states = album_draft(fixture).album_states;
		REQUIRE(states.size() == 1);
		CHECK(states.front().album == "2025");
		CHECK(std::ranges::contains(states.front().base, std::string{"robot.tim.hero"}, &admin::album_photo::key));
		CHECK_FALSE(
		  std::ranges::contains(states.front().photos, std::string{"robot.tim.hero"}, &admin::album_photo::key));
	}
	CHECK(removed_html(root, ed.prefix).find("1 photo removed, still on the site until published") !=
	      std::string::npos);
	CHECK(removed_html(root, ed.prefix).find("Caption for robot.tim.hero") != std::string::npos);
	CHECK(test_support::toast_said() ==
	      "Removed from the album in your changes. It leaves the site when the page is published.");

	SECTION("adding a removed photo back undoes the removal, asking for no words and keeping none")
	{
		click(root, ed.prefix + "-album-add");
		press(root, tile_for(root, "robot.tim.hero"));
		click(root, "picker-use");
		// The live photo keeps its own words in this album: no step asks.
		CHECK(find_by_id<Wt::WWidget>(root, "placement-alt") == nullptr);
		CHECK_FALSE(find_by_id<ui::modal_dialog>(root, "picker-dialog")->is_open());
		// The copy is what is saved again: it ends.
		const auto stored = stored_payload(fixture, fixture.content.find_page("album-page")->id);
		CHECK((!stored.has_value() || stored->album_states.empty()));
		CHECK((!stored.has_value() || stored->placements.empty()));
		CHECK(album_row_html(root, ed.prefix, "robot.tim.hero").find("Added, not on the site yet") ==
		      std::string::npos);
		CHECK(fixture.manifest.load().on_disk_text == before);
	}

	SECTION("removing a photo this draft added takes the add out instead")
	{
		// sponsor.atlas is not in 2024 yet.
		type_into(root, ed.prefix + "-asset-key", "2024");
		find_by_id<Wt::WFormWidget>(root, ed.prefix + "-asset-key")->changed().emit();
		click(root, ed.prefix + "-album-add");
		press(root, tile_for(root, "sponsor.atlas"));
		click(root, "picker-use");
		describe_and_done(root);
		// The section names 2024 now: 2025's state goes with the name, and
		// 2024's holds the add.
		REQUIRE(album_draft(fixture).album_states.size() == 1);
		CHECK(album_draft(fixture).album_states.front().album == "2024");
		CHECK(album_draft(fixture).placements.empty());

		remove_in_popup(root, ed.prefix, "sponsor.atlas");
		const auto payload = album_draft(fixture);
		// Back to the live album: no change.
		CHECK(payload.album_states.empty());
		CHECK(payload.placements.empty());
		CHECK(test_support::toast_said() == "Taken out of your changes.");
		CHECK(album_list_html(root, ed.prefix).find("sponsor.atlas") == std::string::npos);
		CHECK(fixture.manifest.load().on_disk_text == before);
	}
}

TEST_CASE("the album list shows the draft's album with pending changes marked 'Added, not on the site yet' / "
          "'Removed, still on the site'",
          "[picker][album]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto ctx = fixture.context();

	section_entry section;
	section.page_id   = fixture.add_page("album-page", true);
	section.ordinal   = 1;
	section.type      = "gallery";
	section.asset_key = "2024";
	section.id        = fixture.content.add_section(section);

	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(admin::page_snapshot{*fixture.content.find_page("album-page"),
	                                                            fixture.content.load_sections(section.page_id)});
	// The old form, read as draft_db reads it.
	payload.placements   = {{.where    = "album:2024",
	                         .key      = "sponsor.atlas",
	                         .alt_text = "Atlas, as used here",
	                         .caption  = "The new sponsor"}};
	payload.album_states = test_support::legacy_states(
	  fixture,
	  {{.album = "2024", .key = "robot.tim.hero", .add = false},
	   {.album = "2024", .key = "sponsor.atlas", .add = true, .caption = "The new sponsor"},
	   {.album = "elsewhere", .key = "sponsor.atlas", .add = true}},
	  payload.placements);
	REQUIRE(fixture.drafts.save(admin::entity_kind::page, section.page_id, payload, std::nullopt, 1, 0) ==
	        admin::draft_save::saved);

	const auto editor = admin::make_page_editor("album-page", ctx);
	REQUIRE(editor != nullptr);
	const auto prefix = "section-" + std::to_string(section.id);

	CHECK(album_list_html(*editor, prefix).find("data-album-key=\"robot.tim.hero\"") == std::string::npos);
	CHECK(removed_html(*editor, prefix).find("1 photo removed, still on the site until published") !=
	      std::string::npos);
	const auto added = album_row_html(*editor, prefix, "sponsor.atlas");
	CHECK(added.find("Added, not on the site yet") != std::string::npos);
	CHECK(added.find("The new sponsor") != std::string::npos);
	// The words this draft gives it here.
	open_photo(*editor, prefix, "sponsor.atlas");
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "album-photo-alt")->valueText().toUTF8() == "Atlas, as used here");
	// Only this album's changes.
	CHECK(album_list_html(*editor, prefix).find("elsewhere") == std::string::npos);
}

TEST_CASE("an SVG upload's notes do not follow a different image chosen after Back", "[picker][album][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx  = fixture.context();
	const auto ed   = open_album_editor(fixture, ctx, "gallery", "Robot reveal");
	auto&      root = *ed.editor;
	click(root, ed.prefix + "-album-add");

	// An SVG that loses its embedded picture, uploaded; then Back at the
	// placement step, and a different, existing image added instead.
	click(root, "picker-tab-add");
	type_into(root, "picker-upload-key", "reveal.drawing");
	find_by_id<admin::image_picker>(root, "image-picker")->receive_upload(svg_with_picture);
	REQUIRE(shown(root, "placement-lead"));
	click(root, "placement-back");
	press(root, tile_for(root, "sponsor.atlas"));
	click(root, "picker-use");
	// Use wrote nothing, so nothing was removed from anything.
	CHECK(text_of(root, "placement-removed").empty());
	describe_and_done(root);

	CHECK(test_support::toast_said() == draft_added);
}

TEST_CASE("the album's placement step says what an uploaded or adopted SVG lost, before any close",
          "[picker][album][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	plant(fixture, "img/drawing.svg", svg_with_picture);
	auto       ctx  = fixture.context();
	const auto ed   = open_album_editor(fixture, ctx, "gallery", "Robot reveal");
	auto&      root = *ed.editor;
	click(root, ed.prefix + "-album-add");
	auto* const dialog = find_by_id<ui::modal_dialog>(root, "picker-dialog");

	SECTION("an upload")
	{
		click(root, "picker-tab-add");
		type_into(root, "picker-upload-key", "reveal.drawing");
		find_by_id<admin::image_picker>(root, "image-picker")->receive_upload(svg_with_picture);
	}
	SECTION("an adopt")
	{
		press(root, unlisted_tile_for(root, "img/drawing.svg"));
		click(root, "picker-adopt-submit");
	}
	REQUIRE(dialog->is_open());
	REQUIRE(shown(root, "placement-lead"));
	// In the step itself, so a Close from here has already shown it.
	CHECK(text_of(root, "placement-removed") == "Removed from the SVG: an embedded picture.");
}

TEST_CASE("the upload form renders an empty preview region and binds the script", "[upload_preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	Wt::WContainerWidget root;
	admin::add_upload_form(&root, "up", [](const admin::upload_form&) {}, [](const std::string&) {});

	std::stringstream html;
	Wt::WStringStream js;
	root.htmlText(html, js);
	const auto markup = html.str();

	// The live region exists and is empty: the script fills it.
	const auto region = markup.find("id=\"up-preview\"");
	REQUIRE(region != std::string::npos);
	const auto region_end = markup.find("</div>", region);
	REQUIRE(region_end != std::string::npos);
	CHECK(markup.substr(region, region_end - region).find("aria-live=\"polite\"") != std::string::npos);
	CHECK(markup.substr(markup.find('>', region) + 1, region_end - markup.find('>', region) - 1).empty());
	// The sentence the script shows is server-rendered, hidden.
	CHECK((markup.find("This file can&apos;t be previewed here; it&apos;s checked when you upload it.") !=
	         std::string::npos ||
	       markup.find("This file can't be previewed here; it's checked when you upload it.") != std::string::npos));
	// Bound to the stable wrapper, not the input.
	CHECK(js.str().find("ntrUploadPreview.bind('up-file-group','up-preview')") != std::string::npos);
}

// ── The preview beside an image-key field ───────────────────────────────────

namespace
{
	struct robot_with_key
	{
		long long                    id{};
		std::unique_ptr<Wt::WWidget> editor;
	};

	robot_with_key robot_editor_for(editor_fixture& fixture, const std::string& key)
	{
		robot_entry robot;
		robot.name           = "Unnamed Robot";
		robot.slug           = "unnamed-robot-2025";
		robot.year           = 2025;
		robot.hero_asset_key = key;
		robot.id             = fixture.content.add_robot(robot);
		auto ctx             = fixture.context();
		return {robot.id, admin::make_robot_editor(robot.id, ctx)};
	}

	std::string preview_html(Wt::WWidget& root, const std::string& field_id)
	{
		auto* const preview = find_by_id<Wt::WWidget>(root, field_id + "-preview");
		REQUIRE(preview != nullptr);
		return render(*preview);
	}

	void set_key_and_leave(Wt::WWidget& root, const std::string& id, const std::string& key)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		control->setValueText(Wt::WString::fromUTF8(key));
		control->changed().emit();
	}
} // namespace

TEST_CASE("an empty key shows no preview", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto robot = robot_editor_for(fixture, "");
	REQUIRE(robot.editor != nullptr);
	const auto html = preview_html(*robot.editor, "robot-hero-asset-key");
	CHECK(html.find("<img") == std::string::npos);
	CHECK(html.find("No image") == std::string::npos);
	// The live region itself is always there.
	CHECK(html.find("aria-live=\"polite\"") != std::string::npos);
}

TEST_CASE("a listed key shows its thumbnail, alt=\"\" while the place has no words of its own",
          "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto robot = robot_editor_for(fixture, "robot.tim.hero");
	REQUIRE(robot.editor != nullptr);
	const auto html = preview_html(*robot.editor, "robot-hero-asset-key");
	CHECK(html.find("<img") != std::string::npos);
	CHECK(html.find("worklist-thumb") != std::string::npos);
	CHECK(html.find("img/robot.png") != std::string::npos);
	// Never the image's own words: an image has none.
	CHECK(html.find("Tim lifting a cone") == std::string::npos);
	CHECK(html.find("alt=\"\"") != std::string::npos);
}

TEST_CASE("an unknown key says No image has this key yet.", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto robot = robot_editor_for(fixture, "no.such.key");
	REQUIRE(robot.editor != nullptr);
	const auto html = preview_html(*robot.editor, "robot-hero-asset-key");
	CHECK(html.find("No image has this key yet.") != std::string::npos);
	CHECK(html.find("<img") == std::string::npos);
}

TEST_CASE("a pending key says the upload hasn't finished", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	std::filesystem::create_directories(fixture.media_root / "pending");
	fixture.write_media_file("pending/half.png");
	media::manifest_document document;
	asset_entry              half;
	half.key  = "half.done";
	half.path = "pending/half.png";
	document.assets.push_back(half);
	REQUIRE(fixture.seed_manifest(document).ok);
	const auto robot = robot_editor_for(fixture, "half.done");
	REQUIRE(robot.editor != nullptr);
	const auto html = preview_html(*robot.editor, "robot-hero-asset-key");
	CHECK(html.find("This image's upload hasn't finished yet.") != std::string::npos);
	CHECK(html.find("<img") == std::string::npos);
	CHECK(html.find("pending/") == std::string::npos);
}

TEST_CASE("editing the field and leaving it refreshes the preview", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto robot = robot_editor_for(fixture, "");
	REQUIRE(robot.editor != nullptr);

	// Typing alone changes nothing; leaving the field does.
	type_into(*robot.editor, "robot-hero-asset-key", "sponsor.atlas");
	CHECK(preview_html(*robot.editor, "robot-hero-asset-key").find("Atlas") == std::string::npos);
	set_key_and_leave(*robot.editor, "robot-hero-asset-key", "sponsor.atlas");
	CHECK(preview_html(*robot.editor, "robot-hero-asset-key").find("img/sponsor.png") != std::string::npos);
	set_key_and_leave(*robot.editor, "robot-hero-asset-key", "nope");
	const auto html = preview_html(*robot.editor, "robot-hero-asset-key");
	CHECK(html.find("No image has this key yet.") != std::string::npos);
	CHECK(html.find("<img") == std::string::npos);
	set_key_and_leave(*robot.editor, "robot-hero-asset-key", "");
	CHECK(preview_html(*robot.editor, "robot-hero-asset-key").find("No image") == std::string::npos);
}

TEST_CASE("a pick refreshes the preview, including a pick of the key already there", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto robot = robot_editor_for(fixture, "old.key");
	REQUIRE(robot.editor != nullptr);
	auto& editor = *robot.editor;
	CHECK(preview_html(editor, "robot-hero-asset-key").find("No image has this key yet.") != std::string::npos);

	click(editor, "robot-hero-asset-key-choose");
	press(editor, tile_for(editor, "robot.tim.hero"));
	click(editor, "picker-use");
	finish_placement(editor);
	// The words the place was just given.
	CHECK(preview_html(editor, "robot-hero-asset-key").find("Described where it is used") != std::string::npos);

	// The same key again: still matches.
	click(editor, "robot-hero-asset-key-choose");
	press(editor, tile_for(editor, "robot.tim.hero"));
	click(editor, "picker-use");
	finish_placement(editor);
	const auto html = preview_html(editor, "robot-hero-asset-key");
	CHECK(html.find("Described where it is used") != std::string::npos);
	CHECK(html.find("No image") == std::string::npos);
}

TEST_CASE("a key uploaded from the picker's Add tab previews at once", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto robot = robot_editor_for(fixture, "brand.new");
	REQUIRE(robot.editor != nullptr);
	auto& editor = *robot.editor;
	CHECK(preview_html(editor, "robot-hero-asset-key").find("No image has this key yet.") != std::string::npos);

	click(editor, "robot-hero-asset-key-choose");
	click(editor, "picker-tab-add");
	type_into(editor, "picker-upload-key", "brand.new");
	find_by_id<admin::image_picker>(editor, "image-picker")->receive_upload(valid_png());
	finish_placement(editor);

	const auto html = preview_html(editor, "robot-hero-asset-key");
	CHECK(html.find("Described where it is used") != std::string::npos);
	CHECK(html.find("<img") != std::string::npos);
}

TEST_CASE("a gallery section's album field has no key preview", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	const auto page    = fixture.add_page("picker-page", true);
	const auto hero    = fixture.add_section(page, 1, "hero");
	const auto gallery = fixture.add_section(page, 2, "gallery");
	auto       ctx     = fixture.context();
	const auto editor  = admin::make_page_editor("picker-page", ctx);
	REQUIRE(editor != nullptr);
	// The page section's image field has one; the gallery's album does not.
	CHECK(find_by_id<Wt::WWidget>(*editor, "section-" + std::to_string(hero) + "-asset-key-preview") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*editor, "section-" + std::to_string(gallery) + "-asset-key-preview") == nullptr);
}

TEST_CASE("the sponsor and alumni image-key fields preview too", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::admin);
	auto         document = two_images(fixture);
	alumni_entry alumnus;
	alumnus.name      = "A Graduate";
	alumnus.grad_year = 2020;
	alumnus.asset_key = "sponsor.atlas";
	alumnus.published = true;
	document.alumni.push_back(alumnus);
	REQUIRE(fixture.seed_manifest(document).ok);
	auto ctx = fixture.context();

	sponsor_entry sponsor;
	sponsor.name              = "Atlas";
	sponsor.tier              = "Foundations";
	sponsor.logo_asset_key    = "sponsor.atlas";
	sponsor.id                = fixture.content.add_sponsor(sponsor);
	const auto sponsor_editor = admin::make_sponsor_editor(sponsor.id, ctx);
	REQUIRE(sponsor_editor != nullptr);
	CHECK(preview_html(*sponsor_editor, "sponsor-logo-asset-key").find("img/sponsor.png") != std::string::npos);

	const auto people = admin::make_people_editor(ctx);
	REQUIRE(people != nullptr);
	// A person's fields are in the popup their card opens.
	find_by_id<Wt::WInteractWidget>(*people, "alumni-card-0")->clicked().emit(Wt::WMouseEvent{});
	CHECK(preview_html(*people, "alumni-asset-0").find("img/sponsor.png") != std::string::npos);
}

TEST_CASE("a coach's popup on /admin/media/people has a Photo field with Choose image… and a preview",
          "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::admin);
	auto        document = two_images(fixture);
	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Head coach";
	coach.asset_key = "sponsor.atlas";
	coach.published = true;
	// Described on the row: a save of a photo with no words is refused.
	coach.words.alt_text = "The head coach";
	document.staff.push_back(coach);
	REQUIRE(fixture.seed_manifest(document).ok);
	auto ctx = fixture.context();

	const auto people = admin::make_people_editor(ctx);
	REQUIRE(people != nullptr);
	// A person's fields are in the popup their card opens.
	find_by_id<Wt::WInteractWidget>(*people, "staff-card-0")->clicked().emit(Wt::WMouseEvent{});

	// The field, labelled, holding the saved key.
	auto* const field = find_by_id<Wt::WFormWidget>(*people, "staff-asset-0");
	REQUIRE(field != nullptr);
	CHECK(field->valueText().toUTF8() == "sponsor.atlas");
	const auto html = render(*people);
	CHECK(html.find(">Photo<") != std::string::npos);
	CHECK(html.find("aria-label=\"Choose image: Photo\"") != std::string::npos);
	CHECK(preview_html(*people, "staff-asset-0").find("img/sponsor.png") != std::string::npos);

	// The picker fills it; only Save writes it.
	click(*people, "staff-asset-0-choose");
	press(*people, tile_for(*people, "robot.tim.hero"));
	click(*people, "picker-use");
	CHECK(field->valueText().toUTF8() == "robot.tim.hero");
	CHECK(fixture.manifest.load().document.staff[0].asset_key == "sponsor.atlas");

	// Words for the new photo: the old ones were written for the old one.
	type_into(*people, "staff-photo-0-alt", "The head coach, in the newer photo");
	click(*people, "staff-save-0");
	// The previous photo is the coach's alone, so the Save asks first.
	click(*people, "person-save-photo-action");
	const auto saved = fixture.manifest.load().document;
	REQUIRE(saved.staff.size() == 1);
	CHECK(saved.staff[0].asset_key == "robot.tim.hero");
	CHECK(saved.staff[0].name == "A Coach");
}

TEST_CASE("a page section's image-key field previews", "[picker][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	const auto page   = fixture.add_page("picker-page", true);
	const auto hero   = fixture.add_section(page, 1, "hero");
	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("picker-page", ctx);
	REQUIRE(editor != nullptr);
	const auto id = "section-" + std::to_string(hero) + "-asset-key";
	set_key_and_leave(*editor, id, "robot.tim.hero");
	CHECK(preview_html(*editor, id).find("img/robot.png") != std::string::npos);
}

TEST_CASE("opening the picker after the sign-in ended builds nothing and loads nothing", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	// The sign-in this tab holds has ended elsewhere.
	fixture.session.token_hash = "ended-elsewhere";
	auto        ctx            = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

	CHECK(fixture.signed_out);
	CHECK_FALSE(host.dialog->is_open());
	CHECK(host.dialog->content()->count() == 0);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-tile-0") == nullptr);
}

// ── The drafters' picker and placements (drafts spec §4) ─────────────────────
//
// A drafter sees only the listed images published content already shows (their
// alt text is already in public HTML), the tray, and what drafts place; never a
// staff or alumni photo, an unused image, or one only an unpublished page uses.
// Choosing asks for alt text as used here, a credit, and where else a listed
// image is shown.

namespace
{
	struct vips_once
	{
		vips_once() { media::init_vips(); }
	} const vips_ready;

	std::string make_jpeg(int width, int height)
	{
		VipsImage* base = nullptr;
		REQUIRE(vips_black(&base, width, height, "bands", 3, nullptr) == 0);
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_jpegsave_buffer(base, &data, &size, "Q", 80, nullptr) == 0);
		std::string out(static_cast<const char*>(data), size);
		g_free(data);
		g_object_unref(base);
		return out;
	}

	// A student holding the "May draft site content" grant, signed in.
	long long sign_in_drafter(editor_fixture& fx)
	{
		const auto granter = fx.users.create_user("granter", "Granter", auth::role::admin, auth::actor::system());
		REQUIRE(granter.has_value());
		const auto created = fx.users.create_user("drafter", "Ava Quill", auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(fx.users.set_content_drafter(auth::actor::user(granter->user_id), created->user_id, true));
		REQUIRE(sign_in_for_test(fx.users, created->user_id, fx.session));
		REQUIRE(auth::can(fx.session.capabilities, auth::capability::draft_content));
		REQUIRE_FALSE(auth::can(fx.session.capabilities, auth::capability::administer_site));
		return created->user_id;
	}

	constexpr const char* tray_key  = "photo.2026-12-01-1";
	constexpr const char* tray_file = "2026-12-01-1.jpg";

	long long add_section_with(editor_fixture& fx, long long page, int ordinal, const std::string& type,
	                           const std::string& key)
	{
		section_entry s;
		s.page_id   = page;
		s.ordinal   = ordinal;
		s.type      = type;
		s.asset_key = key;
		return fx.content.add_section(s);
	}

	// The site a drafter's picker is tested against.
	struct drafter_world
	{
		long long home{0};
		long long home_hero{0};
		long long frc{0};
		long long frc_hero{0};
		long long frc_second{0};
		long long hidden{0};
	};

	drafter_world build_drafter_world(editor_fixture& fx)
	{
		media::manifest_document doc;
		// The third argument says what the image is, for a reader of this
		// test: an image has no words of its own.
		const auto add_asset = [&](const std::string& key, const std::string& file, const std::string&) {
			fx.write_media_file("img/" + file);
			asset_entry a;
			a.key  = key;
			a.path = "img/" + file;
			doc.assets.push_back(a);
		};
		add_asset("home.hero", "home.png", "Home hero alt");
		add_asset("staff.rivera", "staff.png", "Coach Rivera smiling");
		add_asset("unused.shot", "unused.png", "An unused shot");
		add_asset("hidden.page", "hidden.png", "On an unpublished page");
		add_asset("gallery.kickoff", "kickoff.png", "Kickoff photo");
		add_asset("gallery.secret", "secret.png", "A photo in an album nothing shows");
		add_asset("draft.placed", "placed.png", "Placed by a draft");

		media_item_entry shown;
		shown.year      = 2024;
		shown.album     = "2024";
		shown.asset_key = "gallery.kickoff";
		shown.ordinal   = 1;
		// Published words, which a drafter's search may find.
		shown.words.alt_text = "Kickoff photo";
		media_item_entry unshown;
		unshown.year      = 2024;
		unshown.album     = "secret-album";
		unshown.asset_key = "gallery.secret";
		unshown.ordinal   = 1;
		doc.media_items   = {shown, unshown};

		staff_entry rivera;
		rivera.name      = "Coach Rivera";
		rivera.role      = "Head coach";
		rivera.published = true;
		rivera.asset_key = "staff.rivera";
		// A staff photo's words, which a drafter must never reach, a search
		// included.
		rivera.words.alt_text = "Coach Rivera smiling";
		doc.staff             = {rivera};
		REQUIRE(fx.seed_manifest(doc).ok);

		// An unlisted file, which only a coach's picker offers.
		plant(fx, "img/stray.png", valid_png());

		drafter_world w;
		w.home      = fx.add_page("home", true);
		w.home_hero = add_section_with(fx, w.home, 1, "hero", "home.hero");
		add_section_with(fx, w.home, 2, "gallery", "2024");
		w.frc        = fx.add_page("frc", true);
		w.frc_hero   = add_section_with(fx, w.frc, 1, "hero", "");
		w.frc_second = add_section_with(fx, w.frc, 2, "hero", "");
		w.hidden     = fx.add_page("hidden", false);
		add_section_with(fx, w.hidden, 1, "hero", "hidden.page");

		// A photo in the tray, as an upload leaves it.
		std::filesystem::create_directories(fx.media_root / "tray");
		{
			std::ofstream out{fx.media_root / "tray" / tray_file, std::ios::binary};
			out << make_jpeg(8, 8);
		}
		media::tray_photo photo;
		photo.key           = tray_key;
		photo.file          = tray_file;
		photo.original_name = "ava-at-the-library.jpg";
		photo.uploaded_by   = 1;
		photo.uploaded_at   = Wt::WDateTime::currentDateTime();
		photo.width         = 8;
		photo.height        = 8;
		REQUIRE(fx.tray.add(photo) != 0);

		// Another page's draft places draft.placed.
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(
		  admin::page_snapshot{*fx.content.find_page_by_id(w.hidden), fx.content.load_sections(w.hidden)});
		payload.placements = {{.where = "section:1", .key = "draft.placed", .alt_text = "Placed by a draft"}};
		REQUIRE(fx.drafts.save(admin::entity_kind::page, w.hidden, payload, std::nullopt, 1, 0) ==
		        admin::draft_save::saved);
		return w;
	}

	std::string button_text(Wt::WWidget& root, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(root, id);
		REQUIRE(button != nullptr);
		return button->text().toUTF8();
	}

	std::string asset_field(long long section)
	{
		return "section-" + std::to_string(section) + "-asset-key";
	}

	std::optional<admin::placement> placement_in_draft(editor_fixture& fx, long long page, const std::string& where)
	{
		const auto draft = fx.drafts.find(admin::entity_kind::page, page);
		if(!draft.has_value())
		{
			return std::nullopt;
		}
		const auto found = std::ranges::find(draft->payload.placements, where, &admin::placement::where);
		if(found == draft->payload.placements.end())
		{
			return std::nullopt;
		}
		return *found;
	}
} // namespace

TEST_CASE("drafter_visible_keys is what published content shows and the tray, never what a draft places",
          "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);

	// A robot is public, and so is the album named by its slug.
	robot_entry robot;
	robot.name           = "Tim";
	robot.slug           = "tim-2025";
	robot.year           = 2025;
	robot.hero_asset_key = "unused.shot";
	fixture.content.add_robot(robot);

	// A published page titled with a NEEDS-INPUT marker is the ordinary 404,
	// so what it shows is shown to nobody.
	page_entry marked;
	marked.slug          = "marked";
	marked.title         = "NEEDS-INPUT: a title";
	marked.published     = true;
	const auto marked_id = fixture.content.add_page(marked);
	add_section_with(fixture, marked_id, 1, "hero", "staff.rivera");

	// A coach's draft placing a staff photo: what a draft places is not
	// published, so its alt text stays a coach's. A photo placed from the
	// tray stays visible, the tray row or not.
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(admin::page_snapshot{
		  *fixture.content.find_page("frc"), fixture.content.load_sections(fixture.content.find_page("frc")->id)});
		payload.placements    = {
      {.where = "section:new-1", .key = "staff.rivera", .alt_text = "Coach Rivera smiling"},
      {.where = "album:2024", .key = "photo.listed-since", .alt_text = "A tray photo", .from_tray = true}};
		payload.album_states = {{.album = "2024", .base = {}, .photos = {{.key = "hidden.page"}}}};
		REQUIRE(fixture.drafts.save(admin::entity_kind::page, fixture.content.find_page("frc")->id, payload,
		                            std::nullopt, 1, 0) == admin::draft_save::saved);
	}

	auto       ctx  = fixture.context();
	const auto keys = admin::drafter_visible_keys(ctx);
	CHECK(keys ==
	      std::set<std::string>{"home.hero", "gallery.kickoff", "unused.shot", tray_key, "photo.listed-since"});
	CHECK_FALSE(keys.contains("staff.rivera"));
	CHECK_FALSE(keys.contains("draft.placed"));
	CHECK_FALSE(keys.contains("hidden.page"));
}

TEST_CASE("drafter_visible_keys over a tray list reads the tray from that list alone", "[picker][drafter]")
{
	// Submit's checks read the tray once and judge from that one list both
	// what a drafter may see and which keys the save re-checks: a second read
	// of the tray in here could see a Delete the first did not, and make a key
	// visible that the save never looks for again.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	auto ctx = fixture.context();
	REQUIRE(admin::drafter_visible_keys(ctx).contains(tray_key));

	media::tray_photo only_listed;
	only_listed.key = "photo.only-in-the-list";
	const auto keys = admin::drafter_visible_keys(ctx, {only_listed});
	CHECK(keys.contains("photo.only-in-the-list"));
	CHECK_FALSE(keys.contains(tray_key));
	CHECK(keys.contains("home.hero"));
}

TEST_CASE("a staff photo a coach placed in a draft is not shown to a drafter", "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	{
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(
		  admin::page_snapshot{*fixture.content.find_page_by_id(w.home), fixture.content.load_sections(w.home)});
		payload.placements = {{.where = "section:new-1", .key = "staff.rivera", .alt_text = "Coach Rivera smiling"}};
		REQUIRE(fixture.drafts.save(admin::entity_kind::page, w.home, payload, std::nullopt, 1, 0) ==
		        admin::draft_save::saved);
	}
	sign_in_drafter(fixture);
	auto ctx = fixture.context();
	CHECK_FALSE(admin::drafter_visible_keys(ctx).contains("staff.rivera"));

	// Not in the picker.
	{
		bare_picker host;
		admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});
		const auto html = render(*host.dialog);
		CHECK(html.find("staff.rivera") == std::string::npos);
		CHECK(html.find("Coach Rivera smiling") == std::string::npos);
	}
	// Not in a typed key's preview.
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto field = asset_field(w.frc_hero);
	set_key_and_leave(*editor, field, "staff.rivera");
	const auto preview = preview_html(*editor, field);
	CHECK(preview.find("This key is not one you can preview.") != std::string::npos);
	CHECK(preview.find("Coach Rivera smiling") == std::string::npos);
}

TEST_CASE("a drafter's Choose tab lists published-shown images and tray photos, and not a staff photo or an "
          "unused image",
          "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});
	const auto html = render(*host.dialog);

	for(const auto* const key: {"home.hero", "gallery.kickoff", tray_key})
	{
		INFO(key);
		tile_for(host.root, key);
	}
	// An image has no words of its own, so the tiles show none.
	CHECK(html.find("Home hero alt") == std::string::npos);
	for(const auto* const hidden:
	    {"staff.rivera", "Coach Rivera smiling", "unused.shot", "An unused shot", "draft.placed",
	     "Placed by a draft", "hidden.page", "On an unpublished page", "gallery.secret", "nothing shows"})
	{
		INFO(hidden);
		CHECK(html.find(hidden) == std::string::npos);
	}
	// No unlisted files either: those are a coach's to adopt.
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-unlisted") == nullptr);
	CHECK(html.find("stray.png") == std::string::npos);

	// The search covers only what is shown, and only published places'
	// words: never a staff photo's.
	search(host.root, "Rivera");
	CHECK(text_of(host.root, "picker-matches") == "No image's key, file name or description contains \"Rivera\".");
	search(host.root, "kickoff photo");
	CHECK(tile_visible(host.root, tile_for(host.root, "gallery.kickoff")));
	CHECK(text_of(host.root, "picker-matches").starts_with("1 of "));
}

TEST_CASE("tray photos are marked 'Not yet on the site'", "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});
	const auto tray_tile = render(*find_by_id<Wt::WWidget>(host.root, tile_for(host.root, tray_key)));
	CHECK(tray_tile.find("Not yet on the site") != std::string::npos);
	CHECK(tray_tile.find("/unlisted/tray/" + std::string{tray_file}) != std::string::npos);
	// Its original name stays on the tray row.
	CHECK(render(*host.dialog).find("ava-at-the-library") == std::string::npos);

	const auto listed_tile = render(*find_by_id<Wt::WWidget>(host.root, tile_for(host.root, "home.hero")));
	CHECK(listed_tile.find("Not yet on the site") == std::string::npos);
}

TEST_CASE("a drafter's picker has no Add tab; it has 'Upload to the tray'", "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	const auto drafter = sign_in_drafter(fixture);

	auto        ctx = fixture.context();
	bare_picker host;
	std::string chosen;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"},
	                         [&chosen](const std::string& key) { chosen = key; });
	const auto html = render(*host.dialog);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-tab-add") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-upload-key") == nullptr);
	CHECK(html.find("Add a new image") == std::string::npos);
	CHECK(button_text(host.root, "picker-tab-tray") == "Upload to the tray");
	click(host.root, "picker-tab-tray");
	CHECK(shown(host.root, "picker-panel-tray"));

	// An upload goes to the tray under a neutral key, and is then chosen.
	auto* const picker = find_by_id<admin::image_picker>(host.root, "image-picker");
	REQUIRE(picker != nullptr);
	picker->receive_tray_upload(make_jpeg(20, 20), "sam-at-kickoff.jpg");
	CHECK_FALSE(host.dialog->is_open());
	const auto photos = fixture.tray.list();
	REQUIRE(photos.size() == 2);
	CHECK(photos.front().uploaded_by == drafter);
	CHECK(photos.front().key.starts_with("photo."));
	CHECK(photos.front().key != tray_key);
	CHECK(chosen == photos.front().key);
	// Nothing went into the image list.
	for(const auto& asset: fixture.manifest.load().document.assets)
	{
		CHECK(asset.key != chosen);
	}

	// A refusal stays in the popup.
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});
	find_by_id<admin::image_picker>(host.root, "image-picker")->receive_tray_upload("not an image", "a.jpg");
	CHECK(host.dialog->is_open());
	CHECK_FALSE(text_of(host.root, "picker-summary").empty());
	CHECK(fixture.tray.list().size() == 2);
}

TEST_CASE("a tray upload whose SVG lost something tells the caller", "[picker][drafter][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto                     ctx = fixture.context();
	bare_picker              host;
	std::vector<std::string> heard;
	admin::open_image_picker(
	  *host.dialog, ctx,
	  {.title = "Pick", .removed = [&heard](const std::string& removed) { heard.push_back("removed: " + removed); }},
	  [&heard](const std::string&) { heard.push_back("chosen"); });
	click(host.root, "picker-tab-tray");
	find_by_id<admin::image_picker>(host.root, "image-picker")->receive_tray_upload(svg_with_picture, "a.svg");
	CHECK(heard == std::vector<std::string>{"removed: Removed from the SVG: an embedded picture.", "chosen"});
}

TEST_CASE("choosing a tray photo requires alt text before Save draft", "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto  field  = asset_field(w.frc_hero);
	auto* const dialog = find_by_id<ui::modal_dialog>(*editor, "picker-dialog");
	REQUIRE(dialog != nullptr);

	click(*editor, field + "-choose");
	press(*editor, tile_for(*editor, tray_key));
	click(*editor, "picker-use");
	// The placement step, in the popup.
	CHECK(dialog->is_open());
	CHECK(shown(*editor, "picker-review"));
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "placement-alt")->valueText().empty());
	CHECK(find_by_id<Wt::WWidget>(*editor, "placement-caption") == nullptr);
	click(*editor, "placement-done");
	CHECK(dialog->is_open());

	type_into(*editor, "placement-alt", "Students at the library");
	type_into(*editor, "placement-credit", "Photo: Ava");
	click(*editor, "placement-done");
	CHECK_FALSE(dialog->is_open());
	CHECK(find_by_id<Wt::WFormWidget>(*editor, field)->valueText().toUTF8() == tray_key);
	// The placement's alt text beneath the field, with the tray picture.
	const auto preview = preview_html(*editor, field);
	CHECK(preview.find("Students at the library") != std::string::npos);
	CHECK(preview.find("/unlisted/tray/" + std::string{tray_file}) != std::string::npos);

	click(*editor, "save-draft");
	const auto placed = placement_in_draft(fixture, w.frc, "section:" + std::to_string(w.frc_hero));
	REQUIRE(placed.has_value());
	CHECK(placed->key == tray_key);
	CHECK(placed->alt_text == "Students at the library");
	CHECK(placed->credit == "Photo: Ava");
	CHECK(placed->from_tray);

	// A tray photo typed into a field, with no alt text anywhere: Save draft
	// refuses, on that field.
	const auto second = asset_field(w.frc_second);
	set_key_and_leave(*editor, second, tray_key);
	click(*editor, "save-draft");
	const auto second_alt = "section-" + std::to_string(w.frc_second) + "-alt";
	CHECK(text_of(*editor, second_alt + "-error") == "Describe this image, or tick Decorative.");
	CHECK(find_by_id<Wt::WWidget>(*editor, second_alt)->attributeValue("aria-invalid") == "true");
	CHECK_FALSE(placement_in_draft(fixture, w.frc, "section:" + std::to_string(w.frc_second)).has_value());
	const auto draft = fixture.drafts.find(admin::entity_kind::page, w.frc);
	REQUIRE(draft.has_value());
	CHECK(draft->payload.snapshot_json.find("\"" + std::string{tray_key} + "\"") != std::string::npos);
	// Only the first section's key is in the saved draft.
	const auto snap = admin::page_from_json(draft->payload.snapshot_json);
	REQUIRE(snap.has_value());
	CHECK(snap->sections.at(1).asset_key.empty());
}

TEST_CASE("choosing a listed image leaves the place's words empty, never another place's, and names where else "
          "it is shown",
          "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto field = asset_field(w.frc_hero);

	click(*editor, field + "-choose");
	press(*editor, tile_for(*editor, "home.hero"));
	click(*editor, "picker-use");
	// Not the image's own words: an image has none.
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "placement-alt")->valueText().empty());
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "placement-credit")->valueText().empty());
	CHECK(text_of(*editor, "placement-also-shown") == "Also shown on: Title home");

	type_into(*editor, "placement-alt", "The team on the home page");
	click(*editor, "placement-done");
	CHECK(preview_html(*editor, field).find("The team on the home page") != std::string::npos);
	click(*editor, "save-draft");
	const auto placed = placement_in_draft(fixture, w.frc, "section:" + std::to_string(w.frc_hero));
	REQUIRE(placed.has_value());
	CHECK(placed->key == "home.hero");
	CHECK(placed->alt_text == "The team on the home page");
	CHECK_FALSE(placed->from_tray);

	// Choosing again for the same section replaces that placement.
	click(*editor, field + "-choose");
	press(*editor, tile_for(*editor, "gallery.kickoff"));
	click(*editor, "picker-use");
	CHECK(text_of(*editor, "placement-also-shown") == "Also shown on: Title home");
	// The home page's album describes it as "Kickoff photo"; this new place
	// starts empty all the same.
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "placement-alt")->valueText().empty());
	type_into(*editor, "placement-alt", "Kickoff photo");
	click(*editor, "placement-done");
	click(*editor, "save-draft");
	const auto draft = fixture.drafts.find(admin::entity_kind::page, w.frc);
	REQUIRE(draft.has_value());
	REQUIRE(draft->payload.placements.size() == 1);
	CHECK(draft->payload.placements.front().key == "gallery.kickoff");
	CHECK(draft->payload.placements.front().alt_text == "Kickoff photo");
}

TEST_CASE("a drafter's typed key previews only a key they may see", "[picker][drafter][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto field = asset_field(w.frc_hero);

	for(const auto* const key: {"staff.rivera", "unused.shot", "hidden.page", "no.such.key"})
	{
		INFO(key);
		set_key_and_leave(*editor, field, key);
		const auto html = preview_html(*editor, field);
		CHECK(html.find("This key is not one you can preview.") != std::string::npos);
		CHECK(html.find("<img") == std::string::npos);
		CHECK(html.find("Coach Rivera") == std::string::npos);
		CHECK(html.find("An unused shot") == std::string::npos);
		CHECK(html.find("unpublished page") == std::string::npos);
	}
	set_key_and_leave(*editor, field, "home.hero");
	CHECK(preview_html(*editor, field).find("img/home.png") != std::string::npos);

	// And on a page load, for a key already in the field: the unpublished
	// page's own section, which no visitor sees.
	{
		const auto hidden = admin::make_page_editor("hidden", ctx);
		REQUIRE(hidden != nullptr);
		const auto section = fixture.content.load_sections(w.hidden).front().id;
		const auto html    = preview_html(*hidden, asset_field(section));
		CHECK(html.find("This key is not one you can preview.") != std::string::npos);
		CHECK(html.find("unpublished page") == std::string::npos);
		CHECK(html.find("<img") == std::string::npos);
		// A key the live section already shows is not the drafter's choice,
		// so it does not stop their Submit for review.
		type_into(*hidden, "page-title", "Hidden, retitled");
		click(*hidden, "save-draft");
		CHECK(text_of(*hidden, asset_field(section) + "-error").empty());
		CHECK(fixture.drafts.find(admin::entity_kind::page, w.hidden)->version == 2);
	}
	const auto reloaded = admin::make_page_editor("frc", ctx);

	// Typed, a key they may not see is not saved into their draft.
	set_key_and_leave(*reloaded, field, "unused.shot");
	click(*reloaded, "save-draft");
	CHECK(text_of(*reloaded, field + "-error").find("not one you can use") != std::string::npos);
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.frc).has_value());
}

TEST_CASE("a tray photo placed Decorative previews as described, never as having no alt text",
          "[picker][drafter][key-preview]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);

	// The FRC page's draft shows the tray photo in its first hero, Decorative.
	auto sections = fixture.content.load_sections(w.frc);
	for(auto& section: sections)
	{
		if(section.id == w.frc_hero)
		{
			section.asset_key = tray_key;
		}
	}
	admin::draft_payload payload;
	payload.snapshot_json = admin::to_json(admin::page_snapshot{*fixture.content.find_page_by_id(w.frc), sections});
	payload.placements    = {
    {.where = "section:" + std::to_string(w.frc_hero), .key = tray_key, .from_tray = true, .decorative = true}};
	REQUIRE(fixture.drafts.save(admin::entity_kind::page, w.frc, payload, std::nullopt, 1, 0) ==
	        admin::draft_save::saved);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto html = preview_html(*editor, asset_field(w.frc_hero));
	CHECK(html.find(tray_file) != std::string::npos);
	CHECK(html.find("Not yet on the site.") != std::string::npos);
	CHECK(html.find("no alt text yet") == std::string::npos);
}

TEST_CASE("a drafter's Add section stores a key they may not use only in their copy, and Submit refuses it",
          "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w  = build_drafter_world(fixture);
	const auto                  me = sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto field = asset_field(w.frc_hero);

	// Typed, then Add section: a store like any other (working-copy spec),
	// so it goes into the drafter's own copy, never the draft; the key
	// counts as no use of that image while they may not see it.
	set_key_and_leave(*editor, field, "unused.shot");
	click(*editor, "add-section");
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.frc).has_value());
	REQUIRE(fixture.drafts.find_unsaved(me, admin::entity_kind::page, w.frc).has_value());

	// Submit for review asks Save draft's question of it, on the field.
	click(*editor, "save-draft");
	CHECK(text_of(*editor, field + "-error").find("not one you can use") != std::string::npos);
	CHECK(text_of(*editor, "page-editor-summary").find("image key is not one you can use") != std::string::npos);
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.frc).has_value());

	// Deleting the section that holds it, the rest submits.
	click(*editor, "section-" + std::to_string(w.frc_hero) + "-delete");
	click(*editor, "section-" + std::to_string(w.frc_hero) + "-delete-confirm");
	click(*editor, "save-draft");
	INFO(text_of(*editor, "page-editor-summary"));
	REQUIRE(fixture.drafts.find(admin::entity_kind::page, w.frc).has_value());
	{
		const auto snap =
		  admin::page_from_json(fixture.drafts.find(admin::entity_kind::page, w.frc)->payload.snapshot_json);
		REQUIRE(snap.has_value());
		CHECK(snap->sections.size() == 2);
		CHECK(std::ranges::none_of(snap->sections, [&](const section_entry& s) { return s.id == w.frc_hero; }));
	}
	fixture.drafts.discard(admin::entity_kind::page, w.frc);

	// A tray photo still waiting for its alt text does not stop Add section:
	// that is Save draft's question, asked where the words are written.
	const auto fresh = admin::make_page_editor("frc", ctx);
	REQUIRE(fresh != nullptr);
	set_key_and_leave(*fresh, field, tray_key);
	click(*fresh, "add-section");
	REQUIRE(fixture.drafts.find_unsaved(me, admin::entity_kind::page, w.frc).has_value());
	CHECK(text_of(*fresh, field + "-error").empty());
}

TEST_CASE("a coach's picker with no placement is unchanged", "[picker][drafter]")
{
	// A staff row's Photo on /admin/media/people: no placement (a person's
	// photo is never a tray photo), so no tray and no placement step. The
	// robot's hero, a section's image and an album photo are placed.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	fixture.sign_in_as(auth::role::coach);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_people_editor(ctx);
	REQUIRE(editor != nullptr);
	find_by_id<Wt::WInteractWidget>(*editor, "staff-card-0")->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(find_by_id<Wt::WFormWidget>(*editor, "staff-asset-0") != nullptr);

	click(*editor, "staff-asset-0-choose");
	const auto html = render(*find_by_id<ui::modal_dialog>(*editor, "picker-dialog"));
	// Every listed image, the Add tab and the unlisted files; no tray.
	for(const auto* const key: {"home.hero", "staff.rivera", "unused.shot", "hidden.page", "gallery.secret"})
	{
		INFO(key);
		tile_for(*editor, key);
	}
	CHECK(button_text(*editor, "picker-tab-add") == "Add a new image");
	CHECK(find_by_id<Wt::WWidget>(*editor, "picker-tab-tray") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*editor, "picker-unlisted") != nullptr);
	CHECK(html.find("Not yet on the site") == std::string::npos);
	CHECK(html.find(tray_key) == std::string::npos);

	// Use fills the field at once: no placement step.
	press(*editor, tile_for(*editor, "home.hero"));
	click(*editor, "picker-use");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*editor, "picker-dialog")->is_open());
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "staff-asset-0")->valueText().toUTF8() == "home.hero");
}

TEST_CASE("a coach's robot hero picker offers the tray and asks for the alt text as used there",
          "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	build_drafter_world(fixture);
	fixture.sign_in_as(auth::role::coach);

	robot_entry robot;
	robot.name        = "Tim";
	robot.slug        = "tim-2025";
	robot.year        = 2025;
	robot.id          = fixture.content.add_robot(robot);
	auto       ctx    = fixture.context();
	const auto editor = admin::make_robot_editor(robot.id, ctx);
	REQUIRE(editor != nullptr);

	click(*editor, "robot-hero-asset-key-choose");
	const auto html = render(*find_by_id<ui::modal_dialog>(*editor, "picker-dialog"));
	CHECK(html.find("Not yet on the site") != std::string::npos);
	CHECK(html.find(tray_key) != std::string::npos);

	press(*editor, tile_for(*editor, tray_key));
	click(*editor, "picker-use");
	// A tray photo has no words yet: Done is refused without them.
	type_into(*editor, "placement-alt", "Tim on the practice field");
	click(*editor, "placement-done");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*editor, "picker-dialog")->is_open());
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "robot-hero-asset-key")->valueText().toUTF8() == tray_key);
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "robot-hero-alt")->valueText().toUTF8() ==
	      "Tim on the practice field");
}

TEST_CASE("a coach choosing in the page editor keeps the Add tab and records a placement", "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	fixture.sign_in_as(auth::role::coach);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto field = asset_field(w.frc_hero);

	click(*editor, field + "-choose");
	CHECK(button_text(*editor, "picker-tab-add") == "Add a new image");
	CHECK(find_by_id<Wt::WWidget>(*editor, "picker-unlisted") != nullptr);
	// Every listed image, and the tray.
	tile_for(*editor, "staff.rivera");
	tile_for(*editor, tray_key);

	press(*editor, tile_for(*editor, "unused.shot"));
	click(*editor, "picker-use");
	CHECK(find_by_id<Wt::WFormWidget>(*editor, "placement-alt")->valueText().empty());
	// Nothing published shows it.
	CHECK(find_by_id<Wt::WWidget>(*editor, "placement-also-shown") == nullptr);
	type_into(*editor, "placement-alt", "A better description");
	click(*editor, "placement-done");
	click(*editor, "save-draft");
	const auto placed = placement_in_draft(fixture, w.frc, "section:" + std::to_string(w.frc_hero));
	REQUIRE(placed.has_value());
	CHECK(placed->key == "unused.shot");
	CHECK(placed->alt_text == "A better description");
}

TEST_CASE("a drafter does not see captions of album photos outside drafter_visible_keys",
          "[picker][album][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	{
		// Captions on both albums' photos.
		auto doc = fixture.manifest.load();
		for(auto& item: doc.document.media_items)
		{
			item.caption = item.asset_key == "gallery.secret" ? "A secret caption" : "Kickoff caption";
		}
		REQUIRE(fixture.manifest.save(doc.document, doc.on_disk_text).ok);
	}
	sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("home", ctx);
	REQUIRE(editor != nullptr);
	const auto gallery = fixture.content.load_sections(w.home).at(1).id;
	const auto prefix  = "section-" + std::to_string(gallery);

	// The published album: its photos, as any visitor sees them.
	const auto shown = album_list_html(*editor, prefix);
	CHECK(shown.find("Kickoff caption") != std::string::npos);
	CHECK(shown.find("data-album-key=\"gallery.kickoff\"") != std::string::npos);

	// An album no published page shows, typed in: a count, and nothing of
	// what is in it.
	type_into(*editor, prefix + "-asset-key", "secret-album");
	find_by_id<Wt::WFormWidget>(*editor, prefix + "-asset-key")->changed().emit();
	const auto hidden = album_list_html(*editor, prefix);
	CHECK(hidden.find("Photo not shown to you") != std::string::npos);
	for(const auto* const secret: {"A secret caption", "gallery.secret", "secret.png", "nothing shows", "<img"})
	{
		INFO(secret);
		CHECK(hidden.find(secret) == std::string::npos);
	}
	CHECK(find_by_id<Wt::WWidget>(*editor, prefix + "-album-remove-0") == nullptr);
	// Not a button, so no popup opens on it.
	CHECK(hidden.find("<button") == std::string::npos);
	// /admin/media is a coach's screen.
	CHECK(find_by_id<Wt::WWidget>(*editor, prefix + "-album-edit-link") == nullptr);
}

TEST_CASE("a drafter adds a tray photo to an album, with its alt text and caption", "[picker][album][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);
	const auto before = fixture.manifest.load().on_disk_text;

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("home", ctx);
	REQUIRE(editor != nullptr);
	const auto gallery = fixture.content.load_sections(w.home).at(1).id;
	const auto prefix  = "section-" + std::to_string(gallery);
	// Home's hero has no words in this image list yet: an album change saves
	// the typing with it, which must describe every image.
	type_into(*editor, "section-" + std::to_string(w.home_hero) + "-alt", "Home hero alt");

	click(*editor, prefix + "-album-add");
	auto* const dialog = find_by_id<ui::modal_dialog>(*editor, "picker-dialog");
	REQUIRE(dialog->is_open());
	CHECK(find_by_id<Wt::WWidget>(*editor, "picker-tab-add") == nullptr);
	press(*editor, tile_for(*editor, tray_key));
	click(*editor, "picker-use");
	// A tray photo needs its alt text first.
	click(*editor, "placement-done");
	CHECK(dialog->is_open());
	type_into(*editor, "placement-alt", "Students at the library");
	type_into(*editor, "placement-caption", "Reading week");
	click(*editor, "placement-done");
	CHECK_FALSE(dialog->is_open());

	CHECK(fixture.manifest.load().on_disk_text == before);
	const auto draft = stored_payload(fixture, w.home);
	REQUIRE(draft.has_value());
	const auto* const added = state_photo(*draft, "2024", tray_key);
	REQUIRE(added != nullptr);
	CHECK(added->caption == "Reading week");
	CHECK(added->words.alt_text == "Students at the library");
	// The hero's placement alone: an album photo's words are its entry's.
	CHECK(draft->placements.size() == 1);
	const auto row = album_row_html(*editor, prefix, tray_key);
	CHECK(row.find("Added, not on the site yet") != std::string::npos);
	CHECK(row.find("/unlisted/tray/" + std::string{tray_file}) != std::string::npos);

	// A drafter may remove a photo they can see.
	remove_in_popup(*editor, prefix, "gallery.kickoff");
	CHECK(state_removes(*stored_payload(fixture, w.home), "2024", "gallery.kickoff"));
	CHECK(state_photo(*stored_payload(fixture, w.home), "2024", tray_key) != nullptr);
	CHECK(fixture.manifest.load().on_disk_text == before);
}

namespace
{
	// Takes `page` off the site, as an Unpublish between a render and a
	// press would: what it shows is then no longer drafter-visible.
	void unpublish(editor_fixture& fx, long long page)
	{
		auto entry      = *fx.content.find_page_by_id(page);
		entry.published = false;
		REQUIRE(fx.content.update_page(entry));
	}

	std::string home_gallery_prefix(editor_fixture& fx, const drafter_world& w)
	{
		return "section-" + std::to_string(fx.content.load_sections(w.home).at(1).id);
	}
} // namespace

TEST_CASE("a drafter's Save draft keeps a hidden key a coach's draft already holds, and never shows its alt text",
          "[picker][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	{
		// The coach's draft of frc: its first hero shows a staff photo.
		admin::page_snapshot snap{*fixture.content.find_page_by_id(w.frc), fixture.content.load_sections(w.frc)};
		for(auto& section: snap.sections)
		{
			if(section.id == w.frc_hero)
			{
				section.asset_key = "staff.rivera";
			}
		}
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		payload.placements    = {{.where    = "section:" + std::to_string(w.frc_hero),
		                          .key      = "staff.rivera",
		                          .alt_text = "Coach Rivera, as placed"}};
		REQUIRE(fixture.drafts.save(admin::entity_kind::page, w.frc, payload, std::nullopt, 1, 0) ==
		        admin::draft_save::saved);
	}
	sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("frc", ctx);
	REQUIRE(editor != nullptr);
	const auto field = asset_field(w.frc_hero);
	for(const auto* const secret: {"Coach Rivera smiling", "Coach Rivera, as placed", "staff.png"})
	{
		INFO(secret);
		CHECK(render(*editor).find(secret) == std::string::npos);
	}

	type_into(*editor, "page-title", "FRC, retitled by a drafter");
	click(*editor, "save-draft");
	CHECK(text_of(*editor, field + "-error").empty());
	CHECK(test_support::toast_said() == "Submitted for review.");
	const auto draft = fixture.drafts.find(admin::entity_kind::page, w.frc);
	REQUIRE(draft.has_value());
	CHECK(draft->version == 2);
	const auto snap = admin::page_from_json(draft->payload.snapshot_json);
	REQUIRE(snap.has_value());
	CHECK(snap->page.title == "FRC, retitled by a drafter");
	CHECK(std::ranges::find(snap->sections, w.frc_hero, &section_entry::id)->asset_key == "staff.rivera");
	// The coach's words for it are kept as they were.
	REQUIRE(draft->payload.placements.size() == 1);
	CHECK(draft->payload.placements.front().alt_text == "Coach Rivera, as placed");
	// And still not shown, after the rebuild either.
	CHECK(render(*editor).find("Coach Rivera") == std::string::npos);
}

TEST_CASE("without JavaScript a drafter adds a tray photo to an album with the form under the list",
          "[picker][album][drafter]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);
	const auto before = fixture.manifest.load().on_disk_text;

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("home", ctx);
	REQUIRE(editor != nullptr);
	const auto prefix = home_gallery_prefix(fixture, w);
	const auto set    = [&](const std::string& id, const std::string& value) {
    find_by_id<Wt::WFormWidget>(*editor, prefix + id)->setValueText(Wt::WString::fromUTF8(value));
	};

	// A key a drafter may not see: refused, as a forged pick would be.
	set("-album-new-key", "staff.rivera");
	set("-album-new-alt", "Anything");
	click(*editor, prefix + "-album-new-submit");
	CHECK(text_of(*editor, "page-editor-summary").find("That image is not one you can add here.") !=
	      std::string::npos);
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.home).has_value());

	// A tray photo with no alt text: refused, on the alt field.
	set("-album-new-key", tray_key);
	set("-album-new-alt", "");
	click(*editor, prefix + "-album-new-submit");
	CHECK(text_of(*editor, prefix + "-album-new-alt-error") == "Describe this photo, or tick Decorative.");
	// Home's hero has no words in this image list yet: the add saves the
	// typing with it, which must describe every image.
	find_by_id<Wt::WFormWidget>(*editor, "section-" + std::to_string(w.home_hero) + "-alt")
	  ->setValueText("Home hero alt");
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.home).has_value());

	set("-album-new-alt", "Students at the library");
	set("-album-new-credit", "Photo: Ava");
	set("-album-new-caption", "Reading week");
	click(*editor, prefix + "-album-new-submit");
	const auto draft = stored_payload(fixture, w.home);
	REQUIRE(draft.has_value());
	const auto* const placed = state_photo(*draft, "2024", tray_key);
	REQUIRE(placed != nullptr);
	CHECK(placed->caption == "Reading week");
	CHECK(placed->words.alt_text == "Students at the library");
	CHECK(placed->words.credit == "Photo: Ava");
	CHECK(draft->placements.size() == 1);
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(test_support::toast_said() == "Added to your changes. It goes on the site when the page is published.");
	CHECK(album_row_html(*editor, prefix, tray_key).find("Added, not on the site yet") != std::string::npos);
}

TEST_CASE("a drafter's album add and remove are stored with a typed key they may not use, and Submit refuses it",
          "[picker][album][drafter]")
{
	// An album change is a store like any other (working-copy spec): it asks
	// no Submit questions, and goes into the drafter's own copy; Submit asks
	// them of everything it hands over.
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);

	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("home", ctx);
	REQUIRE(editor != nullptr);
	const auto prefix = home_gallery_prefix(fixture, w);
	const auto set    = [&](const std::string& id, const std::string& value) {
    find_by_id<Wt::WFormWidget>(*editor, id)->setValueText(Wt::WString::fromUTF8(value));
	};
	const auto hero_key = "section-" + std::to_string(w.home_hero) + "-asset-key";
	const auto refusal  = std::string{"The draft was not saved: Section 1's image key is not one you can use."};

	set(hero_key, "staff.rivera");
	set(prefix + "-album-new-key", tray_key);
	set(prefix + "-album-new-alt", "Students at the library");
	click(*editor, prefix + "-album-new-submit");
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.home).has_value());
	CHECK(state_photo(*stored_payload(fixture, w.home), "2024", tray_key) != nullptr);
	CHECK(find_by_id<Wt::WFormWidget>(*editor, hero_key)->valueText().toUTF8() == "staff.rivera");

	remove_on_photo_page(ctx, "home", prefix, "gallery.kickoff");
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.home).has_value());
	CHECK(state_removes(*stored_payload(fixture, w.home), "2024", "gallery.kickoff"));
	CHECK(state_photo(*stored_payload(fixture, w.home), "2024", tray_key) != nullptr);

	// Back in the editor: the copy, the typed key with it.
	const auto again = admin::make_page_editor("home", ctx);
	REQUIRE(again != nullptr);
	CHECK(find_by_id<Wt::WFormWidget>(*again, hero_key)->valueText().toUTF8() == "staff.rivera");
	click(*again, "save-draft");
	CHECK(text_of(*again, "page-editor-summary") == refusal);
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.home).has_value());
}

TEST_CASE("without JavaScript a coach's album form takes a listed key with the words written for this album",
          "[picker][album]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx  = fixture.context();
	const auto ed   = open_album_editor(fixture, ctx, "gallery", "Robot reveal");
	auto&      root = *ed.editor;

	find_by_id<Wt::WFormWidget>(root, ed.prefix + "-album-new-key")->setValueText("no.such.key");
	click(root, ed.prefix + "-album-new-submit");
	CHECK(text_of(root, ed.prefix + "-album-new-key-error") == "No image or tray photo has that key.");

	find_by_id<Wt::WFormWidget>(root, ed.prefix + "-album-new-key")->setValueText("sponsor.atlas");
	click(root, ed.prefix + "-album-new-submit");
	// The image's own words are not this album's: described here, or not at all.
	CHECK(text_of(root, ed.prefix + "-album-new-alt-error") == "Describe this photo, or tick Decorative.");

	find_by_id<Wt::WFormWidget>(root, ed.prefix + "-album-new-alt")->setValueText("The logo at the reveal");
	click(root, ed.prefix + "-album-new-submit");
	const auto        payload = album_draft(fixture);
	const auto* const added   = state_photo(payload, "Robot reveal", "sponsor.atlas");
	REQUIRE(added != nullptr);
	CHECK(added->words.alt_text == "The logo at the reveal");
	CHECK(payload.placements.empty());
}

TEST_CASE("without JavaScript a removed photo typed back undoes the removal with no words asked",
          "[picker][album]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(album_2025(fixture)).ok);
	auto       ctx = fixture.context();
	const auto ed  = open_album_editor(fixture, ctx, "gallery", "2025");

	remove_on_photo_page(ctx, "album-page", ed.prefix, "robot.tim.hero");
	REQUIRE(state_removes(album_draft(fixture), "2025", "robot.tim.hero"));
	const auto editor = admin::make_page_editor("album-page", ctx);
	REQUIRE(editor != nullptr);
	auto& root = *editor;

	find_by_id<Wt::WFormWidget>(root, ed.prefix + "-album-new-key")->setValueText("robot.tim.hero");
	click(root, ed.prefix + "-album-new-submit");
	CHECK(text_of(root, ed.prefix + "-album-new-alt-error").empty());
	// What is saved again: the copy ends.
	const auto payload = stored_payload(fixture, fixture.content.find_page("album-page")->id);
	CHECK((!payload.has_value() || payload->album_states.empty()));
	CHECK((!payload.has_value() || payload->placements.empty()));
}

TEST_CASE("a drafter's add and remove of a photo they can no longer see are refused at the press",
          "[picker][album][drafter]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	const auto                  w = build_drafter_world(fixture);
	sign_in_drafter(fixture);
	auto       ctx    = fixture.context();
	const auto editor = admin::make_page_editor("home", ctx);
	REQUIRE(editor != nullptr);
	const auto prefix = home_gallery_prefix(fixture, w);

	SECTION("an add")
	{
		click(*editor, prefix + "-album-add");
		press(*editor, tile_for(*editor, "home.hero"));
		click(*editor, "picker-use");
		// Home goes off the site before Done: home.hero is a coach's now.
		unpublish(fixture, w.home);
		describe_and_done(*editor);
		CHECK(find_by_id<ui::modal_dialog>(*editor, "picker-dialog")->is_open());
		CHECK(text_of(*editor, "picker-summary") == "That image is not one you can add here.");
	}
	SECTION("a remove")
	{
		open_photo(*editor, prefix, "gallery.kickoff");
		click(*editor, "album-photo-remove");
		unpublish(fixture, w.home);
		click(*editor, "album-remove-action");
		CHECK(text_of(*editor, "album-photo-status") == "That photo is not one you can remove here.");
	}
	CHECK_FALSE(fixture.drafts.find(admin::entity_kind::page, w.home).has_value());
}

TEST_CASE("a file the server refused in the picker names the server's limit", "[picker]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(20LL * 1024 * 1024);

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(
	  *host.dialog, ctx, {.title = "Add an image", .initial_tab = admin::picker_tab::add, .show_choose_tab = false},
	  [](const std::string&) {});

	auto* const upload = find_by_id<Wt::WFileUpload>(host.root, "picker-upload-file");
	REQUIRE(upload != nullptr);
	upload->fileTooLarge().emit(21LL * 1024 * 1024);
	CHECK(render(host.root).find("That file is larger than the server accepts (20 MB). Nothing was uploaded.") !=
	      std::string::npos);
}

TEST_CASE("a team document's image is never offered on the Choose tab", "[picker][unlisted][documents]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	REQUIRE(fixture.seed_manifest(two_images(fixture)).ok);
	plant(fixture, "documents/1.png", valid_png());
	plant(fixture, "img/loose-photo.png", valid_png());

	auto        ctx = fixture.context();
	bare_picker host;
	admin::open_image_picker(*host.dialog, ctx, {.title = "Pick"}, [](const std::string&) {});

	// The img/ file is offered, so the group is built; the document is not in it.
	unlisted_tile_for(host.root, "img/loose-photo.png");
	const auto group = render(*find_by_id<Wt::WWidget>(host.root, "picker-unlisted"));
	CHECK(group.find("documents/") == std::string::npos);
	CHECK(group.find("1.png") == std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(host.root, "picker-unlisted-1") == nullptr);
}
