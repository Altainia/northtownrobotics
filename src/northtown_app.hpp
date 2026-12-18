#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WJavaScript.h>

#include <filesystem>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "admin/notice_carrier.hpp"
#include "admin/revision_db.hpp"
#include "attendance/attendance_db.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "documents/document_db.hpp"
#include "content/content_db.hpp"
#include "mail/mail_service.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_db.hpp"
#include "admin/draft_db.hpp"
#include "media/tray_db.hpp"
#include "tasks/task_db.hpp"
#include "theme.hpp"
#include "widgets/member_area_focus.hpp"
#include "widgets/live_access.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/member_area_freshness.hpp"
#include "widgets/render_context.hpp"
#include "widgets/site_shell.hpp"

namespace tasks
{
	class notification_badge;
}

namespace contact
{
	class mail_badge;
}

class northtown_app: public Wt::WApplication
{
public:
	northtown_app(const Wt::WEnvironment& env, const std::string& db_path, media::manifest_writer& manifest,
	              std::filesystem::path media_dir, mail::service& mail_service, std::string site_url);

protected:
	// Destroys the screens handle_path retired during the previous event, then
	// handles this one. See m_retired.
	void notify(const Wt::WEvent& event) override;

private:
	std::unique_ptr<content_db>    m_content;
	std::unique_ptr<media_db>      m_media;
	std::unique_ptr<contact_db>    m_contact;
	std::unique_ptr<auth::user_db> m_users;
	// Content history, written by the admin editors and read by the history
	// screen. Opened here beside the other databases so make_render_context()
	// can hand out a reference without any renderer owning a connection.
	std::unique_ptr<admin::revision_db> m_revisions;
	// The photo tray, beside the other domains on the shared database.
	std::unique_ptr<media::tray_db>  m_tray;
	std::unique_ptr<admin::draft_db> m_drafts;
	// The tasks store. Opened here, alongside the other databases, so
	// make_render_context() can hand out a reference the same way it does
	// for content, media, contact and revisions.
	std::unique_ptr<tasks::task_db> m_tasks;
	// Numbers and the roster log; the number field in /admin/accounts' Manage
	// writes here.
	// Declared after m_users: its person lookup reads m_users.
	std::unique_ptr<attendance::attendance_db> m_attendance;
	// Team documents' headings and rows, read by /documents.
	std::unique_ptr<documents::document_db> m_documents;
	// One writer for the whole process, constructed once in main() and handed
	// in by reference — northtown_app is constructed per session, and a
	// per-session writer would give every browser tab its own mutex, which is
	// not a mutex. Held as a reference, not a std::unique_ptr, for the same
	// reason: owning one here would construct a fresh writer (and a fresh
	// mutex) on every session.
	media::manifest_writer& m_manifest;
	std::filesystem::path   m_media_dir;
	// The one process-wide mail sender, constructed once in main() and handed
	// in by reference for the same reason m_manifest is: a per-session
	// mail::service would spawn its own background thread and its own
	// outbox-table connection per browser tab, which defeats the single
	// sending loop mail::service documents itself as owning.
	mail::service& m_mail;
	// The value main.cpp already read once from NORTHTOWN_SITE_URL to build
	// m_mail. Copied here, not re-read, so make_render_context() can hand it
	// to members_section without a second std::getenv call anywhere in the
	// request path.
	std::string        m_site_url;
	auth::session_data m_session;
	std::string        m_source_ip;
	// The browser's Accept-Language, read once at session start: the order a
	// "Match my browser" date follows (display::date_order_for).
	std::string m_accept_language;
	// How this viewer reads dates and times, handed out by reference through
	// render_context::formats. Recomputed by recompute_formats() whenever
	// m_session.prefs can have changed: the session restore, sign-in,
	// sign-out, every navigation (after the authority refresh), and the
	// /members Dates and times save.
	display::date_format m_formats;
	site_shell*          m_shell{nullptr};
	// Non-owning: the shell's member area owns it. Kept here, not
	// discoverable through m_shell, so handle_path can call refresh() on it
	// every internal path change without teaching site_shell anything about
	// what populate_member_area put in its member area. nullptr for a
	// session that session_wants_notification_badge rejected; handle_path's
	// call is then a no-op guarded on this being non-null.
	//
	// populate_member_area() resets this to nullptr BEFORE it clears the
	// area, so it never outlives the widget it points at.
	tasks::notification_badge* m_notification_badge{nullptr};
	// The id this widget was built for, captured alongside it and never
	// updated — a different member gets a different widget, built by
	// populate_member_area. handle_path still compares m_session.user_id
	// against this before re-authorizing the badge, as a second line behind
	// that rebuild: if identity ever changes by a path that does not
	// rebuild, the badge hides rather than showing the ORIGINAL member's
	// data under someone else's login — see
	// notification_badge::set_authorized's header comment.
	long long m_notification_badge_owner_id{0};
	// The mail icon beside the bell (contact::mail_badge), non-owning like
	// the bell's pointer and reset with it by populate_member_area. nullptr
	// for a session without administer_site. Built whether or not contact
	// is in use: its refresh() asks contact::contact_in_use (and that the
	// session is still the member it was built for, holding
	// administer_site) every time, and hides itself while the answer is no.
	contact::mail_badge* m_mail_badge{nullptr};
	// The member area's Documents link, non-owning and reset with the
	// badges: its glow and ", N highlighted" follow refresh_documents_link.
	Wt::WAnchor* m_documents_link{nullptr};
	// The count the link was last drawn with (documents::update_documents_link),
	// so a tick that finds it unchanged sends nothing; nullopt for a link
	// populate_member_area has just built.
	std::optional<std::size_t> m_documents_link_drawn;
	// The highlights that count for this member, read once per event and
	// shared by the Documents link and the bell's document notice (each used
	// to read every document and highlight role on its own, at every
	// navigation and tick). Keyed by the account and role they were read
	// for; forgotten at the start of each event, at every refresh_badge (a
	// screen just wrote, a visit to /documents among them) and at every
	// member-area rebuild.
	// The reads it was counted from are kept for the event too, so /documents
	// draws from the same ones (try_documents_path).
	struct document_counts
	{
		long long                  user_id{0};
		auth::role                 role{};
		std::size_t                counted{0};
		std::size_t                unseen{0};
		documents::documents_reads reads;
	};
	std::optional<document_counts> m_document_counts;
	const document_counts&         document_counts_now();
	// The bell's Attendance and Documents sources, and /notifications' too
	// (render_context): each answers nothing (empty, 0) once the session is
	// no longer `owner_id`'s, and marks nothing.
	std::vector<attendance_notice> attendance_notices_for(long long owner_id);
	std::size_t                    unseen_documents_for(long long owner_id);
	// refresh_badge after a write that changed nothing the counts above hold
	// (or that set them itself): the counts are kept.
	void refresh_header_keeping_counts();
	// Whether the bell is still this session's: signed in as the member it
	// was built for (handle_path, refresh_badge and a tick all ask it).
	bool bell_is_this_members() const;
	// Whether the badges above were built in this event, so handle_path's
	// own refresh would load what their constructors just did: marked by
	// populate_member_area, forgotten by notify at the next event.
	ui::member_area_freshness m_member_area_freshness;
	// The member area's controls as populate_member_area last built them
	// (each link, the mail icon, the bell), non-owning: the next rebuild
	// asks which held the focus before it retires them, to give the focus
	// to the same control in the new header, or the page's heading.
	std::vector<ui::header_control> m_member_controls;
	// Whom the member area was last built for: the id and the capabilities.
	// handle_path rebuilds the area when either differs from the session's,
	// which is how a coach demoted mid-visit loses the "Admin" link at the
	// next navigation rather than at the next reload.
	long long            m_member_area_user_id{0};
	auth::capability_set m_member_area_capabilities{0};
	// What that build drew (ui::member_area_shape_of, which
	// populate_member_area reads its links from): a tick or a badge refresh
	// finding a different shape rebuilds the member area alone.
	ui::member_area_shape m_member_area_shape;
	// The route's answer for the path handle_path last drew
	// (ui::route_verdict_for): a tick finding a different one draws the path
	// again as a navigation.
	ui::route_verdict m_drawn_route;
	// The raw token from this browser's cookie, kept so sign-out can delete
	// the matching row rather than only clearing the browser's copy.
	std::string   m_session_token;
	bool          m_secure_connection{false};
	theme::choice m_theme{theme::choice::auto_};
	// Where a sign-in on /members returns this tab: the path it was on (or
	// navigating to) when end_sign_in found its sign-in had ended. Empty for
	// a plain visit to /members, and cleared by a sign-in and by any
	// navigation elsewhere. Only ever a path this app was itself showing
	// (paths::is_return_path), never one taken from a URL or a post.
	std::string m_return_path;
	// The account m_return_path belongs to: a different account signing in
	// on this tab is not sent to someone else's page.
	long long m_return_user_id{0};
	// render_context::sign_in_notice: why this tab is on the sign-in page.
	// Cleared on the same occasions as m_return_path.
	std::string m_sign_in_notice;
	// The path the first request asked for when it is answered by a same-site
	// reload (auth::needs_same_site_reload), else empty. handle_path shows the
	// "Opening this page…" notice for it once, then clears it.
	std::string m_same_site_reload_path;
	// Said at the top of My account on this session's first page: the
	// finish step of a claim set up with Google left a one-shot notice.
	std::string m_account_notice;
	// render_context::carry_notice: what an admin page without JavaScript
	// left for the screen it goes back to. Taken at the top of every
	// handle_path, whatever that renders, and forgotten when a sign-in ends,
	// so it never outlives the navigation it was left for.
	admin::notice_carrier m_carried;

