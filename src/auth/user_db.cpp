#include "user_db.hpp"

#include <Wt/Auth/HashFunction.h>
#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WException.h>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "auth/accounts_revision.hpp"
#include "auth/auth_schema.hpp"
#include "auth/display_name_change.hpp"
#include "auth/display_name_rules.hpp"
#include "auth/password_hash.hpp"
#include "auth/random_token.hpp"
#include "auth/verification_token.hpp"
#include "auth_event.hpp"
#include "claim_token.hpp"
#include "db/immediate_transaction.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"
#include "password_rules.hpp"
#include "session_token.hpp"
#include "tasks/board_revision.hpp"
#include "user.hpp"

namespace
{
	// tasks::raise_board_revision when it goes out of scope, after the
	// write's transaction (auth::raise_accounts_revision_on_exit's rule): a
	// display name is on the board's cards, as an assignee's initials.
	struct raise_board_revision_on_exit
	{
		raise_board_revision_on_exit()                                               = default;
		raise_board_revision_on_exit(const raise_board_revision_on_exit&)            = delete;
		raise_board_revision_on_exit& operator=(const raise_board_revision_on_exit&) = delete;
		~raise_board_revision_on_exit() { tasks::raise_board_revision(); }
	};

	// This function hashes tokens on both sides of the comparison — minting and
	// verifying — so a failure that silently returned "" would make every
	// presented token match a stored "" digest: an authentication bypass, not
	// merely an unredeemable link. Throwing is the only safe response.
	std::string sha256_hex(const std::string& input)
	{
		std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
		unsigned int                               length = 0;
		if(EVP_Digest(input.data(), input.size(), hash.data(), &length, EVP_sha256(), nullptr) != 1)
		{
			throw std::runtime_error{"auth: EVP_Digest failed; refusing to trust an unhashed token"};
		}
		return auth::to_hex(hash.data(), length);
	}

	// A real bcrypt hash of a value nobody can supply, verified against when the
	// username does not exist so the failure path costs the same as a genuine
	// wrong password. Computed once, lazily: bcrypt at cost 12 is expensive
	// enough that doing it per-request would itself be a denial-of-service
	// lever.
	const std::string& dummy_password_hash()
	{
		static const std::string hash = auth::hash_password("there is no account with this username");
		return hash;
	}

	// bcrypt verify of `password` against a stored hash, false (never a throw)
	// for one it cannot parse: a hand-edited or truncated hash is a real
	// possibility (docs/known-issues.md), and verify() throws on it. When it
	// does, `*error` (if given) receives the reason, for the caller to log.
	// One place, so authenticate, pay_authentication_cost and change_password
	// cost and fail alike.
	bool verify_stored_hash(const std::string& password, const std::string& stored_hash,
	                        std::string* error = nullptr)
	{
		const Wt::Auth::BCryptHashFunction bcrypt{12};
		try
		{
			return bcrypt.verify(password, "", stored_hash);
		}
		catch(const Wt::WException& e)
		{
			if(error != nullptr)
			{
				*error = e.what();
			}
			return false;
		}
	}

	// Declared BEFORE a function's transaction guard, so it is destroyed
	// AFTER it: when a removal or role-change hook throws, the guard rolls
	// the database back first, and this then throws away what the session's
	// object cache still holds.
	//
	// Without it the rollback is only half of one. Wt::Dbo keeps every edit
	// made in a failed transaction — flushed or not — queued for the next
	// flush (MetaDbo::doTransactionDone re-marks a rolled-back save as
	// NeedsSave), so the NEXT transaction on this session wrote it anyway: a
	// role change, or an account removal, that threw, rolled back, and then
	// happened on the following query.
	class discard_on_unwind
	{
	public:
		explicit discard_on_unwind(Wt::Dbo::Session& session): m_session{session} {}
		discard_on_unwind(const discard_on_unwind&)            = delete;
		discard_on_unwind& operator=(const discard_on_unwind&) = delete;
		~discard_on_unwind()
		{
			if(std::uncaught_exceptions() > m_in_flight)
			{
				// Never throws: already unwinding, a second exception would
				// terminate. Also drops a new row a failed flush left queued.
				db::forget_failed_write(m_session);
			}
		}

	private:
		Wt::Dbo::Session& m_session;
		int               m_in_flight{std::uncaught_exceptions()};
	};

	// Whether a Dbo failure is the display name key's unique index refusing a
	// second account the same key. The ONE place that question is asked:
	// create_user and set_display_name turn a yes into the taken-name answer,
	// and rethrow anything else. SQLite says "UNIQUE constraint failed:
	// auth_user.display_name_key", inside Wt's "Sqlite3: <statement>: ...".
	bool is_display_name_clash(const Wt::Dbo::Exception& e)
	{
		return std::string_view{e.what()}.find("UNIQUE constraint failed: auth_user.display_name_key") !=
		       std::string_view::npos;
	}

	// The same question for the Google id's unique index: that Google
	// account is linked to another account.
	bool is_google_clash(const Wt::Dbo::Exception& e)
	{
		return std::string_view{e.what()}.find("UNIQUE constraint failed: auth_user.google_sub") !=
		       std::string_view::npos;
	}

	// Never names the other account: whether a Google account is linked
	// elsewhere is all it says.
	constexpr std::string_view google_taken_sentence =
	  "That Google account is already linked to another account here. Nothing was changed.";
	constexpr std::string_view wrong_password_sentence = "That isn't your current password.";
	constexpr std::string_view google_missing_sentence =
	  "Google didn't say which account signed in. Nothing was changed.";
	constexpr std::string_view already_linked_sentence = "Unlink the Google account first.";
	constexpr std::string_view not_found_sentence      = "Your account could not be found. Nothing was changed.";
	constexpr std::string_view busy_sentence           = "Nothing was changed. Try again in a moment.";
	constexpr std::string_view stale_proof_sentence =
	  "Your password has changed since you entered it. Nothing was changed. Enter your current password again.";
	constexpr std::string_view last_credential_sentence =
	  "You need both a password and a linked Google account to remove one of them. Nothing was changed.";

	auth::credential_result refused(auth::credential_error error, std::string_view sentence)
	{
		return auth::credential_result{error, std::string{sentence}};
	}

	// Both ways in present: the one rule can_remove_credential and every
	// removal ask.
	bool both_credentials(const user_record& user)
	{
		return !user.password_hash.empty() && user.google_sub.has_value();
	}

	// The one write of a new display name, inside the caller's write
	// transaction, once its authority and the rules have answered: the row
	// and its key, flushed BEFORE the history row exists, so a taken key
	// throws here with nothing new in the session for the rollback to miss;
	// then the history row, `by` as its actor. set_display_name and
	// redeem_claim (where the account acts as itself) both write through it.
	void write_display_name_locked(Wt::Dbo::Session& session, Wt::Dbo::ptr<user_record>& subject,
	                               const auth::actor& by, const std::string& name)
	{
		const auto old_name                = subject->display_name;
		subject.modify()->display_name     = name;
		subject.modify()->display_name_key = auth::display_name_key(name);
		session.flush();

		auto change        = std::make_unique<display_name_change_record>();
		change->subject_id = subject.id();
		change->actor_id   = by.stored_id();
		change->old_name   = old_name;
		change->new_name   = name;
		change->changed_at = Wt::WDateTime::currentDateTime();
		session.add(std::move(change));
	}

	// Runs a hook list, and when a hook throws, flushes what it left queued
	// before letting the exception go on to the transaction guard.
	//
	// discard_on_unwind is not enough on its own for a hook's rows. A hook
	// that add()s an object and then throws leaves a NEW object in the
	// session's dirty set: it was never flushed, so it belongs to no
	// transaction, the rollback does not reach it, and discardUnflushed()
	// (which re-reads loaded objects) does not either. The next query's
	// autoflush then inserted it — a row from a hook whose whole change was
	// rolled back. Flushing here puts it inside the transaction that is about
	// to roll back, and Wt::Dbo prunes a rolled-back new object.
	//
	// The flush is best-effort: if it fails too (the hook threw over a row
	// the database refuses), the original exception is the one worth
	// reporting, and the transaction still rolls back.
	template<class Run>
	void run_hooks(Wt::Dbo::Session& session, Run&& run)
	{
		try
		{
			run();
		}
		catch(...)
		{
			try
			{
				session.flush();
			}
			catch(...)
			{
			}
			throw;
		}
	}

	// list_users_with_capability and actor_holds_capability_locked answer
	// from the ROLE alone. For edit_attendance, which no role holds, that
	// answer is always "nobody" — silently wrong rather than refused. So they
	// refuse it outright.
	void refuse_per_person_capability(auth::capability cap, const char* where)
	{
		if(cap == auth::capability::edit_attendance)
		{
			throw std::logic_error{std::string{"auth: "} + where +
			                       " answers from the role, and no role holds edit_attendance; ask "
			                       "user_db::is_attendance_editor, or read the session's capabilities"};
		}
		if(cap == auth::capability::upload_photos || cap == auth::capability::draft_content ||
		   cap == auth::capability::change_own_name || cap == auth::capability::create_tasks)
		{
			throw std::logic_error{std::string{"auth: "} + where +
			                       " answers from the role, and no role holds upload_photos, "
			                       "draft_content, change_own_name or create_tasks; read the session's "
			                       "capabilities"};
		}
	}

	// What a session may do: the role's set, plus each per-person grant the
	// account holds (edit_attendance, the content grants, change_own_name and
	// create_tasks). The ONE place the two are combined, so
	// sign-in, a restored cookie and refresh_session cannot disagree.
	//
	// Not used by actor_capabilities_locked, and that is the point: the
	// create_user / change_role ceiling is the actor's ROLE set alone, so a
	// granted coach may still create an admin and an ungranted admin may still
	// create a coach (attendance spec §1).
	auth::capability_set session_capabilities(const auth::user_entry& entry)
	{
		auto caps = auth::capabilities_for(entry.user_role);
		if(entry.attendance_editor)
		{
			caps |= auth::to_set(auth::capability::edit_attendance);
		}
		// entry's flags are already filtered by role (entry_from_id_locked).
		if(entry.content_drafter)
		{
			caps |= auth::to_set(auth::capability::draft_content) | auth::to_set(auth::capability::upload_photos);
		}
		if(entry.photo_uploader)
		{
			caps |= auth::to_set(auth::capability::upload_photos);
		}
		if(entry.name_self_service)
		{
			caps |= auth::to_set(auth::capability::change_own_name);
		}
		if(entry.task_creator)
		{
			caps |= auth::to_set(auth::capability::create_tasks);
		}
		return caps;
	}
} // namespace

namespace
{
	// The transaction every user_db write runs in: BEGIN IMMEDIATE when no
	// transaction is open on this connection, so the write lock is taken
	// before the first read rather than on the first write.
	//
	// Why it matters, measured: a deferred transaction that has read takes a
	// SHARED lock, and when it later tries to write while another connection
	// holds RESERVED, SQLite refuses the upgrade with SQLITE_BUSY AT ONCE --
	// it does not wait out the busy timeout, because waiting could deadlock.
	// Wt::Dbo throws that as "database is locked", the event handler's
	// exception is fatal to the Wt session, and the press is simply lost: a
	// claim, or an account creation, that never happened and never said so.
	// A full e2e run logged it four times on redeem_claim alone. BEGIN
	// IMMEDIATE waits its turn under the busy timeout instead.
	//
	// Inside a transaction a caller already opened (transaction_scope, the
	// tests' nesting), it is an ordinary nested Transaction: the outer one
	// owns the locking, as it always did.
	class write_transaction
	{
	public:
		write_transaction(db::immediate_sqlite3& connection, Wt::Dbo::Session& session):
		  m_immediate{db::begin_immediate(connection, session)}
		{
			if(!m_immediate)
			{
				m_nested.emplace(session);
			}
		}

		write_transaction(const write_transaction&)            = delete;
		write_transaction& operator=(const write_transaction&) = delete;

		void commit()
		{
			if(m_immediate)
			{
				m_immediate->commit();
			}
			else
			{
				m_nested->commit();
			}
		}

	private:
		std::optional<db::immediate_transaction> m_immediate;
		std::optional<Wt::Dbo::Transaction>      m_nested;
	};
} // namespace

namespace auth
{
	bool valid_username(const std::string& username)
	{
		if(username.empty() || username.size() > 64)
		{
			return false;
		}
		for(const unsigned char c: username)
		{
			const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
			if(!allowed)
			{
				return false;
			}
		}
		return true;
	}

