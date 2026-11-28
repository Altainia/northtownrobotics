#pragma once

#include <functional>
#include <optional>

#include "admin/revocation.hpp"
#include "auth/capability.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "widgets/render_context.hpp"

namespace ui
{
	// The re-check a press runs before it acts: the task board's screens, the
	// bell, the attendance table's sort and My account's card saves (the
	// change-password spec, goal 4). The admin and attendance editors call
	// admin::refresh_actor directly; this is the same call, for a screen that
	// wants an answer it can test with permissions_for.
	//
	// The capabilities the account holds NOW when the sign-in is still live,
	// or nullopt when it has ended or the account is gone. On nullopt the
	// application has already moved the tab to /members (on_signed_out is
	// northtown_app::end_sign_in), so the call site is always:
	//
	//     const auto held = m_check();
	//     if(!held)
	//     {
	//         return;
	//     }
	//
	// first, and nothing after that return: the screen has been retired, and
	// an app-level call from it (a title, focus by id, an internal path, the
	// bell) would still reach the response.
	//
	// A std::function so a test can hand a screen a check that answers what
	// the test needs without a sign-in behind it.
	using actor_check = std::function<std::optional<auth::capability_set>()>;

	// Captures the long-lived objects, never a render_context: that is a
	// stack local that dies when the render returns.
	inline actor_check make_actor_check(auth::user_db& users, auth::session_data& session,
	                                    std::function<void()> on_signed_out)
	{
		return [users = &users, session = &session,
		        on_signed_out = std::move(on_signed_out)]() -> std::optional<auth::capability_set> {
			// Copied onto the stack before the re-read: on_signed_out
			// rebuilds the page, and may destroy the widget holding this
			// check (the bell is rebuilt with the member area), and with it
			// this closure's captures.
			auto* const       u          = users;
			auto* const       s          = session;
			const auto        signed_out = on_signed_out;
			if(admin::refresh_actor(*u, *s, signed_out) != admin::actor_state::present)
			{
				return std::nullopt;
			}
			return s->capabilities;
		};
	}

	inline actor_check make_actor_check(const render_context& ctx)
	{
		return make_actor_check(ctx.users, ctx.session, ctx.on_signed_out);
	}
} // namespace ui