	// Sign-in attempts, capped per-IP and per-username with two different
	// thresholds (see render_context.hpp for why). Shared across sessions
	// for the same reason the contact limiter is.
	static contact::rate_limiter& shared_login_ip_limiter();

public:
	// The contact form's per-IP hourly cap, resolved once by main.cpp from
	// NORTHTOWN_CONTACT_MAX_PER_HOUR (contact::resolve_max_per_hour) and set
	// before the server starts. The shared limiter is built on first use, so
	// a call after any session has opened changes nothing.
	static void set_contact_max_per_hour(int max_per_hour);
	// The sign-in per-address hourly cap, the same way, from
	// NORTHTOWN_SIGNIN_MAX_PER_HOUR (contact::resolve_sign_in_max_per_hour).
	static void set_sign_in_max_per_hour(int max_per_hour);
	// Signing in with Google, built once by main.cpp from wt_config.xml
	// (auth::google_sign_in::from_config) and set before the server starts;
	// null while Google is off. Lives for the server's lifetime, so every
	// session's render_context::google may point at it.
	static void set_google(const auth::google_sign_in* google);
	// The test-only ceiling on the tick's period, resolved once by main.cpp
	// from NORTHTOWN_E2E_LIVE_PERIOD_MS (ui::resolve_live_period_ceiling)
	// and set before the server starts; 0, the default, is none.
	static void set_live_period_ceiling_ms(int ceiling_ms);

private:
	static contact::rate_limiter& shared_login_username_limiter();
	// The email panel's own budget — see render_context.hpp's own comment on
	// email_limiter for why it is not one of the two sign-in limiters above.
	static contact::rate_limiter& shared_email_limiter();
	// The forgot-password form's own budget — separate from the email panel's
	// for the reason render_context.hpp's comment on reset_limiter gives.
	static contact::rate_limiter& shared_reset_limiter();
	// Built fresh per render so it always reflects the current session.
	render_context make_render_context();

