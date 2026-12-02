#include "event_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "paths.hpp"
#include "widgets/date_text.hpp"
#include "widgets/button.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	namespace
	{
		std::string editor_path(long long id)
		{
			return std::format("{}/{}", path_for(screen::events), id);
		}

		// An empty string for an invalid WDateTime, NEVER a formatted one.
		//
		// Wt formats a default-constructed WDateTime as the literal "Null", and
		// a value round-tripped through the epoch formats as 1970-01-01T00:00.
		// Both are wrong in the same way: an event with no end time is the
		// ordinary case — content/events.json is empty, so the first real event
		// is typed by hand and is very likely a weekly build session that just
		// stops — and a field pre-filled with either string invites a coach to
		// save it as though it were a real time.
		//
		// Same rule and same spelling as entity_snapshot.cpp's put_datetime, so
		// the form and the snapshot cannot disagree about what "no time" is.
		std::string format_datetime(const Wt::WDateTime& value)
		{
			return value.isValid() ? value.toString(datetime_format).toUTF8() : std::string{};
		}

		// The shape the two date fields ask for, quoted in the help text and in
		// every refusal, so the message names the thing the coach has to type.
		const std::string datetime_example = "2026-03-12T08:30";

		// ── The events list ───────────────────────────────────────────────────

		class event_list_screen: public admin_shell
		{
		public:
			explicit event_list_screen(const render_context& ctx);

		private:
			void build();
			void create_event();

			content_db&           m_content;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		event_list_screen::event_list_screen(const render_context& ctx):
		  admin_shell{screen::events, "Events"},
		  m_content{ctx.content},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			attach_status("event-list-summary", /*with_live_region=*/false);
			m_body    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void event_list_screen::create_event()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "created"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			event_entry created;
			created.title = "Untitled event";
			// Truncated to the minute, which is the precision the form's two date
			// fields carry. Seeding seconds would mean the very first save
			// silently "changed" the start time, and the history would say so.
			// The team's wall clock, never UTC's: starts_at is the time an
			// editor types, with no zone, and in Chicago UTC's evening is
			// already tomorrow, with the season a year on at New Year.
			const auto now = ui::wall_clock(std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()),
			                                attendance::team_zone().value_or(nullptr));
			created.starts_at = Wt::WDateTime{now.date(), Wt::WTime{now.time().hour(), now.time().minute()}};
			// ends_at stays default-constructed: an event with no end time is the
			// ordinary case, not a missing value to be filled in.
			created.season = now.date().year();
			// Not on site until it is published (robot_editor.cpp's create).
			created.published = false;
			const auto id     = m_content.add_event(created);

			announce("Created an event. It is not on the site until it is published.");

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(editor_path(id), true);
				return;
			}
			build();
		}

		void event_list_screen::build()
		{
			m_body->clear();

			add_paragraph(m_body,
			              "Every event, newest first — past events included, so a date typed wrongly can still be "
			              "corrected after the date it named has passed. A new event starts Not on site, and is "
			              "left off the schedule until it is published.");

			auto* const create = ui::add_button(m_body, "New event", ui::button_kind::primary, "new-event");
			create->clicked().connect([this] { create_event(); });

			auto* const rows = ui::add_scrolling_table(m_body, "All events", {"Title", "Starts", "Ends", "Season", "Kind"});

			// load_events_all(), never load_upcoming_events(). /upcoming-events
			// filters to the future; an editor that did the same would make an
			// event with a typo in its date uneditable the moment that wrong date
			// passed — which is the single most likely reason to open this screen.
			for(const auto& event: m_content.load_events_all())
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const title_cell = row->addNew<Wt::WContainerWidget>();
				title_cell->setHtmlTagName("td");

				auto* const link =
				  title_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(event.id)));
				// Format before text: an event title is person-typed.
				set_plain_text(link, event.title);
				// The visible text stays inside the accessible name, as WCAG
				// 2.5.3 requires.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + event.title));

				add_cell(row, format_datetime(event.starts_at), "event-row-starts");
				// Empty, not "Null" and not 1970. See format_datetime.
				add_cell(row, format_datetime(event.ends_at), "event-row-ends");
				add_cell(row, std::to_string(event.season), "event-row-season");
				add_cell(row, event.kind, "event-row-kind");
			}
		}

		// ── One event's editor ────────────────────────────────────────────────

		class event_editor_screen: public admin_shell
		{
		public:
			event_editor_screen(const event_entry& event, const render_context& ctx);

		private:
			void build();
			void save();
			void remove_event();

			content_db&           m_content;
			revision_db&          m_revisions;
			auth::user_db&        m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. remove_event() needs it because a delete
			// pressed by an account that has since been REMOVED must end the
			// session rather than merely refuse the press — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_event_id{0};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			// True for the build() that follows a successful save: Save then
			// reads "Saved ✓" until the next change.
			bool m_just_saved{false};

			form_field m_title;
			form_field m_starts_at;
			form_field m_ends_at;
			form_field m_location;
			form_field m_description;
			form_field m_season;
			form_field m_kind;
		};

		event_editor_screen::event_editor_screen(const event_entry& event, const render_context& ctx):
		  admin_shell{screen::events, "Edit event"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_event_id{event.id}
		{
			// Left empty here and filled by build(), for the reason
			// page_editor_screen's constructor spells out.
			m_title_text = add_heading(body(), "h2", "", "admin-entity-title");

			attach_status("event-editor-summary");

			m_body = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void event_editor_screen::build()
		{
			m_body->clear();

			const auto event = m_content.find_event_by_id(m_event_id);
			if(!event.has_value())
			{
				add_paragraph(m_body, "This event no longer exists.");
				return;
			}

			set_plain_text(m_title_text, event->title);

			add_heading(m_body, "h3", "Event details");

			auto* const form = m_body->addNew<Wt::WContainerWidget>();
			// A <div>, never a nested <form>: Wt's progressive-bootstrap fallback
			// already wraps the page body in one, and HTML5 forbids nesting.
			form->setStyleClass("admin-form event-fields");
			ui::track_dirty(form, "event-form");

			m_title = add_form_field(form, "event-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
			m_title.control->setValueText(Wt::WString::fromUTF8(event->title));

			// Two text fields rather than a date widget: the format is the one
			// admin::datetime_format names, which is also what a snapshot and an
			// exported fixture carry, and a JavaScript date picker would leave a
			// coach with no way to type a date at all when scripting is off.
			m_starts_at = add_form_field(form, "event-starts-at", "Starts", std::make_unique<Wt::WLineEdit>(), true);
			m_starts_at.control->setValueText(Wt::WString::fromUTF8(format_datetime(event->starts_at)));

			// Through add_paragraph rather than a hand-rolled WText:
			// setInline(false) alone emits a bare <div>, which is not what a
			// screen reader's "next paragraph" command moves to. See
			// editor_widgets.hpp.
			auto* const starts_help =
			  add_paragraph(form,
			                "Use the form " + datetime_example + " — year, month, day, T, hour, minute.",
			                "field-help");
			starts_help->setId("event-starts-at-help");
			// add_form_field already pointed aria-describedby at the error
			// element; both ids have to be listed or naming the help text
			// silently unnames the error.
			m_starts_at.control->setAttributeValue("aria-describedby",
			                                       "event-starts-at-help event-starts-at-error");

			m_ends_at = add_form_field(form, "event-ends-at", "Ends", std::make_unique<Wt::WLineEdit>(), false);
			// Empty stays empty. An invalid WDateTime formats as the literal
			// "Null" and an epoch value formats as 1970 — either one, pre-filled
			// into the field, invites a coach to save it as a real end time. See
			// format_datetime.
			m_ends_at.control->setValueText(Wt::WString::fromUTF8(format_datetime(event->ends_at)));

			auto* const ends_help =
			  add_paragraph(form,
			                "The same form, " + datetime_example +
			                  ". Leave it empty for an event with no end time, such as a weekly build session.",
			                "field-help");
			ends_help->setId("event-ends-at-help");
			m_ends_at.control->setAttributeValue("aria-describedby", "event-ends-at-help event-ends-at-error");

			m_location = add_form_field(form, "event-location", "Location", std::make_unique<Wt::WLineEdit>(), false);
			m_location.control->setValueText(Wt::WString::fromUTF8(event->location));

			m_description =
			  add_form_field(form, "event-description", "Description", std::make_unique<Wt::WTextArea>(), false);
			m_description.control->setValueText(Wt::WString::fromUTF8(event->description));

			m_season = add_form_field(form, "event-season", "Season", std::make_unique<Wt::WLineEdit>(), false);
			// A native input attribute, so the field still constrains input with
			// JavaScript off.
			m_season.control->setAttributeValue("type", "number");
			m_season.control->setValueText(std::to_string(event->season));

			m_kind = add_form_field(form, "event-kind", "Kind", std::make_unique<Wt::WLineEdit>(), false);
			m_kind.control->setValueText(Wt::WString::fromUTF8(event->kind));

			auto* const actions = m_body->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const save_button = ui::add_button(actions, "Save", ui::button_kind::primary, "save-event");
			ui::follow_dirty(save_button, "event-form", "Save", "event-editor-summary", m_just_saved);
			m_just_saved = false;
			save_button->clicked().connect([this] { save(); });

			// Not offered at all to a session that may no longer edit this
			// site's content. handle_path refreshes the session before every
			// internal navigation, so this reads the account's CURRENT
			// authority rather than whatever it held when the tab was opened
			// — and remove_event() re-reads the row itself for the press that
			// beats the next navigation to it.
			if(!may_edit_content(m_session))
			{
				return;
			}

			auto* const delete_button = ui::add_button(actions, "Delete event", ui::button_kind::destructive, "delete-event");
			delete_button->clicked().connect([this] { remove_event(); });
		}

		void event_editor_screen::save()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			clear_field_error(m_title);
			clear_field_error(m_starts_at);
			clear_field_error(m_ends_at);

			const auto current = m_content.find_event_by_id(m_event_id);
			if(!current.has_value())
			{
				report("This event no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto title       = trim(m_title.control->valueText().toUTF8());
			const auto starts_text = trim(m_starts_at.control->valueText().toUTF8());
			const auto ends_text   = trim(m_ends_at.control->valueText().toUTF8());

			if(title.empty())
			{
				set_field_error(m_title, "An event needs a title.");
				report("The event was not saved: it needs a title.");
				return;
			}

			// A start time is required and must parse. Storing an invalid one
			// would drop the event out of /upcoming-events and out of its season
			// on /schedule at once — visibly gone from the site, with nothing
			// anywhere saying why.
			const auto starts = Wt::WDateTime::fromString(starts_text, datetime_format);
			if(!starts.isValid())
			{
				set_field_error(m_starts_at, "Use the form " + datetime_example + ".");
				report("The event was not saved: the start time must read like " + datetime_example + ".");
				return;
			}

			// Default-constructed, i.e. invalid, and that is what an empty field
			// means: no end time. Only a NON-empty field that fails to parse is a
			// mistake, and it is refused rather than quietly stored as "no end
			// time" — a coach who typed a date wrongly must not have it silently
			// discarded.
			Wt::WDateTime ends;
			if(!ends_text.empty())
			{
				ends = Wt::WDateTime::fromString(ends_text, datetime_format);
				if(!ends.isValid())
				{
					set_field_error(m_ends_at, "Use the form " + datetime_example + ", or leave it empty.");
					report("The event was not saved: the end time must read like " + datetime_example +
					       ", or be left empty.");
					return;
				}

				if(ends < starts)
				{
					// schedule_section renders both times as written, so an event
					// that ends before it starts is published exactly as typed —
					// there is no downstream check, and the only reading a visitor
					// gets is that the team cannot tell the time.
					set_field_error(m_ends_at, "An event cannot end before it starts.");
					report("The event was not saved: it would end before it starts.");
					return;
				}
			}

			// Snapshot BEFORE the write, so the revision holds what the event used
			// to be rather than a copy of what it has become.
			const event_entry before = *current;

			event_entry updated = before;
			updated.title       = title;
			updated.starts_at   = starts;
			updated.ends_at     = ends;
			updated.location    = trim(m_location.control->valueText().toUTF8());
			// Prose, so leading whitespace may be deliberate and NEEDS-INPUT
			// markers stay verbatim.
			updated.description = m_description.control->valueText().toUTF8();
			updated.season      = parse_int(m_season.control->valueText().toUTF8(), before.season);
			updated.kind        = trim(m_kind.control->valueText().toUTF8());

			if(!m_content.update_event(updated))
			{
				report("This event no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto summary = describe_event_change(before, updated);
			// Outside any transaction_scope, and none is opened: a single
			// content_db write is already atomic, and revision_db is a separate
			// connection that would block on a lock this thread held.
			m_revisions.record(entity_kind::event, m_event_id, to_json(before), m_session.user_id, summary);

			announce("Saved. " + summary);
			m_just_saved = true;
			build();
		}

		void event_editor_screen::remove_event()
		{
			// The actor's ROW, re-read here and nowhere earlier. A delete
			// cascades and the only way back is the revision this handler is
			// about to record, so the authority it runs on must come from the
			// database and not from the render that built the button.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			const auto current = m_content.find_event_by_id(m_event_id);
			if(!current.has_value())
			{
				report("This event no longer exists.");
				build();
				return;
			}

			const auto summary = "Deleted the event '" + current->title + "'";

			m_content.delete_event(m_event_id);
			m_revisions.record(entity_kind::event, m_event_id, to_json(*current), m_session.user_id, summary);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(std::string{paths::admin_path} + "/events", true);
				return;
			}
			report(summary + ".");
			build();
		}
	} // namespace

	std::string describe_event_change(const event_entry& before, const event_entry& after)
	{
		std::vector<std::string> changed;

		note_if_changed(changed, before.title, after.title, "title");
		note_if_changed(changed, before.starts_at, after.starts_at, "start time");
		if(before.ends_at != after.ends_at)
		{
			// Named in words when it is cleared, because "end time" alone would
			// not say which direction it moved — and removing an end time is the
			// edit a coach is most likely to want back.
			changed.emplace_back(after.ends_at.isValid() ? "end time" : "end time (now none)");
		}
		note_if_changed(changed, before.location, after.location, "location");
		note_if_changed(changed, before.description, after.description, "description");
		note_if_changed(changed, before.season, after.season, "season");
		note_if_changed(changed, before.kind, after.kind, "kind");

		return describe_changes(changed);
	}

	std::unique_ptr<Wt::WWidget> make_event_list(const render_context& ctx)
	{
		return std::make_unique<event_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_event_editor(long long id, const render_context& ctx)
	{
		const auto event = ctx.content.find_event_by_id(id);
		if(!event.has_value())
		{
			return nullptr;
		}
		return std::make_unique<event_editor_screen>(*event, ctx);
	}
} // namespace admin
