#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WFileUpload.h>
#include <Wt/WImage.h>
#include <Wt/WLineEdit.h>

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "admin/media_editor.hpp"
#include "admin/media_library.hpp"
#include "admin/media_library_view.hpp"
#include "admin_test_fixture.hpp"
#include "media/media_store.hpp"
#include "png_fixtures.hpp"
#include "request_limit_guard.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "toast_capture.hpp"

// /admin/media as a library (admin/media_library_view.cpp): the grid, its
// search, chips, sort and paging, the image popup and its Delete and Replace
// file, and the two pages without JavaScript.

namespace
{
	media::manifest_document with_one_asset()
	{
		media::manifest_document document;
		asset_entry              asset;
		asset.key  = "logo.site";
		asset.path = "img/logo.png";
		document.assets.push_back(asset);
		return document;
	}

	std::unique_ptr<Wt::WWidget> library(const render_context& ctx, const std::string& path = "/admin/media")
	{
		auto widget = admin::make_media_library(path, ctx);
		REQUIRE(widget != nullptr);
		return widget;
	}

	// A tile, or any other control that is not a WPushButton, pressed.
	void press(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WInteractWidget>(root, id);
		REQUIRE(control != nullptr);
		control->clicked().emit(Wt::WMouseEvent{});
	}

	// The image's popup opened from its tile, then Delete… and its answer.
	void delete_through_popup(Wt::WWidget& root, const std::string& part)
	{
		press(root, "media-tile-" + part);
		click(root, "asset-delete-" + part);
		click(root, "asset-delete-confirm-" + part + "-action");
	}

	bool has_tile(Wt::WWidget& root, const std::string& part)
	{
		return find_by_id<Wt::WWidget>(root, "media-tile-" + part) != nullptr;
	}

	media_item_entry gallery_entry(const std::string& album, const std::string& key, const std::string& caption = {})
	{
		media_item_entry item;
		item.album          = album;
		item.asset_key      = key;
		item.caption        = caption;
		item.year           = 2025;
		item.ordinal        = 1;
		item.words.alt_text = "A described photo";
		return item;
	}

	// n images, each its own file, keys image.001 … in that order.
	media::manifest_document many_images(editor_fixture& fixture, int n)
	{
		media::manifest_document document;
		for(int i = 1; i <= n; ++i)
		{
			char key[32];
			std::snprintf(key, sizeof key, "image.%03d", i);
			asset_entry asset;
			asset.key  = key;
			asset.path = std::string{"img/"} + key + ".png";
			fixture.write_media_file(asset.path);
			document.assets.push_back(asset);
		}
		return document;
	}
} // namespace

TEST_CASE("the library shows a tile per image, named by its key and saying where it is used", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-tiles"};
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/banner.png");
	auto        document = with_one_asset();
	asset_entry banner;
	banner.key  = "banner.site";
	banner.path = "img/banner.png";
	document.assets.push_back(banner);
	document.media_items.push_back(gallery_entry("2025", "banner.site"));
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);

	auto* const tile = find_by_id<Wt::WWidget>(*widget, "media-tile-logo_2esite");
	REQUIRE(tile != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("aria-label=\"logo.site\"") != std::string::npos);
	CHECK(text_of(*widget, "media-tile-logo_2esite-uses") == "Not used");
	CHECK(text_of(*widget, "media-tile-banner_2esite-uses") == "Album 2025 (not on any page)");
	// A picture, never words: the image has none of its own.
	CHECK(html.find("asset/img/logo.png") != std::string::npos);
	CHECK(html.find("A described photo") == std::string::npos);
	CHECK(text_of(*widget, "media-empty").empty());
}

// Wt calls every widget's load() as it is first rendered; a screen member
// named load() overrides it without calling the base, which Wt logs and the
// served page then crashed on (the e2e server died at /admin/media).
TEST_CASE("the screen is loaded by Wt's own load()", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-load"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto         ctx    = fixture.context();
	auto         widget = library(ctx);
	Wt::WWidget& base   = *widget;
	base.load();
	CHECK(base.loaded());
}

