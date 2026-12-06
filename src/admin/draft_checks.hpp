#pragma once

#include <optional>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/draft_item.hpp"
#include "admin/draft_payload.hpp"
#include "admin/entity_snapshot.hpp"
#include "content/content_db.hpp"
#include "widgets/render_context.hpp"

// Save draft's checks, one per kind of item, with no form: what a draft of
// that kind may hold. The editors call them (and only mark their fields
// around the answer), and so does the preview of unsaved changes, so a Save
// draft from either refuses exactly the same things in the same words.
namespace admin
{
	// Which control a refusal is about, for an editor to mark.
	enum class draft_field
	{
		slug,
		title,
		name,
		url,
		// An event's date (its starts_at), its end time and its end date.
		starts_at,
		ends_at,
		end_date,
		// The item's image key, or (for a page) section `section_id`'s.
		image,
	};

	struct draft_field_mark
	{
		draft_field field{draft_field::name};
		// A page's image key: the section it is in.
		long long   section_id{0};
		// The words under the field.
		std::string message;
		// What the refusal says when this is the field it reports: a page
		// marks every image key at fault and reports the first, which is the
		// first in the form's order, not necessarily in the draft's.
		std::string sentence;
		// A tray photo with no alt text: the placement fields to write it in
		// are shown.
		bool        needs_alt_text{false};
	};

	// Nothing refused (`sentence` empty), or why not and the fields at fault.
	struct draft_refusal
	{
		// Without the caller's lead: "the robot needs a name."
		std::string                   sentence;
		// True when the sentence is one of its own ("<lead>. <sentence>"),
		// a robot gallery's refusal to move; otherwise "<lead>: <sentence>".
		bool                          stands_alone{false};
		std::vector<draft_field_mark> marks;

		explicit operator bool() const { return !sentence.empty(); }
		// The sentence after `lead` ("The draft was not saved", "Nothing was
		// published"), punctuated as the editors have always said it.
		std::string led(const std::string& lead) const
		{
			return lead + (stands_alone ? ". " : ": ") + sentence;
		}
	};

	// A page section's placement `where`: "section:<id>", or
	// "section:new-<n>" for one a draft added (id -n).
	inline std::string placement_where(long long section_id)
	{
		return section_id < 0 ? "section:new-" + std::to_string(-section_id) : "section:" + std::to_string(section_id);
	}

	// What a page draft's checks compare against.
	struct page_draft_base
	{
		// The page's row id: no other page may hold the slug.
		long long                                 page_id{0};
		// The live page's sections, and the readable saved draft's (none
		// without one, or when it cannot be read): a drafter keeps a key
		// either already holds in that section, even one they may not see.
		std::vector<section_entry>                live_sections;
		std::optional<std::vector<section_entry>> draft_sections;
	};

	// The base for page `page_id` as the stores hold it now, over `draft`
	// (the saved draft, if any).
	page_draft_base page_draft_base_of(const render_context& ctx, long long page_id,
	                                   const std::optional<draft_entry>& draft);

	// Save draft's check of a page: its slug (present, not reserved, slug
	// shaped, nobody else's), its title, then every image section's key (a
	// drafter only what they may see, or what is kept; a tray photo with the
	// alt text its placement in `placements` carries).
	draft_refusal page_draft_refusal(const render_context& ctx, const page_snapshot& state,
	                                 const std::vector<placement>& placements, const page_draft_base& base);

	// Add section's and Delete section's check: the image keys alone, the
	// drafter's question only (a tray photo's alt text is Save draft's,
	// asked where its words are written).
	draft_refusal page_section_keys_refusal(const render_context& ctx, const page_snapshot& state,
	                                        const page_draft_base& base);

	// What an item draft's checks compare against.
	template<typename Entry>
	struct item_draft_base
	{
		// The live row: its id (no other robot may hold the slug), its slug
		// (the gallery moves from there), its website (kept as it is) and
		// its image key (kept for a drafter).
		Entry                      live;
		// The readable saved draft's image key: kept for a drafter too.
		std::optional<std::string> draft_image_key;
	};

	// The base for item `id` as the stores hold it now, over `draft`; none
	// when the item no longer exists.
	template<typename Entry>
	std::optional<item_draft_base<Entry>> item_draft_base_of(const render_context& ctx, long long id,
	                                                         const std::optional<draft_entry>& draft);

	// Save draft's check of a robot, a sponsor or an event (item_traits):
	// its name or title and the kind's own fields, then its image key as a
	// page's.
	template<typename Entry>
	draft_refusal item_draft_refusal(const render_context& ctx, const Entry& state,
	                                 const std::vector<placement>& placements, const item_draft_base<Entry>& base);

	// What a write of `state` saves, once item_draft_refusal has passed it:
	// a sponsor's bare domain completed to https://, as people write it.
	// Nothing for the other kinds.
	template<typename Entry>
	void complete_item_draft(Entry& state, const item_draft_base<Entry>& base);

	extern template std::optional<item_draft_base<robot_entry>>
	item_draft_base_of(const render_context&, long long, const std::optional<draft_entry>&);
	extern template std::optional<item_draft_base<sponsor_entry>>
	item_draft_base_of(const render_context&, long long, const std::optional<draft_entry>&);
	extern template std::optional<item_draft_base<event_entry>>
	item_draft_base_of(const render_context&, long long, const std::optional<draft_entry>&);
	extern template draft_refusal item_draft_refusal(const render_context&, const robot_entry&,
	                                                 const std::vector<placement>&,
	                                                 const item_draft_base<robot_entry>&);
	extern template draft_refusal item_draft_refusal(const render_context&, const sponsor_entry&,
	                                                 const std::vector<placement>&,
	                                                 const item_draft_base<sponsor_entry>&);
	extern template draft_refusal item_draft_refusal(const render_context&, const event_entry&,
	                                                 const std::vector<placement>&,
	                                                 const item_draft_base<event_entry>&);
	extern template void complete_item_draft(robot_entry&, const item_draft_base<robot_entry>&);
	extern template void complete_item_draft(sponsor_entry&, const item_draft_base<sponsor_entry>&);
	extern template void complete_item_draft(event_entry&, const item_draft_base<event_entry>&);
} // namespace admin
