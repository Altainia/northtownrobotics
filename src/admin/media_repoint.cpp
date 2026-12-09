#include <algorithm>
#include <exception>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "admin/entity_snapshot.hpp"
#include "admin/media_worklist.hpp"
#include "admin/page_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin/sponsor_editor.hpp"
#include "content/section_types.hpp"
#include "widgets/render_context.hpp"

// repoint_references (media_worklist.hpp). Its own file so the targets that
// link media_worklist.cpp for its pure rules and its URL builder are not made
// to link the content editors, whose describe_*_change this calls so that a
// re-point is recorded in exactly the words a hand edit would be.

namespace admin
{
	namespace
	{
		bool is_listed(const media::manifest_document& doc, const std::string& key)
		{
			return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
		}

		// The one write of a robot: re-read, compare, write, inside one
		// transaction so a write another connection commits between the read
		// and the update makes this one fail rather than overwrite it.
		// Returns the robot as it was, when it was changed.
		std::optional<robot_entry> repoint_robot(content_db& content, long long id, const std::string& from,
		                                         const std::string& to)
		{
			content_db::transaction_scope scope{content};
			const auto                    current = content.find_robot_by_id(id);
			if(!current.has_value() || current->hero_asset_key != from)
			{
				return std::nullopt;
			}
			auto updated           = *current;
			updated.hero_asset_key = to;
			if(!content.update_robot(updated))
			{
				return std::nullopt;
			}
			scope.commit();
			return current;
		}

		std::optional<sponsor_entry> repoint_sponsor(content_db& content, long long id, const std::string& from,
		                                             const std::string& to)
		{
			content_db::transaction_scope scope{content};
			const auto                    current = content.find_sponsor_by_id(id);
			if(!current.has_value() || current->logo_asset_key != from)
			{
				return std::nullopt;
			}
			auto updated           = *current;
			updated.logo_asset_key = to;
			if(!content.update_sponsor(updated))
			{
				return std::nullopt;
			}
			scope.commit();
			return current;
		}

		// A page's sections, re-pointed together: one page is one Save in its
		// editor, and so one revision. `refs` are the section references on
		// this page; each lands in out.changed or out.skipped. Returns the
		// page as it was, when anything on it changed.
		std::optional<page_snapshot> repoint_sections(content_db&                         content,
		                                              const page_entry&                   page,
		                                              const std::vector<image_reference>& refs,
		                                              const std::string&                  from,
		                                              const std::string&                  to,
		                                              repoint_outcome&                    out)
		{
			std::vector<image_reference> changed;
			std::vector<image_reference> skipped;

			content_db::transaction_scope scope{content};
			const auto                    current = content.find_page_by_id(page.id);
			if(!current.has_value())
			{
				out.skipped.insert(out.skipped.end(), refs.begin(), refs.end());
				return std::nullopt;
			}
			const page_snapshot before{*current, content.load_sections(page.id)};
			for(const auto& ref: refs)
			{
				const auto found = std::ranges::find_if(before.sections,
				                                        [&ref](const section_entry& s) { return s.id == ref.owner_id; });
				// The type as well as the key: a section changed to a gallery
				// meanwhile holds an album name there, which may still read
				// the same, and is not this image reference any more.
				if(found == before.sections.end() || found->asset_key != from ||
				   !content::section_asset_key_is_image(found->type))
				{
					skipped.push_back(ref);
					continue;
				}
				auto updated      = *found;
				updated.asset_key = to;
				if(!content.update_section(updated))
				{
					skipped.push_back(ref);
					continue;
				}
				changed.push_back(ref);
			}
			scope.commit();

			// Only after the commit: until then nothing on this page changed.
			out.changed.insert(out.changed.end(), changed.begin(), changed.end());
			out.skipped.insert(out.skipped.end(), skipped.begin(), skipped.end());
			if(changed.empty())
			{
				return std::nullopt;
			}
			return before;
		}

