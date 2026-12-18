#include "northtown_app.hpp"

#include "build_version.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WWebWidget.h>

#include <atomic>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/revocation.hpp"
#include "admin/review_comment.hpp"
#include "attendance/attendance_routes.hpp"
#include "content/needs_input.hpp"
#include "documents/documents_view.hpp"
#include "documents/highlight.hpp"
#include "attendance/attendance_view.hpp"
#include "attendance/correct_day.hpp"
#include "attendance/schedules_view.hpp"
#include "attendance/student_record_view.hpp"
#include "auth/capability.hpp"
#include "auth/session_cookie.hpp"
#include "auth/google_sign_in.hpp"
#include "widgets/toast.hpp"
#include "widgets/sign_in_methods.hpp"
#include "pages/claim_page.hpp"
#include "widgets/change_name_page.hpp"
#include "widgets/change_password_form.hpp"
#include "pages/verify_page.hpp"
#include "pages/content_page.hpp"
#include "pages/not_found_page.hpp"
#include "pages/robot_page.hpp"
#include "paths.hpp"
#include "media/request_limit.hpp"
#include "tasks/notification_badge.hpp"
#include "contact/contact_in_use.hpp"
#include "contact/mail_badge.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/focus.hpp"
#include "widgets/live_period.hpp"
#include "widgets/live_tick.hpp"
#include "widgets/page_link.hpp"
#include "tasks/tasks_routes.hpp"
#include "tasks/tasks_shell.hpp"
#include "widgets/members_section.hpp"
#include "widgets/nav_model.hpp"
#include "db/shared_connection.hpp"

namespace
{
	// Shared across sessions: a per-session limiter would reset every time an
	// attacker opened a new connection.
	// Set once by main.cpp, before the server runs (set_contact_max_per_hour).
	std::atomic<int>& contact_max_per_hour()
	{
		static std::atomic<int> value{contact::limits{}.max_per_ip_per_hour};
		return value;
	}

	contact::rate_limiter& shared_limiter()
	{
		static contact::rate_limiter limiter{contact_max_per_hour().load()};
		return limiter;
	}

	// Sign-in attempts, per IP address. A flood cap rather than the real
	// defense: this site's users are a school behind NAT, so one address is
	// the normal case for forty people on the same sign-in page, and a tight
	// shared budget would lock out classmates over routine typos. Separate
	// from the contact form's limiter: different cap, and mixing them would
	// let contact spam lock out sign-in.
	//
	// Set once by main.cpp, before the server runs
	// (set_sign_in_max_per_hour, from NORTHTOWN_SIGNIN_MAX_PER_HOUR).
	std::atomic<int>& sign_in_max_per_hour()
	{
		static std::atomic<int> value{contact::sign_in_max_per_ip_per_hour};
		return value;
	}

	// Set once by main.cpp, before the server runs (set_google); null while
	// Google is off.
	std::atomic<const auth::google_sign_in*>& shared_google()
	{
		static std::atomic<const auth::google_sign_in*> value{nullptr};
		return value;
	}

	// Set once by main.cpp, before the server runs
	// (set_live_period_ceiling_ms, from NORTHTOWN_E2E_LIVE_PERIOD_MS); 0 is
	// no ceiling.
	std::atomic<int>& live_period_ceiling()
	{
		static std::atomic<int> value{0};
		return value;
	}

	contact::rate_limiter& shared_login_ip_limiter_impl()
	{
		static contact::rate_limiter limiter{sign_in_max_per_hour().load()};
		return limiter;
	}

	// Sign-in attempts, per username. This is the cap that actually stops
	// password guessing, so — unlike the per-IP cap above — it stays tight.
	contact::rate_limiter& shared_login_username_limiter_impl()
	{
		static contact::rate_limiter limiter{10};
		return limiter;
	}

	// The email panel's own budget, separate from both limiters above: an
	// address save used to spend the per-username sign-in limiter, so ten
	// typo'd saves in an hour left the member's next SIGN-IN refused as if
	// the password were wrong. 5/hour is right for a control that triggers
	// mail.
	contact::rate_limiter& shared_email_limiter_impl()
	{
		static contact::rate_limiter limiter{5};
		return limiter;
	}

	// The forgot-password form's own budget, and NOT the panel's above. Both
	// are keyed by username, but by different usernames: this one by a name
	// an unauthenticated stranger typed, that one by the name of whoever is
	// signed in. Sharing one instance meant five reset submissions naming
	// "ada" -- five slots of the attacker's own 100/hour per-IP budget --
	// left ada's own address panel refusing for the rest of the hour, and
	// repeating that hourly stopped a named member ever confirming an
	// address, which is to say ever gaining self-service reset at all.
	//
	// Same 5/hour cap as the panel's: the number was never the problem, and
	// it is still the right size for a control that triggers mail. The
	// flood bound on this form is the 100/hour per-IP limiter it checks
	// first; this one exists to stop the site being used to mail one person
	// repeatedly.
	contact::rate_limiter& shared_reset_limiter_impl()
	{
		static contact::rate_limiter limiter{5};
		return limiter;
	}

	// What /members says to a tab end_sign_in moved there.
	constexpr std::string_view signed_out_notice   = "You've been signed out. Sign in again.";
	constexpr std::string_view account_gone_notice = "This account no longer exists, so you've been signed out.";
} // namespace

