#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/Test/WTestEnvironment.h>

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <vector>

#include "admin/placement_form.hpp"
#include "admin_test_fixture.hpp"

// The placement step (admin/placement_form.hpp): the questions asked after an
// image is chosen for a place — alt text as used here, credit, a caption only
// for an album photo — and where else a listed image is shown.

namespace
{
	admin::placement listed(const std::string& where = "section:4")
	{
		return {.where = where, .key = "robot.tim.hero", .alt_text = "Tim lifting a cone", .from_tray = false};
	}

	admin::placement tray(const std::string& where = "section:new-1")
	{
		return {.where = where, .key = "photo.2026-12-01-1", .from_tray = true};
	}

	std::string value_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->valueText().toUTF8();
	}
} // namespace

TEST_CASE("a listed image's alt text is prefilled, credit is empty, and Done hands back the placement",
          "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;

	std::optional<admin::placement> got;
	admin::add_placement_form(&root, listed(), false, {}, [&got](admin::placement p) { got = std::move(p); });

	CHECK(value_of(root, "placement-alt") == "Tim lifting a cone");
	CHECK(value_of(root, "placement-credit").empty());

	type_into(root, "placement-credit", "Photo: Ava");
	type_into(root, "placement-alt", "Tim, our 2025 robot, lifting a cone");
	click(root, "placement-done");
	REQUIRE(got.has_value());
	CHECK(got->where == "section:4");
	CHECK(got->key == "robot.tim.hero");
	CHECK(got->alt_text == "Tim, our 2025 robot, lifting a cone");
	CHECK(got->credit == "Photo: Ava");
	CHECK(got->caption.empty());
	CHECK_FALSE(got->from_tray);
}

TEST_CASE("caption is asked only for an album placement", "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	{
		Wt::WContainerWidget root;
		admin::add_placement_form(&root, listed(), false, {}, [](admin::placement) {});
		CHECK(find_by_id<Wt::WWidget>(root, "placement-caption") == nullptr);
	}

	Wt::WContainerWidget            root;
	std::optional<admin::placement> got;
	admin::add_placement_form(&root, listed("album:2024"), true, {},
	                          [&got](admin::placement p) { got = std::move(p); });
	REQUIRE(find_by_id<Wt::WWidget>(root, "placement-caption") != nullptr);
	type_into(root, "placement-caption", "Kickoff, January");
	click(root, "placement-done");
	REQUIRE(got.has_value());
	CHECK(got->caption == "Kickoff, January");
}

TEST_CASE("every image needs alt text or Decorative before Done", "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;

	std::optional<admin::placement> got;
	admin::add_placement_form(&root, tray(), false, {}, [&got](admin::placement p) { got = std::move(p); });

	// Empty for a tray photo: it has no alt text anywhere yet.
	CHECK(value_of(root, "placement-alt").empty());
	click(root, "placement-done");
	CHECK_FALSE(got.has_value());
	CHECK(text_of(root, "placement-alt-error") == "Describe this image, or tick Decorative.");
	CHECK(find_by_id<Wt::WWidget>(root, "placement-alt")->attributeValue("aria-invalid") == "true");

	type_into(root, "placement-alt", "   ");
	click(root, "placement-done");
	CHECK_FALSE(got.has_value());

	type_into(root, "placement-alt", "Students at the library");
	click(root, "placement-done");
	REQUIRE(got.has_value());
	CHECK(got->from_tray);
	CHECK(got->alt_text == "Students at the library");
	CHECK_FALSE(got->decorative);

	// A listed image as much as a tray photo; an album's asks about a photo.
	// Decorative is the other answer, and holds no alt text.
	Wt::WContainerWidget album;
	std::optional<admin::placement> placed;
	admin::add_placement_form(&album, {.where = "album:2024", .key = "robot.tim.hero"}, true, {},
	                          [&placed](admin::placement p) { placed = std::move(p); });
	click(album, "placement-done");
	CHECK_FALSE(placed.has_value());
	CHECK(text_of(album, "placement-alt-error") == "Describe this photo, or tick Decorative.");
	type_into(album, "placement-alt", "Typed, then ticked");
	find_by_id<Wt::WCheckBox>(album, "placement-decorative")->setChecked(true);
	click(album, "placement-done");
	REQUIRE(placed.has_value());
	CHECK(placed->decorative);
	CHECK(placed->alt_text.empty());
}

TEST_CASE("a listed image names where else it is shown, and a tray photo says it is not on the site",
          "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	{
		Wt::WContainerWidget root;
		admin::add_placement_form(&root, listed(), false, {"Home", "FRC"}, [](admin::placement) {});
		CHECK(text_of(root, "placement-also-shown") == "Also shown on: Home, FRC");
		// Each of those keeps its own words: nothing here changes them.
		CHECK(render(root).find("everywhere this image is shown") == std::string::npos);
		CHECK(render(root).find("Describe what this image shows here.") != std::string::npos);
	}
	{
		Wt::WContainerWidget root;
		admin::add_placement_form(&root, listed(), false, {}, [](admin::placement) {});
		CHECK(find_by_id<Wt::WWidget>(root, "placement-also-shown") == nullptr);
	}
	{
		Wt::WContainerWidget root;
		admin::add_placement_form(&root, tray(), false, {}, [](admin::placement) {});
		CHECK(render(root).find("Not yet on the site") != std::string::npos);
	}
}

TEST_CASE("Back, when given, is beside Done and calls back", "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;

	bool back = false;
	admin::add_placement_form(&root, listed(), false, {}, [](admin::placement) {}, [&back] { back = true; });
	click(root, "placement-back");
	CHECK(back);
}
