#include "event_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>
#include <Wt/WTime.h>

#include <chrono>
#include <format>
#include <functional>
#include <map>
#include <optional>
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
#include "build_version.hpp"
#include "paths.hpp"
#include "widgets/date_text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	// The editor's words: its title, its Publish… and Unpublish… questions
	// and its publish functions (draft_item_editor.hpp's item_editor_words).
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

		// The editor's own input formats: what a native date and time picker
		// send, and what a browser without one is asked to type.
		constexpr const char* date_format = "yyyy-MM-dd";
		constexpr const char* time_format = "HH:mm";

		// Empty for an invalid value, NEVER a formatted one: Wt formats a
		// default-constructed WDateTime as the literal "Null", and a field
		// pre-filled with it invites a coach to save it as a real time.
		std::string date_text(const Wt::WDateTime& value)
		{
			return value.isValid() ? value.date().toString(date_format).toUTF8() : std::string{};
		}

		std::string time_text(const Wt::WDateTime& value)
		{
			return value.isValid() ? value.time().toString(time_format).toUTF8() : std::string{};
		}

		std::optional<Wt::WDate> parse_date(const std::string& text)
		{
			const auto date = Wt::WDate::fromString(Wt::WString::fromUTF8(text), date_format);
			return date.isValid() ? std::optional{date} : std::nullopt;
		}

		// "18:30", or "18:30:00" from a picker whose step allows seconds.
		std::optional<Wt::WTime> parse_time(const std::string& text)
		{
			for(const auto* const format: {"HH:mm", "HH:mm:ss"})
			{
				const auto time = Wt::WTime::fromString(Wt::WString::fromUTF8(text), format);
				if(time.isValid())
				{
					return Wt::WTime{time.hour(), time.minute()};
				}
			}
			return std::nullopt;
		}

		// The list's Starts and Ends: what the editor's fields take, with
		// "all day" where there is no time (CLAUDE.md's one exception to
		// display::, so what is listed can be typed back as it is).
		std::string list_start(const event_entry& e)
		{
			if(!e.starts_at.isValid())
			{
				return {};
			}
			return date_text(e.starts_at) + (e.all_day ? ", all day" : " " + time_text(e.starts_at));
		}

		std::string list_end(const event_entry& e)
		{
			if(!e.ends_at.isValid())
			{
				return {};
			}
			const bool timed = e.has_end_time && !e.all_day;
			if(e.has_end_date)
			{
				// A timed event's end day with no end time is the date alone:
				// only an all-day event's is "all day".
				if(timed)
				{
					return date_text(e.ends_at) + " " + time_text(e.ends_at);
				}
				return date_text(e.ends_at) + (e.all_day ? ", all day" : "");
			}
			return timed ? time_text(e.ends_at) : std::string{};
		}

		// ── The events list ───────────────────────────────────────────────────

		class event_list_screen: public admin_shell
		{
		public:
			explicit event_list_screen(const render_context& ctx);

		private:
			void build();
			void create_event();

			content_db& m_content;
			draft_db&   m_drafts;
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
			m_body = body()->addNew<Wt::WContainerWidget>();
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
			// Truncated to the minute, which is the precision the form's time
			// pickers carry. Seeding seconds would mean the very first save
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

			auto* const rows = ui::add_scrolling_table(m_body, "All events",
			                                           {"Title", "Starts", "Ends", "Season", "Kind", "On the site"});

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

				auto* const link = title_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(event.id)));
				// Format before text: an event title is person-typed.
				set_plain_text(link, event.title);
				// The visible text stays inside the accessible name, as WCAG
				// 2.5.3 requires.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + event.title));

				add_cell(row, list_start(event), "event-row-starts");
				// Empty, not "Null" and not 1970, for an event with no end.
				add_cell(row, list_end(event), "event-row-ends");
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
			void                   reset_fields() override;
			void                   build_fields(Wt::WContainerWidget* parent) override;
			event_entry            form_state() const override;
			std::vector<placement> form_placements(const event_entry& state) const override;
			bool                   valid(event_entry& state, const std::string& refused) override;
			bool                   previewable(const event_entry& state, const std::string& refused) override;
			std::map<std::string, std::string> raw_fields_now() const override;
			void restore_raw_fields(const std::map<std::string, std::string>& raw) override;

			// Whether every picker whose part is on reads: the entry cannot
			// hold a value that does not, so this is the form's own question,
			// asked before Save draft's (marking the field, reporting
			// `refused` and the sentence). False: something did not read.
			bool fields_read(const std::string& refused);
			void clear_time_errors();

			static std::string text_of(const form_field& field) { return trim(field.control->valueText().toUTF8()); }
			bool               all_day() const { return m_all_day->isChecked(); }
			// A part whose box is unticked is ignored, whatever its field
			// holds: without JavaScript every field shows, and nothing clears
			// one when its box is unticked.
			bool end_time_on() const { return !all_day() && m_has_end_time->isChecked(); }
			bool end_date_on() const { return m_ends_later_day->isChecked(); }

			form_field       m_title;
			form_field       m_date;
			ui::form_switch* m_all_day{nullptr};
			form_field       m_start_time;
			ui::form_switch* m_has_end_time{nullptr};
			form_field       m_end_time;
			ui::form_switch* m_ends_later_day{nullptr};
			form_field       m_end_date;
			form_field       m_location;
			form_field       m_description;
			form_field       m_season;
			form_field       m_kind;
		};

		event_editor_screen::event_editor_screen(const event_entry& event, const render_context& ctx):
		  draft_item_editor{event.id, ctx, item_words<event_entry>()}
		{
			read_saved();
			build();
		}

		void event_editor_screen::reset_fields()
		{
			m_title = m_date = m_start_time = m_end_time = m_end_date = m_location = m_description = m_season =
			  m_kind                                                                               = {};
			m_all_day = m_has_end_time = m_ends_later_day = nullptr;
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

			// When: native date and time pickers, each optional part behind a
			// box. With JavaScript, a part whose box turns it off is hidden
			// (_admin.scss, on :has(:checked)) and its fields cleared
			// (part_toggle.js, from the data-part-clears marks); without, every
			// field shows and form_state() ignores the ones whose box is off.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->require("/js/part_toggle.js?v=" BUILD_VERSION);
			}
			auto* const when = form->addNew<Wt::WContainerWidget>();
			when->setStyleClass("event-when");

			const auto add_picker = [](Wt::WContainerWidget* parent, const std::string& id, const std::string& label,
			                           const char* type, bool required, const std::string& value) {
				auto field = add_form_field(parent, id, label, std::make_unique<Wt::WLineEdit>(), required);
				// A native attribute, so a browser without JavaScript still
				// offers its picker; one with no picker shows a text box, and
				// the refusal names the form to type.
				field.control->setAttributeValue("type", type);
				field.control->setValueText(Wt::WString::fromUTF8(value));
				return field;
			};
			const auto add_box = [](Wt::WContainerWidget* parent, const std::string& id, const std::string& label,
			                        bool checked, const std::string& clears, bool off_when_checked,
			                        const std::string& needs = {}) {
				auto* const row = parent->addNew<Wt::WContainerWidget>();
				row->setStyleClass("field field-checkbox event-part-box " + id + "-box");
				row->setAttributeValue("data-part-clears", Wt::WString::fromUTF8(clears));
				// The fields the part needs filled: aria-required while it is
				// on, set by part_toggle.js alone, so a browser without
				// JavaScript (every field shown) marks none.
				if(!needs.empty())
				{
					row->setAttributeValue("data-part-requires", Wt::WString::fromUTF8(needs));
				}
				if(off_when_checked)
				{
					row->setAttributeValue("data-part-clears-when", "checked");
				}
				// The switch with no text of its own and a <label for> beside it.
				auto* const box = row->addNew<ui::form_switch>();
				box->setId(id);
				box->setChecked(checked);
				auto* const name = row->addNew<Wt::WLabel>();
				ui::set_plain_text(name, label);
				name->setWordWrap(true);
				name->setBuddy(box);
				return box;
			};

			const bool has_end_time = event.has_end_time && !event.all_day && event.ends_at.isValid();
			const bool has_end_date = event.has_end_date && event.ends_at.isValid();

			m_date    = add_picker(when, "event-date", "Date", "date", true, date_text(event.starts_at));
			m_all_day = add_box(when, "event-all-day", "All day", event.all_day,
			                    "event-start-time event-has-end-time event-end-time", true, "event-start-time");

			auto* const times = when->addNew<Wt::WContainerWidget>();
			times->setStyleClass("event-part event-times");
			m_start_time = add_picker(times, "event-start-time", "Starts at", "time", false,
			                          event.all_day ? "" : time_text(event.starts_at));
			m_has_end_time =
			  add_box(times, "event-has-end-time", "Has an end time", has_end_time, "event-end-time", false);
			auto* const end_time_part = times->addNew<Wt::WContainerWidget>();
			end_time_part->setStyleClass("event-part event-end-time-part");
			m_end_time = add_picker(end_time_part, "event-end-time", "Ends at", "time", false,
			                        has_end_time ? time_text(event.ends_at) : "");

			m_ends_later_day =
			  add_box(when, "event-ends-later-day", "Ends on a later day", has_end_date, "event-end-date", false);
			auto* const end_date_part = when->addNew<Wt::WContainerWidget>();
			end_date_part->setStyleClass("event-part event-end-date-part");
			m_end_date = add_picker(end_date_part, "event-end-date", "End date", "date", false,
			                        has_end_date ? date_text(event.ends_at) : "");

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
			// A picker that does not read leaves an invalid WDateTime here,
			// and fields_read() refuses it by its field, which says which
			// mistake it is.
			state.all_day      = all_day();
			state.has_end_time = end_time_on();
			state.has_end_date = end_date_on();
			const auto date    = parse_date(text_of(m_date));
			const auto start   = state.all_day ? std::optional{Wt::WTime{0, 0}} : parse_time(text_of(m_start_time));
			state.starts_at    = date && start ? Wt::WDateTime{*date, *start} : Wt::WDateTime{};
			// ends_at holds whichever end parts are on (event.hpp).
			const auto end_day = state.has_end_date ? parse_date(text_of(m_end_date)) : date;
			const auto end_at  = state.has_end_time ? parse_time(text_of(m_end_time)) : std::optional{Wt::WTime{0, 0}};
			state.ends_at      = (state.has_end_date || state.has_end_time) && end_day && end_at
			                       ? Wt::WDateTime{*end_day, *end_at}
			                       : Wt::WDateTime{};
			state.location     = trim(m_location.control->valueText().toUTF8());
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

		void event_editor_screen::clear_time_errors()
		{
			clear_field_error(m_date);
			clear_field_error(m_start_time);
			clear_field_error(m_end_time);
			clear_field_error(m_end_date);
		}

		bool event_editor_screen::fields_read(const std::string& refused)
		{
			const auto refuse = [&](const form_field& field, const std::string& message, const std::string& sentence) {
				set_field_error(field, message);
				report(refused + ": " + sentence);
				return false;
			};
			// The sentences are Save draft's (draft_checks.cpp) where the
			// entry can say the same; a start time is the form's alone.
			if(!parse_date(text_of(m_date)))
			{
				return refuse(m_date, "Use the form " + date_example + ".",
				              "the date must read like " + date_example + ".");
			}
			if(!all_day() && !parse_time(text_of(m_start_time)))
			{
				return refuse(m_start_time, "Use the form " + time_example + ", or tick All day.",
				              "the start time must read like " + time_example + ".");
			}
			if(end_time_on() && !parse_time(text_of(m_end_time)))
			{
				return refuse(m_end_time, "Use the form " + time_example + ", or untick Has an end time.",
				              "the end time must read like " + time_example + ".");
			}
			if(end_date_on() && !parse_date(text_of(m_end_date)))
			{
				return refuse(m_end_date, "Use the form " + date_example + ", or untick Ends on a later day.",
				              "the end date must read like " + date_example + ".");
			}
			return true;
		}

		bool event_editor_screen::valid(event_entry& state, const std::string& refused)
		{
			clear_field_error(m_title);
			clear_time_errors();

			// A picker that does not read is refused by its own field before
			// anything else: the entry cannot tell "not typed" from "typed
			// wrongly", and a coach must not have a mistyped time quietly
			// discarded or blamed on an ordering problem they do not have.
			if(!fields_read(refused))
			{
				return false;
			}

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
						set_field_error(m_date, mark.message);
						break;
					case draft_field::ends_at:
						set_field_error(m_end_time, mark.message);
						break;
					case draft_field::end_date:
						set_field_error(m_end_date, mark.message);
						break;
					default:
						break;
					}
				}
				report(refusal.led(refused));
				return false;
			}
			return true;
		}

		bool event_editor_screen::previewable(const event_entry&, const std::string& refused)
		{
			// The entry cannot hold a picker that does not read (the working
			// copy keeps its text as a raw field): previewed, submitted or
			// published, the event would go without it. The same fields and
			// sentences as Submit's; the typing is kept.
			clear_time_errors();
			return fields_read(refused);
		}

		std::map<std::string, std::string> event_editor_screen::raw_fields_now() const
		{
			std::map<std::string, std::string> raw;
			if(m_date.control == nullptr)
			{
				return raw;
			}
			// What each picker would show again from the entry the form holds
			// (build_fields' own rule): a picker whose typing differs from it
			// is typing the entry could not hold, kept as written.
			const auto state        = form_state();
			const bool has_end_time = state.has_end_time && !state.all_day && state.ends_at.isValid();
			const bool has_end_date = state.has_end_date && state.ends_at.isValid();
			// Only a part that is on: a field whose box is off is ignored, as
			// form_state() ignores it.
			const auto keep = [&raw](const form_field& field, bool on, const std::string& shown) {
				const auto typed = text_of(field);
				if(on && !typed.empty() && typed != shown)
				{
					raw.emplace(field.control->id(), typed);
				}
			};
			keep(m_date, true, date_text(state.starts_at));
			keep(m_start_time, !state.all_day, state.all_day ? std::string{} : time_text(state.starts_at));
			keep(m_end_time, end_time_on(), has_end_time ? time_text(state.ends_at) : std::string{});
			keep(m_end_date, end_date_on(), has_end_date ? date_text(state.ends_at) : std::string{});
			return raw;
		}

		void event_editor_screen::restore_raw_fields(const std::map<std::string, std::string>& raw)
		{
			for(const auto* const field: {&m_date, &m_start_time, &m_end_time, &m_end_date})
			{
				if(field->control == nullptr)
				{
					continue;
				}
				if(const auto found = raw.find(field->control->id()); found != raw.end())
				{
					field->control->setValueText(Wt::WString::fromUTF8(found->second));
				}
			}
			// An end the entry could not hold was built with its box off (the
			// box follows a readable end): typed, the part was on.
			if(m_has_end_time != nullptr && m_end_time.control != nullptr && raw.contains(m_end_time.control->id()))
			{
				m_has_end_time->setChecked(true);
			}
			if(m_ends_later_day != nullptr && m_end_date.control != nullptr && raw.contains(m_end_date.control->id()))
			{
				m_ends_later_day->setChecked(true);
			}
		}
	} // namespace

	std::string describe_event_change(const event_entry& before, const event_entry& after,
	                                  const std::vector<std::string>& also)
	{
		std::vector<std::string> changed;

		note_if_changed(changed, before.title, after.title, "title");
		if(before.all_day != after.all_day)
		{
			changed.emplace_back(after.all_day ? "all day" : "start time (no longer all day)");
			if(before.starts_at.date() != after.starts_at.date())
			{
				changed.emplace_back("date");
			}
		}
		else
		{
			// The date and the time are named apart: an event moved to another
			// day at the same time has not changed its start time.
			if(before.starts_at.date() != after.starts_at.date())
			{
				changed.emplace_back("date");
			}
			if(!after.all_day && before.starts_at.time() != after.starts_at.time())
			{
				changed.emplace_back("start time");
			}
		}
		// Each end part named in words when it is cleared, because "end time"
		// alone would not say which direction it moved — and removing one is
		// the edit a coach is most likely to want back.
		const auto end_time_of = [](const event_entry& e) {
			return e.has_end_time && !e.all_day && e.ends_at.isValid() ? std::optional{e.ends_at.time()} : std::nullopt;
		};
		const auto end_date_of = [](const event_entry& e) {
			return e.has_end_date && e.ends_at.isValid() ? std::optional{e.ends_at.date()} : std::nullopt;
		};
		if(end_time_of(before) != end_time_of(after))
		{
			changed.emplace_back(end_time_of(after) ? "end time" : "end time (now none)");
		}
		if(end_date_of(before) != end_date_of(after))
		{
			changed.emplace_back(end_date_of(after) ? "end date" : "end date (now none)");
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
