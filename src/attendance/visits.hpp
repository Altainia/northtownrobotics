#pragma once

#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "attendance/team_clock.hpp"

// Deriving visits from raw entries (attendance spec §3). Nothing here is
// stored: a day is built again every time it is shown, so a late entry or a
// correction simply changes what the next build sees.
namespace attendance
{
	// The double-press window (global constraints). A terminal entry this
	// close to the same student's previous counting terminal entry, or
	// closer, is ignored.
	inline constexpr std::chrono::seconds double_press_window{60};

	// One entry, as derivation needs it.
	struct entry_view
	{
		long long   id{0};
		sys_seconds at{};
		// From the terminal (true) or added as a correction (false).
		bool terminal{true};
		// Set aside: it never counts.
		bool voided{false};
	};

	struct visit
	{
		sys_seconds arrived{};
		// nullopt for the unpaired last arrival of an open or forgotten day.
		std::optional<sys_seconds> left;
	};

	struct day_record
	{
		year_month_day     day{};
		std::vector<visit> visits;
		// An unpaired last arrival on a day that has ended: the length of
		// that visit is unknown, and it adds no hours.
		bool forgot_sign_out{false};
		// An unpaired last arrival on a day that has not ended yet: still in
		// the building. Adds no hours either, until the departure arrives.
		bool open{false};
		// The sum of the paired visits' lengths, in real elapsed time.
		std::chrono::seconds counted{0};
	};

	// One student's day. `entries` may be in any order and may include
	// entries from other days (they are left out). Voided entries are left
	// out, then double presses are dropped, then the rest pair up: first with
	// second, third with fourth. A voided or correction entry is never the
	// "previous" entry the double-press rule measures from.
	day_record derive_day(year_month_day day, std::vector<entry_view> entries, sys_seconds now,
	                      const time_zone* zone);

	// Whether derive_day kept the entry `id` (it was not voided, not a double
	// press, and on that day): what a terminal reply needs to tell "arrived"
	// or "left" from "duplicate".
	struct counted_entry
	{
		long long id{0};
		// True when it begins a visit; false when it ends one.
		bool arrival{true};
	};
	std::vector<counted_entry> counting_entries(year_month_day day, std::vector<entry_view> entries,
	                                            const time_zone* zone);

	// What one entry on a day was, as the record and the correction popup
	// name it: "Signed in", "Signed out", "Pressed again (not counted)" — a
	// terminal press within double_press_window of the one before — or set
	// aside.
	enum class entry_kind
	{
		signed_in,
		signed_out,
		pressed_again,
		set_aside,
	};

	struct labelled_entry
	{
		long long   id{0};
		sys_seconds at{};
		entry_kind  kind{entry_kind::signed_in};
		// Added as a correction, not pressed at the door terminal.
		bool correction{false};
		// For a correction: who added it, from the correction log. Empty when
		// the log has no row for it.
		std::string added_by;
		// For a set-aside entry: why.
		std::string reason;
	};

	// Every entry on `day`, in time order (then by id), each labelled by the
	// same rule derive_day counts with. Pure: the caller looks up who added
	// each correction (`added_by`, by entry id, from the correction log) and
	// why each set-aside entry was set aside (`set_aside_reasons`, by entry
	// id, from the voids).
	std::vector<labelled_entry> label_entries(year_month_day day, const std::vector<entry_view>& entries,
	                                          const time_zone*                        zone,
	                                          const std::map<long long, std::string>& added_by,
	                                          const std::map<long long, std::string>& set_aside_reasons);

	// Every local day the entries fall on, oldest first, each built by
	// derive_day. A day whose entries were all set aside is included (it has
	// no visits, and sum() does not count it), so the record can show what
	// was set aside on it.
	std::vector<day_record> derive_days(const std::vector<entry_view>& entries, sys_seconds now,
	                                    const time_zone* zone);

	struct totals
	{
		std::chrono::seconds hours{0};
		// Days with at least one entry that counts, a forgotten sign-out
		// included.
		int days{0};
		// Days with a forgotten sign-out: "unknown hours".
		int unknown_days{0};
	};

	totals sum(const std::vector<day_record>& days);
} // namespace attendance