TEST_CASE("an empty library says so", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-empty"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx    = fixture.context();
	auto widget = library(ctx);
	CHECK(text_of(*widget, "media-empty") == "No images yet.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "media-grid") == nullptr);
}

TEST_CASE("typing a search filters the grid in place, and a search that finds nothing says so", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-search"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/banner.png");
	auto        document = with_one_asset();
	asset_entry banner;
	banner.key  = "banner.site";
	banner.path = "img/banner.png";
	document.assets.push_back(banner);
	auto item           = gallery_entry("2025", "banner.site");
	item.words.alt_text = "The team banner at the regional";
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);

	auto* const search = find_by_id<Wt::WLineEdit>(*widget, "media-search");
	REQUIRE(search != nullptr);
	search->setText("regional");
	search->textInput().emit();
	CHECK(has_tile(*widget, "banner_2esite"));
	CHECK_FALSE(has_tile(*widget, "logo_2esite"));
	CHECK(text_of(*widget, "media-empty").empty());

	search->setText("zzz");
	search->textInput().emit();
	CHECK_FALSE(has_tile(*widget, "banner_2esite"));
	CHECK(text_of(*widget, "media-empty") == "No images match.");

	// The chips carry the search.
	const auto html = render(*widget);
	CHECK(html.find("admin/media/in/albums/find/zzz") != std::string::npos);
}

TEST_CASE("the search and the sort each have a visible label, and the chips follow them", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-toolbar"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto       ctx    = fixture.context();
	auto       widget = library(ctx);
	const auto html   = render(*widget);

	// A label the eye sees, as every other field on the site has, rather
	// than a placeholder that goes as soon as anything is typed.
	const auto label = html.find("for=\"media-search\"");
	REQUIRE(label != std::string::npos);
	const auto tag = html.rfind("<label", label);
	REQUIRE(tag != std::string::npos);
	CHECK(html.substr(tag, label - tag).find("visually-hidden") == std::string::npos);
	CHECK(html.find("placeholder=\"Search images\"") == std::string::npos);
	CHECK(html.find("for=\"media-sort\"") != std::string::npos);

	// Reading order is the drawn order: the two fields on one line, then
	// the chips on a line of their own.
	const auto search = html.find("id=\"media-search\"");
	const auto sort   = html.find("id=\"media-sort\"");
	const auto chips  = html.find("id=\"media-chip-all\"");
	REQUIRE(search != std::string::npos);
	REQUIRE(sort != std::string::npos);
	REQUIRE(chips != std::string::npos);
	CHECK(search < sort);
	CHECK(sort < chips);
}

TEST_CASE("a chip's address shows only its images, and the chips count the whole library", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-chips"};
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/banner.png");
	auto        document = with_one_asset();
	asset_entry banner;
	banner.key  = "banner.site";
	banner.path = "img/banner.png";
	document.assets.push_back(banner);
	document.media_items.push_back(gallery_entry("2025", "banner.site"));
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto albums = library(ctx, "/admin/media/in/albums");
	CHECK(has_tile(*albums, "banner_2esite"));
	CHECK_FALSE(has_tile(*albums, "logo_2esite"));
	const auto html = render(*albums);
	// The current chip says so; each its count.
	CHECK(html.find("id=\"media-chip-albums\"") != std::string::npos);
	CHECK(html.find("aria-current=\"true\"") != std::string::npos);

	auto unused = library(ctx, "/admin/media/in/unused");
	CHECK(has_tile(*unused, "logo_2esite"));
	CHECK_FALSE(has_tile(*unused, "banner_2esite"));

	// An address the library never writes is the 404.
	CHECK(admin::make_media_library("/admin/media/in/nothing", ctx) == nullptr);
	CHECK(admin::make_media_library("/admin/media/page/1", ctx) == nullptr);
	CHECK(admin::make_media_library("/admin/media/image/no.such.key", ctx) == nullptr);
	CHECK(admin::make_media_library("/admin/media/image/", ctx) == nullptr);
	CHECK(admin::make_media_library("/admin/mediax", ctx) == nullptr);
}

