#include "album_draft_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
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
#include "media/small_copy.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_field.hpp"
#include "widgets/icons.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view deleted_photo_words =
		  "That image was deleted from the site, so it cannot be put back in the album.";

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

	album_drop_bridge::album_drop_bridge()
	{
		setStyleClass("album-drop-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}
	}

	void album_drop_bridge::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript("window.ntrAlbumDrop=function(e,k,i){" +
		                                           m_drop.createCall({"e", "k", "i"}) + "};");
	}

	void album_drop_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
	}

	album_popups add_album_popups(Wt::WContainerWidget* const body)
	{
		auto* const photo   = body->addNew<ui::modal_dialog>("album-photo-dialog", "Photo");
		auto* const confirm = body->addNew<ui::confirm_popup>("album-confirm");
		auto* const drop    = body->addNew<album_drop_bridge>();
		return album_popups{.photo = *photo, .confirm = *confirm, .drop = *drop};
	}

	album_draft_editor::album_draft_editor(const render_context& ctx, ui::modal_dialog& picker, album_popups popups,
	                                       album_draft_host host):
	  m_ctx{ctx}, m_picker{picker}, m_popups{popups}, m_host{std::move(host)}
	{
		m_popups.photo.closed().connect(this, [this] { m_open.reset(); });
		m_popups.drop.dropped().connect(this, [this](const std::string& prefix, const std::string& key,
		                                             const int index) { on_drop(prefix, key, index); });
	}

	void album_draft_editor::on_drop(const std::string& prefix, const std::string& key, const int index)
	{
		const auto grid = m_names.find(prefix);
		if(grid == m_names.end() || key.empty() || !may_draft(m_ctx.session))
		{
			return;
		}
		// The sign-in first: signed out, the tab is already on /members.
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(withheld(visible_keys(), key) || !m_host.may_write("moved"))
		{
			return;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			m_host.report("The image list could not be read, so nothing was moved.");
			return;
		}
		const auto names  = grid->second;
		auto       states = m_host.states();
		auto&      state  = state_for(states, names.draft, live_now(loaded.document, names));
		const auto at     = std::ranges::find(state.photos, key, &album_photo::key);
		// A key no longer in the album (moved or removed in another tab, or
		// never there): nothing to move.
		if(at == state.photos.end())
		{
			return;
		}
		const auto from  = static_cast<std::size_t>(at - state.photos.begin());
		const auto count = state.photos.size();
		const auto to    = static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(count) - 1));
		if(to == from)
		{
			return;
		}
		const auto photo = *at;
		move_photo(state.photos, from, to);
		if(const auto refused =
		     refusal_of(m_host.write(std::move(states)), "The photo could not be moved. Try again in a moment.");
		   refused.has_value())
		{
			// Nothing moved: the grid still shows what is stored.
			m_host.report(*refused);
			return;
		}
		m_host.rebuilt();
		m_last_focus = prefix + "-album-photo-" + std::to_string(to + 1);
		ui::focus_in_place({m_last_focus, prefix + "-album-photos"});
		m_host.announce("Moved " + album_photo_name(photo) + " to position " + std::to_string(to + 1) + " of " +
		                  std::to_string(count) + ".",
		                {});
	}

	void album_draft_editor::build(Wt::WContainerWidget* const parent, const album_block& block)
	{
		auto* const album = parent->addNew<Wt::WContainerWidget>();
		album->setStyleClass("album-photos");
		// The block a Used in link lands on (robot_gallery_anchor for the
		// robot editor's prefix).
		album->setId(block.prefix + "-album");
		ui::add_heading(album, heading_tag(block.heading_level), "Photos in this album");

		auto* const list = album->addNew<Wt::WContainerWidget>();
		list->setId(block.prefix + "-album-photos");
		list->setStyleClass("album-editor");
		m_grids[block.prefix]       = list;
		m_photo_paths[block.prefix] = block.photo_path;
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
				  m_adds[block.prefix] = add;
			  },
			  [this, block, coach](Wt::WContainerWidget* const host) { build_form(host, block, coach); });
		}
	}

	std::set<std::string> album_draft_editor::visible_keys() const
	{
		return may_edit_content(m_ctx.session) ? std::set<std::string>{} : drafter_visible_keys(m_ctx);
	}

	bool album_draft_editor::withheld(const std::set<std::string>& visible, const std::string& key) const
	{
		return !may_edit_content(m_ctx.session) && !visible.contains(key);
	}

	std::string album_draft_editor::thumb_url(const media::manifest_document& doc, const std::string& key) const
	{
		if(const auto asset = std::ranges::find(doc.assets, key, &asset_entry::key); asset != doc.assets.end())
		{
			// No public address yet: an unfinished upload.
			if(media::is_pending_path(asset->path))
			{
				return {};
			}
			auto path = asset->path;
			// The smaller copy, only when the scan found it on disk.
			if(const auto record = m_ctx.media.find_asset(key); record.has_value() && record->small_copy)
			{
				if(const auto copy = media::small_copy_path(path); copy.has_value())
				{
					path = *copy;
				}
			}
			return std::string{paths::media_prefix} + path;
		}
		if(const auto photo = m_ctx.tray.find_by_key(key); photo.has_value())
		{
			return std::string{paths::unlisted_prefix} + "tray/" + photo->file;
		}
		return {};
	}

	std::vector<album_photo> album_draft_editor::current_photos(const media::loaded_manifest& loaded,
	                                                            const album_names&            names) const
	{
		const auto& doc = loaded.document;
		// Rebased on the live album now: the grid holds what Publish would
		// (a photo added live since appears, one removed live goes, an
		// untouched photo shows live's caption and words), and every edit
		// rebases the same way (state_for) before counting positions.
		const auto states = m_host.states();
		auto       live   = live_now(doc, names);
		if(const auto state = std::ranges::find(states, names.draft, &album_state::album); state != states.end())
		{
			return loaded.parse_failed ? state->photos : rebased(*state, live).photos;
		}
		return live;
	}

	void album_draft_editor::render_photos(Wt::WContainerWidget* const list, const std::string& prefix,
	                                       const album_names& names)
	{
		list->clear();
		std::erase_if(m_tiles, [&prefix](const auto& entry) { return entry.first.first == prefix; });
		m_names[prefix]       = names;
		const bool may_change = may_draft(m_ctx.session);
		// Always one of the two: Wt cannot remove an attribute.
		list->setAttributeValue("data-album-editor", Wt::WString::fromUTF8(prefix));
		list->setAttributeValue("data-drag", may_change ? "on" : "off");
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
		const auto& doc = loaded.document;

		// The album as this copy has it: its state's photos in order, each
		// new since its base marked; what its base held and it removed is
		// listed under the grid. With no state, the live album.
		// Rebased on the live album now, as current_photos is.
		auto       states = m_host.states();
		const auto state  = std::ranges::find(states, names.draft, &album_state::album);
		const bool has    = state != states.end();
		if(has)
		{
			*state = rebased(*state, live_now(doc, names));
		}
		std::vector<album_photo> photos = has ? state->photos : live_now(doc, names);
		std::vector<album_photo> removed;
		if(has)
		{
			for(const auto& photo: state->base)
			{
				if(!std::ranges::contains(state->photos, photo.key, &album_photo::key))
				{
					removed.push_back(photo);
				}
			}
		}

		// Without administer_site, only what drafter_visible_keys names
		// (drafts spec §5): any other photo is a numbered stand-in, with no
		// picture, key or caption — an album nothing published shows can
		// hold a staff photo as well as any other.
		const auto visible = visible_keys();
		if(photos.empty())
		{
			ui::add_paragraph(list, "No photos in this album yet.");
		}
		else
		{
			// What each tile shows, worked out once for both forms.
			struct tile_data
			{
				album_photo photo;
				std::string url;
				bool        added{false};
				bool        gone{false};
				bool        withheld{false};
			};
			std::vector<tile_data> tiles;
			for(const auto& photo: photos)
			{
				const auto in_list = std::ranges::find(doc.assets, photo.key, &asset_entry::key) != doc.assets.end();
				const auto url     = thumb_url(doc, photo.key);
				tiles.push_back({.photo    = photo,
				                 .url      = url,
				                 .added    = has && !std::ranges::contains(state->base, photo.key, &album_photo::key),
				                 .gone     = url.empty() && !in_list,
				                 .withheld = withheld(visible, photo.key)});
			}

			// The grid, drawn whole into a container of its own: with
			// JavaScript each tile is a button, which Wt 4.15 can only create
			// inside a container that is itself new (its subtree goes as
			// innerHTML), so the Ajax upgrade replaces the whole grid, never a
			// tile inside a list item it already drew.
			const auto photo_path = m_photo_paths[prefix];
			const auto draw       = [this, tiles, prefix, names, photo_path](Wt::WContainerWidget* const host,
                                                                 const bool                  scripted) {
        auto* const grid = host->addNew<Wt::WContainerWidget>();
        grid->setHtmlTagName("ul");
        grid->setStyleClass("album-grid");
        const auto count = tiles.size();
        for(std::size_t i = 0; i < count; ++i)
        {
          const auto& t      = tiles[i];
          const auto  number = std::to_string(i + 1);
          const auto  id     = prefix + "-album-photo-" + number;
          auto* const li     = grid->addNew<Wt::WContainerWidget>();
          li->setHtmlTagName("li");
          if(t.withheld)
          {
            auto* const stand_in = li->addNew<Wt::WContainerWidget>();
            stand_in->setId(id);
            stand_in->setStyleClass("album-tile album-tile-withheld");
            ui::add_text(stand_in, number, "album-tile-number");
            ui::add_text(stand_in, "Photo not shown to you", "album-tile-stand-in");
            continue;
          }

          Wt::WContainerWidget* tile = nullptr;
          if(scripted)
          {
            tile = ui::add_container_button(li, ui::button_family::tile);
            tile->setAttributeValue("aria-label", Wt::WString::fromUTF8(album_photo_name(t.photo) + ", photo " +
						                                                                  number + " of " + std::to_string(count)));
            tile->setAttributeValue("aria-haspopup", "dialog");
            tile->clicked().connect(this,
						                              [this, prefix, names, key = t.photo.key] { open_popup(prefix, names, key); });
            m_tiles[{prefix, t.photo.key}] = tile;
          }
          else if(photo_path)
          {
            // Without JavaScript: a link to the photo's own page,
            // named as the button is.
            auto* const link = li->addNew<Wt::WAnchor>(ui::page_link(photo_path(i + 1)));
            link->setStyleClass("album-tile");
            link->setAttributeValue("aria-label", Wt::WString::fromUTF8(album_photo_name(t.photo) + ", photo " +
						                                                                  number + " of " + std::to_string(count)));
            tile = link;
          }
          else
          {
            // A box of its own, never the button: only the box carries the class.
            auto* const box = li->addNew<Wt::WContainerWidget>();
            box->setStyleClass("album-tile");
            tile = box;
          }
          tile->setId(id);
          tile->setAttributeValue("data-album-key", Wt::WString::fromUTF8(t.photo.key));

          std::vector<std::string> described;
          ui::add_text(tile, number, "album-tile-number")->setAttributeValue("aria-hidden", "true");
          if(!t.url.empty())
          {
            // alt="": the caption (or key) is the tile's text beneath.
            auto* const picture = tile->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, t.url}, "");
            picture->setStyleClass("album-tile-thumb");
            picture->setAttributeValue("loading", "lazy");
          }
          else
          {
            // Words in a picture's place, never a broken image.
            auto* const blank = tile->addNew<Wt::WContainerWidget>();
            blank->setStyleClass("album-tile-thumb album-tile-blank");
            auto* const words =
              ui::add_text(blank, t.gone ? "This image was deleted" : "No picture yet", "album-tile-stand-in");
            if(t.gone)
            {
              words->setId(id + "-gone");
              described.push_back(id + "-gone");
            }
          }
          ui::add_text(tile, album_photo_name(t.photo), "album-tile-caption");
          if(t.added)
          {
            // In words: what is pending is not a colour.
            ui::add_text(tile, "Added, not on the site yet", "album-change-tag")->setId(id + "-added");
            described.push_back(id + "-added");
          }
          if((scripted || photo_path) && !described.empty())
          {
            // What the name leaves out: its own visible words, said after it.
            tile->setAttributeValue("aria-describedby", Wt::WString::fromUTF8(text::join(described, " ")));
          }
        }
			};
			list->addNew<ui::scripted_slot>([draw](Wt::WContainerWidget* const host) { draw(host, true); },
			                                [draw](Wt::WContainerWidget* const host) { draw(host, false); });
		}

		if(!removed.empty())
		{
			const auto  n       = removed.size();
			const auto  summary = n == 1 ? std::string{"1 photo removed, still on the site until published"}
			                             : std::to_string(n) + " photos removed, still on the site until published";
			auto* const body    = ui::add_disclosure(list, prefix + "-album-removed", "album-removed", summary, false);
			auto* const ul      = body->addNew<Wt::WContainerWidget>();
			ul->setHtmlTagName("ul");
			ul->setStyleClass("album-removed-list");
			for(std::size_t i = 0; i < n; ++i)
			{
				const auto& photo = removed[i];
				auto* const li    = ul->addNew<Wt::WContainerWidget>();
				li->setHtmlTagName("li");
				if(withheld(visible, photo.key))
				{
					ui::add_text(li, "Photo not shown to you");
					continue;
				}
				const auto name = album_photo_name(photo);
				ui::add_text(li, name, "album-removed-name");
				if(may_change)
				{
					auto* const undo =
					  ui::add_button(li, "Undo", ui::button_kind::secondary, prefix + "-album-undo-" + std::to_string(i + 1),
					                 ui::button_size::small);
					undo->setAttributeValue("aria-label", Wt::WString::fromUTF8("Undo removing " + name));
					undo->clicked().connect([this, prefix, names, key = photo.key] { undo_removal(prefix, names, key); });
				}
			}
		}
	}

	// ── The photo popup ─────────────────────────────────────────────────────

	void album_draft_editor::open_popup(const std::string& prefix, const album_names& names, const std::string& key)
	{
		// The sign-in first: the popup shows what the image list holds.
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		m_open = open_photo{.prefix = prefix, .names = names, .key = key};
		fill_popup();
		if(!m_open.has_value())
		{
			return;
		}
		m_popups.photo.open();
	}

	void album_draft_editor::fill_popup()
	{
		auto* const content = m_popups.photo.content();
		content->clear();
		m_position = nullptr;
		m_strip    = nullptr;
		m_status   = nullptr;
		m_caption  = nullptr;
		m_remove   = nullptr;
		m_first = m_earlier = m_later = m_last = nullptr;

		const auto loaded = m_ctx.manifest.load();
		const auto photos = current_photos(loaded, m_open->names);
		const auto at     = std::ranges::find(photos, m_open->key, &album_photo::key);
		if(at == photos.end() || withheld(visible_keys(), m_open->key))
		{
			m_open.reset();
			m_host.report("That photo is no longer in this album.");
			return;
		}
		const auto& photo = *at;
		m_popups.photo.set_title(album_photo_name(photo));

		auto* const body = content->addNew<Wt::WContainerWidget>();
		body->setStyleClass("album-photo-popup");
		draw_photo(body, photo, loaded.document, false);
		refresh_position(photos);
		// A form rebuilt: nothing typed in it is waiting.
		if(auto* const app = Wt::WApplication::instance(); app != nullptr)
		{
			app->doJavaScript("window.ntrWorkingCopy&&ntrWorkingCopy.reset('album-photo-form');");
		}
	}

	void album_draft_editor::draw_photo(Wt::WContainerWidget* const body, const album_photo& photo,
	                                    const media::manifest_document& doc, const bool page)
	{
		m_position = nullptr;
		m_strip    = nullptr;
		m_status   = nullptr;
		m_caption  = nullptr;
		m_remove   = nullptr;
		m_question = nullptr;
		m_first = m_earlier = m_later = m_last = nullptr;

		// The photo, its key and its file name.
		auto* const figure = body->addNew<Wt::WContainerWidget>();
		figure->setStyleClass("album-photo-figure");
		const auto asset = std::ranges::find(doc.assets, photo.key, &asset_entry::key);
		const auto url   = thumb_url(doc, photo.key);
		if(!url.empty())
		{
			auto* const picture = figure->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, "");
			picture->setStyleClass("album-photo-picture");
		}
		else
		{
			auto* const blank = figure->addNew<Wt::WContainerWidget>();
			blank->setStyleClass("album-photo-picture album-tile-blank");
			ui::add_text(blank, asset != doc.assets.end() ? "No picture yet" : "This image was deleted",
			             "album-tile-stand-in");
		}
		ui::add_text(figure, photo.key, "album-photo-key")->setId("album-photo-key");
		std::string file;
		if(asset != doc.assets.end())
		{
			file = asset->path.substr(asset->path.rfind('/') + 1);
		}
		else if(const auto tray = m_ctx.tray.find_by_key(photo.key); tray.has_value())
		{
			file = tray->file;
		}
		if(!file.empty() && file != photo.key)
		{
			ui::add_text(figure, file, "album-photo-file");
		}

		auto* const side = body->addNew<Wt::WContainerWidget>();
		side->setStyleClass("album-photo-side");

		// Where it sits: the sentence, the strip, the four moves.
		auto* const position = side->addNew<Wt::WContainerWidget>();
		position->setStyleClass("album-position");
		position->setAttributeValue("role", "group");
		position->setAttributeValue("aria-labelledby", "album-photo-position");
		m_strip = position->addNew<Wt::WContainerWidget>();
		m_strip->setId("album-photo-strip");
		m_strip->setStyleClass("album-strip");
		// The sentence says it in words.
		m_strip->setAttributeValue("aria-hidden", "true");
		m_position = ui::add_paragraph(position, "", "album-position-sentence");
		m_position->setId("album-photo-position");
		auto* const moves = position->addNew<Wt::WContainerWidget>();
		moves->setStyleClass("album-moves");
		const auto add_move = [this, moves](std::string_view label, const std::string& id, move_to where) {
			auto* const button = ui::add_button(moves, label, ui::button_kind::secondary, id, ui::button_size::small);
			button->clicked().connect(this, [this, where] { move(where); });
			return button;
		};
		m_first   = add_move("First", "album-photo-first", move_to::first);
		m_earlier = add_move("Move earlier", "album-photo-earlier", move_to::earlier);
		m_later   = add_move("Move later", "album-photo-later", move_to::later);
		m_last    = add_move("Last", "album-photo-last", move_to::last);
		// The popup's own: the editor's live region sits behind the modal.
		m_status = add_live_region(side);
		m_status->setId("album-photo-status");
		m_status->setStyleClass("album-photo-status visually-hidden");

		Wt::WContainerWidget* form = nullptr;
		if(page)
		{
			// Without JavaScript: plain fields, stored by Save.
			form = side->addNew<Wt::WContainerWidget>();
			form->setId("album-photo-form");
		}
		else
		{
			// The caption and the photo's words in this album, stored as
			// typed (the working copy's usual store): Done and Close lose
			// nothing, so closing asks nothing (data-dialog-ignore).
			auto* const working = side->addNew<working_form>();
			ui::track_working(working, "album-photo-form");
			working->setAttributeValue("data-dialog-ignore", "1");
			working->define_store_function();
			working->store_requested().connect(this, [this](int seq) { store_from_popup(seq); });
			form = working;
		}
		form->setStyleClass("album-photo-form");
		const auto caption =
		  add_form_field(form, "album-photo-caption", "Caption", std::make_unique<Wt::WLineEdit>(), false);
		caption.control->setValueText(Wt::WString::fromUTF8(photo.caption));
		m_caption = caption.control;
		m_words   = add_place_fields(form, "album-photo");
		m_words.set(photo.words);

		auto* const actions = ui::add_form_actions(side);
		if(page)
		{
			auto* const save =
			  ui::add_button(ui::add_form_actions(form), "Save", ui::button_kind::primary, "album-photo-save");
			save->clicked().connect(this, [this] { save_page_fields(); });
		}
		if(may_draft(m_ctx.session))
		{
			// At the row's far left, apart from Done (ui::add_form_actions).
			m_remove = ui::add_button(ui::form_actions_start(actions), "Remove from album", ui::button_kind::destructive,
			                          "album-photo-remove");
			if(page)
			{
				m_remove->clicked().connect(this, [this] { ask_remove_in_place(); });
			}
			else
			{
				m_remove->setAttributeValue("aria-haspopup", "dialog");
				m_remove->clicked().connect(this, [this] { ask_remove(); });
			}
		}
		if(page)
		{
			// The question, in place, under the button that asked it.
			m_question = side->addNew<Wt::WContainerWidget>();
			m_question->setStyleClass("album-photo-question");
			const auto back_url = ui::bookmark_url(m_page->back_path) +
			                      (m_page->back_anchor.empty() ? std::string{} : "#" + m_page->back_anchor);
			auto* const back = side->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::Url, back_url));
			back->setId("album-photo-back");
			back->setStyleClass("album-photo-back");
			ui::set_plain_text(back->addNew<Wt::WText>(), "Back to the editor");
			return;
		}
		auto* const done = ui::add_button(actions, "Done", ui::button_kind::primary, "album-photo-done");
		done->setAttributeValue("data-dialog-action", "request-close");
	}

	void album_draft_editor::refresh_position(const std::vector<album_photo>& photos)
	{
		if(!m_open.has_value() || m_position == nullptr)
		{
			return;
		}
		const auto loaded  = m_ctx.manifest.load();
		const auto visible = visible_keys();
		// A photo the viewer may not see is named by what they may know.
		auto named = photos;
		for(auto& photo: named)
		{
			if(withheld(visible, photo.key))
			{
				photo.caption = "Photo not shown to you";
			}
		}
		const auto at    = std::ranges::find(photos, m_open->key, &album_photo::key);
		const auto index = static_cast<std::size_t>(at - photos.begin());
		const auto count = photos.size();
		ui::set_plain_text(m_position, position_sentence(named, index));

		m_strip->clear();
		for(std::size_t i = 0; i < count; ++i)
		{
			const auto url =
			  withheld(visible, photos[i].key) ? std::string{} : thumb_url(loaded.document, photos[i].key);
			Wt::WWebWidget* cell = nullptr;
			if(url.empty())
			{
				cell = m_strip->addNew<Wt::WContainerWidget>();
				cell->setStyleClass("album-strip-cell album-strip-blank");
			}
			else
			{
				cell = m_strip->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, "");
				cell->setStyleClass("album-strip-cell");
			}
			if(i == index)
			{
				cell->addStyleClass("is-current");
			}
		}

		const bool not_first = index > 0;
		const bool not_last  = index + 1 < count;
		m_first->setEnabled(not_first);
		m_earlier->setEnabled(not_first);
		m_later->setEnabled(not_last);
		m_last->setEnabled(not_last);
	}

	void album_draft_editor::popup_says(const std::string& words, const bool problem)
	{
		if(m_status != nullptr)
		{
			// A move's "Position N of M." repeats the sentence on screen, so
			// it is heard, not shown; a refusal is shown as well.
			m_status->setStyleClass(problem ? "album-photo-status album-photo-problem"
			                                : "album-photo-status visually-hidden");
			ui::set_plain_text(m_status, words);
		}
	}

	bool album_draft_editor::popup_may_write(const std::string& verb)
	{
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		if(!m_host.may_write(verb))
		{
			const auto said = m_host.said ? m_host.said() : std::string{};
			popup_says(said.empty() ? "Nothing was " + verb + "." : said);
			return false;
		}
		return true;
	}

	std::optional<std::string> album_draft_editor::refusal_of(const album_write& written,
	                                                          const std::string& failed) const
	{
		if(written.refusal.has_value())
		{
			return written.refusal;
		}
		switch(written.saved)
		{
		case draft_save::stale:
			return std::string{other_tab_words};
		// A store checks no tray photo: never photo_gone.
		case draft_save::failed:
		case draft_save::photo_gone:
			return failed;
		case draft_save::saved:
			break;
		}
		return std::nullopt;
	}

	void album_draft_editor::return_to_tile()
	{
		if(!m_open.has_value())
		{
			return;
		}
		if(const auto tile = m_tiles.find({m_open->prefix, m_open->key}); tile != m_tiles.end() && tile->second)
		{
			m_popups.photo.return_focus_to(*tile->second);
		}
	}

	void album_draft_editor::move(const move_to where)
	{
		if(!m_open.has_value() || !popup_may_write("moved"))
		{
			return;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			popup_says("The image list could not be read, so nothing was moved.");
			return;
		}
		const auto names  = m_open->names;
		auto       states = m_host.states();
		auto&      state  = state_for(states, names.draft, live_now(loaded.document, names));
		const auto at     = std::ranges::find(state.photos, m_open->key, &album_photo::key);
		if(at == state.photos.end())
		{
			popup_says("That photo is no longer in this album.");
			return;
		}
		const auto  from  = static_cast<std::size_t>(at - state.photos.begin());
		const auto  count = state.photos.size();
		std::size_t to    = from;
		switch(where)
		{
		case move_to::first:
			to = 0;
			break;
		case move_to::earlier:
			to = from == 0 ? 0 : from - 1;
			break;
		case move_to::later:
			to = std::min(from + 1, count - 1);
			break;
		case move_to::last:
			to = count - 1;
			break;
		}
		if(to == from)
		{
			return;
		}
		move_photo(state.photos, from, to);
		if(const auto refused =
		     refusal_of(m_host.write(std::move(states)), "The photo could not be moved. Try again in a moment.");
		   refused.has_value())
		{
			// Nothing moved: the screen still shows what is stored.
			popup_says(*refused);
			return;
		}
		if(m_page.has_value())
		{
			// The photo's page is its place: the page at its new one.
			const auto page = *m_page;
			page.go(page.block.photo_path(to + 1), {});
			return;
		}
		m_host.rebuilt();
		return_to_tile();
		const auto photos = current_photos(m_ctx.manifest.load(), names);
		refresh_position(photos);
		popup_says("Position " + std::to_string(to + 1) + " of " + std::to_string(photos.size()) + ".", false);

		// The focus stays on the button pressed, or, at an end, goes to the
		// one that moves the other way.
		const bool  toward_start = where == move_to::first || where == move_to::earlier;
		const auto* pressed      = where == move_to::first     ? m_first
		                           : where == move_to::earlier ? m_earlier
		                           : where == move_to::later   ? m_later
		                                                       : m_last;
		const auto* target       = pressed->isEnabled() ? pressed : toward_start ? m_later : m_earlier;
		m_last_focus             = target->id();
		ui::focus_in_place({m_last_focus});
	}

	void album_draft_editor::store_from_popup(const int seq)
	{
		static const std::string form_id = "album-photo-form";
		if(!m_open.has_value() || m_caption == nullptr)
		{
			answer_working_store(form_id, seq, store_outcome::unchanged);
			return;
		}
		// Signed out: the tab is already on /members; nothing may follow.
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(!m_host.may_write("saved"))
		{
			const auto said = m_host.said ? m_host.said() : std::string{};
			popup_says(said.empty() ? std::string{working_failed_words} : said);
			answer_working_store(form_id, seq, store_outcome::failed);
			return;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			popup_says(std::string{working_failed_words});
			answer_working_store(form_id, seq, store_outcome::failed);
			return;
		}
		const auto names  = m_open->names;
		auto       states = m_host.states();
		auto&      state  = state_for(states, names.draft, live_now(loaded.document, names));
		const auto at     = std::ranges::find(state.photos, m_open->key, &album_photo::key);
		if(at == state.photos.end())
		{
			popup_says("That photo is no longer in this album.");
			answer_working_store(form_id, seq, store_outcome::unchanged);
			return;
		}
		const auto before = *at;
		at->caption       = text::trim_copy(m_caption->valueText().toUTF8());
		at->words         = m_words.get();
		if(*at == before)
		{
			answer_working_store(form_id, seq, store_outcome::unchanged);
			return;
		}
		const auto written = m_host.write(std::move(states));
		if(const auto refused = refusal_of(written, std::string{working_failed_words}); refused.has_value())
		{
			popup_says(*refused);
			answer_working_store(form_id, seq,
			                     written.saved == draft_save::stale ? store_outcome::other_tab : store_outcome::failed);
			return;
		}
		answer_working_store(form_id, seq, store_outcome::stored);
		// The tile's name follows the caption.
		m_host.rebuilt();
		return_to_tile();
	}

	void album_draft_editor::ask_remove()
	{
		if(!m_open.has_value() || m_remove == nullptr)
		{
			return;
		}
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto loaded = m_ctx.manifest.load();
		const auto photos = current_photos(loaded, m_open->names);
		const auto at     = std::ranges::find(photos, m_open->key, &album_photo::key);
		const auto name   = at == photos.end() ? m_open->key : album_photo_name(*at);
		// A photo these changes added is not on the site: it only leaves them.
		const bool on_site = photo_on_site(loaded, m_open->names, m_open->key);
		m_popups.confirm.ask(ui::confirmation{.question     = "Remove " + name + " from this album?",
		                                      .explanation  = on_site ? "It stays on the site until the " +
                                                                     m_host.kind_noun + " is published."
		                                                              : std::string{"It isn't on the site yet."},
		                                      .safe_label   = "Keep it",
		                                      .action_label = "Remove",
		                                      .action_kind  = ui::button_kind::destructive,
		                                      .id           = "album-remove",
		                                      .on_confirm   = [this](const std::string&) { remove_open_photo(); }},
		                     *m_remove);
	}

	void album_draft_editor::remove_open_photo()
	{
		if(!m_open.has_value() || !popup_may_write("removed"))
		{
			return;
		}
		const auto open = *m_open;
		if(withheld(visible_keys(), open.key))
		{
			popup_says("That photo is not one you can remove here.");
			return;
		}
		std::string message;
		if(const auto refused = take_out(open.names, open.key, message); refused.has_value())
		{
			popup_says(*refused);
			return;
		}
		m_open.reset();
		if(m_page.has_value())
		{
			// Its page is gone with it: back to the editor, which says so.
			const auto page = *m_page;
			m_host.announce(message, {});
			page.go(page.back_path, page.back_anchor);
			return;
		}
		m_host.rebuilt();
		// The tile is gone: this album's Add, else its grid.
		Wt::WWidget* target = nullptr;
		if(const auto add = m_adds.find(open.prefix); add != m_adds.end() && add->second)
		{
			target = add->second.get();
		}
		else if(const auto grid = m_grids.find(open.prefix); grid != m_grids.end() && grid->second)
		{
			target = grid->second.get();
		}
		if(target != nullptr)
		{
			m_popups.confirm.return_focus_to(*target);
			m_popups.photo.return_focus_to(*target);
		}
		m_popups.photo.close();
		m_host.announce(message, {});
	}

	void album_draft_editor::undo_removal(const std::string& prefix, const album_names& names,
	                                      const std::string& key)
	{
		if(!m_host.may_write("changed"))
		{
			return;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			m_host.report("The image list could not be read, so nothing was put back.");
			return;
		}
		auto states = m_host.states();
		if(!std::ranges::contains(states, names.draft, &album_state::album))
		{
			m_host.report("That photo is no longer removed here.");
			return;
		}
		// Deleted since the grid was drawn: its words (kept for this Undo)
		// describe a photo that is gone.
		if(!still_an_image(loaded, key))
		{
			m_host.report(std::string{deleted_photo_words});
			return;
		}
		// Rebased, as the grid drew it: positions count in what it showed.
		auto&      rebased_state = state_for(states, names.draft, live_now(loaded.document, names));
		const auto state         = &rebased_state;
		const auto in_base       = std::ranges::find(state->base, key, &album_photo::key);
		if(in_base == state->base.end() || std::ranges::contains(state->photos, key, &album_photo::key))
		{
			m_host.report("That photo is no longer removed here.");
			return;
		}
		// Back at its place in the album, clamped to the list's length.
		const auto at    = std::min(static_cast<std::size_t>(in_base - state->base.begin()), state->photos.size());
		const auto photo = *in_base;
		state->photos.insert(state->photos.begin() + static_cast<std::ptrdiff_t>(at), photo);
		const auto count = state->photos.size();
		if(const auto refused =
		     refusal_of(m_host.write(std::move(states)), "The photo could not be put back. Try again in a moment.");
		   refused.has_value())
		{
			m_host.report(*refused);
			return;
		}
		m_host.rebuilt();
		ui::focus_in_place({prefix + "-album-photo-" + std::to_string(at + 1), prefix + "-album-photos"});
		m_host.announce(album_photo_name(photo) + " is back in the album, at position " + std::to_string(at + 1) +
		                  " of " + std::to_string(count) + ".",
		                {});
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
			// What an SVG's cleaner removed is a note that stays.
			m_host.announce("Added to your changes. It goes on the site when the " + m_host.kind_noun + " is published.",
			                *removed);
		});
	}

	void album_draft_editor::build_form(Wt::WContainerWidget* const host, const album_block& block, const bool coach)
	{
		const auto& prefix = block.prefix;
		auto* const form   = host->addNew<Wt::WContainerWidget>();
		form->setId(prefix + "-album-new");
		form->setStyleClass("album-new-form");
		ui::add_heading(form, heading_tag(block.heading_level + 1), "Add an image to this album");
		const auto key =
		  add_form_field(form, prefix + "-album-new-key", "Image key", std::make_unique<Wt::WLineEdit>(), false);
		// Where a key comes from, behind the label's "?".
		ui::add_field_help(key, "Image key",
		                   coach ? "Type the key of an image in the image list or a photo in the tray. Every image's "
		                           "key is shown on the Media screen."
		                         : "Type the key of a photo in the tray (the Photos tab shows each one's key) or of "
		                           "an image the site already shows.");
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
		m_host.announce("Added to your changes. It goes on the site when the " + m_host.kind_noun + " is published.",
		                {});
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
		if(in_base != state.base.end() && !still_an_image(loaded, made.key))
		{
			refuse(std::string{deleted_photo_words});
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

	bool album_draft_editor::photo_on_site(const media::loaded_manifest& loaded, const album_names& names,
	                                       const std::string& key) const
	{
		if(!loaded.parse_failed)
		{
			return std::ranges::contains(live_now(loaded.document, names), key, &album_photo::key);
		}
		// Unread: the copy's base, as it last saw the live album.
		const auto states = m_host.states();
		const auto state  = std::ranges::find(states, names.draft, &album_state::album);
		return state == states.end() || std::ranges::contains(state->base, key, &album_photo::key);
	}

	bool album_draft_editor::still_an_image(const media::loaded_manifest& loaded, const std::string& key) const
	{
		return std::ranges::contains(loaded.document.assets, key, &asset_entry::key) ||
		       m_ctx.tray.find_by_key(key).has_value();
	}

	bool album_draft_editor::removed_in_draft(const album_names& names, const std::string& key) const
	{
		const auto states = m_host.states();
		const auto state  = std::ranges::find(states, names.draft, &album_state::album);
		return state != states.end() && std::ranges::contains(state->base, key, &album_photo::key) &&
		       !std::ranges::contains(state->photos, key, &album_photo::key);
	}

	std::optional<std::string> album_draft_editor::take_out(const album_names& names, const std::string& key,
	                                                        std::string& message)
	{
		const auto loaded = m_ctx.manifest.load();
		auto       states = m_host.states();
		// Unread, the live album would read as empty, and finding the state
		// rebases it on that (state_for).
		if(loaded.parse_failed)
		{
			return std::string{"The image list could not be read, so nothing was removed."};
		}
		auto&      state   = state_for(states, names.draft, live_now(loaded.document, names));
		const bool in_base = std::ranges::contains(state.base, key, &album_photo::key);
		if(!std::ranges::contains(state.photos, key, &album_photo::key))
		{
			return std::string{in_base ? "That photo is already removed here."
			                           : "That photo is no longer in this album."};
		}
		std::erase_if(state.photos, [&key](const album_photo& p) { return p.key == key; });
		// Added in these changes: taking it out undoes the add, its words
		// with it.
		message = in_base ? "Removed from the album in your changes. It leaves the site when the " + m_host.kind_noun +
		                      " is published."
		                  : "Taken out of your changes.";
		return refusal_of(m_host.write(std::move(states)), "The photo could not be removed. Try again in a moment.");
	}

	// ── The photo's own page (without JavaScript) ───────────────────────────

	bool album_draft_editor::build_photo_page(Wt::WContainerWidget* const parent, const photo_page& page)
	{
		m_open.reset();
		m_page.reset();
		const auto names = page.block.names();
		if(names.draft.empty() || page.n == 0 || !page.block.photo_path)
		{
			return false;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			ui::add_paragraph(parent,
			                  "The image list (media/manifest.json) could not be read, so this photo cannot be shown.");
			return true;
		}
		const auto photos = current_photos(loaded, names);
		// Past the end, or a photo the viewer may not see: no such page.
		if(page.n > photos.size() || withheld(visible_keys(), photos[page.n - 1].key))
		{
			return false;
		}
		const auto& photo = photos[page.n - 1];
		m_open            = open_photo{.prefix = page.block.prefix, .names = names, .key = photo.key};
		m_page            = page;

		auto* const body = parent->addNew<Wt::WContainerWidget>();
		body->setId("album-photo-page");
		body->setStyleClass("album-photo-page");
		ui::add_heading(body, "h3", album_photo_name(photo))->setId("album-photo-heading");
		auto* const content = body->addNew<Wt::WContainerWidget>();
		content->setStyleClass("album-photo-popup");
		draw_photo(content, photo, loaded.document, true);
		refresh_position(photos);
		// Said on the page: there is no popup for it to sit behind.
		m_status->setStyleClass("album-photo-status");
		return true;
	}

	void album_draft_editor::save_page_fields()
	{
		if(!m_open.has_value() || !m_page.has_value() || m_caption == nullptr || !popup_may_write("saved"))
		{
			return;
		}
		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			popup_says("The image list could not be read, so nothing was saved.");
			return;
		}
		const auto names  = m_open->names;
		auto       states = m_host.states();
		auto&      state  = state_for(states, names.draft, live_now(loaded.document, names));
		const auto at     = std::ranges::find(state.photos, m_open->key, &album_photo::key);
		if(at == state.photos.end())
		{
			popup_says("That photo is no longer in this album.");
			return;
		}
		const auto before = *at;
		at->caption       = text::trim_copy(m_caption->valueText().toUTF8());
		at->words         = m_words.get();
		if(*at == before)
		{
			popup_says("Nothing changed.", false);
			return;
		}
		if(const auto refused = refusal_of(m_host.write(std::move(states)), std::string{working_failed_words});
		   refused.has_value())
		{
			popup_says(*refused);
			return;
		}
		// The page again, as stored, and the screen's summary says so.
		m_host.rebuilt();
		m_host.announce("Saved.", {});
	}

	void album_draft_editor::ask_remove_in_place()
	{
		if(!m_open.has_value() || m_question == nullptr)
		{
			return;
		}
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto loaded  = m_ctx.manifest.load();
		const auto photos  = current_photos(loaded, m_open->names);
		const auto at      = std::ranges::find(photos, m_open->key, &album_photo::key);
		const auto name    = at == photos.end() ? m_open->key : album_photo_name(*at);
		const bool on_site = photo_on_site(loaded, m_open->names, m_open->key);
		m_question->clear();
		auto* const question = m_question;
		ui::add_inline_confirmation(question,
		                            ui::confirmation{.question     = "Remove " + name + " from this album?",
		                                             .explanation  = on_site ? "It stays on the site until the " +
                                                                            m_host.kind_noun + " is published."
		                                                                     : std::string{"It isn't on the site yet."},
		                                             .safe_label   = "Keep it",
		                                             .action_label = "Remove",
		                                             .action_kind  = ui::button_kind::destructive,
		                                             .id           = "album-remove",
		                                             .on_confirm = [this](const std::string&) { remove_open_photo(); },
		                                             .on_cancel =
		                                               [question] {
			                                               auto* const holder = question;
			                                               holder->clear();
		                                               }},
		                            ui::inline_focus::safe);
	}
} // namespace admin