northtown_app::northtown_app(const Wt::WEnvironment& env, const std::string& db_path,
                             media::manifest_writer& manifest, std::filesystem::path media_dir,
                             mail::service& mail_service, std::string site_url):
  Wt::WApplication{env},
  // Settled before the first store is made: see notify.
  m_content{(db::settle_this_thread(), std::make_unique<content_db>(db_path))},
  m_media{std::make_unique<media_db>(db_path)},
  m_contact{std::make_unique<contact_db>(db_path)},
  m_users{std::make_unique<auth::user_db>(db_path)},
  m_revisions{std::make_unique<admin::revision_db>(db_path)},
  m_tray{std::make_unique<media::tray_db>(db_path)},
  m_drafts{std::make_unique<admin::draft_db>(db_path)},
  m_tasks{std::make_unique<tasks::task_db>(db_path)},
  m_attendance{std::make_unique<attendance::attendance_db>(db_path)},
  m_documents{std::make_unique<documents::document_db>(db_path)},
  m_manifest{manifest},
  m_media_dir{std::move(media_dir)},
  m_mail{mail_service},
  m_site_url{std::move(site_url)},
  m_source_ip{env.clientAddress()},
  m_accept_language{env.headerValue("Accept-Language")},
  m_secure_connection{env.urlScheme() == "https"}
{
	setTitle("Northtown Robotics");

	// The task attachment ceiling follows the running server's
	// <max-request-size> (what Wt enforces), not the template's: an operator
	// who raises it in the data volume's wt_config.xml raises the ceiling
	// Board settings offers with it. The same value for every session.
	media::set_max_request_bytes(maximumRequestSize());

	// The visitor's saved theme goes onto <html> in the very first response,
	// so a no-JavaScript visitor (and the first paint of everyone else) is
	// already in the right palette. Auto writes nothing: the stylesheet then
	// follows prefers-color-scheme. An unknown cookie value is Auto.
	m_theme = theme::from_cookie(env.getCookie(std::string{theme::cookie_name}));
	if(const auto value = theme::attribute_value(m_theme); !value.empty())
	{
		setHtmlAttribute("data-theme", std::string{value});
	}
	useStyleSheet("/css/northtown.css?v=" BUILD_VERSION);

	// Installed so a removed account's task assignments do not outlive the
	// account. The hook fires from inside remove_user's own transaction, on
	// m_users' own connection, which already holds that connection's write
	// lock (BEGIN IMMEDIATE) on the one database file every class here
	// shares in production. It must run purge_assignments_on() against the
	// session it is handed — NOT open a task_db of its own, which would be a
	// second connection to that same file: the second connection's read
	// would succeed, but its write would need to promote a SHARED lock to
	// RESERVED while the first connection still holds RESERVED, and SQLite
	// refuses that promotion immediately rather than waiting out the busy
	// timeout. See tasks::purge_assignments_on's comment for the full
	// mechanism; this deadlock was found and fixed in the tasks work itself.
	//
	// The contact inbox's read marks go the same way and for the same
	// reason: a second hook, on the same session, in the same transaction.
	// Added here, per instance, rather than once in main.cpp: m_users is this
	// session's own user_db (constructed above), so each hook list holds
	// exactly these two and nothing accumulates across sessions.
	// The notice mail for a change to how someone signs in (spec
	// 2026-12-08-google-sign-in, "Notice mail"), queued in the change's own
	// transaction on m_users' session; only with mail configured, when the
	// outbox exists. The widget making the change wakes the sender after.
	if(m_mail.configured())
	{
		ui::install_sign_in_notices(*m_users);
	}
	m_users->add_removal_hook(
	  [](long long user_id, Wt::Dbo::Session& session) { tasks::purge_assignments_on(session, user_id); });
	m_users->add_removal_hook(
	  [](long long user_id, Wt::Dbo::Session& session) { contact_db::purge_reads_of(user_id, session); });
	// A removed account's working copies (working-copy spec): private to
	// their owner, so nobody else could ever end them, and a tray photo one
	// placed would stay pinned for good. The same session and transaction.
	m_users->add_removal_hook(
	  [](long long user_id, Wt::Dbo::Session& session) { admin::draft_db::purge_unsaved_of(user_id, session); });
	// A removed account's last visit to /documents (document highlights):
	// the same session and transaction.
	m_users->add_removal_hook(
	  [](long long user_id, Wt::Dbo::Session& session) { documents::document_db::purge_seen_of(user_id, session); });

	// Attendance, the same way and for the same reasons: a removed account's
	// attendance rows go with it, and one leaving the student role loses its
	// number — each with a roster remove, so the door terminal stops
	// welcoming the number (attendance spec §2). The name the roster carries
	// comes from this session's user_db.
	attendance::attendance_db::install_hooks(*m_users);
	m_attendance->set_people(attendance::people_from(*m_users));
	// Who may correct attendance, asked again inside every correction's
	// write: a fresh read of the actor's grant, never the session's copy.
	m_attendance->set_editors(attendance::editors_from(*m_users));

	// This browser's id (change-password spec, addendum), read once from the
	// initial request, or minted and set here when it carries none or a
	// malformed one, signed in or not. On m_session before any token is
	// verified or created: a sign-in records it, a password change keeps the
	// rows that share it, a Sign out ends them and mints a new one.
	// clear_sign_in keeps it, and verify_session_token never replaces it:
	// the cookie is authoritative. Read under the name this connection sets.
	{
		auto browser =
		  auth::browser_id_for(env.getCookie(std::string{auth::browser_cookie_name_for(m_secure_connection)}));
		if(browser.minted)
		{
			setCookie(auth::make_browser_cookie(browser.id, m_secure_connection));
		}
		m_session.browser_id = std::move(browser.id);
	}

	// Restore before anything renders. Progressive bootstrap means the first
	// response is plain server-side HTML, so a session restored after the shell
	// was built would show a signed-out page to a signed-in visitor until they
	// clicked something.
	if(const auto* const raw = env.getCookie(std::string{auth::session_cookie_name_for(m_secure_connection)}))
	{
		if(m_users->verify_session_token(*raw, m_session))
		{
			m_session_token = *raw;
		}
		else
		{
			// Expired or revoked. Clearing it stops the browser re-sending a
			// dead token on every request for the next fortnight.
			removeCookie(auth::make_removal_cookie(m_secure_connection));
		}
	}

	// A link another site started (a digest's /tasks/42 opened in webmail)
	// arrives without the Strict session cookie. Answered with a page that
	// reloads the same address from this site, which the browser treats as
	// same-site and sends the cookie with. A meta refresh rather than a 302:
	// a redirect inherits the cross-site start and would arrive without the
	// cookie again. Added here because a meta header must be set before the
	// first render; the page also carries a link, for a browser that ignores
	// the refresh.
	if(auth::needs_same_site_reload(env.getCookie(std::string{auth::session_cookie_name_for(m_secure_connection)}) !=
	                                  nullptr,
	                                env.headerValue("Sec-Fetch-Site"), internalPath()))
	{
		m_same_site_reload_path = internalPath();
		addMetaHeader(Wt::MetaHeaderType::HttpHeader, "refresh",
		              Wt::WString::fromUTF8("0; url=" + ui::bookmark_url(m_same_site_reload_path)));
	}

	// What a Google finish step (or the callback) left to say, once
	// (google_returns::told, through its short-lived cookie, never the
	// address): a claim set up with Google, signed in; or why a Google
	// sign-in did not happen. Not in a session answered with the same-site
	// reload above: a browser sent here at the end of a redirect chain
	// another site started (the callback's refusals, Google's own redirect
	// before them) is reloaded at once, and the notice is for the session
	// that reload opens, which sends the cookie again.
	const auto* const said = m_same_site_reload_path.empty()
	                           ? env.getCookie(std::string{auth::google_notice_cookie_name_for(m_secure_connection)})
	                           : nullptr;
	if(said != nullptr)
	{
		removeCookie(auth::make_google_notice_removal(m_secure_connection));
		const auto heard = auth::google_returns::shared().told(*said);
		// A refused Google sign-in's tab keeps its return page: it lands on
		// /members, and its next sign-in as the same account goes back there,
		// as end_sign_in's tab would have. Checked again here: only a page
		// this app could have been showing.
		if(heard.has_value() && !m_session.logged_in && heard->back.user_id != 0 &&
		   paths::is_return_path(heard->back.path))
		{
			m_return_path    = heard->back.path;
			m_return_user_id = heard->back.user_id;
		}
		switch(heard.has_value() ? heard->what : auth::google_returns::notice::set_up)
		{
		case auth::google_returns::notice::set_up:
			if(heard.has_value() && m_session.logged_in)
			{
				m_account_notice = "Your account is set up with Google, and you are signed in.";
			}
			break;
		case auth::google_returns::notice::not_linked:
			if(!m_session.logged_in)
			{
				m_sign_in_notice = std::string{auth::google_not_linked_sentence};
			}
			break;
		case auth::google_returns::notice::failed:
			if(!m_session.logged_in)
			{
				m_sign_in_notice = std::string{auth::google_failed_sentence};
			}
			break;
		case auth::google_returns::notice::other_browser:
			// Signed in or not: a forged press refused at the callback lands
			// here in the victim's own browser, whatever it holds.
			(m_session.logged_in ? m_account_notice : m_sign_in_notice) =
			  std::string{auth::google_other_browser_sentence};
			break;
		}
	}

	// Before anything renders, for the reason the restore above is.
	recompute_formats();

	// The member area is filled here, never inside site_shell: site_shell
	// renders every page on this site, including public ones, and giving IT a
	// session and a task_db would put a tasks query on the home page and the
	// contact form. populate_member_area() is also what on_signed_in and
	// forget_session call, so a visitor who signs in mid-visit gets the same
	// header a reload would have given them.
	m_shell = root()->addNew<site_shell>(nav::build(m_content->load_pages(false)), m_theme);
	populate_member_area();

	internalPathChanged().connect(this, [this] { handle_path(internalPath()); });
	// Connected before anything renders, so Wt accepts the browser's emit.
	m_in_session.connect(this, &northtown_app::navigate_in_session);
	m_live_tick.connect(this, &northtown_app::live_tick);
	if(env.ajax())
	{
		define_in_session();
		define_live_tick();
	}
	handle_path(internalPath());
}

void northtown_app::notify(const Wt::WEvent& event)
{
	// Before the base call, which dispatches this event and renders its
	// response: no handler of an earlier event is on the stack here, so the
	// screens retired during it can go.
	m_retired.clear();
	m_member_area_freshness.event_started();
	m_document_counts.reset();
	// This thread's database sessions, shared with every session whose
	// events run on it, put back to rest after whatever ran here last: a
	// failed write's queued objects and an unused immediate request belong
	// to the event that left them (db/shared_connection.hpp).
	db::settle_this_thread();
	Wt::WApplication::notify(event);
}

void northtown_app::retire_children(Wt::WContainerWidget& area)
{
	while(area.count() > 0)
	{
		m_retired.push_back(area.removeWidget(area.widget(area.count() - 1)));
	}
}

void northtown_app::retire_content()
{
	// The screen a tick updates goes with the content it was drawn in; the
	// next screen says so again (render_context::show_live) if it updates.
	m_live_screen = nullptr;
	m_live_screen_owner.reset();
	retire_children(*m_shell->content());
}