	// Ends this browser session in place: deletes the stored session-token
	// row (so a copied cookie dies here rather than at expiry), clears the
	// browser's copy, and empties the member area immediately — badge and
	// links alike.
	//
	// One body, two callers, and that is the point: the members gate's
	// on_signed_out callback and handle_path's revocation check must sign
	// out the SAME way, or a session ended by one route would keep something
	// the other route drops. It resets m_session itself, before rebuilding
	// the member area, so the area is rebuilt for nobody; both callers
	// (members_section's sign-out and admin::refresh_actor) reset it again
	// afterwards, which is harmless — every caller's session is this one.
	//
	// The cookie is kept only for end_sign_in's "this sign-in ended" case:
	// the browser's cookie may by then hold a newer, valid sign-in made in
	// another tab of this browser, and removing it would sign that tab out
	// too. A cookie that really is dead is cleared at the next page load by
	// the constructor's restore. The explicit Sign out, and an account that
	// is gone, remove it.
	//
	// Only the explicit Sign out ends every sign-in of this browser
	// (user_db::end_browser_sign_in, change-password spec addendum) and then
	// mints and sets a new browser id; it does nothing to the database for a
	// session that is not signed in. The other two delete this tab's own
	// row, which is usually already gone, and keep the browser id. No
	// default: each caller says which ending it is.
	enum class ending
	{
		sign_out,
		account_gone,
		sign_in_ended,
	};
	void forget_session(ending how);

