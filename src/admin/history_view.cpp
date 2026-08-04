#include "history_view.hpp"

#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/entity_snapshot.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		void set_plain_text(Wt::WText* text, const std::string& value)
		{
			// Format BEFORE text, always. WText sanitises inside setText()
			// against whatever format is current at that instant, so the
			// reverse order escapes nothing and silently drops flagged markup
			// from the string it stores. Every cell on this screen is
			// person-typed: summaries quote field names, entity labels are
			// slugs and titles, and display names come straight off an account.
			text->setTextFormat(Wt::TextFormat::Plain);
			text->setText(Wt::WString::fromUTF8(value));
		}

		void add_cell(Wt::WContainerWidget* row, const std::string& value, const std::string& style)
		{
			auto* const cell = row->addNew<Wt::WContainerWidget>();
			cell->setHtmlTagName("td");
			auto* const text = cell->addNew<Wt::WText>();
			if(!style.empty())
			{
				text->setStyleClass(style);
			}
			set_plain_text(text, value);
		}

		void add_header_cell(Wt::WContainerWidget* row, const std::string& label)
		{
			auto* const cell = row->addNew<Wt::WContainerWidget>();
			cell->setHtmlTagName("th");
			// Without scope, a screen reader cannot tell a column header from a
			// row header, and axe flags the table.
			cell->setAttributeValue("scope", "col");
			auto* const text = cell->addNew<Wt::WText>();
			set_plain_text(text, label);
		}

		// Sentence case, for a table cell rather than a JSON field. to_string()
		// stays the stored spelling; this is only ever displayed.
		std::string kind_word(entity_kind kind)
		{
			switch(kind)
			{
				case entity_kind::page:
					return "Page";
				case entity_kind::robot:
					return "Robot";
				case entity_kind::sponsor:
					return "Sponsor";
				case entity_kind::event:
					return "Event";
			}
			return "Unknown";
		}

		// What the entity is called NOW, read live rather than out of the
		// snapshot: a coach scanning the list is looking for the page they can
		// see in the pages screen, and a row labelled with a title that was
		// renamed three edits ago is a row they will not recognise.
		//
		// An entity that no longer exists says so. Its revisions stay visible —
		// history is append-only — and saying "deleted" beside them is what
		// explains why pressing Revert on one refuses.
		std::string entity_label(content_db& content, entity_kind kind, long long entity_id)
		{
			switch(kind)
			{
				case entity_kind::page:
				{
					if(const auto found = content.find_page_by_id(entity_id); found.has_value())
					{
						return found->slug;
					}
					break;
				}
				case entity_kind::robot:
				{
					if(const auto found = content.find_robot_by_id(entity_id); found.has_value())
					{
						return found->name;
					}
					break;
				}
				case entity_kind::sponsor:
				{
					if(const auto found = content.find_sponsor_by_id(entity_id); found.has_value())
					{
						return found->name;
					}
					break;
				}
				case entity_kind::event:
				{
					if(const auto found = content.find_event_by_id(entity_id); found.has_value())
					{
						return found->title;
					}
					break;
				}
			}
			return "#" + std::to_string(entity_id) + " (deleted)";
		}

		// The summary a revert records. Names the revision it restored, so the
		// history reads as a chain rather than as a pile of identical rows.
		std::string revert_summary(const revision_entry& revision)
		{
			return "Revert to revision " + std::to_string(revision.revision_no);
		}

		// Restores a robot, sponsor or event: one row, no children.
		//
		// Deliberately shaped exactly like the page path below — parse, refuse
		// on nullopt, snapshot the CURRENT row, only then write — because the
		// refusals are the point and a shortcut here would be invisible until
		// the day it blanked a sponsor.
		bool revert_simple_entity(const revision_entry& revision,
		                          content_db&           content,
		                          revision_db&          revisions,
		                          long long             actor_id)
		{
			switch(revision.kind)
			{
				case entity_kind::robot:
				{
					const auto snapshot = robot_from_json(revision.snapshot_json);
					const auto live     = content.find_robot_by_id(revision.entity_id);
					if(!snapshot.has_value() || !live.has_value())
					{
						std::cerr << "admin: revision " << revision.id
						          << " has an unreadable snapshot or names a robot that no longer exists; revert "
						             "refused\n";
						return false;
					}

					// The state being overwritten, recorded before it is
					// overwritten, so this revert is itself revertible.
					revisions.record(entity_kind::robot,
					                 revision.entity_id,
					                 to_json(*live),
					                 actor_id,
					                 revert_summary(revision));

					auto restored = *snapshot;
					// The snapshot carries no id: it describes what the row
					// said, not which row it was. The revision is what says
					// which row, and it is the only thing allowed to.
					restored.id = revision.entity_id;
					return content.update_robot(restored);
				}
				case entity_kind::sponsor:
				{
					const auto snapshot = sponsor_from_json(revision.snapshot_json);
					const auto live     = content.find_sponsor_by_id(revision.entity_id);
					if(!snapshot.has_value() || !live.has_value())
					{
						std::cerr << "admin: revision " << revision.id
						          << " has an unreadable snapshot or names a sponsor that no longer exists; revert "
						             "refused\n";
						return false;
					}

					revisions.record(entity_kind::sponsor,
					                 revision.entity_id,
					                 to_json(*live),
					                 actor_id,
					                 revert_summary(revision));

					auto restored = *snapshot;
					restored.id   = revision.entity_id;
					return content.update_sponsor(restored);
				}
				case entity_kind::event:
				{
					const auto snapshot = event_from_json(revision.snapshot_json);
					const auto live     = content.find_event_by_id(revision.entity_id);
					if(!snapshot.has_value() || !live.has_value())
					{
						std::cerr << "admin: revision " << revision.id
						          << " has an unreadable snapshot or names an event that no longer exists; revert "
						             "refused\n";
						return false;
					}

					revisions.record(entity_kind::event,
					                 revision.entity_id,
					                 to_json(*live),
					                 actor_id,
					                 revert_summary(revision));

					auto restored = *snapshot;
					restored.id   = revision.entity_id;
					return content.update_event(restored);
				}
				case entity_kind::page:
					// Unreachable: revert_to handles pages itself and never
					// calls this. Refusing rather than falling through keeps
					// that true if the dispatch above is ever rearranged.
					return false;
			}
			return false;
		}

		// ── The history screen ────────────────────────────────────────────────

		class history_screen: public admin_shell
		{
		public:
			explicit history_screen(const render_context& ctx);

		private:
			void build();
			void revert(long long revision_id);
			void report(const std::string& message);
			void announce(const std::string& message);

			// References to the stores, never to the render_context: that struct
			// is built on the stack by the page controller and lives only for
			// the duration of the render, while these handlers fire long after
			// it has gone. Same reasoning as page_editor.cpp.
			content_db&         m_content;
			revision_db&        m_revisions;
			auth::user_db&      m_users;
			auth::session_data& m_session;

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_body{nullptr};
		};

		history_screen::history_screen(const render_context& ctx):
		  admin_shell{screen::history, "History"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_session{ctx.session}
		{
			// Both live outside m_body, which build() clears: a message about
			// what a revert just did — or refused to do — must survive the
			// rebuild it triggered.
			m_summary = add_error_summary(body(), "history-summary");
			m_live    = add_live_region(body());

			m_body = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void history_screen::report(const std::string& message)
		{
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void history_screen::announce(const std::string& message)
		{
			m_summary->hide();
			set_plain_text(m_live, message);
		}

		void history_screen::build()
		{
			m_body->clear();

			auto* const intro = m_body->addNew<Wt::WText>();
			intro->setHtmlTagName("p");
			intro->setInline(false);
			set_plain_text(intro,
			               "Every saved change, newest first. Reverting restores what the site looked like before that "
			               "change, and records the revert itself — so a revert can be reverted.");

			const auto revisions = m_revisions.recent(history_row_limit);

			if(revisions.empty())
			{
				// Not an empty table. A table with headings and no rows reads
				// as a broken screen; the sentence says which it is.
				auto* const empty = m_body->addNew<Wt::WText>();
				empty->setHtmlTagName("p");
				empty->setInline(false);
				empty->setId("history-empty");
				set_plain_text(empty, "Nothing has been edited yet, so there is no history to show.");
				return;
			}

			auto* const table = m_body->addNew<Wt::WContainerWidget>();
			table->setHtmlTagName("table");
			table->setStyleClass("admin-table");

			auto* const caption = table->addNew<Wt::WContainerWidget>();
			caption->setHtmlTagName("caption");
			auto* const caption_text = caption->addNew<Wt::WText>();
			set_plain_text(caption_text, "Recent changes");

			auto* const head = table->addNew<Wt::WContainerWidget>();
			head->setHtmlTagName("thead");
			auto* const head_row = head->addNew<Wt::WContainerWidget>();
			head_row->setHtmlTagName("tr");
			add_header_cell(head_row, "When");
			add_header_cell(head_row, "Kind");
			add_header_cell(head_row, "Entity");
			add_header_cell(head_row, "Who");
			add_header_cell(head_row, "What changed");
			add_header_cell(head_row, "Restore");

			auto* const rows = table->addNew<Wt::WContainerWidget>();
			rows->setHtmlTagName("tbody");

			// One lookup per distinct actor rather than one per row: a hundred
			// rows are usually a handful of coaches, and find_user_by_id opens
			// a transaction every call.
			std::map<long long, std::string> actor_names;

			for(const auto& revision: revisions)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				add_cell(row, revision.created_at.toString("yyyy-MM-dd HH:mm").toUTF8(), "revision-when");
				add_cell(row, kind_word(revision.kind), "revision-kind");

				const auto label = entity_label(m_content, revision.kind, revision.entity_id);
				add_cell(row, label, "revision-entity");

				auto found = actor_names.find(revision.actor_id);
				if(found == actor_names.end())
				{
					const auto user = m_users.find_user_by_id(revision.actor_id);
					// Revisions reference actor_id only, never a name, exactly
					// as auth_event does: a removed account must leave rows
					// that say what happened without saying who it was. The
					// row still has to render, so the absence is spelled out
					// rather than left blank — a blank cell reads as a bug.
					found = actor_names.emplace(revision.actor_id,
					                            user.has_value() ? user->display_name : std::string{"(deleted user)"})
					          .first;
				}
				add_cell(row, found->second, "revision-actor");

				add_cell(row, revision.summary, "revision-summary");

				auto* const action = row->addNew<Wt::WContainerWidget>();
				action->setHtmlTagName("td");

				// A button, never a link. This mutates live content, and a
				// link would put a destructive act behind a GET that a
				// prefetcher or a crawler can follow. It is inside the page's
				// own form (Wt's progressive-bootstrap fallback wraps the body
				// in one), so it submits with JavaScript disabled — and this
				// screen adds no <form> of its own, because HTML5 forbids
				// nesting one inside another.
				auto* const button = action->addNew<Wt::WPushButton>("Revert");
				button->setId("revert-" + std::to_string(revision.id));
				button->setStyleClass("button button-secondary");
				// Every button on the screen would otherwise be named
				// "Revert", so a screen-reader user tabbing the table hears
				// nothing that says which change they are about to undo. The
				// visible word stays inside the accessible name, as WCAG 2.5.3
				// requires.
				button->setAttributeValue("aria-label",
				                          Wt::WString::fromUTF8("Revert " + kind_word(revision.kind) + " " + label +
				                                                " to revision " + std::to_string(revision.revision_no)));

				const auto target = revision.id;
				button->clicked().connect([this, target] { revert(target); });
			}
		}

		void history_screen::revert(long long revision_id)
		{
			const auto revision = m_revisions.find_revision(revision_id);

			if(!revert_to(revision_id, m_content, m_revisions, m_session.user_id))
			{
				// Deliberately not "reverted successfully" with a quiet log
				// line. revert_to refuses exactly when restoring anyway would
				// blank live content, so the person who pressed the button has
				// to be told it did not happen.
				report("Nothing was reverted. That revision's snapshot could not be read, or the content it belongs "
				       "to no longer exists.");
				build();
				return;
			}

			// Read back off the revision rather than trusting a captured
			// label: build() has not run yet, and the entity may have been
			// renamed by the very revert that just happened.
			const auto what = revision.has_value()
			                    ? kind_word(revision->kind) + " " +
			                        entity_label(m_content, revision->kind, revision->entity_id) + " restored to " +
			                        "revision " + std::to_string(revision->revision_no)
			                    : std::string{"Content restored"};

			announce(what + ". The change this undid is now itself in the history, so it can be put back.");
			build();
		}
	} // namespace

	bool revert_to(long long revision_id, content_db& content, revision_db& revisions, long long actor_id)
	{
		const auto revision = revisions.find_revision(revision_id);
		if(!revision.has_value())
		{
			return false;
		}

		if(revision->kind != entity_kind::page)
		{
			return revert_simple_entity(*revision, content, revisions, actor_id);
		}

		const auto snapshot = page_from_json(revision->snapshot_json);
		if(!snapshot.has_value())
		{
			// A snapshot that does not parse — or that carries a different
			// entity_kind than this revision claims — is a corrupted row.
			// Restoring a default-constructed page would blank the page AND
			// record the blanking as a successful revert, which is the one
			// outcome history exists to make impossible. page_from_json
			// already checks the discriminator; the only thing required here
			// is to propagate its nullopt rather than swallow it.
			std::cerr << "admin: revision " << revision_id << " has an unreadable snapshot; revert refused\n";
			return false;
		}

		// Snapshot the CURRENT state first, so the revert is itself revertible
		// before anything is overwritten.
		const auto live = content.find_page_by_id(revision->entity_id);
		if(!live.has_value())
		{
			// The page was deleted. There is nothing to write the snapshot
			// back onto: add_page would issue a NEW id, orphaning every
			// revision keyed on the old one and silently forking the history
			// this screen exists to keep honest.
			std::cerr << "admin: revision " << revision_id << " names a page that no longer exists; revert refused\n";
			return false;
		}

		page_snapshot current;
		current.page     = *live;
		current.sections = content.load_sections(revision->entity_id);
		revisions.record(entity_kind::page,
		                 revision->entity_id,
		                 to_json(current),
		                 actor_id,
		                 revert_summary(*revision));

		auto restored = snapshot->page;
		// The snapshot describes what the page said, not which page it was.
		// The revision is what says which page.
		restored.id = revision->entity_id;
		content.update_page(restored);

		// The section SET is restored, not just each section's fields: a
		// section added after the snapshot must go, or the page comes back
		// carrying content the revision never contained — and the history
		// screen would be claiming to have restored something it did not.
		for(const auto& existing: content.load_sections(revision->entity_id))
		{
			content.delete_section(existing.id);
		}
		for(auto section: snapshot->sections)
		{
			// The revision knows which page it belongs to. Never the snapshot,
			// which carries no page_id at all — leaving it at 0 would insert
			// every restored section as an orphan and blank the page.
			section.page_id = revision->entity_id;
			content.add_section(section);
		}
		// Section ids are new, so the ordinals a snapshot carried are what
		// decides the order; renumbering to 1..n leaves the page in the shape
		// the rest of the editor assumes rather than one with gaps in it.
		content.renumber_sections(revision->entity_id);

		return true;
	}

	std::unique_ptr<Wt::WWidget> make_history_view(const render_context& ctx)
	{
		return std::make_unique<history_screen>(ctx);
	}
} // namespace admin
