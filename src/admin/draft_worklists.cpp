#include "admin/draft_worklists.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <tuple>

#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/image_picker.hpp"
#include "admin/needs_input.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "content/content_db.hpp"
#include "media/tray_db.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	namespace
	{
		void sort_references(std::vector<image_reference>& refs)
		{
			std::ranges::stable_sort(refs, [](const image_reference& a, const image_reference& b) {
				return std::tie(a.key, a.label) < std::tie(b.key, b.label);
			});
		}

	} // namespace

	std::vector<image_reference> collect_draft_references(const render_context& ctx)
	{
		auto& drafts  = ctx.drafts;
		auto& content = ctx.content;
		auto& tray    = ctx.tray;

		std::set<std::string> in_tray;
		for(const auto& photo: tray.list())
		{
			in_tray.insert(photo.key);
		}

		std::vector<image_reference> refs;
		for(const auto& draft: drafts.all())
		{
			const auto subject = subject_of(draft, content);
			if(!subject.has_value())
			{
				// A draft of an item deleted meanwhile is deleted with it;
				// one left behind shows nothing anywhere.
				continue;
			}
			for(const auto& key: image_keys_of(draft))
			{
				if(in_tray.contains(key))
				{
					continue;
				}
				refs.push_back({.kind      = reference_kind::draft,
				                .key       = key,
				                .label     = subject->label,
				                .view_path = subject->editor_path,
				                .owner_id  = subject->id,
				                .draft_of  = subject->title});
			}
		}
		// Working copies count like drafts (working-copy spec): one
		// reference per item and key however many people hold a copy, named
		// without its owner or what it holds.
		std::set<std::tuple<entity_kind, long long, std::string>> copied;
		// Whether each owner may see every image (administer_site), read once
		// per owner; a removed owner's copies went with the account, and one
		// left behind sees no more than a drafter. drafter_visible_keys is
		// read once, and only when some copy's owner needs it.
		std::map<long long, bool>            sees_all;
		std::optional<std::set<std::string>> visible;
		const auto                           may_see = [&](long long owner, const std::string& key) {
      auto it = sees_all.find(owner);
      if(it == sees_all.end())
      {
        const auto user = ctx.users.find_user_by_id(owner);
        it              = sees_all
               .emplace(owner, user.has_value() && auth::can(auth::capabilities_for(user->user_role),
				                                                                               auth::capability::administer_site))
               .first;
      }
      if(it->second)
      {
        return true;
      }
      if(!visible.has_value())
      {
        visible = drafter_visible_keys(ctx);
      }
      return visible->contains(key);
		};
		for(const auto& copy: drafts.all_unsaved())
		{
			const auto subject = subject_of(copy, content);
			if(!subject.has_value())
			{
				continue;
			}
			for(const auto& key: image_keys_of(copy))
			{
				if(in_tray.contains(key) || copied.contains({copy.kind, copy.entity_id, key}) || !may_see(copy.owner, key))
				{
					continue;
				}
				copied.emplace(copy.kind, copy.entity_id, key);
				refs.push_back({.kind         = reference_kind::draft,
				                .key          = key,
				                .label        = subject->label,
				                .view_path    = subject->editor_path,
				                .owner_id     = subject->id,
				                .draft_of     = subject->title,
				                .unsaved_copy = true});
			}
		}
		sort_references(refs);
		return refs;
	}

	std::vector<std::string> drafts_using(const std::vector<image_reference>& refs, const std::string& key)
	{
		std::vector<std::string> titles;
		for(const auto& ref: refs)
		{
			if(ref.kind == reference_kind::draft && !ref.unsaved_copy && ref.key == key)
			{
				titles.push_back(ref.label);
			}
		}
		return titles;
	}

	bool copies_use(const std::vector<image_reference>& refs, const std::string& key)
	{
		return std::ranges::any_of(refs,
		                           [&key](const image_reference& ref) { return ref.unsaved_copy && ref.key == key; });
	}

	std::vector<image_reference> without_copies(const std::vector<image_reference>& refs)
	{
		std::vector<image_reference> kept;
		std::ranges::copy_if(refs, std::back_inserter(kept),
		                     [](const image_reference& ref) { return !ref.unsaved_copy; });
		return kept;
	}

	std::vector<image_reference> live_references(const std::vector<image_reference>& refs)
	{
		std::vector<image_reference> live;
		std::ranges::copy_if(refs, std::back_inserter(live),
		                     [](const image_reference& ref) { return ref.kind != reference_kind::draft; });
		return live;
	}

	std::vector<image_reference> collect_image_references(const render_context&           ctx,
	                                                      const media::manifest_document& doc)
	{
		auto refs = collect_image_references(ctx.content, doc);
		auto more = collect_draft_references(ctx);
		refs.insert(refs.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
		sort_references(refs);
		return refs;
	}

	std::vector<missing_image> current_missing_images(const render_context& ctx)
	{
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return {};
		}
		return find_missing_images(collect_image_references(ctx, loaded.document), loaded.document);
	}

	std::vector<draft_row> collect_draft_rows(const render_context& ctx)
	{
		std::vector<draft_row> rows;
		for(const auto& draft: ctx.drafts.all())
		{
			const auto subject = subject_of(draft, ctx.content);
			if(!subject.has_value())
			{
				continue;
			}
			std::set<std::string> tray_keys;
			for(const auto& placement: draft.payload.placements)
			{
				if(placement.from_tray)
				{
					tray_keys.insert(placement.key);
				}
			}
			rows.push_back({.kind         = subject->kind,
			                .entity_id    = subject->id,
			                .title        = subject->title,
			                .editor_path  = subject->editor_path,
			                .preview_path = subject->editor_path + "/preview/draft",
			                .live         = subject->live,
			                .saved_by     = auth::display_name_for(ctx.users, draft.saved_by),
			                .saved_at     = draft.saved_at,
			                .tray_photos  = static_cast<int>(tray_keys.size()),
			                .needs_input  = needs_input_in_draft(draft),
			                .sent_back    = ctx.drafts.sent_back_of(draft.kind, draft.entity_id).has_value()});
		}
		return rows;
	}
} // namespace admin
