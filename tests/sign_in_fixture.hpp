#pragma once

#include "auth/user_db.hpp"

// A session with a real sign-in behind it: a token row, and its hash on the
// session, as refresh_session now requires. Replaces the old load_session.
inline bool sign_in_for_test(auth::user_db& users, long long user_id, auth::session_data& out)
{
	return users.verify_session_token(users.create_session_token(user_id), out);
}