TEST_CASE("the library shows sixty at a time, and Show more adds the next sixty in place", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-paging"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(many_images(fixture, 130)).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx, "/admin/media/sort/key");
	CHECK(has_tile(*widget, "image_2e060"));
	CHECK_FALSE(has_tile(*widget, "image_2e061"));

	click(*widget, "media-show-more");
	CHECK(has_tile(*widget, "image_2e120"));
	CHECK_FALSE(has_tile(*widget, "image_2e121"));
	CHECK(app.internalPath() == "/admin/media/sort/key/page/2");

	click(*widget, "media-show-more");
	CHECK(has_tile(*widget, "image_2e130"));
	// Nothing more to show: no Show more.
	CHECK(find_by_id<Wt::WWidget>(*widget, "media-show-more") == nullptr);

	// The address of a page shows as much.
	auto paged = library(ctx, "/admin/media/sort/key/page/2");
	CHECK(has_tile(*paged, "image_2e120"));
	CHECK_FALSE(has_tile(*paged, "image_2e121"));
}

TEST_CASE("without JavaScript a tile is a link to the image's own page, and Show more is a link",
          "[media_library]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-plain"};
	REQUIRE(fixture.seed_manifest(many_images(fixture, 61)).ok);

	auto       ctx    = fixture.context();
	auto       widget = library(ctx, "/admin/media/sort/key");
	const auto html   = render(*widget);
	CHECK(html.find("admin/media/image/image.001") != std::string::npos);
	CHECK(html.find("admin/media/sort/key/page/2") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*widget, "media-search-submit") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "media-sort-submit") != nullptr);
}

TEST_CASE("with JavaScript Add an image opens the upload form in a popup", "[media_library][upload]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-upload-ajax"};
	fixture.sign_in_as(auth::role::admin);
	auto ctx    = fixture.context();
	auto widget = library(ctx);

	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-key") == nullptr);
	click(*widget, "media-add");
	CHECK(find_by_id<ui::modal_dialog>(*widget, "media-add-dialog")->is_open());
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-key") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-file") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-nojs") == nullptr);
}

TEST_CASE("without JavaScript Add an image is a page, which says what to do instead", "[media_library][upload]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-upload-noajax"};
	auto           ctx  = fixture.context();
	auto           list = library(ctx);
	CHECK(render(*list).find("admin/media/new") != std::string::npos);

	auto page = library(ctx, "/admin/media/new");
	CHECK(find_by_id<Wt::WWidget>(*page, "upload-nojs") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*page, "upload-key") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*page, "upload-file") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*page, "upload-submit") == nullptr);
}

TEST_CASE("the upload file control is nested inside its own label, not pointed at by a for=",
          "[media_library][upload]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"upload-label"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx    = fixture.context();
	auto       widget = library(ctx, "/admin/media/new");
	const auto html   = render(*widget);

	std::vector<std::string> label_blocks;
	std::size_t              pos = 0;
	while(true)
	{
		const auto start = html.find("<label", pos);
		if(start == std::string::npos)
		{
			break;
		}
		const auto end = html.find("</label>", start);
		REQUIRE(end != std::string::npos);
		label_blocks.push_back(html.substr(start, end - start));
		pos = end + 8;
	}
	const auto file_label = std::find_if(label_blocks.begin(), label_blocks.end(), [](const std::string& block) {
		return block.find("upload-file") != std::string::npos;
	});
	REQUIRE(file_label != label_blocks.end());
	CHECK(file_label->find("Image file") != std::string::npos);
	CHECK(file_label->find("type=\"file\"") != std::string::npos);
	CHECK(file_label->find(" for=") == std::string::npos);
}

TEST_CASE("a file the server refused on the media screen names the server's limit", "[media_library][upload]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(20LL * 1024 * 1024);

	editor_fixture fixture{"media-upload-too-large"};
	fixture.sign_in_as(auth::role::admin);
	auto ctx    = fixture.context();
	auto widget = library(ctx);
	click(*widget, "media-add");

	auto* const upload = find_by_id<Wt::WFileUpload>(*widget, "upload-file");
	REQUIRE(upload != nullptr);
	upload->fileTooLarge().emit(21LL * 1024 * 1024);
	CHECK(render(*widget).find("That file is larger than the server accepts (20 MB). Nothing was uploaded.") !=
	      std::string::npos);
}

