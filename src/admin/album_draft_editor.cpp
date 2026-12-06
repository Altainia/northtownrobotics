#include "album_draft_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WImage.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/image_picker.hpp"
#include "admin/revocation.hpp"
#include "media/media_store.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		bool may_draft(const auth::session_data& session)
		{
			return draft_write_refusal(session, {}).empty();
		}

		// A live photo the album shows as the draft has it: one in the live
		// album, or one the draft's album already holds (a robot draft's new
		// slug can name an album with photos, which publishing keeps).
		bool in_album(const media_item_entry& item, const album_names& names)
		{
			return item.album == names.live || item.album == names.draft;
		}

		std::string heading_tag(int level)
		{
			return "h" + std::to_string(std::clamp(level, 2, 6));
		}
	} // namespace

	album_draft_editor::album_draft_editor(const render_context& ctx, ui::modal_dialog& picker, album_draft_host host):
	  m_ctx{ctx}, m_picker{picker}, m_host{std::move(host)}
	{}

	void album_draft_editor::build(Wt::WContainerWidget* const parent, const album_block& block)
	{
		auto* const album = parent->addNew<Wt::WContainerWidget>();
		album->setStyleClass("album-photos");
		ui::add_heading(album, heading_tag(block.heading_level), "Photos in this album");

		auto* const list = album->addNew<Wt::WContainerWidget>();
		list->setId(block.prefix + "-album-photos");
		render_photos(list, block.prefix, block.names());
		// The album the field names NOW, so a typed name shows what that
		// album already holds before anything is added to it. It reads the
		// image list on the server: the sign-in first, and nothing after a
		// sign-out.
		if(block.follow != nullptr)
		{
			block.follow->changed().connect(list,
			                                [this, list, block]
			                                {
				                                if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) ==
				                                   actor_state::signed_out)
				                                {
					                                return;
				                                }
				                                render_photos(list, block.prefix, block.names());
			                                });
		}

		auto* const actions = album->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("admin-actions");

		// Whoever may write this draft: an album change waits for Publish
		// like every other change made here (drafts spec §5).
		if(may_draft(m_ctx.session))
		{
			const bool coach = may_edit_content(m_ctx.session);
			actions->addNew<ui::scripted_slot>(
			  [this, block](Wt::WContainerWidget* const host)
			  {
				  auto* const add =
				    ui::add_button(host, "Add image to this album", ui::button_kind::secondary, block.prefix + "-album-add");
				  add->setAttributeValue("aria-haspopup", "dialog");
				  // The visible words first (WCAG 2.5.3), then which album.
				  if(!block.add_label.empty())
				  {
					  add->setAttributeValue("aria-label", Wt::WString::fromUTF8(block.add_label));
				  }
				  add->clicked().connect([this, block] { open_picker(block); });
			  },
			  [this, block, coach](Wt::WContainerWidget* const host) { build_form(host, block, coach); });
		}

		// /admin/media is a coach's screen, and its album editing is live.
		if(may_edit_content(m_ctx.session))
		{
			auto* const edit = actions->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::media)}));
			edit->setId(block.prefix + "-album-edit-link");
			ui::set_plain_text(edit, "Edit captions and order");
		}
	}

	void album_draft_editor::render_photos(Wt::WContainerWidget* const list, const std::string& prefix,
	                                       const album_names& names)
	{
		list->clear();
		if(names.draft.empty())
		{
			ui::add_paragraph(list, "Name the album above to see its photos.", "field-help");
			return;
		}

		// A fresh read every time: an add from this screen, or an edit on
		// /admin/media in another tab, shows here on the next render.
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			ui::add_paragraph(list,
			                  "The image list (media/manifest.json) could not be read, so this album's photos cannot "
			                  "be shown. Open Media to see what is wrong with it.");
			return;
		}

		// The album as this draft has it: the live photos in album order,
		// each this draft removes still listed and marked, then the ones it
		// adds.
		struct album_row
		{
			std::string key;
			std::string caption;
			bool        added{false};
			bool        removed{false};
		};
		const auto  changes    = m_host.saved_changes();
		const auto& placements = m_host.placements();
		const auto  pending    = [&changes, &names](const std::string& key, bool add)
		{
			return std::ranges::any_of(changes, [&](const album_change& c)
			                           { return c.album == names.draft && c.key == key && c.add == add; });
		};

		std::vector<media_item_entry> items;
		for(const auto& item: loaded.document.media_items)
		{
			if(in_album(item, names))
			{
				items.push_back(item);
			}
		}
		std::ranges::stable_sort(items, {}, &media_item_entry::ordinal);
		std::vector<album_row> rows;
		for(const auto& item: items)
		{
			rows.push_back({.key = item.asset_key, .caption = item.caption, .removed = pending(item.asset_key, false)});
		}
		const auto where = "album:" + names.draft;
		for(const auto& change: changes)
		{
			if(change.album != names.draft || !change.add ||
			   std::ranges::find(rows, change.key, &album_row::key) != rows.end())
			{
				continue;
			}
			auto caption = change.caption;
			if(caption.empty())
			{
				const auto placed = std::ranges::find_if(placements, [&](const placement& p)
				                                         { return p.where == where && p.key == change.key; });
				caption = placed != placements.end() ? placed->caption : std::string{};
			}
			rows.push_back({.key = change.key, .caption = caption, .added = true});
		}
		if(rows.empty())
		{
			ui::add_paragraph(list, "No photos in this album yet.");
			return;
		}

		// Without administer_site, only what drafter_visible_keys names
		// (drafts spec §5): any other photo is a count, with no picture, alt
		// text or caption — an album nothing published shows can hold a
		// staff photo as well as any other.
		const bool            coach      = may_edit_content(m_ctx.session);
		const auto            visible    = coach ? std::set<std::string>{} : drafter_visible_keys(m_ctx);
		const bool            may_change = may_draft(m_ctx.session);
		std::size_t           hidden     = 0;
		int                   buttons    = 0;
		Wt::WContainerWidget* ul         = nullptr;
		for(const auto& row: rows)
		{
			if(!coach && !visible.contains(row.key))
			{
				++hidden;
				continue;
			}
			if(ul == nullptr)
			{
				ul = list->addNew<Wt::WContainerWidget>();
				ul->setHtmlTagName("ul");
				ul->setStyleClass("worklist-list");
			}
			auto* const li = ul->addNew<Wt::WContainerWidget>();
			li->setHtmlTagName("li");
			li->setStyleClass("worklist-row");

			// The words this draft gives the image here, else the image
			// list's: the picture is what this list is about, so its alt
			// text is what a screen reader should hear.
			const auto  placed = std::ranges::find_if(placements, [&](const placement& p)
			                                          { return p.where == where && p.key == row.key; });
			const auto  asset  = std::ranges::find(loaded.document.assets, row.key, &asset_entry::key);
			std::string url;
			std::string alt = placed != placements.end() ? placed->alt_text : std::string{};
			if(asset != loaded.document.assets.end())
			{
				if(!media::is_pending_path(asset->path))
				{
					url = std::string{paths::media_prefix} + asset->path;
				}
				if(alt.empty())
				{
					alt = asset->alt_text;
				}
			}
			else if(const auto photo = m_ctx.tray.find_by_key(row.key); photo.has_value())
			{
				url = std::string{paths::unlisted_prefix} + "tray/" + photo->file;
			}
			if(!url.empty())
			{
				auto* const thumb =
				  li->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, Wt::WString::fromUTF8(alt));
				thumb->setStyleClass("worklist-thumb");
				thumb->setAttributeValue("width", "44");
				thumb->setAttributeValue("height", "44");
				thumb->setAttributeValue("loading", "lazy");
			}
			else
			{
				// No public address yet (an unfinished upload), or no image
				// under the key at all: words, never a broken image.
				ui::add_text(li, "No picture", "worklist-badge");
			}

			auto* const details = li->addNew<Wt::WContainerWidget>();
			details->setStyleClass("worklist-details");
			ui::add_text(details, row.key, "worklist-key");
			if(!row.caption.empty())
			{
				ui::add_text(details, row.caption, "worklist-meta");
			}
			if(row.added || row.removed)
			{
				// In words: what is pending is not a colour.
				ui::add_text(details, row.added ? "Added in this draft" : "Removed in this draft", "worklist-badge");
			}

			if(may_change && !row.removed)
			{
				auto* const remove = ui::add_button(li, "Remove from this album", ui::button_kind::destructive,
				                                    prefix + "-album-remove-" + std::to_string(buttons++),
				                                    ui::button_size::small);
				// Every row's button would otherwise share one name.
				remove->setAttributeValue("aria-label", Wt::WString::fromUTF8("Remove " + row.key + " from this album"));
				remove->clicked().connect([this, names, prefix, key = row.key] { remove_photo(names, key, prefix); });
			}
		}
		if(hidden > 0)
		{
			ui::add_paragraph(list,
			                  hidden == 1 ? std::string{"1 other photo a coach added."}
			                              : std::to_string(hidden) + " other photos a coach added.",
			                  "field-help")
			  ->setId(prefix + "-album-hidden");
		}
	}

	void album_draft_editor::open_picker(const album_block& block)
	{
		// The sign-in first, as every press that sends server data: signed
		// out, the tab is already on /members and nothing below may run.
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto names = block.names();
		if(names.draft.empty())
		{
			m_host.report("Name the album first");
			return;
		}

		// What an upload's SVG cleaner removed, said with the result.
		auto removed = std::make_shared<std::string>();
		// Set by a Done the draft took.
		auto added = std::make_shared<bool>(false);

		picker_options options{
		  .title = "Add an image to " + names.draft,
		  // Empty: an adopt suggests its key from the filename, and nothing
		  // here names an image.
		  .prefill_key = {},
		  .removed     = [removed](const std::string& sentence) { *removed = sentence; }};
		// The tray as well: the placement carries the alt text a photo from
		// it needs.
		options.show_tray = true;
		const placement_hook hook{
		  .where = "album:" + names.draft,
		  // A photo is added once, so there is never an earlier placement
		  // here for the key chosen.
		  .current = [] { return std::optional<placement>{}; },
		  .placed  = [this, names, added](const placement& made, const picker_review& step)
		  {
			  *added = add_photo(names, made, step.report, step.report);
			  return *added;
		  }};
		options.finish_step = [ctx = m_ctx, hook](const picker_review& step, const std::string& key)
		{ build_placement_step(step, ctx, hook, key, true); };

		const auto prefix = block.prefix;
		open_image_picker(m_picker, m_ctx, options,
		                  [this, prefix, added, removed](const std::string&)
		                  {
			                  if(!*added)
			                  {
				                  return;
			                  }
			                  // The editor was rebuilt from the draft: focus goes to
			                  // this album's new Add button.
			                  auto* const app = Wt::WApplication::instance();
			                  if(auto* const button = app != nullptr ? app->root()->findById(prefix + "-album-add") : nullptr;
			                     button != nullptr)
			                  {
				                  m_picker.return_focus_to(*button);
			                  }
			                  auto message = "Added to the draft. It goes on the site when the " + m_host.kind_noun +
			                                 " is published.";
			                  if(!removed->empty())
			                  {
				                  message += " " + *removed;
			                  }
			                  m_host.announce(message);
		                  });
	}

	void album_draft_editor::build_form(Wt::WContainerWidget* const host, const album_block& block, const bool coach)
	{
		const auto& prefix = block.prefix;
		auto* const form   = host->addNew<Wt::WContainerWidget>();
		form->setId(prefix + "-album-new");
		form->setStyleClass("album-new-form");
		ui::add_heading(form, heading_tag(block.heading_level + 1), "Add an image to this album");
		ui::add_paragraph(form,
		                  coach ? "Type the key of an image in the image list or a photo in the tray. Every key is "
		                          "listed on the Media screen, where an album change goes on the site at once."
		                        : "Type the key of a photo in the tray (the Photos tab shows each one's key) or of "
		                          "an image the site already shows.",
		                  "field-help");
		const auto key = add_form_field(form, prefix + "-album-new-key", "Image key", std::make_unique<Wt::WLineEdit>(), false);
		const auto alt = add_form_field(form, prefix + "-album-new-alt", "Alt text, as used here",
		                                std::make_unique<Wt::WLineEdit>(), false);
		const auto credit =
		  add_form_field(form, prefix + "-album-new-credit", "Credit", std::make_unique<Wt::WLineEdit>(), false);
		const auto caption =
		  add_form_field(form, prefix + "-album-new-caption", "Caption", std::make_unique<Wt::WLineEdit>(), false);
		auto* const submit =
		  ui::add_button(form, "Add to this album", ui::button_kind::secondary, prefix + "-album-new-submit");
		// The fields are the form's children, so they live as long as the
		// button whose press reads them.
		submit->clicked().connect(
		  [this, block, fields = std::vector{key.control, alt.control, credit.control, caption.control},
		   errors = std::vector{key.error, alt.error}] { submit_form(block, fields, errors); });
	}

	void album_draft_editor::submit_form(const album_block& block, const std::vector<Wt::WFormWidget*>& fields,
	                                     const std::vector<Wt::WText*>& errors)
	{
		const form_field key_ff{fields[0], errors[0]};
		const form_field alt_ff{fields[1], errors[1]};
		clear_field_error(key_ff);
		clear_field_error(alt_ff);
		const auto value = [&fields](std::size_t i) { return trim(fields[i]->valueText().toUTF8()); };

		const auto names = block.names();
		if(names.draft.empty())
		{
			m_host.report("Name the album first");
			return;
		}
		const auto key = value(0);
		if(key.empty())
		{
			set_field_error(key_ff, "Type the key of the image to add.");
			m_host.report("Nothing was added: type the key of the image to add.");
			return;
		}

		placement made{.where    = "album:" + names.draft,
		               .key      = key,
		               .alt_text = value(1),
		               .credit   = value(2),
		               .caption  = value(3)};
		const auto loaded = m_ctx.manifest.load();
		const auto asset  = std::ranges::find(loaded.document.assets, key, &asset_entry::key);
		if(asset != loaded.document.assets.end())
		{
			made.base_alt = asset->alt_text;
			if(made.alt_text.empty())
			{
				made.alt_text = asset->alt_text;
			}
		}
		else if(m_ctx.tray.find_by_key(key).has_value())
		{
			made.from_tray = true;
			if(made.alt_text.empty())
			{
				set_field_error(alt_ff, "This photo is not on the site yet, so it needs alt text: say what it "
				                        "shows.");
				m_host.report("Nothing was added: the photo needs alt text.");
				return;
			}
		}
		else if(may_edit_content(m_ctx.session))
		{
			set_field_error(key_ff, "No image or tray photo has that key.");
			m_host.report("Nothing was added: no image or tray photo has that key.");
			return;
		}
		// A drafter's unknown key falls through to add()'s refusal, the same
		// words as a key they may not see, so it does not say which keys
		// exist.

		if(!add_photo(
		     names, made, [this](const std::string& why) { m_host.report("Nothing was added: " + why); },
		     [this](const std::string& sentence) { m_host.report(sentence); }))
		{
			return;
		}
		m_host.announce("Added to the draft. It goes on the site when the " + m_host.kind_noun + " is published.");
	}

	bool album_draft_editor::add_photo(const album_names& names, placement made,
	                                   const std::function<void(const std::string&)>& refuse,
	                                   const std::function<void(const std::string&)>& refuse_typed)
	{
		// The actor as the database has it now, like every draft write; a
		// refusal is said where the press was.
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		if(const auto refusal = draft_write_refusal(m_ctx.session, "added"); !refusal.empty())
		{
			refuse(refusal);
			return false;
		}
		if(!m_host.exists())
		{
			refuse("This " + m_host.kind_noun + " no longer exists, so nothing was added.");
			return false;
		}
		if(!may_edit_content(m_ctx.session) && !drafter_visible_keys(m_ctx).contains(made.key))
		{
			refuse("That image is not one you can add here.");
			return false;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			refuse("The image list could not be read, so nothing was added.");
			return false;
		}
		// A photo still in the tray goes on the site only with its words.
		if(made.from_tray && text::is_blank(made.alt_text))
		{
			refuse("This photo is not on the site yet, so it needs alt text: say what it shows.");
			return false;
		}

		auto       changes    = m_host.saved_changes();
		const auto change_for = [&](bool add)
		{
			return std::ranges::find_if(changes, [&](const album_change& c)
			                            { return c.album == names.draft && c.key == made.key && c.add == add; });
		};
		const bool live = std::ranges::any_of(loaded.document.media_items, [&](const media_item_entry& item)
		                                      { return in_album(item, names) && item.asset_key == made.key; });
		if(const auto removal = change_for(false); removal != changes.end())
		{
			// Removed in this draft: adding it back undoes the removal.
			changes.erase(removal);
		}
		else if(live || change_for(true) != changes.end())
		{
			refuse("That image is already in this album.");
			return false;
		}
		else
		{
			changes.push_back({.album = names.draft, .key = made.key, .add = true, .caption = made.caption});
		}

		// What is typed goes into the draft with it, as Add section does, so
		// the rebuild from the draft loses nothing.
		made.where = "album:" + names.draft;
		const auto edit = [&made](std::vector<placement>& placements)
		{
			std::erase_if(placements, [&made](const placement& p) { return p.where == made.where && p.key == made.key; });
			placements.push_back(made);
		};
		const auto written = m_host.write(edit, std::move(changes));
		if(written.refusal.has_value())
		{
			refuse_typed(*written.refusal);
			return false;
		}
		switch(written.saved)
		{
		case draft_save::stale:
			refuse("Someone else saved this draft since you opened it, so nothing was added. Close this, copy "
			       "anything you need, then reload.");
			return false;
		case draft_save::failed:
			refuse("The image could not be added to the draft. Try again in a moment.");
			return false;
		case draft_save::saved:
			break;
		}
		m_host.rebuilt();
		return true;
	}

	void album_draft_editor::remove_photo(const album_names& names, const std::string& key, const std::string& prefix)
	{
		// The editor's own re-check, the sign-in first.
		if(!m_host.may_write("removed"))
		{
			return;
		}
		if(!may_edit_content(m_ctx.session) && !drafter_visible_keys(m_ctx).contains(key))
		{
			m_host.report("That photo is not one you can remove here.");
			return;
		}

		auto        changes = m_host.saved_changes();
		bool        undo_add = false;
		std::string message;
		const auto  added = std::ranges::find_if(changes, [&](const album_change& c)
		                                         { return c.album == names.draft && c.key == key && c.add; });
		if(added != changes.end())
		{
			// Added in this draft: taking it out undoes the add, and the
			// words written for it go too.
			changes.erase(added);
			undo_add = true;
			message  = "Taken out of the draft.";
		}
		else if(std::ranges::any_of(changes, [&](const album_change& c)
		                            { return c.album == names.draft && c.key == key && !c.add; }))
		{
			m_host.report("That photo is already removed in this draft.");
			return;
		}
		else
		{
			const auto loaded = m_ctx.manifest.load();
			if(!std::ranges::any_of(loaded.document.media_items, [&](const media_item_entry& item)
			                        { return in_album(item, names) && item.asset_key == key; }))
			{
				m_host.report("That photo is no longer in this album.");
				return;
			}
			changes.push_back({.album = names.draft, .key = key, .add = false});
			message = "Removed from the album in the draft. It leaves the site when the " + m_host.kind_noun +
			          " is published.";
		}

		const auto where = "album:" + names.draft;
		const auto edit  = [&](std::vector<placement>& placements)
		{
			if(undo_add)
			{
				std::erase_if(placements, [&](const placement& p) { return p.where == where && p.key == key; });
			}
		};
		const auto written = m_host.write(edit, std::move(changes));
		if(written.refusal.has_value())
		{
			// The editor has said why, where the typing is.
			return;
		}
		switch(written.saved)
		{
		case draft_save::stale:
			m_host.report_stale();
			return;
		case draft_save::failed:
			m_host.report("The photo could not be removed in the draft. Try again in a moment.");
			return;
		case draft_save::saved:
			break;
		}
		m_host.rebuilt();
		// The pressed button is gone with the rebuild: this album's Add, else
		// its list.
		ui::focus_in_place({prefix + "-album-add", prefix + "-album-photos"});
		m_host.announce(message);
	}
} // namespace admin
