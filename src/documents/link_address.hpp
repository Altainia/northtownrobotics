#pragma once

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "links.hpp"

// The address a team-document link goes to. One rule for the form, the
// store and the page: a web address (links::website_from, so a bare domain
// gets https://), with no space or control character, at most
// link_address_max bytes. No Wt.
namespace documents
{
	inline constexpr std::size_t link_address_max = 2000;

	enum class address_refusal
	{
		blank,
		not_web,
		too_long
	};

	inline std::expected<std::string, address_refusal> link_address_from(std::string_view typed)
	{
		const auto completed = links::website_from(typed);
		if(!completed)
		{
			return std::unexpected{address_refusal::not_web};
		}
		if(completed->empty())
		{
			return std::unexpected{address_refusal::blank};
		}
		if(links::has_control_or_space(*completed))
		{
			return std::unexpected{address_refusal::not_web};
		}
		if(completed->size() > link_address_max)
		{
			return std::unexpected{address_refusal::too_long};
		}
		return *completed;
	}

	// Whether `url` is already a link address in its stored form: what the
	// store accepts and the only address /documents draws as an href.
	inline bool is_stored_address(std::string_view url)
	{
		const auto stored = link_address_from(url);
		return stored.has_value() && *stored == url;
	}

	inline std::string_view address_sentence(address_refusal r)
	{
		switch(r)
		{
		case address_refusal::blank:
			return "Enter the link's address.";
		case address_refusal::not_web:
			return "Enter a web address, such as https://www.firstinspires.org.";
		case address_refusal::too_long:
			return "An address can be at most 2,000 characters.";
		}
		return {};
	}
} // namespace documents
