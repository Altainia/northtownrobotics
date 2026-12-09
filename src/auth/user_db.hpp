#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/WDateTime.h>

#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "actor.hpp"
#include "claim_token.hpp"
#include "db/immediate_sqlite3.hpp"
#include "display_name.hpp"
#include "password_rules.hpp"
#include "role.hpp"
#include "session_data.hpp"

namespace auth
{
	// Absolute, with no sliding renewal. Deliberately shorter than the 30 days
	// altinf uses: these are high-school students, frequently on shared school
	// computers.
	inline constexpr int session_lifetime_days = 14;

	// Long enough for a member to get to a computer, short enough that a link
	// handed over and forgotten does not stay live for a season.
	inline constexpr int claim_lifetime_days = 7;

	// Same reasoning as claim_lifetime_days: long enough to get to a
	// computer and check mail, short enough that a forgotten link does not
	// stay live for a season.
	inline constexpr int verification_lifetime_days = 7;

	// Why a change to an address failed. Distinct from admin_error because
	// these are a member's own actions on their own account, not an
	// administrator's on someone else's.
	enum class email_error
	{
		none,
		not_found,
		// The actor is neither the account holder nor a manage_users holder.
		not_permitted,
		// The address fails looks_like_an_address (below).
		invalid_address,
	};

	// The one rule for an address a member may save. Deliberately shallow
	// about what an address is: an '@' with something either side, because a
	// regex that decides what a valid address looks like refuses real ones,
	// and the actual proof is that its owner follows the link. But strict
	// about what it may carry: no control character (CR and LF above all),
	// no whitespace, no '<' or '>'. The address is written into the SMTP
	// RCPT command and the To header unescaped — Wt::Mail escapes neither —
	// so a line break in it injects commands, whole messages, through the
	// team's mail account. set_email decides with this; the My account form
	// asks it first only to keep a typo out of its rate limiter.
	bool looks_like_an_address(std::string_view value);

	struct email_state
	{
		std::string address;
		bool        verified{false};
	};

	// What refresh_session() found. Three answers, not two: "this account is
	// gone" is not a refusal, and a caller that folded it into one would leave
	// a tab signed in as a deleted account, merely unable to do the one thing
	// it just tried.
	enum class refresh_result
	{
		// `out.logged_in` was false, so there was no actor to re-read.
		// Nothing was queried and nothing was written.
		not_signed_in,
		// The row is there, and `out` now carries the authority it grants.
		refreshed,
		// No readable row for `out.user_id`: removed, or carrying a
		// role_name this build cannot parse (entry_from_id_locked refuses to
		// guess, and a guess would be a silent change of authority). The
		// caller must SIGN THE SESSION OUT rather than refuse the action —
		// there is no longer an account behind the tab to refuse anything
		// to, and everything else the session still believes it may do is
		// equally unbacked.
		account_gone,
		// The account is fine but THIS browser's sign-in is not: its token
		// row is gone (a password change or a redeemed claim link ended
		// every sign-in), belongs to someone else, or has expired. The
		// caller signs the session out exactly as for account_gone.
		sign_in_ended,
	};

	enum class claim_error
	{
		none,
		invalid_token,
		weak_password,
		// The display name typed with the password was refused: the rules,
		// a name another account holds, or an account without
		// change_own_name. Nothing was written and the token is unspent.
		name_refused,
		// redeem_claim_with_google only: that Google account is linked to
		// another account here. `sentence` says so without naming the other
		// account. Nothing was written and the token is unspent.
		google_taken,
		// redeem_claim_with_google only: Google's answer named no account.
		// Nothing was written and the token is unspent.
		google_missing,
	};

	// What a claim token was minted for. A claim (a new account's link, or
	// one a coach mints) resets the ways in to the one chosen; a reset (by
	// email, begin_password_reset) only replaces a password that exists,
	// keeps a Google link, and cannot be redeemed with Google.
	enum class claim_purpose
	{
		claim,
		reset,
	};

	struct claim_result
	{
		claim_error      error{claim_error::none};
		// Meaningful only when error == weak_password.
		password_problem problem{password_problem::none};
		long long        user_id{0};
		// The name's refusal, as a sentence: always set for name_refused, and
		// for weak_password when the name typed with it was refused too (so
		// the form says both at once); empty otherwise.
		std::string      sentence{};
	};

	// What change_password refused for. `problem` is meaningful only for
	// rejected_new. `busy` is a transaction already open, or the account
	// changing underneath the check.
	enum class change_password_error
	{
		none,
		wrong_current,
		rejected_new,
		no_password,
		busy,
	};

	struct change_password_result
	{
		change_password_error error{change_password_error::none};
		password_problem      problem{password_problem::none};
	};

	// A Google account as Google's answer names it (spec
	// 2026-12-08-google-sign-in, "What links an account"): `sub` is Google's
	// permanent account id, the one thing that links an account; `email` is
	// stored only to show ("Linked to ..."), refreshed at each Google sign-in,
	// and never used to find an account. Both are tier 2: never in a log, a
	// URL, History or an export.
	struct google_identity
	{
		std::string sub;
		std::string email;
	};

	// Why a change to an account's ways in was refused. Each comes with its
	// sentence in credential_result, plain words that never name another
	// account.
	enum class credential_error
	{
		none,
		// No such account (removed underneath the caller).
		not_found,
		// The current password did not match, or there is none to match.
		wrong_password,
		// That Google account is linked to another account here.
		google_taken,
		// Google's answer named no account.
		google_missing,
		// link_google: the account already has a Google link.
		already_linked,
		// The change would leave the account no way to sign in.
		last_credential,
		// The new password breaks a password rule.
		weak_password,
		// A transaction already open, or the account changed underneath.
		busy,
		// A *_proved change: the proof is empty, or the password has changed
		// since it was proved.
		stale_proof,
		// The *_proved writes: the sign-in the
		// proof was made in has ended (its token row is gone, expired, or
		// another account's), asked inside the write.
		signed_out,
	};

	// signed_out's sentence, for a screen whose own re-check still finds a
	// sign-in (a new one, made after the proof).
	inline constexpr std::string_view sign_in_ended_sentence =
	  "Your sign-in ended before the change was made. Nothing was changed. Sign in again and try once more.";

