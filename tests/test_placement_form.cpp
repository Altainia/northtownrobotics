#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/Test/WTestEnvironment.h>

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <regex>
#include <string>
#include <vector>

#include "admin/placed_image_field.hpp"
#include "admin/placement_form.hpp"
#include "widgets/form_switch.hpp"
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
	Wt::WContainerWidget            album;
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

// "Decorative only" first (test-drive feedback, spec section 3): the box, its
// hint, then Alt text and its hint, all that ticking it hides; Credit after,
// outside that group, so ticking the box moves nothing below it. The ids are
// unchanged. The picker's placement step asks in the same order.
namespace
{
	// Where each id first appears in the rendered markup, npos when absent.
	std::size_t at(const std::string& html, const std::string& id)
	{
		return html.find("id=\"" + id + "\"");
	}

	bool inside_class(Wt::WWidget* widget, const std::string& style_class)
	{
		for(auto* w = widget; w != nullptr; w = w->parent())
		{
			if(w->hasStyleClass(style_class))
			{
				return true;
			}
		}
		return false;
	}

	// A form whose Decorative box is first, labelled "Decorative only", with
	// its hint named by the box, before Alt text and its hint; Credit after
	// and outside the group Decorative hides.
	void check_decorative_first(Wt::WContainerWidget& root, const std::string& prefix, const std::string& alt_hint)
	{
		auto* const box = find_by_id<Wt::WCheckBox>(root, prefix + "-decorative");
		REQUIRE(box != nullptr);
		CHECK(dynamic_cast<ui::form_switch*>(box) != nullptr);
		CHECK(text_of(root, prefix + "-decorative-hint") == "Screen readers skip this image here.");
		CHECK(box->attributeValue("aria-describedby").toUTF8() ==
		      prefix + "-decorative-hint " + prefix + "-decorative-help-text");

		// The id, and so aria-describedby, on the <input> itself: a WCheckBox
		// given text renders as a <label> carrying both, which names the hint
		// from an element no screen reader reads it from. Its label is a
		// <label for> beside it.
		const auto html = render(root);
		CHECK(std::regex_search(html, std::regex{"<input[^>]*id=\"" + prefix + "-decorative\""}));
		CHECK(
		  std::regex_search(html, std::regex{"<input[^>]*aria-describedby=\"" + prefix + "-decorative-hint[ \"]"}));
		CHECK(std::regex_search(
		  html, std::regex{"<label[^>]*for=\"" + prefix + "-decorative\"[^>]*>(<span[^>]*>)?Decorative only<"}));
		REQUIRE(at(html, prefix + "-decorative") != std::string::npos);
		REQUIRE(at(html, prefix + "-alt") != std::string::npos);
		REQUIRE(at(html, prefix + "-credit") != std::string::npos);
		CHECK(at(html, prefix + "-decorative") < at(html, prefix + "-decorative-hint"));
		CHECK(at(html, prefix + "-decorative-hint") < at(html, prefix + "-alt"));
		CHECK(at(html, prefix + "-alt") < at(html, alt_hint));
		CHECK(at(html, alt_hint) < at(html, prefix + "-credit"));

		CHECK(inside_class(find_by_id<Wt::WWidget>(root, prefix + "-alt"), "place-alt-part"));
		CHECK(inside_class(find_by_id<Wt::WWidget>(root, alt_hint), "place-alt-part"));
		CHECK_FALSE(inside_class(find_by_id<Wt::WWidget>(root, prefix + "-credit"), "place-alt-part"));
		CHECK_FALSE(inside_class(box, "place-alt-part"));
	}
} // namespace

TEST_CASE("a place's fields ask Decorative only first, then Alt text, then Credit outside it", "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;

	const auto fields = admin::add_place_fields(&root, "section-4");
	CHECK(fields.box->id() == "section-4-placement");
	check_decorative_first(root, "section-4", "section-4-alt-hint");
}

TEST_CASE("the picker's placement step asks Decorative only first too", "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;

	admin::add_placement_form(&root, listed(), false, {}, [](admin::placement) {});
	check_decorative_first(root, "placement", "placement-alt-help");
}

// Without scripts every field shows, so Alt text can hold words under a
// ticked box. This checks get() alone, over the fields' values as set here
// (not a posted form): with Decorative ticked it answers decorative, without
// the typed Alt text, keeping the credit.
TEST_CASE("place_fields' get() with Decorative ticked drops the typed Alt text and keeps the credit",
          "[placement]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	Wt::WContainerWidget root;

	const auto fields = admin::add_place_fields(&root, "robot-hero");
	type_into(root, "robot-hero-alt", "Typed before the box was ticked");
	type_into(root, "robot-hero-credit", "Photo: Ava");
	fields.decorative->setChecked(true);
	const auto words = fields.get();
	CHECK(words.decorative);
	CHECK(words.alt_text.empty());
	CHECK(words.credit == "Photo: Ava");
	CHECK(words.described());
}

TEST_CASE("place fields carry help everywhere", "[placement]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;

	admin::add_place_fields(&root, "p");
	for(const auto* id: {"p-decorative", "p-alt", "p-credit"})
	{
		INFO(id);
		CHECK(find_by_id<Wt::WPushButton>(root, std::string{id} + "-help-button") != nullptr);
	}
	CHECK(text_of(root, "p-alt-help-text") ==
	      "What a blind visitor's screen reader says in place of the image. Write what a sighted visitor gets from "
	      "seeing it: who or what is in it and why it's here, in a sentence or two. Don't start with \"Image of\".");
	CHECK(text_of(root, "p-decorative-help-text") ==
	      "Tick this when the image is only decoration and tells a visitor nothing (a pattern, a divider). Screen "
	      "readers then skip it.");
	CHECK(text_of(root, "p-credit-help-text") == "Who took or made the image, shown with it on the page. Optional.");
}
