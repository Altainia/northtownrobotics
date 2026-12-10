#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "content/section_types.hpp"

TEST_CASE("every declared type has a non-empty id and label")
{
	// The label is what the editor's type picker shows. An empty one renders
	// a blank option, which is unpickable and invisible in a diff.
	for(const auto& info: content::section_types)
	{
		INFO("type id: " << info.id);
		CHECK_FALSE(info.id.empty());
		CHECK_FALSE(info.label.empty());
	}
}

TEST_CASE("type ids are unique")
{
	std::set<std::string> seen;
	for(const auto& info: content::section_types)
	{
		INFO("type id: " << info.id);
		CHECK(seen.insert(std::string{info.id}).second);
	}
}

TEST_CASE("authored types carry a body; data-driven types do not")
{
	// hero, text, cards and gallery are authored copy. The rest render from
	// their own tables and have nothing in Section.body to edit — showing a
	// body field for them would invite a coach to type text that never
	// appears anywhere.
	for(const auto* const id: {"hero", "text", "cards", "gallery"})
	{
		const auto* const info = content::find_section_type(id);
		REQUIRE(info != nullptr);
		INFO("type id: " << id);
		CHECK(content::uses_field(*info, content::section_field::body));
	}

	for(const auto* const id:
	    {"schedule", "upcoming", "alumni", "staff", "sponsors", "contact_form", "members_gate"})
	{
		const auto* const info = content::find_section_type(id);
		REQUIRE(info != nullptr);
		INFO("type id: " << id);
		CHECK_FALSE(content::uses_field(*info, content::section_field::body));
		CHECK_FALSE(content::uses_field(*info, content::section_field::asset_key));
	}
}

TEST_CASE("every type uses the heading field")
{
	// Every renderer in section_renderers.cpp emits section.heading when it
	// is non-empty, including the data-driven ones. A type that dropped the
	// heading field from the editor would make an existing heading
	// uneditable but still rendered.
	for(const auto& info: content::section_types)
	{
		INFO("type id: " << info.id);
		CHECK(content::uses_field(info, content::section_field::heading));
	}
}

TEST_CASE("gallery labels its asset_key column as an album")
{
	// The one column overload in the model. render_gallery passes
	// section.asset_key to media_db::load_album — it names an ALBUM, not an
	// asset. An editor labelling it "Asset key" would be actively
	// misleading, and a coach typing a real asset key into it gets an empty
	// gallery with no error at all.
	const auto* const gallery = content::find_section_type("gallery");
	REQUIRE(gallery != nullptr);
	CHECK(content::uses_field(*gallery, content::section_field::asset_key));
	CHECK(gallery->asset_key_label == "Album");
	CHECK_FALSE(gallery->asset_key_help.empty());

	// hero and text use the same column for what it says on the tin.
	const auto* const hero = content::find_section_type("hero");
	REQUIRE(hero != nullptr);
	CHECK(hero->asset_key_label == "Asset key");
}

TEST_CASE("an unknown type id resolves to nothing")
{
	CHECK(content::find_section_type("not_a_type") == nullptr);
	CHECK(content::find_section_type("") == nullptr);
}

TEST_CASE("the sponsor tier list is non-empty and unique")
{
	// sponsors_section.cpp renders exactly these, in this order, and a
	// Sponsor whose tier does not match one of them renders nowhere at all.
	// The editor offers a picker over this list so an unrenderable tier
	// cannot be typed.
	std::set<std::string> seen;
	for(const auto tier: content::sponsor_tiers)
	{
		INFO("tier: " << tier);
		CHECK_FALSE(tier.empty());
		CHECK(seen.insert(std::string{tier}).second);
	}
	CHECK(content::sponsor_tiers.size() == 3);
}