void northtown_app::end_sign_in()
{
	// m_session still holds the account: refresh_actor calls this before it
	// clears the session, so refresh_session can be asked again what it saw.
	// The sign-in ended means another browser ended it (a claim, a reset, a
	// Sign out); anything else means the account is gone or unreadable.
	const bool sign_in_ended = admin::cause_of_sign_out(*m_users, m_session) == admin::sign_out_cause::sign_in_ended;
	const std::string from   = internalPath();
	if(sign_in_ended)
	{
		// For a navigation this is the path being navigated to: handle_path
		// runs after the internal path has changed. Whose it was, too: only
		// the same account signing in again goes back there.
		m_return_path    = paths::is_return_path(from) ? from : std::string{};
		m_return_user_id = m_session.user_id;
		m_sign_in_notice = std::string{signed_out_notice};
	}
	else
	{
		m_return_path.clear();
		m_return_user_id = 0;
		m_sign_in_notice = std::string{account_gone_notice};
	}
	forget_session(sign_in_ended ? ending::sign_in_ended : ending::account_gone);
	// A toast raised in this event belongs to the page being left; the
	// sign-in page says only why it is there.
	ui::clear_toasts();

	// Renders /members now, in this response. setInternalPath does nothing for
	// the path the tab is already on, so /members itself is redrawn directly.
	if(from == paths::members_path)
	{
		handle_path(from);
	}
	else
	{
		navigate_now(std::string{paths::members_path});
	}
}

void northtown_app::navigate_now(const std::string& path)
{
	// Not setInternalPath(path, true): that records `path` as already rendered
	// as well as new, and without JavaScript Wt redirects the browser only
	// when the two differ, so the address bar kept the page the visitor left
	// (measured: /tasks after a sign-out found on a link to it, /members after
	// a sign-in that returned to the board). Marking it new but not rendered
	// makes the no-JavaScript answer a 302 to `path`; with JavaScript the
	// history entry is pushed either way. The emit is the change notice
	// setInternalPath(path, true) would have sent: handle_path, and the
	// theme switch's return path.
	setInternalPath(path, false);
	internalPathChanged().emit(internalPath());
}

void northtown_app::define_in_session()
{
	doJavaScript("window.ntrInSession=function(p,f,b){" + m_in_session.createCall({"p", "f", "b"}) + "};");
}

void northtown_app::enableAjax()
{
	Wt::WApplication::enableAjax();
	define_in_session();
	define_live_tick();
	// The plain first response said 0: it had no scripts to tick with.
	update_live_period();
}

void northtown_app::define_live_tick()
{
	// The focused element's id (none for <body>) and the open popups holding
	// work, by dialog.js's own rule: what a live screen's update must not
	// disturb (ui::live_facts).
	doJavaScript("window.ntrLiveTick=function(){var a=document.activeElement;"
	             "var f=(a&&a!==document.body&&a.id)||'';"
	             "var d=(window.ntrDialog&&window.ntrDialog.dirtyOpen)?window.ntrDialog.dirtyOpen():'';" +
	             m_live_tick.createCall({"f", "d"}) + "};");
}

void northtown_app::update_live_period()
{
	const int period = environment().ajax()
	                     ? ui::live_period_with_ceiling(ui::live_period_ms(internalPath(), m_session.logged_in),
	                                                    live_period_ceiling().load())
	                     : 0;
	setHtmlAttribute("data-live-period", std::to_string(period));
}

void northtown_app::show_live(ui::live_screen* screen)
{
	// Followed only while the screen's widget exists (live_screen.hpp): a
	// live_screen that is not a Wt::WObject is never kept.
	auto* const owner   = dynamic_cast<Wt::WObject*>(screen);
	m_live_screen       = owner != nullptr ? screen : nullptr;
	m_live_screen_owner = owner;
}

void northtown_app::live_tick(const std::string& focused_id, const std::string& dirty_dialogs)
{
	// First, whatever follows: this answer lets live_updates.js send the
	// next tick. Before the re-check, because nothing app-level may follow a
	// sign-out it finds.
	doJavaScript("if(window.ntrLive){window.ntrLive.done();}");

	// A tick is an event like a press: the sign-in is re-checked first, and
	// one found ended retires the tab (end_sign_in) exactly as a press does.
	const bool was_signed_in = m_session.logged_in;
	bool       ended         = false;
	if(was_signed_in)
	{
		admin::refresh_actor(*m_users, m_session, [this, &ended] {
			ended = true;
			end_sign_in();
		});
	}
	const bool still_signed_in = !ended && m_session.logged_in;
	const bool route_changed = still_signed_in && ui::route_verdict_for(internalPath(), m_session) != m_drawn_route;
	const bool area_changed  = still_signed_in && ui::member_area_shape_of(m_session) != m_member_area_shape;
	const auto step          = ui::live_tick_step_for({.was_signed_in       = was_signed_in,
	                                                   .still_signed_in     = still_signed_in,
	                                                   .drawn_user          = m_member_area_user_id,
	                                                   .user_now            = m_session.user_id,
	                                                   .route_changed       = route_changed,
	                                                   .member_area_changed = area_changed});
	switch(step)
	{
	case ui::live_tick_step::ignore:
	case ui::live_tick_step::signed_out:
	{
		return;
	}
	case ui::live_tick_step::navigate:
	{
		// The route's own answer for this path changed since it was drawn:
		// draw it again as a navigation would, so the member area is rebuilt
		// and the route's check decides the screen (the 404 for one they may
		// no longer open). Never another update of rows they may no longer
		// read.
		handle_path(internalPath());
		return;
	}
	case ui::live_tick_step::rebuild_member_area:
	{
		// Only the header's links changed (drafting given adds Admin, the
		// board taken from a parent's bell): the member area alone, with its
		// own focus rule; the content, its typing and its focus stay.
		populate_member_area();
		break;
	}
	case ui::live_tick_step::update:
	{
		// A grant neither draws (a name grant toggled): recorded, so the
		// next navigation does not rebuild the member area for it either.
		m_member_area_capabilities = m_session.capabilities;
		break;
	}
	}
	// A Dates and times save in another tab came with the refresh.
	recompute_formats();
	live_refresh_header();
	if(m_live_screen != nullptr && m_live_screen_owner)
	{
		m_live_screen->set_live_facts({.focused_id = focused_id, .dirty_dialogs = ui::split_ids(dirty_dialogs)});
		m_live_screen->live_update();
	}
}

void northtown_app::live_refresh_header()
{
	// Each compares its own few counters with what it drew and redraws only
	// on a difference, never collapsing an open panel or moving the focus
	// (header_panel::live_refresh). The bell only while it is still this
	// session's, as handle_path's set_authorized decides; a tick that found
	// otherwise has already navigated.
	if(m_notification_badge != nullptr && bell_is_this_members())
	{
		m_notification_badge->live_refresh();
	}
	// Its own question (still this member, administer_site, contact in
	// use) comes first in live_refresh: a no hides it with its focus rule.
	if(m_mail_badge != nullptr)
	{
		m_mail_badge->live_refresh();
	}
	// The glow follows the highlights that count now, written only when the
	// count moved; it holds no panel, so redrawing it moves nothing.
	refresh_documents_link();
}

namespace
{
	// An element id the browser sent back, before it is written into script:
	// the ids this site gives its controls, and nothing else.
	bool plain_id(const std::string& id)
	{
		return !id.empty() && id.size() <= 128 &&
		       id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") ==
		         std::string::npos;
	}
} // namespace

void northtown_app::navigate_in_session(const std::string& path, const std::string& focus_id,
                                        const std::string& fallback_id)
{
	// The browser sent it: one of this site's own paths, or nothing.
	if(!ui::is_in_session_path(path) || path == internalPath())
	{
		return;
	}
	// Emits internalPathChanged, so handle_path rebuilds the screen in this
	// response; without the hash signal an internal-path link sends, Wt does
	// not answer with Wt.scrollHistory(), so the page keeps its place.
	setInternalPath(path, true);

	// handle_path re-checks the sign-in; when it found it ended, end_sign_in
	// has already moved this tab to /members with its notice, and focusing
	// the pressed control's successor would pull focus away from that page
	// to an id the sign-in page may happen to share. The path no longer
	// being the one asked for is how that shows here.
	if(internalPath() != path)
	{
		return;
	}

	// The rebuild replaced the pressed control: focus its successor (the same
	// id), or the fallback when there is none, without scrolling to it.
	ui::focus_in_place({plain_id(focus_id) ? std::string_view{focus_id} : std::string_view{},
	                    plain_id(fallback_id) ? std::string_view{fallback_id} : std::string_view{}});
}

