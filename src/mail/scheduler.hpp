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

	// Converts a UTC instant to wall-clock time in `iana_zone`.
	//
	// The ONE conversion path in this module: local_now() below is just this
	// applied to the current instant, and mail_service.cpp uses it directly
	// to convert a stored (UTC) watermark for the is_due comparison, without
	// ever mixing a local value into a comparison that expects UTC — that mix
	// is exactly what let a digest re-report what the previous one already
	// covered.
	//
	// On an unknown zone name or a build with no tzdata, returns `utc`
	// unchanged rather than throwing — an exception here would take the
	// sending thread down over a configuration typo.
	Wt::WDateTime to_local(const Wt::WDateTime& utc, const std::string& iana_zone);

	// Now, in the site's configured zone. Thin on purpose: it is the only part
	// of the scheduler that a unit test cannot pin down, so it holds no policy.
	Wt::WDateTime local_now(const std::string& iana_zone);
} // namespace mail
