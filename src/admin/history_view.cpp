#include "history_view.hpp"

#include <Wt/WText.h>

#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "admin/draft_publish_steps.hpp"
#include "admin/robot_album.hpp"
#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/sponsor_order.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "display/date_format.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scroll_region.hpp"

namespace admin
{
	namespace
	{
		// kind_word() lives in editor_widgets.hpp: the dashboard shows the same
		// rows, and two copies of that mapping would let one screen call
		// something a "Page" while the other called it a "page".

		// The summary the revision recorded before a revert carries.
		//
		// Worded as STATE, not as an action, and that is the whole point. The
		// row is committed before the write is attempted — it has to be, or a
		// revert that succeeded could go unrecorded — so it also exists after
		// a revert that refused or rolled back. "Revert to revision 1" on such
		// a row would have the history assert an action that did not happen,
		// on the same screen that is simultaneously saying nothing was
		// reverted. The content of the snapshot was always truthful; only the
		// sentence was not.
		//
		// It still names the revision, so the history reads as a chain rather
		// than as a pile of identical rows.
		std::string revert_summary(const revision_entry& revision)
		{
			return "State before an attempted revert to revision " + std::to_string(revision.revision_no);
		}

		// A restore's history entry says something different on purpose: there
		// was no state before it, so "State before…" would be a lie in the one
		// place the history is supposed to be literal.
		std::string restore_summary(const revision_entry& revision)
		{
			return "Restored from revision " + std::to_string(revision.revision_no);
		}

		// Whether `slug` is free for the entity that already holds `owner_id`
		// to take, given every slug currently in use.
		//
		// The uniqueness half. page_slug_usable() below adds the other two
		// rules page_editor::save() applies; this is separate because a robot
		// slug is subject to uniqueness but not to the page reserved list.
		//
		// Nothing in the schema enforces uniqueness, and a revert is the OTHER
		// way a slug gets written. content_db::find_page and find_robot
		// both resolve a slug through Dbo's resultValue(), which THROWS on a
		// multi-row result rather than picking one — so a duplicate does not
		// leave one page quietly unreachable, it takes BOTH of them down with
		// a 500, and the only way back is a hand edit to a database this UI
		// would also refuse to open.
		//
		// Every step to that state is something the UI permits: page A is
		// slugged 'frc' and a revision snapshots it; a coach renames A to
		// 'frc-2024'; a new page B takes the freed 'frc'; someone presses
		// Revert on A's old revision. Without this check the revert succeeds
		// and /frc and /admin/pages/frc both start throwing.
		bool slug_is_free(const std::vector<std::pair<long long, std::string>>& in_use, const std::string& slug,
		                  long long owner_id)
		{
			for(const auto& [id, existing]: in_use)
			{
				if(id != owner_id && existing == slug)
				{
					return false;
				}
			}
			return true;
		}

		std::vector<std::pair<long long, std::string>> page_slugs(content_db& content)
		{
			std::vector<std::pair<long long, std::string>> out;
			// false: draft pages hold slugs too, and a slug colliding with a
			// draft is exactly as fatal as one colliding with a live page.
			for(const auto& page: content.load_pages(false))
			{
				out.emplace_back(page.id, page.slug);
			}
			return out;
		}

		std::vector<std::pair<long long, std::string>> robot_slugs(content_db& content)
		{
			std::vector<std::pair<long long, std::string>> out;
			for(const auto& robot: content.load_robots())
			{
				out.emplace_back(robot.id, robot.slug);
			}
			return out;
		}

		// All three rules page_editor::save() applies to a slug, so a revert
		// cannot write one the editor would have refused.
		//
		// Uniqueness is the one that 500s two pages at once. The other two are
		// milder but real: a slug that has SINCE become reserved leaves the
		// page shadowed by whatever Wt's httpd now claims under that prefix —
		// silently, with no redirect — and a slug slugify() would change
		// cannot be carried by a URL at all, a slash above all, which makes
		// the path parse as two segments and never reach the page.
		bool page_slug_usable(content_db& content, const std::string& slug, long long page_id)
		{
			return slug_is_free(page_slugs(content), slug, page_id) && !paths::reserved_slugs().contains(slug) &&
			       paths::slugify(slug) == slug;
		}

