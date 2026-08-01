#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "media/media_scanner.hpp"
#include "widgets/asset_image.hpp"

namespace
{
	std::filesystem::path make_media_dir()
	{
		const auto dir = std::filesystem::temp_directory_path() / "ntr-asset-image";
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir / "img");

		std::ofstream{dir / "img" / "logo.png"} << "fake-png";
		std::ofstream{dir / "manifest.json"} << R"({
		  "assets": [{"key":"logo.site","file":"img/logo.png","alt":"Northtown Robotics logo","width":400,"height":120}]
		})";
		return dir;
	}
} // namespace

TEST_CASE("a known asset key resolves to a media URL with its alt text")
{
	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto image = resolve_image(db, "logo.site");
	REQUIRE(image.resolved);
	REQUIRE(image.src == "/asset/img/logo.png");
	REQUIRE(image.alt == "Northtown Robotics logo");
	REQUIRE(image.width == 400);
	REQUIRE(image.height == 120);
}

TEST_CASE("an unknown asset key resolves to a placeholder, never a throw")
{
	// One missing image must not take down a page.
	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto image = resolve_image(db, "logo.frc");
	REQUIRE_FALSE(image.resolved);
	REQUIRE(image.src.empty());
	// The placeholder still carries text, so the gap is announced rather than
	// silently invisible to a screen reader.
	REQUIRE_FALSE(image.alt.empty());
}

TEST_CASE("an empty asset key resolves to an unresolved image")
{
	media_db   db{":memory:"};
	const auto image = resolve_image(db, "");
	REQUIRE_FALSE(image.resolved);
}

// The tests above cover resolve_image, which is pure data. The two below cover
// make_asset_image, which builds the actual widget — and that is where the
// accessibility contract lives. Without these, the placeholder could stop
// announcing itself and nothing would notice.
//
// Wt widgets cannot be constructed outside an application context; doing so
// segfaults. Wt::Test::WTestEnvironment provides that context, which is what
// makes widget-level unit testing possible here at all.

TEST_CASE("a resolved key produces an <img> carrying the manifest's alt text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto  widget = make_asset_image(db, "logo.site");
	auto* const img    = dynamic_cast<Wt::WImage*>(widget.get());

	REQUIRE(img != nullptr);
	REQUIRE(img->alternateText().toUTF8() == "Northtown Robotics logo");
	// Explicit dimensions reserve layout space and prevent content shift.
	REQUIRE(img->attributeValue("width") == "400");
	REQUIRE(img->attributeValue("height") == "120");
	REQUIRE(img->attributeValue("loading") == "lazy");
}

TEST_CASE("an unresolved key produces a placeholder that announces itself")
{
	// A missing image must never be a silently invisible gap: a sighted user
	// sees a dashed box, and a screen reader user hears that an image is
	// missing rather than encountering nothing at all.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	media_db db{":memory:"};
	media::scan(db, make_media_dir());

	const auto  widget = make_asset_image(db, "logo.absent");
	auto* const box    = dynamic_cast<Wt::WContainerWidget*>(widget.get());

	REQUIRE(box != nullptr);
	// Not a bare <img> with a broken src.
	REQUIRE(dynamic_cast<Wt::WImage*>(widget.get()) == nullptr);

	REQUIRE(box->attributeValue("role") == "img");
	REQUIRE_FALSE(box->attributeValue("aria-label").empty());
	// And the same text is present as a child for assistive technology.
	REQUIRE(box->count() == 1);
}
