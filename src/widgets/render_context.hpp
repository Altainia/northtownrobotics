#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "admin/notice_carrier.hpp"
#include "admin/revision_db.hpp"
#include "admin/draft_db.hpp"
#include "media/tray_db.hpp"
#include "auth/session_data.hpp"
#include "auth/tab_return.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "display/date_format.hpp"
#include "content/content_db.hpp"
#include "mail/mail_service.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"
#include "tasks/task_db.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/live_screen.hpp"

// Forward-declared, not included: src/tasks reaches this header through
// tasks_shell, and src/tasks never includes src/attendance.
namespace attendance
{
	class attendance_db;
}

namespace documents
{
	class document_db;
}

namespace auth
{
	class google_sign_in;
}

// Everything a section renderer might need, in one place.
//
// This exists because render_section() had six parameters and auth would have
// made it eight. Bundling them means a renderer that needs nothing new is
// untouched when a dependency is added, and sub-project 3 can add one without
// another signature change across every call site.
//
// Holds references: it is built on the stack by the page controller and lives
// only for the duration of the render.
//
// EVERY construction site uses DESIGNATED INITIALISERS (.member = value), and
// must keep doing so. Five of the members below are contact::rate_limiter&
// and several more share a type, so under plain positional aggregate
// initialisation a reordered or inserted member silently rebinds later
// references to the wrong object and still compiles — the rate limits would
// then protect the wrong things, with nothing to notice. That is not a
// hypothetical: swapping email_limiter and reset_limiter positionally
// compiled clean and passed all 918 tests. With designators both shapes of
// that mistake are compile errors ("designator order ... does not match
// declaration order", "uninitialized reference"), which is why the members
// below no longer carry individual "APPENDED, not inserted" warnings: the
// compiler enforces what those comments used to ask for.
//
// The three sites are northtown_app.cpp's make_render_context(),
// tests/admin_test_fixture.hpp, and tests/test_people_editor.cpp.
struct render_context
{
	content_db&            content;
	media_db&              media;
	contact_db&            contact_store;
	contact::rate_limiter& contact_limiter;
	auth::user_db&         users;
	// The viewer's session. Mutable because signing in and out through the
	// members gate updates it in place.
	auth::session_data& session;
	// Content history. Editors record a snapshot on every save; the history
	// screen reads it. Bundled here for the reason the struct exists —
	// sub-project 3 adds a dependency without another signature change
	// across every renderer.
	admin::revision_db& revisions;
	// The photo tray (drafts spec section 4): uploads not yet on the site.
	media::tray_db& tray;
	// Saved-but-unpublished versions of pages, robots, sponsors and events.
	admin::draft_db& drafts;
	// Sign-in attempts: two limiter instances, not one with two key
	// namespaces, because the two caps are not the same size. Per-IP is a
	// flood guard — this site's users are a school behind NAT, so one
	// address is the normal case for forty people, and a tight shared
	// budget would lock out classmates over routine typos. Per-username is
	// what actually stops password guessing, so it stays tight.
	contact::rate_limiter& login_ip_limiter;
	contact::rate_limiter& login_username_limiter;
	std::string            source_ip;

	// Called with the raw session token when a sign-in succeeds, so the
	// application can set the cookie. Widgets do not touch cookies themselves —
	// that keeps them constructible in a test without a live WApplication.
	std::function<void(const std::string& raw_session_token)> on_signed_in;

	// Called when a re-check finds this tab's sign-in has ended or its account
	// is gone (admin::refresh_actor's on_signed_out). The application ends the
	// session and moves the tab to /members with a notice, at once: the
	// screen that called it has been retired by the time this returns, so a
	// handler calls it (through refresh_actor) and then returns. See
	// northtown_app::end_sign_in.
	std::function<void()> on_signed_out;

	// The members gate's own Sign out button: ends this browser's sign-in,
	// clears the cookie, and leaves the visitor where they are.
	std::function<void()> sign_out;

	// The tier-2 store. media/manifest.json stays authoritative — media::scan
	// reconciles the database against it on every start, which is what makes a
	// takedown request actionable — so the editors write the file and let the
	// scan derive the database, never the other way round.
	media::manifest_writer& manifest;
	std::filesystem::path   media_dir;

	tasks::task_db& tasks_store;

	// The one process-wide mail::service — Task 5's members_section panel takes it (and the site
	// URL below) as its own reference member, exactly as it already does for
	// tasks_store, never by holding onto this struct itself: render_context
	// is a stack local that dies when the render returns, and capturing IT
	// into a widget member is what caused the use-after-return task_editor.hpp
	// documents. This field only exists so the section renderer that builds
	// that widget has something to copy the reference out of.
	mail::service& mail;
	// The same value main.cpp reads once from NORTHTOWN_SITE_URL for
	// mail::service itself — copied here, not re-read, so the confirmation
	// link members_section builds always names the same host mail::service
	// would use for any other outgoing message.
	std::string site_url;

	// The email panel's own budget, separate from the two sign-in limiters:
	// spending from THEIR budget on an address save meant ten typo'd saves
	// could exhaust a member's own sign-in attempts for the hour — see
	// members_section.cpp's save handler.
	contact::rate_limiter& email_limiter;