		// Robots live under /robots/<slug>, so the page reserved list does not
		// apply to them — but uniqueness and sluggability both do. find_robot
		// resolves through resultValue() exactly as find_page does.
		bool robot_slug_usable(content_db& content, const std::string& slug, long long robot_id)
		{
			return slug_is_free(robot_slugs(content), slug, robot_id) && paths::slugify(slug) == slug;
		}

		// Whether a reverted robot, sponsor or event is on the site afterwards.
		// A revert restores what the item SAID, never whether it is shown:
		// the row keeps its current Live / Not on site, so going back to a
		// snapshot taken while it was Live cannot put a Not-on-site item on
		// the site behind its publish step. A deleted item has no current
		// value, and comes back Not on site, as a new item starts; publishing
		// it is the editor's step. What goes into the history for a restore
		// is the row as restored, so the two never disagree.
		template<class Entry>
		bool published_after_revert(const std::optional<Entry>& live)
		{
			return live.has_value() && live->published;
		}

		// Restores a robot, sponsor or event: one row, no children.
		//
		// Deliberately shaped exactly like the page path below — parse, refuse
		// on nullopt, snapshot the CURRENT row, only then write — because the
		// refusals are the point and a shortcut here would be invisible until
		// the day it blanked a sponsor.
		bool revert_simple_entity(const revision_entry& revision, content_db& content, revision_db& revisions,
		                          long long actor_id, revert_error* reason)
		{
			const auto refuse = [reason](revert_error why) {
				if(reason != nullptr)
				{
					*reason = why;
				}
				return false;
			};
			// Deleted between the find above and the update, by another coach
			// or tab: the page path's rule. A current-state revision is already
			// recorded, so this is a write that did not land, and pressing the
			// button again takes the restore path.
			const auto gone_meanwhile = [&] {
				std::cerr << "admin: revision " << revision.id << " names a row deleted mid-revert; nothing written\n";
				return refuse(revert_error::write_failed);
			};

			switch(revision.kind)
			{
			case entity_kind::robot:
			{
				const auto snapshot = robot_from_json(revision.snapshot_json);
				if(!snapshot.has_value())
				{
					std::cerr << "admin: revision " << revision.id << " has an unreadable snapshot; revert refused\n";
					return refuse(revert_error::unreadable_snapshot);
				}
				const auto live = content.find_robot_by_id(revision.entity_id);

				// A robot slug reaches find_robot(), which resolves it
				// through resultValue() exactly as find_page() does, so a
				// duplicate 500s both robots rather than hiding one. See
				// slug_is_free.
				if(!robot_slug_usable(content, snapshot->slug, revision.entity_id))
				{
					std::cerr << "admin: revision " << revision.id << " would restore the robot slug '" << snapshot->slug
					          << "', which is taken or not a usable URL segment; revert "
					             "refused\n";
					return refuse(revert_error::slug_unusable);
				}

				// The state being overwritten, recorded before it is
				// overwritten, so this revert is itself revertible. When
				// the row is GONE there is no such state — that is what
				// deleted means — so what goes down is the state being
				// restored, which is what the site will say once this
				// succeeds.
				auto restored = *snapshot;
				// The snapshot carries no id: it describes what the row
				// said, not which row it was. The revision is what says
				// which row, and it is the only thing allowed to.
				restored.id        = revision.entity_id;
				restored.published = published_after_revert(live);

				revisions.record(entity_kind::robot, revision.entity_id,
				                 live.has_value() ? to_json(*live) : to_json(restored), actor_id,
				                 live.has_value() ? revert_summary(revision) : restore_summary(revision));
				if(live.has_value())
				{
					return content.update_robot(restored) ? true : gone_meanwhile();
				}
				return content.restore_robot(restored, revision.entity_id) ? true : refuse(revert_error::id_taken);
			}
			case entity_kind::sponsor:
			{
				const auto snapshot = sponsor_from_json(revision.snapshot_json);
				if(!snapshot.has_value())
				{
					std::cerr << "admin: revision " << revision.id << " has an unreadable snapshot; revert refused\n";
					return refuse(revert_error::unreadable_snapshot);
				}
				const auto live = content.find_sponsor_by_id(revision.entity_id);

				// See the robot branch: with the row gone there is no
				// current state to record, so the restored state is what
				// goes down.
				auto restored      = *snapshot;
				restored.id        = revision.entity_id;
				restored.published = published_after_revert(live);

				revisions.record(entity_kind::sponsor, revision.entity_id,
				                 live.has_value() ? to_json(*live) : to_json(restored), actor_id,
				                 live.has_value() ? revert_summary(revision) : restore_summary(revision));
				if(live.has_value())
				{
					return content.update_sponsor(restored) ? true : gone_meanwhile();
				}
				return content.restore_sponsor(restored, revision.entity_id) ? true : refuse(revert_error::id_taken);
			}
			case entity_kind::event:
			{
				const auto snapshot = event_from_json(revision.snapshot_json);
				if(!snapshot.has_value())
				{
					std::cerr << "admin: revision " << revision.id << " has an unreadable snapshot; revert refused\n";
					return refuse(revert_error::unreadable_snapshot);
				}
				const auto live = content.find_event_by_id(revision.entity_id);

				// See the robot branch: with the row gone there is no
				// current state to record, so the restored state is what
				// goes down.
				auto restored      = *snapshot;
				restored.id        = revision.entity_id;
				restored.published = published_after_revert(live);

				revisions.record(entity_kind::event, revision.entity_id,
				                 live.has_value() ? to_json(*live) : to_json(restored), actor_id,
				                 live.has_value() ? revert_summary(revision) : restore_summary(revision));
				if(live.has_value())
				{
					return content.update_event(restored) ? true : gone_meanwhile();
				}
				return content.restore_event(restored, revision.entity_id) ? true : refuse(revert_error::id_taken);
			}
			case entity_kind::page:
				// Unreachable: revert_to handles pages itself and never
				// calls this. Refusing rather than falling through keeps
				// that true if the dispatch above is ever rearranged.
				return refuse(revert_error::unknown_revision);
			}
			return refuse(revert_error::unknown_revision);
		}

