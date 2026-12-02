#include "draft_publish.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <functional>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "admin/draft_publish_steps.hpp"
#include "admin/media_worklist.hpp"
#include "admin/page_editor.hpp"
#include "admin/revocation.hpp"
#include "admin/robot_album.hpp"
#include "admin/robot_editor.hpp"
#include "auth/user_db.hpp"
#include "content/needs_input.hpp"
#include "content/section_types.hpp"
#include "media/media_store.hpp"
#include "paths.hpp"
#include "text.hpp"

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
			bool          from_live{false};
		};

		// nullopt with `why` set when there is nothing publishable.
		std::optional<page_draft> read_page_draft(const render_context& ctx, long long page_id, std::string& why)
		{
			const auto live = ctx.content.find_page_by_id(page_id);
			if(!live.has_value())
			{
				why = "This page no longer exists, so nothing was published.";
				return std::nullopt;
			}
			const auto draft = ctx.drafts.find(entity_kind::page, page_id);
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
			// The live row's identity, whatever the snapshot says.
			snap->page.id = page_id;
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
			const auto changed = describe_page_change(before, after);
			if(pd.draft.saved_by != ctx.session.user_id)
			{
				return "Published " + auth::display_name_for(ctx.users, pd.draft.saved_by) + "'s draft: " +
				       lower_first(changed);
			}
			return changed;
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
		void write_content(const render_context& ctx, long long page_id, const page_snapshot& after,
		                   const publish_hooks& hooks)
		{
			content_db::transaction_scope scope{ctx.content};

			const auto locked = ctx.content.find_page_by_id(page_id);
			if(!locked.has_value())
			{
				throw std::runtime_error{"the page was deleted"};
			}
			// Under the write lock: another page cannot take the slug between
			// this check and the update.
			if(std::ranges::any_of(ctx.content.load_pages(false), [&](const page_entry& other)
			                       { return other.id != page_id && other.slug == after.page.slug; }))
			{
				throw std::runtime_error{"the slug was taken"};
			}

			auto page = after.page;
			page.id   = page_id;
			if(!ctx.content.update_page(page))
			{
				throw std::runtime_error{"the page row was not updated"};
			}

			// Matched against this page's own sections, never trusted from
			// the draft: content_db::update_section copies page_id off the
			// entry, so a section id that is not on this page must never
			// reach it — skipped, never re-parented, and never turned into an
			// insert. Only a draft-only (negative) id is inserted.
			const auto           stored = ctx.content.load_sections(page_id);
			std::set<long long>  kept;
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
				section.id = 0;
				ctx.content.add_section(section);
			}
			for(const auto& section: stored)
			{
				if(!kept.contains(section.id))
				{
					ctx.content.delete_section(section.id);
				}
			}
			ctx.content.renumber_sections(page_id);

			if(hooks.during_content)
			{
				hooks.during_content();
			}
			scope.commit();
		}

		// ── Robots ────────────────────────────────────────────────────────

		// The robot, its draft, and the draft's entry, read together.
		struct robot_draft
		{
			robot_entry live;
			draft_entry draft;
			robot_entry snap;
			bool        from_live{false};
		};

		std::optional<robot_draft> read_robot_draft(const render_context& ctx, long long robot_id, std::string& why)
		{
			const auto live = ctx.content.find_robot_by_id(robot_id);
			if(!live.has_value())
			{
				why = "This robot no longer exists, so nothing was published.";
				return std::nullopt;
			}
			const auto draft = ctx.drafts.find(entity_kind::robot, robot_id);
			if(!draft.has_value() && !live->published)
			{
				robot_draft rd{*live, draft_entry{}, *live, true};
				rd.draft.saved_by = ctx.session.user_id;
				return rd;
			}
			if(!draft.has_value())
			{
				why = "There is no draft of this robot to publish. Someone may have published or discarded it since "
				      "this page loaded.";
				return std::nullopt;
			}
			auto snap = robot_from_json(draft->payload.snapshot_json);
			if(!snap.has_value())
			{
				why = "The draft could not be read, so nothing was published. Save draft replaces it.";
				return std::nullopt;
			}
			// The live row's identity and state, whatever the snapshot says.
			snap->id        = robot_id;
			snap->published = live->published;
			return robot_draft{*live, *draft, std::move(*snap), false};
		}

		// The robot editor's own refusals, re-run at Publish, and the album
		// question a slug change asks (robot_album.hpp). Empty means usable.
		std::string robot_field_refusal(const render_context& ctx, const robot_draft& rd)
		{
			const auto& slug = rd.snap.slug;
			if(text::is_blank(rd.snap.name))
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
			if(std::ranges::any_of(ctx.content.load_robots(), [&](const robot_entry& other)
			                       { return other.id != rd.live.id && other.slug == slug; }))
			{
				return "The draft was not published: another robot already uses the slug '" + slug + "'.";
			}
			if(const auto refusal = robot_album_move_refusal(ctx, rd.live.slug, slug); !refusal.empty())
			{
				return "The draft was not published. " + refusal;
			}
			return {};
		}

		std::set<std::string> robot_image_keys(const robot_entry& robot)
		{
			if(robot.hero_asset_key.empty())
			{
				return {};
			}
			return {robot.hero_asset_key};
		}

		std::string robot_publish_summary(const render_context& ctx, const robot_draft& rd, const robot_entry& after)
		{
			if(!rd.live.published && !ctx.revisions.latest_revision_id(entity_kind::robot, rd.live.id).has_value())
			{
				return "Published the new robot '" + after.name + "'";
			}
			if(rd.from_live)
			{
				return "Published the robot '" + after.name + "'";
			}
			const auto changed = describe_robot_change(rd.live, after);
			if(rd.draft.saved_by != ctx.session.user_id)
			{
				return "Published " + auth::display_name_for(ctx.users, rd.draft.saved_by) + "'s draft: " +
				       lower_first(changed);
			}
			return changed;
		}

		robot_entry robot_published_state(const robot_draft& rd)
		{
			auto after      = rd.snap;
			after.id        = rd.live.id;
			after.published = true;
			return after;
		}

		// The robot's content step: its row, under one transaction, the slug
		// re-checked under the write lock. Throws on any failure.
		void write_robot(const render_context& ctx, const robot_entry& after, const publish_hooks& hooks)
		{
			content_db::transaction_scope scope{ctx.content};
			if(!ctx.content.find_robot_by_id(after.id).has_value())
			{
				throw std::runtime_error{"the robot was deleted"};
			}
			if(std::ranges::any_of(ctx.content.load_robots(), [&](const robot_entry& other)
			                       { return other.id != after.id && other.slug == after.slug; }))
			{
				throw std::runtime_error{"the slug was taken"};
			}
			if(!ctx.content.update_robot(after))
			{
				throw std::runtime_error{"the robot row was not updated"};
			}
			if(hooks.during_content)
			{
				hooks.during_content();
			}
			scope.commit();
		}

		// The confirmation's photo and alt-text lists, from the media step's
		// plan for `payload` (what the publish will do). `is_own` names the
		// references that are the item being published, left out of "Also
		// shown on". The image list as read, or nullopt when it could not be.
		std::optional<media::loaded_manifest>
		describe_media(const render_context& ctx, publish_preview& preview, const draft_payload& payload,
		               const std::set<std::string>& used_keys, const std::function<bool(const image_reference&)>& is_own)
		{
			auto loaded = ctx.manifest.load();
			if(loaded.parse_failed)
			{
				return std::nullopt;
			}
			const auto plan = plan_media(ctx, payload, used_keys, loaded.document);
			for(const auto& listing: plan.tray)
			{
				preview.tray_photos.push_back({listing.photo.file, listing.alt_text, listing.credit});
			}
			// Model A: the image list holds one alt text per image, so the
			// new words reach every place that shows it. Published places
			// only, as the picker's "Also shown on" says them.
			if(!plan.rewrites.empty())
			{
				const auto refs = collect_published_image_references(ctx.content, loaded.document);
				for(const auto& rewrite: plan.rewrites)
				{
					const auto entry = std::ranges::find(loaded.document.assets, rewrite.key, &asset_entry::key);
					publish_preview::alt_change change{.key           = rewrite.key,
					                                   .old_alt       = entry != loaded.document.assets.end()
					                                                      ? entry->alt_text
					                                                      : std::string{},
					                                   .new_alt       = rewrite.alt_text,
					                                   .also_shown_on = {}};
					for(const auto& ref: refs)
					{
						if(ref.key != rewrite.key || is_own(ref) ||
						   std::ranges::find(change.also_shown_on, ref.label) != change.also_shown_on.end())
						{
							continue;
						}
						change.also_shown_on.push_back(ref.label);
					}
					preview.alt_changes.push_back(std::move(change));
				}
			}
			return loaded;
		}
	} // namespace

	publish_result publish_page_draft(const render_context& ctx,
	                                  long long             page_id,
	                                  const publish_hooks&  hooks,
	                                  std::optional<int>    expected_version)
	{
		// The page's part of the one sequence; `pd` and `after` are
		// filled as run_publish reaches each step.
		std::optional<page_draft>    pd;
		std::optional<page_snapshot> after;

		publish_kind_ops ops;
		ops.read = [&](std::string& why) -> std::optional<publish_source>
		{
			pd = read_page_draft(ctx, page_id, why);
			if(!pd.has_value())
			{
				return std::nullopt;
			}
			return publish_source{.draft = pd->draft, .from_live = pd->from_live};
		};
		ops.field_refusal = [&] { return field_refusal(ctx.content, pd->snap, page_id); };
		ops.used_keys     = [&] { return section_image_keys(pd->snap); };
		ops.history       = [&]
		{
			const page_snapshot before{pd->live, ctx.content.load_sections(page_id)};
			after = published_state(*pd);
			return publish_history{.before_json = to_json(before), .summary = publish_summary(ctx, *pd, before, *after)};
		};
		ops.write_content = [&](const publish_hooks& h) { write_content(ctx, page_id, *after, h); };
		ops.live_json     = [&]
		{
			const auto live_now = ctx.content.find_page_by_id(page_id);
			return to_json(page_snapshot{live_now.value_or(after->page), ctx.content.load_sections(page_id)});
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
		return run_publish(ctx, entity_kind::page, page_id, expected_version, hooks, ops);
	}

	bool unpublish_page(const render_context& ctx, long long page_id)
	{
		if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		if(!publish_refusal(ctx.session, "unpublished").empty())
		{
			return false;
		}
		const auto live = ctx.content.find_page_by_id(page_id);
		if(!live.has_value() || !live->published)
		{
			return false;
		}
		const page_snapshot before{*live, ctx.content.load_sections(page_id)};
		auto                page = *live;
		page.published           = false;
		try
		{
			if(!ctx.content.update_page(page))
			{
				return false;
			}
			ctx.revisions.record(entity_kind::page, page_id, to_json(before), ctx.session.user_id,
			                     "Unpublished the page '" + live->slug + "'");
		}
		catch(const std::exception& e)
		{
			// The write, or the history entry after it: what is true is what
			// the page row says now.
			std::cerr << "admin: unpublishing page " << page_id << " failed: " << e.what() << "\n";
			const auto now = ctx.content.find_page_by_id(page_id);
			return now.has_value() && !now->published;
		}
		return true;
	}

	publish_preview describe_publish(const render_context& ctx, long long page_id)
	{
		publish_preview preview;
		std::string     why;
		const auto      pd = read_page_draft(ctx, page_id, why);
		if(!pd.has_value())
		{
			return preview;
		}
		const page_snapshot before{pd->live, ctx.content.load_sections(page_id)};
		preview.summary = publish_summary(ctx, *pd, before, published_state(*pd));

		// What a visitor sees instead of each marker (content::is_shown_text
		// and is_for_visitors are the rules the renderers apply).
		const auto& page = pd->snap.page;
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
		for(const auto& change: pd->draft.payload.album_changes)
		{
			albums.insert(change.album);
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
				if(std::ranges::any_of(sections, [&](const section_entry& s)
				                       { return s.type == "gallery" && albums.contains(s.asset_key); }))
				{
					preview.other_pages_with_album.push_back(other.title);
				}
			}
		}

		std::set<long long> own_sections;
		for(const auto& section: before.sections)
		{
			own_sections.insert(section.id);
		}
		const auto loaded = describe_media(ctx, preview, pd->draft.payload, section_image_keys(pd->snap),
		                                   [&own_sections](const image_reference& ref)
		                                   { return ref.kind == reference_kind::section && own_sections.contains(ref.owner_id); });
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

	publish_result publish_robot_draft(const render_context& ctx,
	                                   long long             robot_id,
	                                   const publish_hooks&  hooks,
	                                   std::optional<int>    expected_version)
	{
		std::optional<robot_draft> rd;
		std::optional<robot_entry> after;

		publish_kind_ops ops;
		ops.read = [&](std::string& why) -> std::optional<publish_source>
		{
			rd = read_robot_draft(ctx, robot_id, why);
			if(!rd.has_value())
			{
				return std::nullopt;
			}
			return publish_source{.draft = rd->draft, .from_live = rd->from_live};
		};
		ops.field_refusal = [&] { return robot_field_refusal(ctx, *rd); };
		ops.used_keys     = [&] { return robot_image_keys(rd->snap); };
		ops.history       = [&]
		{
			after = robot_published_state(*rd);
			return publish_history{.before_json = to_json(rd->live), .summary = robot_publish_summary(ctx, *rd, *after)};
		};
		ops.write_content = [&](const publish_hooks& h) { write_robot(ctx, *after, h); };
		ops.live_json     = [&] { return to_json(ctx.content.find_robot_by_id(robot_id).value_or(*after)); };
		// The gallery is the album named by the slug: a new slug takes it
		// along, before the album step applies the draft's changes to it.
		ops.after_content = [&] { return move_robot_album(ctx, rd->live.slug, after->slug); };
		ops.words = {
		  .draft_saved_since        = "Someone saved a draft of this robot since you opened Publish, so nothing "
		                              "was published. Review it, then publish again.",
		  .content_failed           = "The robot could not be published, so nothing changed on the site and the "
		                              "draft is kept. Try again in a moment.",
		  .content_failed_from_live = "The robot could not be published, so nothing changed on the site. Try "
		                              "again in a moment.",
		  .albums_failed_lead       = "The robot is published, but its gallery was not updated: ",
		  .published                = "Published. The robot's page on the site now shows this version.",
		  .after_content_failed     = "Its gallery photos could not be moved to the new slug; move them on Media.",
		};
		return run_publish(ctx, entity_kind::robot, robot_id, expected_version, hooks, ops);
	}

	bool unpublish_robot(const render_context& ctx, long long robot_id)
	{
		if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		if(!publish_refusal(ctx.session, "unpublished").empty())
		{
			return false;
		}
		const auto live = ctx.content.find_robot_by_id(robot_id);
		if(!live.has_value() || !live->published)
		{
			return false;
		}
		auto robot      = *live;
		robot.published = false;
		try
		{
			if(!ctx.content.update_robot(robot))
			{
				return false;
			}
			ctx.revisions.record(entity_kind::robot, robot_id, to_json(*live), ctx.session.user_id,
			                     "Unpublished the robot '" + live->name + "'");
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: unpublishing robot " << robot_id << " failed: " << e.what() << "\n";
			const auto now = ctx.content.find_robot_by_id(robot_id);
			return now.has_value() && !now->published;
		}
		return true;
	}

	publish_preview describe_robot_publish(const render_context& ctx, long long robot_id)
	{
		publish_preview preview;
		std::string     why;
		const auto      rd = read_robot_draft(ctx, robot_id, why);
		if(!rd.has_value())
		{
			return preview;
		}
		const auto after = robot_published_state(*rd);
		preview.summary  = robot_publish_summary(ctx, *rd, after);

		if(content::is_needs_input(after.name))
		{
			preview.needs_input.emplace_back("Name: the robot's page will not be found");
		}
		const auto hidden = [&preview](const std::string& value, const std::string& label)
		{
			if(content::is_needs_input(value))
			{
				preview.needs_input.push_back(label + ": hidden from visitors");
			}
		};
		hidden(after.season, "Season");
		hidden(after.description, "Description");
		hidden(after.specs, "Specifications");
		hidden(after.awards, "Awards");

		// The robot's album is its slug's; a page's gallery may show it too.
		if(!rd->draft.payload.album_changes.empty() || rd->live.slug != after.slug)
		{
			for(const auto& page: ctx.content.load_pages(true))
			{
				const auto sections = ctx.content.load_sections(page.id);
				if(std::ranges::any_of(sections, [&](const section_entry& s)
				                       { return s.type == "gallery" && (s.asset_key == after.slug || s.asset_key == rd->live.slug); }))
				{
					preview.other_pages_with_album.push_back(page.title);
				}
			}
		}

		const auto loaded = describe_media(ctx, preview, rd->draft.payload, robot_image_keys(after),
		                                   [robot_id](const image_reference& ref)
		                                   { return ref.kind == reference_kind::robot && ref.owner_id == robot_id; });
		if(loaded.has_value() && !after.hero_asset_key.empty() && after.hero_asset_key != rd->live.hero_asset_key &&
		   !image_list_holds(loaded->document, after.hero_asset_key) &&
		   !ctx.tray.find_by_key(after.hero_asset_key).has_value())
		{
			preview.not_listed.push_back("Not in the image list yet: " + after.hero_asset_key +
			                             " — the robot's page shows no hero image until it is added.");
		}
		return preview;
	}
} // namespace admin
