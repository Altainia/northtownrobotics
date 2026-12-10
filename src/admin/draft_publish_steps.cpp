#include "draft_publish_steps.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/revocation.hpp"
#include "content/section_types.hpp"
#include "media/tray_listing.hpp"
#include "text.hpp"

namespace admin
{
	namespace
	{
		int current_year()
		{
			const auto local = std::chrono::current_zone()->to_local(std::chrono::system_clock::now());
			return static_cast<int>(std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(local)}.year());
		}

		// The place keys of `writes`, for a log line: never their words.
		std::string place_keys_text(const std::vector<place_write>& writes)
		{
			std::vector<std::string> keys;
			for(const auto& write: writes)
			{
				keys.push_back(media::to_string(write.key));
			}
			return text::join(keys, ", ");
		}

		// What an unwritten place step leaves on the live site, for the
		// places whose words it would have changed: an image whose place
		// held no words for it is not shown, one whose place held other
		// words still shows those. A place whose words are stored already
		// is no change, and named nowhere. "" when nothing shown changed;
		// else ", so …", to follow "…were not saved".
		std::string unsaved_words_effect(const render_context& ctx, const std::vector<place_write>& writes)
		{
			const auto               loaded = ctx.manifest.load();
			std::vector<std::string> not_shown;
			std::vector<std::string> previous;
			const auto               add = [](std::vector<std::string>& to, const std::string& key)
			{
				if(std::ranges::find(to, key) == to.end())
				{
					to.push_back(key);
				}
			};
			for(const auto& write: writes)
			{
				if(write.image_key.empty() || !write.words.described())
				{
					continue;
				}
				const auto stored =
				  loaded.parse_failed ? loaded.document.places.end()
				                      : std::ranges::find(loaded.document.places, write.key, &media::place_entry::key);
				const bool for_this_image = stored != loaded.document.places.end() &&
				                            stored->image_key == write.image_key && stored->words.described();
				if(!for_this_image)
				{
					add(not_shown, write.image_key);
				}
				else if(stored->words != write.words)
				{
					add(previous, write.image_key);
				}
			}
			const auto images = [](const std::vector<std::string>& keys)
			{ return (keys.size() == 1 ? "the image " : "the images ") + text::join_and(keys); };
			std::vector<std::string> parts;
			if(!not_shown.empty())
			{
				parts.push_back(images(not_shown) + (not_shown.size() == 1 ? " is" : " are") + " not shown yet");
			}
			if(!previous.empty())
			{
				parts.push_back(images(previous) +
				                (previous.size() == 1 ? " still shows its previous description"
				                                      : " still show their previous descriptions"));
			}
			return parts.empty() ? std::string{} : ", so " + text::join(parts, ", and ");
		}
	} // namespace

	bool image_list_holds(const media::manifest_document& doc, const std::string& key)
	{
		return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
	}

	media_plan plan_media(const render_context&           ctx,
	                      const draft_payload&            payload,
	                      const std::set<std::string>&    used_keys,
	                      const media::manifest_document& doc)
	{
		media_plan plan;

		// Every key the content will show once live: what the kind's content
		// shows, and the photos its album changes add.
		auto used = used_keys;
		for(const auto& change: payload.album_changes)
		{
			if(change.add)
			{
				used.insert(change.key);
			}
		}

		std::set<std::string> planned;
		for(const auto& p: payload.placements)
		{
			// A placement whose image the content no longer shows (the
			// field that named it names another key now) puts nothing on
			// the site.
			if(!used.contains(p.key) || planned.contains(p.key))
			{
				continue;
			}
			if(image_list_holds(doc, p.key))
			{
				// Listed already — a listed image placed here, or a tray
				// photo an earlier publish listed. Its words are the
				// place's, written by the place step.
				planned.insert(p.key);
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
			if(!p.words().described())
			{
				plan.refusal = "A photo from the tray that this draft places has no description, so nothing was "
				               "published. Describe it, or tick Decorative, first.";
				return plan;
			}
			planned.insert(p.key);
			plan.tray.push_back({*photo, p.words()});
		}

		// What the anti-goal forbids: published content naming a tray photo
		// that is not being listed (no placement described it), or an
		// album gaining a photo the image list does not hold.
		for(const auto& key: used)
		{
			if(planned.contains(key) || image_list_holds(doc, key))
			{
				continue;
			}
			if(ctx.tray.find_by_key(key).has_value())
			{
				plan.refusal = "This draft uses a photo from the tray that has no description yet, so nothing was "
				               "published. Describe it, or tick Decorative, then publish.";
				return plan;
			}
		}
		for(const auto& change: payload.album_changes)
		{
			if(change.add && !planned.contains(change.key) && !image_list_holds(doc, change.key))
			{
				plan.refusal = "This draft adds an image to the album '" + change.album +
				               "' that is not in the image list, so nothing was published.";
				return plan;
			}
		}
		return plan;
	}

	bool apply_place_writes(std::vector<media::place_entry>& places, const std::vector<place_write>& writes,
	                        std::vector<place_write>* previous)
	{
		bool changed = false;
		for(const auto& write: writes)
		{
			const auto entry = std::ranges::find(places, write.key, &media::place_entry::key);
			if(previous != nullptr)
			{
				previous->push_back(entry != places.end() ? place_write{write.key, entry->image_key, entry->words}
				                                          : place_write{write.key, {}, {}});
			}
			if(write.image_key.empty())
			{
				if(entry != places.end())
				{
					places.erase(entry);
					changed = true;
				}
				continue;
			}
			const media::place_entry wanted{.key = write.key, .image_key = write.image_key, .words = write.words};
			if(entry == places.end())
			{
				places.push_back(wanted);
				changed = true;
			}
			else if(*entry != wanted)
			{
				*entry  = wanted;
				changed = true;
			}
		}
		return changed;
	}

	std::string write_place_words(const render_context&           ctx,
	                              const std::vector<place_write>& writes,
	                              std::vector<place_write>*       previous)
	{
		if(writes.empty())
		{
			return {};
		}
		const auto held   = ctx.manifest.hold_writes();
		auto       loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return "The image list could not be read, so the images' descriptions were not saved.";
		}
		std::vector<place_write> before;
		// What is stored already is no change, and needs no save: an error
		// elsewhere in the list (a file gone) blocks only a real write.
		if(!apply_place_writes(loaded.document.places, writes, &before))
		{
			if(previous != nullptr)
			{
				*previous = std::move(before);
			}
			return {};
		}
		if(!loaded.errors.empty())
		{
			return "The image list has errors, so the images' descriptions were not saved.";
		}
		const auto saved = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(saved.unmigrated_on_disk)
		{
			return std::string{media::unmigrated_sentence};
		}
		if(!saved.ok)
		{
			return "The image list was not updated, so the images' descriptions were not saved.";
		}
		if(previous != nullptr)
		{
			*previous = std::move(before);
		}
		return {};
	}

	std::string remove_places(const render_context& ctx, const std::vector<media::place_key>& keys)
	{
		std::vector<place_write> writes;
		for(const auto& key: keys)
		{
			writes.push_back(place_write{.key = key, .image_key = {}, .words = {}});
		}
		if(const auto why = write_place_words(ctx, writes, nullptr); !why.empty())
		{
			// Place keys only: never the words, which are tier 2.
			std::cerr << "admin: the places of a deleted item were left in the image list ("
			          << place_keys_text(writes) << "): " << why << "\n";
			return std::string{places_left_sentence};
		}
		return {};
	}

	revert_places places_after_revert(const media::manifest_document&   doc,
	                                  const std::vector<long long>&     removed_section_ids,
	                                  const std::vector<section_entry>& restored_sections)
	{
		revert_places result;
		std::vector<const media::place_entry*> removed;
		for(const auto id: removed_section_ids)
		{
			const media::place_key key{.kind = media::place_kind::section, .id = id};
			result.writes.push_back(place_write{.key = key, .image_key = {}, .words = {}});
			const auto found = std::ranges::find(doc.places, key, &media::place_entry::key);
			if(found != doc.places.end())
			{
				removed.push_back(&*found);
			}
		}

		const auto is_image_section = [](const section_entry& s) {
			return content::section_asset_key_is_image(s.type) && !s.asset_key.empty();
		};
		for(const auto& section: restored_sections)
		{
			if(!is_image_section(section) || std::ranges::contains(removed_section_ids, section.id))
			{
				continue;
			}
			const auto& key      = section.asset_key;
			const auto  matches  = std::ranges::count_if(removed, [&key](const auto* p) { return p->image_key == key; });
			const auto  claimers = std::ranges::count_if(restored_sections, [&](const section_entry& other) {
                return is_image_section(other) && other.asset_key == key &&
                       !std::ranges::contains(removed_section_ids, other.id);
            });
			if(matches == 1 && claimers == 1)
			{
				const auto* from = *std::ranges::find_if(removed, [&key](const auto* p) { return p->image_key == key; });
				result.writes.push_back(place_write{
				  .key = {.kind = media::place_kind::section, .id = section.id}, .image_key = key, .words = from->words});
				continue;
			}
			if(image_list_holds(doc, key))
			{
				++result.undescribed;
			}
		}
		return result;
	}

	std::string move_places_after_revert(const render_context&             ctx,
	                                     const std::vector<long long>&     removed_section_ids,
	                                     const std::vector<section_entry>& restored_sections,
	                                     int&                              undescribed)
	{
		const auto held   = ctx.manifest.hold_writes();
		const auto loaded = ctx.manifest.load();
		const auto planned = places_after_revert(loaded.document, removed_section_ids, restored_sections);
		undescribed        = planned.undescribed;
		if(const auto why = write_place_words(ctx, planned.writes, nullptr); !why.empty())
		{
			// Nothing moved: every restored image section is without words.
			const auto unmoved = places_after_revert(media::manifest_document{.assets = loaded.document.assets},
			                                         removed_section_ids, restored_sections);
			undescribed = unmoved.undescribed;
			std::cerr << "admin: a page revert's places were not moved in the image list ("
			          << place_keys_text(planned.writes) << "): " << why << "\n";
			return std::string{places_moved_sentence};
		}
		return {};
	}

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
			if(!image_list_holds(loaded.document, change.key))
			{
				return "an image added to the album '" + change.album + "' is not in the image list";
			}
			if(std::ranges::any_of(items, same))
			{
				continue;
			}
			// The words written for the photo in this album, and the caption
			// written in the picker if the change carries none.
			auto               caption = change.caption;
			media::place_words words;
			const auto         placed = std::ranges::find_if(payload.placements, [&change](const placement& p)
			                                                 { return p.key == change.key && p.where == "album:" + change.album; });
			if(placed != payload.placements.end())
			{
				words = placed->words();
				if(caption.empty())
				{
					caption = placed->caption;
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
			entry.words     = words;
			items.push_back(std::move(entry));
		}
		const auto saved = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!saved.ok)
		{
			return "the image list refused the change";
		}
		return {};
	}

	std::optional<media_step> media_step::apply(const render_context& ctx, const media_plan& plan, std::string& why)
	{
		media_step step{ctx};
		for(const auto& listing: plan.tray)
		{
			const auto error = media::list_tray_photo(ctx.manifest, ctx.media_dir, ctx.tray, listing.photo);
			if(!error.empty())
			{
				step.undo();
				why = error;
				return std::nullopt;
			}
			step.m_listed.push_back(listing.photo);
		}
		return step;
	}

	void media_step::undo() const
	{
		for(auto it = m_listed.rbegin(); it != m_listed.rend(); ++it)
		{
			if(const auto error = media::unlist_tray_photo(m_ctx->manifest, m_ctx->media_dir, *it); !error.empty())
			{
				std::cerr << "admin: a publish could not put a photo back in the tray: " << error << "\n";
			}
		}
	}

	void media_step::commit() const
	{
		// The listed photos leave the tray now that content names them.
		for(const auto& photo: m_listed)
		{
			m_ctx->tray.remove(photo.id);
		}
	}

	publish_result run_publish(const render_context&   ctx,
	                           entity_kind             kind,
	                           long long               id,
	                           std::optional<int>      expected_version,
	                           const publish_hooks&    hooks,
	                           const publish_kind_ops& ops)
	{
		const auto refused = [](std::string why, publish_outcome outcome = publish_outcome::refused)
		{ return publish_result{.outcome = outcome, .message = std::move(why), .summary = {}}; };
		const auto what = std::string{to_string(kind)} + " " + std::to_string(id);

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
		const auto  source = ops.read(why);
		if(!source.has_value())
		{
			return refused(why);
		}
		// What the confirmation described is what gets published: a draft
		// saved again since it was asked is not published unseen.
		if(expected_version.has_value() && *expected_version == expect_no_draft && !source->from_live)
		{
			return refused(ops.words.draft_saved_since);
		}
		if(expected_version.has_value() && *expected_version != expect_no_draft &&
		   (source->from_live || *expected_version != source->draft.version))
		{
			return refused("Someone saved this draft again after you asked to publish it, so nothing was published. "
			               "Look it over, then publish again.");
		}
		if(auto refusal = ops.field_refusal(); !refusal.empty())
		{
			return refused(std::move(refusal));
		}
		const auto& payload = source->draft.payload;

		// Every place the draft shows an image is described, as Save draft
		// asks: a draft or working copy saved before that rule, naming an
		// image with no placement, is refused here rather than published
		// with a place drawn as nothing. An item published as it stands
		// writes no words, so it is not asked.
		// A place whose image is missing has nothing to describe.
		const auto image_places = !source->from_live && ops.image_places
		                            ? places_with_images(ctx, ops.image_places())
		                            : std::vector<image_place>{};
		// A place the draft holds no placement for keeps its live words
		// (the place step writes none for it), so words already live for
		// its image describe it: a draft saved before every place carried
		// words publishes when each of its places has them. Named, because
		// Publish is pressed with no field to mark.
		const auto described_by = with_live_words(ctx, payload.placements, image_places);
		for(const auto& place: image_places)
		{
			if(places_refusal(described_by, {place}))
			{
				return refused("Nothing was published: " +
				               (place.label.empty() ? "the image " + place.key : place.label + "'s image " + place.key) +
				               " has no description. " + std::string{undescribed_image});
			}
		}
		for(const auto& change: payload.album_changes)
		{
			const auto where = "album:" + change.album;
			if(change.add && !std::ranges::any_of(payload.placements, [&](const placement& p)
			                                      { return p.where == where && p.key == change.key &&
			                                               p.words().described(); }))
			{
				return refused("Nothing was published: the photo " + change.key + " added to the album " +
				               change.album + " has no description. " + std::string{undescribed_photo});
			}
		}

		// ── Step 1: media, first ──────────────────────────────────────────
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return refused("The image list (media/manifest.json) could not be read, so nothing was published.",
			               publish_outcome::media_failed);
		}
		// The words go to each place, which an image list from before
		// per-place words cannot hold until the site has restarted and
		// migrated it: refused now, before anything is written, rather than
		// after the content is live.
		if(!image_places.empty() && loaded.exists && !loaded.document.has_places_section)
		{
			return refused(std::string{media::unmigrated_sentence}, publish_outcome::media_failed);
		}
		// An image list with an error anywhere (a file gone) refuses every
		// save. Words this publish would change cannot be written once the
		// content is live, so it is refused now; words already stored need no
		// save and block nothing. A new section's place is always a change.
		if(!source->from_live && !loaded.errors.empty())
		{
			bool changes = std::ranges::any_of(image_places, [](const image_place& p) { return p.place.id <= 0; });
			if(!changes && ops.planned_places)
			{
				auto places = loaded.document.places;
				changes     = apply_place_writes(places, ops.planned_places(), nullptr);
			}
			if(changes)
			{
				return refused("The image list has errors, so the images' descriptions cannot be saved and nothing "
				               "was published. Fix the image list on the Media screen first.",
				               publish_outcome::media_failed);
			}
		}
		const auto plan = plan_media(ctx, payload, ops.used_keys(), loaded.document);
		if(!plan.refusal.empty())
		{
			return refused(plan.refusal);
		}
		std::string media_error;
		const auto  media = media_step::apply(ctx, plan, media_error);
		if(!media.has_value())
		{
			return refused(media_error, publish_outcome::media_failed);
		}

		// ── Step 2: content ───────────────────────────────────────────────
		// Read inside the History step's try: a kind's history() that throws
		// is a History failure, and undoes the media step like one.
		publish_history history;
		const auto      content_failed = [&]
		{
			media->undo();
			return refused(source->from_live ? ops.words.content_failed_from_live : ops.words.content_failed,
			               publish_outcome::content_failed);
		};

		// What the item was, recorded FIRST, as admin::revert_to does: History
		// is the only undo for a publish, so a publish it cannot record does
		// not happen. revision_db is a separate connection, and recording
		// inside the content scope would wait on the lock that scope holds.
		// Should the content write then fail, this entry is a truthful no-op
		// (its snapshot is still the live state).
		try
		{
			history = ops.history();
			if(hooks.before_record)
			{
				hooks.before_record();
			}
			ctx.revisions.record(kind, id, history.before_json, ctx.session.user_id, history.summary);
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: publishing " << what << " could not record its history: " << e.what() << "\n";
			return content_failed();
		}

		try
		{
			ops.write_content(hooks);
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: publishing " << what << " failed and was rolled back: " << e.what() << "\n";
			return content_failed();
		}
		// The content is live: every working copy begun before is stale
		// (working-copy spec). After the commit, in the draft domain; a raise
		// that fails is logged and the publish stands.
		ctx.drafts.raise_after_live_write(kind, id);

		media->commit();

		// What the content's change obliges elsewhere, once it is live and
		// before the album step: a robot draft's album changes name its new
		// slug, so its album moves there first. Never thrown past: the
		// content is live, so a failure here is a sentence, not an outcome.
		std::string note;
		if(ops.after_content)
		{
			try
			{
				note = ops.after_content();
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: the follow-up step of publishing " << what << " failed: " << e.what() << "\n";
				note = ops.words.after_content_failed;
			}
			catch(...)
			{
				std::cerr << "admin: the follow-up step of publishing " << what << " failed\n";
				note = ops.words.after_content_failed;
			}
		}
		const auto with_note = [&note](std::string message)
		{ return note.empty() ? message : message + " " + note; };

		// ── The places' words, once the content is live ───────────────────
		// After the content step, so a new section's place is the id the
		// content write gave it.
		std::string            places_error;
		std::vector<placement> live_placements = payload.placements;
		std::vector<place_write> place_writes;
		if(!source->from_live && ops.places)
		{
			try
			{
				auto step       = ops.places();
				live_placements = std::move(step.placements);
				place_writes    = std::move(step.writes);
				if(hooks.before_places)
				{
					hooks.before_places();
				}
				places_error = write_place_words(ctx, place_writes, nullptr);
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: the place step of publishing " << what << " failed: " << e.what() << "\n";
				places_error = "Something went wrong saving the images' descriptions.";
			}
		}

		// ── Step 3: album changes, last ───────────────────────────────────
		std::string album_error;
		if(!payload.album_changes.empty())
		{
			try
			{
				if(hooks.before_albums)
				{
					hooks.before_albums();
				}
				album_error = apply_album_changes(ctx, payload);
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: the album step of publishing " << what << " failed: " << e.what() << "\n";
				album_error = "something went wrong saving the image list";
			}
		}

		if(!places_error.empty() || !album_error.empty())
		{
			// The content is live; the draft keeps what is left and nothing
			// else (its placements, naming each place as the live item now
			// does, and the album changes when those failed), so Publish
			// again does exactly what is left.
			const bool  albums_left = !album_error.empty();
			std::string kept;
			if(source->from_live)
			{
				kept = ".";
			}
			else
			{
				kept = albums_left ? ". The draft now holds only the gallery change; publish it again."
				                   : " The draft now holds only the descriptions; publish it again.";
				draft_payload rest;
				rest.snapshot_json = ops.live_json();
				rest.placements    = live_placements;
				if(albums_left)
				{
					rest.album_changes = payload.album_changes;
				}
				switch(ctx.drafts.save(kind, id, rest, source->draft.version, ctx.session.user_id,
				                       ctx.revisions.latest_revision_id(kind, id).value_or(0)))
				{
				case draft_save::saved:
					break;
				case draft_save::stale:
					kept = albums_left ? ". Someone saved the draft again while it was publishing, so their newer draft "
					                     "is still here and the gallery change is not in it: add it again."
					                   : " Someone saved the draft again while it was publishing, so their newer draft "
					                     "is still here: describe the images there, then publish it.";
					break;
				// This save names no tray photo to check: never photo_gone.
				case draft_save::failed:
				case draft_save::photo_gone:
					kept = albums_left ? ". The gallery change could not be kept in the draft either: add it again."
					                   : " The descriptions could not be kept in a draft either: describe the images "
					                     "again.";
					break;
				}
			}
			if(albums_left)
			{
				auto message = ops.words.albums_failed_lead + album_error + kept;
				if(!places_error.empty())
				{
					message += " " + places_error;
				}
				return {.outcome = publish_outcome::albums_failed, .message = with_note(message), .summary = history.summary};
			}
			return {.outcome = publish_outcome::places_failed,
			        .message = with_note("Published, but the images' descriptions were not saved" +
			                             unsaved_words_effect(ctx, place_writes) + ". " + places_error + kept),
			        .summary = history.summary};
		}

		if(hooks.before_discard)
		{
			hooks.before_discard();
		}
		// Only the draft that was published: one saved again while this ran
		// (after the version check, during the file moves and saves) is newer
		// work, and stays.
		if(!source->from_live && !ctx.drafts.discard(kind, id, source->draft.version) &&
		   ctx.drafts.find(kind, id).has_value())
		{
			return {.outcome = publish_outcome::published,
			        .message = with_note("Published. Someone saved the draft again while it was publishing; their "
			                             "newer draft is still here."),
			        .summary = history.summary};
		}
		return {.outcome = publish_outcome::published, .message = with_note(ops.words.published), .summary = history.summary};
	}
	bool run_unpublish(const render_context& ctx, entity_kind kind, long long id, const unpublish_kind_ops& ops)
	{
		if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		if(!publish_refusal(ctx.session, "unpublished").empty())
		{
			return false;
		}
		const auto target = ops.read();
		if(!target.has_value() || !target->live)
		{
			return false;
		}
		// The row first, then History: the reverse of a publish's order, and
		// on purpose (Part A's unpublish_page did the same). Taking a row off
		// the site is the urgent half and must not wait on, or be undone by,
		// a History write; a History failure after it is logged and the row
		// stays off, which is_off_now() then reports.
		bool raised = false;
		try
		{
			if(!ops.take_off())
			{
				return false;
			}
			// Off the site: every working copy begun before is stale. Before
			// History, so a History failure cannot skip it; never throws.
			ctx.drafts.raise_after_live_write(kind, id);
			raised = true;
			ctx.revisions.record(kind, id, target->before_json, ctx.session.user_id, target->summary);
		}
		catch(const std::exception& e)
		{
			// The write, or the history entry after it: what is true is what
			// the row says now.
			std::cerr << "admin: unpublishing " << to_string(kind) << " " << id << " failed: " << e.what() << "\n";
			const bool off = ops.is_off_now();
			if(off && !raised)
			{
				ctx.drafts.raise_after_live_write(kind, id);
			}
			return off;
		}
		return true;
	}
} // namespace admin
