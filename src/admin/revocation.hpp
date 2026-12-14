#pragma once

#include <functional>
#include <string>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"

namespace admin
{
	// The check every irreversible admin write runs immediately before it
	// acts.
	//
	// It exists because authority on this site is decided in the widgets:
	// content_db and task_db hold no capability knowledge at all, by design
	// (permission for the board lives in tasks::permissions, and the content
	// store has never had an actor parameter). auth::user_db is the one layer
	// that re-reads an actor's row at call time — change_role, remove_user,
	// create_user, mint_claim_token, list_users and list_users_with_capability
	// all do — and the screens below it had no equivalent, so a coach demoted
	// by another administrator kept every delete control on every already-
	// rendered screen until their tab was reloaded.
	//
	// northtown_app::handle_path refreshing on every internal navigation is
	// what makes that window small. This is what makes it closed for the
	// writes that cannot be taken back.
	//
	// Header-only and inline for the reason editor_widgets.hpp gives: it is a
	// few lines, the top-level CMakeLists globs src/*.cpp, and a new
	// translation unit would have to be added to nine test executables to buy
	// nothing.

	enum class actor_state
	{
		// The row was re-read. `session` now carries the authority it grants,
		// which the caller must still test against its own capability — this
		// function deliberately does not know what the caller is guarding.
		present,
		// There is no account behind this session any more, and it has been
		// signed out here rather than left in place. NOT a refusal: a refusal
		// implies somebody to refuse, and everything else the session still
		// believed it could do was equally unbacked.
		signed_out,
	};

	// Re-reads the actor's row and, if there is no longer one, ends the
	// session in place.
	//
	// `on_signed_out` is render_context's callback: the application deletes
	// the stored session-token row and clears the browser's cookie, so a
	// copied cookie stops working here rather than at expiry. Cleared
	// afterwards rather than before, so a callback that throws cannot leave a
	// session that looks signed out but still has a live token behind it.
	//
	// A session that was never signed in reports `signed_out` too, and quite
	// correctly — but without invoking the callback, because nothing was
	// signed in to end. In production no admin screen is reachable that way
	// (routing gates /admin on administer_site); a caller must still handle
	// the answer rather than assume it.
	inline actor_state refresh_actor(auth::user_db& users, auth::session_data& session,
	                                 const std::function<void()>& on_signed_out)
	{
		switch(users.refresh_session(session))
		{
		case auth::refresh_result::refreshed:
		{
			return actor_state::present;
		}
		case auth::refresh_result::account_gone:
		case auth::refresh_result::sign_in_ended:
		{
			if(on_signed_out)
			{
				on_signed_out();
			}
			auth::clear_sign_in(session);
			return actor_state::signed_out;
		}
		case auth::refresh_result::not_signed_in:
		{
			break;
		}
		}
		return actor_state::signed_out;
	}

	// Why refresh_actor signed `session` out, for its on_signed_out callback,
	// which runs while `session` still holds the account: asked again of
	// refresh_session, on a copy, so `session` is untouched and the answer is
	// the one refresh_session gives rather than a guess from the account row
	// (an unparseable role leaves the row there and is account_gone). Only
	// sign_in_ended is the sign-in ending; anything else -- the account gone
	// or unreadable, or no sign-out at all -- is treated as account_gone,
	// which keeps nothing: no cookie, no page to return to.
	enum class sign_out_cause
	{
		sign_in_ended,
		account_gone,
	};

	inline sign_out_cause cause_of_sign_out(auth::user_db& users, const auth::session_data& session)
	{
		auto copy = session;
		return users.refresh_session(copy) == auth::refresh_result::sign_in_ended ? sign_out_cause::sign_in_ended
		                                                                          : sign_out_cause::account_gone;
	}

	// What a screen says when the re-read finds the account gone. One
	// sentence for every screen: a coach who meets this on a page and again
	// on the media screen should read the same thing, and "you have been
	// signed out" is the part that explains why the controls have all just
	// disappeared.
	inline std::string signed_out_message(const std::string& what_did_not_happen)
	{
		return "Nothing was " + what_did_not_happen + ": this account no longer exists, so you have been signed out.";
	}

	// And what it says when the account is still there but may no longer do
	// this.
	//
	// "You are no longer permitted to <x>" is the sentence the task board
	// already uses for exactly this refusal (task_editor.cpp,
	// settings_view.cpp, board_view.cpp), so it is reused rather than
	// reworded. The second sentence is the part those screens do not need and
	// this one does: a board refuses a stale write against a row somebody
	// else moved, where this refuses against the reader's own authority
	// changing underneath them, and without saying so the screen simply reads
	// as broken — it offered this control a moment ago and it is still on the
	// page.
	inline std::string access_changed_message(const std::string& what_did_not_happen,
	                                          const std::string& permission_phrase)
	{
		return "Nothing was " + what_did_not_happen + ": you are no longer permitted to " + permission_phrase +
		       ". Your access changed while this screen was open.";
	}

