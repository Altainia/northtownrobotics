#pragma once

#include <catch2/catch_test_macros.hpp>
#include <regex>
#include <string>

// Whether `html` holds the Markdown toolbar ui::md_editor gives the field
// whose editor ids start `prefix`: an element in role=toolbar, controlling
// the field, with the eight buttons in it and no other. For the editors'
// tests ("each listed field has a toolbar"), so each states it the same way.
namespace test_support
{
	inline void check_md_toolbar(const std::string& html, const std::string& prefix, const std::string& field_id)
	{
		INFO("toolbar " << prefix);
		const std::regex opening{"<div[^>]*id=\"" + prefix + "-toolbar\"[^>]*>"};
		std::smatch      found;
		REQUIRE(std::regex_search(html, found, opening));
		const auto tag = found.str();
		CHECK(tag.find(R"(role="toolbar")") != std::string::npos);
		CHECK(tag.find("aria-controls=\"" + field_id + "\"") != std::string::npos);

		// The toolbar's own markup: up to the field it sits above.
		const auto start = static_cast<std::size_t>(found.position());
		const auto end   = html.find("id=\"" + field_id + "\"", start);
		REQUIRE(end != std::string::npos);
		const auto  bar     = html.substr(start, end - start);
		std::size_t buttons = 0;
		for(auto at = bar.find("data-md-action="); at != std::string::npos; at = bar.find("data-md-action=", at + 1))
		{
			++buttons;
		}
		CHECK(buttons == 8);
		for(const auto* id: {"bold", "italic", "link", "heading", "bullets", "numbers", "quote", "code"})
		{
			CHECK(bar.find("id=\"" + prefix + "-" + id + "\"") != std::string::npos);
		}
	}
} // namespace test_support
