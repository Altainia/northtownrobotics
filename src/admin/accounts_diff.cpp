#include "accounts_diff.hpp"

#include <cstddef>
#include <map>

namespace admin
{
	account_changes diff_accounts(const std::vector<drawn_account_row>& before,
	                              const std::vector<drawn_account_row>& after)
	{
		// Where each drawn row was, by id.
		std::map<long long, std::size_t> drawn_at;
		for(std::size_t i = 0; i < before.size(); ++i)
		{
			drawn_at.emplace(before[i].id, i);
		}
		std::map<long long, bool> still_there;
		for(const auto& row: after)
		{
			still_there.emplace(row.id, true);
		}

		account_changes out;
		for(const auto& row: before)
		{
			if(!still_there.contains(row.id))
			{
				out.removed.push_back(row.id);
			}
		}
		// The rows that stayed keep their drawing only while they come in
		// the drawn order: one that comes before a row it was drawn after is
		// drawn again at its new place. Greedy, so a row moved down redraws
		// the rows it passed rather than itself; either way the order is
		// right and nothing unchanged is left out of place.
		bool        any_kept  = false;
		std::size_t last_kept = 0;
		for(const auto& row: after)
		{
			const auto drawn = drawn_at.find(row.id);
			if(drawn == drawn_at.end())
			{
				out.added.push_back(row.id);
				continue;
			}
			const bool same_words = before[drawn->second].fingerprint == row.fingerprint;
			const bool in_order   = !any_kept || drawn->second > last_kept;
			if(same_words && in_order)
			{
				any_kept  = true;
				last_kept = drawn->second;
				continue;
			}
			out.changed.push_back(row.id);
		}
		return out;
	}
} // namespace admin
