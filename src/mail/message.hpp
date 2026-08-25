#pragma once

#include <string>

namespace mail
{
	// Which lane a message travels in. The distinction decides when it is
	// sent, not how — see the spec's "Two classes of message".
	enum class message_kind
	{
		// Somebody is waiting on a page: password reset, email verification.
		// Drained on the next pass, not held for a digest window.
		immediate,
		// Task and contact notifications, gathered into one message per
		// recipient per day at that recipient's own chosen time.
		digest,
	};

	// Plain data, deliberately free of Wt types: composing a message must be
	// testable without a session, a server, or an event loop, and every "what
	// does this mail actually say" test acts on this struct alone.
	struct message
	{
		std::string  to;
		std::string  subject;
		std::string  body;
		message_kind kind{message_kind::immediate};
	};
} // namespace mail
