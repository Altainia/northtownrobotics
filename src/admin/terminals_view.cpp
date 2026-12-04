#include "admin/terminals_view.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

#include "admin/admin_shell.hpp"
#include "admin/revocation.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_field.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/scroll_region.hpp"

namespace admin
{
	namespace
	{
		using ui::add_cell;
		using ui::add_data_cell;
		using ui::add_heading;
		using ui::add_paragraph;
		using ui::add_row;
		using ui::add_table;
		using ui::set_plain_text;

		// The terminals screen lists this many refusals. A terminal whose
		// clock is wrong can refuse a weekend's worth; the newest are the
		// ones worth reading, and the count says how many more there are.
		constexpr std::size_t shown_refusals = 100;

		// A terminal's name is a label an admin types ("Front door").
		constexpr int max_terminal_name = 80;

		// "November 20, 2026, 12:00 pm", in the team's zone and the reader's
		// order and clock; in UTC, and saying so, when the zone is not
		// configured.
		std::string when(attendance::sys_seconds at, std::optional<const attendance::time_zone*> zone,
		                 const display::date_format& formats)
		{
			if(zone.has_value())
			{
				const auto local    = (*zone)->to_local(at);
				const auto midnight = std::chrono::floor<std::chrono::days>(local);
				return display::date_time(std::chrono::year_month_day{midnight}, local - midnight, formats);
			}
			const auto midnight = std::chrono::floor<std::chrono::days>(at);
			return display::date_time(std::chrono::year_month_day{midnight}, at - midnight, formats) + " UTC";
		}

		std::string reason_sentence(attendance::refusal_reason reason)
		{
			switch(reason)
			{
			case attendance::refusal_reason::unknown_number:
				return "Nobody held this number at that time.";
			case attendance::refusal_reason::before_terminal_registered:
				return "Typed before the terminal was registered: its clock is probably wrong.";
			case attendance::refusal_reason::in_future:
				return "More than 5 minutes ahead of the site's clock: the terminal's clock is probably fast.";
			case attendance::refusal_reason::malformed:
				return "The terminal sent something the site could not read.";
			}
			return "The terminal sent something the site could not read.";
		}

		class terminals_screen: public admin_shell
		{
		public:
			explicit terminals_screen(const render_context& ctx);

		private:
			void build();
			void build_terminals(const std::vector<attendance::terminal_entry>& terminals,
			                     std::optional<const attendance::time_zone*>    zone);
			void build_refusals(const std::map<long long, std::string>&     names,
			                    std::optional<const attendance::time_zone*> zone);
			void register_now();
			void revoke_now(long long id, const std::string& name);
			// "Revoke <name>?", asked in m_confirm with JavaScript and in the
			// terminal's row without (m_confirming), with the same ids.
			ui::confirmation revoke_question(long long id, const std::string& name);
			// Re-reads the actor and answers whether they are still an admin;
			// reports why not, after a rebuild, when they are not.
			bool still_admin(const std::string& what_did_not_happen);

			attendance::attendance_db& m_store;
			auth::user_db&             m_users;
			// The live session by reference, as attachment_review holds it:
			// refresh_actor writes through it before every press is honoured.
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			std::string           m_site_url;
			display::date_format  m_formats;

			// The key just registered, shown once and never again: build()
			// draws it, and the next press that rebuilds clears it.
			std::optional<attendance::registered_terminal> m_fresh;
			std::string                                    m_fresh_name;
			// The terminal whose Revoke is being asked in its row, without
			// JavaScript only.
			std::optional<long long>                       m_confirming;

			Wt::WContainerWidget* m_host{nullptr};
			// Revoke's question, outside m_host: a <dialog> is built on the
			// full render, never in an Ajax update.
			ui::confirm_popup*    m_confirm{nullptr};
			// "Terminals", rebuilt with m_host: where focus goes once a
			// revoke has redrawn the row its opener sat in.
			Wt::WWidget*          m_terminals_heading{nullptr};
			form_field            m_name;
		};

		terminals_screen::terminals_screen(const render_context& ctx):
		  admin_shell{screen::terminals, "Attendance terminals"},
		  m_store{*ctx.attendance},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out},
		  m_site_url{ctx.site_url},
		  m_formats{ctx.formats}
		{
			// Outside m_host, which build() clears: what just happened must
			// survive the rebuild it caused.
			attach_status("terminals-summary");
			status().live()->setId("terminals-live");

			m_host    = body()->addNew<Wt::WContainerWidget>();
			m_confirm = body()->addNew<ui::confirm_popup>("terminal-confirm");
			build();
		}