void northtown_app::handle_path(const std::string& path)
{
	// Taken now, whatever this navigation renders: only the admin or
	// schedules screen a page without JavaScript went back to may say it (a
	// refusal, a 404 or a sign-out in between drops it with this local).
	const auto carried = m_carried.take();

	// Once, for the first request only: every later navigation is this
	// session's own and renders as usual.
	if(!m_same_site_reload_path.empty())
	{
		const bool reloading = path == m_same_site_reload_path;
		m_same_site_reload_path.clear();
		if(reloading)
		{
			retire_content();
			show_same_site_reload(path);
			return;
		}
	}

	// Authority first, before the badge and before dispatch, so every screen
	// below renders under what this account may do RIGHT NOW. Before dispatch
	// specifically because try_admin_path and try_tasks_path are what 404 a
	// demoted coach out of /admin and /tasks at all; refreshing after them
	// would leave the account's LAST authority deciding which screen it gets.
	//
	// The badge re-check below explains why a per-navigation refresh is the
	// right shape for this class of problem; this is the same shape applied
	// to the thing the badge derives from. auth::session_data is filled once,
	// by verify_session_token in this constructor, and used by every widget
	// on the site to decide what to render — so without this, a coach demoted
	// or removed by another administrator kept the admin panel, the whole
	// task board and every delete control for as long as the tab stayed open.
	// reload-is-new-session closes it on a browser reload; internal
	// navigation is exactly the case that does not, and this is that case.
	//
	// Two indexed queries on a session that is signed in — entry_from_id_locked
	// reads the row and then asks has_usable_credential_locked, which reads it
	// again — and nothing at all on one that is not: refresh_session returns
	// before opening a transaction for a signed-out visitor, which is every
	// anonymous hit on the public site.
	//
	// Through admin::refresh_actor, the SAME helper every guarded delete
	// control calls, rather than a second copy of the rule here: "a removed
	// account is signed out rather than refused" must not be able to mean two
	// different things in two places. The token row is normally already gone
	// (remove_user deletes it inside its own transaction), so forget_session's
	// deletion is a no-op in the ordinary case and the correct thing to
	// attempt in every other — an unparseable role_name reaches here with the
	// row still present.
	//
	// The notice and the return path belong to the /members visit end_sign_in
	// sent this tab on; going anywhere else drops both.
	if(path != paths::members_path)
	{
		m_sign_in_notice.clear();
		m_return_path.clear();
		m_return_user_id = 0;
	}
	bool signed_out_here = false;
	admin::refresh_actor(*m_users, m_session, [this, &signed_out_here] {
		signed_out_here = true;
		end_sign_in();
	});
	if(signed_out_here)
	{
		// end_sign_in has already drawn /members, through a nested
		// handle_path (badge, member area and all); nothing of this path's
		// is left to draw.
		return;
	}
	// A refresh that signed the session out reset its prefs with it.
	recompute_formats();

	// The member area follows the session's identity and authority. Sign-in
	// and sign-out rebuild it themselves (on_signed_in, forget_session); this
	// catches what neither sees — refresh_actor above picking up a role
	// change made by another administrator — so a demoted coach loses the
	// "Admin" link at their next navigation, the same moment try_admin_path
	// starts refusing them.
	if(m_session.user_id != m_member_area_user_id || m_session.capabilities != m_member_area_capabilities)
	{
		populate_member_area();
	}

	// After any rebuild above, so the links it marks are the ones on screen.
	// The main nav's equivalent is each route's set_active call.
	m_shell->set_member_active(attendance::member_link_path(path, m_session));
	// How often this page ticks, and the route's answer it is drawn under,
	// for the session as the refresh above left it. A redirect below
	// (setInternalPath) comes back through here and says both again.
	update_live_period();
	m_drawn_route = ui::route_verdict_for(path, m_session);

	// Keeps the header's unread count and panel current across a session
	// that lives through many internal path changes without a reload — see
	// notification_badge.hpp's class comment for why this is a per-request
	// refresh rather than something the widget only ever computes once.
	// nullptr, silently, for a viewer session_wants_notification_badge
	// rejected — no widget, so nothing to check here.
	//
	// Re-checked on every call, not merely refreshed, and against the id the
	// widget was built for: populate_member_area rebuilds the badge whenever
	// the identity changes, and this is the second line behind it — a path
	// that ever changed m_session without rebuilding would hide the badge
	// here rather than keep refreshing the previous member's count under
	// someone else's login. See set_authorized's header comment.
	//
	// Not when populate_member_area built the badges in this same event (the
	// session's start, a sign-in that navigates, the demotion above): each
	// loaded in its constructor, for this session, a moment ago.
	m_member_area_freshness.refresh_unless_fresh([this] {
		if(m_notification_badge)
		{
			m_notification_badge->set_authorized(bell_is_this_members());
		}
		// The mail icon asks its own question on every refresh -- still this
		// member, still administer_site, and contact in use -- and goes away
		// (its panel closed) when the answer turns no: a contact page
		// unpublished, or the last message deleted, in another tab.
		if(m_mail_badge)
		{
			m_mail_badge->refresh();
		}
		refresh_documents_link();
	});

	// Retired, not destroyed: this may be running inside a handler of a widget
	// on the screen being replaced. See m_retired.
	retire_content();

	if(try_claim_path(path))
	{
		return;
	}

	if(try_verify_path(path))
	{
		return;
	}

	if(try_admin_path(path, carried))
	{
		return;
	}

	if(try_tasks_path(path))
	{
		return;
	}

	if(try_notifications_path(path))
	{
		return;
	}

	if(try_documents_path(path))
	{
		return;
	}

	if(try_account_path(path))
	{
		return;
	}

	if(try_attendance_path(path, carried))
	{
		return;
	}

	if(try_robot_path(path))
	{
		return;
	}

	// "/" maps to the page whose slug is "home"; "/frc" to slug "frc".
	// A trailing slash is tolerated: "/frc/" is the same page, not a 404.
	std::string slug = (path.empty() || path == "/") ? std::string{"home"} : path.substr(1);
	while(slug.size() > 1 && slug.back() == '/')
	{
		slug.pop_back();
	}

	const auto page = m_content->find_page(slug);
	if(!page.has_value())
	{
		show_not_found();
		return;
	}

	// An unpublished page stays unreachable for everyone else — that is what
	// lets /contact, /schedule and /alumni ship dark, and the e2e suite
	// asserts it anonymously. Someone holding administer_site sees it with a
	// banner instead, because an editor who cannot look at a page before
	// publishing it is editing blind.
	const bool may_preview = auth::can(m_session.capabilities, auth::capability::administer_site);
	// A page titled with a NEEDS-INPUT marker is treated the same way: its
	// title would be the h1 a visitor reads (content::is_for_visitors).
	if(!content::is_for_visitors(*page) && !may_preview)
	{
		show_not_found();
		return;
	}

	show_page(*page);
}

void northtown_app::show_page(const page_entry& page)
{
	setTitle(page.title + " | Northtown Robotics");
	// Matches the sibling routes, and is insurance against a future
	// setInternalPathDefaultValid(false): Wt resets validity to that default
	// on every internal path change, so this is inert today, not a fix for a
	// stale flag from an earlier 404.
	//
	// This stays true for a previewed unpublished page too: the route really
	// is valid for a viewer holding administer_site, who is not being shown
	// an error. Marking it invalid would emit a 404 status under a page that
	// visibly rendered, which is confusing for the one audience allowed to
	// be here on purpose. The draft banner, not the HTTP status, is what
	// tells them it is not published.
	setInternalPathValid(true);
	m_shell->set_active(page.slug);
	m_shell->content()->addNew<content_page>(page, make_render_context(), content::why_hidden_from_visitors(page));
}

contact::rate_limiter& northtown_app::shared_login_ip_limiter()
{
	return shared_login_ip_limiter_impl();
}

contact::rate_limiter& northtown_app::shared_login_username_limiter()
{
	return shared_login_username_limiter_impl();
}

contact::rate_limiter& northtown_app::shared_email_limiter()
{
	return shared_email_limiter_impl();
}

contact::rate_limiter& northtown_app::shared_reset_limiter()
{
	return shared_reset_limiter_impl();
}