	struct credential_result
	{
		credential_error error{credential_error::none};
		// Empty on success.
		std::string      sentence;
	};

	// The three changes a notice mail reports. (No "set a password": a
	// Google-only account gains one only through a coach's claim link, spec
	// revised 2026-12-08.)
	enum class sign_in_change
	{
		google_linked,
		google_unlinked,
		password_removed,
	};

	// The change as the member did it, for mail::compose_sign_in_changed:
	// "linked a Google account", "unlinked Google", "removed your password".
	std::string_view sign_in_change_words(sign_in_change change);

	// One notice to write: whose account, the verified address it goes to,
	// what changed and when (this user_db's clock).
	struct sign_in_notice
	{
		long long                user_id{0};
		std::string              address;
		sign_in_change           change{sign_in_change::google_linked};
		std::chrono::sys_seconds at;
	};

	// Writes a notice inside the change's own transaction, on the user_db's
	// session (mail::enqueue_on). Installed only when mail is configured.
	using sign_in_notice_writer = std::function<void(Wt::Dbo::Session&, const sign_in_notice&)>;

	struct user_entry
	{
		long long   id{0};
		std::string username;
		std::string display_name;
		role        user_role{role::student};
		// False between creation and claim. Derived from
		// has_usable_credential(), not from the password column, so an
		// account reachable by some future second sign-in method does not
		// read as unclaimed. The name is now narrower than the meaning; the
		// meaning is the one to trust.
		bool        has_password{false};
		// Holds the edit_attendance grant. Already filtered by role: a stored
		// grant on an account that is not a coach or admin reads false here,
		// and so never reaches a session.
		bool        attendance_editor{false};
		// Hold the upload_photos / draft_content grants, filtered by role the
		// same way (student, mentor or parent only).
		bool        photo_uploader{false};
		bool        content_drafter{false};
		// Holds change_own_name (every role may; true unless removed).
		bool        name_self_service{true};
		// Holds create_tasks, filtered by role (student or mentor only).
		bool        task_creator{false};
		// The two ways in, apart (has_password above is "either"): a
		// password is set; a Google account is linked, and the Google
		// address to show beside it (tier 2; empty when unlinked).
		bool        password_set{false};
		bool        google_linked{false};
		std::string google_email;
	};

	// What list_users_with_capability() returns — deliberately NOT
	// user_entry. user_entry also carries username and has_password, and
	// list_users_with_capability is reachable by anyone holding the
	// capability being queried (a student, for `use_task_board`), not just
	// a manage_users holder — handing every such caller the site's complete
	// login-name roster, PLUS which accounts are still unclaimed (exactly
	// what a claim token targets), would be a materially larger surface
	// than the display names a picker needs, for accounts that belong to
	// high-school students. This carries only what a picker can safely show.
	struct capability_holder
	{
		long long   id{0};
		std::string display_name;
	};

	enum class create_error
	{
		none,
		username_taken,
		invalid_username,
		// The actor does not themselves hold manage_users, or the requested
		// role would carry a capability the actor lacks. One code for both,
		// for the reason change_role's admin_error::not_permitted documents.
		not_permitted,
		// The display name is refused by auth::display_name_refusal;
		// create_failure::sentence is its answer.
		invalid_display_name,
		// Another account holds the display name's key;
		// create_failure::sentence is auth::display_name_taken_sentence.
		display_name_taken,
	};

	// Why create_user refused: the code, and for a refused display name the
	// sentence to show, so no caller recomputes the rule's answer. Converts
	// both ways with create_error, so `switch(created.error())` and
	// `created.error() == create_error::x` read as they did.
	struct create_failure
	{
		create_failure(create_error c, std::string s = {}): code{c}, sentence{std::move(s)} {}
		operator create_error() const { return code; }

		create_error code{create_error::none};
		// Set for invalid_display_name and display_name_taken; empty otherwise.
		std::string  sentence;
	};

	struct created_account
	{
		long long   user_id{0};
		// Raw, returned once, never stored. Hand it over out-of-band.
		std::string claim_token;
	};

	enum class admin_error
	{
		none,
		not_found,
		// Removal is always someone else's act.
		self_removal,
		// So is a claim link: whoever is signed in to mint one already sets
		// their own password from My account. actor::system() (the
		// self-service reset) is never refused this; actor::user(0) is
		// refused as not_permitted before this is reached.
		self_claim,
		// Would leave nobody able to administer accounts.
		last_manager,
		// The actor does not themselves hold manage_users.
		not_permitted,
		// The caller already holds a transaction on this session, so the
		// write lock cannot be taken before the last-manager read. Acting
		// anyway would run the guard unprotected, so the call refuses.
		// Call these functions at the top level.
		nested_transaction,
		// The requested role is not one of the five. to_string() answers ""
		// for an out-of-range enumerator, so writing it would store a
		// role_name nothing can parse back — an account left with no
		// resolvable authority and no way back through the admin UI.
		invalid_role,
		// At least one stored role_name does not parse, and the manager count
		// is therefore not trustworthy. Distinct from last_manager on
		// purpose: both refuse the write, but this one tells the operator the
		// cause is a corrupt row rather than a genuine last-manager
		// situation, which is otherwise an hour of looking for the wrong
		// thing. The auth database is hand-edited in lieu of an admin UI for
		// anything below accounts, so this is a real row, not a hypothetical.
		corrupt_role_data,
	};

	// One administrative act. Actors and subjects are ids, never names, so a
	// removed account leaves no trace of who it belonged to.
	struct auth_event_entry
	{
		// The row's id: events are numbered in the order they were recorded.
		long long     id{0};
		long long     actor_id{0};
		long long     subject_id{0};
		std::string   event_type;
		Wt::WDateTime occurred_at;
	};

	// One change to a display name, as Manage's Name history lists it. The
	// actor is an id (0 for the system); a removed actor resolves to
	// auth::removed_member_name like any other.
	struct name_change
	{
		long long     subject_id{0};
		long long     actor_id{0};
		std::string   old_name;
		std::string   new_name;
		Wt::WDateTime at;
	};

