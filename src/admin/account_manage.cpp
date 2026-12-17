#include "account_manage.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/revocation.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/attendance_routes.hpp"
#include "auth/display_name.hpp"
#include "paths.hpp"
#include "qr/qr.hpp"
#include "tasks/board_revision.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/date_text.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_field.hpp"
#include "widgets/icons.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/name_form.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/toast.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		// The "Permissions" heading above the permission rows, drawn once and
		// only when a permission row is: it spans every column of the grid.
		void add_permissions_heading(Wt::WContainerWidget* controls)
		{
			for(const auto* const child: controls->children())
			{
				if(child->hasStyleClass("account-manage-permissions"))
				{
					return;
				}
			}
			ui::add_heading(controls, "h3", "Permissions", "account-manage-permissions");
		}

		Wt::WContainerWidget* add_div(Wt::WContainerWidget* parent, const std::string& style)
		{
			auto* const div = parent->addNew<Wt::WContainerWidget>();
			if(!style.empty())
			{
				div->setStyleClass(style);
			}
			return div;
		}

		// One grant row. With JavaScript a single switch named by the row's
		// label (its id is the button's stem with "switch-" before the account
		// id); without, today's label, Yes / No state and Allow / Remove
		// button, the same ids. `included` is a grant already held through
		// another (photos while drafting): checked, disabled, with its reason.
		struct grant_row_spec
		{
			std::string label;
			std::string stem;       // the button's id stem, ends in "-"
			std::string id;         // the account's id
			std::string rest;       // the button's name after "Allow" / "Remove"
			std::string state_text; // the no-JavaScript Yes / No / reason
			std::string button_class;
			bool        held{false};
			bool        included{false};
			bool        button{true}; // no-JavaScript button (not when included)
		};

		void add_grant_row(Wt::WContainerWidget* parent, const grant_row_spec& spec, std::function<void(bool)> set)
		{
			auto* const row  = add_div(parent, "account-manage-row");
			auto* const slot = row->addNew<ui::scripted_slot>(
			  [spec, set](Wt::WContainerWidget* slot) {
				  auto* const sw =
				    ui::add_switch(slot, spec.stem + "switch-" + spec.id, spec.label, spec.held || spec.included);
				  // It acts at once: no unsaved work for the popup.
				  sw->setAttributeValue("data-dialog-ignore", "");
				  if(spec.included)
				  {
					  auto* const reason = ui::add_text(dynamic_cast<Wt::WContainerWidget*>(sw->parent()), spec.state_text,
					                                    "account-manage-grant-state");
					  reason->setId(spec.stem + "included-" + spec.id);
					  sw->setDisabled(true);
					  sw->setAttributeValue("aria-describedby", reason->id());
					  return;
				  }
				  sw->changed().connect([sw, set] { set(sw->isChecked()); });
			  },
			  [spec, set](Wt::WContainerWidget* slot) {
				  ui::add_text(slot, spec.label, "account-manage-label");
				  ui::add_text(add_div(slot, "account-manage-value"), spec.state_text, "account-manage-grant-state")
				    ->setId(spec.stem + "state-" + spec.id);
				  auto* const action = add_div(slot, "account-manage-action");
				  if(!spec.button)
				  {
					  return;
				  }
				  const bool  grant  = !spec.held;
				  auto* const button = ui::add_button(action, "", ui::button_kind::secondary, spec.stem + spec.id);
				  ui::set_button_label(button, grant ? "Allow" : "Remove", spec.rest);
				  if(!spec.button_class.empty())
				  {
					  button->addStyleClass(spec.button_class);
				  }
				  button->clicked().connect([set, grant] { set(grant); });
			  });
			slot->addStyleClass("account-manage-slot");
		}

		std::string list_path()
		{
			return std::string{paths::accounts_path};
		}

		// The account's own page, /admin/accounts/<id>.
		std::string account_path(long long id)
		{
			return std::string{paths::accounts_path} + "/" + std::to_string(id);
		}

		// Who made a change, as the name history names them.
		std::string changed_by(auth::user_db& users, const auth::name_change& change)
		{
			if(change.actor_id == change.subject_id)
			{
				return "themselves";
			}
			if(change.actor_id == 0)
			{
				// actor::system(): nothing in the site renames anyone as the
				// system today, but the record can say so.
				return "the site";
			}
			return auth::display_name_for(users, change.actor_id);
		}

		// The page's way back to the table.
		void add_back_link(Wt::WContainerWidget* parent, const std::string& id)
		{
			auto* const back = parent->addNew<Wt::WAnchor>(ui::page_link(list_path()));
			ui::set_plain_text(back, "Back to accounts");
			back->setId(id);
			back->setStyleClass("accounts-back");
		}

		int role_index(auth::role r)
		{
			const auto found = std::ranges::find(auth::all_roles, r);
			return found == auth::all_roles.end() ? 0 : static_cast<int>(found - auth::all_roles.begin());
		}

		auth::role role_at(int index)
		{
			return auth::all_roles.at(static_cast<std::size_t>(index < 0 ? 0 : index));
		}

		std::string email_text(auth::user_db& users, long long id)
		{
			// Read-only, and never the address itself: this screen is on a
			// laptop in a shop with other people in the room, and the address
			// is the member's own tier-2 data. A coach needs to answer "why
			// did X not get the reset link" — "No email address", "Not
			// confirmed", or "Confirmed" answers that, and there is
			// deliberately no control here that could set or change an
			// address (a coach who could would be able to point it at their
			// own inbox and then use password reset).
			const auto email = users.email_for(id);
			if(email.address.empty())
			{
				return "No email address";
			}
			return email.verified ? "Confirmed" : "Not confirmed";
		}

		std::chrono::local_seconds local(std::chrono::sys_seconds t, const std::chrono::time_zone* zone)
		{
			return zone != nullptr ? zone->to_local(t) : std::chrono::local_seconds{t.time_since_epoch()};
		}
	} // namespace

	std::string account_name(const auth::user_entry& user)
	{
		return auth::name_or_username(user.display_name, user.username);
	}

	std::string set_up_text(auth::user_db& users, const auth::user_entry& user, const display::date_format& formats,
	                        const std::chrono::time_zone* zone)
	{
		if(user.has_password)
		{
			return "Yes";
		}
		// The latest link: an account's creation mints its first, and every
		// re-issue (here, or a self-service reset) records claim_reissued.
		// Derived from the audit trail rather than stored, because nothing
		// new may be stored for this and the trail already says it.
		std::optional<Wt::WDateTime> sent;
		for(const auto& event: users.events_for(user.id))
		{
			if((event.event_type == "created" || event.event_type == "claim_reissued") && event.occurred_at.isValid())
			{
				sent = event.occurred_at;
			}
		}
		if(!sent.has_value())
		{
			return "Not yet";
		}
		const auto at  = std::chrono::sys_seconds{std::chrono::seconds{sent->toTime_t()}};
		const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		const std::chrono::year_month_day day{std::chrono::floor<std::chrono::days>(local(at, zone))};
		const std::chrono::year_month_day today{std::chrono::floor<std::chrono::days>(local(now, zone))};
		return "Not yet: link created " + display::short_date(day, formats, day.year() != today.year());
	}

	std::string signs_in_with_text(const auth::user_entry& user, bool google_on)
	{
		// The two ways in apart: password_set, never has_password ("either").
		std::vector<std::string> ways;
		if(user.password_set)
		{
			ways.emplace_back("Password");
		}
		if(user.google_linked)
		{
			// A stored link still counts while Google is off, and cannot be
			// used: the coach's cue that this account needs a claim link.
			ways.emplace_back(google_on ? "Google" : "Google (off)");
		}
		return ways.empty() ? std::string{"Not set up"} : text::join(ways, ", ");
	}

	void add_claim_link(Wt::WContainerWidget* parent, const std::string& claim_url)
	{
		// The words, then the link on its own line in a box that scrolls
		// sideways (a claim URL is 100 characters with no break) beside its
		// Copy button. The box is named by the words.
		auto* const intro = ui::add_paragraph(
		  parent, "Give this link to the member — it works once and expires in 7 days:", "claim-link-intro");
		intro->setId("claim-link-intro");

		auto* const row = parent->addNew<Wt::WContainerWidget>();
		row->setStyleClass("claim-link-row");
		auto* const region = ui::add_scroll_region(row, "claim-link-intro", "claim-link-region");

		auto* const link = region->addNew<Wt::WText>();
		link->setId("claim-link");
		link->setInline(false);
		link->setStyleClass("claim-link");
		// Neutral about which act produced the link: creation and re-issue
		// both land here, and the status above says which happened and for
		// whom.
		ui::set_plain_text(link, claim_url);
		// Announced, because it appears without a page change and is the one
		// piece of text here that cannot be recovered if missed; focusable,
		// so focus can be put on it once the control that made it is gone.
		link->setAttributeValue("role", "status");
		link->setAttributeValue("aria-live", "polite");
		link->setAttributeValue("tabindex", "-1");

		// Copy: scripts only, and done in the browser (resources/js/copy_link.js)
		// so the token makes no further round trip. Without scripts the link
		// above stays selectable and nothing is drawn.
		auto* const copy = row->addNew<ui::scripted_slot>(
		  [claim_url](Wt::WContainerWidget* slot) {
			  slot->setStyleClass("claim-link-copy");
			  Wt::WApplication::instance()->require("/js/copy_link.js?v=" BUILD_VERSION);
			  auto* const button = ui::add_icon_button(slot, ui::icon::clipboard, "Copy link");
			  button->setId("claim-link-copy");
			  button->setAttributeValue("data-copy-text", Wt::WString::fromUTF8(claim_url));
			  button->setAttributeValue("data-copied-icon",
			                            Wt::WString::fromUTF8(std::string{ui::icon_svg(ui::icon::clipboard_check)}));
			  button->setAttributeValue("data-copy-status", "claim-link-copy-status");
			  auto* const status = slot->addNew<Wt::WText>();
			  status->setId("claim-link-copy-status");
			  status->setStyleClass("claim-link-copy-status");
			  status->setAttributeValue("role", "status");
			  status->setAttributeValue("aria-live", "polite");
		  },
		  [](Wt::WContainerWidget*) {});
		(void)copy;

		// The QR goes AFTER the link text, never before it: the text is the
		// accessible path, and an image announced ahead of the content it
		// duplicates makes a screen reader hear the copy before the original.
		//
		// Rendered here and nowhere else, with the link text, so the two have
		// one lifetime: wherever the raw token is on screen the QR is too.
		// No route, no image resource, no data: URI, no download — the token
		// is a full account-takeover secret, and a route would put it
		// somewhere the reverse proxy logs.
		if(const auto svg = qr::svg_for(claim_url, "QR code for this claim link"); svg.has_value())
		{
			auto* const code = parent->addNew<Wt::WContainerWidget>();
			code->setId("claim-qr");
			code->setStyleClass("claim-qr");

			auto* const image = code->addNew<Wt::WText>();
			image->setId("claim-qr-image");
			image->setInline(false);
			// Plain XHTML, never UnsafeXHTML: Wt's filter keeps the <svg>,
			// its children, viewBox, xmlns, role and aria-label intact
			// (measured; it only expands <rect/> to <rect></rect>), so the
			// unsafe format would buy nothing and cost the one screen that
			// renders this token its guarantee that no markup reaches the DOM
			// unfiltered. accounts.spec.ts' decoder round-trip is what catches
			// a future Wt whose filter starts mangling it.
			//
			// Literal black on white, from svg_for's own fill attributes; no
			// theme token may reach it, or a dark palette inverts the code.
			image->setTextFormat(Wt::TextFormat::XHTML);
			image->setText(Wt::WString::fromUTF8(*svg));

			// Visible, not only an aria-label: a coach who has never seen
			// this needs telling what the square is for.
			auto* const caption = code->addNew<Wt::WText>("Scan this code to open the same link on the member's phone.");
			caption->setInline(false);
			caption->setStyleClass("claim-qr-caption");
		}
		// No else. A refused encode (a host long enough to push the URL past
		// version 10) renders no QR and says nothing: the link above still
		// works, and a message about a QR the coach may not want is noise on
		// the one screen where they most need to read carefully.
	}

	// ── Manage ────────────────────────────────────────────────────────────

	account_manage::account_manage(account_deps deps, long long user_id, account_mode mode):
	  account_manage{std::move(deps), user_id, mode, hooks{}}
	{
	}

	account_manage::account_manage(account_deps deps, long long user_id, account_mode mode, hooks on):
	  m_deps{std::move(deps)}, m_user_id{user_id}, m_mode{mode}, m_on{std::move(on)}
	{
		setStyleClass("account-manage");

		const auto user = m_deps.users.find_user_by_id(m_user_id);
		m_found         = user.has_value();
		if(after_read_for_test)
		{
			after_read_for_test();
		}

		if(m_mode == account_mode::page)
		{
			m_heading = ui::add_heading(this, "h2", m_found ? account_name(*user) : std::string{"Account"});
			m_heading->setId("account-manage-heading");
		}

		auto* const status = add_div(this, "account-manage-status");
		status->setId("account-manage-status");
		m_status.attach(status, "account-manage-summary");

		m_body = add_div(this, "account-manage-body");

		if(!m_found)
		{
			// A page for an id nobody holds (deleted meanwhile, or a stale
			// bookmark). The popup never gets here: the screen checks first.
			m_status.report(account_gone);
			if(m_mode == account_mode::page)
			{
				add_back_link(m_body, "account-manage-back");
			}
			return;
		}
		// From the entry already read, never a second read: an account
		// deleted between two reads would fire the popup's gone hook from
		// inside this constructor, and that hook clears the dialog this
		// widget is still being added to. The next press finds it gone.
		build_from(*user);
	}

	bool account_manage::build()
	{
		const auto user = m_deps.users.find_user_by_id(m_user_id);
		if(!user.has_value())
		{
			// May destroy this widget (a popup's body): nothing after it.
			account_vanished();
			return false;
		}
		build_from(*user);
		return true;
	}

	void account_manage::clear_body()
	{
		m_body->clear();
		m_controls    = nullptr;
		m_role_row    = nullptr;
		m_role_picker = nullptr;
		m_role_drawn  = -1;
		m_number_row  = nullptr;
		m_number_edit = nullptr;
		m_number_drawn.clear();
		m_drawn_print.clear();
		m_held_stale  = false;
		m_live_waited = false;
	}

	void account_manage::build_from(const auth::user_entry& entry)
	{
		build_keeping(entry, false, false);
	}

	void account_manage::build_keeping(const auth::user_entry& entry, bool keep_role, bool keep_number)
	{
		const auto* const user = &entry;
		m_label                = user->username;

		if(m_on.retitle)
		{
			m_on.retitle(account_name(*user));
		}
		if(m_heading != nullptr)
		{
			ui::set_plain_text(m_heading, account_name(*user));
		}

		keep_role   = keep_role && m_controls != nullptr && m_role_row != nullptr;
		keep_number = keep_number && m_controls != nullptr && m_number_row != nullptr;
		// A part kept is drawn from an older account until it is let go.
		m_held_stale = keep_role || keep_number;
		if(!keep_role && !keep_number)
		{
			clear_body();
			build_header(*user);
			auto* const controls = add_div(m_body, "account-manage-controls");
			m_controls           = controls;
			build_name(controls, *user);
			build_signs_in(controls, *user);
			build_role(controls, *user);
			build_number(controls, *user);
			build_grant(controls, *user);
			build_content_grants(controls, *user);
			build_person_grants(controls, *user);
		}
		else
		{
			// A tick with typing in the role's row or the number's: those rows
			// stay in the page as they are (their elements, their values, the
			// caret), and everything around them is built again and put in
			// its place, new widgets moved before they are ever drawn.
			auto* const controls = m_controls;
			for(int i = m_body->count() - 1; i >= 0; --i)
			{
				if(m_body->widget(i) != controls)
				{
					m_body->removeWidget(m_body->widget(i));
				}
			}
			for(int i = controls->count() - 1; i >= 0; --i)
			{
				auto* const w = controls->widget(i);
				if(!(keep_role && w == m_role_row) && !(keep_number && w == m_number_row))
				{
					controls->removeWidget(w);
				}
			}
			if(!keep_role)
			{
				m_role_row    = nullptr;
				m_role_picker = nullptr;
				m_role_drawn  = -1;
			}
			if(!keep_number)
			{
				m_number_row  = nullptr;
				m_number_edit = nullptr;
				m_number_drawn.clear();
			}

			// Whatever `build` appends to `parent` moves to `index`, onwards.
			const auto build_at = [](Wt::WContainerWidget* parent, int& index, const std::function<void()>& build) {
				const int before = parent->count();
				build();
				const int added = parent->count() - before;
				for(int k = 0; k < added; ++k)
				{
					auto moved = parent->removeWidget(parent->widget(before + k));
					parent->insertWidget(index++, std::move(moved));
				}
			};
			int top = 0;
			build_at(m_body, top, [&] { build_header(*user); });

			int index = 0;
			build_at(controls, index, [&] {
				build_name(controls, *user);
				build_signs_in(controls, *user);
			});
			if(keep_role)
			{
				++index;
			}
			else
			{
				build_at(controls, index, [&] { build_role(controls, *user); });
			}
			if(keep_number)
			{
				++index;
			}
			else
			{
				build_at(controls, index, [&] { build_number(controls, *user); });
			}
			build_at(controls, index, [&] {
				build_grant(controls, *user);
				build_content_grants(controls, *user);
				build_person_grants(controls, *user);
			});
		}
		build_name_history(m_body, *user);

		build_links(m_body, *user);
		build_delete(m_body, *user);

		if(m_mode == account_mode::page)
		{
			add_back_link(m_body, "account-manage-back");
		}
		m_drawn_print = print_of(*user);
	}

	std::string account_manage::print_of(const auth::user_entry& user)
	{
		// Everything a build draws, as one string, so a tick redraws only
		// when one of them moved. The viewer's own role and grants too: they
		// decide which rows are drawn.
		constexpr char sep = '\x1f';
		std::string    out;
		const auto     add = [&out](std::string_view part) {
      out += part;
      out += sep;
		};
		add(account_name(user));
		add(user.username);
		add(auth::to_string(user.user_role));
		add(set_up_text(m_deps.users, user, m_deps.formats, m_deps.zone));
		add(user.user_role == auth::role::student ? std::string{} : email_text(m_deps.users, user.id));
		add(signs_in_with_text(user, m_deps.google_on));
		add(m_deps.attendance != nullptr ? m_deps.attendance->number_of(user.id).value_or("") : std::string{});
		for(const bool held:
		    {user.attendance_editor, user.photo_uploader, user.content_drafter, user.name_self_service,
		     user.task_creator, m_deps.users.has_usable_credential(user.id), m_deps.users.manager_count() <= 1})
		{
			add(held ? "1" : "0");
		}
		add(auth::to_string(m_deps.session.user_role));
		add(std::to_string(m_deps.session.capabilities));
		for(const auto& change: m_deps.users.name_history(user.id))
		{
			add(change.old_name);
			add(change.new_name);
			add(changed_by(m_deps.users, change));
			add(ui::short_when(change.at, m_deps.formats, m_deps.zone));
		}
		return out;
	}

	void account_manage::build_header(const auth::user_entry& user)
	{
		auto meta = user.username + " · " + std::string{auth::role_label(user.user_role)} +
		            " · Set up: " + set_up_text(m_deps.users, user, m_deps.formats, m_deps.zone);
		// A Student account cannot hold an address (students-no-email spec):
		// "No email address" would read as a gap someone could fill.
		if(user.user_role != auth::role::student)
		{
			meta += " · " + email_text(m_deps.users, user.id);
		}
		ui::add_paragraph(m_body, meta, "account-manage-meta")->setId("account-manage-meta");
	}

	void account_manage::build_name(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// The coach's override (accounts-names spec): whether or not the
		// person may change it themselves. Never on one's own account, which
		// My account renames, as a claim link is never offered for one's own.
		const auto  id  = std::to_string(user.id);
		auto* const row = add_div(parent, "account-manage-row");
		ui::add_text(row, ui::name_field_label, "account-manage-label");
		ui::add_text(add_div(row, "account-manage-value"), account_name(user))->setId("manage-name-value-" + id);
		// Always the third cell, empty or not: the rows are display: contents,
		// so a missing cell would put the next row's label in this column.
		auto* const action = add_div(row, "account-manage-action");
		if(user.id == m_deps.session.user_id ||
		   !auth::can(m_deps.session.capabilities, auth::capability::manage_users))
		{
			return;
		}
		if(m_mode == account_mode::page)
		{
			// Without a popup the form is a page of its own.
			auto* const link = action->addNew<Wt::WAnchor>(ui::page_link(account_path(user.id) + "/name"));
			// Named as the popup's button is: the visible word, then the rest
			// for a screen reader. Fixed words, so XHTML has nothing to filter.
			link->setTextFormat(Wt::TextFormat::XHTML);
			link->setText(Wt::WString::fromUTF8("Change…<span class=\"visually-hidden\"> display name</span>"));
			link->setId("manage-name-open-" + id);
			ui::style_as_button(link, ui::button_kind::secondary);
			return;
		}
		if(m_on.name_dialog == nullptr)
		{
			// Every screen gives a popup its name popup; without one there
			// is nowhere to ask.
			return;
		}
		auto* const change = ui::add_button(action, "", ui::button_kind::secondary, "manage-name-open-" + id);
		ui::set_button_label(change, "Change…", "display name");
		change->clicked().connect([this] { show_name_form(); });
	}

	void account_manage::build_signs_in(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// How the account signs in, for a coach deciding on a claim link. A
		// coach never links or unlinks: the claim link is the remedy.
		const auto  id  = std::to_string(user.id);
		auto* const row = add_div(parent, "account-manage-row");
		ui::add_text(row, "Signs in with", "account-manage-label");
		ui::add_text(add_div(row, "account-manage-value"), signs_in_with_text(user, m_deps.google_on))
		  ->setId("manage-signs-in-value-" + id);
		// The empty third cell keeps the grid's columns (build_name).
		add_div(row, "account-manage-action");
	}

	void account_manage::build_name_history(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// Only a manage_users holder sees it; the person themselves never
		// does.
		if(!auth::can(m_deps.session.capabilities, auth::capability::manage_users))
		{
			return;
		}
		auto* const section = add_div(parent, "account-manage-history");
		section->setId("manage-name-history");
		ui::add_heading(section, "h3", "Name history", "account-manage-history-heading");
		const auto changes = m_deps.users.name_history(user.id);
		if(changes.empty())
		{
			ui::add_paragraph(section, "No changes.", "account-manage-history-empty")
			  ->setId("manage-name-history-empty");
			return;
		}
		// Newest first, as name_history reads them.
		auto* const list = add_div(section, "account-manage-history-list");
		list->setHtmlTagName("ul");
		list->setId("manage-name-history-list");
		// Each name quoted, in an element of its own, isolated with
		// dir="auto": a name holding "X → Y, by Coach Rivera" reads as one
		// quoted name, and a right-to-left one cannot reorder the arrow or the
		// words around it. dir="auto" rather than <bdi>, which isolates the
		// same way but which Wt 4.15 has no tag name for, so it could not be
		// created when a save rebuilds this list in an Ajax update (the
		// <del> hazard in CLAUDE.md).
		const auto add_name = [](Wt::WContainerWidget* row, const std::string& name) {
			auto* const text = ui::add_text(row, name);
			text->setHtmlTagName("strong");
			text->setAttributeValue("dir", "auto");
		};
		for(const auto& change: changes)
		{
			auto* const row = add_div(list, "account-manage-history-row");
			row->setHtmlTagName("li");
			ui::add_text(row, "“");
			add_name(row, change.old_name);
			ui::add_text(row, "” → “");
			add_name(row, change.new_name);
			ui::add_text(row, "”, by " + changed_by(m_deps.users, change) + ", " +
			                    ui::short_when(change.at, m_deps.formats, m_deps.zone));
		}
	}

	void account_manage::show_name_form()
	{
		const auto user = m_deps.users.find_user_by_id(m_user_id);
		if(!user.has_value())
		{
			account_vanished();
			return;
		}
		if(user->id == m_deps.session.user_id ||
		   !auth::can(m_deps.session.capabilities, auth::capability::manage_users))
		{
			// /admin/accounts/<own id>/name, typed or forged: the sections,
			// which offer no Change… here. set_display_name would hold this
			// coach to their own permission, as My account does.
			refresh();
			return;
		}
		const bool page = m_mode == account_mode::page;
		if(!page && m_on.name_dialog == nullptr)
		{
			// A popup with no name popup offers no Change… (build_name).
			refresh();
			return;
		}
		m_status.clear();

		ui::name_form_options options{
		  .id      = "manage-name",
		  .current = account_name(*user),
		  // The rules, the actor's authority and the history row are
		  // set_display_name's, re-read from the actor's row at the press.
		  .submit =
		    [this](std::string typed) {
			    return m_deps.users.set_display_name(auth::actor::user(m_deps.session.user_id), m_user_id, typed);
		    },
		  .stored = [this]() -> std::optional<std::string> {
			  const auto now = m_deps.users.find_user_by_id(m_user_id);
			  return now.has_value() ? std::optional{account_name(*now)} : std::nullopt;
		  },
		  .signed_in =
		    [this] {
			    return refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) != actor_state::signed_out;
		    },
		  .cancel      = page ? ui::name_form_cancel::link : ui::name_form_cancel::close_dialog,
		  .cancel_path = account_path(m_user_id),
		};

		if(!page)
		{
			// Over Manage, which stays as it is underneath. Close, Escape or
			// Cancel return focus to Change…; emptied however it closes, so a
			// closed popup holds nobody's name.
			auto* const dialog  = m_on.name_dialog;
			auto* const content = dialog->content();
			content->clear();
			dialog->on_next_close([dialog] { dialog->content()->clear(); });
			// One new div, so everything below it is written as HTML.
			auto* const holder = content->addNew<Wt::WContainerWidget>();
			auto* const form   = holder->addNew<ui::name_form>(std::move(options));
			form->saved().connect([this](const std::string& stored) { name_saved(stored); });
			form->refused().connect([this](const std::string&) { name_refused(); });
			dialog->set_title("Change name");
			dialog->open();
			form->field()->setFocus();
			return;
		}

		// A page: in place of the sections, Cancel a link back to the
		// account's page.
		clear_body();
		ui::add_heading(m_body, "h3", "Change name", "account-manage-name-heading");
		auto* const form = m_body->addNew<ui::name_form>(std::move(options));
		form->saved().connect([this](const std::string& stored) { name_saved(stored); });
		form->refused().connect([this](const std::string&) { name_refused(); });
	}

	void account_manage::name_refused()
	{
		// The form has said why, and returned: refused() is emitted last.
		// Only an account that has gone since is Manage's to answer; every
		// other refusal stays in the form with the typing.
		if(m_deps.users.find_user_by_id(m_user_id).has_value())
		{
			return;
		}
		auto* const dialog = m_on.name_dialog;
		if(m_mode == account_mode::popup && dialog != nullptr && dialog->is_open())
		{
			// The name popup closes first, emptied (its on_next_close, set
			// at open, is replaced here and so empties it itself), then Manage
			// hands the account to the screen as its other presses do. Run
			// inside the close, so the screen's gone hook can still name where
			// this popup's focus goes (Change… goes with Manage).
			dialog->on_next_close([this, dialog] {
				dialog->content()->clear();
				account_vanished();
			});
			dialog->close();
			return;
		}
		account_vanished();
	}

	void account_manage::name_saved(const std::string& stored)
	{
		// The form's press is still running, and every route below destroys
		// the form (a rebuild of the sections, or the popup's close emptying
		// it): name_form emits saved() last, so nothing of it runs after.
		m_status.announce("Changed the display name for '" + m_label + "' to " + stored + ".");
		const auto  opener_id = "manage-name-open-" + std::to_string(m_user_id);
		auto* const dialog    = m_on.name_dialog;
		if(m_mode == account_mode::popup && dialog != nullptr && dialog->is_open())
		{
			if(!build())
			{
				return;
			}
			if(m_on.changed)
			{
				m_on.changed();
			}
			// Change… was rebuilt: focus goes to the new one.
			if(auto* const opener = m_body->findById(opener_id))
			{
				dialog->return_focus_to(*opener);
			}
			dialog->close();
			return;
		}
		refresh(opener_id);
		if(m_mode == account_mode::page)
		{
			// The sections are back: only the address follows, with scripts.
			// Without them it stays on /name, whose reload shows the form
			// again with the stored name.
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(account_path(m_user_id), false);
			}
		}
	}

	void account_manage::build_role(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// Offered on every account, including the viewer's own and the last
		// manage_users holder's. Unlike delete, there is no account for which
		// every choice fails: the last-manager guard blocks one specific
		// choice (demoting the last manager), the current role is always a
		// safe no-op, and change_role does not refuse self-targeting. So
		// hiding it anywhere would hide legitimate moves to prevent nothing.
		const auto  id  = std::to_string(user.id);
		auto* const row = add_div(parent, "account-manage-row");
		// The row is the form form_dirty.js tracks, as the attendance number's
		// is: Change role is for a change.
		const auto form_id = "role-form-" + id;
		ui::track_dirty(row, form_id);

		auto* const label = row->addNew<Wt::WLabel>();
		ui::set_plain_text(label, "Role");
		label->addStyleClass("account-manage-label");
		auto* const picker = add_div(row, "account-manage-value")->addNew<Wt::WComboBox>();
		picker->setId("role-select-" + id);
		label->setBuddy(picker);
		// Built off all_roles, so a sixth role cannot become un-assignable
		// through the only UI that assigns roles.
		for(const auto r: auth::all_roles)
		{
			picker->addItem(std::string{auth::role_label(r)});
		}
		picker->setCurrentIndex(role_index(user.user_role));
		m_role_row    = row;
		m_role_picker = picker;
		m_role_drawn  = role_index(user.user_role);

		auto* const apply = ui::add_button(add_div(row, "account-manage-action"), "Change role",
		                                   ui::button_kind::secondary, "apply-role-" + id);
		apply->addStyleClass("apply-role");
		// A change rebuilds Manage, so the new build is clean and disabled.
		ui::follow_dirty(apply, form_id, "Change role", "role-select-" + id);
		apply->clicked().connect([this, picker] { change_role(picker->currentIndex()); });
	}

	void account_manage::change_role(int index)
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto chosen = role_at(index);
		switch(m_deps.users.change_role(m_user_id, chosen, auth::actor::user(m_deps.session.user_id)))
		{
		case auth::admin_error::none:
			m_status.announce("Changed the role for '" + m_label + "' to " + std::string{auth::role_label(chosen)} +
			                  ".");
			refresh("role-select-" + std::to_string(m_user_id));
			return;
		case auth::admin_error::not_found:
			account_vanished();
			return;
		case auth::admin_error::self_removal:
		case auth::admin_error::self_claim:
			// change_role never returns these — only remove_user and
			// mint_claim_token do. Kept so the switch stays exhaustive
			// against the shared admin_error.
			break;
		case auth::admin_error::last_manager:
			m_status.report("That is the last account that can manage users. Give someone else "
			                "the coach or admin role first before changing this one.");
			break;
		case auth::admin_error::corrupt_role_data:
			// It reads like a last-manager refusal from the outside, and
			// without naming the real cause a coach spends the next hour
			// looking for a manager who is not missing.
			m_status.report("That change was refused because at least one account's stored role is "
			                "not readable, so this site cannot tell how many people can still "
			                "manage users. Ask whoever maintains the database to check the role "
			                "column before changing this one.");
			break;
		case auth::admin_error::invalid_role:
			// Unreachable: the picker is built from all_roles. Handled for the
			// same reason nested_transaction is.
			m_status.report("That role is not one this site recognizes.");
			break;
		case auth::admin_error::not_permitted:
			// Two causes, one message, on purpose: the actor lacks
			// manage_users, or is granting a capability they do not hold.
			// user_db does not tell them apart, so a caller cannot probe.
			m_status.report("You cannot make that change.");
			break;
		case auth::admin_error::nested_transaction:
			m_status.report("That change could not be completed. Please try again.");
			break;
		}
		refresh();
	}

	void account_manage::build_number(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// The number the door terminal knows this student by (attendance
		// spec §1-2). Only for a student — only a student can hold one — and
		// only for a viewer holding edit_attendance, a per-person grant the
		// session carries; the handler re-reads it before writing.
		if(m_deps.attendance == nullptr || user.user_role != auth::role::student ||
		   !auth::can(m_deps.session.capabilities, auth::capability::edit_attendance))
		{
			return;
		}

		const auto  id  = std::to_string(user.id);
		auto* const row = add_div(parent, "account-manage-row");
		// The row is the form form_dirty.js tracks (inside the popup, so it
		// asks nothing on leaving; ui::modal_dialog does).
		const auto form_id = "attendance-number-form-" + id;
		ui::track_dirty(row, form_id);

		// The label and its circled "?" in the label's cell, so the label, the
		// field and Save number line up on one row.
		auto* const label_cell = add_div(row, "account-manage-label account-manage-label-help");
		auto* const label      = label_cell->addNew<Wt::WLabel>();
		ui::set_plain_text(label, "Attendance number");
		label->setStyleClass("attendance-number-label");
		auto* const value = add_div(row, "account-manage-value");

		const auto  number = m_deps.attendance->number_of(user.id).value_or("");
		auto* const edit   = value->addNew<Wt::WLineEdit>(Wt::WString::fromUTF8(number));
		m_number_row       = row;
		m_number_edit      = edit;
		m_number_drawn     = number;
		edit->setId("attendance-number-" + id);
		edit->setStyleClass("attendance-number");
		label->setBuddy(edit);
		edit->setAttributeValue("inputmode", "numeric");
		edit->setAttributeValue("autocomplete", "off");
		// No maxlength: a pasted seven-digit number cut to six would be
		// saved as somebody's real number. assign_number refuses it with a
		// sentence instead.
		// The rule behind the label's "?", and in the field's description
		// (`attendance-number-<id>-help-text`). Server-built, so a browser
		// without scripts has it too (shown on hover and focus).
		ui::add_help_button(label_cell, edit->id(), "Attendance number", "The student's 6-digit school ID.");
		edit->setAttributeValue("aria-describedby", edit->id() + "-help-text");

		auto* const save = ui::add_button(add_div(row, "account-manage-action"), "Save number",
		                                  ui::button_kind::secondary, "attendance-number-save-" + id);
		save->addStyleClass("attendance-number-save");
		// Disabled by a save while it holds focus, focus goes to the number
		// (the summary is hidden after a success).
		// Consumed here, by the build it was set for: refresh_saved_number
		// may not touch it afterwards (the build may destroy this widget).
		const bool just_saved = std::exchange(m_number_saved, false);
		ui::follow_dirty(save, form_id, "Save number", "attendance-number-" + id, just_saved);
		save->clicked().connect([this, edit] { save_number(text::trim_copy(edit->valueText().toUTF8())); });
	}

	void account_manage::save_number(const std::string& typed)
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		// The grant re-read from the viewer's row, not the session's copy: a
		// panel left open after an admin removed it must be refused, not
		// obeyed. This read only picks the sentence; the store asks again
		// inside the write's lock, which closes a removal landing between.
		const auto actor = m_deps.session.user_id;
		if(!m_deps.users.is_attendance_editor(actor))
		{
			m_status.report(std::string{attendance::numbers_refused});
			refresh();
			return;
		}
		if(!m_deps.users.find_user_by_id(m_user_id).has_value())
		{
			account_vanished();
			return;
		}

		// After a save, the number: the rebuilt Save number is disabled
		// ("Saved ✓"), and focus set on it would be lost.
		const auto focus = "attendance-number-" + std::to_string(m_user_id);
		if(typed.empty())
		{
			// An emptied field is how a number is taken away.
			if(!m_deps.attendance->number_of(m_user_id).has_value())
			{
				m_status.report("'" + m_label + "' has no attendance number.");
			}
			else if(const auto refused = m_deps.attendance->remove_number_as(actor, m_user_id); refused.has_value())
			{
				m_status.report(*refused);
			}
			else
			{
				m_status.announce("Removed the attendance number from '" + m_label + "'.");
				refresh_saved_number(focus);
				return;
			}
		}
		else if(const auto refused = m_deps.attendance->assign_number_as(actor, m_user_id, typed); refused.has_value())
		{
			m_status.report(*refused);
		}
		else
		{
			m_status.announce("'" + m_label + "' now has attendance number " + typed + ".");
			refresh_saved_number(focus);
			return;
		}
		refresh();
	}

	void account_manage::refresh_saved_number(const std::string& focus_id)
	{
		// The rebuilt row is a new, clean form whose Save reads "Saved ✓";
		// build_number consumes the flag. Nothing after refresh(): a vanished
		// account destroys this widget inside it.
		m_number_saved = true;
		refresh(focus_id);
	}

	void account_manage::build_grant(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// The edit_attendance grant (attendance spec §1). Admin-only, so the
		// control is drawn only for a viewer whose role is admin, and only
		// for an account that may hold it — a control that can only fail is
		// worse than none. set_attendance_editor re-reads the actor's row,
		// so a stale panel is refused, not obeyed.
		//
		// A button, not a checkbox: one press is one act, and a plain form
		// post carries it without JavaScript.
		if(m_deps.session.user_role != auth::role::admin || !auth::may_hold_attendance_grant(user.user_role))
		{
			return;
		}

		const auto id = std::to_string(user.id);
		add_permissions_heading(parent);
		add_grant_row(parent,
		              {.label        = "Attendance editing",
		               .stem         = "attendance-editor-",
		               .id           = id,
		               .rest         = "attendance editing",
		               .state_text   = user.attendance_editor ? "Yes" : "No",
		               .button_class = "attendance-editor",
		               .held         = user.attendance_editor},
		              [this](bool granted) { toggle_grant(granted); });
	}

	void account_manage::toggle_grant(bool granted)
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(m_deps.users.set_attendance_editor(auth::actor::user(m_deps.session.user_id), m_user_id, granted))
		{
			// An admin granting themselves gets it on this screen now, not at
			// the next navigation.
			if(m_user_id == m_deps.session.user_id)
			{
				m_deps.users.refresh_session(m_deps.session);
			}
			m_status.announce(granted ? "'" + m_label + "' can now edit attendance."
			                          : "'" + m_label + "' can no longer edit attendance.");
			refresh(grant_focus_id("attendance-editor-"));
			return;
		}
		if(!m_deps.users.find_user_by_id(m_user_id).has_value())
		{
			account_vanished();
			return;
		}
		// One sentence for every other refusal: the viewer is no longer an
		// admin, or the account is no longer a coach or admin. The rebuild
		// shows which.
		refuse_grant("You cannot change attendance editing for '" + m_label + "'.", "attendance-editor-");
	}

	void account_manage::build_content_grants(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// The upload_photos and draft_content grants (drafts spec §1): for a
		// viewer holding manage_users, on an account whose role may hold them
		// (a control that can only fail is worse than none). A parent may
		// upload but never draft, so their block has the one row. The press
		// re-checks; this only decides what is drawn. Drafting includes
		// photos, so while it is granted the photo row has no button.
		if(!auth::can(m_deps.session.capabilities, auth::capability::manage_users) ||
		   !auth::may_hold_upload_grant(user.user_role))
		{
			return;
		}

		const auto id       = std::to_string(user.id);
		const bool drafting = auth::may_hold_draft_grant(user.user_role);
		const bool drafted  = drafting && user.content_drafter;

		add_permissions_heading(parent);

		if(drafting)
		{
			add_grant_row(parent,
			              {.label      = "Drafting content",
			               .stem       = "content-drafter-",
			               .id         = id,
			               .rest       = "drafting site content",
			               .state_text = user.content_drafter ? "Yes" : "No",
			               .held       = user.content_drafter},
			              [this](bool granted) { toggle_content_grant(true, granted); });
		}
		add_grant_row(parent,
		              {.label      = "Uploading photos",
		               .stem       = "photo-uploader-",
		               .id         = id,
		               .rest       = "uploading photos",
		               .state_text = drafted               ? "Included with drafting"
		                             : user.photo_uploader ? "Yes"
		                                                   : "No",
		               .held       = user.photo_uploader,
		               .included   = drafted,
		               .button     = !drafted},
		              [this](bool granted) { toggle_content_grant(false, granted); });
	}

	void account_manage::toggle_content_grant(bool drafting, bool granted)
	{
		// The sign-in first, as every admin write.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		// What differs between the two grants, chosen once.
		const char* const control = drafting ? "content-drafter-" : "photo-uploader-";
		const char* const what    = drafting ? "draft site content" : "upload photos";
		const char* const topic   = drafting ? "drafting" : "photo uploading";

		const auto by = auth::actor::user(m_deps.session.user_id);
		const bool ok = drafting ? m_deps.users.set_content_drafter(by, m_user_id, granted)
		                         : m_deps.users.set_photo_uploader(by, m_user_id, granted);
		if(ok)
		{
			m_status.announce("'" + m_label + "' can " + (granted ? "now " : "no longer ") + what + ".");
			refresh(grant_focus_id(control));
			return;
		}
		if(!m_deps.users.find_user_by_id(m_user_id).has_value())
		{
			account_vanished();
			return;
		}
		refuse_grant(std::string{"You cannot change "} + topic + " for '" + m_label + "'.", control);
	}

	namespace
	{
		// What differs between the name and the task grants' rows and
		// sentences, chosen once.
		struct person_grant_words
		{
			const char* control; // the button's id stem; the state's adds "state-"
			const char* label;   // the row's label
			const char* rest;    // the button's name after "Allow" or "Remove"
			const char* can;     // after "can now" / "can no longer"
		};

		constexpr person_grant_words name_words{"name-self-service-", "Changing their own name",
		                                        "changing their own name", "change their own name"};
		constexpr person_grant_words task_words{"task-creator-", "Creating, assigning and archiving tasks",
		                                        "creating, assigning and archiving tasks",
		                                        "create, assign and archive tasks"};
	} // namespace

	void account_manage::build_person_grants(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		// Drawn as the content grants are: for a viewer holding manage_users,
		// and only where set_person_grant could succeed (a control that can
		// only fail is worse than none). The press re-checks.
		if(!auth::can(m_deps.session.capabilities, auth::capability::manage_users))
		{
			return;
		}

		const auto id  = std::to_string(user.id);
		const auto row = [&](const person_grant_words& words, bool held, bool tasks) {
			add_permissions_heading(parent);
			add_grant_row(parent,
			              {.label      = words.label,
			               .stem       = words.control,
			               .id         = id,
			               .rest       = words.rest,
			               .state_text = held ? "Yes" : "No",
			               .held       = held},
			              [this, tasks](bool granted) { toggle_person_grant(tasks, granted); });
		};

		// Never on one's own account: set_name_self_service refuses it, so
		// that a coach cannot take it from, or give it back to, themselves.
		if(user.id != m_deps.session.user_id)
		{
			row(name_words, user.name_self_service, false);
		}
		if(auth::may_hold_task_grant(user.user_role))
		{
			row(task_words, user.task_creator, true);
		}
	}

	void account_manage::toggle_person_grant(bool tasks, bool granted)
	{
		// The sign-in first, as every admin write.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto& words = tasks ? task_words : name_words;
		const auto  by    = auth::actor::user(m_deps.session.user_id);
		const bool  ok    = tasks ? m_deps.users.set_task_creator(by, m_user_id, granted)
		                          : m_deps.users.set_name_self_service(by, m_user_id, granted);
		if(ok)
		{
			m_status.announce("'" + m_label + "' can " + (granted ? "now " : "no longer ") + words.can + ".");
			refresh(grant_focus_id(words.control));
			return;
		}
		if(!m_deps.users.find_user_by_id(m_user_id).has_value())
		{
			account_vanished();
			return;
		}
		refuse_grant("You cannot change whether '" + m_label + "' can " + words.can + ".", words.control);
	}

	void account_manage::build_links(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		const auto  id    = std::to_string(user.id);
		auto* const links = add_div(parent, "account-manage-links");

		// The way to a student's attendance record (attendance spec §5),
		// including one with nothing on it yet, which the coach table never
		// lists. It may well be opened in a new tab, so its href never
		// carries this tab's ?wtd=: with JavaScript an internal-path link,
		// whose href Wt writes through bookmarkUrl and which navigates as an
		// update; without, a page link.
		if(user.user_role == auth::role::student &&
		   auth::can(m_deps.session.capabilities, auth::capability::view_attendance))
		{
			const auto  path   = attendance::record_path(user.id);
			const auto  link   = Wt::WApplication::instance()->environment().ajax()
			                       ? Wt::WLink{Wt::LinkType::InternalPath, path}
			                       : ui::page_link(path);
			auto* const record = add_div(links, "account-manage-link-row")->addNew<Wt::WAnchor>(link);
			record->setId("attendance-record-" + id);
			record->setStyleClass("attendance-record-link");
			ui::set_plain_text(record, "Attendance record");
		}

		// The password-reset path for someone else: a new account's first
		// password, and a member who cannot reset theirs by email. Never on
		// the viewer's own account — they are signed in, and set their own
		// password from My account (mint_claim_token refuses it too). On an
		// account already set up the link is a takeover in the wrong hands,
		// so the press asks first, naming whom; one not yet set up mints at
		// once, as it always has.
		// Its own row: the claim link has nothing to do with the record above it.
		auto* const claim_row = add_div(links, "account-manage-link-row");
		if(user.id == m_deps.session.user_id)
		{
			auto* const note = add_div(claim_row, "account-claim-own-note");
			note->setId("account-claim-own-note");
			ui::add_text(note, "To change your own password, use ");
			auto* const mine = note->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::members_path}));
			mine->setId("account-claim-own-link");
			ui::set_plain_text(mine, "My account");
			ui::add_text(note, ".");
		}
		else if(!m_deps.users.has_usable_credential(user.id))
		{
			auto* const reclaim = ui::add_button(claim_row, "New claim link (with QR code)", ui::button_kind::secondary,
			                                     "new-claim-link-" + id);
			reclaim->addStyleClass("new-claim-link");
			reclaim->clicked().connect([this] { mint_link(); });
		}
		else if(m_mode == account_mode::page)
		{
			// Without a popup the confirmation is a page of its own.
			auto* const reclaim = claim_row->addNew<Wt::WAnchor>(
			  ui::page_link(std::string{paths::accounts_path} + "/" + std::to_string(user.id) + "/claim-link"));
			ui::set_plain_text(reclaim, "New claim link…");
			reclaim->setId("new-claim-link-" + id);
			ui::style_as_button(reclaim, ui::button_kind::secondary);
			reclaim->addStyleClass("new-claim-link");
		}
		else
		{
			auto* const reclaim =
			  ui::add_button(claim_row, "New claim link…", ui::button_kind::secondary, "new-claim-link-" + id);
			reclaim->addStyleClass("new-claim-link");
			reclaim->clicked().connect([this] { show_claim_confirm(); });
		}

		if(!m_last_claim_path.empty())
		{
			// Built once and used for both the text and the QR: two
			// constructions of "the site plus the path" can drift, and then a
			// coach reads out one URL while the phone opens another.
			add_claim_link(parent, m_deps.site_url + m_last_claim_path);
			// The member set up with it since (another tab's tick drew this):
			// the link is spent, and the coach should not hand it out again.
			const auto token = m_last_claim_path.substr(paths::claim_prefix.size());
			if(m_deps.users.has_usable_credential(m_user_id) && !m_deps.users.claim_token_user(token).has_value())
			{
				// Static text: the section is drawn afresh with it, and a live
				// region that arrives holding its words is often not read. The
				// toast says it, once per link.
				auto* const used = ui::add_paragraph(parent, "This link has been used.", "claim-link-used");
				used->setId("claim-link-used");
				if(m_claim_used_told != m_last_claim_path)
				{
					m_claim_used_told = m_last_claim_path;
					ui::toast("This link has been used.");
				}
			}
		}
	}

	void account_manage::mint_link()
	{
		// The button was built for an account not yet set up, but its holder
		// may have claimed it since (a coach pressing again while the student
		// signs in on their phone), so the question is asked afresh: still
		// not set up, it mints at once; set up now, it asks first.
		// perform_mint answers a vanished account and one's own itself.
		if(m_deps.users.has_usable_credential(m_user_id))
		{
			show_claim_confirm();
			return;
		}
		perform_mint();
	}

	void account_manage::show_claim_confirm()
	{
		const auto user = m_deps.users.find_user_by_id(m_user_id);
		if(!user.has_value())
		{
			account_vanished();
			return;
		}
		if(user->id == m_deps.session.user_id)
		{
			// The sections, which offer no link here and say where to go.
			refresh();
			return;
		}
		if(!m_deps.users.has_usable_credential(user->id))
		{
			// Nothing to take over yet, so nothing to confirm: the sections,
			// whose button mints at once. Never a mint here, because this is
			// also /admin/accounts/<id>/claim-link's page load, and a reload
			// would replace the link just handed out.
			refresh();
			return;
		}
		// Names who, and what the link can do, so the wrong row is caught
		// here rather than by its holder. Secondary, not destructive: nothing
		// is deleted.
		ask(
		  ui::confirmation{
		    .question    = "Make a new claim link?",
		    .explanation = "Anyone with this link can set a new password for " + account_name(*user) + " (" +
		                   user->username +
		                   ") and sign them out everywhere. Their current password keeps working until then.",
		    .safe_label   = "Cancel",
		    .action_label = "Make a new link",
		    .action_kind  = ui::button_kind::secondary,
		    .id           = "account-claim",
		    .must_type    = std::nullopt,
		    .on_confirm   = [this](const std::string&) { perform_mint(); },
		    .on_cancel    = {},
		  },
		  "new-claim-link-" + std::to_string(m_user_id));
	}

	void account_manage::ask(ui::confirmation c, const std::string& opener_id)
	{
		m_status.clear();
		if(m_mode == account_mode::popup && m_on.confirm != nullptr)
		{
			// Over Manage, which stays as it is underneath. Cancel, Escape or
			// Close return focus to the control that asked.
			auto* const opener = m_body->findById(opener_id);
			m_on.confirm->ask(std::move(c), opener != nullptr ? *opener : static_cast<const Wt::WWidget&>(*this));
			return;
		}

		// In place of the sections. A page's Cancel goes back to the
		// account's own page; a popup without a confirmation popup (a test)
		// back to its sections.
		const bool page = m_mode == account_mode::page;
		c.on_cancel     = [this, opener_id, page] {
      m_status.clear();
      const auto path = std::string{paths::accounts_path} + "/" + std::to_string(m_user_id);
      refresh(opener_id);
      if(!page)
      {
        return;
      }
      auto* const app = Wt::WApplication::instance();
      if(app->environment().ajax())
      {
        // The sections are already back: only the address follows.
        app->setInternalPath(path, false);
      }
      else
      {
        // Absolute: bookmarkUrl is relative to this page.
        app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(path)));
      }
		};
		clear_body();
		// A page puts the reader at its top; in Manage, the safe button
		// first, as the popup has it.
		ui::add_inline_confirmation(m_body, std::move(c), page ? ui::inline_focus::none : ui::inline_focus::safe);
	}

	void account_manage::perform_mint()
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto minted = m_deps.users.mint_claim_token(m_user_id, auth::actor::user(m_deps.session.user_id));
		if(minted.has_value())
		{
			// The raw token exists only in this response: this render is the
			// only chance anyone has to read it.
			m_last_claim_path = std::string{paths::claim_prefix} + *minted;
			m_status.announce("New claim link for '" + m_label +
			                  "'. Copy it below — it is shown once, and it replaces any earlier link.");
			refresh("claim-link");
			return;
		}
		// Nothing was minted, so nothing from an earlier success may stay on
		// screen — a stale link beside a failure reads as though this worked.
		m_last_claim_path.clear();
		switch(minted.error())
		{
		case auth::admin_error::not_found:
			account_vanished();
			return;
		case auth::admin_error::not_permitted:
			m_status.report("You no longer have permission to manage users.");
			break;
		case auth::admin_error::self_claim:
			// No control offers this; a forged post can still ask.
			m_status.report("You cannot make a claim link for your own account. Use My account to "
			                "change your password.");
			break;
		case auth::admin_error::none:
		case auth::admin_error::self_removal:
		case auth::admin_error::last_manager:
		case auth::admin_error::nested_transaction:
		case auth::admin_error::corrupt_role_data:
		case auth::admin_error::invalid_role:
			// mint_claim_token returns none of these.
			break;
		}
		refresh();
	}

	void account_manage::build_delete(Wt::WContainerWidget* parent, const auth::user_entry& user)
	{
		auto* const zone = add_div(parent, "account-manage-delete");
		zone->setId("account-manage-delete");

		// remove_user refuses self-removal and the last manage_users holder,
		// so no button is offered for either: a control that can only fail is
		// worse than none. The sentence says why instead, in the words the
		// refusal itself uses.
		const bool is_self = user.id == m_deps.session.user_id;
		const bool is_last_manager =
		  auth::can(auth::capabilities_for(user.user_role), auth::capability::manage_users) &&
		  m_deps.users.manager_count() <= 1;
		if(is_self)
		{
			ui::add_paragraph(zone, "You cannot delete your own account. Ask another coach or admin.",
			                  "account-manage-delete-note");
			return;
		}
		if(is_last_manager)
		{
			ui::add_paragraph(zone,
			                  "That is the last account that can manage users. Give someone else "
			                  "the coach or admin role first.",
			                  "account-manage-delete-note");
			return;
		}

		ui::add_paragraph(zone, delete_account_sentence, "account-manage-delete-note")
		  ->setId("account-delete-sentence");
		const auto id = "delete-user-" + std::to_string(user.id);
		if(m_mode == account_mode::page)
		{
			// Without a popup the confirmation is a page of its own.
			auto* const link = zone->addNew<Wt::WAnchor>(
			  ui::page_link(std::string{paths::accounts_path} + "/" + std::to_string(user.id) + "/delete"));
			ui::set_plain_text(link, "Delete account…");
			link->setId(id);
			ui::style_as_button(link, ui::button_kind::destructive);
			return;
		}
		auto* const remove = ui::add_button(zone, "Delete account…", ui::button_kind::destructive, id);
		remove->clicked().connect([this] { show_delete_confirm(); });
	}

	void account_manage::show_delete_confirm()
	{
		const auto user = m_deps.users.find_user_by_id(m_user_id);
		if(!user.has_value())
		{
			account_vanished();
			return;
		}
		if(user->id == m_deps.session.user_id)
		{
			// remove_user would refuse it, so no "Type <username> to
			// confirm." for an answer that cannot succeed: the sections,
			// whose delete zone says why in the refusal's own words.
			// /admin/accounts/<own id>/delete, typed or forged.
			refresh();
			return;
		}
		// Names who, and says exactly what goes — the same sentence the
		// Manage body shows — so the confirmation is never a bare "Are you
		// sure?"; and the username typed, so the wrong row is not deleted
		// by a click meant for another.
		ask(
		  ui::confirmation{
		    .question    = "Delete this account?",
		    .explanation = "Delete " + account_name(*user) + " (" + user->username + ")? " +
		                   std::string{delete_account_sentence} + " This cannot be undone.",
		    .safe_label   = "Cancel",
		    .action_label = "Delete account",
		    .action_kind  = ui::button_kind::destructive,
		    .id           = "delete-account",
		    .must_type    = user->username,
		    .on_confirm   = [this](const std::string& typed) { perform_delete(typed); },
		    .on_cancel    = {},
		  },
		  "delete-user-" + std::to_string(m_user_id));
	}

	void account_manage::perform_delete(const std::string& typed)
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto user = m_deps.users.find_user_by_id(m_user_id);
		if(!user.has_value())
		{
			account_vanished();
			return;
		}
		// The form checked this already; the handler checks again, so a
		// delete never rests on what a form did with the field.
		// Only a forged press that skips the popup's own check reaches this,
		// and Manage's summary has no label beside it, so the instruction is
		// the useful sentence here. The field's own error says "What you
		// typed does not match."
		if(!ui::typed_matches(typed, user->username))
		{
			m_status.report("Type " + user->username + " to confirm.");
			point_confirm_focus(nullptr);
			return;
		}
		switch(m_deps.users.remove_user(m_user_id, auth::actor::user(m_deps.session.user_id)))
		{
		case auth::admin_error::none:
		{
			// Its task assignments went with it (tasks::purge_assignments_on,
			// in the removal's transaction): now that it has committed, a board
			// open elsewhere draws them gone.
			tasks::raise_board_revision();
			const auto message = "Deleted the account '" + m_label + "'.";
			if(m_mode == account_mode::popup && m_on.deleted)
			{
				// A copy, for the reason account_vanished gives.
				const auto deleted = m_on.deleted;
				deleted(message);
				return;
			}
			clear_body();
			if(m_heading != nullptr)
			{
				ui::set_plain_text(m_heading, "Account deleted");
			}
			m_status.announce(message);
			add_back_link(m_body, "account-manage-back");
			return;
		}
		case auth::admin_error::self_removal:
			m_status.report("You cannot delete your own account. Ask another coach or admin.");
			break;
		case auth::admin_error::last_manager:
			m_status.report("That is the last account that can manage users. Give someone else "
			                "the coach or admin role first.");
			break;
		case auth::admin_error::not_found:
			account_vanished();
			return;
		case auth::admin_error::not_permitted:
			// Reachable only if this session's own authority changed
			// underneath it (a concurrent admin demoted them).
			m_status.report("You no longer have permission to manage users.");
			break;
		case auth::admin_error::nested_transaction:
			m_status.report("That deletion could not be completed. Please try again.");
			break;
		case auth::admin_error::corrupt_role_data:
		case auth::admin_error::invalid_role:
		case auth::admin_error::self_claim:
			// remove_user returns none of these.
			break;
		}
		refresh();
	}

	void account_manage::live_update(const ui::live_facts& facts)
	{
		m_live_focus.clear();
		// A popup only, drawing its sections (not a question asked in place
		// of them, nor the deleted note already said).
		if(m_mode != account_mode::popup || m_controls == nullptr)
		{
			return;
		}
		// A question or the name form over Manage: Manage waits beneath it,
		// so the question's way back (its opener, by id) is still there when
		// it closes. The first tick after draws what changed meanwhile.
		if((m_on.confirm != nullptr && m_on.confirm->is_open()) ||
		   (m_on.name_dialog != nullptr && m_on.name_dialog->is_open()))
		{
			// The list may have drawn this change already: the screen asks
			// again at every tick until Manage has caught up (live_pending).
			m_live_waited = true;
			return;
		}
		m_live_waited = false;

		// Whether the focus was in Manage, by the id the browser sent.
		const auto& focused    = facts.focused_id;
		const bool  focus_here = !focused.empty() && m_body->findById(focused) != nullptr;

		const auto user = m_deps.users.find_user_by_id(m_user_id);
		if(!user.has_value())
		{
			show_deleted();
			if(focus_here)
			{
				m_live_focus = "account-dialog-title";
				ui::focus_in_place_if_lost({m_live_focus});
			}
			return;
		}

		// The parts holding typing stay: Change role moved and not saved, and
		// the number typed, or focused (its next keystroke may be on its way).
		const bool keep_role   = m_role_picker != nullptr && m_role_picker->currentIndex() != m_role_drawn;
		const bool keep_number = m_number_edit != nullptr && (m_number_edit->text().toUTF8() != m_number_drawn ||
		                                                      (!focused.empty() && focused == m_number_edit->id()));
		// Nothing new: done, unless a part kept last time from an older
		// account can now be let go.
		if(print_of(*user) == m_drawn_print && (!m_held_stale || keep_role || keep_number))
		{
			return;
		}
		const bool focus_kept = focus_here && ((keep_role && m_role_row->findById(focused) != nullptr) ||
		                                       (keep_number && m_number_row->findById(focused) != nullptr));
		build_keeping(*user, keep_role, keep_number);

		if(!focus_here || focus_kept)
		{
			return;
		}
		// The same control drawn again, else the heading: never <body>.
		m_live_focus = m_body->findById(focused) != nullptr ? focused : std::string{"account-dialog-title"};
		ui::focus_in_place_if_lost({m_live_focus});
	}

	void account_manage::show_deleted()
	{
		// Nothing of the account stays: a claim link shown is a secret for an
		// account that no longer exists.
		clear_body();
		m_found = false;
		m_last_claim_path.clear();
		auto* const note = add_div(m_body, "account-manage-deleted");
		ui::add_paragraph(note, "This account was deleted.", "account-manage-deleted-text")
		  ->setId("account-manage-deleted");
		// A close request, answered by dialog.js, whose close the screen hears
		// as any other.
		auto* const close = ui::add_button(note, "Close", ui::button_kind::secondary, "account-manage-deleted-close",
		                                   ui::button_size::small);
		close->setAttributeValue("data-dialog-action", "request-close");
	}

	void account_manage::point_confirm_focus(Wt::WWidget* target)
	{
		// A press in the confirmation popup that rebuilt Manage: the popup
		// closes after it, and its focus goes where this press put it — the
		// new claim link, or the summary of a refusal — never back to an
		// opener the rebuild replaced.
		if(m_mode != account_mode::popup || m_on.confirm == nullptr || !m_on.confirm->is_open())
		{
			return;
		}
		if(target != nullptr)
		{
			m_on.confirm->return_focus_to(*target);
			return;
		}
		m_on.confirm->focus_after(m_status, nullptr);
	}

	std::string account_manage::grant_focus_id(const std::string& stem) const
	{
		// The switch a scripted visitor pressed, else the button.
		const auto id        = std::to_string(m_user_id);
		auto       switch_id = stem + "switch-" + id;
		return m_body->findById(switch_id) != nullptr ? switch_id : stem + id;
	}

	bool account_manage::refresh(const std::string& focus_id)
	{
		if(!build())
		{
			return false;
		}
		if(m_on.changed)
		{
			m_on.changed();
		}
		Wt::WWidget* target = nullptr;
		if(!focus_id.empty())
		{
			target = m_body->findById(focus_id);
			if(target != nullptr)
			{
				// Not setFocus: the rebuild removed the pressed control, and
				// Wt.js's own focus jump would follow a late setFocus.
				ui::focus_in_place({focus_id});
				if(focus_id.find("switch-") == std::string::npos)
				{
					// Not a pressed switch (which is where the eye is): the
					// new claim link, the role select, the number. The focus
					// above does not scroll, so bring it into view.
					Wt::WApplication::instance()->doJavaScript(
					  "(function(){var e=document.getElementById(" + Wt::WWebWidget::jsStringLiteral(focus_id) +
					  ");if(e&&e.scrollIntoView){e.scrollIntoView({block:'nearest'});}})();");
				}
			}
		}
		point_confirm_focus(target);
		return true;
	}

	void account_manage::refuse_grant(const std::string& sentence, const std::string& stem)
	{
		// Nothing after a false: a popup's body is destroyed by the account
		// vanishing.
		if(!refresh())
		{
			return;
		}
		const auto switch_id = stem + "switch-" + std::to_string(m_user_id);
		if(m_body->findById(switch_id) != nullptr)
		{
			// report() would take the focus for the summary on a later timer.
			m_status.alert(sentence);
			ui::focus_in_place({switch_id});
			return;
		}
		m_status.report(sentence);
	}

	void account_manage::account_vanished()
	{
		m_found = false;
		m_last_claim_path.clear();
		if(m_mode == account_mode::popup && m_on.gone)
		{
			// A copy: the screen clears the popup, which destroys this
			// widget and the hooks with it while the call is running.
			const auto gone = m_on.gone;
			gone();
			return;
		}
		clear_body();
		m_status.report(account_gone);
		if(m_heading != nullptr)
		{
			ui::set_plain_text(m_heading, "Account");
		}
		add_back_link(m_body, "account-manage-back");
	}

	// ── Create ────────────────────────────────────────────────────────────

	account_create::account_create(account_deps deps, account_mode mode, std::function<void()> created,
	                               std::function<void(long long)> manage):
	  m_deps{std::move(deps)}, m_mode{mode}, m_created{std::move(created)}, m_manage{std::move(manage)}
	{
		setStyleClass("account-create");
		if(m_mode == account_mode::page)
		{
			ui::add_heading(this, "h2", "Create account");
		}
		auto* const status = add_div(this, "account-create-status");
		status->setId("account-create-status");
		m_status.attach(status, "account-create-summary");
		m_body = add_div(this, "account-create-body");
		build();
	}

	void account_create::build()
	{
		m_body->clear();
		if(m_made.has_value())
		{
			build_result();
		}
		else
		{
			build_form();
		}
		if(m_mode == account_mode::page)
		{
			add_back_link(m_body, "account-create-back");
		}
	}

	void account_create::build_result()
	{
		auto* const made = add_div(m_body, "account-created");
		auto* const text = made->addNew<Wt::WText>();
		ui::set_plain_text(text, "Created " + m_made->username + " (" + m_made->display_name + "), " +
		                           std::string{auth::role_label(m_made->role)} + ".");
		text->setId("account-created");

		if(!m_last_claim_path.empty())
		{
			add_claim_link(m_body, m_deps.site_url + m_last_claim_path);
		}

		// What next: links after a result, aligned left with room between.
		auto* const actions = ui::add_form_actions(m_body, {}, ui::actions_align::start);
		actions->setId("account-created-actions");
		auto* const another =
		  ui::add_button(actions, "Create another account", ui::button_kind::secondary, "account-create-another");
		another->clicked().connect([this] {
			// Nothing of the last account stays: its link is a token.
			m_made.reset();
			m_last_claim_path.clear();
			m_status.clear();
			build();
			ui::focus_in_place({"new-user-username"});
		});

		const auto id = m_made->id;
		if(m_mode == account_mode::page)
		{
			auto* const link = actions->addNew<Wt::WAnchor>(ui::page_link(account_path(id)));
			ui::set_plain_text(link, "Manage this account");
			link->setId("account-created-manage");
			ui::style_as_button(link, ui::button_kind::secondary);
		}
		else
		{
			auto* const manage =
			  ui::add_button(actions, "Manage this account", ui::button_kind::secondary, "account-created-manage");
			manage->clicked().connect([this, id] {
				if(m_manage)
				{
					m_manage(id);
				}
			});
		}
	}

	void account_create::build_form()
	{
		auto* const form = add_div(m_body, "members-form create-user-form");

		m_username = add_form_field(form, "new-user-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
		m_display_name =
		  add_form_field(form, "new-user-display-name", "Display name", std::make_unique<Wt::WLineEdit>(), false);

		auto picker = std::make_unique<Wt::WComboBox>();
		// Driven off all_roles, so a sixth role cannot become un-assignable
		// through the only UI that assigns roles.
		for(const auto r: auth::all_roles)
		{
			picker->addItem(std::string{auth::role_label(r)});
		}
		m_role = add_form_field(form, "new-user-role", "Role", std::move(picker), true);

		auto* const submit =
		  ui::add_button(ui::add_form_actions(form), "Create account", ui::button_kind::primary, "new-user-submit");
		submit->addStyleClass("create-user-submit");
		submit->clicked().connect(this, &account_create::submit);
		// Enter in either text field is the same press as Create account, so
		// a refusal behaves the same. Without JavaScript the page's form posts
		// as it always has.
		m_username.control->enterPressed().connect(this, &account_create::submit);
		m_display_name.control->enterPressed().connect(this, &account_create::submit);
	}

	void account_create::submit()
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		clear_field_error(m_username);
		clear_field_error(m_display_name);

		const auto typed = m_username.control->valueText().toUTF8();
		// The display name is optional here, as it always was: left blank,
		// the account is named after its username, as --create-admin names
		// one. Either way create_user applies the name rules.
		const auto typed_name = m_display_name.control->valueText().toUTF8();
		const auto name       = text::is_blank(typed_name) ? typed : typed_name;
		const auto index      = dynamic_cast<Wt::WComboBox*>(m_role.control)->currentIndex();
		const auto chosen     = role_at(index);

		const auto created = m_deps.users.create_user(typed, name, chosen, auth::actor::user(m_deps.session.user_id));

		if(!created.has_value())
		{
			// The form is only ever shown with no result, so no earlier link
			// is on the page; only the remembered path needs forgetting.
			m_last_claim_path.clear();
			switch(created.error())
			{
			case auth::create_error::username_taken:
				set_field_error(m_username, "That username is already taken.");
				m_status.report("That username is already taken. Please choose another.");
				break;
			case auth::create_error::invalid_username:
				set_field_error(m_username, "Use lowercase letters, digits, and . - _ only.");
				m_status.report("A username may contain lowercase letters, digits, and the characters "
				                ". - _ only, and must be at most 64 characters.");
				break;
			case auth::create_error::not_permitted:
				// Two causes, one message, exactly as for change_role: the
				// actor no longer holds manage_users, or the chosen role
				// carries a capability they do not hold.
				m_status.report("You cannot create that account.");
				break;
			case auth::create_error::invalid_display_name:
			case auth::create_error::display_name_taken:
			{
				// A name left blank was the username: the refusal is about
				// what the coach never typed, so it says where it came from.
				// On the Display name field either way, where a name fixes it.
				const auto sentence =
				  text::is_blank(typed_name)
				    ? "The display name was left blank, so the username was used: " + created.error().sentence
				    : created.error().sentence;
				set_field_error(m_display_name, sentence);
				m_status.report(sentence);
				break;
			}
			case auth::create_error::none:
				break;
			}
			return;
		}

		// The raw token exists only in this response: the database holds its
		// hash. Showing it is not a convenience — it is the only chance
		// anyone has to read it.
		m_last_claim_path = std::string{paths::claim_prefix} + created->claim_token;
		{
			// The name as stored (create_user normalized it), the role as chosen.
			const auto stored = m_deps.users.find_user_by_id(created->user_id);
			m_made            = made_account{created->user_id, typed, stored ? stored->display_name : name, chosen};
		}
		// announce() hides the summary, so a validation error from an earlier
		// failed attempt never lingers beside a brand-new claim link.
		m_status.announce("Account created for '" + typed + "'. Copy the claim link below — it is shown once.");
		build();
		if(auto* const link = m_body->findById("claim-link"))
		{
			link->setFocus();
		}
		if(m_created)
		{
			m_created();
		}
	}
} // namespace admin
