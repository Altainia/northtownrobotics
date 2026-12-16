#pragma once

#include "auth/capability.hpp"

namespace ui
{
	// What northtown_app::live_tick does with a tick (spec
	// 2026-12-15-dynamic-updates-design.md, "The tick"), decided once the
	// sign-in has been re-checked (admin::refresh_actor), against whom and
	// what the member area was last drawn for.
	enum class live_tick_step
	{
		// The tab was not signed in: a late tick from a page since signed
		// out. Nothing to update.
		ignore,
		// The re-check ended the sign-in: end_sign_in has already moved the
		// tab to /members and retired the screen. Nothing app-level follows.
		signed_out,
		// Still signed in, but not as drawn (a coach demoted, a grant given
		// or taken): handle_path for the same path, as a navigation, so the
		// member area and the screen are drawn again under the route's own
		// access check.
		navigate,
		// Nothing changed about the viewer: the header and the current
		// screen update in place.
		update,
	};

	struct live_tick_facts
	{
		bool                 was_signed_in{false};
		bool                 still_signed_in{false};
		long long            drawn_user{0};
		auth::capability_set drawn_capabilities{0};
		long long            user_now{0};
		auth::capability_set capabilities_now{0};
	};

	constexpr live_tick_step live_tick_step_for(const live_tick_facts& facts)
	{
		if(!facts.was_signed_in)
		{
			return live_tick_step::ignore;
		}
		if(!facts.still_signed_in)
		{
			return live_tick_step::signed_out;
		}
		if(facts.user_now != facts.drawn_user || facts.capabilities_now != facts.drawn_capabilities)
		{
			return live_tick_step::navigate;
		}
		return live_tick_step::update;
	}
} // namespace ui
