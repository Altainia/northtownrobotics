#include "tasks/board_diff.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace tasks
{
	namespace
	{
		// The cards of one column in drawn order.
		std::vector<const drawn_card*> column_of(const std::vector<drawn_card>& cards, status column)
		{
			std::vector<const drawn_card*> out;
			for(const auto& c: cards)
			{
				if(c.column == column)
				{
					out.push_back(&c);
				}
			}
			std::ranges::stable_sort(out, {}, &drawn_card::position);
			return out;
		}

		// The indices of `values` in a longest strictly increasing run (not
		// necessarily contiguous): the cards that kept their order.
		std::set<std::size_t> longest_increasing(const std::vector<int>& values)
		{
			// tails[k]: the index ending the best run of length k + 1 so far.
			std::vector<std::size_t> tails;
			std::vector<long long>   previous(values.size(), -1);
			for(std::size_t i = 0; i < values.size(); ++i)
			{
				const auto at = std::ranges::lower_bound(tails, values[i], {}, [&](std::size_t j) { return values[j]; });
				const auto k  = static_cast<std::size_t>(at - tails.begin());
				previous[i]   = k == 0 ? -1 : static_cast<long long>(tails[k - 1]);
				if(at == tails.end())
				{
					tails.push_back(i);
				}
				else
				{
					*at = i;
				}
			}
			std::set<std::size_t> kept;
			for(long long i = tails.empty() ? -1 : static_cast<long long>(tails.back()); i >= 0; i = previous[i])
			{
				kept.insert(static_cast<std::size_t>(i));
			}
			return kept;
		}
	} // namespace

	board_changes diff_board(const std::vector<drawn_card>& before, const std::vector<drawn_card>& after)
	{
		std::map<long long, const drawn_card*> was;
		for(const auto& c: before)
		{
			was.emplace(c.id, &c);
		}
		std::map<long long, const drawn_card*> now;
		for(const auto& c: after)
		{
			now.emplace(c.id, &c);
		}

		board_changes out;
		for(const auto& [id, c]: was)
		{
			if(!now.contains(id))
			{
				out.removed.push_back(id);
			}
		}

		std::set<long long> moved;
		for(const auto column: all_statuses)
		{
			// The cards that were in this column before and still are, in
			// their new order, each with its old place among them.
			const auto               old_order = column_of(before, column);
			std::map<long long, int> old_rank;
			for(const auto* c: old_order)
			{
				old_rank.emplace(c->id, static_cast<int>(old_rank.size()));
			}
			std::vector<long long> stayed;
			std::vector<int>       ranks;
			for(const auto* c: column_of(after, column))
			{
				const auto prior = was.find(c->id);
				if(prior == was.end())
				{
					continue;
				}
				if(prior->second->column != column)
				{
					moved.insert(c->id);
					continue;
				}
				stayed.push_back(c->id);
				ranks.push_back(old_rank.at(c->id));
			}
			const auto kept = longest_increasing(ranks);
			for(std::size_t i = 0; i < stayed.size(); ++i)
			{
				if(!kept.contains(i))
				{
					moved.insert(stayed[i]);
				}
			}
		}

		for(const auto& [id, c]: now)
		{
			const auto prior = was.find(id);
			if(prior == was.end())
			{
				out.added.push_back(id);
			}
			else if(moved.contains(id))
			{
				out.moved.push_back(id);
			}
			else if(prior->second->fingerprint != c->fingerprint)
			{
				out.changed.push_back(id);
			}
		}
		return out;
	}
} // namespace tasks