		// Every alumni entry, or every staff entry, still naming `from`, in one
		// manifest save. A person's photo reference carries no id (owner_id
		// is 0: the people screen is where a person is told apart), so the
		// shown references are matched to the entries by count. `people` is
		// &manifest_document::alumni or ::staff; `what` is "alumni photos" or
		// "staff photos", for the refusals.
		template<class Entry>
		void repoint_people(const render_context&                        ctx,
		                    std::vector<Entry> media::manifest_document::*people,
		                    reference_kind                               kind,
		                    const std::string&                           label,
		                    const std::string&                           what,
		                    const std::vector<image_reference>&          refs,
		                    const std::string&                           from,
		                    const std::string&                           to,
		                    repoint_outcome&                             out)
		{
			// From the load to the save: see manifest_writer::hold_writes.
			const auto held   = ctx.manifest.hold_writes();
			auto       loaded = ctx.manifest.load();
			if(loaded.parse_failed)
			{
				out.error = "The " + what + " were not changed: the image list (media/manifest.json) could not be "
				            "read.";
				return;
			}
			std::size_t changed = 0;
			for(auto& person: loaded.document.*people)
			{
				if(person.asset_key == from)
				{
					person.asset_key = to;
					++changed;
				}
			}
			if(changed == 0)
			{
				out.skipped.insert(out.skipped.end(), refs.begin(), refs.end());
				return;
			}

			const auto saved = ctx.manifest.save(loaded.document, loaded.on_disk_text);
			if(!saved.ok)
			{
				// Not "skipped": nobody is known to have changed them, and
				// they still name the missing key.
				out.error = saved.unmigrated_on_disk
				              ? "The " + what + " were not changed. " + std::string{media::unmigrated_sentence}
				              : saved.changed_on_disk
				              ? "The " + what + " were not changed: the image list was changed by someone else "
				                "meanwhile. Try again."
				              : "The " + what + " were not changed: the image list (media/manifest.json) has "
				                "errors to fix on Media first.";
				return;
			}
			for(std::size_t i = 0; i < changed; ++i)
			{
				out.changed.push_back(i < refs.size() ? refs[i]
				                                      : image_reference{.kind      = kind,
				                                                        .key       = from,
				                                                        .label     = label,
				                                                        .view_path = refs.front().view_path});
			}
			if(refs.size() > changed)
			{
				out.skipped.insert(out.skipped.end(), refs.begin() + static_cast<std::ptrdiff_t>(changed), refs.end());
			}
		}
	} // namespace

