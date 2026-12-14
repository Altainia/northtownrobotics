#include "draft_changes_view.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Value.h>
#include <Wt/Utils.h>
#include <Wt/WAnchor.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <iostream>
#include <map>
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
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "content/section_types.hpp"
#include "widgets/date_text.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/external_links.hpp"
#include "widgets/page_link.hpp"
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

		// A field's name as an id part: "Alt text" is "alt-text".
		std::string slug_of(std::string_view name)
		{
			std::string out;
			for(const char c: name)
			{
				if((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
				{
					out += c;
				}
				else if(c >= 'A' && c <= 'Z')
				{
					out += static_cast<char>(c - 'A' + 'a');
				}
				else if(!out.empty() && out.back() != '-')
				{
					out += '-';
				}
			}
			while(!out.empty() && out.back() == '-')
			{
				out.pop_back();
			}
			return out;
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
			const auto id    = owner_id + "-" + slug_of(f.field);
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

		// An item's single image or a section's own: what kind of change,
		// and its words' changes. The pictures are drawn by the view's image
		// part; a drafter is never shown the words of an image they may not
		// see. One change to comment on: the image, whose words are part of
		// it (every photo_change has a kind of its own).
		void draw_image(Wt::WContainerWidget* parent, const view_state& view, const photo_change& photo)
		{
			auto* box = parent->addNew<Wt::WContainerWidget>();
			box->setStyleClass("changes-image");
			box->setId(change_anchor(photo.id));
			auto* label = box->addNew<Wt::WContainerWidget>();
			label->setStyleClass("changes-field-label");
			ui::add_text(label, "Image ");
			ui::add_text(label, kind_tag(photo.kind), tag_style(photo.kind));
			if(view.withheld(photo.before_key) || view.withheld(photo.after_key))
			{
				ui::add_paragraph(box, "Photo not shown to you", "changes-withheld");
			}
			else
			{
				for(const auto& w: photo.words)
				{
					draw_field(box, view, w, photo.id, false);
				}
			}
			view.ask_comment(box, photo.id);
		}

		// An album's header line; its photo cards are the image part's.
		void draw_album(Wt::WContainerWidget* parent, const album_changes& album, const std::string& id)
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
			box->addNew<Wt::WContainerWidget>()->setStyleClass("changes-album-cards");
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
			const auto n       = to - from;
			const auto summary = std::format("{} section{} unchanged — Show", n, n == 1 ? "" : "s");
			auto* body = ui::add_disclosure(parent, "changes-unchanged-" + std::to_string(++serial), "changes-unchanged",
			                                summary, false);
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
			auto* body = add_box(parent, "changes-section", s.id, section_title(s.position, s.type, s.heading), s.kind);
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
				draw_image(body, view, *s.image);
			}
			if(s.album.has_value())
			{
				draw_album(body, *s.album, s.id + "-album");
			}
			if(whole)
			{
				view.ask_comment(body, s.id);
			}
		}

		// The page's sections: each change where it is, the unchanged ones
		// between them folded.
		void draw_sections(Wt::WContainerWidget* parent, const view_state& view, const item_changes& changes,
		                   const draft_payload& live, const draft_payload& draft)
		{
			const auto                       now = sections_in(draft.snapshot_json);
			const auto                       was = sections_in(live.snapshot_json);
			std::set<long long>              changed, moved;
			std::map<long long, std::size_t> now_at;
			for(const auto& c: changes.sections)
			{
				changed.insert(c.section_id);
				if(c.kind == change_kind::moved)
				{
					moved.insert(c.section_id);
				}
			}
			for(std::size_t j = 0; j < now.size(); ++j)
			{
				now_at.emplace(now[j].id, j);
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
			for(const auto& c: changes.sections)
			{
				if(c.kind == change_kind::removed)
				{
					// Where it was: after the kept section before it in live
					// (compare places it the same way).
					std::size_t after = 0;
					const auto  at    = static_cast<std::size_t>(std::max(c.position - 1, 0));
					for(std::size_t k = std::min(at, was.size()); k-- > 0;)
					{
						const auto kept = now_at.find(was[k].id);
						if(kept != now_at.end() && !moved.contains(was[k].id))
						{
							after = kept->second + 1;
							break;
						}
					}
					fold_to(after);
				}
				else
				{
					fold_to(static_cast<std::size_t>(std::max(c.position - 1, 0)));
					next = std::max(next, static_cast<std::size_t>(c.position));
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

		void draw_changes(Wt::WContainerWidget* view_root, const view_state& view, entity_kind kind,
		                  const draft_payload& live, const draft_payload& raw_draft)
		{
			const auto draft  = as_published(raw_draft, live);
			const auto listed = [&](const std::string& key) {
				if(view.ctx.media.find_asset(key).has_value())
				{
					return true;
				}
				// A tray photo this draft places: Publish lists it first.
				const bool placed =
				  std::ranges::any_of(draft.placements, [&](const placement& p) { return p.from_tray && p.key == key; });
				return placed && view.ctx.tray.find_by_key(key).has_value();
			};
			const auto changes = compare(kind, live, draft, listed);
			if(changes.empty())
			{
				ui::add_paragraph(view_root, "This draft changes nothing.", "changes-none")->setId("changes-none");
				return;
			}
			if(!changes.fields.empty() || changes.image.has_value() || changes.album.has_value())
			{
				auto* body = add_box(view_root, "changes-item", "item", details_title(kind), change_kind::changed);
				for(const auto& f: changes.fields)
				{
					draw_field(body, view, f, "item");
				}
				if(changes.image.has_value())
				{
					draw_image(body, view, *changes.image);
				}
				if(changes.album.has_value())
				{
					draw_album(body, *changes.album, std::string{robot_gallery_anchor});
				}
			}
			if(kind == entity_kind::page)
			{
				draw_sections(view_root, view, changes, live, draft);
			}
		}

		// The view's frame: its heading, what it is a view of ("Of the page
		// “FRC”") and the way back to the editor.
		std::unique_ptr<Wt::WContainerWidget> make_view(const std::string& heading, const std::string& subject,
		                                                const std::string& editor)
		{
			auto view = std::make_unique<Wt::WContainerWidget>();
			view->setStyleClass("draft-changes");
			view->setId("draft-changes");
			ui::add_heading(view.get(), "h1", heading)->setId("changes-heading");
			ui::add_paragraph(view.get(), subject, "changes-subject")->setId("changes-subject");
			auto* back = view->addNew<Wt::WAnchor>(ui::page_link(editor));
			back->setId("changes-back");
			back->setStyleClass("changes-back");
			ui::add_text(back, "Back to the editor");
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
			view_state view{.ctx = ctx, .comment_link = comment_link, .visible = std::nullopt};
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
				auto       root = make_view(
          std::format("Changes submitted {} by {}", when, auth::display_name_for(ctx.users, sub->submitted_by)),
          subject, editor);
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
			auto root = make_view(heading, subject, editor);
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
			draw_changes(root.get(), view, kind, *live, *compared);
			return root;
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_page_changes(const std::string& slug, const render_context& ctx,
	                                               changes_which which, const comment_link_hook& comment_link)
	{
		if(!may_view(ctx.session))
		{
			return nullptr;
		}
		const auto page = ctx.content.find_page(slug);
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
