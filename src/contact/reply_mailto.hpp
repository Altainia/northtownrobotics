#pragma once

// The href of a "Reply by email" link: a mailto: URL (RFC 6068) that opens the
// reader's own mail app addressed to the sender, with the subject and the
// quoted message filled in. Pure strings, no Wt.

#include <cstddef>
#include <string>
#include <string_view>

namespace contact
{
	// Characters (Unicode code points) of the original message quoted.
	inline constexpr std::size_t reply_quote_limit = 1500;

	// Empty when `email` is blank after trimming. The address keeps `@` and
	// percent-encodes everything else outside RFC 3986's unreserved set, so a
	// stored "a@b.org?bcc=x" cannot add a header. Line breaks are CRLF.
	// `received_text` is the already-formatted date.
	std::string reply_mailto(std::string_view email, std::string_view subject, std::string_view body,
	                         std::string_view received_text, std::string_view name);
}