void northtown_app::forget_session(ending how)
{
	// Delete the row, not just the browser's copy: a cookie that has been
	// copied must stop working at sign-out rather than at expiry. An explicit
	// Sign out ends every sign-in of this browser (spec addendum); the other
	// two endings delete only this tab's row, as before.
	if(how == ending::sign_out)
	{
		// Only a signed-in session has sign-ins to end; end_browser_sign_in
		// refuses an empty hash too.
		if(m_session.logged_in && !m_session.token_hash.empty())
		{
			m_users->end_browser_sign_in(m_session.token_hash, m_session.browser_id);
			// A new id, so a copy of the old one (and any row still made
			// under it) is not grouped with this browser any more. In
			// memory too: clear_sign_in below keeps it for the next sign-in.
			m_session.browser_id = auth::browser_id_for(nullptr).id;
			setCookie(auth::make_browser_cookie(m_session.browser_id, m_secure_connection));
		}
	}
	else
	{
		m_users->delete_session_token(m_session_token);
	}
	m_session_token.clear();
	// Nothing an admin page left for its list outlives the sign-in it was
	// left in.
	m_carried.forget();
	if(how != ending::sign_in_ended)
	{
		removeCookie(auth::make_removal_cookie(m_secure_connection));
	}
	// Immediately, not left for handle_path's next call: sign-out does not
	// itself change the internal path (the visitor stays on /members), so
	// nothing would otherwise re-check this until the next navigation --
	// during which the header would still be showing this member's links,
	// count and panel to whoever is looking at the screen right now. See
	// notification_badge::set_authorized's header comment for the
	// shared-machine scenario this closes.
	//
	// m_session is reset HERE, before the rebuild, so the area is rebuilt for
	// nobody. The callers reset it again afterwards; see the header comment.
	auth::clear_sign_in(m_session);
	recompute_formats();
	populate_member_area();
}

void northtown_app::recompute_formats()
{
	m_formats = display::resolve(m_session.prefs.order, m_session.prefs.clock_24h, m_accept_language);
}

std::vector<attendance_notice> northtown_app::attendance_notices_for(long long owner_id)
{
	return attendance::bell_notices(
	  *m_attendance, m_session, owner_id,
	  std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now()), m_formats);
}

std::size_t northtown_app::unseen_documents_for(long long owner_id)
{
	if(!m_session.logged_in || m_session.user_id != owner_id)
	{
		return 0;
	}
	return document_counts_now().unseen;
}

bool northtown_app::bell_is_this_members() const
{
	return tasks::session_wants_notification_badge(m_session.logged_in, m_session.capabilities) &&
	       m_session.user_id == m_notification_badge_owner_id;
}

const northtown_app::document_counts& northtown_app::document_counts_now()
{
	if(!m_document_counts || m_document_counts->user_id != m_session.user_id ||
	   m_document_counts->role != m_session.user_role)
	{
		// One read for both: highlights_for with the last visit gives the
		// link's counted (seen or not) and the bell's unseen alike.
		auto       reads  = documents::read_documents(*m_documents, m_session.user_id);
		const auto view   = documents::highlights_for(m_session, reads.documents, reads.roles, reads.seen_at,
		                                              Wt::WDateTime::currentDateTime());
		m_document_counts = document_counts{.user_id = m_session.user_id,
		                                    .role    = m_session.user_role,
		                                    .counted = view.counted,
		                                    .unseen  = view.unseen.size(),
		                                    .reads   = std::move(reads)};
	}
	return *m_document_counts;
}

void northtown_app::refresh_badge()
{
	// Called after a screen wrote: the counts read earlier in this event are
	// stale.
	m_document_counts.reset();
	refresh_header_keeping_counts();
}

void northtown_app::refresh_header_keeping_counts()
{
	// A re-check since the member area was built changed what it draws (the
	// bell's task half among it): rebuilt, which loads every badge afresh,
	// rather than refreshed under the old links.
	if(m_session.logged_in && m_session.user_id == m_member_area_user_id &&
	   ui::member_area_shape_of(m_session) != m_member_area_shape)
	{
		populate_member_area();
		return;
	}
	// The same verdict handle_path hands set_authorized, re-asked here: a
	// bare refresh() would repopulate a badge that verdict blanked.
	if(m_notification_badge && bell_is_this_members())
	{
		m_notification_badge->refresh();
	}
	// Its own re-check is inside refresh() (populate_member_area's shown).
	if(m_mail_badge)
	{
		m_mail_badge->refresh();
	}
	refresh_documents_link();
}

void northtown_app::refresh_documents_link()
{
	if(m_documents_link == nullptr || !m_session.logged_in || m_session.user_id != m_member_area_user_id)
	{
		return;
	}
	// Counted, seen or not: the glow stays while any highlight with this
	// member's own role ticked runs. Written only when the count moved.
	documents::update_documents_link(m_documents_link, m_documents_link_drawn, document_counts_now().counted);
}

void northtown_app::populate_member_area()
{
	// Drop the pointer first: the badge it points at leaves the page below,
	// and handle_path dereferences it on every navigation.
	m_notification_badge          = nullptr;
	m_notification_badge_owner_id = 0;
	m_mail_badge                  = nullptr;
	m_documents_link              = nullptr;
	m_documents_link_drawn.reset();
	m_document_counts.reset();
	m_member_area_user_id      = m_session.user_id;
	m_member_area_capabilities = m_session.capabilities;
	// Every link below is read from this, so a session with the same shape
	// draws the same area (a tick compares it).
	const auto shape    = ui::member_area_shape_of(m_session);
	m_member_area_shape = shape;

	// Asked before they leave the page: the control of the old header the
	// browser reported the focus in (a link pressed to get here, the mail
	// icon, the bell or a row of its open panel), if any. The new header
	// gives it to the same control, else to the page's heading, below.
	const auto had_focus = ui::control_holding(focus(), m_member_controls);
	m_member_controls.clear();

	auto* const area = m_shell->member_area();
	// Retired, not destroyed: opening the bell re-checks the sign-in, and a
	// sign-in found ended rebuilds this area from inside the bell's own
	// click handler (end_sign_in, forget_session, here).
	retire_children(*area);

	// Each link names exactly the capability its route checks, so a link is
	// never shown to someone that route would 404: use_task_board is
	// try_tasks_path's check, administer_site is try_admin_path's.
	// Each link has a stable id, the same in every rebuild, so the focus can
	// find the link that replaces the one it was on.
	const auto add_link = [this, area](std::string_view path, const char* label, const std::string& id) {
		auto* const link = area->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{path}}, label);
		link->setId(id);
		m_member_controls.push_back({id, link});
		return link;
	};
	// Documents for every signed-in role, first: for a parent it is the
	// only link here. try_documents_path's check is the sign-in alone (each
	// document's own roles decide what the page lists).
	if(shape.documents)
	{
		m_documents_link = add_link(paths::documents_path, "Documents", "member-documents");
		refresh_documents_link();
	}
	if(shape.tasks)
	{
		add_link(paths::tasks_path, "Tasks", "member-tasks");
	}
	// Attendance: the coach table for whoever may see everyone's, and the
	// viewer's own record for a student (attendance spec §5) — the two
	// answers attendance::decide gives /attendance and /attendance/me.
	if(shape.attendance == ui::member_area_shape::attendance_link::team)
	{
		add_link(attendance::table_root, "Attendance", "member-attendance");
	}
	else if(shape.attendance == ui::member_area_shape::attendance_link::own_record)
	{
		add_link(attendance::own_record_path, "Attendance", "member-attendance");
	}
	if(shape.admin)
	{
		add_link(paths::admin_path, "Admin", "member-admin");
	}

	// The mail icon, immediately before the bell: only for a session that
	// may open the inbox (administer_site, try_admin_path's check for
	// /admin/inbox), and shown only while contact is in use. Both halves are
	// asked again on every refresh, so a lost administer_site or a contact
	// page taken off the site hides it at the next navigation.
	if(shape.mail)
	{
		const auto owner_id = m_session.user_id;
		auto       shown    = [this, owner_id] {
      return m_session.logged_in && m_session.user_id == owner_id &&
             auth::can(m_session.capabilities, auth::capability::administer_site) &&
             contact::contact_in_use(*m_content, *m_contact);
		};
		// Where the focus goes when the icon hides under it: the bell beside
		// it when that is shown, else the page's own heading, never <body>.
		// Read when it runs, so the bell is whatever this area holds then.
		auto focus_away = [this] {
			ui::move_focus(
			  ui::focus_after_mail_hides(m_notification_badge != nullptr && !m_notification_badge->isHidden()));
		};
		m_mail_badge = area->addNew<contact::mail_badge>(
		  *m_contact, owner_id, m_formats, ui::make_actor_check(*m_users, m_session, [this] { end_sign_in(); }),
		  std::move(shown), std::move(focus_away));
		m_member_controls.push_back({"mail-toggle", m_mail_badge});
	}

	// session_wants_notification_badge names the exact guard -- signed in,
	// every role (document highlights: a parent's bell holds the document
	// notice) -- so a test can pin it without a real WApplication. The task
	// half is read only for a use_task_board holder (`task_board` below):
	// task_db::unread_for is never called for a parent. A capability change
	// rebuilds this area (handle_path), so the flag never outlives it.
	if(shape.bell)
	{
		const auto owner_id   = m_session.user_id;
		const bool task_board = shape.bell_tasks;
		// The Attendance group's source: this student's forgotten sign-outs
		// this school year, unseen and unresolved (attendance spec §6).
		// bell_notices re-checks, every refresh, that the session is still
		// this member and a student, and answers nothing without a time zone.
		// m_formats is read at each refresh, not captured, so a Dates and
		// times save (which refreshes the badge) redraws the sentences in the
		// new order.
		auto attendance = [this, owner_id] { return attendance_notices_for(owner_id); };
		// The document notice's source: how many documents highlighted now,
		// with this member's own role ticked, reached them since they last
		// opened /documents. Re-checks, every refresh, that the session is
		// still this member (0 otherwise), and reads the role from the
		// session at that moment, so a role change counts at the next refresh.
		auto documents       = [this, owner_id] { return unseen_documents_for(owner_id); };
		m_notification_badge = area->addNew<tasks::notification_badge>(
		  *m_tasks, m_session.user_id, *m_users, ui::make_actor_check(*m_users, m_session, [this] { end_sign_in(); }),
		  std::move(attendance), std::move(documents), task_board);
		m_notification_badge_owner_id = m_session.user_id;
		m_member_controls.push_back({"notification-toggle", m_notification_badge});
	}

	m_shell->show_member_area(area->count() > 0);

	// The focus was in a control just retired: the same control in this
	// header when it is shown (a hidden mail icon is not), else the page's
	// heading, never <body>. In this response, so Wt.js has no removed
	// element to fall back from. Nothing moves when the focus was elsewhere.
	std::vector<std::string> shown_now;
	for(const auto& control: m_member_controls)
	{
		if(!control.widget->isHidden())
		{
			shown_now.push_back(control.focus_id);
		}
	}
	if(const auto target = ui::focus_after_rebuild(had_focus, shown_now))
	{
		ui::move_focus(*target);
	}
	// Each badge above has just loaded: handle_path's refresh in this event
	// would load the same again.
	m_member_area_freshness.built();

	// A sign-in or sign-out on the page the tab is already on (/members)
	// navigates nowhere, so the tick's period follows the session here too.
	update_live_period();

	// The main nav's link to the members page reads "My account" while
	// signed in, whatever its admin-edited label, and its own label signed
	// out. Here because this runs on every sign-in, sign-out and identity
	// change, so the link follows a sign-in on /members without a reload.
	m_shell->set_nav_label(std::string{paths::members_path.substr(1)},
	                       m_session.logged_in ? std::optional<std::string>{members_section::signed_in_title}
	                                           : std::nullopt);
}

