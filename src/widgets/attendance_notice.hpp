#pragma once

#include <string>

// One forgotten sign-out as the notification bell shows it (attendance spec
// §6): a day the student arrived and never signed out, still unresolved and
// not yet seen. Built by attendance::bell_notices; carried to
// the bell as plain text and a link, so src/tasks/notification_badge can take
// a source of these without depending on src/attendance (the same reason
// contact_notice.hpp is its own header).
struct attendance_notice
{
	// The local day, "YYYY-MM-DD": the suffix of the row's link id,
	// "notification-attendance-<date_iso>".
	std::string date_iso;
	// "You didn't sign out on Wednesday, November 18. Ask a coach to add your
	// departure time.", the day in the reader's order (display::bell_date).
	std::string sentence;
	// The student's own record, anchored to that day. A plain URL, not an
	// internal path: the fragment is the anchor, and a Wt internal path
	// carries no fragment.
	std::string href;
};