	// The forgot-password form's own budget. It used to share
	// email_limiter's instance, but the two are keyed on different things --
	// this one on a username an UNAUTHENTICATED stranger typed, that one on
	// the username of whoever is signed in -- so five reset submissions
	// naming a member, costing five slots of an attacker's own 100/hour
	// per-IP budget, left that member's address panel refusing for the rest
	// of the hour. Repeated hourly it prevents a named individual from ever
	// confirming an address, and so from ever gaining self-service reset.
	// Same 5/hour cap; it is the sharing that was wrong, not the number.
	contact::rate_limiter& reset_limiter;

	// Asks the header's notification badge to recompute now. The badge
	// refreshes once per request, in handle_path, BEFORE the screen is
	// dispatched — so a screen that changes what the badge counts while it
	// renders (the inbox detail marks its message read) would otherwise
	// leave the opener's bell counting the message they are reading until
	// their next navigation. Empty-callable safe: a screen checks it before
	// calling, and a context with no badge (a test, a signed-out visitor)
	// passes a no-op.
	std::function<void()> refresh_notifications;

	// The bell's two sources that are not task notifications, for
	// /notifications to draw at its top (notifications_view): this
	// student's forgotten sign-outs, worded and linked as in the bell, and
	// how many highlighted documents reached this member since they last
	// opened /documents. The very functions the bell calls
	// (northtown_app::attendance_notices_for / unseen_documents_for), each a
	// read that marks nothing. Empty-callable safe: none.
	std::function<std::vector<attendance_notice>()> attendance_notices{};
	std::function<std::size_t()>                    unseen_documents{};

	// How this viewer reads dates and times: the member's Dates and times
	// setting over the browser's Accept-Language, or for a signed-out
	// visitor the browser's order and the 12-hour clock. Owned by
	// northtown_app, which recomputes it on sign-in, sign-out and a save, so
	// a widget that keeps this reference sees the current choice.
	const display::date_format& formats;

	// Called by the /members Dates and times save once session.prefs holds
	// the new choice: the application recomputes `formats` and redraws the
	// bell. Empty-callable safe, like refresh_notifications.
	std::function<void()> on_display_prefs_saved;

	// Shown above /members' sign-in form when non-empty: why this tab is
	// looking at the sign-in page ("You've been signed out. Sign in
	// again.", or that the account no longer exists). Set by
	// northtown_app::end_sign_in; cleared once a sign-in succeeds or the
	// visitor navigates elsewhere.
	std::string sign_in_notice;

	// The attendance store, for the number field on /admin/accounts. A pointer, and
	// last, so the contexts tests build field by field need not name it: null
	// renders no number field.
	attendance::attendance_db* attendance{nullptr};

	// Called after a Publish, Unpublish or Delete of a page (drafts spec
	// §8): the application rebuilds the public nav in this tab from the
	// published pages. Last and defaulted, like `attendance`, so the
	// contexts tests build need not name it; empty-callable safe.
	std::function<void()> on_nav_changed{};

	// The team documents' headings and rows, for /admin/documents. A pointer,
	// last and defaulted like `attendance`, so the contexts tests build need
	// not name it: null answers /admin/documents with the site's 404.
	documents::document_db* documents{nullptr};

	// Signing in with Google (auth/google_sign_in.hpp), held for the server's
	// lifetime; null while Google is off, and then no Google control renders
	// anywhere. Last and defaulted like `documents`.
	const auth::google_sign_in* google{nullptr};
	// The tab's return page and whose it is, handed to a Google press for
	// the finish step's new Wt session (auth::landing_for picks the landing;
	// a refused finish hands it on). Consumes the return path.
	std::function<auth::tab_return()> google_return{};
	// Said at the top of My account (northtown_app's m_account_notice).
	std::string account_notice{};
	// A sentence for the next admin screen this tab opens, and the id of the
	// control it focuses: how an admin page without JavaScript says what it
	// did once it has gone back to its list (the people editor's Add).
	// carry_notice leaves them with northtown_app, which hands them to the
	// next admin screen it builds as carried_notice / carried_focus and then
	// forgets them. Last and defaulted, like `account_notice`.
	// `note` is what the screen keeps in place beside the toast
	// (status_region::announce's second argument), handed on as carried_note.
	std::function<void(admin::carried_notice)> carry_notice{};
	std::string                                carried_notice{};
	std::string                                carried_focus{};
	std::string                                carried_note{};
	// A screen that updates in place on each tick (ui::live_screen, the
	// board and the account list) calls this with itself once built: the
	// application's live_tick asks it for live_update() until the content
	// area is next replaced. Last and defaulted like the rest, and
	// empty-callable safe: a test's context has none, and a screen checks it
	// before calling.
	std::function<void(ui::live_screen*)> show_live{};
	// Goes to `path` from inside a press, as the application's own
	// navigations do (northtown_app::navigate_now): the path marked new but
	// not rendered, so a post without JavaScript is answered with a 302 to
	// it in this session, and the change notice draws its page. The one home
	// of that rule for a screen that navigates after a write (the schedules
	// screens' go_to). Last and defaulted like the rest; a schedules screen
	// refuses to be built without it (std::invalid_argument), since go_to
	// would otherwise do nothing.
	std::function<void(const std::string&)> navigate{};
};
