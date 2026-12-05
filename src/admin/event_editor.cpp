#include "event_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>
#include <format>
#include <functional>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_item_editor.hpp"
#include "admin/draft_publish.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "paths.hpp"
#include "widgets/date_text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	// The editor's words, which the preview of unsaved changes asks Publish… in too.
	template<>
	const item_editor_words& item_words<event_entry>()
	{
		static const item_editor_words words{.shell_title  = "Edit event",
		  .publish_live = "Publish this draft? The schedule and Upcoming Events "
		                  "change at once.",
		  .publish_new  = "Publish this event? It goes on the schedule and "
		                  "Upcoming Events at once.",
		  .off_where    = "the schedule",
		  .unpublished  = "Unpublished. The event is off the schedule and "
		                  "Upcoming Events; it stays here, with its draft, and "
		                  "can be published again.",
		  .publish      = publish_event_draft,
		  .unpublish    = unpublish_event,
		  .describe     = describe_event_publish};
		return words;
	}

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

		// ── The events list ───────────────────────────────────────────────────

		class event_list_screen: public admin_shell
		{
		public:
			explicit event_list_screen(const render_context& ctx);

		private:
			void build();
			void create_event();

			content_db&           m_content;
			draft_db&             m_drafts;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		event_list_screen::event_list_screen(const render_context& ctx):
		  admin_shell{screen::events, "Events", access_of(ctx.session)},
		  m_content{ctx.content},
		  m_drafts{ctx.drafts},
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
			// A drafter may create one: it starts Not on site, and only a
			// coach's Publish puts it there.
			if(const auto refusal = draft_write_refusal(m_session, "created"); !refusal.empty())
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

			auto* const rows = ui::add_scrolling_table(m_body, "All events", {"Title", "Starts", "Ends", "Season", "Kind", "On the site"});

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
				// In words, never a colour: Live or Not on site, and whether a
				// draft is waiting.
				add_cell(row,
				         std::string{event.published ? "Live" : "Not on site"} +
				           (m_drafts.find(entity_kind::event, event.id).has_value() ? ", with a draft" : ""),
				         "event-row-state");
			}
		}

		// ── One event's editor ────────────────────────────────────────────────

		// An event on drafts: draft_item_editor's lifecycle with the event's
		// fields. An event shows no image, so its editor has no picker and
		// its draft no placements.
		class event_editor_screen final: public draft_item_editor<event_entry>
		{
		public:
			event_editor_screen(const event_entry& event, const render_context& ctx);

		private:
			void reset_fields() override;
			void build_fields(Wt::WContainerWidget* parent) override;
			event_entry form_state() const override;
			std::vector<placement> form_placements(const event_entry& state) const override;
			bool valid(event_entry& state, const std::string& refused) override;
			bool previewable(const event_entry& state) override;
			bool form_differs(const event_entry& state, const std::vector<placement>& placements) const override;

			std::string starts_text() const { return trim(m_starts_at.control->valueText().toUTF8()); }
			std::string ends_text() const { return trim(m_ends_at.control->valueText().toUTF8()); }

			form_field m_title;
			form_field m_starts_at;
			form_field m_ends_at;
			form_field m_location;
			form_field m_description;
			form_field m_season;
			form_field m_kind;
		};

		event_editor_screen::event_editor_screen(const event_entry& event, const render_context& ctx):
		  draft_item_editor{event.id, ctx,
		                    item_words<event_entry>()}
		{
			load();
			build();
		}

		void event_editor_screen::reset_fields()
		{
			m_title = m_starts_at = m_ends_at = m_location = m_description = m_season = m_kind = {};
		}

		void event_editor_screen::build_fields(Wt::WContainerWidget* parent)
		{
			const auto& event = m_base;

			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-details");
			add_heading(group, "h3", "Event details");

			auto* const form = group->addNew<Wt::WContainerWidget>();
			// A <div>, never a nested <form>: Wt's progressive-bootstrap fallback
			// already wraps the page body in one, and HTML5 forbids nesting.
			form->setStyleClass("admin-form event-fields");

			m_title = add_form_field(form, "event-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
			m_title.control->setValueText(Wt::WString::fromUTF8(event.title));

			// Two text fields rather than a date widget: the format is the one
			// admin::datetime_format names, which is also what a snapshot and an
			// exported fixture carry, and a JavaScript date picker would leave a
			// coach with no way to type a date at all when scripting is off.
			m_starts_at = add_form_field(form, "event-starts-at", "Starts", std::make_unique<Wt::WLineEdit>(), true);
			m_starts_at.control->setValueText(Wt::WString::fromUTF8(format_datetime(event.starts_at)));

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
			m_ends_at.control->setValueText(Wt::WString::fromUTF8(format_datetime(event.ends_at)));

			auto* const ends_help =
			  add_paragraph(form,
			                "The same form, " + datetime_example +
			                  ". Leave it empty for an event with no end time, such as a weekly build session.",
			                "field-help");
			ends_help->setId("event-ends-at-help");
			m_ends_at.control->setAttributeValue("aria-describedby", "event-ends-at-help event-ends-at-error");

			m_location = add_form_field(form, "event-location", "Location", std::make_unique<Wt::WLineEdit>(), false);
			m_location.control->setValueText(Wt::WString::fromUTF8(event.location));

			m_description =
			  add_form_field(form, "event-description", "Description", std::make_unique<Wt::WTextArea>(), false);
			m_description.control->setValueText(Wt::WString::fromUTF8(event.description));

			m_season = add_form_field(form, "event-season", "Season", std::make_unique<Wt::WLineEdit>(), false);
			// A native input attribute, so the field still constrains input with
			// JavaScript off.
			m_season.control->setAttributeValue("type", "number");
			m_season.control->setValueText(std::to_string(event.season));

			m_kind = add_form_field(form, "event-kind", "Kind", std::make_unique<Wt::WLineEdit>(), false);
			m_kind.control->setValueText(Wt::WString::fromUTF8(event.kind));
		}

		event_entry event_editor_screen::form_state() const
		{
			event_entry state = m_base;
			if(m_title.control == nullptr)
			{
				return state;
			}
			state.title = trim(m_title.control->valueText().toUTF8());
			// A time that does not parse is an invalid WDateTime here, and
			// valid() refuses it by its text, which says which mistake it is.
			state.starts_at = Wt::WDateTime::fromString(starts_text(), datetime_format);
			const auto ends = ends_text();
			state.ends_at   = ends.empty() ? Wt::WDateTime{} : Wt::WDateTime::fromString(ends, datetime_format);
			state.location  = trim(m_location.control->valueText().toUTF8());
			// Prose, so leading whitespace may be deliberate and NEEDS-INPUT
			// markers stay verbatim.
			state.description = m_description.control->valueText().toUTF8();
			state.season      = parse_int(m_season.control->valueText().toUTF8(), m_base.season);
			state.kind        = trim(m_kind.control->valueText().toUTF8());
			return state;
		}

		std::vector<placement> event_editor_screen::form_placements(const event_entry&) const
		{
			return {};
		}

		bool event_editor_screen::form_differs(const event_entry& state, const std::vector<placement>& placements) const
		{
			// An end time typed wrongly parses to "no end time", which an event
			// with none already has: compared as entries the form would look
			// unchanged, and Publish would put the draft live without it.
			// Typed text that is not a time is a change, for valid() to refuse.
			if(m_title.control != nullptr)
			{
				const auto ends = ends_text();
				if(!ends.empty() && !Wt::WDateTime::fromString(ends, datetime_format).isValid())
				{
					return true;
				}
			}
			return draft_item_editor::form_differs(state, placements);
		}

		bool event_editor_screen::valid(event_entry& state, const std::string& refused)
		{
			clear_field_error(m_title);
			clear_field_error(m_starts_at);
			clear_field_error(m_ends_at);

			// Save draft's checks are item_draft_refusal's; this marks the
			// field each answer is about.
			if(const auto refusal = draft_check(state); refusal)
			{
				if(!refusal.marks.empty())
				{
					const auto& mark = refusal.marks.front();
					switch(mark.field)
					{
					case draft_field::title:
						set_field_error(m_title, mark.message);
						break;
					case draft_field::starts_at:
						set_field_error(m_starts_at, mark.message);
						break;
					case draft_field::ends_at:
						set_field_error(m_ends_at, mark.message);
						break;
					default:
						break;
					}
				}
				report(refusal.led(refused));
				return false;
			}

			// An empty end field means no end time. Only a NON-empty field that
			// fails to parse is a mistake, and it is refused rather than quietly
			// stored as "no end time" — a coach who typed a date wrongly must
			// not have it silently discarded. The entry cannot tell the two
			// apart, so this one is the form's, asked after the title and the
			// start time (an end that does not parse never ends before the
			// start, the entry's last question).
			if(!ends_text().empty() && !state.ends_at.isValid())
			{
				set_field_error(m_ends_at, "Use the form " + datetime_example + ", or leave it empty.");
				report(refused + ": the end time must read like " + datetime_example + ", or be left empty.");
				return false;
			}
			return true;
		}
		bool event_editor_screen::previewable(const event_entry& state)
		{
			// A copy holds the entry, and the entry cannot hold a time that
			// does not parse: previewed, it would show the event without it,
			// and Save draft from the preview would save it so. The same
			// fields and sentences as Save draft's (valid()); the typing is
			// kept.
			clear_field_error(m_starts_at);
			clear_field_error(m_ends_at);
			const std::string lead = "Nothing was previewed";
			if(!state.starts_at.isValid())
			{
				set_field_error(m_starts_at, "Use the form " + datetime_example + ".");
				report(lead + ": the start time must read like " + datetime_example + ".");
				return false;
			}
			if(!ends_text().empty() && !state.ends_at.isValid())
			{
				set_field_error(m_ends_at, "Use the form " + datetime_example + ", or leave it empty.");
				report(lead + ": the end time must read like " + datetime_example + ", or be left empty.");
				return false;
			}
			return true;
		}
	} // namespace

	std::string describe_event_change(const event_entry& before, const event_entry& after,
	                             const std::vector<std::string>& also)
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

		changed.insert(changed.end(), also.begin(), also.end());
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