	repoint_outcome repoint_references(const render_context& ctx,
	                                   const missing_image&  missing,
	                                   const std::string&    chosen_key,
	                                   long long             actor_user_id)
	{
		repoint_outcome out;

		if(chosen_key.empty() || chosen_key == missing.key)
		{
			out.error = "Nothing was changed: choose a different image from the one that is missing.";
			return out;
		}
		{
			const auto loaded = ctx.manifest.load();
			if(loaded.parse_failed)
			{
				out.error = "Nothing was changed: the image list (media/manifest.json) could not be read.";
				return out;
			}
			if(!is_listed(loaded.document, chosen_key))
			{
				out.error = "Nothing was changed: the image you chose is no longer in the image list. Choose "
				            "another.";
				return out;
			}
		}

		std::map<long long, std::vector<image_reference>> sections_by_page;
		std::vector<image_reference>                      robots;
		std::vector<image_reference>                      sponsors;
		std::vector<image_reference>                      alumni;
		std::vector<image_reference>                      staff;
		std::vector<image_reference>                      unplaced;

		const auto& from = missing.key;
		// Set around each revisions.record call, which runs only AFTER its
		// change has committed: a throw from there means the change was made
		// and only its history entry may be missing.
		bool recording = false;
		try
		{
			// A section reference names the section; the page that holds it,
			// which is what a revision is recorded against, is looked up now.
			std::map<long long, page_entry> page_of_section;
			if(std::ranges::any_of(missing.uses,
			                       [](const image_reference& r) { return r.kind == reference_kind::section; }))
			{
				for(const auto& page: ctx.content.load_pages(false))
				{
					for(const auto& section: ctx.content.load_sections(page.id))
					{
						page_of_section.emplace(section.id, page);
					}
				}
			}
			std::map<long long, page_entry> pages;

			for(const auto& ref: missing.uses)
			{
				switch(ref.kind)
				{
				case reference_kind::section:
					if(const auto found = page_of_section.find(ref.owner_id); found != page_of_section.end())
					{
						sections_by_page[found->second.id].push_back(ref);
						pages.emplace(found->second.id, found->second);
					}
					else
					{
						unplaced.push_back(ref);
					}
					break;
				case reference_kind::robot: robots.push_back(ref); break;
				case reference_kind::sponsor: sponsors.push_back(ref); break;
				case reference_kind::alumni: alumni.push_back(ref); break;
				case reference_kind::staff_photo: staff.push_back(ref); break;
				case reference_kind::gallery_entry: out.not_editable.push_back(ref); break;
				// A draft is changed in its own editor, and its use stays
				// until it is; the summary said so before the confirm.
				case reference_kind::draft: break;
				}
			}
			// A section deleted since the summary was drawn.
			out.skipped.insert(out.skipped.end(), unplaced.begin(), unplaced.end());

			// Each write commits before its revision is recorded: revision_db
			// is a separate connection to the same file, and recording from
			// inside a transaction_scope would wait on a lock this thread
			// holds (robot_editor.cpp's save says the same).
			for(const auto& [page_id, refs]: sections_by_page)
			{
				if(const auto before = repoint_sections(ctx.content, pages.at(page_id), refs, from, chosen_key, out);
				   before.has_value())
				{
					// Committed: working copies of the page begun before are
					// stale. Never throws.
					ctx.drafts.raise_after_live_write(entity_kind::page, page_id);
					const page_snapshot after{ctx.content.find_page_by_id(page_id).value_or(before->page),
					                          ctx.content.load_sections(page_id)};
					recording = true;
					ctx.revisions.record(entity_kind::page, page_id, to_json(*before), actor_user_id,
					                     describe_page_change(*before, after));
					recording = false;
				}
			}

			for(const auto& ref: robots)
			{
				const auto before = repoint_robot(ctx.content, ref.owner_id, from, chosen_key);
				if(!before.has_value())
				{
					out.skipped.push_back(ref);
					continue;
				}
				// Listed first: if recording fails, the change is still made.
				out.changed.push_back(ref);
				ctx.drafts.raise_after_live_write(entity_kind::robot, ref.owner_id);
				auto after           = *before;
				after.hero_asset_key = chosen_key;
				recording = true;
				ctx.revisions.record(entity_kind::robot, ref.owner_id, to_json(*before), actor_user_id,
				                     describe_robot_change(*before, after));
				recording = false;
			}

			for(const auto& ref: sponsors)
			{
				const auto before = repoint_sponsor(ctx.content, ref.owner_id, from, chosen_key);
				if(!before.has_value())
				{
					out.skipped.push_back(ref);
					continue;
				}
				// Listed first: if recording fails, the change is still made.
				out.changed.push_back(ref);
				ctx.drafts.raise_after_live_write(entity_kind::sponsor, ref.owner_id);
				auto after           = *before;
				after.logo_asset_key = chosen_key;
				recording = true;
				ctx.revisions.record(entity_kind::sponsor, ref.owner_id, to_json(*before), actor_user_id,
				                     describe_sponsor_change(*before, after));
				recording = false;
			}
		}
		catch(const std::exception&)
		{
			// What had changed stays changed and is listed; what had not is
			// in neither list. The exception's own text is not repeated: a
			// database message can quote the values it was writing.
			if(recording)
			{
				out.error = "Every change listed as made was made, but the history entry for the last of them could "
				            "not be recorded, so it may be missing from the history. The rest were not made.";
			}
			else if(out.changed.empty())
			{
				out.error = "Nothing was changed: the content database refused the change.";
			}
			else
			{
				out.error = "The content database refused a change part of the way through, so the rest were not "
				            "made.";
			}
			return out;
		}

		if(!alumni.empty())
		{
			repoint_people(ctx, &media::manifest_document::alumni, reference_kind::alumni, "Alumni photo",
			               "alumni photos", alumni, from, chosen_key, out);
		}
		// A second save rather than a share of the first: each loads the
		// image list afresh, so this one sees the alumni save above and its
		// changed-on-disk check holds against it. Not attempted after the
		// alumni save failed: one error is reported, and what was not made is
		// in neither list, as above.
		if(!staff.empty() && out.error.empty())
		{
			repoint_people(ctx, &media::manifest_document::staff, reference_kind::staff_photo, "Staff photo",
			               "staff photos", staff, from, chosen_key, out);
		}
		return out;
	}
} // namespace admin
