#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "auth/google_sign_in.hpp"
#include "auth/user_db.hpp"
#include "widgets/form_field.hpp"

// Redeem a claim link and establish a credential.
//
// The page's job is "finish setting up this account", and it is done when
// user_db::has_usable_credential() becomes true — not when a password is set.
// With Google on and a claim (never a reset) link, it offers both ways: a
// password, or Google (redeem_claim_with_google). The display name field is
// shared by both and comes before either.
class claim_page: public Wt::WContainerWidget
{
public:
	// on_redeemed runs after a successful claim, before the done state is
	// built: the app signs this tab out of whatever account it shows, since the
	// claimed account's other sign-ins have just been ended.
	//
	// `google`, when set (render_context::google), offers "or set up with
	// Google" (auth::claim_google_first) for a claim token. A claim with
	// Google hands its sign-in to the finish step, which only the pressing
	// browser can take, landing on My account; a password claim signs nobody
	// in.
	//
	// `browser_id` is the browser id of the session showing the page
	// (session_data::browser_id); a Google press is bound to it, so one
	// posted into this session from another browser is refused (login CSRF).
	claim_page(const std::string& raw_token, auth::user_db& users, std::function<void()> on_redeemed,
	           const auth::google_sign_in* google = nullptr, std::string browser_id = {});
	~claim_page() override;

	// What a press of "or set up with Google" came to (auth::google_attempt),
	// in the Wt session that pressed: the token and the name typed before
	// leaving for Google are this widget's, so they survive the redirect
	// with or without JavaScript. Public so tests can answer for Google.
	void google_answered(const auth::google_answer& answer);

private:
	// Every one of the three states below opens with this and nothing else
	// may. The page rebuilds itself in place — clear() then build_X() — so a
	// heading added once in the constructor survives only until the first
	// rebuild, which is how the invalid-token branch came to render a page
	// with no <h1> at all. Making the heading each state's own first line
	// removes the possibility rather than the instance.
	void add_heading();
	void build_invalid();
	void build_form(long long user_id);
	// What the done state says: a password set; a claim with Google on its
	// way to the finish step; or one that cannot sign in from here.
	enum class done_kind
	{
		password,
		google_finishing,
		google_sign_in,
	};
	void build_done(done_kind done);
	// "or set up with Google" pressed: keeps the typed name, then leaves for
	// Google (a full-page redirect, never Wt's popup).
	void start_google();
	// Hides the summary and every field's error before a new attempt.
	void clear_errors();
	// A claim's outcome, by either way: the done state (signed in after a
	// claim with Google), the invalid state, or the refusal.
	void answer(const auth::claim_result& result, done_kind done);
	// Forgets the form's parts before a rebuild destroys them.
	void reset_form();
	// Says a refused claim in the summary (and on the fields at fault). The
	// token is unspent, the typed name kept, the password cleared.
	void show_refusal(const auth::claim_result& result);
	// The name to send with a claim: what the field holds, unless it is the
	// name the page was drawn with (once normalized), which is no choice.
	std::optional<std::string> typed_name() const;

	std::string                                    m_raw_token;
	auth::user_db&                                 m_users;
	std::function<void()>                          m_on_redeemed;
	const auth::google_sign_in*                    m_google{nullptr};
	// The browser id a Google press is bound to (the constructor's).
	std::string                                    m_browser_id;
	// The form's parts, while the form is shown; null otherwise.
	Wt::WText*                                     m_summary{nullptr};
	std::optional<form_field>                      m_password;
	std::optional<form_field>                      m_name;
	std::string                                    m_rendered_name;
	// Google's answer to the last press, held until the next press or this
	// page's end (never destroyed by a rebuild: the answer that rebuilds is
	// its own); and the name typed when it was pressed.
	std::unique_ptr<auth::google_attempt>          m_attempt;
	std::optional<std::string>                     m_google_name;
};
