#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "role.hpp"
#include "session_data.hpp"

namespace auth
{
	struct user_entry
	{
		long long   id{0};
		std::string username;
		std::string display_name;
		role        user_role{role::student};
		// False between creation and claim. Ask has_usable_credential() for the
		// real "can this person sign in?" question — that is the function a
		// second sign-in method extends.
		bool        has_password{false};
	};

	enum class create_error
	{
		none,
		username_taken,
		invalid_username,
	};

	struct created_account
	{
		long long   user_id{0};
		// Raw, returned once, never stored. Hand it over out-of-band.
		std::string claim_token;
	};

	// The only class that touches the auth tables.
	class user_db
	{
	public:
		explicit user_db(const std::string& db_path);

		// ── Provisioning ──────────────────────────────────────────────────────
		// Creates an account with no password and mints a claim token for it.
		// actor_id is the acting user, or 0 for the system (--create-admin).
		std::expected<created_account, create_error> create_user(const std::string& username,
		                                                         const std::string& display_name,
		                                                         role               user_role,
		                                                         long long          actor_id);

		// ── Reads ─────────────────────────────────────────────────────────────
		std::optional<user_entry> find_user(const std::string& username);
		std::optional<user_entry> find_user_by_id(long long user_id);
		std::vector<user_entry>   list_users(); // ordered by username
		std::size_t               user_count();
		// How many accounts hold manage_users. The last-manager guard reads this.
		std::size_t               manager_count();

		int schema_version();

	private:
		// Assumes the caller holds a transaction.
		std::optional<user_entry> entry_from_id_locked(long long user_id);
		void                      record_event_locked(long long          actor_id,
		                                              long long          subject_id,
		                                              const std::string& event_type);

		Wt::Dbo::Session m_dbo;
	};

	// Lowercase ASCII letters, digits, and '.', '-', '_'; 1-64 characters.
	// Usernames appear in URLs and in printed claim links, so anything needing
	// escaping is refused rather than encoded.
	bool valid_username(const std::string& username);
} // namespace auth
