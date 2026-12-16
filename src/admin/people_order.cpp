#include "admin/people_order.hpp"

#include <algorithm>
#include <format>
#include <numeric>
#include <utility>

#include "list_placement.hpp"

namespace admin
{
	namespace
	{
		std::string quoted(const std::string& name)
		{
			return "“" + name + "”";
		}

		// "Position 2 of 5<where> — after “A”, before “B”" and its first and
		// last forms; empty past the end. The only-one case is the caller's.
		std::string position_with(const std::vector<std::string>& names, std::size_t position,
		                          const std::string& where)
		{
			const auto count = names.size();
			const auto lead  = std::format("Position {} of {}{} — ", position + 1, count, where);
			if(position == 0)
			{
				return lead + "first, before " + quoted(names[1]);
			}
			if(position + 1 == count)
			{
				return lead + "last, after " + quoted(names[position - 1]);
			}
			return lead + "after " + quoted(names[position - 1]) + ", before " + quoted(names[position + 1]);
		}

		// A year's rank in the grouped order: newest first, no year (0) last.
		bool year_before(int a, int b)
		{
			if(a == 0 || b == 0)
			{
				return a != 0 && b == 0;
			}
			return a > b;
		}
	} // namespace

	std::vector<std::size_t> staff_order(const std::vector<staff_entry>& staff)
	{
		std::vector<std::size_t> order(staff.size());
		std::iota(order.begin(), order.end(), std::size_t{0});
		std::ranges::stable_sort(order, [&staff](std::size_t a, std::size_t b) {
			return std::tie(staff[a].ordinal, staff[a].name) < std::tie(staff[b].ordinal, staff[b].name);
		});
		return order;
	}

	std::vector<alumni_group> alumni_groups(const std::vector<alumni_entry>& alumni)
	{
		std::vector<alumni_group> groups;
		for(std::size_t i = 0; i < alumni.size(); ++i)
		{
			const int year  = alumni[i].grad_year;
			auto      found = std::ranges::find(groups, year, &alumni_group::grad_year);
			if(found == groups.end())
			{
				groups.push_back(alumni_group{.grad_year = year, .indices = {}});
				found = std::prev(groups.end());
			}
			found->indices.push_back(i);
		}
		std::ranges::stable_sort(groups, year_before, &alumni_group::grad_year);
		return groups;
	}

	std::string alumni_group_label(int grad_year)
	{
		return grad_year == 0 ? std::string{"No year"} : "Class of " + std::to_string(grad_year);
	}

	std::vector<std::size_t> group_alumni(std::vector<alumni_entry>& alumni)
	{
		std::vector<std::size_t>  new_index(alumni.size());
		std::vector<alumni_entry> grouped;
		grouped.reserve(alumni.size());
		for(const auto& group: alumni_groups(alumni))
		{
			for(const auto old: group.indices)
			{
				new_index[old] = grouped.size();
				grouped.push_back(std::move(alumni[old]));
			}
		}
		alumni = std::move(grouped);
		return new_index;
	}

	std::size_t target_of(move_to move, std::size_t position, std::size_t count)
	{
		if(count == 0)
		{
			return 0;
		}
		const auto last = count - 1;
		const auto at   = std::min(position, last);
		switch(move)
		{
		case move_to::first:
			return 0;
		case move_to::earlier:
			return at == 0 ? 0 : at - 1;
		case move_to::later:
			return std::min(at + 1, last);
		case move_to::last:
			return last;
		}
		return at;
	}

	void move_staff(std::vector<staff_entry>& staff, std::size_t index, std::size_t to_position)
	{
		auto order = staff_order(staff);
		if(const auto found = std::ranges::find(order, index); found != order.end())
		{
			order.erase(found);
			order.insert(order.begin() + static_cast<std::ptrdiff_t>(std::min(to_position, order.size())), index);
		}
		for(std::size_t position = 0; position < order.size(); ++position)
		{
			staff[order[position]].ordinal = static_cast<int>(position + 1);
		}
	}

