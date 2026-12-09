#include "draft_checks.hpp"

#include <algorithm>
#include <ranges>
#include <set>
#include <type_traits>

#include "admin/image_picker.hpp"
#include "admin/revocation.hpp"
#include "admin/robot_album.hpp"
#include "content/section_types.hpp"
#include "links.hpp"
#include "media/image_source.hpp"
#include "paths.hpp"
#include "text.hpp"

namespace admin
{
	namespace
	{
		draft_refusal refused(draft_field field, std::string message, std::string sentence)
		{
			draft_refusal out;
			out.sentence = sentence;
			out.marks.push_back(draft_field_mark{.field = field, .message = std::move(message), .sentence = sentence});
			return out;
		}

		// What a drafter may put in an image field: only what they may see.
		// Anyone who edits content may put anything.
		struct key_rule
		{
			bool                                 drafter{false};
			std::optional<std::set<std::string>> visible;

			explicit key_rule(const render_context& ctx): drafter{!may_edit_content(ctx.session)}
			{
				if(drafter)
				{
					visible = drafter_visible_keys(ctx);
				}
			}
			bool may_use(const std::string& key) const { return !drafter || visible->contains(key); }
		};

		const std::string not_usable = "That key is not one you can use here. Choose an image with Choose image….";

		// Every image section's key, each section at fault marked, the first
		// (in the draft's order) reported; then, when `placements` is given
		// (Save draft, not Add or Delete section), every image's description
		// (places_refusal).
		draft_refusal page_images(const render_context& ctx, const page_snapshot& state,
		                          const std::vector<placement>* placements, const page_draft_base& base)
		{
			const key_rule           rule{ctx};
			draft_refusal            out;
			std::vector<image_place> to_describe;
			for(const auto& place: page_image_places(state))
			{
				const auto section = std::ranges::find(state.sections, place.place.id, &section_entry::id);
				const auto label   = "Section " + std::to_string(section->ordinal);
				const auto& key    = place.key;

				if(!rule.may_use(key))
				{
					// Not the drafter's choice: what the live section shows, or
					// what the saved draft already holds there (a coach put it
					// in), is kept as it is and never shown to them.
					const auto was  = std::ranges::find(base.live_sections, section->id, &section_entry::id);
					bool       kept = was != base.live_sections.end() && was->asset_key == key;
					if(!kept && base.draft_sections.has_value())
					{
						const auto saved = std::ranges::find(*base.draft_sections, section->id, &section_entry::id);
						kept             = saved != base.draft_sections->end() && saved->asset_key == key;
					}
					if(!kept)
					{
						out.marks.push_back(draft_field_mark{.field      = draft_field::image,
						                                     .section_id = section->id,
						                                     .message    = not_usable,
						                                     .sentence = label + "'s image key is not one you can use."});
					}
					// Kept: an image they may not see is not theirs to
					// describe either. Publish asks whoever publishes.
					continue;
				}
				to_describe.push_back(place);
			}
			if(placements != nullptr)
			{
				for(auto& mark: places_refusal(*placements, places_with_images(ctx, std::move(to_describe))).marks)
				{
					out.marks.push_back(std::move(mark));
				}
			}
			if(!out.marks.empty())
			{
				out.sentence     = out.marks.front().sentence;
				out.stands_alone = out.marks.front().stands_alone;
			}
			return out;
		}

		// An item's one image key: a drafter only what they may see unless
		// it is kept; then its description, unless it is a kept image the
		// drafter may not see.
		template<typename Entry>
		draft_refusal item_image(const render_context& ctx, const Entry& state, const std::vector<placement>& placements,
		                         const item_draft_base<Entry>& base)
		{
			using traits    = item_traits<Entry>;
			const auto& key = traits::image_key(state);
			if(key.empty())
			{
				return {};
			}
			const bool kept = traits::image_key(base.live) == key || base.draft_image_key == key;
			if(!key_rule{ctx}.may_use(key))
			{
				if(!kept)
				{
					return refused(draft_field::image, not_usable,
					               "the " + std::string{traits::image_key_noun} + " is not one you can use.");
				}
				return {};
			}
			return places_refusal(placements, places_with_images(ctx, item_image_places(state)));
		}

