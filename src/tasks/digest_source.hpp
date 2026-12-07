#pragma once

#include <string>
#include <vector>

#include "auth/user_db.hpp"
#include "mail/task_digest.hpp"
#include "tasks/task_db.hpp"

namespace tasks
{
	// The verb phrase a digest line uses for a raw task_event / notification kind,
	// shaped to fit the digest's "<actor> <phrase> on \"<title>\"" template.
	std::string digest_verb(const std::string& kind);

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
	//
	// `is_due` is asked, per candidate, once there is a real verified address
	// to ask about and BEFORE anything is read off the board. It is the
	// caller's question — only mail::service holds the clock and the watermark
	// row that answer it — and passing it in rather than filtering the result
	// afterwards is what stops the expensive half of this function running for
	// every opted-in member on all 96 ticks of the day. See
	// mail::digest_due_predicate.
	std::vector<mail::task_digest_recipient> digest_recipients(task_db&                          tasks_store,
	                                                           auth::user_db&                    users,
	                                                           const mail::digest_due_predicate& is_due);
} // namespace tasks