		// ── The history screen ────────────────────────────────────────────────

		class history_screen: public admin_shell
		{
		public:
			explicit history_screen(const render_context& ctx);

		private:
			void build();
			void revert(long long revision_id);

			// References to the stores, never to the render_context: that struct
			// is built on the stack by the page controller and lives only for
			// the duration of the render, while these handlers fire long after
			// it has gone. Same reasoning as page_editor.cpp.
			content_db&         m_content;
			revision_db&        m_revisions;
			auth::user_db&      m_users;
			auth::session_data& m_session;
			// For the sign-in re-check a revert runs first (revocation.hpp).
			std::function<void()> m_on_signed_out;
			// The reader's Dates and times: render_context::formats refers to
			// northtown_app's live value, which outlives this screen.
			const display::date_format& m_formats;
			// A copy, for the robot album a slug revert moves (robot_album.hpp).
			render_context m_ctx;

			Wt::WContainerWidget* m_body{nullptr};
		};

		history_screen::history_screen(const render_context& ctx):
		  admin_shell{screen::history, "History", access_of(ctx.session)},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out},
		  m_formats{ctx.formats},
		  m_ctx{ctx}
		{
			// Both live outside m_body, which build() clears: a message about
			// what a revert just did — or refused to do — must survive the
			// rebuild it triggered.
			attach_status("history-summary");

			m_body = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void history_screen::build()
		{
			m_body->clear();

			auto* const intro = m_body->addNew<Wt::WText>();
			intro->setHtmlTagName("p");
			intro->setInline(false);
			set_plain_text(intro,
			               "Every saved change, newest first. Reverting restores what the site looked like before that "
			               "change, and records the revert itself — so a revert can be reverted. If the page, robot, "
			               "sponsor or event has since been deleted, the button says Restore instead: it brings the "
			               "content back exactly as that change left it. Deleting is no longer permanent.");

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

			auto* const rows = ui::add_scrolling_table(m_body, "Recent changes",
			                                           {"When", "Kind", "Entity", "Who", "What changed", "Restore"});

			// One lookup per distinct actor rather than one per row: a hundred
			// rows are usually a handful of coaches, and find_user_by_id opens
			// a transaction every call.
			std::map<long long, std::string> actor_names;

			// Once per build, not per row: team_zone() locks and looks the zone up.
			const auto* const zone = attendance::team_zone().value_or(nullptr);
			for(const auto& revision: revisions)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				add_cell(row, ui::short_when(revision.created_at, m_formats, zone), "revision-when");
				add_cell(row, kind_word(revision.kind), "revision-kind");

				const auto entity = entity_label(m_content, revision.kind, revision.entity_id);
				add_cell(row, entity.label, "revision-entity");

				auto found = actor_names.find(revision.actor_id);
				if(found == actor_names.end())
				{
					// Revisions reference actor_id only, never a name, exactly
					// as auth_event does: a removed account must leave rows
					// that say what happened without saying who it was. The
					// row still has to render, so the absence is spelled out
					// rather than left blank — a blank cell reads as a bug.
					//
					// This said "(deleted user)" until the eight copies of
					// this lookup were consolidated, which is how the
					// disagreement showed up: the History screen called a
					// departed coach something the five task screens did not.
					found = actor_names.emplace(revision.actor_id, auth::display_name_for(m_users, revision.actor_id)).first;
				}
				add_cell(row, found->second, "revision-actor");

				add_cell(row, revision.summary, "revision-summary");

				auto* const action = row->addNew<Wt::WContainerWidget>();
				action->setHtmlTagName("td");

				// A deleted entity used to get no button and a "cannot be
				// restored" note, because revert_to refused it: add_page
				// issues a NEW id, which would orphan every revision keyed on
				// the old one. content_db::restore_page and its three siblings
				// removed that reason, so the row gets a real control — the
				// same one, labelled for what it will actually do.
				const bool restoring = !entity.exists;

				// A move on the Pages or Sponsors list records the item as it
				// stood, and a revert keeps the current order, so its Revert
				// would put back no order and at most content another row
				// already offers. It says where the order is set instead.
				if(is_reorder_summary(revision.summary))
				{
					auto* const none = ui::add_text(action, revision.kind == entity_kind::sponsor
					                                          ? std::string{sponsor_order_set_where}
					                                          : std::string{"The order is set on the Pages list."});
					none->setId("revert-none-" + std::to_string(revision.id));
					continue;
				}

				// A button, never a link. This mutates live content, and a
				// link would put a destructive act behind a GET that a
				// prefetcher or a crawler can follow. It is inside the page's
				// own form (Wt's progressive-bootstrap fallback wraps the body
				// in one), so it submits with JavaScript disabled — and this
				// screen adds no <form> of its own, because HTML5 forbids
				// nesting one inside another.
				auto* const button = ui::add_button(action, restoring ? "Restore" : "Revert", ui::button_kind::secondary,
				                                    "revert-" + std::to_string(revision.id));
				// Every button on the screen would otherwise be named
				// "Revert", so a screen-reader user tabbing the table hears
				// nothing that says which change they are about to undo. The
				// visible word stays inside the accessible name, as WCAG 2.5.3
				// requires.
				// The visible word stays inside the accessible name, as WCAG
				// 2.5.3 requires — which means it has to follow the label,
				// not be hard-coded to "Revert" while the button says
				// "Restore".
				button->setAttributeValue("aria-label",
				                          Wt::WString::fromUTF8(std::string{restoring ? "Restore " : "Revert "} +
				                                                kind_word(revision.kind) + " " + entity.label +
				                                                (restoring ? " from revision " : " to revision ") +
				                                                std::to_string(revision.revision_no)));

				const auto target = revision.id;
				button->clicked().connect([this, target] { revert(target); });
			}
		}

