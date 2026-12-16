#pragma once


namespace ui
{
	// What northtown_app::live_tick does with a tick (spec
	// 2026-12-15-dynamic-updates-design.md, "The tick"), decided once the
	// sign-in has been re-checked (admin::refresh_actor), against whom the
	// page was drawn for and what its route and member area answered then.
	enum class live_tick_step
	{
		// The tab was not signed in: a late tick from a page since signed
		// out. Nothing to update.
		ignore,
		// The re-check ended the sign-in: end_sign_in has already moved the
		// tab to /members and retired the screen. Nothing app-level follows.
		signed_out,
		// Still signed in, but the route's own answer for this path changed
		// (ui::route_verdict_for: a coach demoted on Accounts, the board
		// taken away) or it is someone else: handle_path for the same path,
		// as a navigation, so nothing they may no longer read stays drawn.
		navigate,
		// The route's answer is the same but the member area's links are not
		// (ui::member_area_shape_of: drafting given adds Admin): only the
		// member area is rebuilt, with its own focus rule; the content stays.
		rebuild_member_area,
		// Nothing either draws changed (a name grant toggled, say): the
		// header and the current screen update in place.
		update,
	};

	struct live_tick_facts
	{
		bool      was_signed_in{false};
		bool      still_signed_in{false};
		long long drawn_user{0};
		long long user_now{0};
		// route_verdict_for(path) as drawn differs from now.
		bool route_changed{false};
		// member_area_shape_of as the member area was built differs from now.
		bool member_area_changed{false};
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
		if(facts.user_now != facts.drawn_user || facts.route_changed)
		{
			return live_tick_step::navigate;
		}
		if(facts.member_area_changed)
		{
			return live_tick_step::rebuild_member_area;
		}
		return live_tick_step::update;
	}
} // namespace ui
