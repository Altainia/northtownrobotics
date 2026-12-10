#pragma once

#include <string>

#include "mail/message.hpp"

namespace mail
{
	// What one delivery attempt did.
	//
	// `permanent` is the field that matters: a rejected address will be
	// rejected again, so retrying it delays every other message behind it for
	// nothing. A refused connection is the opposite — the same message will
	// very likely go out a minute later.
	struct send_result
	{
		bool        ok{false};
		bool        permanent{false};
		std::string error;
	};

	// An interface rather than Wt::Mail::Client directly, because the paths
	// worth testing — retry, abandon, redaction — are exactly the ones a real
	// SMTP server will not produce on demand.
	class transport
	{
	public:
		virtual ~transport()                       = default;
		virtual send_result send(const message& m) = 0;
	};
} // namespace mail