		void history_screen::revert(long long revision_id)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "reverted"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			const auto revision = m_revisions.find_revision(revision_id);

			// A robot revert that changes the slug moves its Gallery album too,
			// as the editor's Save does — refused first if the restored slug's
			// album already holds photos (robot_album.hpp).
			std::string album_from;
			std::string album_to;
			if(revision.has_value() && revision->kind == entity_kind::robot)
			{
				const auto snapshot = robot_from_json(revision->snapshot_json);
				const auto live     = m_content.find_robot_by_id(revision->entity_id);
				if(snapshot.has_value() && live.has_value() && snapshot->slug != live->slug)
				{
					album_from = live->slug;
					album_to   = snapshot->slug;
					if(const auto refusal = robot_album_move_refusal(m_ctx, album_from, album_to); !refusal.empty())
					{
						report("Nothing was reverted. " + refusal);
						build();
						return;
					}
				}
			}

			// A page's revert replaces its sections, each under a new id
			// (revert_to), so the sections it had are gone: their places go
			// with them once it has run (alt text per use). A restored section
			// showing the image of exactly one removed place takes that place's
			// words under its new id (places_after_revert); any other is
			// undescribed until a coach describes it, which Missing
			// descriptions lists and the message counts.
			std::vector<long long> sections_before;
			if(revision.has_value() && revision->kind == entity_kind::page)
			{
				for(const auto& section: m_content.load_sections(revision->entity_id))
				{
					sections_before.push_back(section.id);
				}
			}