	// Whether the session may edit this site's content, right now. One
	// spelling for the four editors, so a fifth screen cannot quietly test a
	// different capability for the same act.
	inline bool may_edit_content(const auth::session_data& session)
	{
		return auth::can(session.capabilities, auth::capability::administer_site);
	}

	// The capability half of that guard, for a write whose sign-in re-check
	// has already run: a save, a create, a publish toggle, a revert, an
	// export. refresh_actor answering `present` only says there is still an
	// account behind the tab; a coach demoted to student while the editor
	// was open is still `present`, and without this the write went ahead on
	// the authority the screen was rendered with. EMPTY means go ahead, for
	// the same one-`if` reason content_delete_refusal gives.
	//
	//     if(refresh_actor(...) == actor_state::signed_out) { return; }
	//     if(const auto refusal = content_write_refusal(session, "saved"); !refusal.empty())
	//     {
	//         report(refusal);
	//         return;
	//     }
	inline std::string content_write_refusal(const auth::session_data& session,
	                                         const std::string&        what_did_not_happen)
	{
		if(may_edit_content(session))
		{
			return {};
		}
		return access_changed_message(what_did_not_happen, "edit this site's content");
	}

	// Whether the session may export the site's text: the Admin role alone,
	// not every account holding administer_site (a coach does too). Read from
	// the session as refresh_actor last wrote it, so the press tests the role
	// the account holds now.
	inline bool may_export_content(const auth::session_data& session)
	{
		return session.logged_in && session.user_role == auth::role::admin && may_edit_content(session);
	}

	// The whole guard for a content deletion, in the shape all five delete
	// handlers need: re-read the actor, test administer_site against what the
	// re-read wrote, and hand back the sentence to report if the answer is
	// no.
	//
	// EMPTY means the delete may go ahead. A bool plus an out-parameter would
	// carry the same information; empty-means-yes keeps every call site to
	// one `if` at the very top of its handler, which is what makes a handler
	// that FORGOT the guard visible on sight rather than only under a test.
	// `what_did_not_happen` is the verb the SCREEN uses for its own act —
	// "deleted" for a page or a submission, "removed" for a person on the
	// media screen, which is the word every other message on that screen
	// already uses. The capability is the same one in every case:
	// administer_site covers pages, robots, sponsors, events, the media
	// manifest AND the contact inbox (see capability.hpp), which is exactly
	// why it is not split per screen here.
	inline std::string content_delete_refusal(auth::user_db& users, auth::session_data& session,
	                                          const std::function<void()>& on_signed_out,
	                                          const std::string&           what_did_not_happen = "deleted")
	{
		const auto actor = refresh_actor(users, session, on_signed_out);
		if(may_edit_content(session))
		{
			return {};
		}
		return actor == actor_state::signed_out
		         ? signed_out_message(what_did_not_happen)
		         : access_changed_message(what_did_not_happen, "edit this site's content");
	}

	// The three write guards of the drafts feature, each in the shape of
	// content_write_refusal: EMPTY means go ahead. A drafter's saves test
	// draft_write_refusal, publishing and unpublishing test publish_refusal,
	// and a photo upload tests upload_refusal. content_write_refusal is
	// unchanged for the editors that stay with administer_site.
	inline std::string draft_write_refusal(const auth::session_data& session, const std::string& what_did_not_happen)
	{
		if(auth::can(session.capabilities, auth::capability::draft_content) ||
		   auth::can(session.capabilities, auth::capability::administer_site))
		{
			return {};
		}
		return access_changed_message(what_did_not_happen, "draft changes to this site's content");
	}

	inline std::string publish_refusal(const auth::session_data& session, const std::string& what_did_not_happen)
	{
		if(auth::can(session.capabilities, auth::capability::administer_site))
		{
			return {};
		}
		return access_changed_message(what_did_not_happen, "publish this site's content");
	}

	inline std::string upload_refusal(const auth::session_data& session, const std::string& what_did_not_happen)
	{
		if(auth::can(session.capabilities, auth::capability::upload_photos) ||
		   auth::can(session.capabilities, auth::capability::draft_content) ||
		   auth::can(session.capabilities, auth::capability::administer_site))
		{
			return {};
		}
		return access_changed_message(what_did_not_happen, "upload photos");
	}
} // namespace admin