		void terminals_screen::build()
		{
			m_host->clear();
			m_terminals_heading = nullptr;
			m_name = form_field{};

			const auto zone = attendance::team_zone();

			add_paragraph(m_host,
			              "The door terminal is the numpad by the door that students type their attendance number "
			              "into. It sends what was typed to " + m_site_url + std::string{paths::attendance_terminal_path} +
			                ", signed with a key it is given here. Register each terminal once, put its key on the "
			                "terminal, and revoke the key if the terminal is lost, replaced or given away. The "
			                "terminal's builders follow docs/attendance-terminal-protocol.md.",
			              "terminals-intro");

			if(!zone.has_value())
			{
				auto* const warning = add_paragraph(
				  m_host,
				  std::string{attendance::timezone_setting} +
				    " is not set to a time zone this server knows, so every terminal is turned away until it is "
				    "(it keeps what was typed and sends it later). Times below are in UTC.",
				  "delete-warning");
				warning->setId("terminals-no-zone");
			}

			if(m_fresh.has_value())
			{
				auto* const panel = m_host->addNew<Wt::WContainerWidget>();
				panel->setId("terminal-key-panel");
				panel->setStyleClass("terminal-key-panel");
				add_heading(panel, "h2", "The key for " + m_fresh_name);
				add_paragraph(panel,
				              "Put this key on the terminal now. It is shown only this once: the site keeps only a "
				              "fingerprint of it, and cannot show it again. If it is lost before it reaches the "
				              "terminal, register the terminal again and revoke this one.");
				auto* const key = panel->addNew<Wt::WText>();
				key->setHtmlTagName("code");
				key->setId("terminal-key");
				key->setStyleClass("terminal-key");
				key->setInline(false);
				set_plain_text(key, m_fresh->plaintext_key);
			}

			add_heading(m_host, "h2", "Register a terminal");
			auto* const form = m_host->addNew<Wt::WContainerWidget>();
			form->setStyleClass("terminal-register");
			auto edit = std::make_unique<Wt::WLineEdit>();
			edit->setMaxLength(max_terminal_name);
			edit->setAttributeValue("autocomplete", "off");
			// Not `required`: without JavaScript the whole page is one form,
			// and an empty required field would stop every Revoke button
			// below from submitting. Checked here instead.
			m_name = add_form_field(form, "terminal-name", "Terminal name, such as Front door", std::move(edit), false);
			auto* const submit = ui::add_button(form, "Register terminal", ui::button_kind::primary, "terminal-register");
			submit->clicked().connect([this] { register_now(); });

			const auto terminals = m_store.terminals();
			std::map<long long, std::string> names;
			for(const auto& terminal: terminals)
			{
				names.emplace(terminal.id, terminal.name);
			}
			build_terminals(terminals, zone);
			build_refusals(names, zone);
		}

		void terminals_screen::build_terminals(const std::vector<attendance::terminal_entry>& terminals,
		                                       std::optional<const attendance::time_zone*>    zone)
		{
			m_terminals_heading = add_heading(m_host, "h2", "Terminals");
			m_terminals_heading->setId("terminals-heading");
			if(terminals.empty())
			{
				add_paragraph(m_host, "No terminal has been registered yet.")->setId("terminals-empty");
				return;
			}

			auto* const rows =
			  ui::add_scrolling_table(m_host, "Registered terminals", {"Name", "Registered", "Last heard from", "Key", "Action"});
			rows->parent()->setId("terminals-table");
			for(const auto& terminal: terminals)
			{
				auto* const row = add_row(rows);
				row->setStyleClass("terminal-row");
				ui::add_row_header(row, terminal.name);
				add_cell(row, when(terminal.registered_at, zone, m_formats));
				add_cell(row, terminal.last_seen_at.has_value() ? when(*terminal.last_seen_at, zone, m_formats) : "Never",
				         "terminal-last-seen");
				add_cell(row, terminal.revoked_at.has_value() ? "Revoked " + when(*terminal.revoked_at, zone, m_formats) : "Works",
				         "terminal-state");

				auto* const action = add_data_cell(row);
				if(terminal.revoked_at.has_value())
				{
					continue;
				}
				if(m_confirming == terminal.id)
				{
					// Without JavaScript: the question in place of Revoke, as
					// the popup asks it, with the same ids.
					auto c      = revoke_question(terminal.id, terminal.name);
					c.on_cancel = [this]
					{
						auto* const self = this;
						self->m_confirming.reset();
						self->build();
					};
					const auto safe_id = c.id + "-safe";
					auto* const box    = ui::add_inline_confirmation(action, std::move(c));
					if(auto* const safe = box->findById(safe_id))
					{
						safe->setFocus();
					}
					continue;
				}
				auto* const revoke =
				  ui::add_button(action, "Revoke", ui::button_kind::destructive, "terminal-revoke-" + std::to_string(terminal.id));
				revoke->addStyleClass("terminal-revoke");
				revoke->setAttributeValue("aria-label", Wt::WString::fromUTF8("Revoke " + terminal.name));
				revoke->clicked().connect([this, revoke, id = terminal.id, name = terminal.name] {
					if(Wt::WApplication::instance()->environment().ajax())
					{
						m_confirm->ask(revoke_question(id, name), *revoke);
						return;
					}
					m_confirming = id;
					m_fresh.reset();
					build();
				});
			}
		}

