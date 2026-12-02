#include "draft_publish.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "admin/media_worklist.hpp"
#include "admin/page_editor.hpp"
#include "admin/revocation.hpp"
#include "auth/user_db.hpp"
#include "content/needs_input.hpp"
#include "content/section_types.hpp"
#include "media/media_store.hpp"
#include "media/tray_listing.hpp"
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

		bool is_listed(const media::manifest_document& doc, const std::string& key)
		{
			return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
		}

		struct tray_listing
		{
			media::tray_photo photo;
			std::string       alt_text;
			std::string       credit;
		};

		struct alt_rewrite
		{
			std::string key;
			std::string alt_text;
		};

		// Step 1's work, worked out before anything is written.
		struct media_plan
		{
			std::vector<tray_listing> tray;
			std::vector<alt_rewrite>  rewrites;
			// Non-empty: nothing may be published.
			std::string refusal;
		};

		media_plan plan_media(const render_context& ctx, const page_draft& pd, const media::manifest_document& doc)
		{
			media_plan plan;

			// Every key the content will show once live: its sections' images
			// and the photos its album changes add.
			auto used = section_image_keys(pd.snap);
			for(const auto& change: pd.draft.payload.album_changes)
			{
				if(change.add)
				{
					used.insert(change.key);
				}
			}

			std::set<std::string> planned;
			for(const auto& p: pd.draft.payload.placements)
			{
				// A placement whose image the content no longer shows (the
				// section's key changed since) puts nothing on the site.
				if(!used.contains(p.key) || planned.contains(p.key))
				{
					continue;
				}
				if(is_listed(doc, p.key))
				{
					// Listed already — a listed image re-described here, or a
					// tray photo an earlier publish listed. Only the alt text
					// this draft wrote for it can change.
					planned.insert(p.key);
					const auto entry = std::ranges::find(doc.assets, p.key, &asset_entry::key);
					const auto alt   = std::string{text::trim(p.alt_text)};
					// Only words this person changed: a placement that kept
					// the alt text it was prefilled with leaves the image
					// list's as it is now, however it was improved since.
					const bool changed_here = p.base_alt.empty() || alt != text::trim(p.base_alt);
					if(!alt.empty() && changed_here && alt != entry->alt_text)
					{
						plan.rewrites.push_back({p.key, alt});
					}
					continue;
				}
				if(!p.from_tray)
				{
					continue;
				}
				const auto photo = ctx.tray.find_by_key(p.key);
				if(!photo.has_value())
				{
					plan.refusal = "A photo this draft places is no longer in the tray (someone deleted it), so nothing "
					               "was published. Choose another image for it.";
					return plan;
				}
				if(text::is_blank(p.alt_text))
				{
					plan.refusal = "A photo from the tray that this draft places has no alt text, so nothing was "
					               "published. Describe it in the picker first.";
					return plan;
				}
				planned.insert(p.key);
				plan.tray.push_back({*photo, p.alt_text, p.credit});
			}

			// What the anti-goal forbids: a published page naming a tray
			// photo that is not being listed (no placement gave it alt text),
			// or an album gaining a photo the image list does not hold.
			for(const auto& key: used)
			{
				if(planned.contains(key) || is_listed(doc, key))
				{
					continue;
				}
				if(ctx.tray.find_by_key(key).has_value())
				{
					plan.refusal = "This draft uses a photo from the tray that has no alt text yet, so nothing was "
					               "published. Choose it with the picker and describe it, then publish.";
					return plan;
				}
			}
			for(const auto& change: pd.draft.payload.album_changes)
			{
				if(change.add && !planned.contains(change.key) && !is_listed(doc, change.key))
				{
					plan.refusal = "This draft adds an image to the album '" + change.album +
					               "' that is not in the image list, so nothing was published.";
					return plan;
				}
			}
			return plan;
		}

		// Alt-text rewrites in one save. `previous` receives what each key
		// said before, for the undo.
		std::string rewrite_alt_texts(const render_context&           ctx,
		                              const std::vector<alt_rewrite>& rewrites,
		                              std::vector<alt_rewrite>*       previous)
		{
			if(rewrites.empty())
			{
				return {};
			}
			const auto held   = ctx.manifest.hold_writes();
			auto       loaded = ctx.manifest.load();
			if(!loaded.errors.empty())
			{
				return "The image list could not be read or has errors, so the alt text could not be changed and "
				       "nothing was published.";
			}
			std::vector<alt_rewrite> before;
			for(const auto& rewrite: rewrites)
			{
				const auto entry = std::ranges::find(loaded.document.assets, rewrite.key, &asset_entry::key);
				if(entry == loaded.document.assets.end())
				{
					continue;
				}
				before.push_back({rewrite.key, entry->alt_text});
				entry->alt_text = rewrite.alt_text;
			}
			const auto saved = ctx.manifest.save(loaded.document, loaded.on_disk_text);
			if(!saved.ok)
			{
				return "The image list was not updated, so the alt text could not be changed and nothing was "
				       "published.";
			}
			if(previous != nullptr)
			{
				*previous = std::move(before);
			}
			return {};
		}

		int current_year()
		{
			const auto local = std::chrono::current_zone()->to_local(std::chrono::system_clock::now());
			return static_cast<int>(std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(local)}.year());
		}

		// Step 3: every album change in one save.
		std::string apply_album_changes(const render_context& ctx, const draft_payload& payload)
		{
			const auto held   = ctx.manifest.hold_writes();
			auto       loaded = ctx.manifest.load();
			if(!loaded.errors.empty())
			{
				return "the image list could not be read or has errors";
			}
			auto& items = loaded.document.media_items;
			for(const auto& change: payload.album_changes)
			{
				const auto same = [&change](const media_item_entry& item)
				{ return item.album == change.album && item.asset_key == change.key; };
				if(!change.add)
				{
					std::erase_if(items, same);
					continue;
				}
				if(!is_listed(loaded.document, change.key))
				{
					return "an image added to the album '" + change.album + "' is not in the image list";
				}
				if(std::ranges::any_of(items, same))
				{
					continue;
				}
				// The caption written in the picker, if the change carries none.
				auto caption = change.caption;
				if(caption.empty())
				{
					for(const auto& p: payload.placements)
					{
						if(p.key == change.key && p.where == "album:" + change.album)
						{
							caption = p.caption;
							break;
						}
					}
				}
				int highest = 0;
				for(const auto& item: items)
				{
					if(item.album == change.album)
					{
						highest = std::max(highest, item.ordinal);
					}
				}
				media_item_entry entry;
				entry.album     = change.album;
				entry.asset_key = change.key;
				entry.caption   = caption;
				entry.year      = current_year();
				entry.ordinal   = highest + 1;
				items.push_back(std::move(entry));
			}
			const auto saved = ctx.manifest.save(loaded.document, loaded.on_disk_text);
			if(!saved.ok)
			{
				return "the image list refused the change";
			}
			return {};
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
	} // namespace

	publish_result publish_page_draft(const render_context& ctx,
	                                  long long             page_id,
	                                  const publish_hooks&  hooks,
	                                  std::optional<int>    expected_version)
	{
		const auto refused = [](std::string why, publish_outcome outcome = publish_outcome::refused)
		{ return publish_result{.outcome = outcome, .message = std::move(why), .summary = {}}; };

		// The actor as the database has it now: a drafter's forged press, or a
		// coach demoted since the render, publishes nothing.
		if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
		{
			return refused(signed_out_message("published"));
		}
		if(auto refusal = publish_refusal(ctx.session, "published"); !refusal.empty())
		{
			return refused(std::move(refusal));
		}

		std::string why;
		const auto  pd = read_page_draft(ctx, page_id, why);
		if(!pd.has_value())
		{
			return refused(why);
		}
		// What the confirmation described is what gets published: a draft
		// saved again since it was asked is not published unseen.
		if(expected_version.has_value() && *expected_version == expect_no_draft && !pd->from_live)
		{
			return refused("Someone saved a draft of this page since you opened Publish, so nothing was published. "
			               "Review it, then publish again.");
		}
		if(expected_version.has_value() && *expected_version != expect_no_draft &&
		   (pd->from_live || *expected_version != pd->draft.version))
		{
			return refused("Someone saved this draft again after you asked to publish it, so nothing was published. "
			               "Look it over, then publish again.");
		}
		if(auto refusal = field_refusal(ctx.content, pd->snap, page_id); !refusal.empty())
		{
			return refused(std::move(refusal));
		}

		// ── Step 1: media, first ──────────────────────────────────────────
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return refused("The image list (media/manifest.json) could not be read, so nothing was published.",
			               publish_outcome::media_failed);
		}
		const auto plan = plan_media(ctx, *pd, loaded.document);
		if(!plan.refusal.empty())
		{
			return refused(plan.refusal);
		}

		std::vector<media::tray_photo> listed_now;
		std::vector<alt_rewrite>       previous_alts;
		const auto                     undo_media = [&]
		{
			if(!previous_alts.empty())
			{
				rewrite_alt_texts(ctx, previous_alts, nullptr);
			}
			for(auto it = listed_now.rbegin(); it != listed_now.rend(); ++it)
			{
				if(const auto error = media::unlist_tray_photo(ctx.manifest, ctx.media_dir, *it); !error.empty())
				{
					std::cerr << "admin: a publish could not put a photo back in the tray: " << error << "\n";
				}
			}
		};
		for(const auto& listing: plan.tray)
		{
			const auto error =
			  media::list_tray_photo(ctx.manifest, ctx.media_dir, ctx.tray, listing.photo, listing.alt_text, listing.credit);
			if(!error.empty())
			{
				undo_media();
				return refused(error, publish_outcome::media_failed);
			}
			listed_now.push_back(listing.photo);
		}
		if(const auto error = rewrite_alt_texts(ctx, plan.rewrites, &previous_alts); !error.empty())
		{
			undo_media();
			return refused(error, publish_outcome::media_failed);
		}

		// ── Step 2: content ───────────────────────────────────────────────
		const page_snapshot before{pd->live, ctx.content.load_sections(page_id)};
		const auto          after   = published_state(*pd);
		const auto          summary = publish_summary(ctx, *pd, before, after);
		const auto          content_failed = [&]
		{
			undo_media();
			return refused(pd->from_live ? "The page could not be published, so nothing changed on the site. Try "
			                               "again in a moment."
			                             : "The page could not be published, so nothing changed on the site and the "
			                               "draft is kept. Try again in a moment.",
			               publish_outcome::content_failed);
		};

		// What the page was, recorded FIRST, as admin::revert_to does: History
		// is the only undo for a publish, so a publish it cannot record does
		// not happen. revision_db is a separate connection, and recording
		// inside the content scope would wait on the lock that scope holds.
		// Should the content write then fail, this entry is a truthful no-op
		// (its snapshot is still the live state).
		try
		{
			if(hooks.before_record)
			{
				hooks.before_record();
			}
			ctx.revisions.record(entity_kind::page, page_id, to_json(before), ctx.session.user_id, summary);
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: publishing page " << page_id << " could not record its history: " << e.what() << "\n";
			return content_failed();
		}

		try
		{
			write_content(ctx, page_id, after, hooks);
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: publishing page " << page_id << " failed and was rolled back: " << e.what() << "\n";
			return content_failed();
		}

		// The listed photos leave the tray now that content names them.
		for(const auto& photo: listed_now)
		{
			ctx.tray.remove(photo.id);
		}

		// ── Step 3: album changes, last ───────────────────────────────────
		if(!pd->draft.payload.album_changes.empty())
		{
			std::string album_error;
			try
			{
				if(hooks.before_albums)
				{
					hooks.before_albums();
				}
				album_error = apply_album_changes(ctx, pd->draft.payload);
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: the album step of publishing page " << page_id << " failed: " << e.what() << "\n";
				album_error = "something went wrong saving the image list";
			}
			if(!album_error.empty())
			{
				// The content is live; the draft keeps the album changes and
				// nothing else, so Publish again does exactly what is left.
				draft_payload rest;
				const auto    live_now = ctx.content.find_page_by_id(page_id);
				rest.snapshot_json     = to_json(page_snapshot{live_now.value_or(after.page), ctx.content.load_sections(page_id)});
				rest.album_changes     = pd->draft.payload.album_changes;
				std::string kept = ". The draft now holds only the gallery change; publish it again.";
				if(pd->from_live)
				{
					kept = ".";
				}
				else
				{
					switch(ctx.drafts.save(entity_kind::page, page_id, rest, pd->draft.version, ctx.session.user_id,
					                       ctx.revisions.latest_revision_id(entity_kind::page, page_id).value_or(0)))
					{
					case draft_save::saved:
						break;
					case draft_save::stale:
						kept = ". Someone saved the draft again while it was publishing, so their newer draft is still "
						       "here and the gallery change is not in it: add it again.";
						break;
					case draft_save::failed:
						kept = ". The gallery change could not be kept in the draft either: add it again.";
						break;
					}
				}
				return {.outcome = publish_outcome::albums_failed,
				        .message = "The page is published, but the gallery was not updated: " + album_error + kept,
				        .summary = summary};
			}
		}

		if(hooks.before_discard)
		{
			hooks.before_discard();
		}
		// Only the draft that was published: one saved again while this ran
		// (after the version check, during the file moves and saves) is newer
		// work, and stays.
		if(!pd->from_live && !ctx.drafts.discard(entity_kind::page, page_id, pd->draft.version) &&
		   ctx.drafts.find(entity_kind::page, page_id).has_value())
		{
			return {.outcome = publish_outcome::published,
			        .message = "Published. Someone saved the draft again while it was publishing; their newer draft is "
			                   "still here.",
			        .summary = summary};
		}
		return {.outcome = publish_outcome::published,
		        .message = "Published. The page on the site now shows this version.",
		        .summary = summary};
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

		const auto loaded = ctx.manifest.load();
		if(!loaded.parse_failed)
		{
			const auto plan = plan_media(ctx, *pd, loaded.document);
			for(const auto& listing: plan.tray)
			{
				preview.tray_photos.push_back({listing.photo.file, listing.alt_text, listing.credit});
			}
			// Model A: the image list holds one alt text per image, so the
			// new words reach every place that shows it. Published places
			// only, as the picker's "Also shown on" says them; this page's
			// own sections are the page being published.
			if(!plan.rewrites.empty())
			{
				std::set<long long> own_sections;
				for(const auto& section: before.sections)
				{
					own_sections.insert(section.id);
				}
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
						if(ref.key != rewrite.key ||
						   (ref.kind == reference_kind::section && own_sections.contains(ref.owner_id)) ||
						   std::ranges::find(change.also_shown_on, ref.label) != change.also_shown_on.end())
						{
							continue;
						}
						change.also_shown_on.push_back(ref.label);
					}
					preview.alt_changes.push_back(std::move(change));
				}
			}
			// A key this draft brings in that nothing provides: publishable
			// (it is how the Missing worklist's flow starts), but said here.
			// A key the live page already showed is not news.
			const auto already = section_image_keys(before);
			for(const auto& key: section_image_keys(pd->snap))
			{
				if(!already.contains(key) && !is_listed(loaded.document, key) &&
				   !ctx.tray.find_by_key(key).has_value())
				{
					preview.not_listed.push_back("Not in the image list yet: " + key +
					                             " — the section shows nothing until it is added.");
				}
			}
		}
		return preview;
	}
} // namespace admin
