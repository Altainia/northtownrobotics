#include "draft_publish.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

#include "admin/draft_item.hpp"
#include "admin/draft_publish_steps.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_worklist.hpp"
#include "admin/page_editor.hpp"
#include "admin/robot_album.hpp"
#include "auth/user_db.hpp"
#include "content/markdown.hpp"
#include "content/needs_input.hpp"
#include "content/section_types.hpp"
#include "links.hpp"
#include "media/manifest_writer.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/nav_model.hpp"

namespace admin
{
	namespace
	{
		// The page, its draft, and the draft's snapshot, read together.
		struct page_draft
		{
			page_entry    live;
			draft_entry   draft;
			page_snapshot snap;
			// No draft: a page not on the site, published as it stands (an
			// Unpublish is undone this way). `draft` is then empty.
			bool from_live{false};
		};

		// nullopt with `why` set when there is nothing publishable.
		// `pending`: a working copy about to be submitted, read as the draft
		// it will make (describe_publish's).
		std::optional<draft_entry> draft_or_pending(const render_context& ctx, entity_kind kind, long long id,
		                                            const draft_payload* pending)
		{
			auto draft = ctx.drafts.find(kind, id);
			if(pending == nullptr)
			{
				return draft;
			}
			auto submitted     = draft.value_or(draft_entry{});
			submitted.payload  = *pending;
			submitted.saved_by = ctx.session.user_id;
			return submitted;
		}

		std::optional<page_draft> read_page_draft(const render_context& ctx, long long page_id, std::string& why,
		                                          const draft_payload* pending = nullptr)
		{
			const auto live = ctx.content.find_page_by_id(page_id);
			if(!live.has_value())
			{
				why = "This page no longer exists, so nothing was published.";
				return std::nullopt;
			}
			const auto draft = draft_or_pending(ctx, entity_kind::page, page_id, pending);
			if(!draft.has_value() && !live->published)
			{
				// Nothing drafted, and not on the site: what Publish puts
				// live is the page as it is (spec §2: an unpublished page
				// "can be published again").
				page_draft pd{*live, draft_entry{}, page_snapshot{*live, ctx.content.load_sections(page_id)}, true};
				pd.draft.saved_by = ctx.session.user_id;
				return pd;
			}
			if(!draft.has_value())
			{
				why = "There is no draft of this page to publish. Someone may have published or discarded it since "
				      "this page loaded.";
				return std::nullopt;
			}
			auto snap = page_from_json(draft->payload.snapshot_json);
			if(!snap.has_value())
			{
				why = "The draft could not be read, so nothing was published. Save draft replaces it.";
				return std::nullopt;
			}
			// The live row's identity, whatever the snapshot says, and its
			// place in the menu: only the Pages list sets that, and an old
			// draft still holding an order has it ignored.
			snap->page.id        = page_id;
			snap->page.nav_order = live->nav_order;
			for(auto& section: snap->sections)
			{
				section.page_id = page_id;
			}
			return page_draft{*live, *draft, std::move(*snap), false};
		}

		// The page editor's own refusals, re-run at Publish: a draft saved
		// before another page took its slug, or a snapshot written some other
		// way, must not make the live page unreachable. Empty means usable.
		std::string field_refusal(content_db& content, const page_snapshot& snap, long long page_id)
		{
			const auto& slug = snap.page.slug;
			if(slug.empty())
			{
				return "The draft was not published: the page needs a slug.";
			}
			if(paths::reserved_slugs().contains(slug))
			{
				return "The draft was not published: '" + slug + "' is a reserved path prefix.";
			}
			if(paths::slugify(slug) != slug)
			{
				return "The draft was not published: a slug may contain lowercase letters, digits and hyphens only.";
			}
			if(text::is_blank(snap.page.title))
			{
				return "The draft was not published: the page needs a title.";
			}
			if(std::ranges::any_of(content.load_pages(false),
			                       [&](const page_entry& other) { return other.id != page_id && other.slug == slug; }))
			{
				return "The draft was not published: another page already uses the slug '" + slug + "'.";
			}
			return {};
		}

		// The image keys the snapshot's sections show (a gallery's key field
		// names an album, not an image).
		std::set<std::string> section_image_keys(const page_snapshot& snap)
		{
			std::set<std::string> keys;
			for(const auto& section: snap.sections)
			{
				if(content::section_asset_key_is_image(section.type) && !section.asset_key.empty())
				{
					keys.insert(section.asset_key);
				}
			}
			return keys;
		}