TEST_CASE("an image's popup has its facts and where it is used, with each place's words and editor",
          "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-popup"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document             = with_one_asset();
	document.assets[0].width  = 640;
	document.assets[0].height = 480;
	document.media_items.push_back(gallery_entry("2025", "logo.site"));
	auto decorative  = gallery_entry("2024", "logo.site");
	decorative.words = {.alt_text = {}, .credit = {}, .decorative = true};
	document.media_items.push_back(decorative);
	REQUIRE(fixture.seed_manifest(document).ok);

	// A page whose gallery shows album 2025.
	page_entry page;
	page.slug        = "events";
	page.title       = "Events";
	page.published   = true;
	const auto    id = fixture.content.add_page(page);
	section_entry gallery;
	gallery.page_id   = id;
	gallery.ordinal   = 1;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	fixture.content.add_section(gallery);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");

	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "media-image-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "logo.site");
	CHECK(text_of(*widget, "media-image-key") == "logo.site");
	CHECK(text_of(*widget, "media-image-file") == "img/logo.png");
	CHECK(text_of(*widget, "media-image-type") == "PNG");
	CHECK_FALSE(text_of(*widget, "media-image-size").empty());
	CHECK(text_of(*widget, "media-image-pixels") == "640 × 480");
	CHECK_FALSE(text_of(*widget, "media-image-added").empty());

	const auto html = render(*dialog);
	// Album 2025 is edited in the Events page's editor, in a new tab.
	CHECK(html.find("admin/pages/events") != std::string::npos);
	CHECK(html.find("target=\"_blank\"") != std::string::npos);
	CHECK(html.find("Album 2025") != std::string::npos);
	CHECK(html.find("Alt: A described photo") != std::string::npos);
	// Album 2024 is shown nowhere: no link, and said so.
	CHECK(html.find("Album 2024 (not on any page)") != std::string::npos);
	CHECK(html.find("Decorative") != std::string::npos);
	// No word is edited here.
	CHECK(find_by_id<Wt::WWidget>(*widget, "asset-alt-logo.site") == nullptr);
	CHECK(html.find("type=\"checkbox\"") == std::string::npos);
}

TEST_CASE("a draft's use is named by what it is a draft of, and a working copy's by nobody", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-popup-draft"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	page_entry page;
	page.slug        = "frc";
	page.title       = "FRC";
	page.published   = true;
	const auto    id = fixture.content.add_page(page);
	section_entry hero;
	hero.page_id = id;
	hero.ordinal = 1;
	hero.type    = "hero";
	fixture.content.add_section(hero);
	save_page_draft(fixture, id, [](admin::page_snapshot& snap) { snap.sections.at(0).asset_key = "logo.site"; });

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");
	const auto html = render(*find_by_id<ui::modal_dialog>(*widget, "media-image-dialog"));
	CHECK(html.find("Draft of the FRC page") != std::string::npos);
	CHECK(html.find("admin/pages/frc") != std::string::npos);
}

TEST_CASE("one press of an image's Delete asks first over its popup, and Cancel keeps it", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"delete-asks"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);

	press(*widget, "media-tile-logo_2esite");
	click(*widget, "asset-delete-logo_2esite");
	CHECK(fixture.manifest.load().document.assets.size() == 1);
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "media-confirm");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Delete \"logo.site\" from the image list, with its album photos and its image file?");
	CHECK(render(*dialog).find("There is no undo.") != std::string::npos);
	auto* const action = find_by_id<Wt::WPushButton>(*widget, "asset-delete-confirm-logo_2esite-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Delete permanently");
	CHECK(action->hasStyleClass("button-destructive"));
	CHECK(find_by_id<Wt::WPushButton>(*widget, "asset-delete-confirm-logo_2esite-safe")->text().toUTF8() ==
	      "Cancel");

	click(*widget, "asset-delete-confirm-logo_2esite-safe");
	CHECK_FALSE(dialog->is_open());
	CHECK(find_by_id<ui::modal_dialog>(*widget, "media-image-dialog")->is_open());
	CHECK(fixture.manifest.load().document.assets.size() == 1);

	click(*widget, "asset-delete-logo_2esite");
	click(*widget, "asset-delete-confirm-logo_2esite-action");
	CHECK(fixture.manifest.load().document.assets.empty());
	// The popup closes, and the tile is gone with the image.
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "media-image-dialog")->is_open());
	CHECK_FALSE(has_tile(*widget, "logo_2esite"));
	CHECK(text_of(*widget, "media-empty") == "No images yet.");
}

