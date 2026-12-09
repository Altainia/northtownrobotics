#pragma once

#include <string_view>

namespace auth
{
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
} // namespace auth