	// Selects the read-only constructor below. A distinctly-named tag,
	// never a defaulted bool: a flag defaulting to "do the real setup" is
	// one accidental omitted argument away from silently skipping it for a
	// caller that needed it; a tag a call site must name explicitly is
	// not. See that constructor's own comment for what it skips and why
	// that is safe only for its one intended caller.
	struct read_only_session_lookup_t
	{
	};
	inline constexpr read_only_session_lookup_t read_only_session_lookup{};

	// The only class that touches the auth tables.
	class user_db
	{
	public:
		explicit user_db(const std::string& db_path);

		// verify_session_token only -- no db::migrator::run, no CREATE
		// UNIQUE INDEX. For a per-request, read-only consumer that cannot
		// afford either: attachment_resource.cpp opens one of these on
		// every single request (an httpd worker thread, not a session --
		// see that file's own comment on why a fresh connection per
		// request is required at all), and running schema-setup DDL that
		// many times over, for a database whose schema this constructor
		// never changes, was the actual defect this exists to fix. See
		// user_db.cpp's constructor for the safety argument: it is sound
		// only because a request can never carry a PLAUSIBLE session
		// cookie unless some account already exists, and an account can
		// only exist because some earlier, full user_db already migrated
		// this same file's auth schema -- so by the time this constructor
		// could ever be asked to verify a real token, the tables it reads
		// are already guaranteed to be there.
		user_db(const std::string& db_path, read_only_session_lookup_t);

		// ── Provisioning ──────────────────────────────────────────────────────
		// Creates an account with no password and mints a claim token for it.
		// `by` is the acting user, or actor::system() for --create-admin.
		//
		// The display name goes through auth/display_name_rules.hpp, as every
		// name does: stored normalized, refused as invalid_display_name, or as
		// display_name_taken when another account holds its key.
		//
		// The actor must hold manage_users, re-read from their database row
		// rather than taken from a session_data the caller hands over: a Wt
		// session derives its capability set once at construction and never
		// refreshes it, so a demoted or deleted coach's open tab still
		// believes it may act. Authority is also capped — an actor may not
		// create an account carrying a capability they do not themselves
		// hold.
		std::expected<created_account, create_failure> create_user(const std::string& username,
		                                                         const std::string& display_name,
		                                                         role               user_role,
		                                                         const actor&       by);

		// Replaces any existing claim token for this user, so a re-issued link
		// invalidates the previous one. This is the password-reset path, and
		// the raw token comes back exactly once — the database keeps only its
		// hash.
		//
		// It takes an actor and enforces the same check as create_user for a
		// blunt reason: a re-issued link is a complete takeover of the target
		// account. Without the check, anyone who could reach this call could
		// mint one for the site's admin. `not_found` for an unknown user,
		// `not_permitted` for an actor who may not act (actor::user(0) among
		// them); actor::system() is the self-service reset's.
		//
		// `lifetime_days` exists so expiry is testable without waiting a week;
		// every production caller takes the default.
		std::expected<std::string, admin_error> mint_claim_token(long long    user_id,
		                                                         const actor& by,
		                                                         int       lifetime_days = claim_lifetime_days);

		// The user a valid, unexpired token belongs to. Does NOT consume it:
		// the claim page calls this to decide whether to render its form, and
		// opening a link without finishing must not burn it.
		std::optional<long long> claim_token_user(const std::string& raw_token);

		// What a valid, unexpired token was minted for; nullopt for one that
		// is not. Does not consume it. The claim page offers Google only for a
		// claim.
		std::optional<claim_purpose> claim_token_purpose(const std::string& raw_token);

		// Establish a password and consume the token. The token is consumed only
		// on success — a rejected password leaves the link usable.
		//
		// `display_name`, when given, is the name typed on the claim page.
		// Blank, or normalizing to the stored name, keeps the name. Any other
		// is applied in the same transaction as the password, by the account
		// itself (its history row's actor), under set_display_name's rules:
		// it needs name_self_service, and a refusal (the rules, or a name
		// another account holds) refuses the whole claim as name_refused,
		// writing nothing and leaving the token unspent.
		claim_result redeem_claim(const std::string&         raw_token,
		                          const std::string&         password,
		                          std::optional<std::string> display_name = std::nullopt);

		// Set up the account with Google instead of a password (spec
		// 2026-12-08-google-sign-in, "The claim page"): spends the token,
		// links `google`, applies `display_name` under redeem_claim's rules,
		// removes any password (recording password_removed: a claim resets
		// the ways in to the one chosen), ends every session of the account,
		// and records claimed and google_linked, in one transaction. A Google
		// account linked to another account is google_taken; that and every
		// other refusal write nothing and leave the token unspent.
		claim_result redeem_claim_with_google(const std::string&         raw_token,
		                                      const google_identity&     google,
		                                      std::optional<std::string> display_name = std::nullopt);

		// A signed-in member changes their own password. Order: the new password
		// against the policy FIRST (so no reply depends on whether the current
		// password was guessed right), then the current one at authenticate()'s
		// cost, then the hash outside the write, then one immediate transaction
		// that stores it, deletes every session token of the account except the
		// one hashing to `keep_token_hash`, deletes any outstanding claim link,
		// and records "password_changed". A replacement equal to the current
		// password is accepted.
		//
		// One sign-in per browser (spec addendum): every row of the account
		// whose browser_id is `keep_browser_id` is kept too, so the other tabs
		// of the browser making the change stay signed in. An empty
		// `keep_browser_id` keeps only the hash's row; an empty id never
		// matches another.
		change_password_result change_password(long long          user_id,
		                                       const std::string& keep_token_hash,
		                                       const std::string& keep_browser_id,
		                                       const std::string& current,
		                                       const std::string& replacement);

		// What a reset needs in order to be sent: where it goes, and the link.
		struct reset_request
		{
			std::string address;   // the verified address the link must go to
			std::string raw_token; // the claim token, shown once and never stored
		};

