#pragma once

#include <Wt/WApplication.h>

#include <filesystem>
#include <memory>
#include <string>

#include "admin/revision_db.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "content/content_db.hpp"
#include "mail/mail_service.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"
#include "tasks/task_db.hpp"
#include "widgets/render_context.hpp"
#include "widgets/site_shell.hpp"

namespace tasks
{
	class notification_badge;
}

class northtown_app: public Wt::WApplication
{
public:
	northtown_app(const Wt::WEnvironment& env, const std::string& db_path, media::manifest_writer& manifest,
	              std::filesystem::path media_dir, mail::service& mail_service, std::string site_url);

private:
	std::unique_ptr<content_db>         m_content;
	std::unique_ptr<media_db>           m_media;
	std::unique_ptr<contact_db>         m_contact;
	std::unique_ptr<auth::user_db>      m_users;
	// Content history, written by the admin editors and read by the history
	// screen. Opened here beside the other databases so make_render_context()
	// can hand out a reference without any renderer owning a connection.
	std::unique_ptr<admin::revision_db> m_revisions;
	// The tasks store. Opened here, alongside the other databases, so
	// make_render_context() can hand out a reference the same way it does
	// for content, media, contact and revisions.
	std::unique_ptr<tasks::task_db>     m_tasks;
	// One writer for the whole process, constructed once in main() and handed
	// in by reference — northtown_app is constructed per session, and a
	// per-session writer would give every browser tab its own mutex, which is
	// not a mutex. Held as a reference, not a std::unique_ptr, for the same
	// reason: owning one here would construct a fresh writer (and a fresh
	// mutex) on every session.
	media::manifest_writer&             m_manifest;
	std::filesystem::path               m_media_dir;
	// The one process-wide mail sender, constructed once in main() and handed
	// in by reference for the same reason m_manifest is: a per-session
	// mail::service would spawn its own background thread and its own
	// outbox-table connection per browser tab, which defeats the single
	// sending loop mail::service documents itself as owning.
	mail::service&                      m_mail;
	// The value main.cpp already read once from NORTHTOWN_SITE_URL to build
	// m_mail. Copied here, not re-read, so make_render_context() can hand it
	// to members_section without a second std::getenv call anywhere in the
	// request path.
	std::string                         m_site_url;
	auth::session_data                  m_session;
	std::string                         m_source_ip;
	site_shell*                         m_shell{nullptr};
	// Non-owning: site_shell owns it once handed over. Kept here, not
	// discoverable through m_shell, so handle_path can call refresh() on it
	// every internal path change without teaching site_shell anything about
	// what the opaque header_extra it was given actually is. nullptr for a
	// session that session_wants_notification_badge rejected; handle_path's
	// call is then a no-op guarded on this being non-null.
	tasks::notification_badge*          m_notification_badge{nullptr};
	// The id this widget was built for, captured once alongside it and
	// never updated — the widget itself is never rebuilt for a different
	// member. handle_path and the sign-out callback both compare
	// m_session.user_id against this before re-authorizing the badge, so a
	// DIFFERENT member signing in on the same browser session can never
	// see the ORIGINAL member's data re-shown under their own login — see
	// notification_badge::set_authorized's header comment.
	long long                           m_notification_badge_owner_id{0};
	// The raw token from this browser's cookie, kept so sign-out can delete
	// the matching row rather than only clearing the browser's copy.
	std::string                         m_session_token;
	bool                                m_secure_connection{false};

	// Sign-in attempts, capped per-IP and per-username with two different
	// thresholds (see render_context.hpp for why). Shared across sessions
	// for the same reason the contact limiter is.
	static contact::rate_limiter&       shared_login_ip_limiter();
	static contact::rate_limiter&       shared_login_username_limiter();
	// The email panel's own budget — see render_context.hpp's own comment on
	// email_limiter for why it is not one of the two sign-in limiters above.
	static contact::rate_limiter&       shared_email_limiter();
	// The forgot-password form's own budget — separate from the email panel's
	// for the reason render_context.hpp's comment on reset_limiter gives.
	static contact::rate_limiter&       shared_reset_limiter();
	// Built fresh per render so it always reflects the current session.
	render_context                      make_render_context();

	// Ends this browser session in place: deletes the stored session-token
	// row (so a copied cookie dies here rather than at expiry), clears the
	// browser's copy, and de-authorizes the notification badge immediately.
	//
	// One body, two callers, and that is the point: the members gate's
	// on_signed_out callback and handle_path's revocation check must sign
	// out the SAME way, or a session ended by one route would keep something
	// the other route drops. It does NOT clear m_session — the sign-out
	// callback's own caller (members_section) resets that itself, and
	// handle_path's revocation branch does it through admin::refresh_actor.
	void forget_session();

	void handle_path(const std::string& path);
	void show_page(const page_entry& page);
	void show_not_found();
	void show_robot(const robot_entry& robot);
	bool try_robot_path(const std::string& path);
	bool try_claim_path(const std::string& path);
	bool try_verify_path(const std::string& path);
	bool try_admin_path(const std::string& path);
	bool try_tasks_path(const std::string& path);
};