	// The on_signed_out every screen is given, and the one handle_path hands
	// admin::refresh_actor: a re-check found this tab's sign-in ended
	// (another browser claimed, reset or signed out) or its account gone.
	// Called while m_session still holds the account (refresh_actor clears it
	// afterwards), which is how the cause is told apart: the account row
	// present means only the sign-in ended. Remembers the return path and
	// the notice, ends the session, and moves the tab to /members at once:
	// navigate_now, or a direct handle_path when it is already there. The
	// screen that called it is retired by that, not destroyed, so its
	// handler may return normally; it must not rely on its widgets meaning
	// anything afterwards.
	void end_sign_in();

	// Moves this session to `path` and draws it now, in this response, with
	// the browser's address bar following it with JavaScript or without.
	void navigate_now(const std::string& path);

	// Moves every widget out of `area` (the content area, or the header's
	// member area) into m_retired.
	void retire_children(Wt::WContainerWidget& area);
	void retire_content();

	// Clears the header's member area and rebuilds it for the CURRENT
	// session: "Tasks" (use_task_board), "Admin" (administer_site — the exact
	// check try_admin_path makes), then the notification badge (when
	// session_wants_notification_badge). Plain internal-path anchors, so they
	// work without JavaScript. Shows the area only when it is non-empty, so
	// a signed-out visitor's screen reader announces no empty landmark.
	//
	// Called from the constructor, on_signed_in, forget_session, and
	// handle_path when the session's identity or authority has changed —
	// signing in mid-visit is the case that used to get no bell at all.
	void populate_member_area();

	// m_formats from m_session.prefs and m_accept_language. A signed-out
	// session's prefs are the defaults, so it gets the browser's order and
	// the 12-hour clock.
	void recompute_formats();

	// Redraws the header's notification badge and mail icon now, when this
	// session still owns them. One body for
	// render_context::refresh_notifications and the Dates and times save.
	void refresh_badge();

	// The Documents link's class and name for the highlights that count for
	// this member now (documents::show_documents_link). On every refresh
	// the member area already does, and at its build.
	void refresh_documents_link();

	void handle_path(const std::string& path);

	// A ui::in_session link's plain click (resources/js/in_session.js): the
	// path, the pressed anchor's id, and the element to focus instead when
	// the update removed the anchor. The path is checked
	// (ui::is_in_session_path) and set with setInternalPath(path, true),
	// which, unlike an internal-path link, does not scroll to the top.
	Wt::JSignal<std::string, std::string, std::string> m_in_session{this, "inSession"};
	void navigate_in_session(const std::string& path, const std::string& focus_id, const std::string& fallback_id);
	// window.ntrInSession, the browser's way to emit m_in_session. Sent once
	// the session runs scripts: at construction for a session that already
	// does, otherwise from enableAjax() on the progressive-bootstrap upgrade
	// (a definition sent with the plain first response never arrives).
	void define_in_session();
	void enableAjax() override;

