#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "media/asset.hpp"

// The order of the people on /admin/media/people and the public Staff and
// Alumni sections, and the sentences that say where someone is in it. Pure:
// no Wt, no database.
//
// Staff are ordered by `ordinal`, then name, and a move rewrites the ordinals
// only (1…N), never the array, so an index names the same coach across
// moves. Alumni are ordered by the manifest's array, drawn grouped by year
// (newest first, no year last); every alumni write groups the array first, so
// a move stays within the person's year.
namespace admin
{
	// Staff indices in drawn order: by ordinal, then name; stable.
	std::vector<std::size_t> staff_order(const std::vector<staff_entry>& staff);

	// One graduation year's alumni, as indices into the array, in array order.
	struct alumni_group
	{
		int                      grad_year;
		std::vector<std::size_t> indices;
	};

	// The alumni's year groups: newest year first, no year (0) last.
	std::vector<alumni_group> alumni_groups(const std::vector<alumni_entry>& alumni);

	// "Class of 2024", or "No year" for 0.
	std::string alumni_group_label(int grad_year);

	// Puts the array in grouped order, stable within a year. Returns
	// new_index[old_index].
	std::vector<std::size_t> group_alumni(std::vector<alumni_entry>& alumni);

	enum class move_to
	{
		first,
		earlier,
		later,
		last
	};

	// The position a move leads to from `position` in a list of `count`,
	// clamped to the list.
	std::size_t target_of(move_to move, std::size_t position, std::size_t count);

	// Moves staff[index] to `to_position` (clamped) in staff_order and
	// renumbers every ordinal 1…N in the new order. The array is untouched.
	void move_staff(std::vector<staff_entry>& staff, std::size_t index, std::size_t to_position);

	// Groups the array, then moves alumni[index] to `to_position` (clamped)
	// within their year's run. Returns their new index.
	std::size_t move_alumnus(std::vector<alumni_entry>& alumni, std::size_t index, std::size_t to_position);

	// Sets alumni[index]'s year, groups the array and puts them last in that
	// year's run (whether or not the year changed). Returns their new index.
	std::size_t move_alumnus_to_year(std::vector<alumni_entry>& alumni, std::size_t index, int grad_year);

	// Where a new alumnus of `grad_year` goes in a grouped array: the end of
	// their year's run (before the first who graduated earlier, or no year),
	// else last.
	std::size_t alumni_insert_at(const std::vector<alumni_entry>& alumni, int grad_year);

	// "Position 3 of 7 — after “A”, before “B”", the first and last forms,
	// "The only coach"; empty for a position past the end.
	std::string staff_position_sentence(const std::vector<std::string>& names_in_order, std::size_t position);

	// "Position 2 of 5 in Class of 2024 — …" ("with no year" for 0), "The
	// only alumnus in Class of 2024", "The only alumnus with no year"; empty
	// for a position past the end.
	std::string alumni_position_sentence(const std::vector<std::string>& names_in_group, std::size_t position,
	                                     int grad_year);
} // namespace admin
