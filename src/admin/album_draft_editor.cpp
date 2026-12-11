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
#include "admin/album_state.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/image_picker.hpp"
#include "admin/placed_image_field.hpp"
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

	album_draft_editor::album_draft_editor(const render_context& ctx, ui::modal_dialog& picker,
	                                       album_draft_host host):
	  m_ctx{ctx}, m_picker{picker}, m_host{std::move(host)}
	{
	}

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
			block.follow->changed().connect(list, [this, list, block] {
				if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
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
			  [this, block](Wt::WContainerWidget* const host) {
				  auto* const add = ui::add_button(host, "Add image to this album", ui::button_kind::secondary,
				                                   block.prefix + "-album-add");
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

		// The album as this copy has it: its state's photos in order, each
		// new since its base marked, then each its base held and it removed,
		// still listed and marked; with no state, the live album.
		struct album_row
		{
			std::string key;
			std::string caption;
			bool        added{false};
			bool        removed{false};
			// The photo's words in this album.
			media::place_words words{};
		};
		const auto             states = m_host.states();
		const auto             state  = std::ranges::find(states, names.draft, &album_state::album);
		std::vector<album_row> rows;
		if(state == states.end())
		{
			for(const auto& photo: live_now(loaded.document, names))
			{
				rows.push_back({.key = photo.key, .caption = photo.caption, .words = photo.words});
			}
		}
		else
		{
			for(const auto& photo: state->photos)
			{
				rows.push_back({.key     = photo.key,
				                .caption = photo.caption,
				                .added   = !std::ranges::contains(state->base, photo.key, &album_photo::key),
				                .words   = photo.words});
			}
			for(const auto& photo: state->base)
			{
				if(!std::ranges::contains(state->photos, photo.key, &album_photo::key))
				{
					rows.push_back({.key = photo.key, .caption = photo.caption, .removed = true, .words = photo.words});
				}
			}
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
			li->setStyleClass("worklist-row album-row");

			// The photo's words in this album, else alt="" (an image has none
			// of its own, and its key is the row's text).
			const auto  asset = std::ranges::find(loaded.document.assets, row.key, &asset_entry::key);
			std::string url;
			std::string alt = row.words.decorative ? std::string{} : row.words.alt_text;
			if(asset != loaded.document.assets.end())
			{
				if(!media::is_pending_path(asset->path))
				{
					url = std::string{paths::media_prefix} + asset->path;
				}
			}
			else if(const auto photo = m_ctx.tray.find_by_key(row.key); photo.has_value())
			{
				url = std::string{paths::unlisted_prefix} + "tray/" + photo->file;
			}
			if(!url.empty())
			{
				auto* const thumb = li->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, Wt::WString::fromUTF8(alt));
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
			// The key and, after it, what is pending as a tag: beside the key
			// while there is room, else under it, never broken across lines.
			auto* const key_line = details->addNew<Wt::WContainerWidget>();
			key_line->setStyleClass("album-key-line");
			ui::add_text(key_line, row.key, "worklist-key");
			if(row.added || row.removed)
			{
				// In words: what is pending is not a colour.
				ui::add_text(key_line, row.added ? "Added, not on the site yet" : "Removed, still on the site",
				             "album-change-tag");
			}
			if(!row.caption.empty())
			{
				ui::add_text(details, row.caption, "worklist-meta");
			}

			if(may_change && !row.removed)
			{
				auto* const remove =
				  ui::add_button(li, "Remove", ui::button_kind::destructive,
				                 prefix + "-album-remove-" + std::to_string(buttons++), ui::button_size::small);
				ui::set_button_label(remove, "Remove", "from this album");
				// Every row's button would otherwise share one name.
				remove->setAttributeValue("aria-label", Wt::WString::fromUTF8("Remove " + row.key + " from this album"));
				remove->addStyleClass("album-remove");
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

	// A press with no album name: said where the name is typed when the
	// host can, else in the screen's summary.
	void album_draft_editor::say_name_missing(const album_block& block)
	{
		const std::string missing = "Name the album first, then add images to it.";
		if(block.name_missing)
		{
			block.name_missing(missing);
			return;
		}
		m_host.report(missing);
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
			say_name_missing(block);
			return;
		}

		// What an upload's SVG cleaner removed, said with the result.
		auto removed = std::make_shared<std::string>();
		// Set by a Done the draft took.
		auto added = std::make_shared<bool>(false);

		picker_options options{.title = "Add an image to " + names.draft,
		                       // Empty: an adopt suggests its key from the filename, and nothing
		                       // here names an image.
		                       .prefill_key = {},
		                       .removed     = [removed](const std::string& sentence) { *removed = sentence; }};
		// The tray as well: the placement carries the alt text a photo from
		// it needs.
		options.show_tray = true;
		const placement_hook hook{.where = "album:" + names.draft,
		                          // A photo is added once, so there is never an earlier placement
		                          // here for the key chosen.
		                          .current = [] { return std::optional<placement>{}; },
		                          .placed =
		                            [this, names, added](const placement& made, const picker_review& step) {
			                            *added = add_photo(names, made, step.report, step.report);
			                            return *added;
		                            }};
		options.finish_step = [this, ctx = m_ctx, hook, names](const picker_review& step, const std::string& key) {
			// A photo this draft removes, chosen again, is the removal
			// undone: its live words stay, so no words are asked.
			if(removed_in_draft(names, key))
			{
				if(hook.placed(placement{.where = hook.where, .key = key}, step))
				{
					step.confirm();
				}
				return;
			}
			build_placement_step(step, ctx, hook, key, true);
		};

		const auto prefix = block.prefix;
		open_image_picker(m_picker, m_ctx, options, [this, prefix, added, removed](const std::string&) {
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
			auto message = "Added to your changes. It goes on the site when the " + m_host.kind_noun + " is published.";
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
		const auto key =
		  add_form_field(form, prefix + "-album-new-key", "Image key", std::make_unique<Wt::WLineEdit>(), false);
		// The photo's words in this album, and in this album only.
		const auto words = add_place_fields(form, prefix + "-album-new");
		const auto caption =
		  add_form_field(form, prefix + "-album-new-caption", "Caption", std::make_unique<Wt::WLineEdit>(), false);
		auto* const submit =
		  ui::add_button(form, "Add to this album", ui::button_kind::secondary, prefix + "-album-new-submit");
		// The fields are the form's children, so they live as long as the
		// button whose press reads them.
		submit->clicked().connect([this, block, key, words, caption] { submit_form(block, key, words, caption); });
	}

	void album_draft_editor::submit_form(const album_block& block, const form_field& key_ff,
	                                     const place_fields& words, const form_field& caption)
	{
		clear_field_error(key_ff);
		clear_field_error(words.alt);
		const auto value = [](const form_field& field) { return trim(field.control->valueText().toUTF8()); };

		const auto names = block.names();
		if(names.draft.empty())
		{
			say_name_missing(block);
			return;
		}
		const auto key = value(key_ff);
		if(key.empty())
		{
			set_field_error(key_ff, "Type the key of the image to add.");
			m_host.report("Nothing was added: type the key of the image to add.");
			return;
		}

		const auto typed = words.get();
		placement  made{.where      = "album:" + names.draft,
		                .key        = key,
		                .alt_text   = typed.alt_text,
		                .credit     = typed.credit,
		                .caption    = value(caption),
		                .decorative = typed.decorative};
		const auto loaded = m_ctx.manifest.load();
		const auto asset  = std::ranges::find(loaded.document.assets, key, &asset_entry::key);
		if(asset == loaded.document.assets.end() && m_ctx.tray.find_by_key(key).has_value())
		{
			made.from_tray = true;
		}
		else if(asset == loaded.document.assets.end() && may_edit_content(m_ctx.session))
		{
			set_field_error(key_ff, "No image or tray photo has that key.");
			m_host.report("Nothing was added: no image or tray photo has that key.");
			return;
		}
		// Described here or Decorative: the photo's place is this album
		// (a removal undone keeps the live photo's own words).
		if(!typed.described() && !removed_in_draft(names, key))
		{
			set_field_error(words.alt, std::string{undescribed_photo});
			m_host.report("Nothing was added. " + std::string{undescribed_photo});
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
		m_host.announce("Added to your changes. It goes on the site when the " + m_host.kind_noun + " is published.");
	}

	std::vector<album_photo> album_draft_editor::live_now(const media::manifest_document& doc,
	                                                      const album_names&              names) const
	{
		auto photos = album_photos_of(doc.media_items, names.live);
		if(names.draft != names.live)
		{
			for(auto& photo: album_photos_of(doc.media_items, names.draft))
			{
				if(!std::ranges::contains(photos, photo.key, &album_photo::key))
				{
					photos.push_back(std::move(photo));
				}
			}
		}
		return photos;
	}

	bool album_draft_editor::add_photo(const album_names& names, const placement& made,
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
		auto       states  = m_host.states();
		auto&      state   = state_for(states, names.draft, live_now(loaded.document, names));
		const auto in_base = std::ranges::find(state.base, made.key, &album_photo::key);
		if(std::ranges::contains(state.photos, made.key, &album_photo::key))
		{
			refuse("That image is already in this album.");
			return false;
		}
		if(in_base != state.base.end())
		{
			// Removed in these changes: adding it back undoes the removal, the
			// photo as it was, at its place in the album (clamped to the
			// list's length).
			const auto at = std::min(static_cast<std::size_t>(in_base - state.base.begin()), state.photos.size());
			state.photos.insert(state.photos.begin() + static_cast<std::ptrdiff_t>(at), *in_base);
		}
		else if(!made.words().described())
		{
			// A photo goes in an album only with its words there, or
			// Decorative.
			refuse(std::string{undescribed_photo});
			return false;
		}
		else
		{
			state.photos.push_back(album_photo{.key = made.key, .caption = made.caption, .words = made.words()});
		}

		const auto written = m_host.write(std::move(states));
		if(written.refusal.has_value())
		{
			refuse_typed(*written.refusal);
			return false;
		}
		switch(written.saved)
		{
		case draft_save::stale:
			refuse(std::string{other_tab_words});
			return false;
		// A store checks no tray photo: never photo_gone.
		case draft_save::failed:
		case draft_save::photo_gone:
			refuse("The image could not be added. Try again in a moment.");
			return false;
		case draft_save::saved:
			break;
		}
		m_host.rebuilt();
		return true;
	}

	bool album_draft_editor::removed_in_draft(const album_names& names, const std::string& key) const
	{
		const auto states = m_host.states();
		const auto state  = std::ranges::find(states, names.draft, &album_state::album);
		return state != states.end() && std::ranges::contains(state->base, key, &album_photo::key) &&
		       !std::ranges::contains(state->photos, key, &album_photo::key);
	}

	void album_draft_editor::remove_photo(const album_names& names, const std::string& key,
	                                      const std::string& prefix)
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

		const auto loaded = m_ctx.manifest.load();
		auto       states = m_host.states();
		const bool had    = std::ranges::contains(states, names.draft, &album_state::album);
		auto&      state  = state_for(states, names.draft, live_now(loaded.document, names));
		if(!had && loaded.parse_failed)
		{
			m_host.report("The image list could not be read, so nothing was removed.");
			return;
		}
		const bool in_base = std::ranges::contains(state.base, key, &album_photo::key);
		if(!std::ranges::contains(state.photos, key, &album_photo::key))
		{
			m_host.report(in_base ? "That photo is already removed here." : "That photo is no longer in this album.");
			return;
		}
		std::erase_if(state.photos, [&key](const album_photo& p) { return p.key == key; });
		// Added in these changes: taking it out undoes the add, its words
		// with it.
		const std::string message = in_base ? "Removed from the album in your changes. It leaves the site when the " +
		                                        m_host.kind_noun + " is published."
		                                    : "Taken out of your changes.";

		const auto written = m_host.write(std::move(states));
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
		// A store checks no tray photo: never photo_gone.
		case draft_save::failed:
		case draft_save::photo_gone:
			m_host.report("The photo could not be removed. Try again in a moment.");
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
