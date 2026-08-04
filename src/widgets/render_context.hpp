#pragma once

#include <functional>
#include <string>

#include "admin/revision_db.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/content_db.hpp"
#include "media/media_db.hpp"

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
};
