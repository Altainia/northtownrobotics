#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "attendance/attendance_frame.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/visits.hpp"
#include "auth/session_data.hpp"
#include "display/date_format.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

namespace Wt
{
	class WLineEdit;
	class WPushButton;
	class WText;
} // namespace Wt

// Correcting one day of a student's record (spec: "The correction popup").
//
// One body, `correct_day`, builds both places it is used:
//
// - the record's popup (ui::modal_dialog, student_record_view.cpp), opened by
//   a day's "Correct this day" or by "Add a missing day", with JavaScript;
// - the day page, /attendance/student/<id>/day[/<date>]
//   (make_correct_day_page), for a browser without it.
//
// The body lists the day's sign-ins and sign-outs (label_entries, the rule
// the record counts by), each not yet set aside with a way to set it aside,
// and a form to add a missing one. Every save goes through
// attendance_db::add_correction / void_entry, which re-check the grant inside
// the write; the body re-reads the actor first so a refusal is a sentence.
// A refusal is reported on the body's status region and keeps what was typed;
// a success is handed to the host (on_saved), which closes the popup or
// redraws the page.
namespace attendance
{
	class attendance_db;

	// What the day comes to, as one clause with no capital and no full stop:
	// "5:57 pm to 7:59 pm, 2 h 2 min"; "signed in 5:57 pm, never signed out:
	// unknown hours"; "5:57 pm to 7:59 pm, then signed in 8:25 pm, still
	// signed in: 2 h 2 min so far"; "no visits". The popup's line under its
	// title, and the body of every preview.
	std::string day_summary(const day_record& day, const display::date_format& formats, const time_zone* zone);

	// What a preview is of: an entry about to be added, or one about to be
	// set aside.
	enum class preview_kind
	{
		adding,
		setting_aside,
	};

	// The sentence a correction shows before it is saved (the anti-goal: no
	// correction saved without the editor seeing what the day becomes).
	// Adding: "After saving: 5:57 pm to 8:25 pm, 2 h 28 min." and, when
	// `after` has a sign-in that never signs out (an open visit or a
	// forgotten sign-out) that `before` did not, a second sentence: "This
	// leaves the day with a sign-in that never signs out." It warns; it never
	// refuses. Setting aside: "After this: signed in 5:57 pm, never signed
	// out: unknown hours." — its own words already say what is left open.
	std::string preview_sentence(const day_record& before, const day_record& after,
	                             const display::date_format& formats, const time_zone* zone,
	                             preview_kind kind = preview_kind::adding);

	// Where the body is shown. The popup reveals one row's "Set aside" form
	// at a time and previews an addition as its time changes; the page (no
	// JavaScript) shows every row's form at once, and its Add is two steps:
	// Add shows what the day becomes with Confirm, and Confirm saves.
	enum class correct_day_mode
	{
		popup,
		page,
	};

	// Everything the body reads and writes through.
	struct correct_day_context
	{
		attendance_db&       store;
		auth::user_db&       users;
		// The live session, by reference: refresh_actor writes through it
		// before every save is honoured.
		auth::session_data&  session;
		std::function<void()> on_signed_out;
		display::date_format formats;
		const time_zone*     zone{nullptr};
		now_fn               now;
		long long            student{0};
		std::string          name;
	};

	class correct_day: public Wt::WContainerWidget
	{
	public:
		// A save went through: the day it changed, and what the page says
		// ("Set aside." / "Added.").
		using saved_fn = std::function<void(year_month_day day, const std::string& announcement)>;
		// A date was chosen in the date field ("Add a missing day"): in the
		// popup, on its change; on the page, by Continue.
		using chosen_fn = std::function<void(year_month_day day)>;

		// `day` nullopt, or `ask_date`, puts a date field first. Without a
		// day nothing else is shown until one is chosen; in the popup a
		// chosen date then shows that day below the field (the date field
		// stays, so another can be chosen).
		correct_day(correct_day_context ctx, std::optional<year_month_day> day, bool ask_date, correct_day_mode mode,
		            status_region& status, saved_fn on_saved, chosen_fn on_chosen = {});

		std::optional<year_month_day> day() const { return m_day; }

		// The control focus goes to when the popup opens: the date field
		// when there is one, else the first "Set aside…" or the time field.
		Wt::WWidget* first_control() const { return m_first; }

	private:
		struct row_form
		{
			long long         entry{0};
			sys_seconds       at{};
			Wt::WContainerWidget* panel{nullptr};
			Wt::WPushButton*  open{nullptr};
			form_field        reason;
		};

		void build_day();
		void build_entries(Wt::WContainerWidget* parent, const std::vector<entry_view>& entries,
		                   const day_record& before);
		void build_add(Wt::WContainerWidget* parent, const std::vector<entry_view>& entries,
		               const day_record& before);
		void open_row(long long entry);
		void update_preview();
		void choose_date(bool from_continue);
		bool may_correct_now(const std::string& what_did_not_happen);
		void set_aside_now(const row_form& row);
		void add_now();
		// The checks every addition passes, each refusal reported against
		// its field: the instant, or nullopt.
		std::optional<sys_seconds> validated_add(const std::string& time_text, const std::string& reason_text);
		// The page's two steps: Add shows what the day becomes and
		// Confirm; Confirm saves, unless the fields changed since.
		void show_pending(sys_seconds at, const std::string& time_text, const std::string& reason_text);
		void confirm_now();
		void save_addition(sys_seconds at, const std::string& reason_text);
		// Hands a save to the host, from a copy of the callback (see .cpp).
		void finish(const std::string& announcement);

		struct pending_add
		{
			std::string time;
			std::string reason;
		};

		correct_day_context           m_ctx;
		std::optional<year_month_day> m_day;
		correct_day_mode              m_mode;
		status_region&                m_status;
		saved_fn                      m_on_saved;
		chosen_fn                     m_on_chosen;

		form_field                    m_date;
		Wt::WContainerWidget*         m_day_host{nullptr};
		Wt::WWidget*                  m_first{nullptr};
		std::vector<row_form>         m_rows;
		form_field                    m_time;
		form_field                    m_reason;
		Wt::WText*                    m_preview{nullptr};
		Wt::WText*                    m_warning{nullptr};
		Wt::WContainerWidget*         m_preview_box{nullptr};
		// The page's Confirm, and what its preview was of.
		Wt::WPushButton*              m_confirm{nullptr};
		std::optional<pending_add>    m_pending;
		// The popup's: the time text its preview was last drawn for. Add
		// saves only that time; one posted with the click itself is
		// previewed instead (the page's Confirm rule, in one field).
		std::optional<std::string>    m_previewed_time;
		// The day's entries when it was drawn, for the preview.
		std::vector<entry_view>       m_entries;
	};

	// /attendance/student/<id>/day[/<date>]: the body as a page of its own,
	// for a browser without JavaScript. "Correct <long date>" (or "Add a
	// missing day" with its date field and Continue), the student's name, a
	// link back to the record at that day, and the body. Add is two steps
	// there (what the day becomes, then Confirm); after each save it shows
	// the day as it now is and says what was done. nullptr — the
	// site's 404 — when the route is not a day page, the context has no
	// attendance store, the viewer may not correct this record, or the
	// account has no attendance record (the record's own rule).
	std::unique_ptr<Wt::WWidget> make_correct_day_page(const render_context& ctx, const route& r, now_fn now = {});
} // namespace attendance
