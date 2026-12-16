#pragma once

#include <Wt/WDateTime.h>

#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "auth/session_data.hpp"
#include "documents/document.hpp"

// Highlighting a team document (spec 2026-12-15-document-highlights-design.md):
// when a coach's choice ends, and what a viewer is listed, counted and not
// yet shown. Everything a reader sees is derived here at read time from the
// stored rows, so an expiry, a stop or a role change needs no cleanup. Pure:
// no database, no widgets.
namespace documents
{
	enum class span_unit
	{
		days,
		weeks,
	};

	// The coach's choice as the form holds it. Only the fields of `how` are
	// read: without JavaScript every field is posted, the unchosen ones too.
	struct highlight_choice
	{
		enum class kind
		{
			indefinitely,
			for_span,
			until,
		} how{kind::indefinitely};
		int       count{0};
		span_unit unit{span_unit::days};
		// "YYYY-MM-DD" as typed (the date input's value).
		std::string until_date;
	};

	enum class highlight_refusal
	{
		// For: not 1-365 days or 1-52 weeks.
		bad_count,
		// Until: blank, or not a real YYYY-MM-DD date.
		bad_date,
		// Until: a day before today in the team's zone.
		past_date,
		// Until: more than 365 days after today in the team's zone (For's
		// own bound), so no far date can overflow into "no end".
		far_date,
		// `how` is none of the three kinds (a value cast from outside).
		unknown_choice,
	};

	// "Enter a whole number from 1 to 365." (days) / "… 1 to 52." (weeks),
	// "Enter a date.", "Choose today or a later date.", "Choose a date within
	// a year.", "Choose how long to highlight it.".
	std::string_view highlight_refusal_sentence(highlight_refusal r, span_unit unit);

	// When `c` ends, as an instant: nullopt for Indefinitely; For N days the
	// end (the next local midnight) of the day N days after today in `zone`,
	// a week seven days; Until D the end of local day D, today included. A
	// day's end is its next local midnight, so a day with a DST change is 23
	// or 25 hours long; D at most 365 days after today. A null `zone` (no
	// team zone set) is UTC.
	std::expected<std::optional<std::chrono::sys_seconds>, highlight_refusal> highlight_end(
	  const highlight_choice& c, std::chrono::sys_seconds now, const std::chrono::time_zone* zone);

	// The last day a highlight ending at `until` runs through, in `zone` (null:
	// UTC): the day before its end's local midnight. How a stored end is shown
	// as an Until date when the form opens again, a span chosen with For
	// included, since only the end is stored.
	std::chrono::year_month_day last_day_of(std::chrono::sys_seconds until, const std::chrono::time_zone* zone);

	// The day `now` falls on in `zone` (null: UTC).
	std::chrono::year_month_day today_in(std::chrono::sys_seconds now, const std::chrono::time_zone* zone);

	// Became highlighted, and (indefinitely, or not yet at its end).
	inline bool highlighted_now(const document_entry& d, const Wt::WDateTime& now)
	{
		return d.highlighted_at.isValid() && (!d.highlight_until.isValid() || now < d.highlight_until);
	}

	struct highlight_view
	{
		// Highlighted now and may_open: the Highlighted section. Most
		// recently highlighted first, then by title.
		std::vector<document_entry> listed;
		// Highlighted now with the viewer's own role ticked (never through
		// administer_site): the Documents link's glow.
		std::size_t counted{0};
		// The counted ones whose highlight reached the viewer's role after
		// `seen_at` (or never seen), by someone else: the dot and the bell.
		std::set<long long> unseen;
	};

	// `roles` are document_db::highlight_roles(), every document's; `seen_at`
	// when the viewer last opened /documents (nullopt: never).
	highlight_view highlights_for(const auth::session_data& viewer, const std::vector<document_entry>& docs,
	                              const std::vector<highlight_role_entry>& roles,
	                              const std::optional<Wt::WDateTime>& seen_at, const Wt::WDateTime& now);

	// The member area's Documents link (spec "The Documents link"): while any
	// highlight counts for the viewer (highlight_view::counted, seen or not),
	// the class `member-link-highlighted` and the name "Documents, N
	// highlighted" (show_documents_link's aria-label); else no class and
	// plain "Documents".
	struct documents_link
	{
		std::string style_class;
		std::string name;
	};
	documents_link documents_link_for(std::size_t counted);
} // namespace documents
