#include "admin/draft_subject.hpp"

#include <format>

#include "admin/admin_routes.hpp"
#include "admin/draft_item.hpp"
#include "content/content_db.hpp"
#include "text.hpp"

namespace admin
{
	namespace
	{
		// An item kind's subject: the name the draft holds, else the live
		// row's, else "Untitled <kind>".
		template<typename Entry>
		std::optional<draft_subject> item_subject(const draft_entry& draft, content_db& content)
		{
			using traits    = item_traits<Entry>;
			const auto live = traits::find(content, draft.entity_id);
			if(!live.has_value())
			{
				return std::nullopt;
			}
			std::string title;
			if(const auto held = traits::parse(draft.payload.snapshot_json); held.has_value())
			{
				title = traits::name(*held);
			}
			if(text::is_blank(title))
			{
				title = traits::name(*live);
			}
			if(text::is_blank(title))
			{
				title = "Untitled " + std::string{traits::noun};
			}
			return draft_subject{.kind        = traits::kind,
			                     .id          = live->id,
			                     .title       = title,
			                     .label       = draft_label(traits::kind, title),
			                     .editor_path = std::format("{}/{}", path_for(traits::list), live->id),
			                     .live        = live->published};
		}
	} // namespace

	std::optional<draft_subject> subject_of(const draft_entry& draft, content_db& content)
	{
		switch(draft.kind)
		{
			case entity_kind::page:
			{
				const auto page = content.find_page_by_id(draft.entity_id);
				if(!page.has_value())
				{
					return std::nullopt;
				}
				auto title = draft_title(draft, *page);
				auto label = draft_label(entity_kind::page, title);
				return draft_subject{.kind        = entity_kind::page,
				                     .id          = page->id,
				                     .title       = std::move(title),
				                     .label       = std::move(label),
				                     .editor_path = std::format("{}/{}", path_for(screen::pages), page->slug),
				                     .live        = page->published};
			}
			case entity_kind::robot:
				return item_subject<robot_entry>(draft, content);
			case entity_kind::sponsor:
				return item_subject<sponsor_entry>(draft, content);
			case entity_kind::event:
				return item_subject<event_entry>(draft, content);
		}
		return std::nullopt;
	}

	std::optional<draft_subject> subject_of(const unsaved_copy& copy, content_db& content)
	{
		// An empty payload names the item by its live row alone.
		draft_entry live_only;
		live_only.kind      = copy.kind;
		live_only.entity_id = copy.entity_id;
		auto subject        = subject_of(live_only, content);
		if(subject.has_value())
		{
			subject->label = unsaved_label(subject->kind, subject->title);
		}
		return subject;
	}
} // namespace admin