	std::size_t move_alumnus(std::vector<alumni_entry>& alumni, std::size_t index, std::size_t to_position)
	{
		if(index >= alumni.size())
		{
			return index;
		}
		const auto at   = group_alumni(alumni)[index];
		const int  year = alumni[at].grad_year;
		// The year's run in the grouped array.
		auto begin = at;
		while(begin > 0 && alumni[begin - 1].grad_year == year)
		{
			--begin;
		}
		auto end = at + 1;
		while(end < alumni.size() && alumni[end].grad_year == year)
		{
			++end;
		}
		const auto to     = begin + std::min(to_position, end - begin - 1);
		auto       person = std::move(alumni[at]);
		alumni.erase(alumni.begin() + static_cast<std::ptrdiff_t>(at));
		alumni.insert(alumni.begin() + static_cast<std::ptrdiff_t>(to), std::move(person));
		return to;
	}

	std::size_t move_alumnus_to_year(std::vector<alumni_entry>& alumni, std::size_t index, int grad_year)
	{
		if(index >= alumni.size())
		{
			return index;
		}
		auto person      = std::move(alumni[index]);
		person.grad_year = grad_year;
		alumni.erase(alumni.begin() + static_cast<std::ptrdiff_t>(index));
		group_alumni(alumni);
		const auto at = alumni_insert_at(alumni, grad_year);
		alumni.insert(alumni.begin() + static_cast<std::ptrdiff_t>(at), std::move(person));
		return at;
	}

	std::size_t alumni_insert_at(const std::vector<alumni_entry>& alumni, int grad_year)
	{
		for(std::size_t i = 0; i < alumni.size(); ++i)
		{
			if(year_before(grad_year, alumni[i].grad_year))
			{
				return i;
			}
		}
		return alumni.size();
	}

	std::string staff_position_sentence(const std::vector<std::string>& names_in_order, std::size_t position)
	{
		if(position >= names_in_order.size())
		{
			return {};
		}
		if(names_in_order.size() == 1)
		{
			return "The only coach";
		}
		return position_with(names_in_order, position, "");
	}

	std::string alumni_position_sentence(const std::vector<std::string>& names_in_group, std::size_t position,
	                                     int grad_year)
	{
		if(position >= names_in_group.size())
		{
			return {};
		}
		const auto where = grad_year == 0 ? std::string{"with no year"} : "in " + alumni_group_label(grad_year);
		if(names_in_group.size() == 1)
		{
			return "The only alumnus " + where;
		}
		return position_with(names_in_group, position, " " + where);
	}
	person_key staff_key(const std::string& name, const std::string& role)
	{
		return {.name = name, .detail = role};
	}

	person_key alumni_key(const std::string& name, int grad_year)
	{
		return {.name = name, .detail = std::to_string(grad_year)};
	}

	std::optional<drop_place> place_drop(const std::vector<person_key>& drawn,
	                                     const std::vector<person_key>& current, std::size_t from, std::size_t to)
	{
		if(from >= drawn.size() || to >= drawn.size())
		{
			return std::nullopt;
		}
		// list_order::place_in_list reads ids: the drawn people are 1…N by
		// drawn position, and a person now takes the id of the one drawn
		// with their key, else their name, when it is held once in each
		// list; anyone else takes an id nobody was drawn with.
		const auto keyed = [](const std::vector<person_key>& people, const person_key& key) {
			return std::ranges::count(people, key);
		};
		const auto named = [](const std::vector<person_key>& people, const std::string& name) {
			return std::ranges::count(people, name, &person_key::name);
		};
		std::vector<long long> drawn_ids(drawn.size());
		std::iota(drawn_ids.begin(), drawn_ids.end(), 1LL);
		std::vector<long long> current_ids;
		auto                   fresh = static_cast<long long>(drawn.size());
		const auto             id_of = [&](auto at) { return static_cast<long long>(at - drawn.begin()) + 1; };
		for(const auto& person: current)
		{
			if(keyed(drawn, person) == 1 && keyed(current, person) == 1)
			{
				current_ids.push_back(id_of(std::ranges::find(drawn, person)));
			}
			else if(named(drawn, person.name) == 1 && named(current, person.name) == 1)
			{
				current_ids.push_back(id_of(std::ranges::find(drawn, person.name, &person_key::name)));
			}
			else
			{
				current_ids.push_back(++fresh);
			}
		}
		const auto moved  = static_cast<long long>(from) + 1;
		const auto placed = list_order::place_in_list(current_ids, drawn_ids, moved, to);
		if(!placed.has_value())
		{
			return std::nullopt;
		}
		const auto position = [moved](const std::vector<long long>& ids) {
			return static_cast<std::size_t>(std::ranges::find(ids, moved) - ids.begin());
		};
		return drop_place{.from = position(current_ids), .to = position(*placed), .count = current.size()};
	}
} // namespace admin
