#pragma once

#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <optional>
#include <string>

namespace mail
{
	// How often the sending loop wakes. Each member picks their own digest
	// time, so this cannot be a daily job — it ticks, and sends to whoever is
	// due.
	//
	// The digest-time preference is offered on the quarter hour precisely
	// because this is 15: offering a finer setting would promise a punctuality
	// the tick cannot honour.
	inline constexpr int tick_minutes = 15;

	// Whether `recipient` should get a digest now.
	//
	// Deliberately takes an ALREADY-LOCAL time and a plain minutes-from-
	// midnight, so the whole rule is testable without a timezone database. The
	// one line that needs a zone is local_now() below.
	//
	// "Due" is derived from the watermark rather than from a timer having
	// fired, which is what makes a digest missed while the site was down go
	// out on the next tick instead of being lost.
	bool is_due(const Wt::WDateTime&                now_local,
	            int                                 minutes_from_midnight,
	            const std::optional<Wt::WDateTime>& watermark);

	// Now, in the site's configured zone. Thin on purpose: it is the only part
	// of the scheduler that a unit test cannot pin down, so it holds no policy.
	Wt::WDateTime local_now(const std::string& iana_zone);
} // namespace mail