		draft_refusal robot_fields(const render_context& ctx, const robot_entry& state,
		                           const item_draft_base<robot_entry>& base)
		{
			const auto& slug = state.slug;
			if(state.name.empty())
			{
				return refused(draft_field::name, "A robot needs a name.", "the robot needs a name.");
			}
			if(slug.empty())
			{
				return refused(draft_field::slug, "A robot needs a slug.", "the robot needs a slug.");
			}
			// slugify is what derived every existing slug, so anything it
			// would change is something no URL can carry — a slash above all,
			// which would make /robots/<slug> parse as three segments. The
			// page reserved list is deliberately NOT applied: those are
			// first-segment claims and this slug is the second segment.
			if(paths::slugify(slug) != slug)
			{
				return refused(draft_field::slug, "Use lowercase letters, digits and hyphens only.",
				               "a slug may contain lowercase letters, digits and hyphens only.");
			}
			// Nothing in the schema enforces slug uniqueness, and find_robot
			// resolves a slug through resultValue(), which throws on two rows
			// and takes both robots down with a 500.
			if(std::ranges::any_of(ctx.content.load_robots(), [&](const robot_entry& other)
			                       { return other.id != base.live.id && other.slug == slug; }))
			{
				return refused(draft_field::slug, "Another robot already uses that slug.",
				               "another robot already uses the slug '" + slug + "'.");
			}
			// The gallery is the album named by the slug, and it moves on
			// publish: refused now as Publish would refuse it, rather than
			// found out by the coach who publishes.
			if(const auto refusal = robot_album_move_refusal(ctx, base.live.slug, slug); !refusal.empty())
			{
				auto out         = refused(draft_field::slug, refusal, refusal);
				out.stands_alone = true;
				return out;
			}
			return {};
		}

		draft_refusal sponsor_fields(const sponsor_entry& state, const item_draft_base<sponsor_entry>& base)
		{
			if(state.name.empty())
			{
				return refused(draft_field::name, "A sponsor needs a name.", "the sponsor needs a name.");
			}
			// Stored only as a web address, or empty: the public page draws it
			// as the href of the sponsor's name, which Wt passes through as
			// written, so a javascript: one would run on this site's origin
			// when clicked. What the live sponsor already shows (a
			// NEEDS-INPUT marker, say) is kept as it is, as Publish keeps it.
			if(state.url != base.live.url && !links::website_from(state.url).has_value())
			{
				return refused(draft_field::url, "Write the sponsor's website as an address, such as https://example.com.",
				               "the sponsor's website is not a web address.");
			}
			return {};
		}

		draft_refusal event_fields(const event_entry& state)
		{
			if(state.title.empty())
			{
				return refused(draft_field::title, "An event needs a title.", "the event needs a title.");
			}
			// A date is required and must parse. Storing an invalid one would
			// drop the event out of /upcoming-events and out of its season on
			// /schedule at once — visibly gone from the site, with nothing
			// anywhere saying why. (A start time that does not parse is the
			// editor's to refuse: the entry holds no start then either.)
			if(!state.starts_at.isValid())
			{
				return refused(draft_field::starts_at, "Use the form " + date_example + ".",
				               "the date must read like " + date_example + ".");
			}
			// schedule_section renders the times as written, so an event that
			// ends before it starts would be published exactly as typed: there
			// is no downstream check.
			if(state.has_end_date)
			{
				if(!state.ends_at.isValid())
				{
					return refused(draft_field::end_date,
					               "Use the form " + date_example + ", or untick Ends on a later day.",
					               "the end date must read like " + date_example + ".");
				}
				if(state.ends_at.date() <= state.starts_at.date())
				{
					return refused(draft_field::end_date, "The end date must be after the start date.",
					               "the end date must be after the start date.");
				}
			}
			else if(state.has_end_time && !state.all_day)
			{
				if(!state.ends_at.isValid())
				{
					return refused(draft_field::ends_at,
					               "Use the form " + time_example + ", or untick Has an end time.",
					               "the end time must read like " + time_example + ".");
				}
				if(state.ends_at < state.starts_at)
				{
					return refused(draft_field::ends_at, "An event cannot end before it starts.",
					               "it would end before it starts.");
				}
			}
			return {};
		}
	} // namespace

	std::vector<image_place> page_image_places(const page_snapshot& snap)
	{
		std::vector<image_place> out;
		for(const auto& section: snap.sections)
		{
			if(section.asset_key.empty() || !content::section_asset_key_is_image(section.type))
			{
				continue;
			}
			out.push_back(image_place{.where = placement_where(section.id),
			                          .key   = section.asset_key,
			                          .place = {.kind = media::place_kind::section, .id = section.id},
			                          .label = "Section " + std::to_string(section.ordinal)});
		}
		return out;
	}

