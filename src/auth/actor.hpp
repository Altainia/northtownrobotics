#pragma once

#include <optional>

namespace auth
{
	// Who is performing an administrative act in user_db: the system
	// (--create-admin, a self-service password reset), or a user by id.
	//
	// This used to be a bare `long long actor_id` where 0 meant the system,
	// which passes every authority check. A signed-out session's user id is
	// also 0, so a handler that forgot to check the sign-in acted with full
	// authority. Now the system can only be named as actor::system(), and
	// actor::user(0) (or any id that is not positive) is a user no check
	// accepts. There is deliberately no conversion from an integer.
	class actor
	{
	public:
		static constexpr actor system() noexcept { return actor{true, 0}; }
		static constexpr actor user(long long id) noexcept { return actor{false, id}; }

		constexpr bool is_system() const noexcept { return m_system; }

		// The id of a user actor, nullopt for the system.
		constexpr std::optional<long long> user_id() const noexcept
		{
			if(m_system)
			{
				return std::nullopt;
			}
			return m_id;
		}

		// A user actor whose id could name a row. The system is not one.
		constexpr bool is_valid_user() const noexcept { return !m_system && m_id > 0; }

		// Only for writing an auth_event row, whose stored convention is
		// unchanged: 0 for the system, the id otherwise.
		constexpr long long stored_id() const noexcept { return m_system ? 0 : m_id; }

		friend constexpr bool operator==(const actor&, const actor&) = default;

	private:
		constexpr actor(bool system, long long id) noexcept : m_system{system}, m_id{id} {}

		bool      m_system;
		long long m_id;
	};
}
