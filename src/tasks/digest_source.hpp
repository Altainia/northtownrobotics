#pragma once

#include <vector>

#include "auth/user_db.hpp"
#include "mail/mail_service.hpp"
#include "tasks/task_db.hpp"

namespace tasks
{
	// The adapter mail::service's task digest source is set to.
	//
	// task_db knows who opted in and what is unread, user_db knows which
	// addresses are verified and what each member's role may still do, and
	// mail::service knows neither — composing them is what keeps mail/ free of
	// both, so this is the one place auth/ and tasks/ meet for the digest.
	//
	// A free function rather than a lambda inside main() because both of its
	// gates are egress checks — a VERIFIED address, and a role that still
	// holds use_task_board — and nothing inside main() is reachable by a test.
	//
	// The two stores are taken by reference, not opened here: the caller owns
	// their lifetime, which on the sending thread means opening them per tick
	// rather than holding a Wt::Dbo::Session open for weeks.
	std::vector<mail::service::task_digest_recipient> digest_recipients(task_db& tasks_store, auth::user_db& users);
} // namespace tasks