TEST_CASE("Delete's question lists the places that lose the image", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"delete-lists-places"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	document.media_items.push_back(gallery_entry("2025", "logo.site"));
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");
	click(*widget, "asset-delete-logo_2esite");
	const auto html = render(*find_by_id<ui::modal_dialog>(*widget, "media-confirm"));
	CHECK(html.find("Album 2025 (not on any page)") != std::string::npos);
	CHECK(html.find("Every place below stops showing it.") != std::string::npos);
}

TEST_CASE("without JavaScript an image's page asks before Delete, in place, with the same ids", "[media_library]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"delete-asks-plain"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx, "/admin/media/image/logo.site");
	CHECK(text_of(*widget, "media-image-file") == "img/logo.png");
	CHECK(find_by_id<Wt::WWidget>(*widget, "media-replace-nojs") != nullptr);

	click(*widget, "asset-delete-logo_2esite");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "media-confirm")->is_open());
	CHECK(text_of(*widget, "asset-delete-confirm-logo_2esite-question") ==
	      "Delete \"logo.site\" from the image list, with its album photos and its image file?");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "asset-delete-logo_2esite") == nullptr);

	click(*widget, "asset-delete-confirm-logo_2esite-safe");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "asset-delete-logo_2esite") != nullptr);
	CHECK(fixture.manifest.load().document.assets.size() == 1);

	click(*widget, "asset-delete-logo_2esite");
	click(*widget, "asset-delete-confirm-logo_2esite-action");
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	// Nothing used it: no count of no gallery entries.
	CHECK(test_support::toast_said() == "Deleted logo.site. Its image file was deleted too.");
	// The way back stays.
	CHECK(find_by_id<Wt::WWidget>(*widget, "media-back") != nullptr);
}

TEST_CASE("deleting an asset removes it from the manifest and from the store", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-delete"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	// A gallery entry naming it goes with it, not left dangling (rule 5).
	document.media_items.push_back(gallery_entry("2025", "logo.site", "At the regional"));
	REQUIRE(fixture.seed_manifest(document).ok);
	REQUIRE(fixture.media.find_asset("logo.site").has_value());

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	delete_through_popup(*widget, "logo_2esite");

	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.document.assets.empty());
	CHECK(reloaded.document.media_items.empty());
	CHECK_FALSE(fixture.media.find_asset("logo.site").has_value());
	CHECK(fixture.media.load_album("2025").empty());
}

TEST_CASE("deleting an asset deletes its file, and says so", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-delete-file"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	delete_through_popup(*widget, "logo_2esite");

	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img/logo.png"));
	const auto confirmation = test_support::toast_said();
	CHECK(confirmation.find("image file was deleted") != std::string::npos);
	CHECK(text_of(*widget, "media-editor-summary").empty());
}

TEST_CASE("deleting an image removes every place whose words were written for it, in the same save",
          "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-delete-places"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/other.png");
	auto        document = with_one_asset();
	asset_entry other    = document.assets[0];
	other.key            = "other.image";
	other.path           = "img/other.png";
	document.assets.push_back(other);
	document.places.push_back({.key       = {media::place_kind::robot, 41},
	                           .image_key = "logo.site",
	                           .words = {.alt_text = "Old words for the logo", .credit = {}, .decorative = false}});
	document.places.push_back({.key       = {media::place_kind::sponsor, 7},
	                           .image_key = "other.image",
	                           .words     = {.alt_text = "Kept words", .credit = {}, .decorative = false}});
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	delete_through_popup(*widget, "logo_2esite");

	const auto loaded = fixture.manifest.load();
	CHECK(loaded.errors.empty());
	REQUIRE(loaded.document.places.size() == 1);
	CHECK(loaded.document.places[0].image_key == "other.image");
	CHECK(loaded.on_disk_text.find("Old words for the logo") == std::string::npos);
	CHECK_FALSE(fixture.media.find_place({media::place_kind::robot, 41}).has_value());
}

TEST_CASE("deleting one of two entries naming a file keeps the file, and says so", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-delete-shared"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto        document = with_one_asset();
	asset_entry twin     = document.assets[0];
	twin.key             = "logo.footer";
	document.assets.push_back(twin);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	delete_through_popup(*widget, "logo_2efooter");
	CHECK(std::filesystem::exists(fixture.media_root / "img/logo.png"));
	CHECK(test_support::toast_said().find("kept") != std::string::npos);
}