	// The tick (spec 2026-12-15-dynamic-updates-design.md): emitted by
	// resources/js/live_updates.js through window.ntrLiveTick, defined like
	// window.ntrInSession, on the period <html data-live-period> names. It
	// carries the focused element's id and the open popups holding work
	// (ui::live_facts), which the live screen is handed before live_update.
	Wt::JSignal<std::string, std::string> m_live_tick{this, "liveTick"};
	void                                  define_live_tick();
	// The handler: re-checks the sign-in (a tick finding it ended retires the
	// tab as a press does), then, when the viewer is still whom and what the
	// member area was drawn for (ui::live_tick_step_for), refreshes the
	// header and asks the current live screen for live_update(); otherwise it
	// is handle_path for the same path, as a navigation.
	void live_tick(const std::string& focused_id, const std::string& dirty_dialogs);
	// The header's icons and the Documents link on a tick, never collapsing
	// an open panel or moving the focus.
	void live_refresh_header();
	// <html data-live-period> for this tab now (ui::live_period_ms with the
	// test-only ceiling): 0 signed out, and before the page has scripts.
	void update_live_period();
	// The screen live_tick asks to update in place, set through
	// render_context::show_live and forgotten by retire_content. Followed
	// only while m_live_screen_owner, the same object as a Wt::WObject,
	// still exists.
	ui::live_screen*                     m_live_screen{nullptr};
	Wt::Core::observing_ptr<Wt::WObject> m_live_screen_owner;
	void                                 show_live(ui::live_screen* screen);

	void show_page(const page_entry& page);
	void show_not_found();
	// "Opening this page…", while the meta refresh the constructor added
	// reloads `path` from the site itself (auth::needs_same_site_reload).
	void show_same_site_reload(const std::string& path);
	void show_robot(const robot_entry& robot);
	bool try_robot_path(const std::string& path);
	bool try_claim_path(const std::string& path);
	bool try_verify_path(const std::string& path);
	// `carried`: what handle_path took from m_carried for this navigation.
	bool try_admin_path(const std::string& path, const std::optional<admin::carried_notice>& carried);
	bool try_tasks_path(const std::string& path);
	// /notifications and its older pages, for use_task_board; anyone else
	// gets the ordinary 404.
	bool try_notifications_path(const std::string& path);
	// /documents: the documents a signed-in member's role may open. Signed
	// out, and anything under /documents/, the ordinary 404.
	bool try_documents_path(const std::string& path);
	// /account/password: a signed-in member's change-password page, the
	// popup's no-JavaScript twin. Anyone else gets the ordinary 404.
	bool try_account_path(const std::string& path);
	// /attendance and everything under it (attendance::decide). `carried` is
	// the notice a no-JavaScript schedules form left for the page it
	// redirected to (admin::notice_carrier), as try_admin_path takes it.
	bool try_attendance_path(const std::string& path, const std::optional<admin::carried_notice>& carried);

	// The screens handle_path replaced during the current event, and the
	// member area populate_member_area replaced (the bell, whose own open
	// can end the sign-in), kept alive until the next one (notify). A press handler that signs the tab out
	// (end_sign_in), or members_section calling rebuild() after on_signed_in
	// navigated, may still touch its own widgets after the navigation: a
	// retired widget absorbs that harmlessly, since Wt sends no update for a
	// widget outside the page, where a destroyed one would be a
	// use-after-free. Declared last, so it is destroyed first, while
	// everything those widgets refer to still exists.
	std::vector<std::unique_ptr<Wt::WWidget>> m_retired;
};
