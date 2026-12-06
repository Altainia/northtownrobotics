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
		const std::string needs_alt  = "This photo is not on the site yet, so it needs alt text: say what it shows in "
		                               "\"Alt text, as used here\".";

		// Whether `placements` carries alt text for `key` at `where`.
		bool described(const std::vector<placement>& placements, const std::string& where)
		{
			const auto placed = std::ranges::find(placements, where, &placement::where);
			return placed != placements.end() && !text::is_blank(placed->alt_text);
		}

		// Every image section's key, each section at fault marked, the first
		// (in the draft's order) reported. `alt_text`: also a tray photo's
		// alt text (Save draft), or the key question alone (Add and Delete
		// section).
		draft_refusal page_images(const render_context& ctx, const page_snapshot& state,
		                          const std::vector<placement>* alt_text, const page_draft_base& base)
		{
			const key_rule rule{ctx};
			draft_refusal  out;
			for(const auto& section: state.sections)
			{
				if(section.asset_key.empty() || !content::section_asset_key_is_image(section.type))
				{
					continue;
				}
				const auto& key   = section.asset_key;
				const auto  label = "Section " + std::to_string(section.ordinal);

				if(!rule.may_use(key))
				{
					// Not the drafter's choice: what the live section shows, or
					// what the saved draft already holds there (a coach put it
					// in), is kept as it is and never shown to them.
					const auto was  = std::ranges::find(base.live_sections, section.id, &section_entry::id);
					bool       kept = was != base.live_sections.end() && was->asset_key == key;
					if(!kept && base.draft_sections.has_value())
					{
						const auto saved = std::ranges::find(*base.draft_sections, section.id, &section_entry::id);
						kept             = saved != base.draft_sections->end() && saved->asset_key == key;
					}
					if(!kept)
					{
						out.marks.push_back(draft_field_mark{.field      = draft_field::image,
						                                     .section_id = section.id,
						                                     .message    = not_usable,
						                                     .sentence = label + "'s image key is not one you can use."});
						continue;
					}
				}

				// A photo still in the tray goes on the site only with the alt
				// text its placement carries (drafts spec §4).
				if(alt_text != nullptr && ctx.tray.find_by_key(key).has_value() &&
				   !described(*alt_text, placement_where(section.id)))
				{
					out.marks.push_back(draft_field_mark{.field          = draft_field::image,
					                                     .section_id     = section.id,
					                                     .message        = needs_alt,
					                                     .sentence       = label + "'s photo needs alt text.",
					                                     .needs_alt_text = true});
				}
			}
			if(!out.marks.empty())
			{
				out.sentence = out.marks.front().sentence;
			}
			return out;
		}

		// An item's one image key: a drafter only what they may see unless
		// it is kept; a tray photo with its alt text.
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
			if(!kept && !key_rule{ctx}.may_use(key))
			{
				return refused(draft_field::image, not_usable,
				               "the " + std::string{traits::image_key_noun} + " is not one you can use.");
			}
			if(ctx.tray.find_by_key(key).has_value() && !described(placements, std::string{traits::image_where}))
			{
				auto out                     = refused(draft_field::image, needs_alt,
				                                       "the " + std::string{traits::image_photo_noun} + " needs alt text.");
				out.marks.front().needs_alt_text = true;
				return out;
			}
			return {};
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