// The CONTRACT THAT MATTERS MOST: a delete sends the WHOLE manifest document
// back to save(), which has no merge step, so a save built from the images
// alone would silently delete every staff member and every alumnus.
TEST_CASE("deleting an image does not touch staff or alumni entries", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-preserves-people"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();

	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Lead mentor";
	coach.email     = "coach@example.org";
	coach.ordinal   = 1;
	coach.published = true;
	document.staff.push_back(coach);
	alumni_entry grad;
	grad.name      = "A Graduate";
	grad.grad_year = 2020;
	grad.team_role = "Captain";
	grad.published = true;
	document.alumni.push_back(grad);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	delete_through_popup(*widget, "logo_2esite");
	REQUIRE(fixture.manifest.load().document.assets.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	REQUIRE(reloaded.document.alumni.size() == 1);
	CHECK(reloaded.document.staff[0].name == "A Coach");
	CHECK(reloaded.document.alumni[0].name == "A Graduate");
	CHECK(fixture.media.load_staff(false).size() == 1);
	CHECK(fixture.media.load_alumni(false).size() == 1);
}

TEST_CASE("deleting an asset announces the gallery count actually on disk, not the stale render",
          "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-delete-count"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	document.media_items.push_back(gallery_entry("2025", "logo.site", "At the regional"));
	document.media_items.push_back(gallery_entry("2024", "logo.site", "At the state championship"));
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");

	// Someone else removes one of the two after the popup opened.
	auto reduced = document;
	reduced.media_items.pop_back();
	REQUIRE(fixture.manifest.save(reduced, fixture.manifest.load().on_disk_text).ok);

	click(*widget, "asset-delete-logo_2esite");
	click(*widget, "asset-delete-confirm-logo_2esite-action");

	const auto confirmation = test_support::toast_said();
	CHECK(confirmation.find("the 1 album photo that") != std::string::npos);
	CHECK(confirmation.find("2 album photos") == std::string::npos);
	CHECK(fixture.manifest.load().document.media_items.empty());
}

TEST_CASE("the library says so when the manifest on disk is already broken, and offers nothing", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-broken"};
	{
		std::ofstream out{fixture.media_root / "manifest.json"};
		out << "{ not json at all";
	}

	auto       ctx    = fixture.context();
	auto       widget = library(ctx);
	const auto html   = render(*widget);
	CHECK(html.find("could not be read") != std::string::npos);
	// NO editing controls: a broken manifest means a takedown processed in
	// this state did not apply.
	CHECK(html.find("asset-delete-") == std::string::npos);
	CHECK(html.find("media-tile-") == std::string::npos);
	CHECK(html.find("media-people-link") == std::string::npos);
	CHECK(html.find("media-attachments-link") == std::string::npos);
	// And the image page of a manifest that will not read shows the same.
	auto page = library(ctx, "/admin/media/image/logo.site");
	CHECK(render(*page).find("could not be read") != std::string::npos);
}

TEST_CASE("a manifest broken while the popup is open gets the hand-repair guidance", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-breaks-midsession"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");
	{
		std::ofstream out{fixture.media_root / "manifest.json"};
		out << "{ not json at all";
	}
	click(*widget, "asset-delete-logo_2esite");
	click(*widget, "asset-delete-confirm-logo_2esite-action");

	// Said in the popup, which is still open: the screen's summary is behind it.
	CHECK(find_by_id<ui::modal_dialog>(*widget, "media-image-dialog")->is_open());
	const auto summary = text_of(*widget, "media-image-summary");
	CHECK(summary.find("hand repair") != std::string::npos);
	CHECK(summary.find("reload will not help") != std::string::npos);
}

TEST_CASE("a failure clears the confirmation from the press before it", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-live-cleared"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/banner.png");
	auto        document = with_one_asset();
	asset_entry second;
	second.key  = "banner.site";
	second.path = "img/banner.png";
	document.assets.push_back(second);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx);

	// A success first, so the live region has something in it.
	delete_through_popup(*widget, "logo_2esite");
	REQUIRE_FALSE(test_support::toast_said().empty());

	// Then a failure: someone else deleted the banner, and its tile is pressed.
	REQUIRE(fixture.manifest.save(media::manifest_document{}, fixture.manifest.load().on_disk_text).ok);
	press(*widget, "media-tile-banner_2esite");

	CHECK_FALSE(text_of(*widget, "media-editor-summary").empty());
	// status_region::report() makes the two exclusive: a failure never sits
	// beside "Deleted …" from a moment earlier.
	CHECK(test_support::toast_said().empty());
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "media-image-dialog")->is_open());
}

