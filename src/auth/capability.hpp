#pragma once

#include <cstdint>

namespace auth
{
	// A capability is a thing the code checks for. Roles are what a person is;
	// capabilities are what the code asks about. Nothing outside role.hpp maps
	// between them, so adding a capability in sub-project 3 or 4 means editing
	// capabilities_for() and nothing else.
	enum class capability : std::uint32_t
	{
		manage_users    = 1U << 0,
		// Editing the site's content: pages, sections, robots, sponsors,
		// events, the media manifest, and the contact inbox.
		//
		// One capability rather than the four an earlier draft split it
		// into (edit/publish/media/inbox). Exactly two roles hold it and
		// they hold all of it identically, so a split would document a
		// distinction no test could exercise. Splitting later is one edit
		// to capabilities_for().
		administer_site = 1U << 1,
	};

	using capability_set = std::uint32_t;

	constexpr capability_set to_set(capability c)
	{
		return static_cast<capability_set>(c);
	}

	constexpr bool can(capability_set held, capability wanted)
	{
		return (held & to_set(wanted)) != 0;
	}
} // namespace auth
