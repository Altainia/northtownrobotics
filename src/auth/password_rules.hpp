#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace auth
{
	enum class password_problem
	{
		none,
		too_short,
		too_common,
		contains_username,
	};

	// NIST SP 800-63B's floor for a user-chosen secret.
	inline constexpr std::size_t min_password_length = 8;

	// Deliberately three rules and no more. NIST SP 800-63B recommends AGAINST
	// composition requirements ("must contain a symbol") and AGAINST forced
	// expiry, because both push people toward predictable transformations of a
	// weak base. A school is likely to ask for exactly those two things; the
	// tests record that leaving them out was a decision.
	password_problem check_password(const std::string& password, const std::string& username);

	// User-facing text. Unlike the abuse controls on the contact form, these are
	// genuine user errors on an authenticated flow, so they say what to fix.
	std::string_view password_message(password_problem problem);
} // namespace auth