// A save that loses the race against a hand edit (or another coach's tab) is
// refused, not treated as though it landed: the only way to make
// manifest_writer::save() return a conflict is a real race between the
// delete's reload and its write, which a thread rewriting the file drives.
TEST_CASE("a delete that loses the race against a concurrent edit is not treated as a success", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-race"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	auto variant_b = with_one_asset();
	variant_b.media_items.push_back(gallery_entry("2025", "logo.site", "Changed by someone else"));
	const auto text_a        = media::serialise_manifest(with_one_asset());
	const auto text_b        = media::serialise_manifest(variant_b);
	const auto manifest_path = fixture.media_root / "manifest.json";

	std::atomic<bool> stop{false};
	std::thread       hammer{[&] {
    bool      toggle  = false;
    long long counter = 0;
    while(!stop.load())
    {
      const auto temp = fixture.media_root / ("manifest.json.hammer-" + std::to_string(counter++));
      {
        std::ofstream out{temp, std::ios::binary | std::ios::trunc};
        out << (toggle ? text_b : text_a);
      }
      std::error_code ec;
      std::filesystem::rename(temp, manifest_path, ec);
      toggle = !toggle;
    }
  }};

	bool refused = false;
	for(int attempt = 0; attempt < 200 && !refused; ++attempt)
	{
		// A delete that won deleted the file too, and a manifest naming a
		// missing file does not load: put it back for the next attempt.
		fixture.write_media_file("img/logo.png");
		const auto outcome = admin::delete_asset_entry(ctx, "logo.site");
		refused            = !outcome.saved && outcome.error.find("changed on disk") != std::string::npos;
	}
	stop.store(true);
	hammer.join();
	CHECK(refused);
}

TEST_CASE("Replace file takes a new file under the same key, and a changed key is refused",
          "[media_library][upload]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-replace"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", decodable_png()).empty());

	auto widget = library(ctx);
	press(*widget, "media-tile-robot_2etim_2ehero");
	click(*widget, "media-replace-open");
	auto* const key = find_by_id<Wt::WLineEdit>(*widget, "replace-key");
	REQUIRE(key != nullptr);
	CHECK(key->text().toUTF8() == "robot.tim.hero");
	CHECK(key->isReadOnly());
	CHECK(find_by_id<Wt::WFileUpload>(*widget, "replace-file") != nullptr);

	// A post that changed the key is refused at the press, nothing sent.
	key->setText("someone.else");
	click(*widget, "replace-submit");
	CHECK(render(*widget).find("The key cannot be changed here.") != std::string::npos);
	CHECK(fixture.manifest.load().document.assets.size() == 1);
}

TEST_CASE("Replace file is offered only where scripts run", "[media_library][upload]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-replace-plain"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx  = fixture.context();
	auto page = library(ctx, "/admin/media/image/logo.site");
	CHECK(find_by_id<Wt::WWidget>(*page, "media-replace-open") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*page, "media-replace-nojs") != nullptr);
}

TEST_CASE("the library links onward to both tier-2 screens", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"media-onward-links"};
	auto           ctx  = fixture.context();
	auto           html = render(*library(ctx));
	CHECK(html.find("admin/media/people") != std::string::npos);
	CHECK(html.find("admin/media/tasks") != std::string::npos);
}