		// Start a self-service password reset for `username`.
		//
		// Takes a USERNAME and no actor, deliberately. The caller is an
		// unauthenticated web form, and it mints as actor::system(), which is
		// exempt from every permission check in this class — so a function
		// taking an id and an actor would be one careless refactor away from
		// letting a visitor mint a takeover link for any account they can
		// name. Here the caller cannot choose a victim and cannot choose an
		// authority.
		//
		// nullopt for EVERY refusal — unknown username, no address on file,
		// address present but unverified — because the caller must not be
		// able to tell them apart, and neither must the person using it.
		//
		// Mints an ordinary claim token: `redeem_claim` already sets a
		// password on an already-claimed account, so Part C reuses the whole
		// mechanism rather than inventing a second one. mint_claim_token
		// already replaces any previous claim token for the account, so
		// asking twice leaves ONE live link rather than two.
		std::optional<reset_request> begin_password_reset(const std::string& username);

		// "Can this person sign in?" — the question every caller should ask
		// instead of testing password_hash directly: a password, or a Google
		// link. A stored link counts even while Google is turned off.
		bool has_usable_credential(long long user_id);

		// True when the account has both a password and a Google link, so
		// either may be removed and leave a way in. remove_password and
		// unlink_google ask it again inside their own write.
		bool can_remove_credential(long long user_id);

		// Whether `password` is the account's current password, at a
		// password check's cost whatever the answer (a dummy verify for an
		// account with none, or no account). Changes nothing. For a proof
		// asked before a change: My account checks it before leaving for
		// Google to link, and before asking "are you sure?" to unlink or
		// remove; each change checks it again inside its own write.
		bool verify_password(long long user_id, const std::string& password);

		// The proof a change takes in place of the password: the stored hash
		// `password` matched (nullopt for a wrong one, no password or no
		// account, at a password check's cost whatever the answer). My account
		// checks the password once, at the press that typed it, and keeps
		// only this, never the password, until the change runs (spec
		// 2026-12-08-google-sign-in, Task 4 fix round 1).
		std::optional<std::string> prove_password(long long user_id, const std::string& password);

		// ── Google (spec 2026-12-08-google-sign-in) ──────────────────────────
		// Every change is proved by the current password; Google is never a
		// proof (spec revised 2026-12-08: Google does not support
		// re-authentication, so it could not tell the owner of a lab
		// computer's still-signed-in browser from a passer-by). A Google-only
		// account gains a password only through a coach's claim link (a reset
		// replaces a password and never adds one). Each change runs in one immediate transaction with its event
		// and its notice (to a verified address only, through the writer
		// below), and the removals re-check "never no way in" inside it.

		// The account linked to this Google account id; nullopt for none (or
		// an empty id).
		std::optional<user_entry> find_by_google(const std::string& sub);

		// Sign in with Google: false for an unlinked (or empty) `sub`, `out`
		// untouched. On success fills `out` as authenticate does, stores
		// Google's current address for the account. Records no event, as a
		// password sign-in records none. Spends no password limiter.
		bool sign_in_google(const google_identity& google, session_data& out);

		// Link a Google account, proved by the current password (an account
		// with none cannot link: wrong_password). A Google account linked to
		// another account is google_taken; an account already linked is
		// already_linked (unlink first). Ends no sign-in. Records
		// google_linked.
		credential_result link_google(long long              user_id,
		                              const std::string&     current_password,
		                              const google_identity& google);

		// Unlink Google, proved by the current password; last_credential
		// unless a password is set and Google linked. Ends every sign-in of
		// the account but `keep_token_hash`'s and `keep_browser_id`'s, by
		// change_password's rule. Records google_unlinked.
		credential_result unlink_google(long long          user_id,
		                                const std::string& keep_token_hash,
		                                const std::string& keep_browser_id,
		                                const std::string& current_password);

		// Remove the password, proved by that password (wrong_password for a
		// wrong one, or on an account with none, at a password check's cost
		// either way); last_credential unless Google is linked too, asked
		// again inside the write, as is that the password is still the one
		// checked. Ends every other sign-in by change_password's rule.
		// Records password_removed.
		credential_result remove_password(long long          user_id,
		                                  const std::string& keep_token_hash,
		                                  const std::string& keep_browser_id,
		                                  const std::string& current_password);

		// The three changes above, proved by prove_password's answer in
		// place of the password: each compares it with the stored hash inside
		// its own write, and refuses an empty one or one the password has
		// changed since as stale_proof. Each also requires keep_token_hash
		// (the proof's sign-in) to name a live sign-in of the account, inside
		// the write, and refuses as signed_out when it does not. Otherwise the
		// same rules, events, notices and sign-ins ended.
		credential_result link_google_proved(long long              user_id,
		                                     const std::string&     keep_token_hash,
		                                     const std::string&     proved_hash,
		                                     const google_identity& google);
		credential_result unlink_google_proved(long long          user_id,
		                                       const std::string& keep_token_hash,
		                                       const std::string& keep_browser_id,
		                                       const std::string& proved_hash);
		credential_result remove_password_proved(long long          user_id,
		                                         const std::string& keep_token_hash,
		                                         const std::string& keep_browser_id,
		                                         const std::string& proved_hash);

		// Called for each of the three changes above, inside its transaction,
		// when the account has a verified address. Unset (the default, and
		// with mail off): no notice. A writer that throws is logged and the
		// change still commits: mail is optional, the change is not.
		void set_sign_in_notice_writer(sign_in_notice_writer writer);

		// The clock a notice's time reads. The system clock by default; tests
		// fix it.
		void set_clock(std::function<std::chrono::sys_seconds()> now);

		// ── Email ─────────────────────────────────────────────────────────────
		// An address is optional and never prompted for. Setting one always
		// leaves it UNVERIFIED, and clears any outstanding verification token
		// — otherwise a link minted for the previous address would verify the
		// new one.
		email_error set_email(long long user_id, const std::string& address, const actor& by);
		email_error remove_email(long long user_id, const actor& by);

		// What the member's own screen shows: the address as typed, and
		// whether it has been proved.
		email_state email_for(long long user_id);

		// What a SENDER asks. Empty unless an address is present AND verified:
		// unverified and absent are the same answer, because a claim link is a
		// complete account takeover and mailing one to an unproved address
		// hands the account over.
		std::optional<std::string> verified_email(long long user_id);