		ui::confirmation terminals_screen::revoke_question(long long id, const std::string& name)
		{
			return ui::confirmation{
			  .question    = "Revoke " + name + "?",
			  .explanation = "Its key stops working at once, and the terminal is turned away until it is registered "
			                 "again with a new key.",
			  .safe_label  = "Cancel",
			  // The name in the visible label, so what is read out is what is
			  // seen, and the action is never mistaken for another terminal's.
			  .action_label = "Revoke " + name + " now",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "terminal-revoke",
			  .must_type    = std::nullopt,
			  .on_confirm   = [this, id, name](const std::string&)
			  {
				  auto* const self = this;
				  const auto  n    = name;
				  self->revoke_now(id, n);
				  // The row was redrawn under its opener, or a refusal says
				  // why: focus goes there (a no-op without the popup open).
				  if(!self->m_confirm->is_open())
				  {
					  return;
				  }
				  if(self->status().summary() != nullptr && !self->status().summary()->isHidden())
				  {
					  self->m_confirm->return_focus_to(*self->status().summary());
				  }
				  else if(self->m_terminals_heading != nullptr)
				  {
					  self->m_confirm->return_focus_to(*self->m_terminals_heading);
				  }
			  },
			  .on_cancel = {},
			  .details   = {},
			};
		}

		void terminals_screen::build_refusals(const std::map<long long, std::string>&     names,
		                                      std::optional<const attendance::time_zone*> zone)
		{
			add_heading(m_host, "h2", "Refused entries");
			add_paragraph(m_host,
			              "Entries a terminal sent that the site would not record, newest first. The terminal "
			              "drops each one once the site has answered, so this is the only place they show. A run "
			              "of clock refusals means the terminal's clock needs setting.");

			const auto refused = m_store.refused_entries(shown_refusals);
			if(refused.empty())
			{
				add_paragraph(m_host, "No entries have been refused.")->setId("refusals-empty");
				return;
			}

			const auto total = m_store.refused_count();
			if(total > static_cast<long long>(refused.size()))
			{
				add_paragraph(m_host, "Showing the " + std::to_string(refused.size()) + " most recent of " +
				                        std::to_string(total) + ".");
			}

			auto* const rows =
			  ui::add_scrolling_table(m_host, "Refused entries, newest first", {"Received", "Terminal", "Number", "Typed at", "Why"});
			rows->parent()->setId("refusals-table");
			for(const auto& entry: refused)
			{
				auto* const row = add_row(rows);
				row->setStyleClass("refusal-row");
				add_cell(row, when(entry.received_at, zone, m_formats));
				const auto name = names.find(entry.terminal_id);
				add_cell(row, name != names.end() ? name->second : "Terminal " + std::to_string(entry.terminal_id));
				add_cell(row, entry.number.empty() ? "(none)" : entry.number);
				add_cell(row, entry.occurred_at.has_value() ? when(*entry.occurred_at, zone, m_formats) : "(unreadable)");
				add_cell(row, reason_sentence(entry.reason), "refusal-reason");
			}
		}

		bool terminals_screen::still_admin(const std::string& what_did_not_happen)
		{
			const auto actor = refresh_actor(m_users, m_session, m_on_signed_out);
			if(actor == actor_state::present && m_session.user_role == auth::role::admin)
			{
				return true;
			}
			m_fresh.reset();
			m_confirming.reset();
			build();
			report(actor == actor_state::signed_out
			         ? signed_out_message(what_did_not_happen)
			         : access_changed_message(what_did_not_happen, "manage attendance terminals"));
			return false;
		}

		void terminals_screen::register_now()
		{
			const auto name = text::trim_copy(m_name.control->valueText().toUTF8());
			if(!still_admin("registered"))
			{
				return;
			}
			if(name.empty())
			{
				set_field_error(m_name, "Give the terminal a name, so you can tell it from the others.");
				report("The terminal was not registered: it needs a name.");
				m_name.control->setFocus();
				return;
			}

			m_fresh      = m_store.register_terminal(name);
			m_fresh_name = name;
			m_confirming.reset();
			build();
			announce("Registered " + name + ". Its key is shown below, once.");
		}

		void terminals_screen::revoke_now(long long id, const std::string& name)
		{
			m_confirming.reset();
			if(!still_admin("revoked"))
			{
				return;
			}
			const bool revoked = m_store.revoke_terminal(id);
			m_fresh.reset();
			build();
			if(revoked)
			{
				announce("Revoked " + name + ". Its key no longer works.");
			}
			else
			{
				report(name + " was already revoked, so nothing changed.");
			}
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_terminals_view(const render_context& ctx)
	{
		if(ctx.attendance == nullptr)
		{
			return nullptr;
		}
		return std::make_unique<terminals_screen>(ctx);
	}
} // namespace admin
