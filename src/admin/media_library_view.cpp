#include "media_library_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WImage.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/media_editor.hpp"
#include "admin/media_library.hpp"
#include "admin/media_worklist.hpp"
#include "admin/revocation.hpp"
#include "admin/upload_form.hpp"
#include "attendance/team_clock.hpp"
#include "media/file_types.hpp"
#include "media/media_store.hpp"
#include "media/small_copy.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/external_links.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/status_region.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view image_segment = "/image/";
		constexpr std::string_view new_segment   = "/new";

		enum class library_mode
		{
			// The grid, with its search, chips and sort.
			list,
			// /admin/media/new: the upload form on a page of its own.
			add,
			// /admin/media/image/<key>: one image's details on a page.
			image,
		};

		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const std::string& tag, const std::string& style)
		{
			auto* const element = parent->addNew<Wt::WContainerWidget>();
			element->setHtmlTagName(tag);
			if(!style.empty())
			{
				element->setStyleClass(style);
			}
			return element;
		}

		// To a library address: a redirect without JavaScript, so the address
		// bar names what the page now shows.
		void go_to(const std::string& path)
		{
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(path, true);
				return;
			}
			app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(path)));
		}

		// An image's public address, at full size or as its tile draws it (the
		// 800 px copy when the scan found one); empty for an unfinished upload,
		// which has none yet.
		std::string picture_url(const asset_entry& asset, bool small)
		{
			if(media::is_pending_path(asset.path))
			{
				return {};
			}
			auto path = asset.path;
			if(small && asset.small_copy)
			{
				if(const auto copy = media::small_copy_path(path); copy.has_value())
				{
					path = *copy;
				}
			}
			return std::string{paths::media_prefix} + path;
		}

		// "JPEG", "PNG", "WebP", "SVG", from the file's extension: the bytes
		// were judged when it was listed.
		std::string type_of(const std::string& path)
		{
			const auto dot = path.rfind('.');
			if(dot == std::string::npos)
			{
				return "Unknown";
			}
			auto ext = text::to_lower(std::string_view{path}.substr(dot + 1));
			if(ext == "jpg")
			{
				ext = "jpeg";
			}
			if(!media::is_image_extension(ext))
			{
				return "Unknown";
			}
			return std::string{media::type_label(ext)};
		}

		// How a use is named in "Used in": a working copy as someone's
		// unsaved changes, never its owner.
		std::string use_label(const image_reference& use)
		{
			constexpr std::string_view draft_word = "Draft of ";
			if(use.unsaved_copy && use.label.starts_with(draft_word))
			{
				return "Someone's unsaved changes to " + use.label.substr(draft_word.size());
			}
			return use.label;
		}

		// Where a use is changed: its editor, else (a draft) the draft's
		// editor; empty for an album nobody shows.
		std::string use_path(const image_reference& use)
		{
			if(!use.edit_path.empty())
			{
				return use.edit_path;
			}
			return use.kind == reference_kind::draft ? use.view_path : std::string{};
		}

		// A use's link: its editor, and the spot in it that uses the image
		// (editor_anchors.hpp) when there is one, for scroll_to_use.js. The
		// fragment goes after ui::bookmark_url, never on a bare bookmarkUrl.
		Wt::WLink use_link(const std::string& path, const std::string& anchor)
		{
			if(anchor.empty())
			{
				return ui::page_link(path);
			}
			return Wt::WLink{Wt::LinkType::Url, ui::bookmark_url(path) + "#" + anchor};
		}

		// "Alt: …", "Decorative" or "No description"; nothing for a draft,
		// whose words are its placements.
		std::string use_words(const image_reference& use)
		{
			if(!use.words.has_value())
			{
				return {};
			}
			if(use.words->decorative || !use.words->described())
			{
				return words_summary(*use.words);
			}
			return "Alt: " + text::trim_copy(use.words->alt_text);
		}

		class media_library_screen: public admin_shell
		{
		public:
			media_library_screen(const render_context& ctx, library_view view, library_mode mode, std::string key):
			  admin_shell{screen::media, "Media", access_of(ctx.session)},
			  m_ctx{ctx},
			  m_view{std::move(view)},
			  m_mode{mode},
			  m_page_key{std::move(key)}
			{
				addStyleClass("media-library");
				read_library();

				// Outside everything rebuilt: a message about what just
				// happened survives the rebuild it caused.
				attach_status("media-editor-summary");
				status().live()->setId("media-editor-live");

				// The popups, built with the screen: a <dialog> is not a tag Wt
				// can create in an Ajax update. Each is refilled per use.
				m_image_dialog = body()->addNew<ui::modal_dialog>("media-image-dialog", "Image");
				m_image_dialog->set_wide(true);
				m_add_dialog = body()->addNew<ui::modal_dialog>("media-add-dialog", "Add an image");
				// Delete…'s question, stacked over the image popup.
				m_confirm = body()->addNew<ui::confirm_popup>("media-confirm");

				m_host = body()->addNew<Wt::WContainerWidget>();
				if(!m_errors.empty())
				{
					// An empty list on a broken manifest reads as "the store is
					// empty", and a takedown processed in that state did not
					// apply — so this renders the error and NOTHING else.
					ui::add_paragraph(m_host, "The media manifest could not be read, so nothing here can be edited: " +
					                            text::join(m_errors, " "))
					  ->setId("media-load-error");
					return;
				}

				switch(m_mode)
				{
				case library_mode::list:
					build_list();
					break;
				case library_mode::add:
					build_add_page();
					break;
				case library_mode::image:
					build_image_page();
					break;
				}
			}

		private:
			// ── Reading ──────────────────────────────────────────────────

			// A fresh read of the image list and of everything that uses an
			// image, drafts and working copies included.
			void read_library()
			{
				auto loaded = m_ctx.manifest.load();
				m_errors    = loaded.errors;
				m_doc       = std::move(loaded.document);
				m_images.clear();
				if(!m_errors.empty())
				{
					return;
				}
				// The database's rows know which images have a smaller copy
				// on disk; the manifest never records it.
				for(auto& asset: m_doc.assets)
				{
					if(const auto record = m_ctx.media.find_asset(asset.key); record.has_value())
					{
						asset.small_copy = record->small_copy;
					}
				}
				m_images = library_images(m_doc, collect_image_references(m_ctx, m_doc), m_ctx.media_dir);
				library_sort_images(m_images, m_view.sort);
			}

			const library_image* find_image(const std::string& key) const
			{
				const auto found = std::ranges::find(m_images, key, [](const library_image& i) { return i.asset.key; });
				return found == m_images.end() ? nullptr : &*found;
			}

			std::vector<const library_image*> shown() const
			{
				std::vector<const library_image*> out;
				for(const auto& image: m_images)
				{
					if(library_matches(image, m_view.chip, m_view.query))
					{
						out.push_back(&image);
					}
				}
				return out;
			}

			// ── The list ─────────────────────────────────────────────────

			void build_list()
			{
				// With JavaScript a button that opens the upload popup;
				// without, a link to the same form as a page. Never both.
				heading_actions()
				  ->addNew<ui::scripted_slot>(
				    [this](Wt::WContainerWidget* slot) {
					    auto* const add = ui::add_button(slot, "+ Add an image", ui::button_kind::primary, "media-add");
					    add->setAttributeValue("aria-haspopup", "dialog");
					    add->clicked().connect([this, add] { open_add(*add); });
				    },
				    [](Wt::WContainerWidget* slot) {
					    auto* const add = slot->addNew<Wt::WAnchor>(
					      ui::page_link(std::string{path_for(screen::media)} + std::string{new_segment}));
					    ui::set_plain_text(add, "+ Add an image");
					    add->setId("media-add");
					    ui::style_as_button(add, ui::button_kind::primary);
				    })
				  ->setStyleClass("media-add-slot");

				build_links(m_host);
				build_toolbar();

				// "No images yet." or "No images match.", or nothing: polite,
				// so a screen reader hears it after the keystroke that caused it.
				m_empty = ui::add_paragraph(m_host, "", "media-empty");
				m_empty->setId("media-empty");
				m_empty->setAttributeValue("role", "status");
				m_empty->setAttributeValue("aria-live", "polite");

				m_grid_host = m_host->addNew<Wt::WContainerWidget>();
				m_grid_host->setId("media-grid-host");
				rebuild_chips();
				rebuild_grid(std::nullopt);
			}

			void build_links(Wt::WContainerWidget* parent)
			{
				auto* const links = add_tag(parent, "div", "media-links");
				auto* const people =
				  add_tag(links, "p", "")->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::people)}));
				people->setId("media-people-link");
				ui::set_plain_text(people, "Staff and alumni — the people on the site");
				// The other place person-identifying media lives: a photograph
				// attached to a task thread is as much a student's photograph.
				auto* const attachments =
				  add_tag(links, "p", "")
				    ->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::media)} + "/tasks"));
				attachments->setId("media-attachments-link");
				ui::set_plain_text(attachments, "Task attachments — every file attached to the board");
			}

			void build_toolbar()
			{
				auto* const bar = add_tag(m_host, "div", "media-toolbar");

				// The search and the sort each a labelled field on one line, the
				// labels seen (a placeholder goes as soon as anything is typed),
				// and the chips on a line of their own below them.
				auto* const find  = add_tag(bar, "div", "media-search");
				auto* const label = find->addNew<Wt::WLabel>();
				ui::set_plain_text(label, "Search images");
				m_search = find->addNew<Wt::WLineEdit>(Wt::WString::fromUTF8(m_view.query));
				m_search->setId("media-search");
				m_search->setAttributeValue("type", "search");
				m_search->setAttributeValue("autocomplete", "off");
				label->setBuddy(m_search);
				// With JavaScript the grid filters as typed, in place; the
				// address follows on Enter and when the field loses focus (one
				// history entry per search, not per letter).
				m_search->textInput().connect(this, [this] { query_typed(); });
				m_search->enterPressed().connect(this, [this] { write_address(); });
				m_search->blurred().connect(this, [this] { write_address(); });
				find
				  ->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
				                              [this](Wt::WContainerWidget* slot) {
					                              auto* const go = ui::add_button(slot, "Search", ui::button_kind::secondary,
					                                                              "media-search-submit");
					                              go->clicked().connect([this] { submitted(); });
				                              })
				  ->setStyleClass("media-search-slot");

				auto* const sort = add_tag(bar, "div", "media-sort");
				auto        box  = std::make_unique<Wt::WComboBox>();
				for(const auto* const option: {"Newest first", "Oldest first", "Key A–Z"})
				{
					box->addItem(Wt::WString::fromUTF8(option));
				}
				box->setCurrentIndex(static_cast<int>(m_view.sort));
				m_sort =
				  dynamic_cast<Wt::WComboBox*>(add_form_field(sort, "media-sort", "Sort", std::move(box), false).control);
				// With JavaScript a new order is a new address at once; without,
				// the Sort button posts it.
				m_sort->changed().connect(this, [this] {
					if(Wt::WApplication::instance()->environment().ajax())
					{
						submitted();
					}
				});
				sort
				  ->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
				                              [this](Wt::WContainerWidget* slot) {
					                              auto* const go = ui::add_button(slot, "Sort", ui::button_kind::secondary,
					                                                              "media-sort-submit");
					                              go->clicked().connect([this] { submitted(); });
				                              })
				  ->setStyleClass("media-sort-slot");

				m_chips = add_tag(bar, "div", "media-chips-group");
				m_chips->setAttributeValue("role", "group");
				m_chips->setAttributeValue("aria-label", "Show");
			}

			// Links, not toggles: each an address, carrying the search and
			// the sort. Counted over the whole library, not the search.
			void rebuild_chips()
			{
				m_chips->clear();
				auto* const list = add_tag(m_chips, "ul", "media-chips");
				for(const auto chip: {library_chip::all, library_chip::albums, library_chip::pages, library_chip::items,
				                      library_chip::unused})
				{
					const auto count = std::ranges::count_if(
					  m_images, [chip](const library_image& image) { return library_matches(image, chip, {}); });
					auto* const item = add_tag(list, "li", "");
					const auto  path = library_path({.chip = chip, .sort = m_view.sort, .pages = 1, .query = m_view.query});
					auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(path));
					link->setId("media-chip-" + std::string{chip == library_chip::all ? "all" : chip_word(chip)});
					ui::in_session(link, path);
					ui::add_text(link, std::string{chip_label(chip)} + " ");
					ui::add_text(link, std::to_string(count), "media-chip-count");
					ui::style_as_filter_chip(link, chip == m_view.chip);
					if(chip == m_view.chip)
					{
						link->setAttributeValue("aria-current", "true");
					}
				}
			}

			static std::string_view chip_word(library_chip chip)
			{
				switch(chip)
				{
				case library_chip::albums:
					return "albums";
				case library_chip::pages:
					return "pages";
				case library_chip::items:
					return "items";
				case library_chip::unused:
					return "unused";
				case library_chip::all:
					break;
				}
				return "all";
			}

			// The grid, drawn whole into a container of its own: with
			// JavaScript each tile is a button, which Wt 4.15 can only create
			// inside a container that is itself new (its subtree goes as
			// innerHTML), never inside a list it already drew. `focus_at`
			// is the index of the tile to focus once drawn (Show more's first
			// new one).
			void rebuild_grid(std::optional<std::size_t> focus_at)
			{
				m_grid_host->clear();
				m_tiles.clear();
				const auto images = shown();
				ui::set_plain_text(m_empty, m_images.empty() ? "No images yet."
				                            : images.empty() ? "No images match."
				                                             : "");
				if(images.empty())
				{
					return;
				}
				const auto limit = std::min(images.size(), static_cast<std::size_t>(m_view.pages) * library_page_size);
				std::vector<const library_image*> page{images.begin(), images.begin() + static_cast<long>(limit)};
				const bool                        more = limit < images.size();

				m_grid_host->addNew<ui::scripted_slot>(
				  [this, page, more](Wt::WContainerWidget* host) { draw_grid(host, page, more, true); },
				  [this, page, more](Wt::WContainerWidget* host) { draw_grid(host, page, more, false); });

				if(focus_at.has_value() && *focus_at < page.size())
				{
					ui::focus_in_place({tile_id(page[*focus_at]->asset.key)});
				}
			}

			static std::string tile_id(const std::string& key) { return "media-tile-" + asset_id_part(key); }

			void draw_grid(Wt::WContainerWidget* host, const std::vector<const library_image*>& page, bool more,
			               bool scripted)
			{
				auto* const grid = add_tag(host, "ul", "media-grid");
				grid->setId("media-grid");
				for(const auto* const image: page)
				{
					const auto& key = image->asset.key;
					const auto  id  = tile_id(key);
					auto* const li  = add_tag(grid, "li", "");

					Wt::WContainerWidget* tile = nullptr;
					if(scripted)
					{
						tile = ui::add_container_button(li, ui::button_family::tile);
						tile->setAttributeValue("aria-haspopup", "dialog");
						tile->clicked().connect(this, [this, key, tile] { open_image(key, *tile); });
						m_tiles[key] = tile;
					}
					else
					{
						// Without JavaScript: a link to the image's own page.
						auto* const link = li->addNew<Wt::WAnchor>(ui::page_link(library_image_path(key)));
						link->setStyleClass("media-tile");
						tile = link;
					}
					tile->setId(id);
					// Named by its key; where it is used is said after it.
					tile->setAttributeValue("aria-label", Wt::WString::fromUTF8(key));
					tile->setAttributeValue("aria-describedby", id + "-uses");

					if(const auto url = picture_url(image->asset, true); !url.empty())
					{
						// alt="": the key is the tile's name.
						auto* const picture = tile->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, "");
						picture->setStyleClass("media-tile-thumb");
						picture->setAttributeValue("loading", "lazy");
					}
					else
					{
						auto* const blank = tile->addNew<Wt::WContainerWidget>();
						blank->setStyleClass("media-tile-thumb media-tile-blank");
						ui::add_text(blank, "Not finished uploading");
					}
					ui::add_text(tile, key, "media-tile-key");
					auto* const uses = ui::add_text(tile, library_usage_line(*image),
					                                image->unused ? "media-tile-uses media-tile-unused" : "media-tile-uses");
					uses->setId(id + "-uses");
				}

				if(!more)
				{
					return;
				}
				if(scripted)
				{
					auto* const show_more = ui::add_button(host, "Show more", ui::button_kind::secondary, "media-show-more");
					show_more->clicked().connect(this, [this] { show_more_pressed(); });
					return;
				}
				auto next        = m_view;
				next.pages       = m_view.pages + 1;
				auto* const link = host->addNew<Wt::WAnchor>(ui::page_link(library_path(next)));
				ui::set_plain_text(link, "Show more");
				link->setId("media-show-more");
				ui::style_as_button(link, ui::button_kind::secondary);
			}

			// ── Presses on the list ──────────────────────────────────────

			// The sign-in first, as every press that sends server data:
			// signed out, the tab is already on /members.
			bool signed_out() const
			{
				return refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out;
			}

			// A press that reads the library (an image's popup, a search,
			// Show more): the sign-in, then the screen's own rule, may_open,
			// on the capabilities as the re-check found them. A coach demoted
			// in another tab is told, and shown nothing new: the popup lists
			// every place's words.
			bool may_not_read(const std::string& what_did_not_happen)
			{
				if(signed_out())
				{
					return true;
				}
				if(may_open(access_of(m_ctx.session), path_for(screen::media)))
				{
					return false;
				}
				report(access_changed_message(what_did_not_happen, "edit this site's content"));
				return true;
			}

			void query_typed()
			{
				if(may_not_read("searched"))
				{
					return;
				}
				m_view.query = m_search->text().toUTF8();
				m_view.pages = 1;
				rebuild_chips();
				rebuild_grid(std::nullopt);
			}

			void show_more_pressed()
			{
				if(may_not_read("shown"))
				{
					return;
				}
				const auto before = static_cast<std::size_t>(m_view.pages) * library_page_size;
				++m_view.pages;
				write_address();
				rebuild_grid(before);
			}

			void write_address()
			{
				auto* const app  = Wt::WApplication::instance();
				const auto  path = library_path(m_view);
				if(app->internalPath() != path)
				{
					app->setInternalPath(path, false);
				}
			}

			// A new search or order: its own address.
			void submitted()
			{
				auto next  = m_view;
				next.query = m_search->text().toUTF8();
				next.sort  = static_cast<library_sort>(std::clamp(m_sort->currentIndex(), 0, 2));
				next.pages = 1;
				go_to(library_path(next));
			}

			// Where the focus goes when the control that held it has gone:
			// the first tile, else the search.
			Wt::WWidget* settle_target()
			{
				const auto images = shown();
				if(!images.empty())
				{
					if(const auto tile = m_tiles.find(images.front()->asset.key); tile != m_tiles.end())
					{
						return tile->second;
					}
				}
				return m_search;
			}

			// ── Add an image ─────────────────────────────────────────────

			void open_add(const Wt::WWidget& opener)
			{
				if(signed_out())
				{
					return;
				}
				// Emptied at the next open, never at a close: the form just
				// used may still be emitting uploaded() when the popup closes.
				m_add_dialog->content()->clear();
				auto* const box = m_add_dialog->content()->addNew<Wt::WContainerWidget>();
				m_add_status    = status_region{};
				m_add_status.attach(box, "media-add-summary", false);
				build_upload(box);
				m_add_dialog->return_focus_to(opener);
				m_add_dialog->open();
				if(m_upload.key.control != nullptr)
				{
					m_upload.key.control->setFocus();
				}
			}

			void build_upload(Wt::WContainerWidget* box)
			{
				add_upload_rules(box);
				m_upload = add_upload_form(
				  box, "upload", [this](const upload_form& form) { uploaded(form); },
				  [this](const std::string& message) { refuse_add(message); },
				  [this](const std::string& key) { return upload_key_refusal(m_ctx, key, existing_key::replace); });
			}

			// The add form's refusal: in the popup when it is open (the
			// screen's summary is behind it), else on the page.
			void refuse_add(const std::string& message)
			{
				if(m_add_dialog->is_open())
				{
					m_add_status.report(message);
					return;
				}
				report(message);
			}

			void uploaded(const upload_form& form)
			{
				if(signed_out())
				{
					return;
				}
				if(const auto refusal = content_write_refusal(m_ctx.session, "uploaded"); !refusal.empty())
				{
					refuse_add(refusal);
					return;
				}
				std::vector<std::string> notes;
				const auto error = submit_upload(m_ctx, form, received_bytes(*form.file), existing_key::replace, &notes);
				if(!error.empty())
				{
					refuse_add(error);
					return;
				}
				const auto key     = text::trim_copy(form.key.control->valueText().toUTF8());
				const auto removed = notes_sentence(notes);
				const auto said    = "Uploaded the image for " + key + "." + (removed.empty() ? "" : " " + removed);

				read_library();
				if(m_mode != library_mode::list)
				{
					// The page: a fresh, empty form for the next image. The one
					// just used is still emitting, so it is kept until then.
					announce(said);
					m_retired_upload = m_upload_parent->removeWidget(m_upload_box);
					m_upload_box     = m_upload_parent->addNew<Wt::WContainerWidget>();
					build_upload(m_upload_box);
					ui::focus_in_place({"upload-submit"});
					return;
				}
				rebuild_chips();
				rebuild_grid(std::nullopt);
				announce(said);
				const auto tile = m_tiles.find(key);
				m_add_dialog->return_focus_to(tile != m_tiles.end() ? *tile->second : *settle_target());
				m_add_dialog->close();
			}

			void build_add_page()
			{
				build_back_link(m_host);
				ui::add_heading(m_host, "h2", "Add an image");
				add_upload_rules(m_host);
				// WFileUpload needs JavaScript to upload without a full page
				// submit: the form to a browser that runs scripts, the way
				// round to one that does not, never both.
				m_host->addNew<ui::scripted_slot>(
				  [this](Wt::WContainerWidget* parent) {
					  m_upload_parent = parent;
					  m_upload_box    = parent->addNew<Wt::WContainerWidget>();
					  m_upload        = add_upload_form(
              m_upload_box, "upload", [this](const upload_form& form) { uploaded(form); },
              [this](const std::string& message) { report(message); },
              [this](const std::string& key) { return upload_key_refusal(m_ctx, key, existing_key::replace); });
				  },
				  [](Wt::WContainerWidget* parent) {
					  ui::add_paragraph(parent,
					                    "Adding an image needs JavaScript, which is off in this browser. Everything else "
					                    "on this screen works without it. Without JavaScript, add the image to media/img/ "
					                    "on the server and add its entry to media/manifest.json by hand — but not "
					                    "immediately: the site only re-reads the manifest when it restarts, or the next "
					                    "time something is saved through this screen or the people screen, so a hand edit "
					                    "will not show up here until one of those happens.")
					    ->setId("upload-nojs");
				  });
			}

			void build_back_link(Wt::WContainerWidget* parent)
			{
				auto* const back = add_tag(parent, "p", "media-back")
				                     ->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::media)}));
				back->setId("media-back");
				ui::set_plain_text(back, "Back to Media");
			}

			// ── One image ────────────────────────────────────────────────

			void open_image(const std::string& key, const Wt::WWidget& opener)
			{
				if(may_not_read("opened"))
				{
					return;
				}
				// A fresh read: someone may have deleted it, or used it, since.
				read_library();
				const auto* const image = find_image(key);
				if(image == nullptr)
				{
					rebuild_chips();
					rebuild_grid(std::nullopt);
					report("That image is no longer in the image list: someone deleted it while this screen was open.");
					return;
				}
				m_image_dialog->set_title(key);
				fill_popup(*image);
				m_image_dialog->return_focus_to(opener);
				m_image_dialog->open();
			}

			// The popup's content, in a fresh box: the box it replaces may be
			// the one whose upload is emitting, so it is kept until the next.
			void fill_popup(const library_image& image)
			{
				m_retired_box = m_image_box == nullptr ? nullptr : m_image_dialog->content()->removeWidget(m_image_box);
				m_image_dialog->content()->clear();
				m_image_box    = m_image_dialog->content()->addNew<Wt::WContainerWidget>();
				m_image_status = status_region{};
				m_image_status.attach(m_image_box, "media-image-summary");
				m_image_status.live()->setId("media-image-live");
				fill_image(m_image_box, image, true);
			}

			void build_image_page()
			{
				build_back_link(m_host);
				const auto* const image = find_image(m_page_key);
				if(image == nullptr)
				{
					return;
				}
				m_page_box = m_host->addNew<Wt::WContainerWidget>();
				ui::add_heading(m_page_box, "h2", image->asset.key, "media-image-heading")->setId("media-image-heading");
				fill_image(m_page_box, *image, false);
			}

			void fill_image(Wt::WContainerWidget* box, const library_image& image, bool popup)
			{
				const auto& asset  = image.asset;
				auto* const layout = add_tag(box, "div", "media-image-layout");

				auto* const figure = add_tag(layout, "div", "media-image-figure");
				if(const auto url = picture_url(asset, false); !url.empty())
				{
					// alt="": an image has no words of its own; its key is beside it.
					auto* const picture = figure->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, "");
					picture->setStyleClass("media-image-picture");
				}
				else
				{
					ui::add_text(add_tag(figure, "div", "media-image-picture media-tile-blank"), "Not finished uploading");
				}

				auto* const facts = add_tag(layout, "dl", "media-image-facts");
				const auto  fact  = [facts](const std::string& term, const std::string& value, const std::string& id) {
          ui::add_tagged(facts, "dt", term);
          ui::add_tagged(facts, "dd", value)->setId(id);
				};
				fact("Key", asset.key, "media-image-key");
				fact("File", asset.path, "media-image-file");
				fact("Type", type_of(asset.path), "media-image-type");
				std::error_code failed;
				const auto      size = std::filesystem::file_size(m_ctx.media_dir / asset.path, failed);
				fact("Size", failed ? std::string{"unknown"} : text::human_size(size), "media-image-size");
				if(asset.width > 0 && asset.height > 0)
				{
					fact("Pixels", std::to_string(asset.width) + " × " + std::to_string(asset.height), "media-image-pixels");
				}
				fact("Added",
				     image.added == std::filesystem::file_time_type::min()
				       ? std::string{"date unknown"}
				       : format_modified(image.added, m_ctx.formats, attendance::team_zone().value_or(nullptr)),
				     "media-image-added");

				ui::add_heading(box, "h3", "Used in")->setStyleClass("media-image-uses-heading");
				if(image.uses.empty())
				{
					ui::add_paragraph(box, "Not used anywhere.")->setId("media-image-unused");
				}
				else
				{
					auto* const list = add_tag(box, "ul", "media-image-uses");
					list->setId("media-image-uses");
					// One entry per place: an album shown by several galleries
					// is listed once for each, each landing on its own.
					const auto add_use = [&](const image_reference& use, const std::string& label, const std::string& path,
					                         const std::string& anchor) {
						auto* const item = add_tag(list, "li", "");
						if(!path.empty())
						{
							auto* const link = item->addNew<Wt::WAnchor>(use_link(path, anchor));
							if(popup)
							{
								// Inside the popup, a link that left the page would
								// lose it: the editor opens in a new tab.
								ui::mark_new_tab(link, label);
							}
							else
							{
								ui::set_plain_text(link, label);
							}
						}
						else
						{
							ui::add_text(item, label);
						}
						if(const auto words = use_words(use); !words.empty())
						{
							ui::add_text(item, " — " + words, "media-image-words");
						}
					};
					for(const auto& use: image.uses)
					{
						if(use.kind == reference_kind::gallery_entry && !use.homes.empty())
						{
							for(const auto& home: use.homes)
							{
								add_use(use, use_label(use) + " on " + home.label, home.edit_path, home.anchor);
							}
							continue;
						}
						add_use(use, use_label(use), use_path(use), use_anchor(use));
					}
				}

				auto* const actions = add_tag(box, "div", "admin-actions media-image-actions");
				if(popup)
				{
					build_replace(box, actions, asset.key);
					auto* const remove = ui::add_button(actions, "Delete…", ui::button_kind::destructive,
					                                    "asset-delete-" + asset_id_part(asset.key));
					remove->clicked().connect([this, remove, key = asset.key] {
						if(signed_out())
						{
							return;
						}
						m_confirm->ask(delete_question(key, true), *remove);
					});
					return;
				}
				// The page: Replace file… only where scripts run, and Delete…
				// asked in place, with no popup to stack the question on.
				actions->addNew<ui::scripted_slot>(
				  [this, box, key = asset.key](Wt::WContainerWidget* slot) { build_replace(box, slot, key); },
				  [](Wt::WContainerWidget* slot) {
					  ui::add_paragraph(slot,
					                    "Replacing the file needs JavaScript, which is off in this browser. Delete the "
					                    "image and add it again under the same key instead.",
					                    "field-help")
					    ->setId("media-replace-nojs");
				  });
				show_page_actions(add_tag(actions, "div", "media-delete-host"), asset.key, false);
			}

			// Replace file…: the upload form with the key fixed, revealed in
			// `box` under the actions.
			void build_replace(Wt::WContainerWidget* box, Wt::WContainerWidget* actions, const std::string& key)
			{
				auto* const where = box;
				auto* const open =
				  ui::add_button(actions, "Replace file…", ui::button_kind::secondary, "media-replace-open");
				open->setAttributeValue("aria-expanded", "false");
				open->setAttributeValue("aria-controls", "media-replace");
				auto* const holder = where->addNew<Wt::WContainerWidget>();
				holder->setId("media-replace");
				holder->setStyleClass("media-replace");
				holder->hide();
				open->clicked().connect([this, open, holder, key] {
					if(signed_out())
					{
						return;
					}
					if(holder->count() == 0)
					{
						ui::add_heading(holder, "h3", "Replace file");
						ui::add_paragraph(holder,
						                  "The new file takes this image's place everywhere it is used, under the same "
						                  "key. Each place keeps its words.",
						                  "field-help");
						m_replace = add_upload_form(
						  holder, "replace", [this, key](const upload_form& form) { replaced(form, key); },
						  [this](const std::string& message) { refuse_image(message); },
						  [key](const std::string& typed) {
							  return text::trim(typed) == key ? std::string{} : std::string{"The key cannot be changed here."};
						  });
						m_replace.key.control->setValueText(Wt::WString::fromUTF8(key));
						if(auto* const line = dynamic_cast<Wt::WLineEdit*>(m_replace.key.control); line != nullptr)
						{
							line->setReadOnly(true);
						}
					}
					holder->show();
					open->setAttributeValue("aria-expanded", "true");
					if(m_replace.file != nullptr)
					{
						ui::focus_in_place({"replace-file"});
					}
				});
			}

			// A refusal about the image: in the popup when it is open, else on
			// the page.
			void refuse_image(const std::string& message)
			{
				if(m_image_dialog->is_open())
				{
					m_image_status.report(message);
					return;
				}
				report(message);
			}

			void replaced(const upload_form& form, const std::string& key)
			{
				if(signed_out())
				{
					return;
				}
				if(const auto refusal = content_write_refusal(m_ctx.session, "uploaded"); !refusal.empty())
				{
					refuse_image(refusal);
					return;
				}
				// The key is fixed: a post that changed it is refused, never
				// a second image added or another one replaced.
				if(text::trim_copy(form.key.control->valueText().toUTF8()) != key)
				{
					refuse_image("The key cannot be changed here. Nothing was uploaded.");
					return;
				}
				std::vector<std::string> notes;
				const auto error = submit_upload(m_ctx, form, received_bytes(*form.file), existing_key::replace, &notes);
				if(!error.empty())
				{
					refuse_image(error);
					return;
				}
				const auto removed = notes_sentence(notes);
				const auto said    = "Replaced the file for " + key + "." + (removed.empty() ? "" : " " + removed);
				read_library();
				const auto* const image = find_image(key);
				if(m_mode == library_mode::list)
				{
					rebuild_chips();
					rebuild_grid(std::nullopt);
					if(image != nullptr && m_image_dialog->is_open())
					{
						fill_popup(*image);
						m_image_status.announce(said);
						ui::focus_in_place({"media-image-dialog-title"});
						return;
					}
					announce(said);
					return;
				}
				announce(said);
			}

			// ── Delete ───────────────────────────────────────────────────

			ui::confirmation delete_question(const std::string& key, bool popup)
			{
				// The places that lose the image, from a fresh read.
				std::vector<std::string> places;
				if(const auto* const image = find_image(key); image != nullptr)
				{
					for(const auto& use: image->uses)
					{
						places.push_back(use_label(use));
					}
				}
				return ui::confirmation{
				  .question     = "Delete \"" + key + "\" from the image list, with its album photos and its image file?",
				  .explanation  = places.empty() ? "Nothing uses it. There is no undo."
				                                 : "Every place below stops showing it. There is no undo.",
				  .safe_label   = "Cancel",
				  .action_label = "Delete permanently",
				  .action_kind  = ui::button_kind::destructive,
				  .id           = "asset-delete-confirm-" + asset_id_part(key),
				  .must_type    = std::nullopt,
				  .on_confirm   = [this, key, popup](const std::string&) { delete_image(key, popup); },
				  .on_cancel    = {},
				  .details =
				    places.empty() ? std::function<void(Wt::WContainerWidget*)>{}
				                   : [places](Wt::WContainerWidget* parent) {
					                     auto* const list = add_tag(parent, "ul", "media-delete-places");
					                     for(const auto& place: places)
					                     {
						                     ui::add_tagged(list, "li", place);
					                     }
				                     },
				};
			}

			// Without JavaScript: Delete…, then the question in its place.
			void show_page_actions(Wt::WContainerWidget* actions, std::string key, bool confirming)
			{
				if(!confirming)
				{
					auto* const remove =
					  ui::add_button(actions, "Delete…", ui::button_kind::destructive, "asset-delete-" + asset_id_part(key));
					remove->clicked().connect([this, actions, key] {
						auto* const self = this;
						const auto  k    = key;
						if(self->signed_out())
						{
							return;
						}
						actions->clear();
						self->show_page_actions(actions, k, true);
					});
					return;
				}
				auto c      = delete_question(key, false);
				c.on_cancel = [this, actions, key] {
					auto* const self = this;
					const auto  k    = key;
					actions->clear();
					self->show_page_actions(actions, k, false);
				};
				ui::add_inline_confirmation(actions, std::move(c), ui::inline_focus::safe);
			}

			void delete_image(const std::string& key, bool popup)
			{
				if(signed_out())
				{
					return;
				}
				if(const auto refusal = content_write_refusal(m_ctx.session, "deleted"); !refusal.empty())
				{
					popup ? m_image_status.report(refusal) : report(refusal);
					return;
				}
				const auto outcome = delete_asset_entry(m_ctx, key);
				if(!outcome.saved)
				{
					// Nothing was written: the popup or page still shows it.
					popup ? m_image_status.report(outcome.error) : report(outcome.error);
					return;
				}

				std::string said = outcome.gallery_entries == 0
				                     ? "Deleted " + key + "."
				                     : "Deleted " + key + ", and the " + std::to_string(outcome.gallery_entries) +
				                         (outcome.gallery_entries == 1 ? " album photo" : " album photos") +
				                         " that used it.";
				if(outcome.file == file_fate::deleted)
				{
					said += " Its image file was deleted too.";
				}
				else if(outcome.file == file_fate::shared)
				{
					said += " Its image file was kept, because another image in the list still uses it.";
				}

				read_library();
				if(!popup)
				{
					// The page's image is gone: say so in its place, with the
					// way back. The address stays; reloading it is the 404.
					m_page_box->clear();
					outcome.error.empty() ? announce(said) : report(outcome.error);
					return;
				}
				rebuild_chips();
				rebuild_grid(std::nullopt);
				auto* const target = settle_target();
				m_image_dialog->return_focus_to(*target);
				m_image_dialog->close();
				outcome.error.empty() ? announce(said) : report(outcome.error);
				m_confirm->focus_after(status(), target);
			}

			render_context m_ctx;
			library_view   m_view;
			library_mode   m_mode;
			std::string    m_page_key;

			media::manifest_document   m_doc;
			std::vector<std::string>   m_errors;
			std::vector<library_image> m_images;

			Wt::WContainerWidget*                        m_host{nullptr};
			Wt::WLineEdit*                               m_search{nullptr};
			Wt::WComboBox*                               m_sort{nullptr};
			Wt::WContainerWidget*                        m_chips{nullptr};
			Wt::WText*                                   m_empty{nullptr};
			Wt::WContainerWidget*                        m_grid_host{nullptr};
			std::map<std::string, Wt::WContainerWidget*> m_tiles;

			ui::modal_dialog*  m_image_dialog{nullptr};
			ui::modal_dialog*  m_add_dialog{nullptr};
			ui::confirm_popup* m_confirm{nullptr};

			status_region                m_add_status;
			status_region                m_image_status;
			upload_form                  m_upload{};
			upload_form                  m_replace{};
			Wt::WContainerWidget*        m_upload_parent{nullptr};
			Wt::WContainerWidget*        m_upload_box{nullptr};
			std::unique_ptr<Wt::WWidget> m_retired_upload;
			Wt::WContainerWidget*        m_image_box{nullptr};
			std::unique_ptr<Wt::WWidget> m_retired_box;
			Wt::WContainerWidget*        m_page_box{nullptr};
		};
	} // namespace

	std::string library_image_path(const std::string& key)
	{
		return std::string{path_for(screen::media)} + std::string{image_segment} + key;
	}

	std::unique_ptr<Wt::WWidget> make_media_library(const std::string& path, const render_context& ctx)
	{
		const auto root = path_for(screen::media);
		if(!path.starts_with(root))
		{
			return nullptr;
		}
		const std::string_view rest = std::string_view{path}.substr(root.size());
		if(rest == new_segment)
		{
			return std::make_unique<media_library_screen>(ctx, library_view{}, library_mode::add, std::string{});
		}
		if(rest.starts_with(image_segment))
		{
			const auto key = std::string{rest.substr(image_segment.size())};
			if(key.empty())
			{
				return nullptr;
			}
			// An image the list lacks is the site's 404, as any unknown path;
			// a manifest that will not read still renders its error.
			const auto loaded = ctx.manifest.load();
			if(loaded.errors.empty() &&
			   std::ranges::find(loaded.document.assets, key, &asset_entry::key) == loaded.document.assets.end())
			{
				return nullptr;
			}
			return std::make_unique<media_library_screen>(ctx, library_view{}, library_mode::image, key);
		}
		const auto view = library_view_from(rest);
		if(!view.has_value())
		{
			return nullptr;
		}
		return std::make_unique<media_library_screen>(ctx, *view, library_mode::list, std::string{});
	}
} // namespace admin