		// The raw token, returned once and never stored — only its SHA-256 is.
		// Mirrors mint_claim_token exactly, including the actor check: the
		// holder themselves, or a manage_users holder, exactly as set_email
		// requires. Without it, anyone able to call mint and redeem could
		// flip ANY account's currently-typed address to verified with nobody
		// having read mail at it — and a verified address is exactly what
		// password reset trusts.
		//
		// expected_address must match the account's CURRENT address or this
		// refuses with invalid_address and mints nothing. set_email() and
		// this call are separate transactions, so two sessions on the same
		// account can interleave — A:set(X), B:set(Y), A:mint — without this
		// check A's mint would capture Y (the account's address by the time
		// it runs) but the caller believes it just minted a link for X, and
		// hands that link to X's mailbox: the reader at X follows it and
		// verifies Y, an address X's owner never read mail at. Passing the
		// address the caller itself just set closes that window.
		std::expected<std::string, email_error> mint_verification_token(long long user_id, const actor& by,
		                                                                const std::string& expected_address);

		// True when the token was current and its address still matches the
		// one on the account. Single use: the row is removed on success.
		bool redeem_verification(const std::string& raw_token);

		// ── Sign-in ───────────────────────────────────────────────────────────
		// Fills `out` and returns true on success. On failure `out` is left
		// untouched. A wrong password and an unknown username are
		// indistinguishable to the caller AND take comparable time.
		bool authenticate(const std::string& username, const std::string& password, session_data& out);

		// Pays the same lookup-and-bcrypt-verify cost as a failed
		// authenticate() call, without ever filling a session or revealing
		// whether the password was actually correct. For a caller that has
		// already decided to reject the attempt (the sign-in widget, once
		// its rate limiter says no) but must not let that decision show up
		// as a fast response: a plain early return there would make "the
		// window is closed" answer in microseconds while every genuine
		// failure pays bcrypt's ~300ms, and that gap is a stopwatch an
		// attacker can read to learn exactly when to resume guessing.
		void pay_authentication_cost(const std::string& username, const std::string& password);

		// ── Sessions ──────────────────────────────────────────────────────────
		// Returns the raw token to put in the cookie; stores only its SHA-256.
		// `lifetime_days` exists for the same testing reason as above.
		std::string create_session_token(long long user_id, int lifetime_days = session_lifetime_days);

		// For a session that has just signed in: mints a token for
		// `out.user_id`, recorded against `out.browser_id`, sets
		// `out.token_hash` to match, returns the raw token.
		std::string create_session_token(session_data& out, int lifetime_days = session_lifetime_days);

		// Sets `out.token_hash` on success. Never touches `out.browser_id`:
		// a session's browser id is its own request's cookie (or the one it
		// just minted), never a token row's.
		bool verify_session_token(const std::string& raw_token, session_data& out);

		// "What may this person do RIGHT NOW?" — re-reads the actor's row by
		// `out.user_id` and overwrites `out.user_role` and `out.capabilities`
		// with what it says — the role's set, plus edit_attendance when the
		// account holds that grant, so a grant removed by an admin is gone
		// from an open tab at its next refresh.
		//
		// This exists because a Wt session derives its authority ONCE, when
		// northtown_app is constructed, and never again: an account demoted
		// or removed by another administrator kept every screen and every
		// control it had a moment earlier for as long as the tab stayed open.
		// The store classes below auth — content_db and task_db — hold no
		// capability knowledge by design, so the re-read has to happen here
		// and be called by the layer that decides.
		//
		// Deliberately NOT verify_session_token(): that one re-hashes the raw
		// cookie and re-checks expiry, which is a different question ("is
		// this token still good?") and more work. This one asks only about
		// authority, and takes no token at all.
		//
		// It re-reads `prefs` (the Dates and times setting) too, so a save in
		// another tab reaches this one at its next navigation.
		//
		// A signed-out session is left completely alone — see
		// refresh_result::not_signed_in. So are `username`, `display_name`
		// and `user_id`: identity is verify_session_token()'s business, and a second
		// path that quietly rewrote it would be a second answer to who is
		// signed in.
		refresh_result refresh_session(session_data& out);

		// Sign-out. Deletes the stored row, so a copied cookie dies here rather
		// than at expiry. Silently does nothing for an unknown token.
		void delete_session_token(const std::string& raw_token);

		// The explicit Sign out (spec addendum, "one sign-in per browser"):
		// deletes the row hashing to `token_hash` and every row, of any
		// account, whose browser_id is `browser_id`, in one write — signing
		// out signs this browser out. An empty `browser_id` deletes only the
		// hash's row; an empty `token_hash` (not signed in) deletes nothing.
		// The other tabs of the browser find their sign-in ended at their
		// next navigation or press.
		void end_browser_sign_in(const std::string& token_hash, const std::string& browser_id);

		// ── Reads ─────────────────────────────────────────────────────────────
		std::optional<user_entry> find_user(const std::string& username);
		std::optional<user_entry> find_user_by_id(long long user_id);
		// Ordered by username. Reading the roster is an administrative act
		// like any other, so it takes an actor and returns an empty vector
		// for one who may not: a session whose authority was revoked while
		// it was open must not keep enumerating accounts. actor::user(0) is
		// refused like any stranger.
		std::vector<user_entry>   list_users(const actor& by);
		// Every account whose role currently grants `cap`, ordered by
		// username — id and display name only, see capability_holder above.
		// Gated on `by` holding `cap` themselves, not on manage_users
		// the way list_users() is: manage_users and use_task_board are held
		// by disjoint sets of roles (a student holds the latter, never the
		// former), so gating this on manage_users would leave a student
		// unable to see their own teammates — the very account this exists
		// to let self-assign at all. The actor is re-read from the actor's
		// own row at call time, exactly as list_users()'s comment states the
		// property for: a session whose authority was revoked while it was
		// open must not keep enumerating accounts. actor::user(0) gets nobody.
		//
		// Answers from the ROLE alone, so it throws std::logic_error for
		// capability::edit_attendance — a per-person grant no role holds, for
		// which a role-only answer would silently be "nobody". Ask
		// is_attendance_editor(), or the session's capabilities, instead.
		std::vector<capability_holder> list_users_with_capability(const actor& by, capability cap);
		std::size_t               user_count();
		// How many accounts hold manage_users. The last-manager guard reads this.
		std::size_t               manager_count();

