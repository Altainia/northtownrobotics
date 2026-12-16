#include "accounts_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/Core/observing_ptr.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <charconv>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#include "admin/account_manage.hpp"
#include "admin/accounts_diff.hpp"
#include "admin/revocation.hpp"
#include "admin/admin_shell.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/team_clock.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/focus.hpp"
#include "widgets/icons.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/scroll_region.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view role_segment = "/role/";
		constexpr std::string_view find_segment = "/find/";

		// Trimmed. Every other character is kept: ui::bookmark_url encodes a
		// '#' that bookmarkUrl would leave as the start of a fragment, and
		// resources/js/history_path.js the '?', '#' and '\\' Wt's history push
		// would leave in the address bar.
		std::string clean_query(std::string_view query)
		{
			return std::string{text::trim(query)};
		}

		bool contains_folded(std::string_view haystack, std::string_view needle)
		{
			return text::to_lower(haystack).find(text::to_lower(needle)) != std::string::npos;
		}

		std::optional<long long> parse_id(std::string_view text)
		{
			if(text.empty() || text.front() < '0' || text.front() > '9')
			{
				return std::nullopt;
			}
			long long  value  = 0;
			const auto end    = text.data() + text.size();
			const auto result = std::from_chars(text.data(), end, value);
			if(result.ec != std::errc{} || result.ptr != end)
			{
				return std::nullopt;
			}
			return value;
		}

		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const std::string& tag, const std::string& style)
		{
			auto* const element = parent->addNew<Wt::WContainerWidget>();
			element->setHtmlTagName(tag);
			if(!style.empty())
			{
				element->setStyleClass(style);
			}
			return element;
		}

		account_deps deps_from(const render_context& ctx)
		{
			return account_deps{
			  .users         = ctx.users,
			  .session       = ctx.session,
			  .site_url      = ctx.site_url,
			  .attendance    = ctx.attendance,
			  .formats       = ctx.formats,
			  .zone          = attendance::team_zone().value_or(nullptr),
			  .on_signed_out = ctx.on_signed_out,
			  .google_on     = ctx.google != nullptr,
			};
		}

		// To a list path: a redirect without JavaScript, so the address bar
		// (and a bookmark of it) names the filter the table now shows.
		void go_to(const std::string& path)
		{
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(path, true);
				return;
			}
			// Absolute: bookmarkUrl is relative to this page.
			app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(path)));
		}

		// The roles with a chip: All, Students, Coaches, Admins always, and
		// any other role only while someone holds it (or it is the filter in
		// force, so the current state is never invisible).
		std::vector<auth::role> chip_roles(const std::vector<auth::user_entry>& users, const account_filter& filter)
		{
			std::vector<auth::role> out{auth::role::student, auth::role::coach, auth::role::admin};
			for(const auto r: auth::all_roles)
			{
				if(std::ranges::contains(out, r))
				{
					continue;
				}
				const bool held = std::ranges::any_of(users, [r](const auth::user_entry& u) { return u.user_role == r; });
				if(held || filter.role == r)
				{
					out.push_back(r);
				}
			}
			return out;
		}

		// How long an updated row keeps its tint (live_update).
		constexpr std::chrono::milliseconds tint_lasts{2000};

		// What a row draws besides its name, read once per drawing: its
		// number, its attendance grant and Set up, and all of it with the name,
		// username and role as one string (accounts_diff.hpp).
		struct row_facts
		{
			std::string number;
			std::string attendance;
			std::string set_up;
			std::string print;
		};

		// The table, its search, its role chips and the one popup. It updates
		// in place on a tick (ui::live_screen; spec
		// 2026-12-15-dynamic-updates-design.md, "Accounts, updating in place").
		class accounts_view: public admin_shell, public ui::live_screen
		{
		public:
			accounts_view(const render_context& ctx, account_filter filter):
			  admin_shell{screen::accounts, "Accounts", access_of(ctx.session)},
			  m_deps{deps_from(ctx)},
			  m_filter{std::move(filter)}
			{
				setStyleClass("admin accounts");

				// With JavaScript a button that opens the popup; without, a
				// link to the same form as a page. Never both.
				heading_actions()
				  ->addNew<ui::scripted_slot>(
				    [this](Wt::WContainerWidget* slot) {
					    auto* const create =
					      ui::add_button(slot, "+ Create account", ui::button_kind::primary, "accounts-create");
					    create->clicked().connect([this] { open_create(); });
				    },
				    [](Wt::WContainerWidget* slot) {
					    auto* const create =
					      slot->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::accounts_path} + "/new"));
					    ui::set_plain_text(create, "+ Create account");
					    create->setId("accounts-create");
					    ui::style_as_button(create, ui::button_kind::primary);
				    })
				  ->setStyleClass("accounts-create-slot");

				attach_status("accounts-summary");

				build_toolbar();

				// Says "No accounts match." when nothing does: polite, so a
				// screen reader hears it after the keystroke that caused it.
				m_matches = ui::add_paragraph(body(), "", "accounts-matches");
				m_matches->setId("accounts-matches");
				m_matches->setAttributeValue("role", "status");
				m_matches->setAttributeValue("aria-live", "polite");

				m_rows_host = body()->addNew<Wt::WContainerWidget>();
				m_rows_host->setId("accounts-table-host");

				// The screen's one popup, built once with it: a <dialog> is not
				// a tag Wt can create in an Ajax update. Refilled for Manage
				// and for Create.
				m_dialog = body()->addNew<ui::modal_dialog>("account-dialog", "Manage account");
				// However it closes — Close, Escape, an outside click, Discard,
				// or a server close() after a delete — nothing of the last use
				// stays in the closed <dialog>'s markup. A claim link minted in
				// Manage, or shown after Create, is a full account-takeover
				// secret, and this screen is used on a shared shop laptop.
				// closed() fires once per open and only on a real close (Keep
				// editing never closes), every focus target lies outside the
				// content, and a stale report for an earlier open is ignored by
				// the dialog itself, so this cannot empty a popup now showing.
				m_dialog->closed().connect([this] {
					// Nothing may be left over Manage once it has gone: the
					// name popup's form acts on the Manage being emptied here.
					m_name_dialog->close();
					m_dialog->content()->clear();
				});
				// Manage's confirmations (a new claim link, a deletion), asked
				// over it. Built here for the same reason as the popup: Manage's
				// body is made in an Ajax update, where a <dialog> cannot be.
				m_confirm = body()->addNew<ui::confirm_popup>("account-confirm");
				// Manage's display-name form, stacked over it, for the same
				// reason. Manage fills it and empties it on every close.
				m_name_dialog = body()->addNew<ui::modal_dialog>("account-name-dialog", "Change name");

				reload();
				rebuild_rows();

				// The screen a tick updates while it is shown.
				if(ctx.show_live)
				{
					ctx.show_live(this);
				}
			}

			void live_update() override;
			// The rows, when the accounts revision moved: live_update's list half.
			void live_rows();

			const std::string& live_focus_target() const { return m_live_focus; }

		private:
			void build_toolbar()
			{
				auto* const bar = add_tag(body(), "div", "accounts-toolbar");

				auto* const find  = add_tag(bar, "div", "accounts-search");
				auto* const label = find->addNew<Wt::WLabel>();
				ui::set_plain_text(label, "Find a person");
				label->setStyleClass("visually-hidden");
				m_search = find->addNew<Wt::WLineEdit>(Wt::WString::fromUTF8(m_filter.query));
				m_search->setId("accounts-search");
				m_search->setAttributeValue("type", "search");
				m_search->setAttributeValue("autocomplete", "off");
				m_search->setPlaceholderText("Find a person…");
				label->setBuddy(m_search);
				// With JavaScript the table filters as you type, in place: not
				// a change of context, and nothing to submit.
				m_search->textInput().connect(this, [this] { query_typed(); });
				// ...and the address follows on Enter and when the field loses
				// focus, so a bookmark, a reload or a copied URL keeps the
				// search. Not on every keystroke: Wt has no history replace,
				// so each write is a history entry, and one per letter would
				// bury the page before it under Back presses.
				m_search->enterPressed().connect(this, [this] { write_address(); });
				m_search->blurred().connect(this, [this] { write_address(); });

				// Without JavaScript, a submit that goes to the filter's own
				// address. Nothing for a scripted visitor: typing already
				// filtered.
				find
				  ->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
				                              [this](Wt::WContainerWidget* slot) {
					                              auto* const go = ui::add_button(slot, "Search", ui::button_kind::secondary,
					                                                              "accounts-search-submit");
					                              go->clicked().connect([this] { search_submitted(); });
				                              })
				  ->setStyleClass("accounts-search-slot");

				m_chips = add_tag(bar, "div", "accounts-chips-group");
				m_chips->setAttributeValue("role", "group");
				m_chips->setAttributeValue("aria-label", "Show");
			}

			// The revision first: a write landing during the read is drawn by
			// the next tick rather than missed.
			void reload()
			{
				m_loaded_revision = m_deps.users.accounts_revision();
				m_all             = m_deps.users.list_users(auth::actor::user(m_deps.session.user_id));
			}

			row_facts facts_of(const auth::user_entry& user) const
			{
				row_facts facts;
				// Only a student holds an attendance number.
				facts.number = "—";
				if(user.user_role == auth::role::student && m_deps.attendance != nullptr)
				{
					facts.number = m_deps.attendance->number_of(user.id).value_or("—");
				}
				// Only a coach or admin may hold the editing grant.
				facts.attendance   = auth::may_hold_attendance_grant(user.user_role)
				                       ? (user.attendance_editor ? "Can correct" : "View only")
				                       : "—";
				facts.set_up       = set_up_text(m_deps.users, user, m_deps.formats, m_deps.zone);
				constexpr char sep = '\x1f';
				facts.print        = account_name(user) + sep + user.username + sep +
				              std::string{auth::to_string(user.user_role)} + sep + facts.number + sep + facts.attendance +
				              sep + facts.set_up;
				return facts;
			}

			// The accounts the filter shows, in the list's order, with what each
			// row draws.
			std::vector<std::pair<const auth::user_entry*, row_facts>> shown_rows() const
			{
				std::vector<std::pair<const auth::user_entry*, row_facts>> shown;
				for(const auto& user: m_all)
				{
					if(account_matches(user, m_filter))
					{
						shown.emplace_back(&user, facts_of(user));
					}
				}
				return shown;
			}

			static std::vector<drawn_account_row> drawn_of(
			  const std::vector<std::pair<const auth::user_entry*, row_facts>>& shown)
			{
				std::vector<drawn_account_row> out;
				for(const auto& [user, facts]: shown)
				{
					out.push_back({.id = user->id, .fingerprint = facts.print});
				}
				return out;
			}

			// The chips' words (their counts), to redraw them only when they moved.
			std::string chips_print() const
			{
				std::string out;
				for(const auto r: chip_roles(m_all, m_filter))
				{
					out += std::string{auth::to_string(r)} + ":" +
					       std::to_string(
					         std::ranges::count_if(m_all, [r](const auth::user_entry& u) { return u.user_role == r; })) +
					       " ";
				}
				return out + std::to_string(m_all.size());
			}

			// Links, not toggle buttons: each is an address (a bookmark, a
			// new tab, no JavaScript needed), carrying the search as typed.
			void rebuild_chips()
			{
				m_chips_print = chips_print();
				m_chips->clear();
				auto* const list = add_tag(m_chips, "ul", "accounts-chips");

				const auto chip = [&](std::optional<auth::role> r, const std::string& label, std::size_t count) {
					auto* const item = add_tag(list, "li", "");
					const auto  path = accounts_list_path({r, m_filter.query});
					auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(path));
					link->setId(r.has_value() ? "accounts-chip-" + std::string{auth::to_string(*r)}
					                          : std::string{"accounts-chip-all"});
					// A plain click narrows the table in place, keeping the
					// page where it is; a page load would put it at the top.
					ui::in_session(link, path);
					ui::add_text(link, label + " ");
					ui::add_text(link, std::to_string(count), "accounts-chip-count");
					ui::style_as_filter_chip(link, r == m_filter.role);
					if(r == m_filter.role)
					{
						link->setAttributeValue("aria-current", "page");
					}
				};

				chip(std::nullopt, "All", m_all.size());
				for(const auto r: chip_roles(m_all, m_filter))
				{
					const auto count = static_cast<std::size_t>(
					  std::ranges::count_if(m_all, [r](const auth::user_entry& u) { return u.user_role == r; }));
					chip(r, role_plural(r), count);
				}
			}

			void rebuild_rows()
			{
				rebuild_chips();
				m_rows_host->clear();
				m_rows = nullptr;
				m_row_widgets.clear();
				m_manage_buttons.clear();
				m_tinted.clear();

				const auto shown = shown_rows();
				m_drawn          = drawn_of(shown);
				m_drawn_revision = m_loaded_revision;

				if(shown.empty())
				{
					ui::set_plain_text(m_matches, "No accounts match.");
					return;
				}
				ui::set_plain_text(m_matches, "");

				// Scrolls sideways inside its own region on a phone, never the
				// page; focusable and named by the table's caption.
				Wt::WContainerWidget* header = nullptr;
				Wt::WContainerWidget* region = nullptr;
				auto* const           rows =
				  ui::add_scrolling_table(m_rows_host, "Accounts", &header, "admin-table accounts-table", {}, &region);
				// A caption with an id of ours: where the focus goes when a tick
				// takes away the row that held it.
				auto* const caption = dynamic_cast<Wt::WContainerWidget*>(rows->parent())->widget(0);
				caption->setId("accounts-caption");
				region->setAttributeValue("aria-labelledby", caption->id());
				ui::add_header_cell(header, "Name");
				ui::add_header_cell(header, "Role");
				ui::add_header_cell(header, "Attendance no.");
				ui::add_header_cell(header, "Attendance");
				// "Set up" rather than "Signed in": what it reports is whether
				// the claim link has been used, not whether anyone is signed in.
				auto* const set_up = add_tag(header, "th", "");
				set_up->setAttributeValue("scope", "col");
				// Named by its words alone: the help button's own name ("About
				// Set up") is inside the cell and would otherwise be read into it.
				ui::add_text(set_up, "Set up")->setId("accounts-set-up-name");
				set_up->setAttributeValue("aria-labelledby", "accounts-set-up-name");
				ui::add_help_button(set_up, "accounts-set-up", "Set up",
				                    "Whether this person has used their claim link to choose a password.");
				ui::add_header_cell(header, "Actions")->setStyleClass("visually-hidden");

				m_rows = rows;
				for(const auto& [user, facts]: shown)
				{
					add_row(rows, *user, facts);
				}
			}

			// At `index` in the table, or last.
			void add_row(Wt::WContainerWidget* rows, const auth::user_entry& user, const row_facts& facts,
			             int index = -1)
			{
				const auto id  = std::to_string(user.id);
				auto*      row = ui::add_row(rows);
				if(index >= 0 && index < rows->count() - 1)
				{
					// Built last, moved before it is ever drawn.
					auto moved = rows->removeWidget(row);
					row        = dynamic_cast<Wt::WContainerWidget*>(rows->insertWidget(index, std::move(moved)));
				}
				m_row_widgets[user.id] = row;
				row->setId("account-row-" + id);
				row->setStyleClass("account-row");

				auto* const name = add_tag(row, "th", "account-name-cell");
				name->setAttributeValue("scope", "row");
				ui::add_block(name, account_name(user), "account-name");
				ui::add_block(name, user.username, "account-username");

				auto* const role_cell = ui::add_data_cell(row);
				ui::add_text(role_cell, auth::role_label(user.user_role),
				             "role-badge role-badge-" + std::string{auth::to_string(user.user_role)});

				ui::add_cell(row, facts.number, "account-number");
				ui::add_cell(row, facts.attendance, "account-attendance");
				ui::add_cell(row, facts.set_up, "account-set-up");

				// Not "account-actions": that is My account's row of buttons
				// (_members.scss, display: flex), and a <td> taking it stops
				// being a table cell, so it ended short of its row.
				auto* const actions   = ui::add_data_cell(row, "account-manage-cell");
				const auto  button_id = "manage-" + id;
				// Its name says whose account: a column of identical "Manage"
				// is useless to anyone moving by control. Starts with the
				// visible word, so a voice user saying it is understood.
				const auto name_label = Wt::WString::fromUTF8("Manage " + account_name(user));
				const auto target     = user.id;
				actions
				  ->addNew<ui::scripted_slot>(
				    [this, target, button_id, name_label](Wt::WContainerWidget* slot) {
					    auto* const manage = ui::add_button(slot, "Manage", ui::button_kind::secondary, button_id);
					    manage->addStyleClass("account-manage-button");
					    manage->setAttributeValue("aria-label", name_label);
					    manage->clicked().connect([this, target] { open_manage(target); });
					    m_manage_buttons[target] = manage;
				    },
				    [target, button_id, name_label](Wt::WContainerWidget* slot) {
					    auto* const manage = slot->addNew<Wt::WAnchor>(
					      ui::page_link(std::string{paths::accounts_path} + "/" + std::to_string(target)));
					    ui::set_plain_text(manage, "Manage");
					    manage->setId(button_id);
					    ui::style_as_button(manage, ui::button_kind::secondary);
					    manage->addStyleClass("account-manage-button");
					    manage->setAttributeValue("aria-label", name_label);
				    })
				  ->setStyleClass("account-manage-slot");
			}

			// Where focus goes when the popup closes: the account's own
			// Manage button, rebuilt with the table, or the search when the
			// row has gone.
			void point_focus_back()
			{
				const auto found = m_manage_buttons.find(m_open_id);
				if(found != m_manage_buttons.end())
				{
					m_dialog->return_focus_to(*found->second);
				}
				else
				{
					m_dialog->return_focus_to(*m_search);
				}
			}

			void refresh_table()
			{
				reload();
				rebuild_rows();
			}

			void open_manage(long long id)
			{
				// The sign-in first, as every press that sends server data:
				// signed out, the tab is already on /members and nothing below
				// may run.
				if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
				{
					return;
				}
				status().clear();
				if(!m_deps.users.find_user_by_id(id).has_value())
				{
					refresh_table();
					report(account_gone);
					return;
				}

				m_open_id           = id;
				auto* const content = m_dialog->content();
				content->clear();
				// One new div, so everything below it is written as HTML.
				auto* const holder = content->addNew<Wt::WContainerWidget>();

				account_manage::hooks on;
				on.changed = [this] {
					refresh_table();
					point_focus_back();
					m_dialog->mark_clean();
				};
				on.gone = [this] {
					refresh_table();
					// A press in the confirmation found it gone: that popup
					// closes after this one, and its opener is gone with Manage.
					if(m_confirm->is_open())
					{
						m_confirm->return_focus_to(*status().summary());
					}
					// Or the name popup found it gone: that popup is closing
					// (this runs inside its close), and its Change… goes with
					// Manage. Harmless otherwise: open() forgets it.
					m_name_dialog->return_focus_to(*status().summary());
					m_dialog->return_focus_to(*status().summary());
					// close() empties the content (closed(), above).
					m_dialog->close();
					report(account_gone);
				};
				on.deleted = [this](const std::string& message) {
					refresh_table();
					// The confirmation closes after Manage, so its focus is the
					// one that lands: the search, as Manage's would.
					if(m_confirm->is_open())
					{
						m_confirm->return_focus_to(*m_search);
					}
					m_dialog->return_focus_to(*m_search);
					// close() empties the content (closed(), above), so nothing
					// of the deleted account stays in the closed popup.
					m_dialog->close();
					announce(message);
				};
				on.retitle     = [this](const std::string& title) { m_dialog->set_title(title); };
				on.confirm     = m_confirm;
				on.name_dialog = m_name_dialog;

				m_manage = holder->addNew<account_manage>(m_deps, id, account_mode::popup, std::move(on));
				m_dialog->open();
			}

			void open_create()
			{
				status().clear();
				m_open_id           = 0;
				auto* const content = m_dialog->content();
				content->clear();
				auto* const holder = content->addNew<Wt::WContainerWidget>();
				holder->addNew<account_create>(
				  m_deps, account_mode::popup,
				  [this] {
					  refresh_table();
					  m_dialog->mark_clean();
				  },
				  [this](long long id) {
					  open_manage(id);
					  // The popup is already open, so the pressed button went with the
					  // result view and no showModal() puts the focus anywhere: Manage's
					  // heading takes it, in this response.
					  ui::focus_in_place({"account-dialog-title"});
				  });
				m_dialog->set_title("Create account");
				m_dialog->open();
				if(auto* const first = holder->findById("new-user-username"))
				{
					first->setFocus();
				}
			}

			void query_typed()
			{
				// The sign-in first, as every press that sends server data:
				// signed out, the tab is already on /members and nothing below
				// may run.
				if(refresh_actor(m_deps.users, m_deps.session, m_deps.on_signed_out) == actor_state::signed_out)
				{
					return;
				}
				m_filter.query = m_search->text().toUTF8();
				rebuild_rows();
			}

			// The filter in force into the address bar, without a change
			// signal: the table is already showing it.
			void write_address()
			{
				auto* const app  = Wt::WApplication::instance();
				const auto  path = accounts_list_path(m_filter);
				if(app->internalPath() != path)
				{
					app->setInternalPath(path, false);
				}
			}

			void search_submitted() { go_to(accounts_list_path({m_filter.role, m_search->text().toUTF8()})); }

			account_deps                  m_deps;
			account_filter                m_filter;
			std::vector<auth::user_entry> m_all;

			Wt::WLineEdit*        m_search{nullptr};
			Wt::WContainerWidget* m_chips{nullptr};
			Wt::WText*            m_matches{nullptr};
			Wt::WContainerWidget* m_rows_host{nullptr};

			ui::modal_dialog*                 m_dialog{nullptr};
			ui::confirm_popup*                m_confirm{nullptr};
			ui::modal_dialog*                 m_name_dialog{nullptr};
			std::map<long long, Wt::WWidget*> m_manage_buttons;
			long long                         m_open_id{0};
			// The Manage the popup shows now, followed only while it exists.
			Wt::Core::observing_ptr<account_manage> m_manage;

			// What the table drew, for live_update: the revision read before
			// the load it came from, its rows in order, the <tbody> (null with
			// no table), each row's <tr>, and the chips' counts.
			std::int64_t                               m_loaded_revision{0};
			std::int64_t                               m_drawn_revision{0};
			std::vector<drawn_account_row>             m_drawn;
			Wt::WContainerWidget*                      m_rows{nullptr};
			std::map<long long, Wt::WContainerWidget*> m_row_widgets;
			std::string                                m_chips_print;
			// The last update's tinted rows, and when they were tinted.
			std::vector<long long>                m_tinted;
			std::chrono::steady_clock::time_point m_tinted_at{};
			std::string                           m_live_focus;
		};

		void accounts_view::live_update()
		{
			m_live_focus.clear();
			// Once the last update's tint has had its two seconds (the browser
			// took it off), the server's copy of the class goes too, so no
			// later render of the row puts it back.
			if(!m_tinted.empty() && std::chrono::steady_clock::now() - m_tinted_at >= tint_lasts)
			{
				for(const auto id: m_tinted)
				{
					if(const auto row = m_row_widgets.find(id); row != m_row_widgets.end())
					{
						row->second->removeStyleClass("account-row-updated");
					}
				}
				m_tinted.clear();
			}
			const bool rows_new = m_deps.users.accounts_revision() != m_drawn_revision;
			if(rows_new)
			{
				live_rows();
			}

			// An open Manage draws its account as it is now (it holds its own
			// waits and its own focus rule), at every tick while it is behind
			// (it waited beneath a question, or holds a part drawn from an
			// older account), even when the list has nothing new. The Create
			// result is never redrawn: m_manage is set only by Manage.
			if(m_manage && m_dialog->is_open() && (rows_new || m_manage->live_pending()))
			{
				// Its row may have been drawn again: the popup's close goes to
				// the new Manage button by its id, never to <body>.
				point_focus_back();
				m_manage->live_update(current_live_facts());
				if(!m_manage->found())
				{
					// Its row has gone: the popup's close goes to the search.
					m_dialog->return_focus_to(*m_search);
				}
				if(!m_manage->live_focus_target().empty())
				{
					m_live_focus = m_manage->live_focus_target();
				}
			}
		}

		void accounts_view::live_rows()
		{
			const auto& focused = current_live_facts().focused_id;
			// The row whose Manage button held the focus, if one did.
			std::optional<long long> focused_row;
			for(const auto& [id, button]: m_manage_buttons)
			{
				if(!focused.empty() && button->id() == focused)
				{
					focused_row = id;
				}
			}

			reload();
			const auto shown   = shown_rows();
			const auto after   = drawn_of(shown);
			const auto changes = diff_accounts(m_drawn, after);

			if(chips_print() != m_chips_print)
			{
				rebuild_chips();
				// A chip rebuilt under the focus keeps it: the same id.
				if(focused.starts_with("accounts-chip-"))
				{
					ui::focus_in_place_if_lost({focused});
				}
			}

			std::vector<long long> tint;
			if(m_rows == nullptr || shown.empty())
			{
				// The table appears, or goes: drawn whole, every row it now
				// holds that it did not tinted.
				std::vector<long long> before_ids;
				for(const auto& row: m_drawn)
				{
					before_ids.push_back(row.id);
				}
				rebuild_rows();
				for(const auto& row: m_drawn)
				{
					if(!std::ranges::contains(before_ids, row.id) || std::ranges::contains(changes.changed, row.id))
					{
						tint.push_back(row.id);
					}
				}
			}
			else
			{
				// Gone, or drawn again elsewhere: out first.
				for(const auto ids: {&changes.removed, &changes.changed})
				{
					for(const auto id: *ids)
					{
						if(const auto row = m_row_widgets.find(id); row != m_row_widgets.end())
						{
							m_rows->removeWidget(row->second);
							m_row_widgets.erase(row);
						}
						m_manage_buttons.erase(id);
						std::erase(m_tinted, id);
					}
				}
				// New and changed rows at their places, top first, so every
				// row above each is already where it belongs.
				for(std::size_t i = 0; i < shown.size(); ++i)
				{
					const auto id = shown[i].first->id;
					if(std::ranges::contains(changes.added, id) || std::ranges::contains(changes.changed, id))
					{
						add_row(m_rows, *shown[i].first, shown[i].second, static_cast<int>(i));
						tint.push_back(id);
					}
				}
				m_drawn          = after;
				m_drawn_revision = m_loaded_revision;
			}

			// The tint: a static class for about two seconds, taken off by the
			// browser itself, never by a later tick.
			if(!tint.empty())
			{
				m_tinted_at = std::chrono::steady_clock::now();
				std::string ids;
				for(const auto id: tint)
				{
					auto* const row = m_row_widgets.at(id);
					row->addStyleClass("account-row-updated");
					m_tinted.push_back(id);
					ids += (ids.empty() ? "" : ",") + Wt::WWebWidget::jsStringLiteral(row->id());
				}
				Wt::WApplication::instance()->doJavaScript("setTimeout(function(){[" + ids +
				                                           "].forEach(function(i){var e=document.getElementById(i);"
				                                           "if(e){e.classList.remove('account-row-updated');}});}," +
				                                           std::to_string(tint_lasts.count()) + ");");
			}

			// The focused row's Manage button follows its row; a row gone
			// sends the focus to the table's caption, or the page's heading
			// when no table is left. Only while the focus is still lost.
			if(focused_row.has_value())
			{
				if(m_manage_buttons.contains(*focused_row))
				{
					if(std::ranges::contains(tint, *focused_row))
					{
						m_live_focus = focused;
						ui::focus_in_place_if_lost({m_live_focus});
					}
				}
				else if(m_rows != nullptr)
				{
					m_live_focus = "accounts-caption";
					ui::focus_in_place_if_lost({m_live_focus});
				}
				else
				{
					m_live_focus = "main-content";
					ui::focus_heading_in_place_if_lost(m_live_focus);
				}
			}
		}
	} // namespace

	std::string accounts_list_path(const account_filter& filter)
	{
		std::string path{paths::accounts_path};
		if(filter.role.has_value())
		{
			path += role_segment;
			path += auth::to_string(*filter.role);
		}
		if(const auto query = clean_query(filter.query); !query.empty())
		{
			path += find_segment;
			path += query;
		}
		return path;
	}

	std::optional<account_filter> parse_account_filter(std::string_view rest)
	{
		account_filter filter;
		if(rest.empty())
		{
			return filter;
		}
		if(rest.starts_with(role_segment))
		{
			rest.remove_prefix(role_segment.size());
			const auto slash = rest.find('/');
			const auto role  = auth::role_from_string(rest.substr(0, slash));
			if(!role.has_value())
			{
				return std::nullopt;
			}
			filter.role = role;
			rest        = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash);
			if(rest.empty())
			{
				return filter;
			}
		}
		if(rest.starts_with(find_segment))
		{
			rest.remove_prefix(find_segment.size());
			// One spelling: a query accounts_list_path would have written
			// differently (blank, padded, with a '#') is no address of ours.
			const auto query = clean_query(rest);
			if(query.empty() || query != rest)
			{
				return std::nullopt;
			}
			filter.query = query;
			return filter;
		}
		return std::nullopt;
	}

	bool account_matches(const auth::user_entry& user, const account_filter& filter)
	{
		if(filter.role.has_value() && user.user_role != *filter.role)
		{
			return false;
		}
		const auto query = text::trim(filter.query);
		if(query.empty())
		{
			return true;
		}
		return contains_folded(user.display_name, query) || contains_folded(user.username, query);
	}

	std::string role_plural(auth::role r)
	{
		switch(r)
		{
		case auth::role::student:
			return "Students";
		case auth::role::parent:
			return "Parents";
		case auth::role::mentor:
			return "Mentors";
		case auth::role::coach:
			return "Coaches";
		case auth::role::admin:
			return "Admins";
		}
		return std::string{auth::role_label(r)};
	}

	std::unique_ptr<Wt::WWidget> make_accounts_screen(const std::string& path, const render_context& ctx)
	{
		if(!path.starts_with(paths::accounts_path))
		{
			return nullptr;
		}
		const std::string_view rest = std::string_view{path}.substr(paths::accounts_path.size());

		// Without JavaScript the popups are these pages; with it they work
		// as pages too (a bookmark, a new tab).
		if(rest == "/new")
		{
			auto shell = std::make_unique<admin_shell>(screen::accounts, "Accounts", access_of(ctx.session));
			shell->body()->addNew<account_create>(deps_from(ctx), account_mode::page);
			return shell;
		}

		if(rest.size() > 1 && rest.front() == '/' && rest[1] >= '0' && rest[1] <= '9')
		{
			const auto after = rest.substr(1);
			const auto slash = after.find('/');
			const auto id    = parse_id(after.substr(0, slash));
			const auto tail  = slash == std::string_view::npos ? std::string_view{} : after.substr(slash);
			if(!id.has_value() || (!tail.empty() && tail != "/delete" && tail != "/claim-link" && tail != "/name"))
			{
				return nullptr;
			}
			auto        shell  = std::make_unique<admin_shell>(screen::accounts, "Accounts", access_of(ctx.session));
			auto* const manage = shell->body()->addNew<account_manage>(deps_from(ctx), *id, account_mode::page);
			if(tail == "/delete" && manage->found())
			{
				manage->show_delete_confirm();
			}
			if(tail == "/claim-link" && manage->found())
			{
				manage->show_claim_confirm();
			}
			if(tail == "/name" && manage->found())
			{
				manage->show_name_form();
			}
			return shell;
		}

		const auto filter = parse_account_filter(rest);
		if(!filter.has_value())
		{
			return nullptr;
		}
		return std::make_unique<accounts_view>(ctx, *filter);
	}

	std::string accounts_live_focus_target(Wt::WWidget& screen)
	{
		const auto* const view = dynamic_cast<const accounts_view*>(&screen);
		return view == nullptr ? std::string{} : view->live_focus_target();
	}
} // namespace admin
