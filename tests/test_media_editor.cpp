#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>

#include "admin/media_editor.hpp"
#include "admin_test_fixture.hpp"

namespace
{
	media::manifest_document with_one_asset()
	{
		media::manifest_document document;
		asset_entry              asset;
		asset.key      = "logo.site";
		asset.path     = "img/logo.png";
		asset.alt_text = "The team logo";
		asset.credit   = "A photographer";
		document.assets.push_back(asset);
		return document;
	}
} // namespace

TEST_CASE("the media editor lists what the manifest holds", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-list"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("logo.site") != std::string::npos);
	CHECK(html.find("The team logo") != std::string::npos);
}

TEST_CASE("saving an asset's alt text writes the manifest and rescans it", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-save"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "asset-alt-logo.site", "A better description of the team logo");
	click(*widget, "asset-save-logo.site");

	// Through the file, not around it. The manifest stays authoritative; the
	// database is derived from it by the rescan the writer performs.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].alt_text == "A better description of the team logo");
	CHECK(fixture.media.find_asset("logo.site").value().alt_text == "A better description of the team logo");
}

TEST_CASE("an asset cannot be saved with empty alt text", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-alt-required"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "asset-alt-logo.site", "   ");
	click(*widget, "asset-save-logo.site");

	// Refused at the form, so the accessibility gate is never the thing that
	// discovers the problem — and the manifest never reaches a state where a
	// single bad entry disables reconciliation for every category.
	CHECK_FALSE(text_of(*widget, "asset-alt-error-logo.site").empty());
	CHECK(fixture.manifest.load().document.assets[0].alt_text == "The team logo");
}

TEST_CASE("deleting an asset removes it from the manifest and from the store", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete"};
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	// A gallery entry naming the asset that is about to be deleted, so the
	// case also pins rule 5: a media item pointing at a deleted asset is the
	// one shape validate_manifest accepts and media_db::load_album then
	// renders as a gap, so the item has to go with the asset, not be left
	// dangling.
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);
	REQUIRE(fixture.media.find_asset("logo.site").has_value());

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "asset-delete-logo.site");

	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.document.assets.empty());
	// The deleted asset's gallery entries must be gone too, not left
	// dangling with no asset behind them.
	CHECK(reloaded.document.media_items.empty());
	// Pruned by the rescan, which is how a takedown takes effect without a
	// restart.
	CHECK_FALSE(fixture.media.find_asset("logo.site").has_value());
	CHECK(fixture.media.load_album("2025").empty());
}

TEST_CASE("a media item is edited and removed through the same file", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-items"};
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo.site", "At the state championship");
	click(*widget, "item-save-logo.site");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.media_items[0].caption == "At the state championship");
}

TEST_CASE("the editor says so when the manifest on disk is already broken", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-broken"};
	{
		std::ofstream out{fixture.media_root / "manifest.json"};
		out << "{ not json at all";
	}

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// The screen a coach opens to find out what is wrong has to render
	// something rather than an empty list that reads as "the store is empty".
	// A broken manifest means reconciliation is disabled for every category —
	// a takedown processed in this state did not apply.
	CHECK(html.find("could not be read") != std::string::npos);
}

// ── Added beyond the brief's list ───────────────────────────────────────
//
// THE CONTRACT THAT MATTERS MOST: a screen that renders only assets and
// media items must still send the WHOLE manifest document back to save().
// manifest_writer::save() has no merge step — reconciliation prunes
// anything absent from the document handed to it — so a save built from
// this screen's own fields alone would silently delete every staff member
// and every alumnus. Verified as vacuous during review: see the report for
// the mutation that makes this fail.
TEST_CASE("editing an asset does not touch staff or alumni entries", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-preserves-people"};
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
	REQUIRE(fixture.media.load_staff(false).size() == 1);
	REQUIRE(fixture.media.load_alumni(false).size() == 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "asset-alt-logo.site", "A better description of the team logo");
	click(*widget, "asset-save-logo.site");

	// Through the file: both entries must still be there, not merely absent
	// from an error somewhere.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	REQUIRE(reloaded.document.alumni.size() == 1);
	CHECK(reloaded.document.staff[0].name == "A Coach");
	CHECK(reloaded.document.alumni[0].name == "A Graduate");
	// And derived back into the database by the same rescan that would have
	// pruned them had the document sent to save() been assets-only.
	CHECK(fixture.media.load_staff(false).size() == 1);
	CHECK(fixture.media.load_alumni(false).size() == 1);
}

// A save that loses the race against a hand-edit (or another coach's tab)
// must be refused, not treated as though it landed. apply() reloads the
// manifest immediately before saving specifically so a screen holding a
// stale document is never the reason a save is refused — which means the
// only way to make manifest_writer::save() actually return a conflict is a
// real race between that reload and the write, which this drives with a
// background thread that never stops rewriting the file while the save is
// in flight.
TEST_CASE("a save that loses the race against a concurrent edit is not treated as a success", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-race"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// Two different but both-valid manifest bodies to alternate between.
	// Swapped in with a rename rather than a truncating overwrite: a
	// concurrent load() reading a half-written truncate would see a torn,
	// unparseable file and be caught by apply()'s FIRST guard clause
	// (loaded.errors) — a real bug worth having a test for, but a different
	// code path from the one this test exists to pin. rename() is atomic on
	// the same filesystem, so every read sees one complete variant or the
	// other, and the only way a refusal can happen is manifest_writer::save()
	// noticing its own fresh re-read no longer matches what apply() read a
	// moment before.
	auto variant_b             = with_one_asset();
	variant_b.assets[0].credit = "Changed by someone else";
	const auto text_a          = media::serialise_manifest(with_one_asset());
	const auto text_b          = media::serialise_manifest(variant_b);
	const auto manifest_path   = fixture.media_root / "manifest.json";

	std::atomic<bool> stop{false};
	std::thread        hammer{[&]
	{
		bool        toggle  = false;
		long long   counter = 0;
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

	// The window apply() opens between its own reload and its save() call is
	// a handful of file reads wide, so a single click is not guaranteed to
	// land inside it — the hammer thread above wins the great majority of
	// individual attempts, but not all. Retrying up to this many times
	// against a hammer that never stops makes the odds of never once
	// catching the race astronomically small without pinning the test to a
	// fixed sleep, which is exactly the kind of timing assumption that goes
	// stale on a slower machine.
	bool refused = false;
	for(int attempt = 0; attempt < 100 && !refused; ++attempt)
	{
		type_into(*widget, "asset-alt-logo.site", "Attempted through a race");
		click(*widget, "asset-save-logo.site");
		refused = !text_of(*widget, "media-editor-summary").empty();
	}

	stop.store(true);
	hammer.join();

	REQUIRE(refused);

	// Whichever refusal fired, the attempted edit did not land on THAT
	// click: what is on disk is either the racer's content or the original,
	// never the value typed through this screen.
	const auto reloaded = fixture.manifest.load();
	if(reloaded.errors.empty())
	{
		REQUIRE(reloaded.document.assets.size() == 1);
		CHECK(reloaded.document.assets[0].alt_text != "Attempted through a race");
	}
}