			revert_error reason = revert_error::none;
			if(!revert_to(revision_id, m_content, m_revisions, m_session.user_id, &reason))
			{
				// Deliberately not "reverted successfully" with a quiet log
				// line. revert_to refuses exactly when restoring anyway would
				// blank live content, so the person who pressed the button has
				// to be told it did not happen — and told WHICH of the five
				// refusals they hit.
				//
				// The previous version named two causes for all five. A coach
				// who hit the slug conflict — the only one reachable purely
				// through ordinary use of the CMS — was told the snapshot was
				// unreadable and the content was deleted, neither of which was
				// true, while the reason they could actually have acted on went
				// to stderr.
				report("Nothing was reverted. " + std::string{describe(reason)});
				build();
				return;
			}
			// The item is changed on the site: every working copy begun before
			// is stale (working-copy spec). After the revert has committed, in
			// the draft domain; never throws, and a failure leaves the revert.
			if(revision.has_value())
			{
				m_ctx.drafts.raise_after_live_write(revision->kind, revision->entity_id);
			}

			// Read back off the revision rather than trusting a captured
			// label: build() has not run yet, and the entity may have been
			// renamed by the very revert that just happened.
			const auto what = revision.has_value()
			                    ? kind_word(revision->kind) + " " +
			                        entity_label(m_content, revision->kind, revision->entity_id).label +
			                        " restored to revision " + std::to_string(revision->revision_no)
			                    : std::string{"Content restored"};

			std::string words_note;
			if(revision.has_value() && revision->kind == entity_kind::page)
			{
				const auto now         = m_content.load_sections(revision->entity_id);
				int        undescribed = 0;
				const auto left        = move_places_after_revert(m_ctx, sections_before, now, undescribed);
				if(undescribed == 1)
				{
					words_note = " 1 image on this page now needs a description: Missing descriptions lists it.";
				}
				else if(undescribed > 1)
				{
					words_note = " " + std::to_string(undescribed) +
					             " images on this page now need a description: Missing descriptions lists them.";
				}
				if(!left.empty())
				{
					report(what + ". " + left + words_note);
					build();
					return;
				}
			}