	template<typename Entry>
	std::vector<image_place> item_image_places(const Entry& entry)
	{
		using traits = item_traits<Entry>;
		if constexpr(traits::has_image)
		{
			const auto& key = traits::image_key(entry);
			if(key.empty())
			{
				return {};
			}
			return {image_place{.where = std::string{traits::image_where},
			                    .key   = key,
			                    .place = {.kind = traits::place_kind, .id = entry.id}}};
		}
		else
		{
			return {};
		}
	}

	draft_refusal places_refusal(const std::vector<placement>& placements, const std::vector<image_place>& places)
	{
		draft_refusal out;
		for(const auto& place: places)
		{
			const bool described = std::ranges::any_of(placements, [&place](const placement& p)
			                                           { return p.where == place.where && p.key == place.key &&
			                                                    p.words().described(); });
			if(described)
			{
				continue;
			}
			out.marks.push_back(draft_field_mark{
			  .field          = draft_field::image,
			  .section_id     = place.place.kind == media::place_kind::section ? place.place.id : 0,
			  .message        = std::string{undescribed_image},
			  .sentence       = std::string{undescribed_image},
			  .needs_alt_text = true,
			  .stands_alone   = true});
		}
		if(!out.marks.empty())
		{
			out.sentence     = out.marks.front().sentence;
			out.stands_alone = true;
		}
		return out;
	}

	std::vector<image_place> places_with_images(const render_context& ctx, std::vector<image_place> places)
	{
		if(places.empty())
		{
			return places;
		}
		const auto loaded = ctx.manifest.load();
		std::erase_if(places,
		              [&](const image_place& place)
		              {
			              return !media::has_image_to_describe(loaded, place.key) &&
			                     !ctx.tray.find_by_key(place.key).has_value();
		              });
		return places;
	}

	std::vector<placement> with_live_words(const render_context& ctx, std::vector<placement> placements,
	                                       const std::vector<image_place>& places)
	{
		live_images live{ctx.media};
		for(const auto& place: places)
		{
			if(place.place.id <= 0 || std::ranges::any_of(placements, [&place](const placement& p)
			                                              { return p.where == place.where && p.key == place.key; }))
			{
				continue;
			}
			const auto words = live.words_for(place.place, place.key);
			if(!words.has_value() || !words->described())
			{
				continue;
			}
			placements.push_back(placement{.where      = place.where,
			                               .key        = place.key,
			                               .alt_text   = words->decorative ? std::string{} : words->alt_text,
			                               .credit     = words->credit,
			                               .caption    = {},
			                               .from_tray  = false,
			                               .decorative = words->decorative});
		}
		return placements;
	}

	page_draft_base page_draft_base_of(const render_context& ctx, long long page_id,
	                                   const std::optional<draft_entry>& draft)
	{
		page_draft_base base{.page_id = page_id, .live_sections = ctx.content.load_sections(page_id)};
		if(draft.has_value())
		{
			if(const auto parsed = page_from_json(draft->payload.snapshot_json); parsed.has_value())
			{
				base.draft_sections = parsed->sections;
			}
		}
		return base;
	}

	draft_refusal page_draft_refusal(const render_context& ctx, const page_snapshot& state,
	                                 const std::vector<placement>& placements, const page_draft_base& base)
	{
		const auto& slug = state.page.slug;
		if(slug.empty())
		{
			return refused(draft_field::slug, "A page needs a slug.", "the page needs a slug.");
		}
		// The check seed_loader.cpp applies at seed time. Wt's built-in
		// httpd answers under a mounted resource's or a static directory's
		// prefix before the request reaches the application, so a page
		// slugged "admin" or "asset" is unreachable however it got there —
		// silently, with no redirect. Caught here, at the draft, rather than
		// at a Publish.
		if(paths::reserved_slugs().contains(slug))
		{
			return refused(draft_field::slug, "'/" + slug + "/' is reserved by the site and cannot be a page slug.",
			               "'" + slug + "' is a reserved path prefix.");
		}
		// slugify is what derived every existing slug, so anything it would
		// change is something no URL can carry.
		if(paths::slugify(slug) != slug)
		{
			return refused(draft_field::slug, "Use lowercase letters, digits and hyphens only.",
			               "a slug may contain lowercase letters, digits and hyphens only.");
		}
		if(state.page.title.empty())
		{
			return refused(draft_field::title, "A page needs a title.", "the page needs a title.");
		}
		if(std::ranges::any_of(ctx.content.load_pages(false), [&](const page_entry& other)
		                       { return other.id != base.page_id && other.slug == slug; }))
		{
			return refused(draft_field::slug, "Another page already uses that slug.",
			               "another page already uses the slug '" + slug + "'.");
		}
		return page_images(ctx, state, &placements, base);
	}