		int schema_version();

		// ── Administration ────────────────────────────────────────────────────
		admin_error change_role(long long user_id, role new_role, const actor& by);

		// Hard delete: the user row, its session tokens, its claim tokens and
		// its name history, in one transaction. auth_event rows survive and
		// reference ids only.
		admin_error remove_user(long long user_id, const actor& by);

		// Each hook is called, in the order added, with a user id AND this
		// user_db's own session, inside remove_user's transaction, before the
		// user row goes. A list rather than one slot because two domains
		// keep per-person rows: the task board's assignments
		// (tasks::purge_assignments_on) and the contact inbox's read marks
		// (contact_db::purge_reads_of). Installed by the application, once
		// per user_db (northtown_app holds one per session), so that
		// src/auth never depends on src/tasks or src/contact — auth is the
		// lower layer, and a cycle would make either module untestable on
		// its own. src/auth still knows only
		// Wt::Dbo::Session, which it already depends on, so passing it here
		// adds no new dependency.
		//
		// They run inside the removal's transaction deliberately: an
		// assignment that outlived its account would point at nobody, and a
		// purge that ran after a failed removal would strip a live account's
		// work. Either all of it happens or none does — a hook that throws
		// rolls the whole removal back.
		//
		// The session, not just the id: remove_user has already taken this
		// connection's write lock (BEGIN IMMEDIATE) by the time this fires,
		// and in production every database class shares one file (see
		// src/main.cpp) — a hook that opened a second connection to write
		// its purge would try to promote that connection's read lock to a
		// write lock while THIS connection still held it, which SQLite
		// refuses immediately rather than waiting out: a guaranteed
		// deadlock, not a delay, and remove_user would throw instead of
		// returning admin_error. Running the purge on the session handed
		// here keeps it on the ONE connection that already holds the lock.
		void add_removal_hook(std::function<void(long long user_id, Wt::Dbo::Session& session)> hook);

		// change_role's equivalent of add_removal_hook, with the same reasons
		// for the list, the session and the transaction: each hook is called,
		// in the order added, inside change_role's transaction, on this
		// user_db's own session, after the role has been written (and after
		// a grant the new role may not hold has been cleared). A hook that
		// throws rolls the whole change back.
		//
		// Called only for a change that took effect and actually changed the
		// role: a refusal runs nothing, and neither does choosing the role an
		// account already has. Not called either when the OLD role does not
		// parse — there is no `from` to report, and change_role refusing to
		// guess one is the same rule entry_from_id_locked keeps.
		//
		// Attendance installs one: an account leaving the student role loses
		// its attendance number (attendance spec §2).
		void add_role_change_hook(
		  std::function<void(long long user_id, role from, role to, Wt::Dbo::Session& session)> hook);

		// ── The attendance-editor grant ───────────────────────────────────────
		// edit_attendance is a per-person grant, not part of any role (see
		// capability.hpp). True when it took effect.
		//
		// Refused unless the actor's ROLE is admin — checked against the role,
		// re-read from the actor's row, not against a capability and not
		// against the session: no capability distinguishes admin from coach,
		// on purpose. The system has no row and no role, so it is
		// refused too. Refused as well unless the target exists and its role
		// is coach or admin (auth::may_hold_attendance_grant), for granting
		// and removing alike — change_role already clears the grant from
		// every other role, so there is nothing on such an account to remove.
		//
		// Takes the write lock first, like change_role, so a concurrent
		// demotion of the target cannot slip between the role check and the
		// write. Refuses inside a caller's transaction for the same reason.
		bool set_attendance_editor(const actor& by, long long user_id, bool granted);

		// Whether this account holds the grant now. False for an unknown
		// account, and for a stored grant on a role that may not hold one.
		bool is_attendance_editor(long long user_id);

		// ── The photo and drafting grants (drafts spec §1) ────────────────────
		// upload_photos and draft_content are per-person grants, not part of
		// any role. True when it took effect. Unlike the attendance grant,
		// the actor needs only manage_users (re-read from their row), and
		// the target must be a student, mentor or parent
		// (auth::may_hold_content_grant). Write lock first, refused inside a
		// caller's transaction, like set_attendance_editor. draft_content
		// implies upload_photos in the session set; the two are stored apart.
		bool set_photo_uploader(const actor& by, long long user_id, bool granted);
		bool set_content_drafter(const actor& by, long long user_id, bool granted);

		// ── Display names (accounts names and task grant spec) ────────────────
		// Sets the account's display name through auth/display_name_rules.hpp:
		// normalized, then refused with display_name_refusal's sentence, or
		// with auth::display_name_taken_sentence when another account holds
		// its key. The key's unique index is what answers the taken name,
		// inside this write, so two people saving one name at once cannot both
		// have it.
		//
		// `by` may change their own name only while holding change_own_name
		// (name_self_service), and anyone else's only holding manage_users,
		// re-read from their row; actor::system() may change any. Under the
		// write lock, and refused inside a caller's transaction. A change
		// writes one name_history row in the same transaction; a name that
		// normalizes to the one stored writes nothing and succeeds.
		// On success, the name as stored (normalized).
		std::expected<std::string, std::string> set_display_name(const actor& by, long long subject_id,
		                                                         std::string_view name);

		// Every change to this account's name, newest first.
		std::vector<name_change> name_history(long long subject_id);

		// The change_own_name grant. The actor needs manage_users (re-read
		// from their row), and may not give or remove it on their own account;
		// the target may be any role. True when it took effect. Records
		// name_permission_given / name_permission_removed.
		bool set_name_self_service(const actor& by, long long user_id, bool granted);

		// The create_tasks grant. The actor needs manage_users, and the target
		// must be a student or mentor (auth::may_hold_task_grant). True when it
		// took effect. Records task_grant_given / task_grant_removed.
		bool set_task_creator(const actor& by, long long user_id, bool granted);

