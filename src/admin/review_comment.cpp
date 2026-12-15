#include "review_comment.hpp"

#include <Wt/WAnchor.h>

#include <format>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/editor_anchors.hpp"
#include "auth/capability.hpp"
#include "tasks/task_db.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/page_link.hpp"
#include "widgets/render_context.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		// The words a person typed, as one quoted line: every run of
		// whitespace one space, the ends trimmed, and the characters Markdown
		// would read as formatting escaped, so the quote reads as typed.
		std::string as_typed(std::string_view text)
		{
			constexpr std::string_view special = "\\`*_[]<>#|~!";
			std::string                out;
			bool                       space = false;
			for(const char c: text)
			{
				if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v')
				{
					space = !out.empty();
					continue;
				}
				if(space)
				{
					out += ' ';
					space = false;
				}
				if(special.find(c) != std::string_view::npos)
				{
					out += '\\';
				}
				out += c;
				// "@" then U+2060 WORD JOINER: it still reads "@Sam", but
				// tasks::parse_mentions matches a name right after the "@",
				// and no display name starts with a character that draws
				// nothing (display_name_refusal), so a quote mentions nobody.
				if(c == '@')
				{
					out += "\u2060";
				}
			}
			return out;
		}

		// At most quote_limit code points, then "…"; never a cut inside a
		// character or an escape.
		std::string capped(const std::string& text)
		{
			std::size_t points = 0;
			for(std::size_t i = 0; i < text.size(); ++i)
			{
				if((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80)
				{
					continue;
				}
				if(points == quote_limit)
				{
					auto cut = i;
					// An escape's backslash never ends the quote alone.
					if(cut > 0 && text[cut - 1] == '\\' && (cut < 2 || text[cut - 2] != '\\'))
					{
						--cut;
					}
					return text.substr(0, cut) + "…";
				}
				++points;
			}
			return text;
		}

		std::string kind_words(change_kind kind)
		{
			switch(kind)
			{
			case change_kind::changed:
				return "changed";
			case change_kind::added:
				return "added";
			case change_kind::removed:
				return "removed";
			case change_kind::replaced:
				return "replaced";
			case change_kind::words_changed:
				return "words changed";
			case change_kind::moved:
				return "moved";
			}
			return "changed";
		}

		// A photo's own words never reach a quote, wherever they appear.
		bool is_photo_words(std::string_view field)
		{
			return field == "Caption" || field == "Alt text" || field == "Credit" || field == "Decorative";
		}

		// "Body — removed “fourth”, added “third”": the label and what the
		// reader would see change.
		std::string field_quote(const field_change& f)
		{
			if(is_photo_words(f.field))
			{
				return f.field + " changed";
			}
			if(f.spacing_only)
			{
				return f.field + " — spacing changed";
			}
			std::string removed, added;
			const auto  join = [](std::string& into, const std::string& words) {
        const auto q = as_typed(words);
        if(q.empty())
        {
          return;
        }
        into += into.empty() ? q : " … " + q;
			};
			for(const auto& run: f.text.runs)
			{
				if(run.kind == diff::op::removed)
				{
					join(removed, run.text);
				}
				else if(run.kind == diff::op::added)
				{
					join(added, run.text);
				}
			}
			std::vector<std::string> parts;
			if(!removed.empty())
			{
				parts.push_back("removed “" + removed + "”");
			}
			if(!added.empty())
			{
				parts.push_back("added “" + added + "”");
			}
			for(const auto& note: f.text.format_notes)
			{
				parts.push_back(as_typed(note));
			}
			if(parts.empty())
			{
				return f.field + " changed";
			}
			std::string out = f.field + " — ";
			for(std::size_t i = 0; i < parts.size(); ++i)
			{
				out += (i == 0 ? "" : ", ") + parts[i];
			}
			return out;
		}

		// "Photo 6 of 12, replaced": its position, never its words.
		std::string photo_quote(const photo_change& p)
		{
			return std::format("Photo {} of {}, {}", p.position, p.count, kind_words(p.kind));
		}

		void album_targets(std::vector<change_target>& out, const album_changes& album, const std::string& id)
		{
			for(const auto& p: album.photos)
			{
				out.push_back({p.id, photo_quote(p)});
			}
			if(!album.moves.empty())
			{
				std::string line = "Photos moved: ";
				for(std::size_t i = 0; i < album.moves.size(); ++i)
				{
					line += std::format("{}{} → {}", i == 0 ? "" : ", ", album.moves[i].from, album.moves[i].to);
				}
				out.push_back({id + "-moves", line});
			}
		}

		// "Section 4 · Text · “Our season”": the section's title as the view
		// heads its box.
		std::string section_name(const section_changes& s)
		{
			auto out = std::format("Section {} · {}", s.position, as_typed(s.type));
			if(!s.heading.empty())
			{
				out += " · “" + as_typed(s.heading) + "”";
			}
			return out;
		}

		bool may_view_changes(const auth::session_data& session)
		{
			return auth::can(session.capabilities, auth::capability::draft_content) ||
			       auth::can(session.capabilities, auth::capability::administer_site);
		}

		constexpr std::string_view anchor_prefix = "change-";
	} // namespace

	std::string field_change_id(std::string_view owner, std::string_view field)
	{
		std::string out;
		for(const char c: field)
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
		return std::string{owner} + "-" + out;
	}

	std::vector<change_target> comment_targets(const item_changes& changes)
	{
		std::vector<change_target> out;
		for(const auto& f: changes.fields)
		{
			out.push_back({field_change_id("item", f.field), field_quote(f)});
		}
		if(changes.image.has_value())
		{
			const auto* name = changes.kind == entity_kind::sponsor ? "Logo" : "Main photo";
			out.push_back({changes.image->id, std::format("{}, {}", name, kind_words(changes.image->kind))});
		}
		if(changes.album.has_value())
		{
			album_targets(out, *changes.album, std::string{robot_gallery_anchor});
		}
		for(const auto& s: changes.sections)
		{
			const bool whole = s.kind == change_kind::added || s.kind == change_kind::removed;
			if(s.moved_from.has_value())
			{
				out.push_back({s.id, std::format("Section {}, moved from section {}", s.position, *s.moved_from)});
			}
			if(!whole)
			{
				for(const auto& f: s.fields)
				{
					out.push_back(
					  {field_change_id(s.id, f.field), std::format("Section {}, {}", s.position, field_quote(f))});
				}
			}
			if(s.image.has_value())
			{
				out.push_back({s.image->id, std::format("Section {} image, {}", s.position, kind_words(s.image->kind))});
			}
			if(s.album.has_value())
			{
				album_targets(out, *s.album, s.id + "-album");
			}
			if(whole)
			{
				out.push_back({s.id, section_name(s) + ", " + kind_words(s.kind)});
			}
		}
		for(auto& t: out)
		{
			t.quote = capped(t.quote);
		}
		return out;
	}

	std::string comment_path(long long task_id, int number, std::string_view change_id)
	{
		return tasks::task_comment_path(task_id, number, change_anchor(change_id).substr(anchor_prefix.size()));
	}

	std::optional<std::string> review_comment_prefill(const render_context& ctx, const tasks::review_of& review,
	                                                  int number, std::string_view segment)
	{
		if(!may_view_changes(ctx.session) || segment.empty())
		{
			return std::nullopt;
		}
		const auto kind = entity_kind_from_string(review.kind);
		if(!kind.has_value())
		{
			return std::nullopt;
		}
		std::string id_or_slug = std::to_string(review.entity_id);
		if(*kind == entity_kind::page)
		{
			const auto page = ctx.content.find_page_by_id(review.entity_id);
			if(!page.has_value())
			{
				return std::nullopt;
			}
			id_or_slug = page->slug;
		}
		const auto sub = ctx.drafts.find_submission(*kind, review.entity_id, number);
		if(!sub.has_value())
		{
			return std::nullopt;
		}
		const auto anchor = std::string{anchor_prefix} + std::string{segment};
		for(const auto& t: comment_targets(changes_for_view(ctx, *kind, sub->live, sub->submitted)))
		{
			if(change_anchor(t.id) != anchor)
			{
				continue;
			}
			auto site = ctx.site_url;
			while(!site.empty() && site.back() == '/')
			{
				site.pop_back();
			}
			return "> " + t.quote + "\n\n[See this change](" + site +
			       changes_path(*kind, id_or_slug, {.of = changes_of::submission, .number = number}) + "#" + anchor +
			       ")";
		}
		return std::nullopt;
	}

	comment_link_hook review_comment_links(const render_context& ctx, entity_kind kind, long long id, int number)
	{
		if(!auth::can(ctx.session.capabilities, auth::capability::use_task_board))
		{
			return {};
		}
		const auto task = ctx.tasks_store.review_task_for(tasks::review_of{std::string{to_string(kind)}, id});
		if(!task.has_value())
		{
			return {};
		}
		return [task_id = task->id, number](Wt::WContainerWidget* where, const std::string& change_id) {
			auto* const link = where->addNew<Wt::WAnchor>(ui::page_link(comment_path(task_id, number, change_id)));
			link->setStyleClass("changes-comment");
			ui::add_text(link, "Comment on this change");
		};
	}
} // namespace admin