TEST_CASE("a coach demoted in another tab can no longer open an image, search or page through", "[media_library]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-demoted"};
	const auto     coach = fixture.sign_in_as(auth::role::admin);
	auto           doc   = many_images(fixture, 70);
	doc.media_items.push_back(gallery_entry("2025", "image.001"));
	REQUIRE(fixture.seed_manifest(doc).ok);

	auto ctx    = fixture.context();
	auto widget = library(ctx, "/admin/media/sort/key");
	fixture.demote(coach, auth::role::mentor);

	// The popup lists every use's words: not for someone who no longer
	// administers the site.
	press(*widget, "media-tile-image_2e001");
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "media-image-dialog");
	REQUIRE(dialog != nullptr);
	CHECK_FALSE(dialog->is_open());
	CHECK(render(*dialog).find("A described photo") == std::string::npos);
	CHECK(text_of(*widget, "media-editor-summary").find("no longer") != std::string::npos);

	// Neither a search nor Show more reads the library again.
	auto* const search = find_by_id<Wt::WLineEdit>(*widget, "media-search");
	REQUIRE(search != nullptr);
	search->setText("image.070");
	search->textInput().emit();
	CHECK(has_tile(*widget, "image_2e001"));
	click(*widget, "media-show-more");
	CHECK_FALSE(has_tile(*widget, "image_2e061"));
	CHECK_FALSE(fixture.signed_out);
}

TEST_CASE("Used in links land on the section, gallery, field or card that uses the image",
          "[media_library][anchors]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-used-in-anchors"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	// Album "tim" holds the image; it is shown by a page's gallery and by
	// the robot Tim.
	document.media_items.push_back(gallery_entry("tim", "logo.site"));
	staff_entry coach;
	coach.name           = "A Coach";
	coach.role           = "Coach";
	coach.asset_key      = "logo.site";
	coach.words.alt_text = "A coach";
	document.staff.push_back(coach);
	REQUIRE(fixture.seed_manifest(document).ok);

	page_entry page;
	page.slug        = "events";
	page.title       = "Events";
	page.published   = true;
	const auto    id = fixture.content.add_page(page);
	section_entry image;
	image.page_id          = id;
	image.ordinal          = 1;
	image.type             = "text";
	image.asset_key        = "logo.site";
	const auto    image_id = fixture.content.add_section(image);
	section_entry gallery;
	gallery.page_id       = id;
	gallery.ordinal       = 2;
	gallery.type          = "gallery";
	gallery.asset_key     = "tim";
	const auto gallery_id = fixture.content.add_section(gallery);

	robot_entry robot;
	robot.slug          = "tim";
	robot.name          = "Tim";
	robot.year          = 2016;
	const auto robot_id = fixture.content.add_robot(robot);

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");
	const auto html = render(*find_by_id<ui::modal_dialog>(*widget, "media-image-dialog"));

	CHECK(html.find("admin/pages/events#section-" + std::to_string(image_id) + "\"") != std::string::npos);
	CHECK(html.find("admin/pages/events#section-" + std::to_string(gallery_id) + "\"") != std::string::npos);
	CHECK(html.find("admin/robots/" + std::to_string(robot_id) + "#robot-gallery-album\"") != std::string::npos);
	CHECK(html.find("admin/media/people#staff-card-0\"") != std::string::npos);
	// One entry per gallery that shows the album.
	CHECK(html.find("Album tim on Page: Events, section 2") != std::string::npos);
	CHECK(html.find("Album tim on Robot: Tim (2016)") != std::string::npos);
	// Never a person's name in a label or an address.
	CHECK(html.find("A Coach") == std::string::npos);

	// Without JavaScript, the image's own page links the same way.
	auto       page_widget = library(ctx, "/admin/media/image/logo.site");
	const auto page_html   = render(*page_widget);
	CHECK(page_html.find("admin/pages/events#section-" + std::to_string(image_id) + "\"") != std::string::npos);
	CHECK(page_html.find("Album tim on Robot: Tim (2016)") != std::string::npos);
}

TEST_CASE("a draft's Used in link opens its editor at the top", "[media_library][anchors]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"library-draft-anchor"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	page_entry page;
	page.slug        = "frc";
	page.title       = "FRC";
	page.published   = true;
	const auto    id = fixture.content.add_page(page);
	section_entry hero;
	hero.page_id = id;
	hero.ordinal = 1;
	hero.type    = "hero";
	fixture.content.add_section(hero);
	save_page_draft(fixture, id, [](admin::page_snapshot& snap) { snap.sections.at(0).asset_key = "logo.site"; });

	auto ctx    = fixture.context();
	auto widget = library(ctx);
	press(*widget, "media-tile-logo_2esite");
	const auto html = render(*find_by_id<ui::modal_dialog>(*widget, "media-image-dialog"));
	CHECK(html.find("admin/pages/frc\"") != std::string::npos);
	CHECK(html.find("admin/pages/frc#") == std::string::npos);
}
