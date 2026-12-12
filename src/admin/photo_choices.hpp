#pragma once

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Which photos a person's Save offers to delete (People's Save question,
// spec 2026-12-11-help-photo-questions-section-accordion-design.md §2): the
// saved photo the Save replaces, and every photo uploaded into the field
// since the person's popup or page was opened and replaced again before
// saving. Pure, header-only, no Wt: the screen supplies the chain (uploads
// only: a library photo tried out, or a key typed, is never offered, since a
// ticked default would delete an image someone else may want) and the counts.
namespace admin
{
	struct photo_save_choices
	{
		// The saved key, when the Save changes it and nothing but this
		// person uses it.
		std::optional<std::string> previous;
		// Keys in the chain replaced before saving: not the saved key, not
		// the new one, listed and used by nothing, in upload order, each
		// once. Offered whether or not the Save changes the saved photo.
		std::vector<std::string> replaced;

		bool any() const { return previous.has_value() || !replaced.empty(); }
	};

	// `uses(key)` counts every use of `key` the takedown counts (content,
	// drafts, the image list's albums and people), this person's saved row
	// included; `listed(key)` whether the image list has it (a tray photo or
	// a missing key is not). A Save that puts the saved key back has no
	// previous photo, but still offers the uploads replaced on the way.
	inline photo_save_choices choices_for_save(const std::string& saved_key, const std::string& new_key,
	                                           const std::vector<std::string>&                chain,
	                                           const std::function<int(const std::string&)>&  uses,
	                                           const std::function<bool(const std::string&)>& listed)
	{
		photo_save_choices choices;
		if(saved_key != new_key && !saved_key.empty() && listed(saved_key) && uses(saved_key) == 1)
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
