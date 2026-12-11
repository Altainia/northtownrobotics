#include "media_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFileUpload.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <iostream>
#include <iterator>
#include <ranges>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "admin/revocation.hpp"
#include "admin/admin_shell.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_worklist.hpp"
#include "admin/placed_image_field.hpp"
#include "admin/upload_form.hpp"
#include "media/image_shrink.hpp"
#include "media/media_store.hpp"
#include "media/small_copy.hpp"
#include "media/upload_guard.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	namespace
	{
		// What upload_key_refusal and accept_upload say about a key.
		constexpr std::string_view blank_key_message =
		  "Give the image a key — a short name like robot.tim.hero that the page content refers to.";
		constexpr std::string_view unusable_key_message =
		  "That key does not produce a usable filename — it needs at least one letter or digit in it.";
		constexpr std::string_view key_refused_message =
		  "That key is already an image — choose it on the Choose tab, or use a different key.";

		// Both of the "the file cannot be parsed at all" refusals — a reload
		// at the top of a mutation, and save()'s unreadable_on_disk — are the
		// same failure caught at two different moments, and both need the
		// same guidance: a reload will not fix this, the file itself needs a
		// hand repair. A coach seeing two different messages for the same
		// underlying problem would reasonably infer two different remedies.
		std::string hand_repair_message(const std::vector<std::string>& detail)
		{
			const auto joined = text::join(detail, " ");
			return "The manifest file on disk cannot be parsed at all, so nothing was saved. A reload will not "
			       "help — the file itself needs a hand repair before anything here can save again." +
			       (joined.empty() ? std::string{} : " " + joined);
		}

		// Three distinct refusals, three distinct next steps — collapsing
		// them into one string would leave a coach guessing which one
		// applies.
		std::string save_refusal_message(const media::save_result& result)
		{
			if(result.unreadable_on_disk)
			{
				return hand_repair_message(result.errors);
			}
			if(result.changed_on_disk)
			{
				return "The manifest changed on disk since this screen loaded it — someone edited it by hand, "
				       "or in another window. Nothing was saved. Reload this screen to see the current file "
				       "and make the change again.";
			}
			return "The change was refused: " + text::join(result.errors, " ");
		}

		constexpr std::string_view rescan_incomplete_message =
		  "Saved, but the site's own copy could not be refreshed, so it may not appear there until the server "
		  "is restarted.";

	} // namespace

	void strip_deleted_key(const render_context& ctx, const std::string& key)
	{
		if(!ctx.drafts.strip_key_from_unsaved(key))
		{
			std::cerr << "media: a deleted image's key could not be taken out of unsaved copies\n";
		}
		if(!ctx.drafts.strip_key_from_drafts(key))
		{
			std::cerr << "media: a deleted image's key could not be taken out of drafts\n";
		}
	}

	asset_deletion delete_asset_entry(const render_context& ctx, const std::string& key)
	{
		asset_deletion outcome;

		// From the load to the save: see manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		auto       loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			outcome.error = hand_repair_message(loaded.errors);
			return outcome;
		}

		// A draft names it: publishing that draft would show nothing
		// where the image was (drafts spec §3, every worklist counts
		// drafts), so the image stays until the draft lets go of it.
		// Someone's working copy holds it the same way, but only its owner
		// can let go, so the refusal says so without naming them.
		const auto draft_refs = collect_draft_references(ctx);
		const bool copies     = copies_use(draft_refs, key);
		if(const auto drafts = drafts_using(draft_refs, key); !drafts.empty())
		{
			outcome.error = "That image is used by " + std::string{drafts.size() == 1 ? "a draft" : "drafts"} + " (" +
			                text::join(drafts, "; ") +
			                "), so it was not deleted. Take it out of the draft, or publish or discard the draft, "
			                "first." +
			                (copies ? " " + std::string{copies_use_sentence} : std::string{});
			return outcome;
		}
		if(copies)
		{
			outcome.error = "That image was not deleted. " + std::string{copies_use_sentence};
			return outcome;
		}

		// Counted before detach_asset removes them, for the confirmation.
		outcome.gallery_entries = static_cast<int>(std::ranges::count_if(
		  loaded.document.media_items, [&key](const media_item_entry& item) { return item.asset_key == key; }));
		const auto named_path   = detach_asset(loaded.document, key);

		// A delete is idempotent even if the asset was already gone by the
		// time this reload ran: detach_asset above is a no-op, and the save
		// still runs so the confirmation reports what is really on disk.
		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!result.ok)
		{
			outcome.error = save_refusal_message(result);
			return outcome;
		}
		outcome.saved = true;
		if(result.rescan_incomplete)
		{
			outcome.error = std::string{rescan_incomplete_message};
		}
		// Nothing uses it (refused above), but a draft or copy that removed it
		// from an album keeps its words in that album's base for an Undo:
		// they go with the image, so they never come back, nor reach a new
		// photo later given its key.
		strip_deleted_key(ctx, key);

		if(!named_path.has_value())
		{
			return outcome;
		}

		// THE MANIFEST FIRST, the file second. A failed delete here
		// leaves a file nothing names, which the dashboard lists — never
		// an entry naming nothing, which fails validation and disables
		// every takedown. For the same reason a file a remaining entry
		// still names is kept.
		outcome.file = remove_unnamed_file(ctx, loaded.document, *named_path, key);
		if(outcome.file == file_fate::failed)
		{
			const auto failure = std::string{"The image was removed from the image list, but its file could "
			                                 "not be deleted. It is listed on the dashboard as an image file "
			                                 "that is not in the image list, and can be deleted from there."};
			outcome.error      = outcome.error.empty() ? failure : outcome.error + " " + failure;
		}
		return outcome;
	}

	namespace
	{
		// accept_upload's rules, in its order, for any bytes about to be
		// listed — an upload's, or an unlisted file's being adopted — so the
		// two cannot drift. Every check runs before anything is written.
		struct checked_upload
		{
			std::string         error; // empty when the bytes may be listed
			std::string         key;   // trimmed
			media::image_kind   kind{};
			media::strip_result stripped;
			// The stored image's pixel size (0 for an SVG): recorded on the
			// entry, for the <img> that draws it.
			int width{0};
			int height{0};
		};

		// The size and type rules alone: what decides whether a file could
		// EVER be listed, whatever key it is given.
		//
		// `limit` is what may be received: max_received_bytes for an upload,
		// which is then resized and held to max_upload_bytes once stored, and
		// max_upload_bytes for a file already on disk.
		std::string content_refusal(std::uintmax_t size, std::string_view head,
		                            std::uintmax_t limit = media::max_upload_bytes)
		{
			if(size > limit)
			{
				return limit == media::max_upload_bytes ? "That file is larger than 8 MB. Nothing was uploaded."
				                                        : "That file is larger than 40 MB. Nothing was uploaded.";
			}
			if(!media::sniff(head).has_value())
			{
				return "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — the "
				       "contents do.";
			}
			return {};
		}

		checked_upload check_upload(const std::string& asset_key, const std::string& file_bytes)
		{
			checked_upload out;
			out.key = trim(asset_key);
			if(out.key.empty())
			{
				out.error = std::string{blank_key_message};
				return out;
			}

			// No alt text: an image carries none, each place it is shown has
			// its own. The rules (size, type, strip, resize) are
			// media::prepare_upload's, shared with the photo tray.
			auto prepared = media::prepare_upload(file_bytes);
			if(!prepared.error.empty())
			{
				out.error = prepared.error;
				return out;
			}
			out.kind           = prepared.kind;
			out.width          = prepared.width;
			out.height         = prepared.height;
			out.stripped.bytes = std::move(prepared.bytes);
			out.stripped.notes = std::move(prepared.notes);
			return out;
		}

	} // namespace

	namespace
	{
		// A key the tray holds is a drafter's photo waiting for a publish
		// (drafts spec §3-4). Listed under it by someone else, the publish
		// would take the drafter's placement for a re-description of that
		// image, and drafters would see an image that is not theirs.
		constexpr std::string_view tray_key_message = "That key belongs to a photo in the tray. Choose another key.";
	} // namespace

	// An asset's key as an element id (letters, digits, '_' and '-'). Keys
	// may hold '.', and the one-to-one rule keeps two keys from sharing an
	// id: every other character, and '_' itself, becomes '_' and its two
	// hex digits.
	std::string asset_id_part(const std::string& key)
	{
		static constexpr char hex[] = "0123456789abcdef";
		std::string           out;
		for(const unsigned char c: key)
		{
			if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')
			{
				out += static_cast<char>(c);
			}
			else
			{
				out += '_';
				out += hex[c >> 4];
				out += hex[c & 15];
			}
		}
		return out;
	}

	std::string upload_key_refusal(const render_context& ctx, const std::string& asset_key,
	                               const existing_key on_existing)
	{
		const std::string key{trim(asset_key)};
		if(key.empty())
		{
			return std::string{blank_key_message};
		}
		if(ctx.tray.find_by_key(key).has_value())
		{
			return std::string{tray_key_message};
		}
		// The type is not known yet; the slug, which is what can be empty,
		// is the same for every type.
		if(!media::filename_for(key, media::image_kind::png).has_value())
		{
			return std::string{unusable_key_message};
		}
		if(on_existing == existing_key::refuse)
		{
			const auto loaded = ctx.manifest.load();
			if(std::ranges::any_of(loaded.document.assets, [&key](const asset_entry& a) { return a.key == key; }))
			{
				return std::string{key_refused_message};
			}
		}
		return {};
	}

	// accept_upload, with the strip's notes handed back through `notes`
	// whatever the outcome; accept_upload passes them on only on success.
	static std::string store_upload(const render_context& ctx, const std::string& asset_key,
	                                const std::string& file_bytes, existing_key on_existing,
	                                std::vector<std::string>& notes)
	{
		auto checked = check_upload(asset_key, file_bytes);
		if(!checked.error.empty())
		{
			return checked.error;
		}
		notes = checked.stripped.notes;
		if(ctx.tray.find_by_key(checked.key).has_value())
		{
			return std::string{tray_key_message};
		}
		const auto& key      = checked.key;
		const auto& stripped = checked.stripped;

		const auto filename = media::filename_for(key, checked.kind);
		if(!filename.has_value())
		{
			// The key slugifies to nothing — empty or entirely punctuation.
			// filename_for refuses rather than hand back a bare ".png", which
			// would be a hidden file with no name on disk.
			return std::string{unusable_key_message};
		}
		// Where the file waits until its entry exists, and where it ends up.
		// Both are checked for a collision: a different key's unfinished
		// upload owns its pending/ name exactly as a finished one owns img/.
		const auto staged_relative    = std::string{media::pending_dirname} + "/" + *filename;
		const auto published_relative = std::string{"img/"} + *filename;
		const auto collision          = [&](const media::manifest_document& document) -> std::string {
      for(const auto& asset: document.assets)
      {
        if(asset.key != key && (asset.path == published_relative || asset.path == staged_relative))
        {
          return "The filename generated for \"" + key + "\" (" + published_relative + ") is already used by \"" +
                 asset.key + "\". Choose a different key.";
        }
      }
      return {};
		};
		// A file already on disk under either name that NO entry names: an
		// unlisted file (provisioned by hand, or waiting under Unlisted to be
		// adopted) or a stray staged one. Publishing renames over img/<file>
		// and staging over pending/<file>, and an unlisted file is in no
		// manifest backup, so this upload would destroy it with no undo — the
		// case adopt_unlisted_file already refuses. A file an entry names is
		// collision()'s business (another key) or this key's own to replace.
		// `include_staged` is false once this upload has staged its own file.
		const auto unlisted_in_the_way = [&](const media::manifest_document& document,
		                                     bool                            include_staged) -> std::string {
			std::vector<std::string> names{published_relative};
			if(include_staged)
			{
				names.push_back(staged_relative);
			}
			for(const auto& relative: names)
			{
				std::error_code ec;
				const bool      on_disk =
				  std::filesystem::exists(std::filesystem::symlink_status(ctx.media_dir / relative, ec));
				if(on_disk && !media::entry_naming(document, ctx.media_dir, relative).has_value())
				{
					return "A file called " + relative +
					       " is already in the image directory, and no image uses it. Review it under Unlisted "
					       "first, or choose a different key. Nothing was uploaded.";
				}
			}
			return {};
		};
		// The picker's Add tab adds; it never replaces (existing_key above).
		const auto key_refused = [&](const media::manifest_document& document) {
			return on_existing == existing_key::refuse &&
			       std::ranges::any_of(document.assets, [&key](const asset_entry& a) { return a.key == key; });
		};

		{
			// A collision check against a FRESH load, before anything is
			// written. filename_for documents but cannot itself detect this:
			// two different asset keys can slugify to the same filename
			// ("robot.tim.hero" and "robot!tim@hero" both give
			// "robot-tim-hero.png"). Without this check, the second upload
			// would silently overwrite the first's file on disk, and the
			// first manifest entry would then render someone else's
			// photograph — on a site whose images are of students.
			const auto collision_check = ctx.manifest.load();
			if(!collision_check.errors.empty())
			{
				return "The media manifest could not be read, so the image was not added: " +
				       collision_check.errors.front();
			}
			if(auto refusal = collision(collision_check.document); !refusal.empty())
			{
				return refusal;
			}
			if(auto refusal = unlisted_in_the_way(collision_check.document, true); !refusal.empty())
			{
				return refusal;
			}
			if(key_refused(collision_check.document))
			{
				return std::string{key_refused_message};
			}
		}

		const auto staged = ctx.media_dir / staged_relative;

		// A failure before the entry is saved removes the staged file — unless
		// an entry names it after all, which only a concurrent upload of the
		// same key can have done, and whose entry would then name nothing.
		const auto discard_staged = [&] {
			const auto now = ctx.manifest.load();
			if(!now.errors.empty() ||
			   media::path_named_by_other_entry(now.document, ctx.media_dir, staged_relative, std::string{}))
			{
				return;
			}
			std::error_code ignored;
			std::filesystem::remove(staged, ignored);
		};

		// Held from before the file is staged, through the save and the finish
		// below (see manifest_writer::hold_writes). Staging outside it let two
		// uploads under keys that slugify alike both pass the first check and
		// rename over each other's pending/<file>, so one published the
		// other's photo under its own key. Under it, the second waits for the
		// first to finish, then finds its entry in the check below and is
		// refused, its own staged file discarded.
		const auto held = ctx.manifest.hold_writes();

		std::error_code ec;
		std::filesystem::create_directories(staged.parent_path(), ec);
		if(ec)
		{
			return "Could not create the upload staging directory. Nothing was uploaded.";
		}

		{
			// STEP 1: THE FILE FIRST, in pending/, which nothing serves. A
			// manifest entry naming a file that does not exist fails
			// validation for the WHOLE document, which disables
			// reconciliation for every category — a broken manifest is a
			// silently disabled takedown. And img/ is served straight from
			// disk, so the file must not appear there until an entry names
			// it: see media_store.hpp for the five steps.
			//
			// Written to a temporary and RENAMED over pending/<file>, never
			// opened in place. Step 3 may publish by hard link, so an upload
			// left unfinished after it has pending/<file> and img/<file>
			// sharing one inode: truncating pending/<file> would rewrite the
			// public image ahead of its entry, and a failed write would leave
			// it half-written. A rename replaces the name and leaves that
			// inode alone.
			auto temporary = staged;
			temporary += ".uploading";
			const auto write_failed = [&] {
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return std::string{"Could not write the image file. Nothing was uploaded."};
			};
			{
				std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
				if(!out)
				{
					return write_failed();
				}
				out.write(stripped.bytes.data(), static_cast<std::streamsize>(stripped.bytes.size()));
				out.close();
				if(!out)
				{
					return write_failed();
				}
			}
			std::filesystem::rename(temporary, staged, ec);
			if(ec)
			{
				return write_failed();
			}
		}

		// Loaded FRESH, here, rather than reusing collision_check above: the
		// document handed to save() below must be the whole document as it
		// exists right now, staff and alumni and every other asset included
		// — media_editor_screen::apply() follows the same reload-immediately-
		// before-mutating shape for the same reason. Building a document from
		// only what this function itself knows about would silently delete
		// every person on the site. The writes are held (above).
		auto loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			discard_staged();
			return "The media manifest could not be read, so the image was not added: " + loaded.errors.front();
		}

		auto& assets = loaded.document.assets;

		// The collision check runs again, here, against THIS freshly
		// reloaded document — the earlier check above ran against a
		// separate, earlier load(), so two sessions uploading different
		// keys that both slugify to the same filename could otherwise both
		// pass the first check. With the writes held since before staging,
		// this pass sees every upload that finished first.
		if(auto refusal = collision(loaded.document); !refusal.empty())
		{
			discard_staged();
			return refusal;
		}
		// img/ only: pending/<file> is now this upload's own staged file.
		if(auto refusal = unlisted_in_the_way(loaded.document, false); !refusal.empty())
		{
			discard_staged();
			return refusal;
		}
		if(key_refused(loaded.document))
		{
			discard_staged();
			return std::string{key_refused_message};
		}

		// Replace an existing entry with the same key rather than adding a
		// second: two assets with one key is a state validate_manifest
		// accepts and media_db::upsert_asset then resolves arbitrarily.
		const auto existing = std::ranges::find_if(assets, [&key](const asset_entry& e) { return e.key == key; });

		asset_entry entry;
		entry.key    = key;
		entry.path   = staged_relative;
		entry.width  = checked.width;
		entry.height = checked.height;
		// The file a re-upload replaces. When its name is the new one's, the
		// publish step renames over it; when it is not, it is deleted below,
		// once the new entry is finished.
		std::optional<std::string> replaced_path;
		if(existing != assets.end())
		{
			if(existing->path != published_relative && existing->path != staged_relative)
			{
				replaced_path = existing->path;
			}
			*existing = entry;
		}
		else
		{
			assets.push_back(entry);
		}

		// STEP 2: the entry, naming pending/. Valid, because the file exists;
		// listed but not yet reachable. No rescan: the flip below rescans, and
		// until then the database keeps the list as it was (a replaced image
		// still served from its old file, as before this upload).
		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text, media::rescan_after::skip);
		if(!result.ok)
		{
			discard_staged();
			std::string joined = "The manifest was not updated, so the image was not added. ";
			for(const auto& error: result.errors)
			{
				joined += error + " ";
			}
			return joined;
		}

		// STEPS 3 to 5: publish to img/, flip the entry, remove the staged
		// copy — the same routine startup runs on an upload this one never
		// got to finish.
		//
		// No separate rescan_incomplete check for step 2's save: the flip in
		// step 4 rescans again, and finish_pending_upload returns "" only
		// when that later rescan completed, so the site matches now.
		const auto unfinished = media::finish_pending_upload(ctx.manifest, ctx.media_dir, key);
		const auto now        = ctx.manifest.load();
		if(!unfinished.empty())
		{
			// Past the flip (step 5 or the rescan failed), the message stands
			// on its own. Before it, this is not a refusal either: the entry
			// exists and names the staged file, which is a valid manifest, and
			// the upload is finished at the next start. The replaced file is
			// kept until then, because the new one is not on the site yet.
			const auto it =
			  std::ranges::find_if(now.document.assets, [&key](const asset_entry& e) { return e.key == key; });
			if(!now.errors.empty() || it == now.document.assets.end() || media::is_pending_path(it->path))
			{
				return "The image was added to the image list, but is not on the site yet. " + unfinished +
				       " It will be finished when the site next starts.";
			}
		}

		if(replaced_path.has_value())
		{
			// The previous file, under its old name: only now that the new
			// entry is finished, and only if no entry names it any more —
			// delete's order and delete's rule. Left behind, it would sit in
			// img/ unlisted and public at its old address.
			std::string replaced_error;
			if(!now.errors.empty())
			{
				replaced_error = "The new image is on the site, but its previous file was kept under its old name, "
				                 "because the image list could not be read to check that nothing else uses it.";
			}
			else if(remove_unnamed_file(ctx, now.document, *replaced_path, std::string{}) == file_fate::failed)
			{
				replaced_error = "The new image is on the site, but its previous file, under its old name, could not "
				                 "be deleted. It is listed on the dashboard as an image file that is not in the image "
				                 "list, and can be deleted from there.";
			}
			if(!replaced_error.empty())
			{
				return unfinished.empty() ? replaced_error : unfinished + " " + replaced_error;
			}
		}
		return unfinished;
	}

	std::string accept_upload(const render_context& ctx, const std::string& asset_key, const std::string& file_bytes,
	                          existing_key on_existing, std::vector<std::string>* notes_out)
	{
		std::vector<std::string> notes;
		auto                     error = store_upload(ctx, asset_key, file_bytes, on_existing, notes);
		if(error.empty() && notes_out != nullptr)
		{
			*notes_out = std::move(notes);
		}
		return error;
	}

	std::string delete_asset_and_file(const render_context& ctx, const std::string& key)
	{
		return delete_asset_entry(ctx, key).error;
	}

	std::optional<std::string> detach_asset(media::manifest_document& doc, const std::string& key)
	{
		auto&      assets = doc.assets;
		const auto entry  = std::ranges::find_if(assets, [&key](const asset_entry& a) { return a.key == key; });
		std::optional<std::string> named_path;
		if(entry != assets.end())
		{
			named_path = entry->path;
		}
		std::erase_if(assets, [&key](const asset_entry& a) { return a.key == key; });

		// A media item pointing at a deleted asset is the one shape
		// validate_manifest accepts and media_db::load_album then renders as
		// a gap — so the item goes with the asset, not left dangling.
		std::erase_if(doc.media_items, [&key](const media_item_entry& item) { return item.asset_key == key; });
		// Every place's words written for this image go with it, in the same
		// save: they can never draw again (words draw only for their own
		// image), and a person's photo taken down must not leave its
		// description ("Coach Smith with the team") behind.
		std::erase_if(doc.places, [&key](const media::place_entry& p) { return p.image_key == key; });
		return named_path;
	}

	file_fate remove_unnamed_file(const render_context& ctx, const media::manifest_document& doc,
	                              const std::string& relative_path, const std::string& except_key)
	{
		if(media::path_named_by_other_entry(doc, ctx.media_dir, relative_path, except_key))
		{
			return file_fate::shared;
		}

		const auto      file = media::store_file(ctx.media_dir, relative_path);
		std::error_code ec;
		if(file.has_value())
		{
			std::filesystem::remove(*file, ec);
		}
		// Its smaller copy goes with it, never left to be served alone.
		if(file.has_value() && !ec)
		{
			media::remove_small_copy(ctx.media_dir, relative_path, doc, except_key);
		}
		if(file.has_value() && !ec && media::is_pending_path(relative_path))
		{
			const auto published_relative = "img/" + relative_path.substr(media::pending_dirname.size() + 1);
			if(!media::path_named_by_other_entry(doc, ctx.media_dir, published_relative, except_key))
			{
				std::filesystem::remove(ctx.media_dir / published_relative, ec);
				if(!ec)
				{
					media::remove_small_copy(ctx.media_dir, published_relative, doc, except_key);
				}
			}
		}
		return !file.has_value() || ec ? file_fate::failed : file_fate::deleted;
	}
	namespace
	{
		constexpr std::string_view unlisted_gone_message =
		  "That file is no longer there — someone else deleted or moved it since this page loaded. Nothing was "
		  "changed.";

		// What a review action needs to know about an unlisted file before it
		// touches it, from a fresh read of the manifest and the disk.
		struct unlisted_target
		{
			// Empty when the file may be acted on.
			std::string error;
			// Set alongside `error` when the row has been resolved by someone
			// else: the file is gone, or an entry names it now.
			bool gone{false};
			// The NAME the row shows, under media_dir — never its canonical
			// target — so a delete removes a symlink, not what it points at.
			std::filesystem::path  file;
			media::loaded_manifest loaded;
		};

		unlisted_target locate_unlisted(const render_context& ctx, const std::string& relative_path)
		{
			unlisted_target out;
			out.loaded = ctx.manifest.load();
			if(out.loaded.parse_failed)
			{
				out.error = "The image list (media/manifest.json) could not be read, so whether this file is in it "
				            "cannot be told. Nothing was changed.";
				return out;
			}

			// The one lexical rule first, then containment after every
			// symlink is resolved, against the directory the path names.
			if(!media::is_store_relative_path(relative_path))
			{
				out.error = "That file is not under img/ or pending/, so it cannot be changed from here. Nothing was "
				            "changed.";
				return out;
			}
			const std::string_view top      = relative_path.starts_with("img/") ? "img" : media::pending_dirname;
			const auto             lexical  = ctx.media_dir / relative_path;
			const auto             resolved = media::resolve_within(ctx.media_dir, top, relative_path);
			std::error_code        ec;
			if(!resolved.has_value())
			{
				const bool there = std::filesystem::exists(std::filesystem::symlink_status(lexical, ec));
				out.gone         = !there;
				out.error        = there ? "That file leads outside img/ and pending/ (it is a link to somewhere "
				                           "else), so it cannot be changed from here. Nothing was changed."
				                         : std::string{unlisted_gone_message};
				return out;
			}
			if(!std::filesystem::is_regular_file(*resolved, ec) || ec)
			{
				out.gone  = true;
				out.error = std::string{unlisted_gone_message};
				return out;
			}

			// Listed NOW, by spelling or as the same file.
			if(const auto key = media::entry_naming(out.loaded.document, ctx.media_dir, relative_path); key.has_value())
			{
				out.gone  = true;
				out.error = "That file is now in the image list, as \"" + *key +
				            "\" — someone else added it since this page loaded. Nothing was changed.";
				return out;
			}
			out.file = lexical;
			return out;
		}

		// A temporary an upload writes and renames (media_store.hpp's steps
		// 1 and 3), or one adopt_unlisted_file rewrites a file through: one
		// that is still there is either in flight or left by a crash. Either
		// way it is no image of anyone's choosing to list — adopted, it would
		// publish as img/<file>.adopting.
		bool is_upload_temporary(const std::string& relative_path)
		{
			return media::is_pending_path(relative_path) &&
			       (relative_path.ends_with(".uploading") || relative_path.ends_with(".publishing") ||
			        relative_path.ends_with(".adopting") || relative_path.ends_with(".copying"));
		}

		// check_adoption's rules, for a file locate_unlisted has accepted.
		std::string content_refusal_of(const std::string& relative_path, const std::filesystem::path& file)
		{
			if(is_upload_temporary(relative_path))
			{
				return "This is a temporary file an upload writes while it is in progress, or one a failed upload "
				       "left behind. It can only be deleted.";
			}
			// Under pending/ too: adopted, the file is published to img/ under
			// the same name, where it would be shaped like a copy.
			const auto in_img = media::is_pending_path(relative_path)
			                      ? "img/" + relative_path.substr(relative_path.find('/') + 1)
			                      : relative_path;
			if(media::original_of_small_copy(in_img).has_value())
			{
				return "This file is a smaller copy the site makes itself and cannot be added as an image.";
			}
			std::error_code ec;
			const auto      size = std::filesystem::file_size(file, ec);
			std::ifstream   in{file, std::ios::binary};
			if(ec || !in)
			{
				return "That file could not be read, so it cannot be added to the image list.";
			}
			std::string head(media::sniff_prefix_bytes, '\0');
			in.read(head.data(), static_cast<std::streamsize>(head.size()));
			head.resize(static_cast<std::size_t>(in.gcount()));
			return content_refusal(size, head);
		}

		std::optional<std::string> read_whole(const std::filesystem::path& file)
		{
			std::ifstream in{file, std::ios::binary};
			if(!in)
			{
				return std::nullopt;
			}
			std::string bytes{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
			if(in.bad())
			{
				return std::nullopt;
			}
			return bytes;
		}

		bool key_is_listed(const media::manifest_document& doc, const std::string& key)
		{
			return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
		}

		std::string key_taken_message(const std::string& key)
		{
			return "The image list already has an image called \"" + key +
			       "\". Choose a different key, or remove that image first.";
		}
	} // namespace

	std::string delete_unlisted_file(const render_context& ctx, const std::string& relative_path)
	{
		// Held from the check to the remove, so what was checked unlisted is
		// what is deleted: an adopt (or an upload, or any CMS save) that
		// lists this file waits for the remove, or lands first and is seen
		// by the check. Without it, an adopt landing in between leaves an
		// entry naming a file this has just removed. See
		// manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return target.error;
		}
		std::error_code ec;
		std::filesystem::remove(target.file, ec);
		if(ec)
		{
			return "That file could not be deleted. It is still on the server.";
		}
		// An image's smaller copy is not a row of its own while the image is
		// there (find_unlisted_files), so it goes with it.
		media::remove_small_copy(ctx.media_dir, relative_path, target.loaded.document, {});
		return {};
	}

	adoption_check check_adoption(const render_context& ctx, const std::string& relative_path)
	{
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return {.refusal = target.error, .only_delete = false, .gone = target.gone};
		}
		auto       refusal     = content_refusal_of(relative_path, target.file);
		const bool only_delete = !refusal.empty();
		return {.refusal = std::move(refusal), .only_delete = only_delete, .gone = false};
	}

	// adopt_unlisted_file, with the strip's notes handed back through
	// `notes` whatever the outcome, as store_upload does.
	static std::string adopt_file(const render_context& ctx, const std::string& relative_path,
	                              const std::string& key, std::vector<std::string>& notes)
	{
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return target.error;
		}
		if(!target.loaded.errors.empty())
		{
			// It parsed, but the writer refuses every save until the errors
			// are fixed — so refuse before the file is rewritten.
			return "The image list has errors, so nothing can be added to it until they are fixed on the Media "
			       "screen. Nothing was changed.";
		}

		// Size and type by the bytes' first few, before the whole file is
		// read: an 8 GB file is refused without reading it.
		if(auto refusal = content_refusal_of(relative_path, target.file); !refusal.empty())
		{
			return refusal;
		}
		const auto bytes = read_whole(target.file);
		if(!bytes.has_value())
		{
			return "That file could not be read, so it cannot be added to the image list.";
		}
		auto checked = check_upload(key, *bytes);
		if(!checked.error.empty())
		{
			return checked.error;
		}
		notes = checked.stripped.notes;
		if(ctx.tray.find_by_key(checked.key).has_value())
		{
			return std::string{tray_key_message};
		}
		if(key_is_listed(target.loaded.document, checked.key))
		{
			return key_taken_message(checked.key);
		}

		// A pending/ file finishes into img/ under the same name, as an
		// upload's does — so that name must be free, listed or not:
		// publishing renames over whatever is there.
		const bool pending = media::is_pending_path(relative_path);
		if(pending)
		{
			// Only for a pending/ path: an img/ name shorter than "pending/"
			// would make this substr throw.
			const auto      published_relative = "img/" + relative_path.substr(media::pending_dirname.size() + 1);
			std::error_code ec;
			if(media::entry_naming(target.loaded.document, ctx.media_dir, published_relative).has_value() ||
			   std::filesystem::exists(std::filesystem::symlink_status(ctx.media_dir / published_relative, ec)))
			{
				return "A file called " + published_relative +
				       " is already in the image directory, so this one cannot be moved there. Review that file "
				       "first. Nothing was changed.";
			}
		}

		// The stripped bytes replace the file by rename, never by writing in
		// place: an img/ file is served from disk, and must never be read
		// half-written. The temporary is in pending/, which nothing serves,
		// as media_store's own publish step makes its temporary there.
		{
			const auto      staging = ctx.media_dir / media::pending_dirname;
			std::error_code ec;
			std::filesystem::create_directories(staging, ec);
			auto temporary = staging / target.file.filename();
			temporary += ".adopting";
			const auto failed = [&] {
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return std::string{"Could not rewrite the file without its metadata. Nothing was changed."};
			};
			if(ec)
			{
				return failed();
			}
			{
				std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
				out.write(checked.stripped.bytes.data(), static_cast<std::streamsize>(checked.stripped.bytes.size()));
				out.close();
				if(!out)
				{
					return failed();
				}
			}
			std::filesystem::rename(temporary, target.file, ec);
			if(ec)
			{
				return failed();
			}
		}

		// Loaded FRESH for the save, for accept_upload's reason: the document
		// saved must be the whole document as it is now. The key and the file
		// are checked again against it. Held from here to the save: see
		// manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		auto       loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			return "The image list could not be read, so the file was not added to it. Its metadata has been "
			       "removed; it is otherwise as it was.";
		}
		if(key_is_listed(loaded.document, checked.key))
		{
			return key_taken_message(checked.key);
		}
		if(const auto named = media::entry_naming(loaded.document, ctx.media_dir, relative_path); named.has_value())
		{
			return "That file is now in the image list, as \"" + *named +
			       "\" — someone else added it since this page loaded.";
		}

		asset_entry entry;
		entry.key    = checked.key;
		entry.path   = relative_path;
		entry.width  = checked.width;
		entry.height = checked.height;
		loaded.document.assets.push_back(entry);

		// An img/ file's smaller copy, before the save whose rescan records
		// it (a pending/ file's is made by its flip below). Not fatal.
		if(!pending)
		{
			media::refresh_small_copy(ctx.media_dir, relative_path, loaded.document, checked.key);
		}

		// A pending/ file's entry is flipped below, and that save rescans.
		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text,
		                                      pending ? media::rescan_after::skip : media::rescan_after::rescan);
		if(!result.ok)
		{
			return save_refusal_message(result);
		}

		if(pending)
		{
			// Steps 3 to 5 of an upload: the entry names pending/ now, which
			// is a valid manifest, and this moves it to img/.
			if(auto unfinished = media::finish_pending_upload(ctx.manifest, ctx.media_dir, checked.key);
			   !unfinished.empty())
			{
				return "The image was added to the image list, but is not on the site yet. " + unfinished +
				       " It will be finished when the site next starts.";
			}
			return {};
		}
		if(result.rescan_incomplete)
		{
			return std::string{rescan_incomplete_message};
		}
		return {};
	}

	std::string adopt_unlisted_file(const render_context& ctx, const std::string& relative_path,
	                                const std::string& key, std::vector<std::string>* notes_out)
	{
		std::vector<std::string> notes;
		auto                     error = adopt_file(ctx, relative_path, key, notes);
		if(error.empty() && notes_out != nullptr)
		{
			*notes_out = std::move(notes);
		}
		return error;
	}

	std::string remove_unused_image(const render_context& ctx, const std::string& key)
	{
		// Across the checks and the delete, so what was checked is what is
		// deleted from: see manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return hand_repair_message(loaded.errors);
		}
		if(!key_is_listed(loaded.document, key))
		{
			return "That image is no longer in the image list — someone else removed it since this page loaded. "
			       "Nothing was changed.";
		}
		for(const auto& use: collect_image_references(ctx, loaded.document))
		{
			// A copy taken since is delete_asset_and_file's to refuse, in
			// the words that name nobody.
			if(use.key == key && !use.unsaved_copy)
			{
				return "That image is now used (" + use.label +
				       ") — someone else chose it since this page loaded — so it was not removed.";
			}
		}
		return delete_asset_and_file(ctx, key);
	}

	bool is_still_unlisted(const render_context& ctx, const std::string& relative_path)
	{
		// Only a row someone else RESOLVED leaves its list: the file gone, or
		// an entry naming it now. A refusal that resolves nothing — a
		// manifest that will not parse, a link leading outside img/ — keeps
		// the row, which a reload would show again anyway.
		return !locate_unlisted(ctx, relative_path).gone;
	}

	bool is_still_unused(const render_context& ctx, const std::string& key)
	{
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			// Whether it is still unused cannot be told, which is not the
			// same as someone else having dealt with it.
			return true;
		}
		if(!key_is_listed(loaded.document, key))
		{
			return false;
		}
		const auto refs = collect_image_references(ctx, loaded.document);
		return std::ranges::none_of(refs, [&key](const image_reference& r) { return r.key == key; });
	}
} // namespace admin