void northtown_app::set_contact_max_per_hour(int max_per_hour)
{
	contact_max_per_hour().store(max_per_hour);
}

void northtown_app::set_sign_in_max_per_hour(int max_per_hour)
{
	sign_in_max_per_hour().store(max_per_hour);
}

void northtown_app::set_live_period_ceiling_ms(int ceiling_ms)
{
	live_period_ceiling().store(ceiling_ms);
}

void northtown_app::set_google(const auth::google_sign_in* google)
{
	shared_google().store(google);
}

render_context northtown_app::make_render_context()
{
	return render_context{
	  .content                = *m_content,
	  .media                  = *m_media,
	  .contact_store          = *m_contact,
	  .contact_limiter        = shared_limiter(),
	  .users                  = *m_users,
	  .session                = m_session,
	  .revisions              = *m_revisions,
	  .tray                   = *m_tray,
	  .drafts                 = *m_drafts,
	  .login_ip_limiter       = shared_login_ip_limiter(),
	  .login_username_limiter = shared_login_username_limiter(),
	  .source_ip              = m_source_ip,
	  .on_signed_in =
	    [this](const std::string& raw_session_token) {
		    // A new Wt session id the moment this session gains an
		    // identity. Without it, a session id an attacker obtained
		    // or planted BEFORE sign-in (a ?wtd= link, a shared
		    // machine, a leaked log line) is still valid after it, and
		    // now carries the member's capabilities: session fixation.
		    // Wt's own changeSessionId() documentation recommends
		    // exactly this call after authentication. Wt 4.15 (#14703)
		    // also refreshes links to private resources on rotation,
		    // which is what used to make the call awkward to adopt.
		    // It is a no-op until the page has rendered, which a
		    // sign-in always follows.
		    changeSessionId();
		    m_session_token = raw_session_token;
		    setCookie(auth::make_session_cookie(raw_session_token, m_secure_connection));
		    // members_section has already set m_session to the new
		    // member (it holds it by reference) before calling this,
		    // so the rebuild below is for them — the bell and their
		    // links appear now, not after a reload. Their Dates and
		    // times setting came with the session, so the format
		    // follows it before anything is drawn.
		    recompute_formats();
		    populate_member_area();
		    // Back to the page this tab was on when its last sign-in
		    // ended, now, in this response, when it is the same
		    // account signing in again: someone else signing in on
		    // this tab lands on My account, as a plain sign-in does.
		    // Navigating retires the members section whose handler
		    // is running, which then stops (it is off the page).
		    m_sign_in_notice.clear();
		    const auto target    = std::exchange(m_return_path, std::string{});
		    const auto target_id = std::exchange(m_return_user_id, 0);
		    if(!target.empty() && target_id == m_session.user_id)
		    {
			    navigate_now(target);
		    }
	    },
	  .on_signed_out = [this] { end_sign_in(); },
	  .sign_out      = [this] { forget_session(ending::sign_out); },
	  .manifest      = m_manifest,
	  .media_dir     = m_media_dir,
	  .tasks_store   = *m_tasks,
	  .mail          = m_mail,
	  .site_url      = m_site_url,
	  .email_limiter = shared_email_limiter(),
	  .reset_limiter = shared_reset_limiter(),
	  // The badge's own per-request refresh ran in handle_path
	  // before this screen was dispatched; a screen that has
	  // since changed what the badge counts (the inbox detail,
	  // marking its message read) asks for one more. A member
	  // with no badge has nothing to refresh.
	  .refresh_notifications = [this] { refresh_badge(); },
	  // The bell's own sources, for this member as the context is made: a
	  // later sign-out or switch of account answers none.
	  .attendance_notices = [this, owner_id = m_session.user_id] { return attendance_notices_for(owner_id); },
	  .unseen_documents   = [this, owner_id = m_session.user_id] { return unseen_documents_for(owner_id); },
	  .formats            = m_formats,
	  // The Dates and times save. members_section has already
	  // put the new choice in m_session.prefs. The bell is
	  // redrawn here; the screen is not re-dispatched, because
	  // the only screen a save comes from is /members, whose
	  // section is the one running this handler — tearing it
	  // down mid-click would destroy the widget whose handler
	  // is still running, and its own controls already show
	  // the new choice. A later screen reads m_formats when it
	  // is drawn.
	  .on_display_prefs_saved =
	    [this] {
		    recompute_formats();
		    refresh_badge();
	    },
	  .sign_in_notice = m_sign_in_notice,
	  .attendance     = m_attendance.get(),
	  // A page published, unpublished or deleted: this
	  // tab's public nav follows at once (drafts spec §8);
	  // other sessions on their next page load.
	  // The mail icon follows too: a contact page published
	  // or unpublished can turn contact on or off.
	  .on_nav_changed =
	    [this] {
		    m_shell->set_items(nav::build(m_content->load_pages(false)));
		    if(m_mail_badge)
		    {
			    m_mail_badge->refresh();
		    }
	    },
	  .documents = m_documents.get(),
	  .google    = shared_google().load(),
	  // The page this tab was on when its last sign-in ended, and
	  // whose: a Google sign-in lands there in the new Wt session
	  // the finish step opens, for the same account (as
	  // on_signed_in's rule, auth::landing_for), and a refused
	  // finish hands it on to that session's /members.
	  .google_return =
	    [this] {
		    return auth::tab_return{std::exchange(m_return_path, std::string{}), std::exchange(m_return_user_id, 0)};
	    },
	  .account_notice = m_account_notice,
	  .carry_notice   = [this](admin::carried_notice notice) { m_carried.leave(std::move(notice)); },
	  .show_live      = [this](ui::live_screen* screen) { show_live(screen); },
	  .navigate       = [this](const std::string& path) { navigate_now(path); }};
}