			if(const auto stayed = move_robot_album(m_ctx, album_from, album_to); !stayed.empty())
			{
				report(what + ". " + stayed);
				build();
				return;
			}
			// The images left undescribed are the note, kept in place: an
			// undescribed place draws nothing on the public page, which the
			// coach must still act on after the confirmation has faded.
			announce(what + ". The change this undid is now itself in the history, so it can be put back.",
			         text::trim(words_note));
			build();
		}
	} // namespace

	// What the entity is called NOW, read live rather than out of the
	// snapshot: a coach scanning the list is looking for the page they can
	// see in the pages screen, and a row labelled with a title that was
	// renamed three edits ago is a row they will not recognise.
	//
	// An entity that no longer exists says so, and says it in the row
	// rather than only in a refusal after the fact.
	entity_ref entity_label(content_db& content, entity_kind kind, long long entity_id)
	{
		switch(kind)
		{
		case entity_kind::page:
		{
			if(const auto found = content.find_page_by_id(entity_id); found.has_value())
			{
				return entity_ref{found->slug, true};
			}
			break;
		}
		case entity_kind::robot:
		{
			if(const auto found = content.find_robot_by_id(entity_id); found.has_value())
			{
				return entity_ref{found->name, true};
			}
			break;
		}
		case entity_kind::sponsor:
		{
			if(const auto found = content.find_sponsor_by_id(entity_id); found.has_value())
			{
				return entity_ref{found->name, true};
			}
			break;
		}
		case entity_kind::event:
		{
			if(const auto found = content.find_event_by_id(entity_id); found.has_value())
			{
				return entity_ref{found->title, true};
			}
			break;
		}
		}
		return entity_ref{"#" + std::to_string(entity_id) + " (deleted)", false};
	}

	std::string_view describe(revert_error reason)
	{
		switch(reason)
		{
		case revert_error::none:
			return "Restored.";
		case revert_error::unknown_revision:
			return "That change is no longer in the history, so nothing was reverted. "
			       "Reload the page to see the current history.";
		case revert_error::unreadable_snapshot:
			return "That change's saved copy could not be read, so nothing was reverted. "
			       "Reverting it would have blanked the content rather than restored it.";
		case revert_error::id_taken:
			return "That content cannot be restored: the record it used to occupy now belongs to "
			       "something else. Nothing was changed.";
		case revert_error::slug_unusable:
			// The one refusal reachable purely through ordinary use of the
			// CMS, so it is the one that has to tell a coach what to DO.
			return "The web address that change would restore cannot be used: other content has taken it "
			       "since, or it is an address the site reserves. Rename that other content first, then "
			       "revert again.";
		case revert_error::write_failed:
			return "The site could not save the restored content, so nothing was changed. "
			       "Someone else may be editing at the same moment — try again in a few seconds.";
		}
		return "Nothing was reverted.";
	}

	bool revert_to(long long revision_id, content_db& content, revision_db& revisions, long long actor_id,
	               revert_error* reason)
	{
		// Set on every path, so a caller reading it after a false return is
		// never looking at a stale value from an earlier call.
		const auto refuse = [reason](revert_error why) {
			if(reason != nullptr)
			{
				*reason = why;
			}
			return false;
		};
		if(reason != nullptr)
		{
			*reason = revert_error::none;
		}

		const auto revision = revisions.find_revision(revision_id);
		if(!revision.has_value())
		{
			return refuse(revert_error::unknown_revision);
		}

		if(revision->kind != entity_kind::page)
		{
			// A lock timeout or backend error, from record() (a separate
			// connection taking BEGIN IMMEDIATE) or from the write, is
			// write_failed, as on the page path below: escaping into the click
			// handler, it would be Wt's error page on the screen meant for
			// recovering from mistakes.
			try
			{
				return revert_simple_entity(*revision, content, revisions, actor_id, reason);
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: revert of revision " << revision_id << " failed: " << e.what() << "\n";
				return refuse(revert_error::write_failed);
			}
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
			return refuse(revert_error::unreadable_snapshot);
		}

		// All three slug rules page_editor::save() applies, re-run because a
		// revert is the other way a slug gets written — and a RESTORE is the
		// third. Checked before the live/deleted split below so it covers both
		// paths: a deleted page excludes nothing from the uniqueness check, so
		// a slug taken since the deletion is refused here rather than
		// producing two live pages sharing one, which find_page() resolves
		// through resultValue() and 500s BOTH of.
		//
		// Before the current-state revision is recorded either way, so a
		// refusal leaves the history exactly as it found it.
		if(!page_slug_usable(content, snapshot->page.slug, revision->entity_id))
		{
			std::cerr << "admin: revision " << revision_id << " would restore the page slug '" << snapshot->page.slug
			          << "', which is taken, reserved, or not a usable URL segment; revert refused\n";
			return refuse(revert_error::slug_unusable);
		}

		// Snapshot the CURRENT state first, so the revert is itself revertible
		// before anything is overwritten.
		const auto live = content.find_page_by_id(revision->entity_id);
		if(!live.has_value())
		{
			// The page was deleted, so this is a RESTORE rather than a revert.
			// It used to be refused here: add_page issues a new id, which
			// would orphan every revision keyed on the old one and silently
			// fork the history this screen exists to keep honest.
			// content_db::restore_page puts the row back under its original
			// id, which is what removed that reason.
			//
			// The slug was already checked above, against every live page —
			// a deleted page excludes nothing, so a slug taken since the
			// deletion is correctly refused before reaching this point.
			//
			// Recorded BEFORE the write, for the reason the revert path's own
			// comment below gives at length: revision_db is a separate
			// connection, and recording from inside a content scope would
			// block on a lock this thread holds. There is no current state to
			// record — that is what "deleted" means — so what goes down is
			// the state being restored, which is what the site will say once
			// this succeeds.
			try
			{
				revisions.record(entity_kind::page, revision->entity_id, revision->snapshot_json, actor_id,
				                 "Restored from revision " + std::to_string(revision->revision_no));

				content_db::transaction_scope scope{content};

				auto restored = snapshot->page;
				restored.id   = revision->entity_id;
				if(!content.restore_page(restored, revision->entity_id))
				{
					// The id is occupied. Cannot happen through ordinary
					// content creation — these tables AUTOINCREMENT and never
					// reuse an id — but restore is the one write that takes
					// its id from a caller, so it is checked rather than
					// assumed.
					std::cerr << "admin: revision " << revision_id
					          << " cannot be restored because its id is in use; revert refused\n";
					return refuse(revert_error::id_taken);
				}

				// The sections travel with the page: the snapshot is the pair
				// by design (entity_snapshot.hpp), and a page restored without
				// its content is not the page. Fresh section ids, which costs
				// nothing — no revision is keyed on a section id.
				for(const auto& section: snapshot->sections)
				{
					auto s    = section;
					s.id      = 0;
					s.page_id = revision->entity_id;
					content.add_section(s);
				}

				scope.commit();
				return true;
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: restoring revision " << revision_id << " failed: " << e.what() << "\n";
				return refuse(revert_error::write_failed);
			}
		}

		page_snapshot current;
		current.page     = *live;
		current.sections = content.load_sections(revision->entity_id);

		// Recorded BEFORE the content scope opens, not inside it. revision_db
		// is a SEPARATE connection to the same file, and a scope holds
		// SQLite's write lock from its first write until commit — so
		// recording from inside one would have this call block on a lock this
		// same thread is holding, until the busy timeout expired.
		//
		// Recording first also fails in the safer direction. If the content
		// write below rolls back, this row survives holding the state that is
		// still the live state: a truthful no-op entry in an append-only
		// history. Recording afterwards would instead risk a revert that
		// happened and was never written down, which breaks the guarantee
		// that anything done through this screen can be undone.
		try
		{
			revisions.record(entity_kind::page, revision->entity_id, to_json(current), actor_id,
			                 revert_summary(*revision));

			// One transaction across all four writes. Between the delete loop
			// and the add loop the page has ZERO sections, and without this
			// scope a throw, a crash or a lock error in that window would
			// leave the page blanked, with the revision above already recorded
			// as though the revert had worked — the exact outcome every
			// refusal in this function exists to prevent.
			content_db::transaction_scope scope{content};

			auto restored = snapshot->page;
			// The snapshot describes what the page said, not which page it
			// was. The revision is what says which page.
			restored.id = revision->entity_id;
			// Its place in the menu is the Pages list's, never a revert's.
			restored.nav_order = live->nav_order;
			if(!content.update_page(restored))
			{
				// Deleted between the find_page_by_id above and this write, by
				// another coach or another tab. Checked rather than discarded:
				// an update that matched no row must not be reported as a
				// successful revert, and the scope's destructor rolls back
				// whatever did land.
				//
				// Reported as write_failed, not as a deleted entity: by the
				// time control reaches here a current-state revision has
				// already been recorded and a scope is open, so this is a
				// write that rolled back — not the "there is nothing here"
				// case the branch above handles by restoring. Pressing the
				// button again takes that path and succeeds.
				std::cerr << "admin: revision " << revision_id
				          << " names a page that was deleted mid-revert; rolled back\n";
				return refuse(revert_error::write_failed);
			}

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
				// The revision knows which page it belongs to. Never the
				// snapshot, which carries no page_id at all — leaving it at 0
				// would insert every restored section as an orphan and blank
				// the page.
				section.page_id = revision->entity_id;
				content.add_section(section);
			}
			// Section ids are new, so the ordinals a snapshot carried are what
			// decides the order; renumbering to 1..n leaves the page in the
			// shape the rest of the editor assumes rather than one with gaps.
			content.renumber_sections(revision->entity_id);

			scope.commit();
		}
		catch(const std::exception& e)
		{
			// A lock timeout or a backend error, from recording the revision
			// or from the writes themselves. The scope has already rolled back
			// on the way out, so the page is whole; this turns the throw into
			// the same "false, and nothing written" answer every other refusal
			// in this function gives, rather than letting it escape into a Wt
			// event handler, where it becomes a 500 on a screen whose entire
			// purpose is recovering from mistakes.
			//
			// It covers the record() call too: revision_db is a separate
			// connection taking BEGIN IMMEDIATE, so a busy database makes it
			// throw before any content has been touched at all.
			std::cerr << "admin: revert of revision " << revision_id << " failed and was rolled back: " << e.what()
			          << "\n";
			return refuse(revert_error::write_failed);
		}

		return true;
	}

	std::unique_ptr<Wt::WWidget> make_history_view(const render_context& ctx)
	{
		return std::make_unique<history_screen>(ctx);
	}
} // namespace admin
