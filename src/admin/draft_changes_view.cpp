#include "draft_changes_view.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Value.h>
#include <Wt/Utils.h>
#include <Wt/WAnchor.h>
#include <Wt/WEvent.h>
#include <Wt/WImage.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "admin/album_state.hpp"
#include "admin/draft_changes.hpp"
#include "admin/draft_changes_parts.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_item.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/image_picker.hpp"
#include "admin/live_payload.hpp"
#include "admin/page_editor.hpp"
#include "admin/review_comment.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "content/section_types.hpp"
#include "media/image_source.hpp"
#include "widgets/asset_image.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/external_links.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	std::string changes_path(entity_kind kind, std::string_view id_or_slug, changes_which which)
	{
		screen list = screen::pages;
		switch(kind)
		{
		case entity_kind::page:
			list = screen::pages;
			break;
		case entity_kind::robot:
			list = screen::robots;
			break;
		case entity_kind::sponsor:
			list = screen::sponsors;
			break;
		case entity_kind::event:
			list = screen::events;
			break;
		}
		auto path = std::format("{}/{}/changes", path_for(list), id_or_slug);
		switch(which.of)
		{
		case changes_of::mine:
			break;
		case changes_of::draft:
			path += "/draft";
			break;
		case changes_of::submission:
			path += "/submission/" + std::to_string(which.number);
			break;
		}
		return path;
	}

	std::string change_anchor(std::string_view change_id)
	{
		constexpr std::string_view hex = "0123456789abcdef";
		std::string                out = "change-";
		for(const char c: change_id)
		{
			const auto u = static_cast<unsigned char>(c);
			if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.')
			{
				out += c;
				continue;
			}
			out += '_';
			out += hex[u >> 4];
			out += hex[u & 0xf];
		}
		return out;
	}

	namespace
	{
		bool may_view(const auth::session_data& session)
		{
			return auth::can(session.capabilities, auth::capability::draft_content) ||
			       auth::can(session.capabilities, auth::capability::administer_site);
		}

		std::string kind_tag(change_kind kind)
		{
			switch(kind)
			{
			case change_kind::changed:
				return "Changed";
			case change_kind::added:
				return "Added";
			case change_kind::removed:
				return "Removed";
			case change_kind::replaced:
				return "Replaced";
			case change_kind::words_changed:
				return "Words changed";
			case change_kind::moved:
				return "Moved";
			}
			return "Changed";
		}

		// The state pill a tag is drawn as: its words carry the kind, the
		// fill only repeats it.
		std::string tag_style(change_kind kind)
		{
			switch(kind)
			{
			case change_kind::added:
				return "state-pill state-pill-live changes-tag";
			case change_kind::removed:
			case change_kind::moved:
				return "state-pill state-pill-off changes-tag";
			default:
				return "state-pill state-pill-draft changes-tag";
			}
		}

		// "Section 3 · Text · “Our season”", the quoted heading left out when
		// there is none.
		std::string section_title(int position, const std::string& type, const std::string& heading)
		{
			auto out = std::format("Section {} · {}", position, type);
			if(!heading.empty())
			{
				out += " · “" + heading + "”";
			}
			return out;
		}

		std::string type_label(const std::string& type)
		{
			const auto* info = content::find_section_type(type);
			return info != nullptr ? std::string{info->label} : type;
		}

		// One field's runs as markup: same words as they are, removed words
		// in <s> and added words in <u>, each preceded by a visually hidden
		// "removed: " or "added: ". Every word is escaped; the markup is ours.
		std::string runs_markup(const std::vector<diff::run>& runs)
		{
			std::string out;
			for(std::size_t i = 0; i < runs.size(); ++i)
			{
				const auto& r    = runs[i];
				const auto  text = Wt::Utils::htmlEncode(r.text);
				switch(r.kind)
				{
				case diff::op::same:
					out += text;
					break;
				case diff::op::removed:
					out += R"(<span class="visually-hidden">removed: </span><s>)" + text + "</s>";
					// A removed run followed at once by the words that
					// replace it: a space between, so the two read apart.
					if(i + 1 < runs.size() && runs[i + 1].kind == diff::op::added)
					{
						out += " ";
					}
					break;
				case diff::op::added:
					out += R"(<span class="visually-hidden">added: </span><u>)" + text + "</u>";
					break;
				}
			}
			return out;
		}

		struct view_state
		{
			const render_context&    ctx;
			const comment_link_hook& comment_link;
			// A drafter's: the images they may see (drafter_visible_keys),
			// read once; nullopt for a coach, who sees every image.
			std::optional<std::set<std::string>> visible;
			// The pictures: the image list under the compared payload's
			// overlay (draft_images), and for a drafter withholding_images.
			// Set while the changes are drawn; lives only as long as that.
			image_source* images{nullptr};
			// The full-screen viewer, built with the view.
			ui::modal_dialog* viewer{nullptr};

			bool withheld(const std::string& key) const
			{
				return visible.has_value() && !key.empty() && !visible->contains(key);
			}

			void ask_comment(Wt::WContainerWidget* where, const std::string& id) const
			{
				if(comment_link)
				{
					comment_link(where, id);
				}
			}
		};

		void draw_field(Wt::WContainerWidget* parent, const view_state& view, const field_change& f,
		                const std::string& owner_id, bool hook = true)
		{
			// review_comment.hpp spells it: a quote finds its change by it.
			const auto id    = field_change_id(owner_id, f.field);
			auto*      field = parent->addNew<Wt::WContainerWidget>();
			field->setStyleClass("changes-field");
			field->setId(change_anchor(id));
			ui::add_block(field, f.field, "changes-field-label");
			if(f.spacing_only)
			{
				ui::add_paragraph(field, "Spacing changed", "changes-spacing");
			}
			else if(!f.text.runs.empty())
			{
				auto* text = field->addNew<Wt::WText>();
				text->setStyleClass("changes-text");
				text->setInline(false);
				text->setTextFormat(Wt::TextFormat::XHTML);
				text->setText(Wt::WString::fromUTF8(runs_markup(f.text.runs)));
			}
			if(!f.spacing_only && !f.text.format_notes.empty())
			{
				auto* notes = field->addNew<Wt::WContainerWidget>();
				notes->setList(true);
				notes->setStyleClass("changes-notes");
				for(const auto& note: f.text.format_notes)
				{
					auto* item = notes->addNew<Wt::WContainerWidget>();
					ui::add_text(item, note);
				}
			}
			if(hook)
			{
				view.ask_comment(field, id);
			}
		}

		// ── Images and albums as cards ─────────────────────────────────────

		constexpr std::string_view not_shown_words = "Photo not shown to you";
		constexpr std::string_view deleted_words   = "This image was deleted";

		// One side the viewer can show: its button's word, the words under
		// the picture, and the picture's address (empty when it draws none:
		// withheld or deleted, `note` said instead).
		struct viewer_side
		{
			std::string button, caption, src, alt, note;
		};

		// Draws side `shown` of `sides` into the viewer's figure.
		void draw_viewer_side(Wt::WContainerWidget* figure, const viewer_side& side)
		{
			figure->clear();
			if(side.src.empty())
			{
				ui::add_paragraph(figure, side.note, "changes-viewer-note");
			}
			else
			{
				auto* img = figure->addNew<Wt::WImage>(Wt::WLink{side.src});
				img->setAlternateText(Wt::WString::fromUTF8(side.alt));
				img->setStyleClass("changes-viewer-picture");
			}
			ui::add_paragraph(figure, side.caption, "changes-viewer-caption");
		}

		// Refills the viewer with `sides` (one, or a Replaced card's two with
		// Before / After to move between) showing `shown`, and opens it.
		void open_viewer(ui::modal_dialog* viewer, const std::string& title, const std::vector<viewer_side>& sides,
		                 std::size_t shown)
		{
			viewer->set_title(title);
			viewer->set_wide(true);
			viewer->content()->clear();
			auto* body = viewer->content()->addNew<Wt::WContainerWidget>();
			body->setStyleClass("changes-viewer");
			Wt::WPushButton* first  = nullptr;
			Wt::WPushButton* second = nullptr;
			if(sides.size() == 2)
			{
				std::tie(first, second) =
				  ui::add_button_pair(body, "Show the photo", sides[0].button, sides[1].button, "changes-photo");
			}
			auto* figure = body->addNew<Wt::WContainerWidget>();
			figure->setStyleClass("changes-viewer-figure");
			const auto show = [figure, first, second, sides](std::size_t i) {
				draw_viewer_side(figure, sides[i]);
				if(first != nullptr)
				{
					first->setAttributeValue("aria-pressed", i == 0 ? "true" : "false");
					second->setAttributeValue("aria-pressed", i == 1 ? "true" : "false");
				}
			};
			show(shown);
			if(first != nullptr)
			{
				first->clicked().connect([show] { show(0); });
				second->clicked().connect([show] { show(1); });
			}
			viewer->open();
		}

		// What a key draws as for this viewer.
		enum class picture_state
		{
			shown,
			withheld,
			deleted,
		};

		picture_state state_of(const view_state& view, const std::string& key)
		{
			if(view.images->withheld(key).has_value())
			{
				return picture_state::withheld;
			}
			return view.images->find_asset(key).has_value() ? picture_state::shown : picture_state::deleted;
		}

		// What draw_picture drew: the address the viewer shows (the 800 px
		// copy when the scan found one, else the file) and its alt text; an
		// empty address when no picture was drawn.
		struct drawn_picture
		{
			std::string src, alt;
		};

		// The picture `key` names, in `parent`: a drafter's stand-in for a key
		// they may not see, "This image was deleted" for one the image list
		// no longer has, else the image described by `words` (its side's own
		// place words: alt="" only for Decorative, or for a place with none),
		// as a link to the file, which opens `open` in the viewer with
		// JavaScript. `small` for a tile of the whole album: no link.
		drawn_picture draw_picture(Wt::WContainerWidget* parent, const view_state& view, const std::string& key,
		                           const std::optional<media::place_words>& words, const std::string& name, bool small,
		                           std::function<void()> open = {})
		{
			const auto standin = small ? "changes-picture-standin changes-picture-small" : "changes-picture-standin";
			const auto state   = state_of(view, key);
			if(state != picture_state::shown)
			{
				ui::add_block(parent, state == picture_state::withheld ? not_shown_words : deleted_words, standin);
				return {};
			}
			const bool described = words.has_value() && words->described();
			auto       drawn =
			  draw_asset_image(*view.images, key, described ? *words : media::place_words{.decorative = true});
			if(drawn.widget == nullptr || drawn.image.src.empty())
			{
				ui::add_block(parent, deleted_words, standin);
				return {};
			}
			const drawn_picture out{.src = drawn.image.small_src.empty() ? drawn.image.src : drawn.image.small_src,
			                        .alt = drawn.image.alt};
			if(small)
			{
				auto* frame = parent->addNew<Wt::WContainerWidget>();
				frame->setStyleClass("changes-picture changes-picture-small");
				frame->addWidget(std::move(drawn.widget));
				return out;
			}
			const auto src  = drawn.image.src;
			auto*      link = parent->addNew<Wt::WAnchor>(ui::page_link(src));
			link->setStyleClass("changes-picture");
			link->addWidget(std::move(drawn.widget));
			ui::add_text(link, "Open full size: " + name, "visually-hidden");
			if(open)
			{
				ui::in_place(link);
				link->clicked().connect([open](const Wt::WMouseEvent& event) {
					if(event.modifiers().empty())
					{
						open();
					}
				});
			}
			return out;
		}

		std::string kind_slug(change_kind kind)
		{
			switch(kind)
			{
			case change_kind::added:
				return "added";
			case change_kind::removed:
				return "removed";
			case change_kind::replaced:
				return "replaced";
			case change_kind::words_changed:
				return "words-changed";
			case change_kind::moved:
				return "moved";
			case change_kind::changed:
				break;
			}
			return "changed";
		}

		// "Photo 3 of 12", "was photo 10 of 12", "Photo 5 of 12 — same
		// picture"; an item's single image is "Image".
		std::string photo_title(const photo_change& photo)
		{
			auto title =
			  photo.position > 0 ? std::format("Photo {} of {}", photo.position, photo.count) : std::string{"Image"};
			if(photo.kind == change_kind::removed && photo.position > 0)
			{
				title = std::format("was photo {} of {}", photo.position, photo.count);
			}
			if(photo.kind == change_kind::words_changed)
			{
				title += " — same picture";
			}
			return title;
		}

		// A photo's card (an album photo, or an item's single image): its
		// heading and kind, the picture large (a Replaced one's two side by
		// side), and its words' changes under it. A drafter is never shown
		// the words of an image they may not see. One change to comment on.
		void draw_photo_card(Wt::WContainerWidget* parent, const view_state& view, const photo_change& photo,
		                     const std::string& extra_style = {})
		{
			auto* card = parent->addNew<Wt::WContainerWidget>();
			card->setStyleClass("changes-photo-card changes-photo-" + kind_slug(photo.kind) +
			                    (extra_style.empty() ? std::string{} : " " + extra_style));
			card->setId(change_anchor(photo.id));
			const auto title   = photo_title(photo);
			auto*      heading = card->addNew<Wt::WContainerWidget>();
			heading->setHtmlTagName("h3");
			heading->setStyleClass("changes-card-heading");
			ui::add_text(heading, title, "changes-card-title");
			ui::add_text(heading, " ");
			ui::add_text(heading, kind_tag(photo.kind), tag_style(photo.kind));

			// Filled once both pictures are drawn: each picture opens the
			// viewer on its own side.
			auto       sides  = std::make_shared<std::vector<viewer_side>>();
			auto*      viewer = view.viewer;
			const auto opener = [viewer, sides, title](std::size_t i) -> std::function<void()> {
				if(viewer == nullptr)
				{
					return {};
				}
				return [viewer, sides, title, i] { open_viewer(viewer, title, *sides, i); };
			};
			const auto side_of = [&](const std::string& key, const std::string& button, const std::string& caption,
			                         const drawn_picture& drawn) {
				const auto state = state_of(view, key);
				return viewer_side{.button  = button,
				                   .caption = caption,
				                   .src     = drawn.src,
				                   .alt     = drawn.alt,
				                   .note =
				                     std::string{state == picture_state::withheld ? not_shown_words : deleted_words}};
			};
			if(photo.kind == change_kind::replaced)
			{
				auto* pair = card->addNew<Wt::WContainerWidget>();
				pair->setStyleClass("changes-pair");
				std::array<drawn_picture, 2>                                  srcs;
				const std::array<const std::string*, 2>                       keys{&photo.before_key, &photo.after_key};
				const std::array<const std::optional<media::place_words>*, 2> words{&photo.before_words,
				                                                                    &photo.after_words};
				const std::array<std::string, 2>                              captions{"On the site", "In the draft"};
				for(std::size_t i = 0; i < 2; ++i)
				{
					auto* side = pair->addNew<Wt::WContainerWidget>();
					side->setStyleClass("changes-side");
					ui::add_block(side, captions[i], "changes-side-label");
					srcs[i] =
					  draw_picture(side, view, *keys[i], *words[i],
					               title + ", " + std::string{i == 0 ? "on the site" : "in the draft"}, false, opener(i));
				}
				sides->push_back(side_of(photo.before_key, "Before", captions[0], srcs[0]));
				sides->push_back(side_of(photo.after_key, "After", captions[1], srcs[1]));
			}
			else
			{
				const bool  removed = photo.kind == change_kind::removed;
				const auto& key     = removed ? photo.before_key : photo.after_key;
				auto*       single  = card->addNew<Wt::WContainerWidget>();
				single->setStyleClass(removed ? "changes-single changes-single-removed" : "changes-single");
				const auto caption =
				  removed
				    ? std::string{"On the site, removed in the draft"}
				    : std::string{photo.kind == change_kind::added ? "In the draft" : "On the site and in the draft"};
				const auto src = draw_picture(single, view, key, removed ? photo.before_words : photo.after_words, title,
				                              false, opener(0));
				sides->push_back(side_of(key, "", caption, src));
			}
			if(!view.withheld(photo.before_key) && !view.withheld(photo.after_key))
			{
				for(const auto& w: photo.words)
				{
					draw_field(card, view, w, photo.id, false);
				}
			}
			view.ask_comment(card, photo.id);
		}

		// "Photo 1 → 4 (“Kickoff”), photo 4 → 1 (“Robot reveal”)": a photo
		// a drafter may not see is named by its positions only.
		std::string moves_line(const view_state& view, const std::vector<photo_move>& moves)
		{
			std::string line;
			for(const auto& m: moves)
			{
				line += line.empty() ? "Photo " : ", photo ";
				line += std::format("{} → {}", m.from, m.to);
				if(!view.withheld(m.key) && !m.label.empty())
				{
					line += " (“" + m.label + "”)";
				}
			}
			return line;
		}

		// The whole album as it will be: a tile per photo, in a region that
		// scrolls sideways, each changed one marked (data-change, for its
		// outline) and labelled in words.
		void draw_strip(Wt::WContainerWidget* parent, const view_state& view, const album_changes& album,
		                const std::string& id)
		{
			const auto heading_id = change_anchor(id) + "-strip-heading";
			ui::add_heading(parent, "h3", "The whole album as it will be", "changes-strip-heading")->setId(heading_id);
			if(album.final_keys.empty())
			{
				ui::add_paragraph(parent, "The album will be empty.", "changes-strip-empty");
				return;
			}
			auto* region = ui::add_scroll_region(parent, heading_id, "changes-strip-region");
			auto* strip  = region->addNew<Wt::WContainerWidget>();
			strip->setList(true);
			strip->setStyleClass("changes-strip");
			const auto count = static_cast<int>(album.final_keys.size());
			for(int position = 1; position <= count; ++position)
			{
				std::optional<change_kind> kind;
				for(const auto& p: album.photos)
				{
					if(p.kind != change_kind::removed && p.position == position)
					{
						kind = p.kind;
					}
				}
				if(!kind.has_value() && std::ranges::any_of(album.moves, [&](const auto& m) { return m.to == position; }))
				{
					kind = change_kind::moved;
				}
				auto* tile = strip->addNew<Wt::WContainerWidget>();
				tile->setStyleClass("changes-strip-tile");
				if(kind.has_value())
				{
					tile->setAttributeValue("data-change", Wt::WString::fromUTF8(kind_slug(*kind)));
				}
				// No alt text: the tile's number names it, and its card (if it
				// changed) describes it.
				draw_picture(tile, view, album.final_keys[static_cast<std::size_t>(position - 1)], std::nullopt,
				             std::format("Photo {}", position), true);
				auto* label = tile->addNew<Wt::WContainerWidget>();
				label->setStyleClass("changes-strip-caption");
				ui::add_text(label, "Photo ", "visually-hidden");
				ui::add_text(label, std::to_string(position), "changes-strip-number");
				if(kind.has_value())
				{
					ui::add_text(label, " ");
					ui::add_text(label, kind_tag(*kind), "changes-strip-label");
				}
			}
		}

		// An album: its header line, a card per changed photo in album order,
		// the moves in one line, what Publish leaves out, and the whole album
		// as it will be.
		void draw_album(Wt::WContainerWidget* parent, const view_state& view, const album_changes& album,
		                const std::string& id)
		{
			auto* box = parent->addNew<Wt::WContainerWidget>();
			box->setStyleClass("changes-album");
			box->setId(change_anchor(id));
			std::string line = "Gallery";
			if(!album.heading.empty())
			{
				line += " · “" + album.heading + "”";
			}
			std::vector<std::string> parts;
			if(!album.photos.empty())
			{
				parts.push_back(std::format("{} change{}", album.photos.size(), album.photos.size() == 1 ? "" : "s"));
			}
			if(!album.moves.empty())
			{
				parts.push_back(std::format("{} moved", album.moves.size()));
			}
			if(album.unchanged > 0)
			{
				parts.push_back(std::format("{} unchanged", album.unchanged));
			}
			if(!parts.empty())
			{
				line += " — ";
				for(std::size_t i = 0; i < parts.size(); ++i)
				{
					line += (i == 0 ? "" : ", ") + parts[i];
				}
			}
			ui::add_paragraph(box, line, "changes-album-header");
			if(!album.photos.empty())
			{
				auto* cards = box->addNew<Wt::WContainerWidget>();
				cards->setList(true);
				cards->setStyleClass("changes-album-cards");
				for(const auto& photo: album.photos)
				{
					draw_photo_card(cards, view, photo);
				}
			}
			if(!album.moves.empty())
			{
				auto* moved = box->addNew<Wt::WContainerWidget>();
				moved->setStyleClass("changes-album-moves");
				moved->setId(change_anchor(id + "-moves"));
				ui::add_text(moved, kind_tag(change_kind::moved), tag_style(change_kind::moved));
				ui::add_text(moved, " ");
				ui::add_text(moved, moves_line(view, album.moves));
				// The moves are one change to comment on.
				view.ask_comment(moved, id + "-moves");
			}
			if(!album.left_out.empty())
			{
				const auto n = album.left_out.size();
				if(view.visible.has_value())
				{
					// A drafter: how many, never which keys.
					ui::add_paragraph(box,
					                  std::format("{} photo{} the draft adds {} left out when published, because the "
					                              "image list does not have {}.",
					                              n, n == 1 ? "" : "s", n == 1 ? "is" : "are", n == 1 ? "it" : "them"),
					                  "changes-album-left-out");
				}
				else
				{
					std::string keys;
					for(const auto& key: album.left_out)
					{
						keys += (keys.empty() ? "" : ", ") + key;
					}
					ui::add_paragraph(box,
					                  std::format("Left out when published, because the image list does not have {}: {}.",
					                              n == 1 ? "it" : "them", keys),
					                  "changes-album-left-out");
				}
			}
			draw_strip(box, view, album, id);
		}

		// The tag of a box of changes: the one kind every change in it is
		// (an image added and nothing else is "Added"), else "Changed". A
		// field's change is always `changed`.
		change_kind kind_of_contents(const std::vector<field_change>& fields, const std::optional<photo_change>& image,
		                             const std::optional<album_changes>& album)
		{
			std::set<change_kind> kinds;
			if(!fields.empty())
			{
				kinds.insert(change_kind::changed);
			}
			if(image.has_value())
			{
				kinds.insert(image->kind);
			}
			if(album.has_value())
			{
				for(const auto& photo: album->photos)
				{
					kinds.insert(photo.kind);
				}
				if(!album->moves.empty())
				{
					kinds.insert(change_kind::moved);
				}
				if(!album->left_out.empty())
				{
					kinds.insert(change_kind::changed);
				}
			}
			return kinds.size() == 1 ? *kinds.begin() : change_kind::changed;
		}

		// A box: its heading (title and tag) and its body.
		Wt::WContainerWidget* add_box(Wt::WContainerWidget* parent, const std::string& style, const std::string& id,
		                              const std::string& title, change_kind kind)
		{
			auto* box = parent->addNew<Wt::WContainerWidget>();
			box->setStyleClass(style + " changes-box");
			box->setId(change_anchor(id));
			auto* heading = box->addNew<Wt::WContainerWidget>();
			heading->setHtmlTagName("h2");
			heading->setStyleClass("changes-box-heading");
			ui::add_text(heading, title, "changes-box-title");
			ui::add_text(heading, " ");
			ui::add_text(heading, kind_tag(kind), tag_style(kind));
			auto* body = box->addNew<Wt::WContainerWidget>();
			body->setStyleClass("changes-box-body");
			return body;
		}

		// ── Sections and their folding ─────────────────────────────────────

		struct plain_section
		{
			long long   id{0};
			std::string type, heading, body;
		};

		// A page snapshot's sections in their array's order, as compare reads
		// them.
		std::vector<plain_section> sections_in(const std::string& snapshot_json)
		{
			std::vector<plain_section> out;
			const auto                 root = changes_detail::parse_object(snapshot_json);
			if(!root.contains("sections") || root.get("sections").type() != Wt::Json::Type::Array)
			{
				return out;
			}
			const Wt::Json::Array& sections = root.get("sections");
			for(const auto& value: sections)
			{
				if(value.type() != Wt::Json::Type::Object)
				{
					continue;
				}
				const Wt::Json::Object& obj = value;
				plain_section           s;
				s.id      = obj.contains("id") ? static_cast<long long>(obj.get("id").toNumber().orIfNull(0)) : 0;
				s.type    = changes_detail::text_at(obj, "type");
				s.heading = changes_detail::text_at(obj, "heading");
				s.body    = changes_detail::text_at(obj, "body");
				out.push_back(std::move(s));
			}
			return out;
		}

		// A run of unchanged sections, folded where they are: "2 sections
		// unchanged — Show", its body the sections as they are.
		void draw_folded(Wt::WContainerWidget* parent, const view_state& view, const std::vector<plain_section>& now,
		                 std::size_t from, std::size_t to, int& serial)
		{
			if(from >= to)
			{
				return;
			}
			const auto n = to - from;
			auto* body = ui::add_disclosure(parent, "changes-unchanged-" + std::to_string(++serial), "changes-unchanged",
			                                "", false);
			// "Show" while closed, "Hide" while open: the stylesheet hides
			// the other word (display: none, so a screen reader hears only
			// the one shown), with no script and no round trip. The markup is
			// ours, built from a count.
			if(auto* summary =
			     dynamic_cast<Wt::WText*>(static_cast<Wt::WTemplate*>(body->parent())->resolveWidget("summary")))
			{
				summary->setTextFormat(Wt::TextFormat::XHTML);
				summary->setText(Wt::WString::fromUTF8(
				  std::format("{} section{} unchanged — <span class=\"changes-fold-show\">Show</span>"
				              "<span class=\"changes-fold-hide\">Hide</span>",
				              n, n == 1 ? "" : "s")));
			}
			for(auto i = from; i < to; ++i)
			{
				const auto& s       = now[i];
				auto*       section = body->addNew<Wt::WContainerWidget>();
				section->setStyleClass("changes-unchanged-section");
				ui::add_heading(section, "h2", section_title(static_cast<int>(i) + 1, type_label(s.type), s.heading));
				if(!s.body.empty())
				{
					auto* text = section->addNew<Wt::WText>();
					text->setStyleClass("prose");
					text->setInline(false);
					text->setTextFormat(Wt::TextFormat::XHTML);
					text->setText(Wt::WString::fromUTF8(ui::render_markdown(s.body, view.ctx.site_url)));
				}
			}
		}

		void draw_section(Wt::WContainerWidget* parent, const view_state& view, const section_changes& s)
		{
			const auto tag = s.kind == change_kind::changed ? kind_of_contents(s.fields, s.image, s.album) : s.kind;
			auto* body     = add_box(parent, "changes-section", s.id, section_title(s.position, s.type, s.heading), tag);
			// The changes a reviewer comments on: an added or a removed
			// section as a whole; a move, and each field changed besides.
			const bool whole = s.kind == change_kind::added || s.kind == change_kind::removed;
			if(s.moved_from.has_value())
			{
				auto* moved = body->addNew<Wt::WContainerWidget>();
				moved->setStyleClass("changes-move");
				ui::add_paragraph(moved, std::format("Moved from section {} to {}", *s.moved_from, s.position),
				                  "changes-moved");
				view.ask_comment(moved, s.id);
			}
			for(const auto& f: s.fields)
			{
				draw_field(body, view, f, s.id, !whole);
			}
			if(s.image.has_value())
			{
				// A tray photo the draft places resolves in its own section.
				view.images->begin_section(s.section_id);
				draw_photo_card(body, view, *s.image, "changes-image");
			}
			if(s.album.has_value())
			{
				draw_album(body, view, *s.album, s.id + "-album");
			}
			if(whole)
			{
				view.ask_comment(body, s.id);
			}
		}

		// The page's sections: each change where it is, the unchanged ones
		// between them folded.
		void draw_sections(Wt::WContainerWidget* parent, const view_state& view, const item_changes& changes,
		                   const draft_payload& draft)
		{
			const auto          now = sections_in(draft.snapshot_json);
			std::set<long long> changed;
			for(const auto& c: changes.sections)
			{
				changed.insert(c.section_id);
			}
			// Folds the unchanged sections in [next, to).
			int         serial  = 0;
			std::size_t next    = 0;
			const auto  fold_to = [&](std::size_t to) {
        to                = std::min(to, now.size());
        std::size_t start = next;
        for(auto i = next; i < to; ++i)
        {
          if(changed.contains(now[i].id))
          {
            draw_folded(parent, view, now, start, i, serial);
            start = i + 1;
          }
        }
        draw_folded(parent, view, now, start, to, serial);
        next = std::max(next, to);
			};
			// Each change where compare placed it among the draft's sections.
			for(const auto& c: changes.sections)
			{
				const auto before = static_cast<std::size_t>(std::max(c.sections_before, 0));
				fold_to(before);
				if(c.kind != change_kind::removed)
				{
					next = std::max(next, before + 1);
				}
				draw_section(parent, view, c);
			}
			fold_to(now.size());
		}

		// ── The view ────────────────────────────────────────────────────────

		std::string details_title(entity_kind kind)
		{
			switch(kind)
			{
			case entity_kind::page:
				return "Page details";
			case entity_kind::robot:
				return "Robot details";
			case entity_kind::sponsor:
				return "Sponsor details";
			case entity_kind::event:
				return "Event details";
			}
			return "Details";
		}

		// The draft as Publish would write it: each album state rebased on
		// the live album, as the editor draws it.
		draft_payload as_published(draft_payload draft, const draft_payload& live)
		{
			for(auto& state: draft.album_states)
			{
				const auto it = std::ranges::find(live.album_states, state.album, &album_state::album);
				if(it != live.album_states.end())
				{
					state = rebased(state, it->photos);
				}
			}
			return draft;
		}

		void draw_changes(Wt::WContainerWidget* view_root, const view_state& outer, entity_kind kind,
		                  const draft_payload& live, const draft_payload& raw_draft)
		{
			const auto draft = as_published(raw_draft, live);
			// The pictures, as a preview draws them: the image list under the
			// draft's overlay (its tray photos), withheld for a drafter.
			live_images                       live_source{outer.ctx.media};
			draft_images                      draft_source{live_source, outer.ctx.tray, draft};
			std::optional<withholding_images> withholding;
			view_state                        view = outer;
			view.images                            = &draft_source;
			if(view.visible.has_value())
			{
				view.images = &withholding.emplace(draft_source, *view.visible, std::string{not_shown_words});
			}
			const auto changes = changes_for_view(view.ctx, kind, live, raw_draft);
			if(changes.empty())
			{
				ui::add_paragraph(view_root, "This draft changes nothing.", "changes-none")->setId("changes-none");
				return;
			}
			if(!changes.fields.empty() || changes.image.has_value() || changes.album.has_value())
			{
				auto* body = add_box(view_root, "changes-item", "item", details_title(kind),
				                     kind_of_contents(changes.fields, changes.image, changes.album));
				for(const auto& f: changes.fields)
				{
					draw_field(body, view, f, "item");
				}
				if(changes.image.has_value())
				{
					view.images->begin_item(kind == entity_kind::sponsor ? "sponsor-logo" : "robot-hero");
					draw_photo_card(body, view, *changes.image, "changes-image");
				}
				if(changes.album.has_value())
				{
					draw_album(body, view, *changes.album, std::string{robot_gallery_anchor});
				}
			}
			if(kind == entity_kind::page)
			{
				draw_sections(view_root, view, changes, draft);
			}
		}

		// The view's frame: its heading, what it is a view of ("Of the page
		// “FRC”") and the way back to the editor.
		//
		// The full-screen photo viewer is built here, once, and refilled for
		// each photo (a <dialog> is never made in an Ajax update).
		std::unique_ptr<Wt::WContainerWidget> make_view(const std::string& heading, const std::string& subject,
		                                                const std::string& editor, ui::modal_dialog*& viewer)
		{
			auto view = std::make_unique<Wt::WContainerWidget>();
			view->setStyleClass("form-page draft-changes");
			view->setId("draft-changes");
			ui::add_heading(view.get(), "h1", heading)->setId("changes-heading");
			ui::add_paragraph(view.get(), subject, "changes-subject")->setId("changes-subject");
			// In a paragraph, a block, so it takes the page's centered column.
			auto* line = view->addNew<Wt::WContainerWidget>();
			line->setHtmlTagName("p");
			line->setStyleClass("changes-back");
			auto* back = line->addNew<Wt::WAnchor>(ui::page_link(editor));
			back->setId("changes-back");
			ui::add_text(back, "Back to the editor");
			viewer = view->addNew<ui::modal_dialog>("changes-photo-dialog", "Photo");
			return view;
		}

		// Whether a payload's snapshot reads as its kind's.
		bool readable(entity_kind kind, const draft_payload& payload)
		{
			switch(kind)
			{
			case entity_kind::page:
				return page_from_json(payload.snapshot_json).has_value();
			case entity_kind::robot:
				return robot_from_json(payload.snapshot_json).has_value();
			case entity_kind::sponsor:
				return sponsor_from_json(payload.snapshot_json).has_value();
			case entity_kind::event:
				return event_from_json(payload.snapshot_json).has_value();
			}
			return false;
		}

		std::unique_ptr<Wt::WWidget> build(entity_kind kind, long long id, const std::string& subject,
		                                   const std::string& editor, const render_context& ctx, changes_which which,
		                                   const comment_link_hook& comment_link)
		{
			// "Comment on this change": the caller's hook, else the review
			// task's links, made below once the submission is known.
			comment_link_hook hook = comment_link;
			view_state        view{.ctx = ctx, .comment_link = hook, .visible = std::nullopt};
			if(!auth::can(ctx.session.capabilities, auth::capability::administer_site))
			{
				view.visible = drafter_visible_keys(ctx);
			}

			if(which.of == changes_of::submission)
			{
				const auto sub = ctx.drafts.find_submission(kind, id, which.number);
				if(!sub.has_value())
				{
					return nullptr;
				}
				const auto when = ui::full_when(sub->submitted_at, ctx.formats, attendance::team_zone().value_or(nullptr));
				if(!hook)
				{
					hook = review_comment_links(ctx, kind, id, which.number);
				}
				auto root = make_view(
				  std::format("Changes submitted {} by {}", when, auth::display_name_for(ctx.users, sub->submitted_by)),
				  subject, editor, view.viewer);
				draw_changes(root.get(), view, kind, sub->live, sub->submitted);
				return root;
			}

			const auto draft = ctx.drafts.find(kind, id);
			if(which.of == changes_of::draft && !draft.has_value())
			{
				return nullptr;
			}
			std::optional<draft_payload> compared;
			std::string                  heading = "Changes in the draft";
			bool                         copy_unreadable{false};
			if(which.of == changes_of::mine && ctx.session.user_id != 0)
			{
				if(const auto copy = ctx.drafts.find_unsaved(ctx.session.user_id, kind, id); copy.has_value())
				{
					if(readable(kind, copy->payload))
					{
						compared = copy->payload;
						heading  = "Changes in your unsaved edits";
					}
					else
					{
						std::cerr << "admin: a working copy of " << to_string(kind) << " " << id
						          << " could not be parsed; the changes view shows what is saved\n";
						copy_unreadable = true;
					}
				}
			}
			if(!compared.has_value() && draft.has_value())
			{
				compared = draft->payload;
			}
			auto root = make_view(heading, subject, editor, view.viewer);
			if(copy_unreadable)
			{
				ui::add_paragraph(root.get(),
				                  draft.has_value() ? "Your unsaved edits could not be read; showing the draft."
				                                    : "Your unsaved edits could not be read.",
				                  "changes-copy-unreadable")
				  ->setId("changes-copy-unreadable");
			}
			if(!compared.has_value())
			{
				ui::add_paragraph(root.get(), "There is no draft; nothing differs from the site.", "changes-none")
				  ->setId("changes-none");
				return root;
			}
			if(!readable(kind, *compared))
			{
				std::cerr << "admin: the draft of " << to_string(kind) << " " << id
				          << " could not be parsed; the changes view shows nothing\n";
				ui::add_paragraph(root.get(), "The draft could not be read.", "changes-none")->setId("changes-none");
				return root;
			}
			const auto live = live_payload(ctx, kind, id, &*compared);
			if(!live.has_value())
			{
				return nullptr;
			}
			// What is drawn is the latest submission's view when it compares
			// the same two payloads: its changes are that submission's, so
			// a comment's quote and link name them. Anything else has no
			// stored submission to quote, and offers no comment link.
			if(!hook)
			{
				if(const auto latest = ctx.drafts.latest_submission(kind, id);
				   latest.has_value() && latest->submitted == *compared && latest->live == *live)
				{
					hook = review_comment_links(ctx, kind, id, latest->number);
				}
			}
			draw_changes(root.get(), view, kind, *live, *compared);
			return root;
		}
	} // namespace

	item_changes changes_for_view(const render_context& ctx, entity_kind kind, const draft_payload& live,
	                              const draft_payload& raw_draft)
	{
		const auto draft  = as_published(raw_draft, live);
		const auto listed = [&](const std::string& key) {
			if(ctx.media.find_asset(key).has_value())
			{
				return true;
			}
			// A tray photo this draft places: Publish lists it first.
			const bool placed =
			  std::ranges::any_of(draft.placements, [&](const placement& p) { return p.from_tray && p.key == key; });
			return placed && ctx.tray.find_by_key(key).has_value();
		};
		return compare(kind, live, draft, listed);
	}

	namespace
	{
		// A submission view's address written before the page's slug changed
		// (an old review comment's "See this change"): the page whose
		// submission `number` was submitted under `slug`, or compared with a
		// live page of that slug, when exactly one page still there has one.
		std::optional<page_entry> page_by_former_slug(const render_context& ctx, const std::string& slug, int number)
		{
			std::optional<page_entry> found;
			for(const auto& sub: ctx.drafts.submissions_holding(entity_kind::page, number, "\"" + slug + "\""))
			{
				const auto named = [&](const draft_payload& side) {
					const auto snap = page_from_json(side.snapshot_json);
					return snap.has_value() && snap->page.slug == slug;
				};
				if(!named(sub.submitted) && !named(sub.live))
				{
					continue;
				}
				auto page = ctx.content.find_page_by_id(sub.entity_id);
				if(!page.has_value())
				{
					continue;
				}
				if(found.has_value() && found->id != page->id)
				{
					return std::nullopt;
				}
				found = std::move(page);
			}
			return found;
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_page_changes(const std::string& slug, const render_context& ctx,
	                                               changes_which which, const comment_link_hook& comment_link)
	{
		if(!may_view(ctx.session))
		{
			return nullptr;
		}
		auto page = ctx.content.find_page(slug);
		if(!page.has_value() && which.of == changes_of::submission)
		{
			page = page_by_former_slug(ctx, slug, which.number);
		}
		if(!page.has_value())
		{
			return nullptr;
		}
		return build(entity_kind::page, page->id, "Of the page “" + page->title + "”", editor_path(page->slug), ctx,
		             which, comment_link);
	}

	std::unique_ptr<Wt::WWidget> make_item_changes(entity_kind kind, long long id, const render_context& ctx,
	                                               changes_which which, const comment_link_hook& comment_link)
	{
		if(!may_view(ctx.session))
		{
			return nullptr;
		}
		std::optional<std::string> subject;
		std::string                editor;
		const auto                 name_of = [&]<typename Entry>(std::type_identity<Entry>) {
      using traits = item_traits<Entry>;
      if(const auto live = traits::find(ctx.content, id); live.has_value())
      {
        subject = std::format("Of the {} “{}”", traits::noun, traits::name(*live));
        // The editor's path, as draft_item_editor spells it.
        editor = std::format("{}/{}", path_for(traits::list), id);
      }
		};
		switch(kind)
		{
		case entity_kind::page:
			return nullptr;
		case entity_kind::robot:
			name_of(std::type_identity<robot_entry>{});
			break;
		case entity_kind::sponsor:
			name_of(std::type_identity<sponsor_entry>{});
			break;
		case entity_kind::event:
			name_of(std::type_identity<event_entry>{});
			break;
		}
		if(!subject.has_value())
		{
			return nullptr;
		}
		return build(kind, id, *subject, editor, ctx, which, comment_link);
	}
} // namespace admin