		// The account's Dates and times setting. Written whole, under the
		// write lock taken before the read. False for an unknown account. The
		// caller updates its own session_data::prefs: this does not reach
		// into any session.
		bool set_display_prefs(long long user_id, const display_prefs& prefs);

		// The account's saved Dates and times setting, read outside any
		// session (the task digest, whose reader has no browser). The
		// defaults, display_prefs{}, for an unknown account.
		display_prefs display_prefs_of(long long user_id);

		// Whether a backend transaction is currently open on this
		// connection.
		bool in_transaction() const;

		// Transaction-mode inspection, for tests: whether a transaction
		// opened IMMEDIATE or deferred is invisible from every return
		// value, and that difference is the whole correctness argument for
		// the last-manager guard.
		bool has_pending_immediate_request() const;
		bool last_transaction_was_immediate() const;

		// Opens a transaction on this user_db's own session. For a caller
		// that must compose several user_db calls atomically — and for the
		// tests that verify change_role and remove_user refuse when one is
		// open.
		//
		// Three things about it are not what a reader of Wt::Dbo::Transaction
		// would assume, so none of them are left implicit:
		//
		//  1. Destroying a scope WITHOUT calling commit() rolls back. This
		//     deliberately inverts Wt::Dbo::Transaction, whose destructor
		//     commits unless an exception is in flight — a scope whose owner
		//     returned early would otherwise persist its partial work
		//     silently.
		//  2. The transaction is DEFERRED, so change_role() and remove_user()
		//     refuse with admin_error::nested_transaction inside one, and
		//     whatever writes the scope does perform take SQLite's write lock
		//     only at the first write rather than at BEGIN. It composes calls
		//     atomically; it does not confer the guarded functions' locking.
		//  3. Scopes do NOT nest: the constructor throws std::logic_error if
		//     a transaction is already open on this connection. Wt's
		//     Transaction::commit() is a no-op for an inner transaction and
		//     leaves it active, so an inner scope's destructor would roll the
		//     OUTER scope's work back after its own commit() had already
		//     returned to a caller who believed it succeeded.
		class transaction_scope
		{
		public:
			// Throws std::logic_error if db.in_transaction() is already true.
			explicit transaction_scope(user_db& db);
			~transaction_scope();
			transaction_scope(const transaction_scope&)            = delete;
			transaction_scope& operator=(const transaction_scope&) = delete;

			void commit();

		private:
			// Runs before m_transaction exists, so the nesting refusal can
			// throw without a half-built Wt::Dbo::Transaction destructing on
			// the way out and tearing down the caller's transaction — the
			// exact damage the refusal is there to prevent.
			static std::unique_ptr<Wt::Dbo::Transaction> open_on(user_db& db);

			std::unique_ptr<Wt::Dbo::Transaction> m_transaction;
		};

		// Oldest first.
		std::vector<auth_event_entry> events_for(long long subject_id);

		// How many accounts have a Google link and no password: those with
		// no way in while Google is off. A count only (startup's warning).
		std::size_t google_only_count();

		// The newest auth_event row's id, any account's; 0 with none.
		long long latest_event_id();

		// Runs `body` inside one immediate write transaction on this
		// user_db's session, so the user_db calls it makes (each then an
		// ordinary nested transaction) read and write as one. Commits when
		// `body` answers true, rolls back otherwise (an exception rolls back
		// and goes on). False without calling `body` when a transaction is
		// already open on this connection.
		bool in_one_write(const std::function<bool()>& body);

		// Present for tests and for operational inspection.
		std::size_t session_token_count();
		std::size_t claim_token_count();
		// Same purpose as the two above, added alongside remove_user's third
		// purge loop: a count is what actually proves the orphaned row is
		// gone, where redeem_verification() alone cannot — it already
		// returns false once the account row itself is gone, whether or not
		// the token row was ever purged.
		std::size_t verification_token_count();

	private:
		enum class person_grant
		{
			photo_uploader,
			content_drafter,
			name_self_service,
			task_creator,
		};
		// create_user's write, once the username and name have been checked:
		// its own transaction, so a refusal from the key's unique index has
		// rolled back before create_user answers it.
		std::expected<created_account, create_failure> create_user_attempt(const std::string& username,
		                                                                 const std::string& name,
		                                                                 role               user_role,
		                                                                 const actor&       by);
		// set_display_name's write, for the same reason.
		std::expected<std::string, std::string> set_display_name_attempt(const actor&       by,
		                                                                 long long          subject_id,
		                                                                 const std::string& name);
		// mint_claim_token's body, minting for `purpose`: the public one mints
		// claims, begin_password_reset a reset.
		std::expected<std::string, admin_error> mint_claim_token_for(long long     user_id,
		                                                             const actor&  by,
		                                                             int           lifetime_days,
		                                                             claim_purpose purpose);
		// redeem_claim's body, for the same reason: a name the key's index
		// refuses throws out of its write, which has rolled back (password,
		// token and all) before redeem_claim answers name_refused.
		// The three *_proved writes, and the
		// password-taking forms, which have no sign-in to require (their
		// callers are tests and pass none): `require_sign_in` asks, inside
		// the write, that keep_token_hash still names a live sign-in of
		// user_id's.
		credential_result link_google_write(long long user_id, const std::string& keep_token_hash,
		                                    const std::string& proved_hash, const google_identity& google,
		                                    bool require_sign_in);
		credential_result unlink_google_write(long long user_id, const std::string& keep_token_hash,
		                                      const std::string& keep_browser_id, const std::string& proved_hash,
		                                      bool require_sign_in);
		credential_result remove_password_write(long long user_id, const std::string& keep_token_hash,
		                                        const std::string& keep_browser_id, const std::string& proved_hash,
		                                        bool require_sign_in);
		bool sign_in_live_locked(long long user_id, const std::string& token_hash);

