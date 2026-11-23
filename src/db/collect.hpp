#pragma once

#include <functional>
#include <type_traits>
#include <utility>
#include <vector>

// Turning a Wt::Dbo query result into a vector of plain entries.
//
// Twelve `load_*` methods across content_db, media_db, mail::queue and
// revision_db ended with the identical four lines — declare a vector, range-for
// the results, push_back(to_entry(row)) — and this is those four lines, once.
//
// IT STAYS A HAND-WRITTEN LOOP, and that is not a stopgap awaiting <ranges>.
// Wt::Dbo::collection is NOT a std::ranges::input_range, for two independent
// reasons in Wt/Dbo/collection.h (checked against the vendored 4.13.1 headers,
// by compiling the static_assert rather than by reading):
//
//   * const_iterator::operator*() is declared NON-const, so
//     iter_reference_t<const It> is ill-formed and std::indirectly_readable
//     fails outright;
//   * it returns C BY VALUE while the nested `reference` typedef says C&,
//     which fails the same concept a second way.
//
// So no views::transform, no ranges::to, no ranges::copy — not today and not
// after any amount of standard-library progress, because the obstacle is in
// Wt rather than in the algorithms. Anyone arriving here to "modernise this
// loop" would find that out the slow way; this comment is the shortcut.
namespace db
{
	// `project` is applied to each row. Deliberately eager rather than lazy:
	// several callers project through something that reads the database, and
	// a lazy view would defer those reads past the transaction that is open
	// around this call.
	template<class Results, class Project>
	auto collect(const Results& results, Project project)
	{
		using value = std::decay_t<decltype(std::invoke(project, *results.begin()))>;
		std::vector<value> out;
		for(const auto& row: results)
		{
			out.push_back(std::invoke(project, row));
		}
		return out;
	}
} // namespace db
