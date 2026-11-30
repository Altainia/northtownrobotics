#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "content/content_db.hpp"
#include "content/needs_input.hpp"

namespace admin
{
	// The marker the recreation uses for something the live site does not
	// publish. Spelled once, in content/needs_input.hpp, because README.md and
	// docs/known-issues.md both carry a `grep -rn` count of it, the overview's
	// number has to be the same number, and the public renderers hide exactly
	// that spelling.
	inline constexpr std::string_view needs_input_marker = content::needs_input_marker;

	// Occurrences of the marker in `text`, not lines containing it.
	//
	// README.md counts these with `grep -rn NEEDS-INPUT content/`, which
	// counts lines — and a fixture body is one JSON string with embedded \n,
	// so several markers in one page's body are one grep line and several
	// things the team still owes. Occurrences is the honest number.
	int count_needs_input(std::string_view text);

	// One place that still carries the marker, and where to fix it.
	struct needs_input_hit
	{
		// "Page: FRC", "Page: FRC, section 2", "Robot: Tim (2025)",
		// "Sponsor: Alpha Inc", "Event: Kickoff". Tier 1 only: every one of
		// these is text the CMS edits, never a person's name.
		std::string where;
		// The admin editor that changes it (/admin/pages/<slug>,
		// /admin/robots/<id>, /admin/sponsors/<id>, /admin/events/<id>).
		std::string editor_path;
		// Markers in that place: at least 1.
		int count{0};
	};

	// Every page (its own fields, then each section in order), robot,
	// sponsor and event that carries the marker, drafts included.
	//
	// Counted over exactly the text content_export would write for each one
	// (entity_snapshot's to_json), so the hits always add up to the count of
	// markers in an export — the number README.md's grep is checked against
	// — rather than over a second definition of "tier-1 text" that would
	// drift from it the first time a field was added. Pages, then robots,
	// sponsors and events, each in the order content_db loads them. Throws
	// what content_db throws on an unreadable database.
	std::vector<needs_input_hit> find_needs_input(content_db& content);

	// The total over `hits`.
	int needs_input_total(const std::vector<needs_input_hit>& hits);
} // namespace admin
