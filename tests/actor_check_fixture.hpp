#pragma once

#include <optional>

#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "widgets/actor_check.hpp"

// What a screen's re-check answers in a unit test, without a sign-in behind
// it. Production builds every check with ui::make_actor_check; these stand in
// for the two answers it can give.
namespace
{
	// The sign-in is live and the account holds `held`.
	[[maybe_unused]] ui::actor_check fixed_actor(auth::capability_set held)
	{
		return [held] { return std::optional<auth::capability_set>{held}; };
	}

	// A live sign-in, for a screen that asks the check only whether to go
	// on and never what the account may do.
	[[maybe_unused]] ui::actor_check live_actor()
	{
		return fixed_actor(auth::capabilities_for(auth::role::coach));
	}

	// The sign-in has ended (or the account is gone): every press must stop.
	[[maybe_unused]] ui::actor_check signed_out_actor()
	{
		return [] { return std::optional<auth::capability_set>{}; };
	}
} // namespace