		std::string lower_first(std::string sentence)
		{
			if(!sentence.empty())
			{
				sentence.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(sentence.front())));
			}
			return sentence;
		}

		// What History records for a draft published: what changed (the
		// fields `describe` names, then "gallery" when the draft changes an
		// album, which no field holds), prefixed with whose draft it was
		// when it was not the publisher's. An item not on the site says
		// first that it is published, which no field says either: without
		// that, a Not-on-site item whose draft changes only its gallery
		// recorded "Saved with no changes".
		std::string draft_publish_summary(const render_context& ctx, std::string_view noun, const std::string& name,
		                                  bool live, const draft_entry& draft,
		                                  const std::function<std::string(const std::vector<std::string>&)>& describe)
		{
			const auto also =
			  draft.payload.album_states.empty() ? std::vector<std::string>{} : std::vector<std::string>{"gallery"};
			const auto changed = describe(also);
			const bool none    = changed == describe_changes({});
			const auto by      = draft.saved_by != ctx.session.user_id
			                       ? std::optional{auth::display_name_for(ctx.users, draft.saved_by)}
			                       : std::nullopt;
			if(!live)
			{
				auto out = by.has_value() ? "Published " + *by + "'s draft of the " + std::string{noun} + " '" + name + "'"
				                          : "Published the " + std::string{noun} + " '" + name + "'";
				return none ? out : out + ": " + lower_first(changed);
			}
			if(by.has_value())
			{
				return "Published " + *by + "'s draft: " + lower_first(changed);
			}
			return changed;
		}

		// Whether `markdown` is a link list a visitor's page filters (one
		// bullet list of lone links) with a line linking to the robot
		// `slug`: the line for_visitors drops when that slug names no robot.
		bool links_to_robot(const std::string& markdown, const std::string& slug)
		{
			bool found = false;
			content::keep_link_items(markdown, [&](std::string_view url) {
				found = found || paths::robot_slug_in(url) == std::optional{std::string_view{slug}};
				return true;
			});
			return found;
		}

		// A page never published before: not live, and nothing in its
		// history (an unpublished page that was once live has its
		// "Unpublished" entry).
		bool is_first_publish(const render_context& ctx, const page_entry& live)
		{
			return !live.published && !ctx.revisions.latest_revision_id(entity_kind::page, live.id).has_value();
		}

		std::string publish_summary(const render_context& ctx, const page_draft& pd, const page_snapshot& before,
		                            const page_snapshot& after)
		{
			if(is_first_publish(ctx, pd.live))
			{
				return "Published the new page '" + after.page.slug + "'";
			}
			if(pd.from_live)
			{
				return "Published the page '" + after.page.slug + "'";
			}
			return draft_publish_summary(ctx, "page", after.page.slug, pd.live.published, pd.draft,
			                             [&](const std::vector<std::string>& also) {
				                             // Whether it goes live is said first, not as a field.
				                             auto as_was           = after;
				                             as_was.page.published = before.page.published;
				                             return describe_page_change(before, as_was, also);
			                             });
		}

		// Where a page not on the site goes in the main navigation once
		// published (`page` as it will be): after the last page now in the
		// menu that comes before it on the Pages list, or first. Nothing for a
		// page already live (it is in its place) or one the menu leaves out.
		std::string menu_position(const render_context& ctx, const page_entry& live, page_entry page)
		{
			page.published = true;
			if(live.published || !content::is_for_visitors(page) || !content::is_shown_text(page.nav_label))
			{
				return {};
			}
			std::optional<std::string> before;
			for(const auto& other: ctx.content.load_pages(false))
			{
				if(other.id == live.id)
				{
					break;
				}
				if(!nav::build({other}).empty())
				{
					before = other.nav_label;
				}
			}
			return before.has_value() ? "It will appear in the menu after " + *before + "."
			                          : std::string{"It will appear first in the menu."};
		}

		page_snapshot published_state(const page_draft& pd)
		{
			auto after           = pd.snap;
			after.page.published = true;
			return after;
		}

		// Spec §3 step 2's writes, under one transaction: the page row, then
		// its sections matched against what the database says are this
		// page's. Throws on any failure; the scope then rolls back.
		// What the content step did to the page's sections: the id each new
		// section (a negative draft id) was given, and the ids deleted.
		struct section_ids
		{
			std::map<long long, long long> added;
			std::vector<long long>         deleted;
		};

		void write_content(const render_context& ctx, long long page_id, const page_snapshot& after,
		                   const publish_hooks& hooks, section_ids& ids)
		{
			section_ids                   done;
			content_db::transaction_scope scope{ctx.content};

			const auto locked = ctx.content.find_page_by_id(page_id);
			if(!locked.has_value())
			{
				throw std::runtime_error{"the page was deleted"};
			}
			// Under the write lock: another page cannot take the slug between
			// this check and the update.
			if(std::ranges::any_of(ctx.content.load_pages(false), [&](const page_entry& other) {
				   return other.id != page_id && other.slug == after.page.slug;
			   }))
			{
				throw std::runtime_error{"the slug was taken"};
			}

			auto page = after.page;
			page.id   = page_id;
			// The order as stored now, under the write lock: a reorder since
			// the draft was read is kept.
			page.nav_order = locked->nav_order;
			if(!ctx.content.update_page(page))
			{
				throw std::runtime_error{"the page row was not updated"};
			}

			// Matched against this page's own sections, never trusted from
			// the draft: content_db::update_section copies page_id off the
			// entry, so a section id that is not on this page must never
			// reach it — skipped, never re-parented, and never turned into an
			// insert. Only a draft-only (negative) id is inserted.
			const auto          stored = ctx.content.load_sections(page_id);
			std::set<long long> kept;
			for(auto section: after.sections)
			{
				section.page_id = page_id;
				if(section.id > 0)
				{
					if(std::ranges::find(stored, section.id, &section_entry::id) == stored.end())
					{
						continue;
					}
					if(!ctx.content.update_section(section))
					{
						throw std::runtime_error{"a section was not updated"};
					}
					kept.insert(section.id);
					continue;
				}
				const auto draft_id = section.id;
				section.id          = 0;
				const auto added    = ctx.content.add_section(section);
				if(draft_id < 0)
				{
					done.added[draft_id] = added;
				}
			}
			for(const auto& section: stored)
			{
				if(!kept.contains(section.id))
				{
					ctx.content.delete_section(section.id);
					done.deleted.push_back(section.id);
				}
			}
			ctx.content.renumber_sections(page_id);

			if(hooks.during_content)
			{
				hooks.during_content();
			}
			scope.commit();
			ids = std::move(done);
		}

		// The page's place step: each image section's words, from its
		// placement, under the id the section has now; every other section
		// of the page, and every one the publish deleted, loses its place.
		place_step page_places(const page_snapshot& after, const std::vector<placement>& placements,
		                       const section_ids& ids)
		{
			const auto live_id = [&ids](long long id) {
				if(id > 0)
				{
					return id;
				}
				const auto found = ids.added.find(id);
				return found != ids.added.end() ? found->second : 0LL;
			};
			place_step step;
			for(const auto& p: placements)
			{
				auto kept = p;
				if(p.where.starts_with("section:"))
				{
					const auto section = std::ranges::find_if(
					  after.sections, [&p](const section_entry& s) { return placement_where(s.id) == p.where; });
					if(section == after.sections.end() || live_id(section->id) == 0)
					{
						continue;
					}
					kept.where = placement_where(live_id(section->id));
				}
				step.placements.push_back(std::move(kept));
			}
			for(const auto& section: after.sections)
			{
				const auto id = live_id(section.id);
				if(id == 0)
				{
					continue;
				}
				const media::place_key key{.kind = media::place_kind::section, .id = id};
				const bool image  = !section.asset_key.empty() && content::section_asset_key_is_image(section.type);
				const auto placed = std::ranges::find_if(placements, [&](const placement& p) {
					return image && p.where == placement_where(section.id) && p.key == section.asset_key;
				});
				if(placed != placements.end())
				{
					step.writes.push_back({key, section.asset_key, placed->words()});
				}
				else if(!image)
				{
					step.writes.push_back({key, {}, {}});
				}
			}
			for(const auto id: ids.deleted)
			{
				step.writes.push_back({{.kind = media::place_kind::section, .id = id}, {}, {}});
			}
			return step;
		}

		// ── Robots, sponsors and events: what is each kind's own ─────────
		//
		// The read, the History summary, the publish and unpublish and the
		// confirmation's lists are written once below (item_draft and the
		// templates after describe_media), over item_traits (draft_item.hpp).

		// The robot editor's own refusals, re-run at Publish, and the album
		// question a slug change asks (robot_album.hpp). Empty means usable.
		std::string robot_field_refusal(const render_context& ctx, const robot_entry& live, const robot_entry& snap)
		{
			const auto& slug = snap.slug;
			if(text::is_blank(snap.name))
			{
				return "The draft was not published: the robot needs a name.";
			}
			if(slug.empty())
			{
				return "The draft was not published: the robot needs a slug.";
			}
			if(paths::slugify(slug) != slug)
			{
				return "The draft was not published: a slug may contain lowercase letters, digits and hyphens only.";
			}
			if(std::ranges::any_of(ctx.content.load_robots(),
			                       [&](const robot_entry& other) { return other.id != live.id && other.slug == slug; }))
			{
				return "The draft was not published: another robot already uses the slug '" + slug + "'.";
			}
			if(const auto refusal = robot_album_move_refusal(ctx, live.slug, slug); !refusal.empty())
			{
				return "The draft was not published. " + refusal;
			}
			return {};
		}

		// The robot's content step: its row, under one transaction, the slug
		// re-checked under the write lock. Throws on any failure.
		void write_robot(const render_context& ctx, const robot_entry& after)
		{
			if(!ctx.content.find_robot_by_id(after.id).has_value())
			{
				throw std::runtime_error{"the robot was deleted"};
			}
			if(std::ranges::any_of(ctx.content.load_robots(), [&](const robot_entry& other) {
				   return other.id != after.id && other.slug == after.slug;
			   }))
			{
				throw std::runtime_error{"the slug was taken"};
			}
			if(!ctx.content.update_robot(after))
			{
				throw std::runtime_error{"the robot row was not updated"};
			}
		}

		// The sponsor editor's own refusals, re-run at Publish. A website is
		// drawn as the href of the sponsor's name, so one the draft changed
		// must be a web address; one the live sponsor already shows (a
		// NEEDS-INPUT marker from the seed, say) is kept as it is, as the
		// public renderer already declines to link it.
		std::string sponsor_field_refusal(const sponsor_entry& live, const sponsor_entry& snap)
		{
			if(text::is_blank(snap.name))
			{
				return "The draft was not published: the sponsor needs a name.";
			}
			if(snap.url != live.url && links::website_from(snap.url) != snap.url)
			{
				return "The draft was not published: the sponsor's website is not a web address.";
			}
			return {};
		}

		void write_sponsor(const render_context& ctx, const sponsor_entry& after)
		{
			if(!ctx.content.update_sponsor(after))
			{
				throw std::runtime_error{"the sponsor row was not updated"};
			}
		}

		// The event editor's own refusals, re-run at Publish: a title, a
		// date (an invalid one drops the event out of both public views at
		// once), an end date after the start's, and a same-day end time not
		// before the start.
		std::string event_field_refusal(const event_entry& snap)
		{
			if(text::is_blank(snap.title))
			{
				return "The draft was not published: the event needs a title.";
			}
			if(!snap.starts_at.isValid())
			{
				return "The draft was not published: the event needs a date.";
			}
			if(snap.has_end_date)
			{
				if(!snap.ends_at.isValid() || snap.ends_at.date() <= snap.starts_at.date())
				{
					return "The draft was not published: the end date is not after the start date.";
				}
			}
			else if(snap.has_end_time && !snap.all_day && (!snap.ends_at.isValid() || snap.ends_at < snap.starts_at))
			{
				return "The draft was not published: the event would end before it starts.";
			}
			return {};
		}

		void write_event(const render_context& ctx, const event_entry& after)
		{
			if(!ctx.content.update_event(after))
			{
				throw std::runtime_error{"the event row was not updated"};
			}
		}

		// The confirmation's new photos, from the media step's plan for
		// `payload` (what the publish will do), each with the words its place
		// gets. The image list as read, or nullopt when it could not be.
		std::optional<media::loaded_manifest> describe_media(const render_context& ctx, publish_preview& preview,
		                                                     const draft_payload&         payload,
		                                                     const std::set<std::string>& used_keys)
		{
			auto loaded = ctx.manifest.load();
			if(loaded.parse_failed)
			{
				return std::nullopt;
			}
			const auto plan = plan_media(ctx, payload, used_keys, loaded.document);
			for(const auto& listing: plan.tray)
			{
				preview.tray_photos.push_back(
				  {listing.photo.file, listing.words.alt_text, listing.words.credit, listing.words.decorative});
			}
			return loaded;
		}

		// ── An item (robot, sponsor, event): written once ────────────────

		// The item, its draft, and the draft's entry, read together.
		template<typename Entry>
		struct item_draft
		{
			Entry       live;
			draft_entry draft;
			Entry       snap;
			// No draft: an item not on the site, published as it stands (an
			// Unpublish is undone this way). `draft` is then empty.
			bool from_live{false};
		};

		template<typename Entry>
		std::string noun_of()
		{
			return std::string{item_traits<Entry>::noun};
		}

		// nullopt with `why` set when there is nothing publishable.
		template<typename Entry>
		std::optional<item_draft<Entry>> read_item_draft(const render_context& ctx, long long id, std::string& why,
		                                                 const draft_payload* pending = nullptr)
		{
			using traits    = item_traits<Entry>;
			const auto noun = noun_of<Entry>();
			const auto live = traits::find(ctx.content, id);
			if(!live.has_value())
			{
				why = "This " + noun + " no longer exists, so nothing was published.";
				return std::nullopt;
			}
			const auto draft = draft_or_pending(ctx, traits::kind, id, pending);
			if(!draft.has_value() && !live->published)
			{
				item_draft<Entry> read{*live, draft_entry{}, *live, true};
				read.draft.saved_by = ctx.session.user_id;
				return read;
			}
			if(!draft.has_value())
			{
				why = "There is no draft of this " + noun +
				      " to publish. Someone may have published or discarded it since this page loaded.";
				return std::nullopt;
			}
			auto snap = traits::parse(draft->payload.snapshot_json);
			if(!snap.has_value())
			{
				why = "The draft could not be read, so nothing was published. Save draft replaces it.";
				return std::nullopt;
			}
			// The live row's identity and state, whatever the snapshot says.
			snap->id        = id;
			snap->published = live->published;
			return item_draft<Entry>{*live, *draft, std::move(*snap), false};
		}

		template<typename Entry>
		Entry item_published_state(const item_draft<Entry>& read)
		{
			auto after      = read.snap;
			after.id        = read.live.id;
			after.published = true;
			return after;
		}

		template<typename Entry>
		std::set<std::string> item_image_keys(const Entry& entry)
		{
			const auto& key = item_traits<Entry>::image_key(entry);
			if(key.empty())
			{
				return {};
			}
			return {key};
		}

		// "Published the new robot 'Rex'" (never published), "Published the
		// robot 'Rex'" (no draft), else draft_publish_summary.
		template<typename Entry>
		std::string item_publish_summary(const render_context& ctx, const item_draft<Entry>& read, const Entry& after)
		{
			using traits    = item_traits<Entry>;
			const auto noun = noun_of<Entry>();
			if(!read.live.published && !ctx.revisions.latest_revision_id(traits::kind, read.live.id).has_value())
			{
				return "Published the new " + noun + " '" + traits::name(after) + "'";
			}
			if(read.from_live)
			{
				return "Published the " + noun + " '" + traits::name(after) + "'";
			}
			return draft_publish_summary(
			  ctx, noun, traits::name(after), read.live.published, read.draft,
			  [&](const std::vector<std::string>& also) { return traits::describe_change(read.live, after, also); });
		}

		// What a kind adds to the one sequence: its field refusals, its
		// content write (inside the transaction; throws on failure), what
		// its change obliges once live, and its own sentences.
		template<typename Entry>
		struct item_publish_ops
		{
			std::function<std::string(const Entry& live, const Entry& snap)>  field_refusal;
			std::function<void(const Entry& after)>                           write;
			std::function<std::string(const Entry& live, const Entry& after)> after_content{};
			// The published message, and what leads an album failure's.
			std::string published;
			std::string albums_failed_lead;
			std::string after_content_failed{};
		};

		template<typename Entry>
		publish_result publish_item_draft(const render_context& ctx, long long id, const publish_hooks& hooks,
		                                  std::optional<int> expected_version, const item_publish_ops<Entry>& item)
		{
			using traits                          = item_traits<Entry>;
			const auto                       noun = noun_of<Entry>();
			std::optional<item_draft<Entry>> read;
			std::optional<Entry>             after;

			publish_kind_ops ops;
			ops.read = [&](std::string& why) -> std::optional<publish_source> {
				read = read_item_draft<Entry>(ctx, id, why);
				if(!read.has_value())
				{
					return std::nullopt;
				}
				return publish_source{.draft = read->draft, .from_live = read->from_live};
			};
			ops.field_refusal = [&] { return item.field_refusal(read->live, read->snap); };
			ops.used_keys     = [&] { return item_image_keys(read->snap); };
			ops.history       = [&] {
        after = item_published_state(*read);
        return publish_history{.before_json = to_json(read->live),
				                             .summary     = item_publish_summary(ctx, *read, *after)};
			};
			ops.write_content = [&](const publish_hooks& h) {
				content_db::transaction_scope scope{ctx.content};
				item.write(*after);
				if(h.during_content)
				{
					h.during_content();
				}
				scope.commit();
			};
			ops.live_json = [&] { return to_json(traits::find(ctx.content, id).value_or(*after)); };
			if constexpr(traits::has_image)
			{
				ops.image_places = [&] { return item_image_places(read->snap); };
				// Its own place only, robot:<id> or sponsor:<id>: never
				// another item's showing the same image.
				ops.planned_places = [&] { return ops.places().writes; };
				ops.places         = [&] {
          place_step             step{.writes = {}, .placements = read->draft.payload.placements};
          const media::place_key key{.kind = traits::place_kind, .id = id};
          const auto&            image = traits::image_key(read->snap);
          if(image.empty())
          {
            step.writes.push_back({key, {}, {}});
            return step;
          }
          const auto where  = std::string{traits::image_where};
          const auto placed = std::ranges::find_if(
            step.placements, [&](const placement& p) { return p.where == where && p.key == image; });
          if(placed != step.placements.end())
          {
            step.writes.push_back({key, image, placed->words()});
          }
          return step;
				};
			}
			if(item.after_content)
			{
				ops.after_content = [&] { return item.after_content(read->live, *after); };
			}
			ops.words = {
			  .draft_saved_since = "Someone saved a draft of this " + noun +
			                       " since you opened Publish, so nothing was published. Review it, then "
			                       "publish again.",
			  .content_failed = "The " + noun +
			                    " could not be published, so nothing changed on the site and the draft is "
			                    "kept. Try again in a moment.",
			  .content_failed_from_live = "The " + noun +
			                              " could not be published, so nothing changed on the site. Try again in a "
			                              "moment.",
			  .albums_failed_lead = item.albums_failed_lead,
			  .published          = item.published,
			};
			if(!item.after_content_failed.empty())
			{
				ops.words.after_content_failed = item.after_content_failed;
			}
			return run_publish(ctx, traits::kind, id, expected_version, hooks, ops);
		}

		// Records "Unpublished the robot 'Rex'".
		template<typename Entry>
		bool unpublish_item(const render_context& ctx, long long id)
		{
			using traits = item_traits<Entry>;
			// The row read is the row written: nothing else changes with it.
			std::optional<Entry> live;
			return run_unpublish(ctx, traits::kind, id,
			                     {.read = [&]() -> std::optional<unpublish_target> {
				                      live = traits::find(ctx.content, id);
				                      if(!live.has_value())
				                      {
					                      return std::nullopt;
				                      }
				                      return unpublish_target{.live        = live->published,
				                                              .before_json = to_json(*live),
				                                              .summary     = "Unpublished the " + noun_of<Entry>() + " '" +
				                                                         traits::name(*live) + "'"};
			                      },
			                      .take_off =
			                        [&] {
				                        auto entry      = *live;
				                        entry.published = false;
				                        return traits::update(ctx.content, entry);
			                        },
			                      .is_off_now =
			                        [&] {
				                        const auto now = traits::find(ctx.content, id);
				                        return now.has_value() && !now->published;
			                        }});
		}

		// The confirmation for an item: the summary, what `extra` adds (its
		// NEEDS-INPUT lines, a robot's gallery pages), the new photos, and its
		// image key when the draft brings in one nothing provides, said as
		// "Not in the image list yet: <key> — <not_listed_tail>".
		// What the confirmation says about an item's one image: what a key
		// nothing provides leaves out.
		struct item_image_words
		{
			std::string not_listed_tail;
		};

		template<typename Entry>
		publish_preview describe_item(
		  const render_context& ctx, long long id, const draft_payload* pending,
		  const std::optional<item_image_words>&                                               image,
		  const std::function<void(const item_draft<Entry>&, const Entry&, publish_preview&)>& extra)
		{
			publish_preview preview;
			std::string     why;
			const auto      read = read_item_draft<Entry>(ctx, id, why, pending);
			if(!read.has_value())
			{
				return preview;
			}
			const auto after = item_published_state(*read);
			preview.summary  = item_publish_summary(ctx, *read, after);
			extra(*read, after, preview);
			if(!image.has_value())
			{
				// No image (an event): no photos or keys to list.
				return preview;
			}

			const auto  loaded = describe_media(ctx, preview, read->draft.payload, item_image_keys(after));
			const auto& key    = item_traits<Entry>::image_key(after);
			if(loaded.has_value() && !key.empty() && key != item_traits<Entry>::image_key(read->live) &&
			   !image_list_holds(loaded->document, key) && !ctx.tray.find_by_key(key).has_value())
			{
				preview.not_listed.push_back("Not in the image list yet: " + key + " — " + image->not_listed_tail);
			}
			return preview;
		}
	} // namespace

	publish_result publish_page_draft(const render_context& ctx, long long page_id, const publish_hooks& hooks,
	                                  std::optional<int> expected_version)
	{
		// The page's part of the one sequence; `pd` and `after` are
		// filled as run_publish reaches each step.
		std::optional<page_draft>    pd;
		std::optional<page_snapshot> after;

		publish_kind_ops ops;
		ops.read = [&](std::string& why) -> std::optional<publish_source> {
			pd = read_page_draft(ctx, page_id, why);
			if(!pd.has_value())
			{
				return std::nullopt;
			}
			return publish_source{.draft = pd->draft, .from_live = pd->from_live};
		};
		ops.field_refusal = [&] { return field_refusal(ctx.content, pd->snap, page_id); };
		ops.used_keys     = [&] { return section_image_keys(pd->snap); };
		ops.history       = [&] {
      const page_snapshot before{pd->live, ctx.content.load_sections(page_id)};
      after = published_state(*pd);
      return publish_history{.before_json = to_json(before), .summary = publish_summary(ctx, *pd, before, *after)};
		};
		section_ids ids;
		ops.write_content = [&](const publish_hooks& h) { write_content(ctx, page_id, *after, h, ids); };
		ops.image_places  = [&] { return page_image_places(pd->snap); };
		ops.places        = [&] { return page_places(*after, pd->draft.payload.placements, ids); };
		// Before the content step: the live sections the draft drops are the
		// ones it will delete; a new section has no place yet (and counts
		// as a change on its own).
		ops.planned_places = [&] {
			section_ids planned;
			for(const auto& live: ctx.content.load_sections(page_id))
			{
				if(std::ranges::find(pd->snap.sections, live.id, &section_entry::id) == pd->snap.sections.end())
				{
					planned.deleted.push_back(live.id);
				}
			}
			return page_places(pd->snap, pd->draft.payload.placements, planned).writes;
		};
		ops.live_json = [&] {
			const auto live_now = ctx.content.find_page_by_id(page_id);
			// A draft holds no place in the menu (the Pages list's alone).
			return to_draft_json(page_snapshot{live_now.value_or(after->page), ctx.content.load_sections(page_id)});
		};
		ops.words = {
		  .draft_saved_since        = "Someone saved a draft of this page since you opened Publish, so nothing was "
		                              "published. Review it, then publish again.",
		  .content_failed           = "The page could not be published, so nothing changed on the site and the draft "
		                              "is kept. Try again in a moment.",
		  .content_failed_from_live = "The page could not be published, so nothing changed on the site. Try again in "
		                              "a moment.",
		  .albums_failed_lead       = "The page is published, but the gallery was not updated: ",
		  .published                = "Published. The page on the site now shows this version.",
		};
		auto result           = run_publish(ctx, entity_kind::page, page_id, expected_version, hooks, ops);
		result.added_sections = ids.added;
		return result;
	}

	bool unpublish_page(const render_context& ctx, long long page_id)
	{
		// The row read is the row written: nothing else changes with it.
		std::optional<page_entry> live;
		return run_unpublish(ctx, entity_kind::page, page_id,
		                     {.read = [&]() -> std::optional<unpublish_target> {
			                      live = ctx.content.find_page_by_id(page_id);
			                      if(!live.has_value())
			                      {
				                      return std::nullopt;
			                      }
			                      return unpublish_target{
			                        .live        = live->published,
			                        .before_json = to_json(page_snapshot{*live, ctx.content.load_sections(page_id)}),
			                        .summary     = "Unpublished the page '" + live->slug + "'"};
		                      },
		                      .take_off =
		                        [&] {
			                        auto page      = *live;
			                        page.published = false;
			                        return ctx.content.update_page(page);
		                        },
		                      .is_off_now =
		                        [&] {
			                        const auto now = ctx.content.find_page_by_id(page_id);
			                        return now.has_value() && !now->published;
		                        }});
	}

	publish_preview describe_publish(const render_context& ctx, long long page_id, const draft_payload* pending)
	{
		publish_preview preview;
		std::string     why;
		const auto      pd = read_page_draft(ctx, page_id, why, pending);
		if(!pd.has_value())
		{
			return preview;
		}
		const page_snapshot before{pd->live, ctx.content.load_sections(page_id)};
		preview.summary = publish_summary(ctx, *pd, before, published_state(*pd));

		const auto& page      = pd->snap.page;
		preview.menu_position = menu_position(ctx, pd->live, page);

		// What a visitor sees instead of each marker (content::is_shown_text
		// and is_for_visitors are the rules the renderers apply).
		if(content::is_needs_input(page.title))
		{
			preview.needs_input.emplace_back("Title: the page will not be found");
		}
		if(content::is_needs_input(page.nav_label))
		{
			preview.needs_input.emplace_back("Navigation label: the page is left out of the navigation");
		}
		if(content::is_needs_input(page.meta_description))
		{
			preview.needs_input.emplace_back("Meta description: hidden from visitors");
		}
		for(const auto& section: pd->snap.sections)
		{
			const auto number = "Section " + std::to_string(section.ordinal);
			if(content::is_needs_input(section.heading))
			{
				preview.needs_input.push_back(number + " heading: hidden from visitors");
			}
			if(content::is_needs_input(section.body))
			{
				preview.needs_input.push_back(number + " body: hidden from visitors");
			}
		}

		// Albums are shared: a change shows on every live gallery naming it.
		std::set<std::string> albums;
		for(const auto& state: pd->draft.payload.album_states)
		{
			albums.insert(state.album);
		}
		if(!albums.empty())
		{
			for(const auto& other: ctx.content.load_pages(true))
			{
				if(other.id == page_id)
				{
					continue;
				}
				const auto sections = ctx.content.load_sections(other.id);
				if(std::ranges::any_of(sections, [&](const section_entry& s) {
					   return s.type == "gallery" && albums.contains(s.asset_key);
				   }))
				{
					preview.other_pages_with_album.push_back(other.title);
				}
			}
		}

		const auto loaded = describe_media(ctx, preview, pd->draft.payload, section_image_keys(pd->snap));
		if(loaded.has_value())
		{
			// A key this draft brings in that nothing provides: publishable
			// (it is how the Missing worklist's flow starts), but said here.
			// A key the live page already showed is not news.
			const auto already = section_image_keys(before);
			for(const auto& key: section_image_keys(pd->snap))
			{
				if(!already.contains(key) && !image_list_holds(loaded->document, key) &&
				   !ctx.tray.find_by_key(key).has_value())
				{
					preview.not_listed.push_back("Not in the image list yet: " + key +
					                             " — the section shows nothing until it is added.");
				}
			}
		}
		return preview;
	}

	publish_result publish_robot_draft(const render_context& ctx, long long robot_id, const publish_hooks& hooks,
	                                   std::optional<int> expected_version)
	{
		return publish_item_draft<robot_entry>(
		  ctx, robot_id, hooks, expected_version,
		  {.field_refusal = [&ctx](const robot_entry& live,
		                           const robot_entry& snap) { return robot_field_refusal(ctx, live, snap); },
		   .write         = [&ctx](const robot_entry& after) { write_robot(ctx, after); },
		   // The gallery is the album named by the slug: a new slug takes it
		   // along, before the album step applies the draft's changes to it.
		   .after_content      = [&ctx](const robot_entry& live,
                               const robot_entry& after) { return move_robot_album(ctx, live.slug, after.slug); },
		   .published          = "Published. The robot's page on the site now shows this version.",
		   .albums_failed_lead = "The robot is published, but its gallery was not updated: ",
		   .after_content_failed =
		     "Its gallery photos could not be moved to the new slug, so its page shows no gallery until the "
		     "slug is changed back."});
	}

	bool unpublish_robot(const render_context& ctx, long long robot_id)
	{
		return unpublish_item<robot_entry>(ctx, robot_id);
	}

	publish_preview describe_robot_publish(const render_context& ctx, long long robot_id,
	                                       const draft_payload* pending)
	{
		return describe_item<robot_entry>(
		  ctx, robot_id, pending, item_image_words{"the robot's page shows no hero image until it is added."},
		  [&ctx](const item_draft<robot_entry>& read, const robot_entry& after, publish_preview& preview) {
			  if(content::is_needs_input(after.name))
			  {
				  preview.needs_input.emplace_back("Name: the robot's page will not be found");
			  }
			  const auto hidden = [&preview](const std::string& value, const std::string& label) {
				  if(content::is_needs_input(value))
				  {
					  preview.needs_input.push_back(label + ": hidden from visitors");
				  }
			  };
			  hidden(after.season, "Season");
			  hidden(after.description, "Description");
			  hidden(after.specs, "Specifications");
			  hidden(after.awards, "Awards");

			  // A new slug retires the old address: a page's "Our robots" line
			  // naming it is dropped for visitors (section_renderers.cpp's
			  // for_visitors), so the coach is told which pages to change.
			  if(read.live.slug != after.slug)
			  {
				  for(const auto& page: ctx.content.load_pages(true))
				  {
					  const auto sections = ctx.content.load_sections(page.id);
					  if(std::ranges::any_of(sections,
					                         [&](const section_entry& s) { return links_to_robot(s.body, read.live.slug); }))
					  {
						  preview.pages_linking_old_address.push_back(page.title);
					  }
				  }
			  }

			  // The robot's album is its slug's; a page's gallery may show it too.
			  if(!read.draft.payload.album_states.empty() || read.live.slug != after.slug)
			  {
				  for(const auto& page: ctx.content.load_pages(true))
				  {
					  const auto sections = ctx.content.load_sections(page.id);
					  if(std::ranges::any_of(sections, [&](const section_entry& s) {
						     return s.type == "gallery" && (s.asset_key == after.slug || s.asset_key == read.live.slug);
					     }))
					  {
						  preview.other_pages_with_album.push_back(page.title);
					  }
				  }
			  }
		  });
	}

	publish_result publish_sponsor_draft(const render_context& ctx, long long sponsor_id, const publish_hooks& hooks,
	                                     std::optional<int> expected_version)
	{
		return publish_item_draft<sponsor_entry>(
		  ctx, sponsor_id, hooks, expected_version,
		  {.field_refusal      = [](const sponsor_entry& live,
                           const sponsor_entry& snap) { return sponsor_field_refusal(live, snap); },
		   .write              = [&ctx](const sponsor_entry& after) { write_sponsor(ctx, after); },
		   .published          = "Published. The sponsors page now shows this version.",
		   .albums_failed_lead = "The sponsor is published, but the image list was not updated: "});
	}

	bool unpublish_sponsor(const render_context& ctx, long long sponsor_id)
	{
		return unpublish_item<sponsor_entry>(ctx, sponsor_id);
	}

	publish_preview describe_sponsor_publish(const render_context& ctx, long long sponsor_id,
	                                         const draft_payload* pending)
	{
		return describe_item<sponsor_entry>(
		  ctx, sponsor_id, pending, item_image_words{"the sponsor shows no logo until it is added."},
		  [](const item_draft<sponsor_entry>&, const sponsor_entry& after, publish_preview& preview) {
			  // sponsors_section.cpp's rules: a marker for a name leaves the
			  // sponsor out, and one for a website leaves the name unlinked.
			  if(content::is_needs_input(after.name))
			  {
				  preview.needs_input.emplace_back("Name: the sponsor is not listed");
			  }
			  if(content::is_needs_input(after.url))
			  {
				  preview.needs_input.emplace_back("Website: the name is not a link");
			  }
		  });
	}

	publish_result publish_event_draft(const render_context& ctx, long long event_id, const publish_hooks& hooks,
	                                   std::optional<int> expected_version)
	{
		return publish_item_draft<event_entry>(
		  ctx, event_id, hooks, expected_version,
		  {.field_refusal      = [](const event_entry&, const event_entry& snap) { return event_field_refusal(snap); },
		   .write              = [&ctx](const event_entry& after) { write_event(ctx, after); },
		   .published          = "Published. The schedule and Upcoming Events now show this version.",
		   .albums_failed_lead = "The event is published, but the image list was not updated: "});
	}

	bool unpublish_event(const render_context& ctx, long long event_id)
	{
		return unpublish_item<event_entry>(ctx, event_id);
	}

	publish_preview describe_event_publish(const render_context& ctx, long long event_id,
	                                       const draft_payload* pending)
	{
		return describe_item<event_entry>(
		  ctx, event_id, pending, std::nullopt,
		  [](const item_draft<event_entry>&, const event_entry& after, publish_preview& preview) {
			  // schedule_section.cpp's rules: a marker for a title leaves the
			  // event out, and one for a location or description is dropped
			  // alone.
			  if(content::is_needs_input(after.title))
			  {
				  preview.needs_input.emplace_back("Title: the event is not listed");
			  }
			  if(content::is_needs_input(after.location))
			  {
				  preview.needs_input.emplace_back("Location: hidden from visitors");
			  }
			  if(content::is_needs_input(after.description))
			  {
				  preview.needs_input.emplace_back("Description: hidden from visitors");
			  }
		  });
	}
} // namespace admin