	draft_refusal page_section_keys_refusal(const render_context& ctx, const page_snapshot& state,
	                                        const page_draft_base& base)
	{
		return page_images(ctx, state, nullptr, base);
	}

	template<typename Entry>
	std::optional<item_draft_base<Entry>> item_draft_base_of(const render_context& ctx, long long id,
	                                                         const std::optional<draft_entry>& draft)
	{
		using traits    = item_traits<Entry>;
		const auto live = traits::find(ctx.content, id);
		if(!live.has_value())
		{
			return std::nullopt;
		}
		item_draft_base<Entry> base{.live = *live};
		if(draft.has_value())
		{
			if(const auto parsed = traits::parse(draft->payload.snapshot_json); parsed.has_value())
			{
				base.draft_image_key = traits::image_key(*parsed);
			}
		}
		return base;
	}

	template<typename Entry>
	draft_refusal item_draft_refusal(const render_context& ctx, const Entry& state,
	                                 const std::vector<placement>& placements, const item_draft_base<Entry>& base)
	{
		draft_refusal fields;
		if constexpr(std::is_same_v<Entry, robot_entry>)
		{
			fields = robot_fields(ctx, state, base);
		}
		else if constexpr(std::is_same_v<Entry, sponsor_entry>)
		{
			fields = sponsor_fields(state, base);
		}
		else
		{
			fields = event_fields(state);
		}
		if(fields)
		{
			return fields;
		}
		if constexpr(item_traits<Entry>::has_image)
		{
			return item_image(ctx, state, placements, base);
		}
		else
		{
			return {};
		}
	}

	template<typename Entry>
	void complete_item_draft(Entry& state, const item_draft_base<Entry>& base)
	{
		if constexpr(std::is_same_v<Entry, sponsor_entry>)
		{
			// A bare "acme.com" is completed to https://, as people write it;
			// what the live sponsor already shows is kept as it is.
			if(state.url == base.live.url)
			{
				return;
			}
			if(const auto website = links::website_from(state.url); website.has_value())
			{
				state.url = *website;
			}
		}
	}

	std::optional<std::string> stale_copy_refusal(draft_db& drafts, const unsaved_copy& copy,
	                                              std::string_view kind_noun)
	{
		if(drafts.item_revision(copy.kind, copy.entity_id) == copy.base_item_revision)
		{
			return std::nullopt;
		}
		return stale_copy_sentence(kind_noun);
	}

	std::string stale_copy_sentence(std::string_view kind_noun)
	{
		return "This " + std::string{kind_noun} +
		       " changed since you started editing. Discard your changes to start again from the current version.";
	}

	template std::vector<image_place> item_image_places(const robot_entry&);
	template std::vector<image_place> item_image_places(const sponsor_entry&);
	template std::vector<image_place> item_image_places(const event_entry&);
	template std::optional<item_draft_base<robot_entry>>
	item_draft_base_of(const render_context&, long long, const std::optional<draft_entry>&);
	template std::optional<item_draft_base<sponsor_entry>>
	item_draft_base_of(const render_context&, long long, const std::optional<draft_entry>&);
	template std::optional<item_draft_base<event_entry>>
	item_draft_base_of(const render_context&, long long, const std::optional<draft_entry>&);
	template draft_refusal item_draft_refusal(const render_context&, const robot_entry&, const std::vector<placement>&,
	                                          const item_draft_base<robot_entry>&);
	template draft_refusal item_draft_refusal(const render_context&, const sponsor_entry&,
	                                          const std::vector<placement>&, const item_draft_base<sponsor_entry>&);
	template draft_refusal item_draft_refusal(const render_context&, const event_entry&, const std::vector<placement>&,
	                                          const item_draft_base<event_entry>&);
	template void complete_item_draft(robot_entry&, const item_draft_base<robot_entry>&);
	template void complete_item_draft(sponsor_entry&, const item_draft_base<sponsor_entry>&);
	template void complete_item_draft(event_entry&, const item_draft_base<event_entry>&);
} // namespace admin