	// northtown_app holds one user_db, and therefore one connection, per
	// session (see the comment on create_user's check-then-insert above). Two
	// managers acting at the same instant can each open a deferred
	// transaction, each read manager_count_locked() before either writes, and
	// both see enough managers remaining — the exact lockout the guard exists
	// to prevent. change_role() and remove_user() close that window with
	// db::immediate_sqlite3 (src/db/immediate_sqlite3.hpp) — see that header
	// for the full mechanism. Only those two ask for BEGIN IMMEDIATE, and
	// only for the transaction they are about to open; every other
	// transaction on this connection — every read, and provisioning writes
	// like create_user — keeps the cheaper deferred BEGIN.
	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_auth(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			// open_domain, not setConnection/mapClass/run by hand: it is what
			// keeps createTables() from running ahead of the migrator and
			// stranding this domain at version 0 — see db/open.hpp. A fresh
			// database gets every table below from createTables(), which builds
			// only MAPPED classes, so every auth table is mapped here.
			db::open_domain(
			  session, std::move(conn), "auth",
			  [](Wt::Dbo::Session& session) {
				  session.mapClass<user_record>("auth_user");
				  session.mapClass<session_token_record>("auth_session_token");
				  session.mapClass<claim_token_record>("auth_claim_token");
				  session.mapClass<auth_event_record>("auth_event");
				  session.mapClass<verification_token_record>("auth_verification_token");
				  session.mapClass<display_name_change_record>("auth_display_name_change");
			  },
			  auth_migrations());

			// create_user's check-then-insert is not atomic: northtown_app will hold
			// one user_db per session (Task 9), so two concurrent creations of the
			// same username can each see zero rows before either commits. The index
			// is the real guarantee; the application-level check above it stays
			// because it is what produces the typed create_error::username_taken
			// that the tests and the admin UI depend on.
			{
				Wt::Dbo::Transaction t{session};
				session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_auth_user_username ON auth_user (username)");
				// The display name key's index has no application-level check
				// above it: it is the answer.
				session.execute(std::string{"CREATE UNIQUE INDEX IF NOT EXISTS "} + display_name_key_index +
				                " ON auth_user (display_name_key)");
				// One Google account, one site account, over the linked rows only.
				session.execute(google_sub_index_sql);
				t.commit();
			}
		}
	} // namespace

	namespace
	{
		// The auth v2 step. The rows it flips are read first, so each gets the
		// auth_event a set_person_grant would write, by the system: drafting
		// removed, and uploading given only where it was not already held.
		void take_drafting_from_parents(Wt::Dbo::Session& session)
		{
			using flipped   = std::tuple<long long, int>;
			const auto rows = session
			                    .query<flipped>("select id, photo_uploader from auth_user where role_name = "
			                                    "'parent' and content_drafter = 1")
			                    .resultList();
			const std::vector<flipped> ids{rows.begin(), rows.end()};
			session.execute("update auth_user set content_drafter = 0, photo_uploader = 1 "
			                "where role_name = 'parent' and content_drafter = 1");
			const auto now    = Wt::WDateTime::currentDateTime();
			const auto record = [&](long long subject, const char* type) {
				auto e         = std::make_unique<auth_event_record>();
				e->actor_id    = actor::system().stored_id();
				e->subject_id  = subject;
				e->event_type  = type;
				e->occurred_at = now;
				session.add(std::move(e));
			};
			for(const auto& [id, uploader]: ids)
			{
				record(id, "content_drafter_revoked");
				if(uploader == 0)
				{
					record(id, "photo_uploader_granted");
				}
			}
		}
	} // namespace

	std::vector<db::migrator::migration> auth_migrations()
	{
		// The auth domain's first schema change, and a data one: drafting is a
		// student's or a mentor's grant, so a parent who held it holds uploading
		// instead (which drafting included). A statement over rows, so a second
		// run finds nothing to flip. Drafts and working copies are in another
		// domain and are not touched.
		return {db::migrator::migration{.version = 2,
		                                .description =
		                                  "a parent no longer holds the drafting grant; uploading photos instead",
		                                .apply = take_drafting_from_parents}};
	}

	user_db::user_db(const std::string& db_path): m_shared{db_path, "auth", open_auth} {}

	// See user_db.hpp's own comment on this constructor and on
	// read_only_session_lookup_t for the full safety argument. In short:
	// no db::migrator::run, no CREATE UNIQUE INDEX, and only the two
	// tables verify_session_token actually reads mapped -- claim_token_record
	// and auth_event_record are deliberately absent, since every method
	// that would touch them is a write path this constructor is not for.
	namespace
	{
		// Once per thread for each database (db/shared_connection.hpp).
		void open_auth_read_only(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
		{
			// NOT db::open_domain, and the difference is deliberate: this
			// overload never migrates. It maps the two tables a session lookup
			// reads and nothing else, on a database the full constructor has
			// already created. Running the migrator from here would have a
			// read-only helper deciding the auth schema's version.
			session.setConnection(std::move(conn));
			session.mapClass<user_record>("auth_user");
			session.mapClass<session_token_record>("auth_session_token");
		}
	} // namespace

	user_db::user_db(const std::string& db_path, read_only_session_lookup_t):
	  m_shared{db_path, "auth:read-only", open_auth_read_only}
	{
	}

	std::int64_t user_db::accounts_revision()
	{
		return accounts_revision_now();
	}

	int user_db::schema_version()
	{
		return db::migrator::current_version(dbo(), "auth");
	}

	std::optional<user_entry> user_db::entry_from_id_locked(long long user_id)
	{
		const auto r = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!r)
		{
			return std::nullopt;
		}

		const auto parsed = role_from_string(r->role_name);
		if(!parsed.has_value())
		{
			// A role this build does not know about. Refusing to guess is the
			// point: coercing it to a default would silently change what this
			// person can do.
			std::cerr << "auth: user id " << user_id << " has unknown role '" << r->role_name
			          << "'; treating the account as unreadable\n";
			return std::nullopt;
		}

		user_entry entry;
		entry.id           = r.id();
		entry.username     = r->username;
		entry.display_name = r->display_name;
		entry.user_role    = *parsed;
		// Through has_usable_credential_locked, not r->password_hash: this
		// flag drives the admin list's "claim link not yet used" marker, so
		// testing the password column directly would have shown an account
		// that can already sign in by some other means as unclaimed the day a
		// second sign-in method lands. Recorded in known-issues.md as a
		// landmine; routed here so it is not one.
		entry.has_password = has_usable_credential_locked(user_id);
		// Filtered by role here, once, so no reader can honour a grant left on
		// an account that may not hold one (a hand-edited row, or a demotion
		// that raced an older build). change_role clears it on the way out.
		entry.attendance_editor = r->attendance_editor && may_hold_attendance_grant(*parsed);
		entry.photo_uploader    = r->photo_uploader && may_hold_upload_grant(*parsed);
		entry.content_drafter   = r->content_drafter && may_hold_draft_grant(*parsed);
		entry.name_self_service = r->name_self_service;
		entry.task_creator      = r->task_creator && may_hold_task_grant(*parsed);
		entry.password_set      = !r->password_hash.empty();
		entry.google_linked     = r->google_sub.has_value();
		entry.google_email      = entry.google_linked ? r->google_email : std::string{};
		return entry;
	}

	void user_db::record_event_locked(const actor& by, long long subject_id, const std::string& event_type)
	{
		auto e         = std::make_unique<auth_event_record>();
		e->actor_id    = by.stored_id();
		e->subject_id  = subject_id;
		e->event_type  = event_type;
		e->occurred_at = Wt::WDateTime::currentDateTime();
		dbo().add(std::move(e));
	}

	std::expected<created_account, create_failure> user_db::create_user(const std::string& username,
	                                                                    const std::string& display_name,
	                                                                    role user_role, const actor& by)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(!valid_username(username))
		{
			return std::unexpected{create_error::invalid_username};
		}
		const auto name = normalize_display_name(display_name);
		if(auto refusal = display_name_refusal(name))
		{
			return std::unexpected{create_failure{create_error::invalid_display_name, std::move(*refusal)}};
		}

		// The key's unique index refuses a taken name inside the insert. The
		// attempt runs to the end of its transaction inside the try, so the
		// rollback has happened (and discard_on_unwind has emptied the
		// session) by the time the refusal is answered.
		try
		{
			return create_user_attempt(username, name, user_role, by);
		}
		catch(const Wt::Dbo::Exception& e)
		{
			if(!is_display_name_clash(e))
			{
				throw;
			}
			return std::unexpected{
			  create_failure{create_error::display_name_taken, std::string{display_name_taken_sentence}}};
		}
	}

	std::expected<created_account, create_failure> user_db::create_user_attempt(const std::string& username,
	                                                                            const std::string& name,
	                                                                            role user_role, const actor& by)
	{
		// Before the transaction, so it is destroyed after it: see
		// discard_on_unwind.
		const discard_on_unwind discard{dbo()};
		write_transaction       t{conn(), dbo()};

		// Authority first, before the username is even looked up: an actor
		// who may not create accounts must not be able to use this call as an
		// oracle for which usernames exist.
		//
		// This is the same shape as change_role() and remove_user(), and for
		// the same reason — the actor's authority is re-derived from their
		// database row here, never taken from the session_data the widget
		// holds. northtown_app fills that struct once in its constructor and
		// never refreshes it, so an account demoted or deleted mid-session
		// keeps a stale capability set (and a rendered admin panel) until the
		// tab is reloaded. Delete and role-change already refuse such an
		// actor; creation did not, which made it the one remaining way for a
		// revoked session to mint itself a fresh admin account and re-enter
		// with full authority.
		if(!actor_is_permitted_locked(by))
		{
			return std::unexpected{create_error::not_permitted};
		}

		// And the ceiling: an actor may not create an account holding a
		// capability they lack. Capability-derived, not role-named, exactly
		// as in change_role() — and, like that check, completely inert while
		// manage_users is the only capability (coach and admin hold identical
		// sets). actor::system() has no row and therefore
		// no ceiling; actor_is_permitted_locked() let it through above, so it
		// must be skipped here too.
		if(const auto id = by.user_id(); id.has_value())
		{
			const auto actor_caps = actor_capabilities_locked(*id);
			// Cannot be nullopt: actor_is_permitted_locked() just resolved
			// the same row. Checked anyway so a future edit to either
			// function cannot turn this into a silent grant.
			if(!actor_caps.has_value() || (capabilities_for(user_role) & ~*actor_caps) != 0)
			{
				return std::unexpected{create_error::not_permitted};
			}
		}

		if(dbo().find<user_record>().where("username = ?").bind(username).resultValue())
		{
			return std::unexpected{create_error::username_taken};
		}

		auto u              = std::make_unique<user_record>();
		u->username         = username;
		u->display_name     = name;
		u->display_name_key = display_name_key(name);
		u->password_hash    = ""; // set on claim, not here
		u->role_name        = std::string{to_string(user_role)};
		u->created_at       = Wt::WDateTime::currentDateTime();

		const auto ptr = dbo().add(std::move(u));
		// Flush so the auto-generated id is populated before the claim token
		// references it — Dbo only flushes before a query or a commit.
		dbo().flush();

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<claim_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = ptr.id();
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(claim_lifetime_days);
		dbo().add(std::move(token));

		record_event_locked(by, ptr.id(), "created");

		t.commit();

		return created_account{ptr.id(), raw};
	}

	std::optional<user_entry> user_db::find_user(const std::string& username)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           r = dbo().find<user_record>().where("username = ?").bind(username).resultValue();
		if(!r)
		{
			return std::nullopt;
		}
		return entry_from_id_locked(r.id());
	}

	std::optional<user_entry> user_db::find_user_by_id(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		return entry_from_id_locked(user_id);
	}

	std::optional<capability_set> user_db::session_capabilities_of(long long user_id)
	{
		const auto entry = find_user_by_id(user_id);
		if(!entry.has_value())
		{
			return std::nullopt;
		}
		return session_capabilities(*entry);
	}

	std::vector<user_entry> user_db::list_users(const actor& by)
	{
		Wt::Dbo::Transaction t{dbo()};

		std::vector<user_entry> out;
		// Read-only, but still an administrative act: the roster is every
		// member's name and username. Same re-read-from-the-row check as the
		// three writing calls, so a session whose authority went away cannot
		// keep enumerating it. An empty roster is the honest answer for an
		// actor who may not see one — there is no error channel here, and a
		// caller who may not read the list has nothing to distinguish.
		if(!actor_is_permitted_locked(by))
		{
			return out;
		}

		for(const auto& r: dbo().find<user_record>().orderBy("username").resultList())
		{
			if(auto entry = entry_from_id_locked(r.id()); entry.has_value())
			{
				out.push_back(std::move(*entry));
			}
		}
		return out;
	}

	std::vector<capability_holder> user_db::list_users_with_capability(const actor& by, capability cap)
	{
		// Refuses edit_attendance through actor_holds_capability_locked,
		// below — the first thing it calls, before any row is read.
		Wt::Dbo::Transaction t{dbo()};

		std::vector<capability_holder> out;
		// Re-read from the actor's OWN row at call time, exactly as
		// list_users()'s comment states the property for: a session whose
		// authority was revoked (demoted, or the account removed) while it
		// was open must not keep enumerating accounts. session_data's own
		// capability set is filled once at sign-in and never refreshed
		// (fill_session_locked, below), so this check — not that cached
		// value — is what actually catches a since-revoked session.
		if(!actor_holds_capability_locked(by, cap))
		{
			return out;
		}

		for(const auto& r: dbo().find<user_record>().orderBy("username").resultList())
		{
			// Resolved through entry_from_id_locked() so a row with an
			// unparseable role is skipped rather than guessed at, exactly as
			// list_users() does — then narrowed to id/display_name only
			// (capability_holder's own header comment explains why: this is
			// reachable by any holder of `cap`, not just a manage_users
			// holder, so it must not hand out username or has_password).
			auto entry = entry_from_id_locked(r.id());
			if(entry.has_value() && can(capabilities_for(entry->user_role), cap))
			{
				out.push_back(capability_holder{entry->id, entry->display_name});
			}
		}
		return out;
	}

	std::size_t user_db::user_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return static_cast<std::size_t>(dbo().find<user_record>().resultList().size());
	}

	user_db::manager_tally user_db::manager_tally_locked(std::optional<long long> excluding)
	{
		manager_tally tally;
		for(const auto& r: dbo().find<user_record>().resultList())
		{
			if(excluding.has_value() && r.id() == *excluding)
			{
				continue;
			}
			const auto parsed = role_from_string(r->role_name);
			if(!parsed.has_value())
			{
				// Counted, not ignored. A row whose role does not parse might
				// have been a manager; the count below cannot know, and a
				// caller about to refuse on the strength of that count needs
				// to be told it is unreliable rather than handed a confident
				// zero.
				++tally.unparseable;
				continue;
			}
			if(can(capabilities_for(*parsed), capability::manage_users))
			{
				++tally.managers;
			}
		}
		return tally;
	}

	std::size_t user_db::manager_count_locked(std::optional<long long> excluding)
	{
		return manager_tally_locked(excluding).managers;
	}

	std::size_t user_db::manager_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return manager_count_locked(std::nullopt);
	}

	std::optional<capability_set> user_db::actor_capabilities_locked(long long actor_id)
	{
		const auto row = dbo().find<user_record>().where("id = ?").bind(actor_id).resultValue();
		if(!row)
		{
			// An unknown or already-removed actor: nullopt, not an empty set.
			// An empty set is what a real, resolvable actor with no
			// capabilities (e.g. a student) has, and the two must not read
			// the same to a caller.
			return std::nullopt;
		}

		const auto parsed = role_from_string(row->role_name);
		if(!parsed.has_value())
		{
			return std::nullopt;
		}
		return capabilities_for(*parsed);
	}

	bool user_db::actor_is_permitted_locked(const actor& by)
	{
		return actor_holds_capability_locked(by, capability::manage_users);
	}

	bool user_db::actor_holds_capability_locked(const actor& by, capability cap)
	{
		refuse_per_person_capability(cap, "actor_holds_capability_locked (and list_users_with_capability)");
		// The system (--create-admin, the self-service reset) is permitted
		// with no user row behind it.
		if(by.is_system())
		{
			return true;
		}
		// A user id that names no row by construction (a signed-out
		// session's 0) is refused before any lookup. It once meant the
		// system; it must never again.
		if(!by.is_valid_user())
		{
			return false;
		}

		const auto caps = actor_capabilities_locked(*by.user_id());
		return caps.has_value() && can(*caps, cap);
	}

	Wt::Dbo::ptr<claim_token_record> user_db::claim_row_locked(const std::string& raw_token)
	{
		if(raw_token.empty())
		{
			return {};
		}

		const auto row =
		  dbo().find<claim_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(!row)
		{
			return {};
		}
		if(row->expires_at < Wt::WDateTime::currentDateTime())
		{
			return {};
		}
		return row;
	}

	std::expected<std::string, admin_error> user_db::mint_claim_token(long long user_id, const actor& by,
	                                                                  int lifetime_days)
	{
		return mint_claim_token_for(user_id, by, lifetime_days, claim_purpose::claim);
	}

	std::expected<std::string, admin_error> user_db::mint_claim_token_for(long long user_id, const actor& by,
	                                                                      int lifetime_days, claim_purpose purpose)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		write_transaction t{conn(), dbo()};

		// Before the user lookup, for create_user's reason: an actor who may
		// not act must not learn from the response which ids exist.
		//
		// This check was not merely missing, it was not yet load-bearing —
		// nothing in production called this function at all. The moment the
		// Members page grew a "New claim link" button, it became the single
		// most dangerous call in this class: a fresh claim link is a complete
		// takeover of whatever account it names, so an unchecked one would
		// have let any manage_users holder mint a link for the site admin's
		// account and walk in as them. No capability ceiling is needed on top
		// of the actor check, because minting grants no new authority — the
		// target keeps the role it already had.
		if(!actor_is_permitted_locked(by))
		{
			return std::unexpected{admin_error::not_permitted};
		}
		// After the permission check, so one's own id answers as any other
		// does for an actor who may not act. Before the lookup, since one's
		// own id is never news.
		if(by.user_id() == user_id)
		{
			return std::unexpected{admin_error::self_claim};
		}

		if(!dbo().find<user_record>().where("id = ?").bind(user_id).resultValue())
		{
			return std::unexpected{admin_error::not_found};
		}

		// One live claim link per account. Re-issuing is the password-reset
		// path, and a reset that left the previous link working would not be
		// much of a reset.
		for(auto row: dbo().find<claim_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<claim_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = user_id;
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(lifetime_days);
		token->purpose    = purpose == claim_purpose::reset ? "reset" : "claim";
		dbo().add(std::move(token));

		// Every other administrative act leaves a row; this one did not,
		// which was harmless while it had no callers and is not now. Handing
		// someone a link that takes over an account is exactly the kind of
		// act the trail exists to record. Ids only, as everywhere here.
		record_event_locked(by, user_id, "claim_reissued");

		t.commit();
		return raw;
	}

	std::optional<claim_purpose> user_db::claim_token_purpose(const std::string& raw_token)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           row = claim_row_locked(raw_token);
		if(!row)
		{
			return std::nullopt;
		}
		return row->purpose == "reset" ? claim_purpose::reset : claim_purpose::claim;
	}

	std::optional<long long> user_db::claim_token_user(const std::string& raw_token)
	{
		Wt::Dbo::Transaction t{dbo()};

		const auto row = claim_row_locked(raw_token);
		if(!row)
		{
			return std::nullopt;
		}
		if(row->purpose == "reset")
		{
			// A reset replaces a password and never adds one, so a reset link
			// for an account with none (removed since the link was sent) is
			// no link: the claim page says so at once rather than after a
			// password is chosen. redeem_claim refuses it the same way, and
			// neither spends it.
			const auto user = dbo().find<user_record>().where("id = ?").bind(row->user_id).resultValue();
			if(!user || user->password_hash.empty())
			{
				return std::nullopt;
			}
		}
		return row->user_id;
	}

	claim_result user_db::redeem_claim(const std::string& raw_token, const std::string& password,
	                                   std::optional<std::string> display_name)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp),
		// and a renamed member's initials on a board's cards.
		const raise_accounts_revision_on_exit raise_after;
		const raise_board_revision_on_exit    raise_board_after;

		try
		{
			return redeem_claim_attempt(raw_token, password, display_name);
		}
		catch(const Wt::Dbo::Exception& e)
		{
			if(!is_display_name_clash(e))
			{
				throw;
			}
			return claim_result{claim_error::name_refused, password_problem::none, 0,
			                    std::string{display_name_taken_sentence}};
		}
	}

	user_db::claim_precheck user_db::precheck_claim_locked(const std::string& raw_token, const std::string* password,
	                                                       const std::optional<std::string>& display_name)
	{
		claim_precheck out;
		const auto     row = claim_row_locked(raw_token);
		if(!row)
		{
			out.refusal = claim_result{claim_error::invalid_token, password_problem::none, 0};
			return out;
		}
		const auto user = dbo().find<user_record>().where("id = ?").bind(row->user_id).resultValue();
		if(!user)
		{
			// The account was deleted between minting and redemption.
			out.refusal = claim_result{claim_error::invalid_token, password_problem::none, 0};
			return out;
		}
		if(row->purpose == "reset" && user->password_hash.empty())
		{
			// A reset replaces a password and never adds one: a link minted
			// before the password was removed is no link now, and stays
			// unspent (begin_password_reset's rule, the final review's I1).
			out.refusal = claim_result{claim_error::invalid_token, password_problem::none, 0};
			return out;
		}
		// The password and the name typed with it are both judged here,
		// and a refusal of either says what is wrong with both, so a member
		// fixes the form in one round. Nothing is written on any of them:
		// the token is not consumed, and the same link still works.
		const auto problem = password != nullptr ? check_password(*password, user->username) : password_problem::none;

		// Blank, or the stored name once normalized, keeps the name;
		// anything else must pass set_display_name's rules before the
		// bcrypt is spent on it. Its authority first, as there: an account
		// without change_own_name learns nothing about which names are
		// taken. The page shows no field to such an account, so this
		// answers a forged post.
		std::string name_sentence;
		if(display_name.has_value())
		{
			auto name = normalize_display_name(*display_name);
			if(!name.empty() && name != user->display_name)
			{
				if(!user->name_self_service)
				{
					name_sentence = std::string{display_name_by_coach_sentence};
				}
				else if(auto refusal = display_name_refusal(name))
				{
					name_sentence = std::move(*refusal);
				}
				else if(problem != password_problem::none &&
				        dbo()
				            .query<int>("select count(1) from auth_user where display_name_key = ? and id <> ?")
				            .bind(auth::display_name_key(name))
				            .bind(user.id())
				            .resultValue() > 0)
				{
					// Read only to be reported beside the weak password, which
					// stops the claim before the write. Otherwise the key's
					// unique index answers in the write, as everywhere.
					name_sentence = std::string{display_name_taken_sentence};
				}
				else
				{
					out.new_name = std::move(name);
				}
			}
		}
		if(problem != password_problem::none)
		{
			out.refusal = claim_result{claim_error::weak_password, problem, 0, std::move(name_sentence)};
			return out;
		}
		if(!name_sentence.empty())
		{
			out.refusal = claim_result{claim_error::name_refused, password_problem::none, 0, std::move(name_sentence)};
			return out;
		}
		out.user_id = row->user_id;
		return out;
	}

	claim_result user_db::redeem_claim_attempt(const std::string& raw_token, const std::string& password,
	                                           const std::optional<std::string>& display_name)
	{
		// The checks and the bcrypt first, in a read-only transaction of
		// their own: the hash takes a quarter of a second, and holding the
		// write lock through it would make every other writer wait that long
		// (and one waiting past the busy timeout fails). The write below
		// re-reads the token and the account, so a link spent or an account
		// removed meanwhile is still refused.
		claim_precheck checked;
		{
			Wt::Dbo::Transaction read{dbo()};
			checked = precheck_claim_locked(raw_token, &password, display_name);
		}
		if(checked.refusal)
		{
			return *checked.refusal;
		}
		const auto hash = hash_password(password);

		// Before the transaction, so it is destroyed after it: see
		// discard_on_unwind. A taken name throws out of the write below.
		const discard_on_unwind discard{dbo()};
		write_transaction       t{conn(), dbo()};

		auto row = claim_row_locked(raw_token);
		if(!row || row->user_id != checked.user_id)
		{
			return claim_result{claim_error::invalid_token, password_problem::none, 0};
		}
		auto user = dbo().find<user_record>().where("id = ?").bind(row->user_id).resultValue();
		if(!user)
		{
			return claim_result{claim_error::invalid_token, password_problem::none, 0};
		}
		// Asked again inside the write: the password may have been removed
		// since the read above.
		if(row->purpose == "reset" && user->password_hash.empty())
		{
			return claim_result{claim_error::invalid_token, password_problem::none, 0};
		}

		// The name first, in this one transaction with the password and the
		// token: a refusal here (the permission removed meanwhile, or the
		// key's unique index throwing for a name taken since the read) rolls
		// back everything, and the link still works. The account is its own
		// actor: the history reads "by themselves".
		if(checked.new_name.has_value() && *checked.new_name != user->display_name)
		{
			if(!user->name_self_service)
			{
				return claim_result{claim_error::name_refused, password_problem::none, 0,
				                    std::string{display_name_by_coach_sentence}};
			}
			write_display_name_locked(dbo(), user, actor::user(user.id()), *checked.new_name);
		}

		user.modify()->password_hash = hash;

		// Read before the row is removed: a removed Dbo object is not one to
		// read from.
		const long long   user_id = row->user_id;
		const std::string purpose = row->purpose;
		row.remove();

		// A claim resets the ways in to the one chosen (spec
		// 2026-12-08-google-sign-in): a claim link is a coach's remedy for a
		// lost or compromised account, so a Google account linked before it
		// no longer signs in. A reset by email only replaces the password
		// (refused above for an account with none).
		const bool had_google = purpose != "reset" && user->google_sub.has_value();
		if(had_google)
		{
			user.modify()->google_sub.reset();
			user.modify()->google_email.clear();
		}

		// Every live session for this account, gone. A self-service reset is
		// what a member whose account is compromised is told to use, and an
		// attacker's session token would otherwise survive it for the rest of
		// session_lifetime_days -- a remedy that does not remedy. In the same
		// transaction as the password change and the token consumption above,
		// because the half-applied state (new password, attacker still signed
		// in) is exactly the one that must not exist.
		//
		// Unconditional, so the coach-minted provisioning path takes it too.
		// That is intended: redeeming ANY claim link is a fresh start for the
		// account, and the cost of being wrong is a re-sign-in.
		//
		// Deliberately below every early return: a refused redeem -- unknown
		// token, expired token, rejected password -- reaches none of this, or
		// anybody able to POST a guess could sign a named member out at will.
		end_other_sign_ins_locked(user_id, std::string{}, std::string{});

		record_event_locked(actor::user(user_id), user_id, "claimed");
		if(had_google)
		{
			record_event_locked(actor::user(user_id), user_id, "google_unlinked");
			// A way in removed: the verified address hears of it, as an
			// unlink in My account does.
			notify_locked(user_id, sign_in_change::google_unlinked);
		}

		t.commit();
		return claim_result{claim_error::none, password_problem::none, user_id};
	}

	claim_result user_db::redeem_claim_with_google(const std::string& raw_token, const google_identity& google,
	                                               std::optional<std::string> display_name)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp),
		// and a renamed member's initials on a board's cards.
		const raise_accounts_revision_on_exit raise_after;
		const raise_board_revision_on_exit    raise_board_after;

		try
		{
			return redeem_claim_with_google_attempt(raw_token, google, display_name);
		}
		catch(const Wt::Dbo::Exception& e)
		{
			if(is_display_name_clash(e))
			{
				return claim_result{claim_error::name_refused, password_problem::none, 0,
				                    std::string{display_name_taken_sentence}};
			}
			if(is_google_clash(e))
			{
				return claim_result{claim_error::google_taken, password_problem::none, 0,
				                    std::string{google_taken_sentence}};
			}
			throw;
		}
	}

	claim_result user_db::redeem_claim_with_google_attempt(const std::string&                raw_token,
	                                                       const google_identity&            google,
	                                                       const std::optional<std::string>& display_name)
	{
		if(google.sub.empty())
		{
			// An answer with no account id links nothing (and would collide
			// with nothing, so the index would not refuse it).
			return claim_result{claim_error::google_missing, password_problem::none, 0,
			                    std::string{google_missing_sentence}};
		}

		// No bcrypt here, so the checks and the write share one transaction.
		const discard_on_unwind discard{dbo()};
		write_transaction       t{conn(), dbo()};

		const auto checked = precheck_claim_locked(raw_token, nullptr, display_name);
		if(checked.refusal)
		{
			return *checked.refusal;
		}
		auto row  = claim_row_locked(raw_token);
		auto user = dbo().find<user_record>().where("id = ?").bind(checked.user_id).resultValue();
		// A reset link replaces a password and is redeemed only with one: setting
		// up with Google would remove the password a reset is meant to keep.
		if(!row || !user || row->purpose == "reset")
		{
			return claim_result{claim_error::invalid_token, password_problem::none, 0};
		}
		// Read for a typed answer; the unique index is what guarantees it, and
		// its refusal in the flush below is turned into the same answer.
		if(dbo()
		     .query<int>("select count(1) from auth_user where google_sub = ? and id <> ?")
		     .bind(google.sub)
		     .bind(user.id())
		     .resultValue() > 0)
		{
			return claim_result{claim_error::google_taken, password_problem::none, 0,
			                    std::string{google_taken_sentence}};
		}

		if(checked.new_name.has_value() && *checked.new_name != user->display_name)
		{
			write_display_name_locked(dbo(), user, actor::user(user.id()), *checked.new_name);
		}

		const bool had_password     = !user->password_hash.empty();
		user.modify()->google_sub   = google.sub;
		user.modify()->google_email = google.email;
		user.modify()->password_hash.clear();
		dbo().flush();

		const long long user_id = user.id();
		row.remove();
		end_other_sign_ins_locked(user_id, std::string{}, std::string{});

		const auto self = actor::user(user_id);
		record_event_locked(self, user_id, "claimed");
		record_event_locked(self, user_id, "google_linked");
		if(had_password)
		{
			record_event_locked(self, user_id, "password_removed");
			// A way in removed: the verified address hears of it.
			notify_locked(user_id, sign_in_change::password_removed);
		}

		t.commit();
		return claim_result{claim_error::none, password_problem::none, user_id};
	}

	change_password_result user_db::change_password(long long user_id, const std::string& keep_token_hash,
	                                                const std::string& keep_browser_id, const std::string& current,
	                                                const std::string& replacement)
	{
		std::string old_hash;
		{
			Wt::Dbo::Transaction read{dbo()};
			const auto           user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
			if(!user)
			{
				// Not wrong_current: the caller is signed in as this id, so a
				// missing row is the account being removed underneath, not a
				// bad guess.
				return change_password_result{change_password_error::busy, password_problem::none};
			}
			// Before the current password is checked: a reply that depends on
			// the guess would tell a wrong guesser nothing and a right one
			// "too short".
			if(const auto problem = check_password(replacement, user->username); problem != password_problem::none)
			{
				return change_password_result{change_password_error::rejected_new, problem};
			}

			const Wt::Auth::BCryptHashFunction bcrypt{12};
			// The password itself, not has_usable_credential_locked: a
			// Google-only account can sign in, and has no password to change.
			if(user->password_hash.empty())
			{
				// Same cost as a real verify, as authenticate() does.
				(void)bcrypt.verify(current, "", dummy_password_hash());
				return change_password_result{change_password_error::no_password, password_problem::none};
			}
			// A corrupted stored hash matches nothing: wrong_current, no throw.
			if(!verify_stored_hash(current, user->password_hash))
			{
				return change_password_result{change_password_error::wrong_current, password_problem::none};
			}
			old_hash = user->password_hash;
		}
		const auto new_hash = hash_password(replacement);

		// A busy after a right guess has cost two bcrypt runs (verify, hash).
		// Accepted: forcing it needs the password already.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return change_password_result{change_password_error::busy, password_problem::none};
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return change_password_result{change_password_error::busy, password_problem::none};
		}
		user.reread();
		if(user->password_hash != old_hash)
		{
			// Changed since it was verified (another browser, a reset).
			return change_password_result{change_password_error::busy, password_problem::none};
		}
		user.modify()->password_hash = new_hash;

		end_other_sign_ins_locked(user_id, keep_token_hash, keep_browser_id);
		// A pending reset or claim link must not outlive a password change.
		for(auto row: dbo().find<claim_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		record_event_locked(actor::user(user_id), user_id, "password_changed");

		guard->commit();
		return change_password_result{};
	}

	std::optional<user_db::reset_request> user_db::begin_password_reset(const std::string& username)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(username.empty())
		{
			return std::nullopt;
		}

		// One outer transaction for the whole function, matching this
		// file's own convention (see create_user()): every early return
		// below skips t.commit(), and only the success path reaches it.
		// Wt::Dbo::Transaction objects nest on one session — only the
		// OUTERMOST ever reaches the connection (Wt/Dbo/Transaction.C,
		// Transaction::Impl::open(); also documented on
		// db::immediate_sqlite3) — so the Transaction each of
		// verified_email(), mint_claim_token_for() and record_event_locked()'s
		// callers open internally becomes a no-op that defers to this one.
		// That closes the gap where a throw between the mint and the audit
		// row would have left a live takeover token with no trail of it:
		// either everything below commits together, or an exception rolls
		// all of it back together.
		//
		// A write_transaction, so it is BEGIN IMMEDIATE: a concurrent
		// set_email()/remove_email() can no longer land between the address
		// read and the mint (it waits for this to commit). This used to be an
		// ordinary deferred BEGIN, which left that window open, and which
		// failed outright with "database is locked" when another connection
		// was writing by the time this one came to write.
		write_transaction t{conn(), dbo()};

		// The lookup is exact, matching authenticate()'s own `where("username = ?")`.
		// Normalising here would let somebody request a reset for an account by
		// approximating its name.
		const auto user = dbo().find<user_record>().where("username = ?").bind(username).resultValue();
		if(!user)
		{
			return std::nullopt;
		}
		const long long user_id = user.id();

		// A reset only replaces a password that exists (the partner's ruling
		// on the final review's I1): an account with none, Google-only or
		// not yet set up, gets nothing, as every other refusal here does.
		// Otherwise a passer-by at a signed-in lab computer could set the
		// email address (My account asks no proof for it), confirm it, and
		// reset to add a lasting password beside the owner's Google. A
		// Google-only member gains a password only through a coach's claim
		// link.
		if(user->password_hash.empty())
		{
			return std::nullopt;
		}

		// A VERIFIED address or nothing. verified_email() already collapses
		// "absent" and "present but unverified" into the same answer, which is
		// exactly the distinction this function must not make either — a
		// claim link is a complete account takeover, so mailing one to an
		// unproved address hands the account over.
		const auto address = verified_email(user_id);
		if(!address.has_value())
		{
			return std::nullopt;
		}

		// actor::system() because there is no actor: nobody is
		// signed in. That is safe HERE and only here, because this function
		// chose user_id itself from a username and refuses unless that
		// account has already proved the address the link will go to. It
		// would not be safe in a function whose caller supplied the id.
		//
		// mint_claim_token_for already replaces any previous claim token for the
		// account before minting this one, so a second request leaves ONE
		// live link rather than two, and it records its own "claim_reissued"
		// event, itself as the system for the same reason below.
		// A reset, not a claim: it replaces the password and keeps a Google link.
		const auto token = mint_claim_token_for(user_id, actor::system(), claim_lifetime_days, claim_purpose::reset);
		if(!token.has_value())
		{
			return std::nullopt;
		}

		// The system, not the account: an unauthenticated stranger who typed
		// a username into a form is not the account holder acting. Stored as
		// actor 0 (see auth_event.hpp), matching the claim_reissued row
		// mint_claim_token_for() just wrote.
		record_event_locked(actor::system(), user_id, "reset_requested");

		t.commit();
		return reset_request{*address, *token};
	}

	bool user_db::has_usable_credential_locked(long long user_id)
	{
		const auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return false;
		}

		// A password, or a Google link (spec 2026-12-08-google-sign-in). A
		// stored link counts while Google is turned off too: nothing is
		// deleted, and turning Google back on restores it.
		//
		// The _locked sibling is the one with the body, because every caller
		// inside this class is already inside a transaction; the public
		// entry point below is a wrapper. Testing password_hash.empty()
		// anywhere else in this file is the thing that would break the
		// promise, so nothing else does.
		return !user->password_hash.empty() || user->google_sub.has_value();
	}

	bool user_db::has_usable_credential(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		return has_usable_credential_locked(user_id);
	}

	bool user_db::can_remove_credential(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		// Both ways in, so removing either leaves the other.
		return user && both_credentials(*user);
	}

	bool user_db::verify_password(long long user_id, const std::string& password)
	{
		return prove_password(user_id, password).has_value();
	}

	std::optional<std::string> user_db::prove_password(long long user_id, const std::string& password)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		// The same cost for no account, no password and a wrong one.
		if(!user || user->password_hash.empty())
		{
			(void)verify_stored_hash(password, dummy_password_hash());
			return std::nullopt;
		}
		if(!verify_stored_hash(password, user->password_hash))
		{
			return std::nullopt;
		}
		return user->password_hash;
	}

	credential_result user_db::proof_for_change(long long user_id, const std::string& password, std::string& proved)
	{
		{
			Wt::Dbo::Transaction t{dbo()};
			if(!dbo().find<user_record>().where("id = ?").bind(user_id).resultValue())
			{
				return refused(credential_error::not_found, not_found_sentence);
			}
		}
		auto hash = prove_password(user_id, password);
		if(!hash)
		{
			return refused(credential_error::wrong_password, wrong_password_sentence);
		}
		proved = std::move(*hash);
		return {};
	}

	// ── Google ────────────────────────────────────────────────────────────────

	std::string_view sign_in_change_words(sign_in_change change)
	{
		switch(change)
		{
		case sign_in_change::google_linked:
			return "linked a Google account";
		case sign_in_change::google_unlinked:
			return "unlinked Google";
		case sign_in_change::password_removed:
			return "removed your password";
		}
		return "changed how you sign in";
	}

	void user_db::set_sign_in_notice_writer(sign_in_notice_writer writer)
	{
		m_notice_writer = std::move(writer);
	}

	void user_db::set_clock(std::function<std::chrono::sys_seconds()> now)
	{
		m_clock = std::move(now);
	}

	std::chrono::sys_seconds user_db::now() const
	{
		if(m_clock)
		{
			return m_clock();
		}
		return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
	}

	void user_db::end_other_sign_ins_locked(long long user_id, const std::string& keep_token_hash,
	                                        const std::string& keep_browser_id)
	{
		for(auto row: dbo().find<session_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			// This session's row, and every row this browser holds for the
			// account (its other tabs). An empty id never matches another,
			// and an empty hash matches no row (none is stored empty).
			const bool same_browser = !keep_browser_id.empty() && row->browser_id == keep_browser_id;
			const bool same_token   = !keep_token_hash.empty() && row->token_hash == keep_token_hash;
			if(!same_token && !same_browser)
			{
				row.remove();
			}
		}
	}

	void user_db::notify_locked(long long user_id, sign_in_change change)
	{
		if(!m_notice_writer)
		{
			return;
		}
		const auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		// A verified address or nothing, as verified_email() decides.
		if(!user || user->email.empty() || !user->email_verified_at.isValid() ||
		   role_from_string(user->role_name) == role::student)
		{
			return;
		}
		try
		{
			m_notice_writer(dbo(), sign_in_notice{user_id, user->email, change, now()});
		}
		catch(const std::exception& e)
		{
			// Mail is optional; the change is not. A failed statement rolls
			// back alone, and the transaction goes on to commit the change.
			std::cerr << "auth: could not queue the sign-in notice for user " << user_id << ": " << e.what() << '\n';
		}
	}

	std::optional<user_entry> user_db::find_by_google(const std::string& sub)
	{
		if(sub.empty())
		{
			return std::nullopt;
		}
		Wt::Dbo::Transaction t{dbo()};
		const auto           user = dbo().find<user_record>().where("google_sub = ?").bind(sub).resultValue();
		if(!user)
		{
			return std::nullopt;
		}
		return entry_from_id_locked(user.id());
	}

	bool user_db::sign_in_google(const google_identity& google, session_data& out)
	{
		if(google.sub.empty())
		{
			return false;
		}
		session_data filled = out;
		long long    user_id{0};
		bool         email_changed{false};
		{
			// A read: no event is recorded (a password sign-in records none),
			// so a sign-in takes the write lock only when the address moved.
			Wt::Dbo::Transaction t{dbo()};
			const auto           user = dbo().find<user_record>().where("google_sub = ?").bind(google.sub).resultValue();
			if(!user)
			{
				// Logged without the Google account's id or address (tier 2).
				std::cerr << "auth: a Google sign-in was refused: that Google account is linked to no account\n";
				return false;
			}
			if(!fill_session_locked(user.id(), filled))
			{
				return false;
			}
			user_id       = user.id();
			email_changed = !google.email.empty() && google.email != user->google_email;
		}
		if(email_changed)
		{
			// Best effort: the address is only shown, and the next sign-in
			// stores it if this one could not.
			try
			{
				auto guard = db::begin_immediate(conn(), dbo());
				if(guard)
				{
					auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
					if(user)
					{
						user.reread();
						if(user->google_sub == google.sub)
						{
							user.modify()->google_email = google.email;
						}
					}
					guard->commit();
				}
			}
			catch(const std::exception& e)
			{
				std::cerr << "auth: could not store the Google address for user " << user_id << ": " << e.what() << '\n';
			}
		}
		out = std::move(filled);
		return true;
	}

	credential_result user_db::link_google(long long user_id, const std::string& current_password,
	                                       const google_identity& google)
	{
		if(google.sub.empty())
		{
			return refused(credential_error::google_missing, google_missing_sentence);
		}
		// The password checked outside the write lock, which bcrypt would
		// otherwise hold; the write compares the hash it matched.
		std::string old_hash;
		if(auto proof = proof_for_change(user_id, current_password, old_hash); proof.error != credential_error::none)
		{
			return proof;
		}
		auto result = link_google_write(user_id, std::string{}, old_hash, google, false);
		if(result.error == credential_error::stale_proof)
		{
			// Changed since it was verified (another browser, a reset).
			return refused(credential_error::busy, busy_sentence);
		}
		return result;
	}

	credential_result user_db::link_google_proved(long long user_id, const std::string& keep_token_hash,
	                                              const std::string& old_hash, const google_identity& google)
	{
		return link_google_write(user_id, keep_token_hash, old_hash, google, true);
	}

	credential_result user_db::link_google_write(long long user_id, const std::string& keep_token_hash,
	                                             const std::string& old_hash, const google_identity& google,
	                                             bool require_sign_in)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(google.sub.empty())
		{
			return refused(credential_error::google_missing, google_missing_sentence);
		}
		if(old_hash.empty())
		{
			return refused(credential_error::stale_proof, stale_proof_sentence);
		}
		try
		{
			const discard_on_unwind discard{dbo()};
			auto                    guard = db::begin_immediate(conn(), dbo());
			if(!guard)
			{
				return refused(credential_error::busy, busy_sentence);
			}
			auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
			if(!user)
			{
				return refused(credential_error::not_found, not_found_sentence);
			}
			user.reread();
			if(user->password_hash != old_hash)
			{
				// Changed since it was proved (another browser, a reset).
				return refused(credential_error::stale_proof, stale_proof_sentence);
			}
			// The sign-in the proof was made in, asked inside the write: the
			// answer comes after a Google round trip, and an Unlink elsewhere,
			// a sign-out or an expiry ends it without changing the password.
			if(require_sign_in && !sign_in_live_locked(user_id, keep_token_hash))
			{
				return refused(credential_error::signed_out, sign_in_ended_sentence);
			}
			// Swapping one Google account for another is an unlink, then a
			// link, each with its own record and notice.
			if(user->google_sub.has_value())
			{
				return refused(credential_error::already_linked, already_linked_sentence);
			}
			// Read for a typed answer; the unique index is the guarantee, and
			// its refusal at the flush is the same answer (caught below).
			if(dbo()
			     .query<int>("select count(1) from auth_user where google_sub = ? and id <> ?")
			     .bind(google.sub)
			     .bind(user_id)
			     .resultValue() > 0)
			{
				return refused(credential_error::google_taken, google_taken_sentence);
			}
			user.modify()->google_sub   = google.sub;
			user.modify()->google_email = google.email;
			dbo().flush();

			record_event_locked(actor::user(user_id), user_id, "google_linked");
			notify_locked(user_id, sign_in_change::google_linked);
			guard->commit();
			return {};
		}
		catch(const Wt::Dbo::Exception& e)
		{
			if(!is_google_clash(e))
			{
				throw;
			}
			return refused(credential_error::google_taken, google_taken_sentence);
		}
	}

	credential_result user_db::unlink_google(long long user_id, const std::string& keep_token_hash,
	                                         const std::string& keep_browser_id, const std::string& current_password)
	{
		// The password checked outside the write lock, which bcrypt would
		// otherwise hold; the write compares the hash it matched.
		std::string old_hash;
		if(auto proof = proof_for_change(user_id, current_password, old_hash); proof.error != credential_error::none)
		{
			return proof;
		}
		auto result = unlink_google_write(user_id, keep_token_hash, keep_browser_id, old_hash, false);
		if(result.error == credential_error::stale_proof)
		{
			return refused(credential_error::busy, busy_sentence);
		}
		return result;
	}

	credential_result user_db::unlink_google_proved(long long user_id, const std::string& keep_token_hash,
	                                                const std::string& keep_browser_id, const std::string& old_hash)
	{
		return unlink_google_write(user_id, keep_token_hash, keep_browser_id, old_hash, true);
	}

	bool user_db::sign_in_live_locked(long long user_id, const std::string& token_hash)
	{
		// refresh_session's rule: the row, this account's, not expired.
		if(token_hash.empty())
		{
			return false;
		}
		const auto token = dbo().find<session_token_record>().where("token_hash = ?").bind(token_hash).resultValue();
		return token && token->user_id == user_id && token->expires_at >= Wt::WDateTime::currentDateTime();
	}

	credential_result user_db::unlink_google_write(long long user_id, const std::string& keep_token_hash,
	                                               const std::string& keep_browser_id, const std::string& old_hash,
	                                               bool require_sign_in)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(old_hash.empty())
		{
			return refused(credential_error::stale_proof, stale_proof_sentence);
		}
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return refused(credential_error::busy, busy_sentence);
		}
		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return refused(credential_error::not_found, not_found_sentence);
		}
		user.reread();
		if(user->password_hash != old_hash)
		{
			return refused(credential_error::stale_proof, stale_proof_sentence);
		}
		// The sign-in the proof was made in, asked inside the write: one
		// ended since the screen's check has nobody to make the change for.
		if(require_sign_in && !sign_in_live_locked(user_id, keep_token_hash))
		{
			return refused(credential_error::signed_out, sign_in_ended_sentence);
		}
		// Never no way in, asked inside the write.
		if(!both_credentials(*user))
		{
			return refused(credential_error::last_credential, last_credential_sentence);
		}
		user.modify()->google_sub.reset();
		user.modify()->google_email.clear();
		end_other_sign_ins_locked(user_id, keep_token_hash, keep_browser_id);

		record_event_locked(actor::user(user_id), user_id, "google_unlinked");
		notify_locked(user_id, sign_in_change::google_unlinked);
		guard->commit();
		return {};
	}

	credential_result user_db::remove_password(long long user_id, const std::string& keep_token_hash,
	                                           const std::string& keep_browser_id,
	                                           const std::string& current_password)
	{
		// The password checked outside the write lock, which bcrypt would
		// otherwise hold; the write compares the hash it matched.
		std::string old_hash;
		if(auto proof = proof_for_change(user_id, current_password, old_hash); proof.error != credential_error::none)
		{
			return proof;
		}
		auto result = remove_password_write(user_id, keep_token_hash, keep_browser_id, old_hash, false);
		if(result.error == credential_error::stale_proof)
		{
			return refused(credential_error::wrong_password, wrong_password_sentence);
		}
		return result;
	}

	credential_result user_db::remove_password_proved(long long user_id, const std::string& keep_token_hash,
	                                                  const std::string& keep_browser_id,
	                                                  const std::string& old_hash)
	{
		return remove_password_write(user_id, keep_token_hash, keep_browser_id, old_hash, true);
	}

	credential_result user_db::remove_password_write(long long user_id, const std::string& keep_token_hash,
	                                                 const std::string& keep_browser_id, const std::string& old_hash,
	                                                 bool require_sign_in)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(old_hash.empty())
		{
			return refused(credential_error::stale_proof, stale_proof_sentence);
		}
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return refused(credential_error::busy, busy_sentence);
		}
		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return refused(credential_error::not_found, not_found_sentence);
		}
		user.reread();
		// Changed since it was proved (another tab, a reset): the password
		// checked is no longer the one being removed.
		if(user->password_hash != old_hash)
		{
			return refused(credential_error::stale_proof, stale_proof_sentence);
		}
		// As unlink_google_write: the proof's sign-in, inside the write.
		if(require_sign_in && !sign_in_live_locked(user_id, keep_token_hash))
		{
			return refused(credential_error::signed_out, sign_in_ended_sentence);
		}
		// Never no way in, asked inside the write.
		if(!both_credentials(*user))
		{
			return refused(credential_error::last_credential, last_credential_sentence);
		}
		user.modify()->password_hash.clear();
		end_other_sign_ins_locked(user_id, keep_token_hash, keep_browser_id);

		record_event_locked(actor::user(user_id), user_id, "password_removed");
		notify_locked(user_id, sign_in_change::password_removed);
		guard->commit();
		return {};
	}

	bool looks_like_an_address(std::string_view value)
	{
		const auto at = value.find('@');
		if(at == std::string_view::npos || at == 0 || at + 1 >= value.size())
		{
			return false;
		}
		// Bytes, not characters: every refused one is ASCII, and a UTF-8
		// continuation byte is never below 0x80, so a non-ASCII address
		// passes untouched.
		const auto carries_something_unsafe = std::ranges::any_of(value, [](const char c) {
			const auto byte = static_cast<unsigned char>(c);
			return byte <= 0x20 || byte == 0x7f || c == '<' || c == '>';
		});
		return !carries_something_unsafe;
	}

	email_error user_db::set_email(long long user_id, const std::string& address, const actor& by)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(!looks_like_an_address(address))
		{
			return email_error::invalid_address;
		}

		write_transaction t{conn(), dbo()};

		// Before the user lookup, for create_user's / mint_claim_token's
		// reason: an actor who may not act must not learn from the response
		// which ids exist. The holder themselves, or somebody who
		// administers accounts.
		if(!(by.is_valid_user() && by.user_id() == user_id) && !actor_is_permitted_locked(by))
		{
			return email_error::not_permitted;
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return email_error::not_found;
		}
		if(role_from_string(user->role_name) == role::student)
		{
			return email_error::student_account;
		}

		user.modify()->email = address;
		// ALWAYS unverified, even if the address is unchanged. Re-typing the
		// same address is not proof of anything, and treating it as a no-op
		// would leave a verified flag attached to a value the caller believes
		// they just re-entered.
		user.modify()->email_verified_at = Wt::WDateTime{};

		// Any outstanding link is for the previous address. Leaving it alive
		// would let it verify the new one.
		for(auto row: dbo().find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		record_event_locked(by, user_id, "email_set");

		t.commit();
		return email_error::none;
	}

	email_error user_db::remove_email(long long user_id, const actor& by)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		write_transaction t{conn(), dbo()};

		// Same order as set_email, for the same reason: an actor who may not
		// act must not learn from the response which ids exist.
		if(!(by.is_valid_user() && by.user_id() == user_id) && !actor_is_permitted_locked(by))
		{
			return email_error::not_permitted;
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return email_error::not_found;
		}

		user.modify()->email             = "";
		user.modify()->email_verified_at = Wt::WDateTime{};

		for(auto row: dbo().find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		record_event_locked(by, user_id, "email_removed");

		t.commit();
		return email_error::none;
	}

	email_state user_db::email_for(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();

		email_state state;
		if(user)
		{
			state.address  = user->email;
			state.verified = !user->email.empty() && user->email_verified_at.isValid();
		}
		t.commit();
		return state;
	}

	std::optional<std::string> user_db::verified_email(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		// A Student is never mailed, whatever the row holds.
		if(!user || role_from_string(user->role_name) == role::student)
		{
			return std::nullopt;
		}
		const auto state = email_for(user_id);
		if(!state.verified)
		{
			return std::nullopt;
		}
		return state.address;
	}

	std::expected<std::string, email_error> user_db::mint_verification_token(long long user_id, const actor& by,
	                                                                         const std::string& expected_address)
	{
		write_transaction t{conn(), dbo()};

		// Same actor check as set_email, in the same order, for the same
		// reason: without it, anyone able to call mint and redeem could flip
		// ANY account's currently-typed address to verified with nobody
		// having read mail at it — and a verified address is exactly what
		// password reset trusts. Before the user lookup, so an actor who may
		// not act cannot learn from the response which ids exist.
		if(!(by.is_valid_user() && by.user_id() == user_id) && !actor_is_permitted_locked(by))
		{
			return std::unexpected{email_error::not_permitted};
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return std::unexpected{email_error::not_found};
		}
		if(role_from_string(user->role_name) == role::student)
		{
			return std::unexpected{email_error::student_account};
		}
		if(user->email.empty())
		{
			return std::unexpected{email_error::invalid_address};
		}
		// set_email() and this call are separate transactions, so two
		// sessions on the same account can interleave between them — see
		// this function's header comment for the exact race. Refusing here
		// whenever the account has moved on from the address the caller
		// believes it just set is what closes it: no link is minted for an
		// address the caller did not just save.
		if(user->email != expected_address)
		{
			return std::unexpected{email_error::invalid_address};
		}

		// One live verification link per account, same as claim tokens: a
		// re-requested link should invalidate the previous one rather than
		// leave two working links outstanding.
		for(auto row: dbo().find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<verification_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = user_id;
		// The address is captured HERE, so this link proves THIS address and
		// not whatever the account holds when it is opened.
		token->address    = user->email;
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(verification_lifetime_days);
		dbo().add(std::move(token));

		t.commit();
		return raw;
	}

	bool user_db::redeem_verification(const std::string& raw_token)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		if(raw_token.empty())
		{
			return false;
		}

		write_transaction t{conn(), dbo()};

		auto row =
		  dbo().find<verification_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(!row)
		{
			return false;
		}
		if(row->expires_at < Wt::WDateTime::currentDateTime())
		{
			return false;
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(row->user_id).resultValue();
		if(!user)
		{
			return false;
		}
		// The address must still be the one this link was minted for. If it
		// changed, set_email already deleted this row — this is the second
		// guard, for the case where two links raced.
		if(user->email != row->address)
		{
			return false;
		}

		user.modify()->email_verified_at = Wt::WDateTime::currentDateTime();

		// Copy what the audit call needs into locals BEFORE removing the row:
		// row.remove() invalidates the Dbo::ptr, and reading row->user_id
		// after removal is reading a removed row.
		const long long removed_user_id = row->user_id;
		row.remove();
		record_event_locked(actor::user(removed_user_id), removed_user_id, "email_verified");

		t.commit();
		return true;
	}

	namespace
	{
		// The account's Dates and times setting. Unknown stored values read
		// as the defaults: order_setting_from answers "browser" for text it
		// does not know, and only 1 is the 24-hour clock. Inside the
		// caller's transaction.
		display_prefs display_prefs_locked(Wt::Dbo::Session& dbo, long long user_id)
		{
			display_prefs prefs;
			if(const auto row = dbo.find<user_record>().where("id = ?").bind(user_id).resultValue())
			{
				prefs.order     = display::order_setting_from(row->date_order);
				prefs.clock_24h = row->clock_24h == 1;
			}
			return prefs;
		}
	} // namespace

	bool user_db::fill_session_locked(long long user_id, session_data& out)
	{
		const auto entry = entry_from_id_locked(user_id);
		if(!entry.has_value())
		{
			return false;
		}

		out.logged_in    = true;
		out.user_id      = entry->id;
		out.username     = entry->username;
		out.display_name = entry->display_name;
		out.user_role    = entry->user_role;
		// Derived, never stored: a role change takes effect on the next load
		// rather than leaving a stale capability set in the database. The
		// attendance grant is stored, but on the account, and is OR-ed in
		// here rather than saved as part of any set.
		out.capabilities = session_capabilities(*entry);
		// The Dates and times setting, read with the rest.
		out.prefs = display_prefs_locked(dbo(), user_id);
		return true;
	}

	bool user_db::authenticate(const std::string& username, const std::string& password, session_data& out)
	{
		Wt::Dbo::Transaction t{dbo()};

		const auto user = dbo().find<user_record>().where("username = ?").bind(username).resultValue();
		const Wt::Auth::BCryptHashFunction bcrypt{12};

		// has_usable_credential_locked(), not password_hash.empty(): this is
		// the "can this person sign in?" question, and the design spec's
		// claim is that every one of them routes through that function so a
		// new credential type is one edit inside one function. It costs one
		// extra indexed lookup on a path that is about to spend ~300ms in
		// bcrypt regardless.
		// The password itself, not has_usable_credential_locked() alone: a
		// Google-only account can sign in, but not with a password, and its
		// empty hash would throw in verify() below.
		if(!user || !has_usable_credential_locked(user.id()) || user->password_hash.empty())
		{
			// Verify against a dummy hash rather than returning here. An early
			// return would make "no such user" and "no password set yet"
			// measurably faster than "wrong password", which tells an attacker
			// which usernames are real and which accounts are unclaimed.
			// The result is discarded — it can never be true.
			//
			// This guard is not only a timing fix. The hash argument to
			// BCryptHashFunction::verify() is a bcrypt setting string, not an
			// opaque blob, and an empty one does not parse — verify() throws
			// rather than returning false. Skipping the real verify() call for
			// an empty password_hash keeps that throw from happening at all,
			// rather than relying on the catch below to paper over it after
			// the fact.
			(void)bcrypt.verify(password, "", dummy_password_hash());
			return false;
		}

		// A non-empty but malformed password_hash is not hypothetical: this
		// project's database is inspected and hand-edited directly in lieu of
		// an admin UI (docs/known-issues.md), so a truncated or corrupted hash
		// can exist on a real row. verify() throws on a hash it cannot parse,
		// and letting that escape here would turn a single bad row into an
		// uncaught Wt::WException in a widget click handler — an application
		// error page instead of "we could not sign you in". authenticate()
		// promises callers a bool and an untouched `out` on failure; this is
		// what keeps that promise for every stored hash, not only well-formed
		// ones.
		std::string verify_error;
		if(!verify_stored_hash(password, user->password_hash, &verify_error))
		{
			if(!verify_error.empty())
			{
				std::cerr << "auth: bcrypt verify threw for user '" << username
				          << "' (password_hash is likely corrupted): " << verify_error << '\n';
			}
			return false;
		}

		return fill_session_locked(user.id(), out);
	}

	// Deliberately duplicates authenticate()'s lookup-and-verify rather than
	// sharing it: this function's only job is to spend the same time, and
	// keeping the two independent means a future change to authenticate()'s
	// cost profile has to be mirrored here on purpose rather than silently
	// diverging (or silently coupling the two in a way that risks a session
	// leaking out of this path). See the declaration in user_db.hpp for why
	// it exists at all.
	void user_db::pay_authentication_cost(const std::string& username, const std::string& password)
	{
		Wt::Dbo::Transaction t{dbo()};

		const auto user = dbo().find<user_record>().where("username = ?").bind(username).resultValue();
		const Wt::Auth::BCryptHashFunction bcrypt{12};

		// Routed through the same helper as authenticate(), and it has to be:
		// this function's whole job is to cost what authenticate() costs, so
		// if authenticate() asks the credential question through a helper
		// that performs a lookup and this one asked it with a free field
		// test, the two would differ by a query — reopening exactly the
		// measurable gap this function exists to close. The lookup-and-verify
		// above stays deliberately duplicated (see the comment on the
		// declaration); only the credential question is shared.
		if(!user || !has_usable_credential_locked(user.id()) || user->password_hash.empty())
		{
			(void)bcrypt.verify(password, "", dummy_password_hash());
			return;
		}

		// Only the cost matters; a corrupted hash is handled inside.
		(void)verify_stored_hash(password, user->password_hash);
	}

	std::string user_db::create_session_token(long long user_id, int lifetime_days)
	{
		return mint_session_token(user_id, lifetime_days, std::string{});
	}

	std::string user_db::mint_session_token(long long user_id, int lifetime_days, const std::string& browser_id)
	{
		write_transaction t{conn(), dbo()};

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<session_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = user_id;
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(lifetime_days);
		token->browser_id = browser_id;
		dbo().add(std::move(token));

		t.commit();
		return raw;
	}

	std::string user_db::create_session_token(session_data& out, int lifetime_days)
	{
		auto raw       = mint_session_token(out.user_id, lifetime_days, out.browser_id);
		out.token_hash = sha256_hex(raw);
		return raw;
	}

	bool user_db::verify_session_token(const std::string& raw_token, session_data& out)
	{
		if(raw_token.empty())
		{
			return false;
		}

		Wt::Dbo::Transaction t{dbo()};

		const auto row =
		  dbo().find<session_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(!row || row->expires_at < Wt::WDateTime::currentDateTime())
		{
			return false;
		}

		if(!fill_session_locked(row->user_id, out))
		{
			return false;
		}
		out.token_hash = row->token_hash;
		// out.browser_id is deliberately left alone: the cookie is
		// authoritative (spec addendum, fix round 1). Taking the row's would
		// let a stolen session token carry its browser's id into another
		// browser, and that id is what a password change keeps.
		return true;
	}

	refresh_result user_db::refresh_session(session_data& out)
	{
		// Before the transaction, not inside it: a signed-out session costs
		// nothing to answer, and handle_path asks this question on every
		// single internal navigation, including every anonymous one.
		if(!out.logged_in)
		{
			return refresh_result::not_signed_in;
		}

		Wt::Dbo::Transaction t{dbo()};

		const auto entry = entry_from_id_locked(out.user_id);
		if(!entry.has_value())
		{
			return refresh_result::account_gone;
		}

		// Checked after the account, so a removed account stays account_gone.
		// An empty hash is a session nobody signed in with, not a case to
		// exempt: it ends like any other.
		if(out.token_hash.empty())
		{
			return refresh_result::sign_in_ended;
		}
		const auto token =
		  dbo().find<session_token_record>().where("token_hash = ?").bind(out.token_hash).resultValue();
		if(!token || token->user_id != out.user_id || token->expires_at < Wt::WDateTime::currentDateTime())
		{
			return refresh_result::sign_in_ended;
		}

		// Authority and the display preferences, and nothing else — see the
		// declaration for why identity is deliberately left where
		// verify_session_token() put it.
		out.user_role = entry->user_role;
		// Derived, never stored, exactly as fill_session_locked derives it —
		// the same function, so a revoked attendance grant leaves an open tab
		// here and nowhere later.
		out.capabilities = session_capabilities(*entry);
		// And the Dates and times choice, so a save in another tab reaches
		// this one at its next navigation, the same reading
		// fill_session_locked makes.
		out.prefs = display_prefs_locked(dbo(), out.user_id);
		return refresh_result::refreshed;
	}

	void user_db::delete_session_token(const std::string& raw_token)
	{
		if(raw_token.empty())
		{
			return;
		}

		write_transaction t{conn(), dbo()};

		auto row =
		  dbo().find<session_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(row)
		{
			row.remove();
		}
		t.commit();
	}

	void user_db::end_browser_sign_in(const std::string& token_hash, const std::string& browser_id)
	{
		// Nothing without a sign-in to end: an empty hash is a session that
		// is not signed in, and must not end the browser's other sign-ins.
		if(token_hash.empty())
		{
			return;
		}

		write_transaction t{conn(), dbo()};

		if(auto row = dbo().find<session_token_record>().where("token_hash = ?").bind(token_hash).resultValue())
		{
			row.remove();
		}
		// Every account's: signing out signs this browser out.
		if(!browser_id.empty())
		{
			for(auto row: dbo().find<session_token_record>().where("browser_id = ?").bind(browser_id).resultList())
			{
				row.remove();
			}
		}
		t.commit();
	}

	bool user_db::in_transaction() const
	{
		return conn().in_transaction();
	}

	bool user_db::has_pending_immediate_request() const
	{
		return conn().pending_immediate_request();
	}

	bool user_db::last_transaction_was_immediate() const
	{
		return conn().last_transaction_was_immediate();
	}

	std::unique_ptr<Wt::Dbo::Transaction> user_db::transaction_scope::open_on(user_db& db)
	{
		// Scopes do not nest, and this is where that is enforced — before
		// any Wt::Dbo::Transaction exists. Wt's Transaction::commit()
		// returns false WITHOUT committing and without clearing active_
		// when transactionCount_ > 1 (Wt/Dbo/Transaction.C), so an inner
		// scope's commit() is a no-op that still reports success to its
		// caller, and this class's destructor would then roll back — taking
		// the OUTER scope's entire transaction with it, silently. That is
		// the same silent-degradation failure change_role() now refuses
		// rather than performs, so it is refused here too.
		//
		// Checked in a static function rather than the constructor body on
		// purpose: throwing from the body would already have built
		// m_transaction, and unwinding it would destruct a Wt::Dbo::Transaction
		// on the caller's session — the precise damage being prevented.
		if(db.in_transaction())
		{
			throw std::logic_error{"auth: a transaction is already open on this user_db; "
			                       "transaction_scope does not nest"};
		}

		auto transaction = std::make_unique<Wt::Dbo::Transaction>(db.dbo());

		// Forced open immediately. Wt::Dbo opens the backend transaction
		// lazily, on the first statement (Transaction::Impl::open()), so a
		// freshly constructed Transaction has not reached the connection
		// yet — and a change_role() called before any query would then see
		// no transaction open and proceed, which is the very thing this
		// class exists to make detectable. connection() calls open().
		transaction->connection();
		return transaction;
	}

	user_db::transaction_scope::transaction_scope(user_db& db): m_transaction{open_on(db)} {}

	user_db::transaction_scope::~transaction_scope()
	{
		// Rolled back, not left to Wt. Wt::Dbo::Transaction's destructor
		// COMMITS an uncommitted transaction unless an exception is in
		// flight, so a scope whose owner returned early — or decided not to
		// commit — would silently persist its partial work. Rolling back
		// here makes "destroyed without commit()" mean what an RAII scope
		// is normally read as meaning. Either way the connection sees a
		// commit or a rollback, so in_transaction() comes back down and the
		// next call is not mistaken for a nested one.
		//
		// rollback() on an already-committed transaction is a no-op
		// (Transaction::rollback() checks isActive()), so this is safe
		// after commit() too. It is unconditionally safe only because
		// open_on() refuses to nest: for an INNER transaction, commit()
		// leaves active_ set and this rollback would tear down the outer
		// one. There is no inner transaction to be.
		m_transaction->rollback();
	}

	void user_db::transaction_scope::commit()
	{
		m_transaction->commit();
	}

	admin_error user_db::change_role(long long user_id, role new_role, const actor& by)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		// Before the guard — see discard_on_unwind.
		const discard_on_unwind discard{dbo()};

		// Requested before the transaction opens: the guard below is only
		// meaningful if nobody else can commit a conflicting role change
		// between our read of manager_count_locked() and our write. Taking
		// the write lock (BEGIN IMMEDIATE) up front, before any read, closes
		// that window — see the comment on db::immediate_sqlite3. If a caller
		// already holds a transaction we cannot take the write lock first,
		// so we do not act at all — see admin_error::nested_transaction.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return admin_error::nested_transaction;
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return admin_error::not_found;
		}

		// Write-side validation of the REQUESTED role, which nothing did
		// before: to_string() answers "" for an out-of-range enumerator, so
		// the write below would have stored a role_name that
		// role_from_string can never parse back — leaving the account with no
		// resolvable authority and no way back through the admin UI. The
		// shipped combo box cannot produce one (it guards currentIndex() < 0),
		// which is exactly why this belongs here rather than there: the guard
		// that matters is the one the storage layer keeps for every caller.
		if(!role_from_string(to_string(new_role)).has_value())
		{
			return admin_error::invalid_role;
		}

		// The system (--create-admin) has no row and therefore no capability
		// ceiling of its own, so it is exempt from both checks below. A user
		// id that is not positive is refused here, never treated as it.
		if(!by.is_system())
		{
			const auto actor_caps =
			  by.is_valid_user() ? actor_capabilities_locked(*by.user_id()) : std::optional<capability_set>{};
			if(!actor_caps.has_value() || !can(*actor_caps, capability::manage_users))
			{
				return admin_error::not_permitted;
			}

			// An actor may not hand the target a capability they do not
			// themselves hold. Capability-based, like the check above and
			// the last-manager guard below, so no role identity is
			// inspected here either. Same not_permitted as the check above:
			// a distinct code would tell the caller which of the two fired,
			// and it should not be able to. This is completely inert while
			// manage_users is the only capability in the system -- every
			// role that can act already holds exactly what it can grant,
			// so coach -> admin is unaffected -- and starts refusing the
			// day a second capability makes coach and admin diverge.
			const auto new_caps = capabilities_for(new_role);
			if((new_caps & ~*actor_caps) != 0)
			{
				return admin_error::not_permitted;
			}
		}

		const bool keeps_managing = can(capabilities_for(new_role), capability::manage_users);
		// The guard is about how many managers remain, not about which role is
		// being left: coach -> admin keeps the count and must be allowed.
		if(!keeps_managing)
		{
			const auto tally = manager_tally_locked(user_id);
			if(tally.managers == 0)
			{
				// Both branches refuse, and refusing is right either way — the
				// count cannot be trusted, so acting on it would be worse. What
				// differs is what the operator is told. A corrupt row makes
				// EVERY demotion look like a last-manager situation, and
				// without this they go looking for a manager that is not
				// missing instead of a role column that is malformed.
				return tally.unparseable > 0 ? admin_error::corrupt_role_data : admin_error::last_manager;
			}
		}

		const auto old_role = role_from_string(user->role_name);

		user.modify()->role_name = std::string{to_string(new_role)};
		// The grant goes with any role that may not hold it, in this same
		// transaction, so no instant exists where a mentor holds it. Removed,
		// not hidden: promoting the account back later does not restore it.
		// Also when the OLD role could not hold it: such a grant is stray (a
		// hand-edited row) and is ignored while it sits there, but promoting
		// the account to coach would otherwise make it live. Only a grant
		// given to a coach or admin survives a role change, and only into
		// another role that may hold it.
		const bool keeps_grant =
		  old_role.has_value() && may_hold_attendance_grant(*old_role) && may_hold_attendance_grant(new_role);
		if(!keeps_grant && user->attendance_editor)
		{
			user.modify()->attendance_editor = false;
			record_event_locked(by, user_id, "attendance_editor_revoked");
		}
		// The photo and drafting grants likewise, for any role that may not
		// hold them (coach and admin hold administer_site already).
		if(!may_hold_upload_grant(new_role) && user->photo_uploader)
		{
			user.modify()->photo_uploader = false;
			record_event_locked(by, user_id, "photo_uploader_revoked");
		}
		if(!may_hold_draft_grant(new_role) && user->content_drafter)
		{
			user.modify()->content_drafter = false;
			record_event_locked(by, user_id, "content_drafter_revoked");
		}
		// And the task grant, for any role but student and mentor.
		if(!may_hold_task_grant(new_role) && user->task_creator)
		{
			user.modify()->task_creator = false;
			record_event_locked(by, user_id, "task_grant_removed");
		}
		// A Student holds no address: it goes with the role, with its
		// verification links and the mail not yet sent to it (unless another
		// account holds the same address, whose mail is theirs).
		if(new_role == role::student && !user->email.empty())
		{
			const std::string old_address    = user->email;
			user.modify()->email             = "";
			user.modify()->email_verified_at = Wt::WDateTime{};
			for(auto row: dbo().find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
			{
				row.remove();
			}
			dbo().flush();
			const int others = dbo()
			                     .query<int>("select count(*) from \"auth_user\" where \"email\" = ? and \"id\" <> ?")
			                     .bind(old_address)
			                     .bind(user_id)
			                     .resultValue();
			const int outbox =
			  dbo()
			    .query<int>("select count(*) from sqlite_master where type = 'table' and name = 'email_message'")
			    .resultValue();
			if(others == 0 && outbox > 0)
			{
				dbo()
				  .execute("delete from \"email_message\" where \"recipient\" = ? and \"failed\" = 0")
				  .bind(old_address);
			}
		}
		record_event_locked(by, user_id, "role_changed");

		// After the writes, so a hook reading the row on this session sees
		// the new role. See add_role_change_hook for when these are skipped.
		if(old_role.has_value() && *old_role != new_role)
		{
			// Flushed first, so the audit rows above belong to THIS
			// transaction before any hook can throw. record_event_locked only
			// add()s a new object; an unflushed new object is in no
			// transaction, so neither the rollback nor discard_on_unwind's
			// discardUnflushed() reaches it, and the next query's autoflush
			// inserted it — "role_changed" on disk for a change that never
			// happened. A flushed one is pruned by the rollback.
			dbo().flush();
			run_hooks(dbo(), [&] {
				for(const auto& hook: m_role_change_hooks)
				{
					hook(user_id, *old_role, new_role, dbo());
				}
			});
		}

		guard->commit();
		return admin_error::none;
	}

	void user_db::add_role_change_hook(std::function<void(long long, role, role, Wt::Dbo::Session&)> hook)
	{
		m_role_change_hooks.push_back(std::move(hook));
	}

	bool user_db::set_attendance_editor(const actor& by, long long user_id, bool granted)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return false;
		}

		// The actor's ROLE, re-read from their row. Not a capability: none
		// tells admin from coach, by design (see capability.hpp). The system
		// has no row and is refused here, which is deliberate — nothing in
		// the system acts as an attendance administrator.
		if(!by.is_valid_user())
		{
			return false;
		}
		const auto acting = entry_from_id_locked(*by.user_id());
		if(!acting.has_value() || acting->user_role != role::admin)
		{
			return false;
		}

		auto target = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!target)
		{
			return false;
		}
		const auto target_role = role_from_string(target->role_name);
		if(!target_role.has_value() || !may_hold_attendance_grant(*target_role))
		{
			return false;
		}

		if(target->attendance_editor != granted)
		{
			target.modify()->attendance_editor = granted;
			record_event_locked(by, user_id, granted ? "attendance_editor_granted" : "attendance_editor_revoked");
		}

		guard->commit();
		return true;
	}

	namespace
	{
		bool may_set_person_grant(const std::optional<user_entry>& acting)
		{
			return acting.has_value() && can(capabilities_for(acting->user_role), capability::manage_users);
		}

		bool any_role(role)
		{
			return true;
		}

		// What each per-person grant set_person_grant writes is: its column,
		// the roles that may hold it, whether an account may change it on
		// itself, and the auth_event types for giving and removing it.
		struct person_grant_rule
		{
			bool user_record::* field;
			bool (*may_hold)(role);
			bool        on_own_account;
			const char* given;
			const char* removed;
		};

		constexpr person_grant_rule photo_uploader_rule{&user_record::photo_uploader, &may_hold_upload_grant, true,
		                                                "photo_uploader_granted", "photo_uploader_revoked"};
		constexpr person_grant_rule content_drafter_rule{&user_record::content_drafter, &may_hold_draft_grant, true,
		                                                 "content_drafter_granted", "content_drafter_revoked"};
		// Never on one's own account: a coach who removed their own would
		// need another coach to give it back, and one who gave it back to
		// themselves would make the removal mean nothing.
		constexpr person_grant_rule name_self_service_rule{&user_record::name_self_service, &any_role, false,
		                                                   "name_permission_given", "name_permission_removed"};
		constexpr person_grant_rule task_creator_rule{&user_record::task_creator, &may_hold_task_grant, true,
		                                              "task_grant_given", "task_grant_removed"};
	} // namespace

	bool user_db::set_person_grant(const actor& by, long long user_id, bool granted, person_grant which)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		const auto& rule = [which]() -> const person_grant_rule& {
			switch(which)
			{
			case person_grant::photo_uploader:
				return photo_uploader_rule;
			case person_grant::content_drafter:
				return content_drafter_rule;
			case person_grant::name_self_service:
				return name_self_service_rule;
			case person_grant::task_creator:
				break;
			}
			return task_creator_rule;
		}();

		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard || !by.is_valid_user() || !may_set_person_grant(entry_from_id_locked(*by.user_id())))
		{
			return false;
		}
		if(!rule.on_own_account && by.user_id() == user_id)
		{
			return false;
		}
		auto target = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!target)
		{
			return false;
		}
		const auto target_role = role_from_string(target->role_name);
		if(!target_role.has_value() || !rule.may_hold(*target_role))
		{
			return false;
		}
		if((*target).*rule.field != granted)
		{
			(*target.modify()).*rule.field = granted;
			record_event_locked(by, user_id, granted ? rule.given : rule.removed);
		}
		guard->commit();
		return true;
	}

	bool user_db::set_photo_uploader(const actor& by, long long user_id, bool granted)
	{
		return set_person_grant(by, user_id, granted, person_grant::photo_uploader);
	}

	bool user_db::set_content_drafter(const actor& by, long long user_id, bool granted)
	{
		return set_person_grant(by, user_id, granted, person_grant::content_drafter);
	}

	bool user_db::set_name_self_service(const actor& by, long long user_id, bool granted)
	{
		return set_person_grant(by, user_id, granted, person_grant::name_self_service);
	}

	bool user_db::set_task_creator(const actor& by, long long user_id, bool granted)
	{
		return set_person_grant(by, user_id, granted, person_grant::task_creator);
	}

	std::expected<std::string, std::string> user_db::set_display_name(const actor& by, long long subject_id,
	                                                                  std::string_view name)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp),
		// and a renamed member's initials on a board's cards.
		const raise_accounts_revision_on_exit raise_after;
		const raise_board_revision_on_exit    raise_board_after;

		try
		{
			return set_display_name_attempt(by, subject_id, normalize_display_name(name));
		}
		catch(const Wt::Dbo::Exception& e)
		{
			if(!is_display_name_clash(e))
			{
				throw;
			}
			return std::unexpected{std::string{display_name_taken_sentence}};
		}
	}

	std::expected<std::string, std::string> user_db::set_display_name_attempt(const actor& by, long long subject_id,
	                                                                          const std::string& name)
	{
		// Before the guard, so it is destroyed after it: see discard_on_unwind.
		const discard_on_unwind discard{dbo()};
		auto                    guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{std::string{"The name was not saved. Try again."}};
		}

		auto subject = dbo().find<user_record>().where("id = ?").bind(subject_id).resultValue();
		if(!subject)
		{
			return std::unexpected{std::string{"That account no longer exists."}};
		}
		// Authority before the name is looked at, so a refusal says nothing
		// about which names are taken to someone who may not set this one.
		if(by.is_valid_user() && by.user_id() == subject_id)
		{
			if(!subject->name_self_service)
			{
				return std::unexpected{std::string{display_name_by_coach_sentence}};
			}
		}
		else if(!actor_holds_capability_locked(by, capability::manage_users))
		{
			return std::unexpected{std::string{"You cannot change that name."}};
		}

		if(auto refusal = display_name_refusal(name))
		{
			return std::unexpected{std::move(*refusal)};
		}
		if(subject->display_name == name)
		{
			return name;
		}

		write_display_name_locked(dbo(), subject, by, name);

		guard->commit();
		return name;
	}

	std::vector<name_change> user_db::name_history(long long subject_id)
	{
		Wt::Dbo::Transaction     t{dbo()};
		std::vector<name_change> out;
		for(const auto& r: dbo()
		                     .find<display_name_change_record>()
		                     .where("subject_id = ?")
		                     .bind(subject_id)
		                     .orderBy("changed_at desc, id desc")
		                     .resultList())
		{
			out.push_back(name_change{r->subject_id, r->actor_id, r->old_name, r->new_name, r->changed_at});
		}
		return out;
	}

	bool user_db::is_attendance_editor(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           entry = entry_from_id_locked(user_id);
		return entry.has_value() && entry->attendance_editor;
	}

	display_prefs user_db::display_prefs_of(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		return display_prefs_locked(dbo(), user_id);
	}

	bool user_db::set_display_prefs(long long user_id, const display_prefs& prefs)
	{
		// The write lock before the read, as every account write here takes it.
		write_transaction t{conn(), dbo()};
		auto              user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return false;
		}
		const auto clock = prefs.clock_24h ? 1 : 0;
		const auto order = std::string{display::to_slug(prefs.order)};
		if(user->clock_24h != clock || user->date_order != order)
		{
			user.modify()->clock_24h  = clock;
			user.modify()->date_order = order;
		}
		t.commit();
		return true;
	}

	void user_db::add_removal_hook(std::function<void(long long, Wt::Dbo::Session&)> hook)
	{
		m_removal_hooks.push_back(std::move(hook));
	}

	admin_error user_db::remove_user(long long user_id, const actor& by)
	{
		// After the commit: the list and an open Manage draw again (accounts_revision.hpp).
		const raise_accounts_revision_on_exit raise_after;

		// Checked before anything else: an admin who deletes themselves takes
		// the site's last way in with them, and a member who wants to be gone
		// asks a coach — the same path they already use for a photo or an
		// alumni entry.
		if(by.user_id() == user_id)
		{
			return admin_error::self_removal;
		}

		// Before the guard — see discard_on_unwind.
		const discard_on_unwind discard{dbo()};

		// See change_role(): the last-manager guard below needs the write
		// lock taken before its read, not after — and refuses rather than
		// proceeding when a caller's transaction makes that impossible.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return admin_error::nested_transaction;
		}

		auto user = dbo().find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return admin_error::not_found;
		}

		if(!actor_is_permitted_locked(by))
		{
			return admin_error::not_permitted;
		}

		const auto parsed  = role_from_string(user->role_name);
		const bool manages = parsed.has_value() && can(capabilities_for(*parsed), capability::manage_users);
		if(manages && manager_count_locked(user_id) == 0)
		{
			return admin_error::last_manager;
		}

		for(auto row: dbo().find<session_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}
		for(auto row: dbo().find<claim_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}
		// Ids are AUTOINCREMENT, so no future account can ever be bound to a
		// token row left behind here — but the row itself would keep the
		// departed member's address forever, which is exactly what the
		// README's "nothing of the person remains" promise rules out. Same
		// purge as the two loops above, same table shape.
		for(auto row: dbo().find<verification_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}
		// The account's name history holds its names, so it goes too. Rows
		// where it was the actor are other accounts' history, and keep only
		// its id.
		for(auto row: dbo().find<display_name_change_record>().where("subject_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		// Before the row goes, so a hook that wants to read the account still
		// can. Inside this transaction, so a rollback takes the purge with
		// it. dbo(), not a session of the hook's own choosing: this
		// connection already holds the write lock this transaction opened
		// with, and that is the whole reason the hook is handed a session
		// instead of just an id — see add_removal_hook's comment.
		// run_hooks, so a hook that adds a row and then throws leaves no row.
		run_hooks(dbo(), [&] {
			for(const auto& hook: m_removal_hooks)
			{
				hook(user_id, dbo());
			}
		});

		user.remove();

		// Recorded after the removal and by id only. The trail keeps what was
		// done; it deliberately keeps nothing about who it was done to.
		record_event_locked(by, user_id, "deleted");

		guard->commit();
		return admin_error::none;
	}

	std::vector<auth_event_entry> user_db::events_for(long long subject_id)
	{
		Wt::Dbo::Transaction t{dbo()};

		std::vector<auth_event_entry> out;
		for(const auto& r:
		    dbo().find<auth_event_record>().where("subject_id = ?").bind(subject_id).orderBy("id").resultList())
		{
			auth_event_entry entry;
			entry.id          = r.id();
			entry.actor_id    = r->actor_id;
			entry.subject_id  = r->subject_id;
			entry.event_type  = r->event_type;
			entry.occurred_at = r->occurred_at;
			out.push_back(std::move(entry));
		}
		return out;
	}

	std::size_t user_db::google_only_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return static_cast<std::size_t>(
		  dbo()
		    .query<long long>("select count(1) from auth_user where google_sub is not null and "
		                      "(password_hash is null or password_hash = '')")
		    .resultValue());
	}

	long long user_db::latest_event_id()
	{
		Wt::Dbo::Transaction t{dbo()};
		return dbo().query<long long>("select coalesce(max(id), 0) from auth_event").resultValue();
	}

	bool user_db::in_one_write(const std::function<bool()>& body)
	{
		const discard_on_unwind discard{dbo()};
		auto                    guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return false;
		}
		try
		{
			if(body())
			{
				guard->commit();
				return true;
			}
		}
		catch(...)
		{
			guard->rollback();
			throw;
		}
		guard->rollback();
		return false;
	}

	std::size_t user_db::session_token_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return static_cast<std::size_t>(dbo().find<session_token_record>().resultList().size());
	}

	std::size_t user_db::claim_token_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return static_cast<std::size_t>(dbo().find<claim_token_record>().resultList().size());
	}

	std::size_t user_db::verification_token_count()
	{
		Wt::Dbo::Transaction t{dbo()};
		return static_cast<std::size_t>(dbo().find<verification_token_record>().resultList().size());
	}

	std::string display_name_for(user_db& users, long long user_id)
	{
		const auto user = users.find_user_by_id(user_id);
		return user.has_value() ? user->display_name : std::string{removed_member_name};
	}
} // namespace auth
