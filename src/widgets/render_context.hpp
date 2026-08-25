#pragma once

#include <filesystem>
#include <functional>
#include <string>

#include "admin/revision_db.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/content_db.hpp"
#include "mail/mail_service.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"
#include "tasks/task_db.hpp"

// Everything a section renderer might need, in one place.
//
// This exists because render_section() had six parameters and auth would have
// made it eight. Bundling them means a renderer that needs nothing new is
// untouched when a dependency is added, and sub-project 3 can add one without
// another signature change across every call site.
//
// Holds references: it is built on the stack by the page controller and lives
// only for the duration of the render.
struct render_context
{
	content_db&             content;
	media_db&               media;
	contact_db&             contact_store;
	contact::rate_limiter&  contact_limiter;
	auth::user_db&          users;
	// The viewer's session. Mutable because signing in and out through the
	// members gate updates it in place.
	auth::session_data&     session;
	// Content history. Editors record a snapshot on every save; the history
	// screen reads it. Bundled here for the reason the struct exists —
	// sub-project 3 adds a dependency without another signature change
	// across every renderer.
	admin::revision_db&     revisions;
	// Sign-in attempts: two limiter instances, not one with two key
	// namespaces, because the two caps are not the same size. Per-IP is a
	// flood guard — this site's users are a school behind NAT, so one
	// address is the normal case for forty people, and a tight shared
	// budget would lock out classmates over routine typos. Per-username is
	// what actually stops password guessing, so it stays tight.
	contact::rate_limiter&  login_ip_limiter;
	contact::rate_limiter&  login_username_limiter;
	std::string             source_ip;

	// Called with the raw session token when a sign-in succeeds, so the
	// application can set the cookie. Widgets do not touch cookies themselves —
	// that keeps them constructible in a test without a live WApplication.
	std::function<void(const std::string& raw_session_token)> on_signed_in;

	// Called on sign-out, so the application can clear the cookie.
	std::function<void()> on_signed_out;

	// The tier-2 store. media/manifest.json stays authoritative — media::scan
	// reconciles the database against it on every start, which is what makes a
	// takedown request actionable — so the editors write the file and let the
	// scan derive the database, never the other way round.
	//
	// APPENDED, not inserted. tests/admin_test_fixture.hpp builds this struct
	// by aggregate initialisation in declaration order, and three of the
	// members above share a type: inserting one in the middle rebinds later
	// references to the wrong object and still compiles. Appending breaks the
	// fixture at compile time, which is the failure you want. Add the member to
	// the fixture; never reorder this struct to make it fit.
	media::manifest_writer& manifest;
	std::filesystem::path   media_dir;

	// APPENDED, as the comment above media_dir requires: the struct is built
	// by aggregate initialisation in declaration order in
	// tests/admin_test_fixture.hpp, and inserting a member ahead of a
	// same-typed one rebinds later references to the wrong object and still
	// compiles.
	tasks::task_db&         tasks_store;

	// APPENDED, as every comment above requires. The one process-wide
	// mail::service — Task 5's members_section panel takes it (and the site
	// URL below) as its own reference member, exactly as it already does for
	// tasks_store, never by holding onto this struct itself: render_context
	// is a stack local that dies when the render returns, and capturing IT
	// into a widget member is what caused the use-after-return task_editor.hpp
	// documents. This field only exists so the section renderer that builds
	// that widget has something to copy the reference out of.
	mail::service&          mail;
	// The same value main.cpp reads once from NORTHTOWN_SITE_URL for
	// mail::service itself — copied here, not re-read, so the confirmation
	// link members_section builds always names the same host mail::service
	// would use for any other outgoing message.
	std::string             site_url;

	// APPENDED, as every comment above requires: aggregate-initialised in
	// declaration order by tests/admin_test_fixture.hpp, so inserting this
	// ahead of a same-typed member (login_ip_limiter and
	// login_username_limiter are both contact::rate_limiter&) would rebind
	// later references to the wrong object and still compile. The email
	// panel's own budget, separate from the two sign-in limiters above:
	// spending from THEIR budget on an address save meant ten typo'd saves
	// could exhaust a member's own sign-in attempts for the hour — see
	// members_section.cpp's save handler.
	contact::rate_limiter&  email_limiter;

	// APPENDED for the same reason email_limiter above was, and it is the
	// FIFTH `contact::rate_limiter&` in this struct (contact, login_ip,
	// login_username, email, reset): insert anything ahead of it and the
	// aggregate initialisers in tests/admin_test_fixture.hpp rebind silently
	// and still compile.
	//
	// The forgot-password form's own budget. It used to share
	// email_limiter's instance, but the two are keyed on different things --
	// this one on a username an UNAUTHENTICATED stranger typed, that one on
	// the username of whoever is signed in -- so five reset submissions
	// naming a member, costing five slots of an attacker's own 100/hour
	// per-IP budget, left that member's address panel refusing for the rest
	// of the hour. Repeated hourly it prevents a named individual from ever
	// confirming an address, and so from ever gaining self-service reset.
	// Same 5/hour cap; it is the sharing that was wrong, not the number.
	contact::rate_limiter&  reset_limiter;
};