void northtown_app::show_not_found()
{
	setTitle("Page not found | Northtown Robotics");
	// Without this the response carries HTTP 200 and the "Page not found" body
	// is a soft 404: crawlers index it as a real page, and the deliberately
	// unpublished /contact, /schedule and /alumni look live to any status-aware
	// tooling. Wt only emits a 404 status for the plain-HTML render when the
	// internal path is marked invalid.
	setInternalPathValid(false);
	m_shell->set_active("");
	m_shell->content()->addNew<not_found_page>();
}

void northtown_app::show_same_site_reload(const std::string& path)
{
	setTitle("Opening this page | Northtown Robotics");
	m_shell->set_active("");
	auto* const section = m_shell->content()->addNew<Wt::WContainerWidget>();
	section->setStyleClass("section section-text");
	ui::add_heading(section, "h1", "Opening this page…");
	ui::add_paragraph(section, "If it does not open by itself in a moment, use the link below.");
	auto* const go = section->addNew<Wt::WAnchor>(ui::page_link(path));
	go->setId("same-site-continue");
	ui::set_plain_text(go, "Continue to the page");
}

bool northtown_app::try_robot_path(const std::string& path)
{
	// Retired GoDaddy paths are NOT handled here. setInternalPath() only rewrites
	// the path inside the running session — it emits no Location header and no
	// 3xx status, so the old URL would answer 200 with the new page's content.
	// That is duplicate content, not a redirect, and it is worse for the indexed
	// URLs than a 404 would be. main() mounts a real 301 resource at each retired
	// path instead, so the redirect happens before a session is ever created.

	if(!path.starts_with(paths::robot_prefix))
	{
		return false;
	}

	const auto slug  = path.substr(paths::robot_prefix.size());
	const auto robot = m_content->find_robot(slug);
	// A robot whose name is a NEEDS-INPUT marker is the ordinary 404: its name
	// identifies the page, and a visitor never sees the site's bookkeeping.
	if(!robot.has_value() || !content::is_for_visitors(*robot))
	{
		show_not_found();
		return true;
	}

	show_robot(*robot);
	return true;
}

bool northtown_app::try_claim_path(const std::string& path)
{
	if(!path.starts_with(paths::claim_prefix))
	{
		return false;
	}

	setTitle("Set up your account | Northtown Robotics");
	// A claim page is a real page, valid or not: an invalid token renders an
	// explanation, not a 404, because the person following the link did
	// nothing wrong and a 404 would read as "this site is broken".
	setInternalPathValid(true);
	m_shell->set_active("");
	const auto context = make_render_context();
	m_shell->content()->addNew<claim_page>(
	  path.substr(paths::claim_prefix.size()), *m_users,
	  [this] {
		  // A claim that removed a way in queued its notice in its own
		  // transaction (user_db::notify_locked); sent now, not at the next
		  // tick.
		  m_mail.wake();
		  // The claimed account's token is already gone; any other account
		  // this tab showed is signed out as an explicit Sign out.
		  if(m_session.logged_in)
		  {
			  forget_session(ending::sign_out);
		  }
	  },
	  context.google, m_session.browser_id);
	return true;
}

bool northtown_app::try_verify_path(const std::string& path)
{
	if(!path.starts_with(paths::verify_prefix))
	{
		return false;
	}

	setTitle("Confirm your email address | Northtown Robotics");
	// Valid or not, this is a real page — see claim_page's identical comment.
	setInternalPathValid(true);
	m_shell->set_active("");
	m_shell->content()->addNew<verify_page>(path.substr(paths::verify_prefix.size()), *m_users);
	return true;
}

bool northtown_app::try_admin_path(const std::string& path, const std::optional<admin::carried_notice>& carried)
{
	if(path != paths::admin_path && !path.starts_with(paths::admin_prefix))
	{
		return false;
	}

	// A viewer without the capability gets the site's 404 — not a 403, and
	// not a sign-in prompt. Both of those disclose that the surface exists,
	// and the claim page already establishes that this site answers
	// "you may not know" with one indistinguishable response.
	//
	// Returning true rather than false matters: falling through would let a
	// page slugged "admin" answer instead, and seed_loader.cpp reserves that
	// slug precisely so no such page can exist.
	// /admin/accounts and everything under it is gated on manage_users, the
	// capability the account list has always been shown for, rather than on
	// administer_site. The same 404 for anyone else, and for a path under it
	// that no accounts screen answers.
	// The capability half of every gate here is ui::route_verdict_for's,
	// the answer a tick compares, so the two cannot disagree.
	if(path == paths::accounts_path || path.starts_with(std::string{paths::accounts_path} + "/"))
	{
		if(!ui::route_verdict_for(path, m_session).opens)
		{
			show_not_found();
			return true;
		}
		auto ctx    = make_render_context();
		auto screen = admin::render_accounts_screen(path, ctx);
		if(!screen)
		{
			show_not_found();
			return true;
		}
		setTitle("Accounts | Northtown Robotics");
		setInternalPathValid(true);
		m_shell->content()->addWidget(std::move(screen));
		m_shell->set_active("");
		return true;
	}

	const auto access = admin::access_of(m_session);
	// An uploader's only screen is the photo tray; /admin goes there (My
	// account's Site admin and the Admin link both name /admin). Before the
	// route gate, which opens only /admin/photos to an uploader. The change
	// is emitted so handle_path renders it and the address follows.
	if(access == admin::admin_access::uploader && path == paths::admin_path)
	{
		setInternalPath("/admin/photos", true);
		return true;
	}
	if(!ui::route_verdict_for(path, m_session).opens)
	{
		show_not_found();
		return true;
	}

	auto ctx = make_render_context();
	if(carried.has_value())
	{
		ctx.carried_notice = carried->text;
		ctx.carried_focus  = carried->focus_id;
		ctx.carried_note   = carried->note;
	}
	if(auto screen = admin::render_admin_screen(path, ctx); screen)
	{
		// The title is load-bearing: the refusal branch above runs in this same
		// session for anyone who opens /admin before signing in, and without
		// this the dashboard would render under show_not_found()'s "Page not
		// found" title. Measured, not assumed — see the task 8 report.
		setTitle("Site administration | Northtown Robotics");
		// This one is not load-bearing today, and the comment that used to sit
		// here claimed a mechanism Wt does not have. WApplication::changeInternalPath
		// already resets internalPathValid_ to true on every path change, and
		// only WebSession::start and the first-render branch turn it into a 404,
		// so nothing can carry an earlier 404 into this render. Kept for two
		// reasons: every sibling route here does it, so its absence would read
		// as an oversight rather than a decision; and it is what keeps this
		// route correct if anyone ever calls setInternalPathDefaultValid(false).
		setInternalPathValid(true);
		m_shell->content()->addWidget(std::move(screen));
		m_shell->set_active("");
		return true;
	}

	show_not_found();
	return true;
}

bool northtown_app::try_tasks_path(const std::string& path)
{
	if(path != paths::tasks_path && !path.starts_with(paths::tasks_prefix))
	{
		return false;
	}

	// A viewer without the capability gets the site's 404 — not a 403, and
	// not a sign-in prompt. Both of those disclose that the surface exists,
	// exactly as try_admin_path and the claim page already establish.
	//
	// Returning true rather than false matters: falling through would let a
	// page slugged "tasks" answer instead, and paths::claimed_prefixes
	// reserves that slug precisely so no such page can exist.
	//
	// ui::route_verdict_for is the capability half of every task route's
	// gate (the board, settings, the new-task, archive and comment pages),
	// the answer a tick compares; render_tasks_screen still checks what a
	// path names (a task that exists, a review still open).
	if(!ui::route_verdict_for(path, m_session).opens)
	{
		show_not_found();
		return true;
	}

	auto ctx = make_render_context();
	// "Comment on this change" (/tasks/<id>/comment/<n>/<change>): the quote
	// is admin's, asked while this render runs, so `ctx` outlives it.
	const tasks::comment_prefill prefill = [&ctx](const tasks::review_of& review, int number,
	                                              const std::string& change) {
		return admin::review_comment_prefill(ctx, review, number, change);
	};
	if(auto screen = tasks::render_tasks_screen(path, ctx, prefill); screen)
	{
		// Load-bearing for the same reason try_admin_path's is: the refusal
		// branch above runs in this same session for anyone who opens /tasks
		// before signing in, and without this the board would render under
		// show_not_found()'s "Page not found" title.
		setTitle("Task board | Northtown Robotics");
		setInternalPathValid(true);
		m_shell->content()->addWidget(std::move(screen));
		m_shell->set_active("");
		return true;
	}

	show_not_found();
	return true;
}

