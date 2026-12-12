#pragma once

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Which photos a person's Save offers to delete (People's Save question,
// spec 2026-12-11-help-photo-questions-section-accordion-design.md §2): the
// saved photo the Save replaces, and every photo put in the field since the
// person's popup or page was opened and replaced again before saving. Pure,
// header-only, no Wt: the screen supplies the counts.
namespace admin
{
	struct photo_save_choices
	{
		// The saved key, when the Save changes it and nothing but this
		// person uses it.
		std::optional<std::string> previous;
		// Keys taken by the field and replaced before saving: not the saved
		// key, not the new one, listed and used by nothing, in pick order,
		// each once.
		std::vector<std::string> replaced;

		bool any() const { return previous.has_value() || !replaced.empty(); }
	};

	// `uses(key)` counts every use of `key` the takedown counts (content,
	// drafts, the image list's albums and people), this person's saved row
	// included; `listed(key)` whether the image list has it (a tray photo or
	// a missing key is not). A Save that puts the saved key back asks
	// nothing: a change undone is no change, and a photo picked on the way
	// is left to the Unused list, as an abandoned pick is.
	inline photo_save_choices choices_for_save(const std::string& saved_key, const std::string& new_key,
	                                           const std::vector<std::string>&                chain,
	                                           const std::function<int(const std::string&)>&  uses,
	                                           const std::function<bool(const std::string&)>& listed)
	{
		photo_save_choices choices;
		if(saved_key == new_key)
		{
			return choices;
		}
		if(!saved_key.empty() && listed(saved_key) && uses(saved_key) == 1)
		{
			choices.previous = saved_key;
		}
		for(const auto& key: chain)
		{
			if(key.empty() || key == saved_key || key == new_key)
			{
				continue;
			}
			if(std::ranges::find(choices.replaced, key) != choices.replaced.end())
			{
				continue;
			}
			if(listed(key) && uses(key) == 0)
			{
				choices.replaced.push_back(key);
			}
		}
		return choices;
	}
} // namespace admin
