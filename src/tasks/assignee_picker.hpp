#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WSignal.h>

#include <string>
#include <utility>
#include <vector>

namespace Wt
{
	class WLineEdit;
	class WText;
} // namespace Wt

namespace ui
{
	class form_checkbox;
}

// Who a task is assigned to (layout overhaul, goal 3): one picker, used by the
// task page and the New task form, so the two ask the same question the same
// way.
//
// With JavaScript: the people chosen, as chips each with a "Remove <name>"
// button, then an "Add a person…" field that lists the board's members whose
// name contains what was typed (names only: auth::capability_holder carries
// no username, deliberately), each a button that adds them.
// Without: a checkbox per person, inside a disclosure that starts closed (the
// list is every board member, and most tasks start with nobody).
//
// The picker holds the choice only; whoever hosts it decides who may change
// whom (assignee_option::may_change, from the board's toggles) and re-checks
// that at the press. A person whose option says no keeps their chip, without
// a Remove, and is never offered under "Add a person…"; their checkbox is
// disabled.
namespace tasks
{
	struct assignee_option
	{
		long long   id{0};
		// A display name, or auth::removed_member_name for an id that no
		// longer resolves (kept, so a save cannot drop it silently).
		std::string name;
		bool        may_change{true};
	};

	class assignee_picker: public Wt::WContainerWidget
	{
	public:
		// `id` prefixes every DOM id: the disclosure (no JavaScript) is `id`,
		// a person's checkbox `<id>-<user id>`; the field is `<id>-search`,
		// a chip's Remove `<id>-remove-<user id>`, a match `<id>-add-<user id>`.
		assignee_picker(std::string id, std::vector<assignee_option> options, std::vector<long long> selected);

		// The ids chosen, sorted: two choices of the same people are the same
		// stored text, whatever order they were picked in.
		std::vector<long long> selected() const;
		void                   set_selected(const std::vector<long long>& ids);

		// A person was added or removed, by chip or checkbox (the checkbox's
		// own change, with JavaScript off, arrives only with the next post).
		Wt::Signal<>& changed() { return m_changed; }

		// ── Test seams ──────────────────────────────────────────────────
		bool                   is_selected(long long id) const;
		// As a person would: a chip's Remove or a match's button, or the
		// checkbox. Does nothing for a person whose option says no.
		void                   set_for_test(long long id, bool chosen);
		// The same, ignoring may_change: what a forged post of a disabled
		// checkbox would ask for, so a host's write-time check can be
		// tested against a choice its render did not offer.
		void                   force_for_test(long long id, bool chosen);
		void                   search_for_test(const std::string& text);
		std::vector<long long> matches_for_test() const { return m_match_ids; }
		bool                   scripted_for_test() const { return m_scripted; }

	private:
		void build_scripted(Wt::WContainerWidget* parent);
		void build_unscripted(Wt::WContainerWidget* parent);
		void rebuild_chips();
		void refresh_matches();
		void add(long long id);
		void remove(long long id);
		const assignee_option* option_for(long long id) const;

		std::string                  m_id;
		std::vector<assignee_option> m_options;
		std::vector<long long>       m_selected;
		bool                         m_scripted{false};
		Wt::Signal<>                 m_changed;

		// With JavaScript.
		Wt::WContainerWidget*  m_chips{nullptr};
		Wt::WLineEdit*         m_search{nullptr};
		Wt::WContainerWidget*  m_matches{nullptr};
		Wt::WText*             m_match_count{nullptr};
		std::vector<long long> m_match_ids;

		// Without.
		std::vector<std::pair<long long, ui::form_checkbox*>> m_boxes;
	};
} // namespace tasks