bool northtown_app::try_notifications_path(const std::string& path)
{
	if(path != paths::notifications_path && !path.starts_with(paths::notifications_prefix))
	{
		return false;
	}

	// The task board's own gate and answer: the site's ordinary 404, never a
	// sign-in prompt or a 403, and true either way, so no page slugged
	// "notifications" can answer (the prefix is in paths::claimed_prefixes).
	// The capability half is ui::route_verdict_for's, as a tick reads it.
	if(!ui::route_verdict_for(path, m_session).opens)
	{
		show_not_found();
		return true;
	}

	auto ctx = make_render_context();
	if(auto screen = tasks::render_notifications_screen(path, ctx); screen)
	{
		// Load-bearing, as in try_tasks_path: the refusal above runs in this
		// same session for anyone who opens the path before signing in.
		setTitle("Notifications | Northtown Robotics");
		setInternalPathValid(true);
		m_shell->content()->addWidget(std::move(screen));
		m_shell->set_active("");
		return true;
	}

	show_not_found();
	return true;
}

bool northtown_app::try_documents_path(const std::string& path)
{
	if(path != paths::documents_path && !path.starts_with(paths::documents_prefix))
	{
		return false;
	}

	// Signed out, or any address under /documents/: the site's ordinary 404,
	// never a sign-in prompt or a 403, and true either way, so no page
	// slugged "documents" can answer (the prefix is in
	// paths::claimed_prefixes). Nothing is mounted under /documents/, which
	// is what lets Wt's httpd hand the bare /documents to the app at all.
	if(!m_session.logged_in || path != paths::documents_path)
	{
		show_not_found();
		return true;
	}

	auto ctx = make_render_context();
	setTitle("Documents | Northtown Robotics");
	setInternalPathValid(true);
	// The reads the Documents link and the bell were drawn from in this
	// event (handle_path's refresh), else read now: one read of the
	// documents per visit. The visit then leaves nothing unseen, so the bell
	// and the link are drawn again from the same counts, not read a third
	// time; a visit the database did not record is read again.
	// A copy: `seen`'s refresh_badge resets m_document_counts.
	m_shell->content()->addNew<documents::documents_view>(ctx, *m_documents, document_counts_now().reads,
	                                                      [this](bool recorded) {
		                                                      if(recorded && m_document_counts)
		                                                      {
			                                                      m_document_counts->unseen = 0;
			                                                      refresh_header_keeping_counts();
			                                                      return;
		                                                      }
		                                                      refresh_badge();
	                                                      });
	m_shell->set_active("");
	return true;
}

bool northtown_app::try_account_path(const std::string& path)
{
	if(!path.starts_with(paths::account_prefix))
	{
		return false;
	}

	// My account's ways in without JavaScript (spec 2026-12-08-google-sign-in):
	// each is Google's, so with Google off nothing answers but the 404.
	std::optional<ui::method_change> change;
	if(path == paths::google_link_path)
	{
		change = ui::method_change::link_google;
	}
	else if(path == paths::google_unlink_path)
	{
		change = ui::method_change::unlink_google;
	}
	else if(path == paths::remove_password_path)
	{
		change = ui::method_change::remove_password;
	}
	const bool google_on = shared_google().load() != nullptr;

	// Signed out, the ordinary 404: never a sign-in prompt, the rule /tasks
	// and /admin follow. True either way, so no page can answer here.
	if(!m_session.logged_in ||
	   (path != paths::change_password_path && path != paths::change_name_path && !(change && google_on)))
	{
		show_not_found();
		return true;
	}

	setInternalPathValid(true);
	m_shell->set_active("");
	if(change)
	{
		// The page itself says when the account's state no longer offers it.
		setTitle(std::string{change == ui::method_change::link_google     ? "Link Google sign-in"
		                     : change == ui::method_change::unlink_google ? "Remove Google sign-in"
		                                                                  : "Remove password"} +
		         " | Northtown Robotics");
		m_shell->content()->addWidget(ui::make_method_change_page(make_render_context(), *change));
		return true;
	}
	if(path == paths::change_name_path)
	{
		// The page itself says when the account may not change its name.
		setTitle("Change name | Northtown Robotics");
		m_shell->content()->addWidget(ui::make_change_name_page(make_render_context()));
		return true;
	}
	setTitle("Change password | Northtown Robotics");
	m_shell->content()->addWidget(ui::make_change_password_page(make_render_context()));
	return true;
}

bool northtown_app::try_attendance_path(const std::string&                          path,
                                        const std::optional<admin::carried_notice>& carried)
{
	if(path != paths::attendance_path && !path.starts_with(paths::attendance_prefix))
	{
		return false;
	}

	// /attendance/terminals: admin-only by ROLE (attendance spec §1), not by
	// a capability, so a coach gets the same 404 a stranger does.
	// /attendance/terminal itself never reaches here: it is a mounted
	// resource, answered before any session.
	const auto route = attendance::parse_route(path);
	if(route.kind == attendance::screen_kind::terminals)
	{
		if(m_session.logged_in && m_session.user_role == auth::role::admin)
		{
			auto ctx = make_render_context();
			if(auto screen = admin::render_terminals_screen(ctx); screen)
			{
				// Load-bearing, as in try_admin_path: the refusal below runs in
				// this same session for anyone who opens the path before
				// signing in.
				setTitle("Attendance terminals | Northtown Robotics");
				setInternalPathValid(true);
				m_shell->content()->addWidget(std::move(screen));
				m_shell->set_active("");
				return true;
			}
		}
		show_not_found();
		return true;
	}

	// Everything else under /attendance (spec §5): attendance::decide says
	// who may see it, and anyone else — signed out, a mentor, a parent, a
	// student opening another's record — gets the ordinary 404, never a
	// sign-in prompt. Never falls through either, so no page slugged
	// "attendance" can answer (the prefix is in paths::claimed_prefixes).
	const auto verdict = attendance::decide(route, m_session);
	if(verdict.what == attendance::decision::kind::redirect)
	{
		// Emits internalPathChanged, so handle_path runs again for the
		// target and renders it; this call has nothing left to draw.
		setInternalPath(verdict.redirect_to, true);
		return true;
	}
	if(verdict.what == attendance::decision::kind::render && route.kind == attendance::screen_kind::schedules)
	{
		// A schedules screen without JavaScript is a page per form, and its
		// toast and focus ride the redirect back, as /admin's do.
		auto ctx = make_render_context();
		if(carried.has_value())
		{
			ctx.carried_notice = carried->text;
			ctx.carried_focus  = carried->focus_id;
			ctx.carried_note   = carried->note;
		}
		if(auto screen = attendance::make_schedules_view(ctx, route); screen)
		{
			setTitle("Schedules | Northtown Robotics");
			setInternalPathValid(true);
			m_shell->content()->addWidget(std::move(screen));
			m_shell->set_active("");
			return true;
		}
		show_not_found();
		return true;
	}
	if(verdict.what == attendance::decision::kind::render)
	{
		auto ctx    = make_render_context();
		auto screen = route.kind == attendance::screen_kind::record ? attendance::make_student_record_view(ctx, route)
		              : route.kind == attendance::screen_kind::correct_day
		                ? attendance::make_correct_day_page(ctx, route)
		                : attendance::make_attendance_view(ctx, route);
		if(screen)
		{
			setTitle("Attendance | Northtown Robotics");
			setInternalPathValid(true);
			m_shell->content()->addWidget(std::move(screen));
			m_shell->set_active("");
			return true;
		}
	}

	show_not_found();
	return true;
}

void northtown_app::show_robot(const robot_entry& robot)
{
	setTitle(robot.name + " | Northtown Robotics");
	// A session reuses one WApplication across internal path changes, so this
	// must be reset after any earlier 404 or the status would stick. show_robot
	// does not go through show_page, so it has to do this itself.
	setInternalPathValid(true);
	m_shell->set_active("");
	// Every image is looked up while robot_page is built.
	live_images images{*m_media};
	m_shell->content()->addNew<robot_page>(robot, images, m_site_url);
}