		claim_result redeem_claim_attempt(const std::string&                raw_token,
		                                  const std::string&                password,
		                                  const std::optional<std::string>& display_name);
		claim_result redeem_claim_with_google_attempt(const std::string&                raw_token,
		                                              const google_identity&            google,
		                                              const std::optional<std::string>& display_name);
		// The checks both ways of claiming make before any write, in the
		// caller's read transaction: the token and its account, the password
		// when one is given (nullptr for Google), and the typed name. A
		// refusal is the whole answer; otherwise the account and the name to
		// write, if any.
		struct claim_precheck
		{
			std::optional<claim_result> refusal;
			long long                   user_id{0};
			std::optional<std::string>  new_name;
		};
		claim_precheck precheck_claim_locked(const std::string&                raw_token,
		                                     const std::string*                password,
		                                     const std::optional<std::string>& display_name);
		// Deletes every session row of the account except `keep_token_hash`'s
		// and every row of `keep_browser_id` (non-empty). change_password's rule.
		void end_other_sign_ins_locked(long long          user_id,
		                               const std::string& keep_token_hash,
		                               const std::string& keep_browser_id);
		// Hands a notice to the writer when one is installed and the account's
		// address is verified. Inside the change's transaction.
		void notify_locked(long long user_id, sign_in_change change);
		std::chrono::sys_seconds now() const;

		// The one body of set_photo_uploader, set_content_drafter,
		// set_name_self_service and set_task_creator: the actor holds
		// manage_users, the target's role may hold the grant, and a change is
		// recorded. Each grant's rule is a row in user_db.cpp's table.
		bool set_person_grant(const actor& by, long long user_id, bool granted, person_grant which);

		// After a correct sign-in, replaces a hash stored under the old
		// shared salt (auth::has_shared_salt) with a fresh one, if it is
		// still the hash that was checked. Outside any transaction; never
		// throws, and a failure only waits for the next sign-in.
		void rehash_shared_salt(long long user_id, const std::string& old_hash, const std::string& password);

		// Assumes the caller holds a transaction.
		std::optional<user_entry> entry_from_id_locked(long long user_id);
		// has_usable_credential()'s body. Every in-class caller is already
		// inside a transaction, so this is the one with the logic and the
		// public function is the wrapper. Assumes the caller holds a
		// transaction.
		bool                      has_usable_credential_locked(long long user_id);
		// The password checked for a change: not_found, wrong_password, or
		// none with the stored hash it matched in `proved`.
		credential_result proof_for_change(long long user_id, const std::string& password, std::string& proved);
		// Writes by.stored_id(): 0 for the system, as auth_event has always stored it.
		void                      record_event_locked(const actor&       by,
		                                              long long          subject_id,
		                                              const std::string& event_type);
		// The unexpired claim row for a raw token, or an unset ptr. Assumes the
		// caller holds a transaction.
		Wt::Dbo::ptr<claim_token_record> claim_row_locked(const std::string& raw_token);
		// Populate `out` from a user id. Assumes the caller holds a transaction.
		bool fill_session_locked(long long user_id, session_data& out);
		// Both create_session_token overloads: the row, recorded against
		// `browser_id` (empty for the user_id overload, which has no session).
		std::string mint_session_token(long long user_id, int lifetime_days, const std::string& browser_id);
		// How many accounts other than `excluding` (nullopt counts all) can
		// manage users, and how many rows could not be read at all. Assumes
		// the caller holds a transaction. The second number is
		// what lets a caller tell "nobody else manages" apart from "the answer
		// is unreliable because a role_name does not parse" — see change_role.
		struct manager_tally
		{
			std::size_t managers{0};
			std::size_t unparseable{0};
		};
		manager_tally manager_tally_locked(std::optional<long long> excluding);
		std::size_t   manager_count_locked(std::optional<long long> excluding);
		// Whether `by` may perform an administrative act. actor::system()
		// (--create-admin, the self-service reset) is always permitted without
		// a user row to look up; a user actor whose id is not positive never
		// is. Assumes the caller holds a transaction.
		bool actor_is_permitted_locked(const actor& by);
		// Whether `by` currently holds `cap` themselves — the general
		// form of actor_is_permitted_locked, which is exactly this check
		// hardcoded to capability::manage_users. list_users_with_capability
		// uses this keyed on the SAME capability it is listing holders of,
		// so a caller can only enumerate accounts holding a capability they
		// hold themselves. actor::system() is permitted unconditionally, and
		// a non-positive user id refused, as in actor_is_permitted_locked.
		// Assumes the caller holds a transaction. Role-only, so it throws
		// std::logic_error for capability::edit_attendance, exactly as
		// list_users_with_capability does.
		bool actor_holds_capability_locked(const actor& by, capability cap);
		// `actor_id`'s own capability set, or nullopt if the actor cannot be
		// resolved (unknown, removed, or an unparseable role) -- an empty
		// set is a legitimate answer (e.g. a student) and must not be
		// confused with "no such actor". Takes a user's id: callers handle
		// actor::system() themselves, since it has no row and therefore no
		// capability ceiling of its own. Assumes the caller
		// holds a transaction.
		std::optional<capability_set> actor_capabilities_locked(long long actor_id);

		Wt::Dbo::Session  m_dbo;
		// Non-owning: m_dbo owns the real connection via setConnection(). Lets
		// change_role() and remove_user() request BEGIN IMMEDIATE for just
		// their own transaction, without changing locking behaviour for
		// every other (read-only) transaction on this connection.
		db::immediate_sqlite3* m_conn{nullptr};
		std::vector<std::function<void(long long, Wt::Dbo::Session&)>> m_removal_hooks;
		std::vector<std::function<void(long long, role, role, Wt::Dbo::Session&)>> m_role_change_hooks;
		sign_in_notice_writer                                                   m_notice_writer;
		std::function<std::chrono::sys_seconds()>                               m_clock;
	};

	// Lowercase ASCII letters, digits, and '.', '-', '_'; 1-64 characters.
	// Usernames appear in URLs and in printed claim links, so anything needing
	// escaping is refused rather than encoded.
	bool valid_username(const std::string& username);

	// ── Naming an actor on screen ─────────────────────────────────────────

	// A user id as a person reads it, resolved against this store.
	//
	// Seven widgets each carried their own copy of this two-line lookup, and
	// an eighth used a different fallback string. See auth/display_name.hpp
	// for the vocabulary and for why it lives in a header of its own.
	std::string display_name_for(user_db& users, long long user_id);
} // namespace auth
