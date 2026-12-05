#include "inbox_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "contact/contact_in_use.hpp"
#include "contact/reply_mailto.hpp"
#include "display/date_format.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/date_text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/focus.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	namespace
	{
		std::string detail_path(long long id)
		{
			return std::string{paths::admin_path} + "/inbox/" + std::to_string(id);
		}

		std::string inbox_path()
		{
			return std::string{paths::admin_path} + "/inbox";
		}

		// The full list. A path, not ?all: Wt's internal paths carry no query
		// string. "all" is not a number, so it cannot collide with an id.
		std::string all_path()
		{
			return inbox_path() + "/all";
		}

		// One word for the shared flag, everywhere it is shown. "Handled"
		// means dealt with — by a reply, or by deciding none is needed — and
		// it is the same for everyone who reads the inbox.
		std::string status_word(bool handled)
		{
			return handled ? "Handled" : "Unhandled";
		}

		class inbox_list_screen: public admin_shell
		{
		public:
			inbox_list_screen(const render_context& ctx, bool show_handled);

		private:
			void build();

			contact_db&           m_store;
			// Asked whether contact is set up at all (contact::contact_in_use).
			content_db&           m_content;
			// Whose "New" tags these are. Read marks are per person, and only
			// ever drive the viewer's own markers — no screen says who else
			// has read a message.
			long long             m_viewer_id{0};
			// The reader's Dates and times: render_context::formats refers to
			// northtown_app's live value, which outlives this screen.
			const display::date_format& m_formats;
			bool                  m_show_handled{false};
			Wt::WContainerWidget* m_rows_host{nullptr};
		};

		inbox_list_screen::inbox_list_screen(const render_context& ctx, bool show_handled):
		  admin_shell{screen::inbox, "Contact submissions", access_of(ctx.session)},
		  m_store{ctx.contact_store},
		  m_content{ctx.content},
		  m_viewer_id{ctx.session.user_id},
		  m_formats{ctx.formats},
		  m_show_handled{show_handled}
		{
			m_rows_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void inbox_list_screen::build()
		{
			m_rows_host->clear();

			// No page on the site has a contact form and nobody has ever
			// written: one explanation in place of an empty list, and no
			// Handled / Unhandled toggle, since there is nothing to toggle.
			if(!contact::contact_in_use(m_content, m_store))
			{
				auto* const explanation = m_rows_host->addNew<Wt::WContainerWidget>();
				explanation->setHtmlTagName("p");
				explanation->setId("inbox-not-set-up");
				ui::add_text(explanation,
				             "Contact isn't set up yet. Visitors can't send messages because no page on the site has a "
				             "contact form. ");
				auto* const pages =
				  explanation->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::admin_path} + "/pages"));
				pages->setId("inbox-set-up-link");
				set_plain_text(pages, "Add a contact form section to a page");
				ui::add_text(explanation, " and publish it, and messages will appear here.");
				return;
			}

			// Every unhandled message, read or not, for everyone: a read mark
			// never takes a message off this list, so no state can make an
			// unhandled message invisible to every reader at once.
			const auto submissions = m_store.list_submissions(!m_show_handled);

			add_paragraph(m_rows_host,
			              "Messages sent through the contact form, newest first. Open one to read it, then mark it "
			              "handled once it has been dealt with — by a reply, or by deciding none is needed. Handled "
			              "is shared: it is the same for everyone who reads the inbox. Deleting is permanent, and it "
			              "is what to do when someone asks for their message to be removed.");

			// The way between the two views, above the list so it is reached
			// before fifteen rows of links rather than after them.
			auto* const toggle_view = m_rows_host->addNew<Wt::WAnchor>(
			  ui::page_link(m_show_handled ? inbox_path() : all_path()));
			toggle_view->setId("inbox-view-toggle");
			toggle_view->setStyleClass("inbox-view-toggle");
			// In this session, so the page keeps its scroll: the toggle changes
			// only the rows below it.
			ui::in_session(toggle_view, m_show_handled ? inbox_path() : all_path(), "inbox-view-toggle");
			set_plain_text(toggle_view, m_show_handled ? "Show only unhandled messages" : "Show handled messages too");

			if(submissions.empty())
			{
				add_paragraph(m_rows_host,
				              m_show_handled ? "Nobody has sent a message through the contact form yet."
				                             : "There are no unhandled messages.")
				  ->setId("inbox-empty");
				return;
			}

			// "Actions", not "": the first time this table was scanned
			// populated (it has no seeded fixture, so no earlier axe sweep
			// ever saw a real row here), axe flagged the empty trailing
			// header as "Table header text should not be empty" —
			// history_view.cpp's own action column already uses a real
			// label ("Restore") for the identical reason.
			auto* const rows =
			  ui::add_scrolling_table(m_rows_host, "Contact submissions", {"Received", "From", "Subject", "Status", "Actions"});

			// Once per build, not per row: team_zone() locks and looks the zone up.
			const auto* const zone = attendance::team_zone().value_or(nullptr);
			// And the viewer's read marks, in one query rather than one per row.
			std::vector<long long> listed_ids;
			listed_ids.reserve(submissions.size());
			for(const auto& submission: submissions)
			{
				listed_ids.push_back(submission.id);
			}
			const auto read_ids = m_store.read_among(m_viewer_id, listed_ids);
			for(const auto& submission: submissions)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");
				// Only an unhandled message is ever new: once someone has dealt
				// with it, it is new to nobody, read or not, and the read mark
				// is not asked for. A new row is tinted with full-strength text;
				// a handled one is muted and never tinted, so no muted text is
				// ever drawn on the tint.
				const bool is_new = !submission.handled && !read_ids.contains(submission.id);
				if(is_new)
				{
					row->addStyleClass("inbox-row-new");
				}
				else if(submission.handled)
				{
					row->addStyleClass("inbox-row-handled");
				}

				add_cell(row, ui::short_when(submission.received_at, m_formats, zone));
				// Every one of these is person-typed and hostile by assumption.
				// add_cell routes through set_plain_text; nothing here may
				// bypass it.
				add_cell(row, submission.name);

				// The subject alone: bold on a new row (_admin.scss).
				ui::add_text(ui::add_data_cell(row, "inbox-subject"), submission.subject);

				// Words, not a colour. Colour alone must never be what carries
				// the meaning: "New" (never a dot) and "Handled"/"Unhandled"
				// are what a screen reader announces and a sighted coach reads.
				auto* const status = ui::add_data_cell(row, "inbox-status-cell");
				if(is_new)
				{
					ui::add_text(status, "New", "inbox-new");
					ui::add_text(status, " ");
				}
				ui::add_text(status, status_word(submission.handled),
				             submission.handled ? "inbox-status inbox-status-handled"
				                                : "inbox-status inbox-status-unhandled");

				auto* const action = row->addNew<Wt::WContainerWidget>();
				action->setHtmlTagName("td");
				auto* const open =
				  action->addNew<Wt::WAnchor>(ui::page_link(detail_path(submission.id)));
				// The sender in the link text, not just "Read": a screen reader
				// reading the links out of this table gets fifteen identical
				// ones otherwise.
				ui::set_plain_text(open, "Read the message from " + submission.name);
			}
		}

		class inbox_detail_screen: public admin_shell
		{
		public:
			inbox_detail_screen(contact_submission_entry entry, const render_context& ctx);

		private:
			void build();
			void mark(bool handled);
			void remove();
			// "Delete the message from <name>?", asked in m_confirm with
			// JavaScript and in place of the button without (m_asking), with
			// the same ids: the delete is a hard one, with no undo.
			ui::confirmation delete_question();

			contact_db&              m_store;
			auth::user_db&           m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. remove() needs it because a delete
			// pressed by an account that has since been REMOVED must end the
			// session rather than merely refuse the press — see revocation.hpp.
			std::function<void()>    m_on_signed_out;
			// The header's refresh, copied by value for the same reason: a
			// mark or a delete changes what the mail icon counts, for this
			// viewer as for everyone, and handle_path's own refresh ran
			// before the press.
			std::function<void()>    m_refresh_notifications;
			auth::session_data&      m_session;
			// The reader's Dates and times: render_context::formats refers to
			// northtown_app's live value, which outlives this screen.
			const display::date_format& m_formats;
			contact_submission_entry m_entry;

			Wt::WContainerWidget* m_host{nullptr};
			// The delete's question, outside m_host: a <dialog> is built on
			// the full render, never in an Ajax update.
			ui::confirm_popup*    m_confirm{nullptr};
			// Without JavaScript: the question stands where the button was.
			bool                  m_asking{false};
		};

		inbox_detail_screen::inbox_detail_screen(contact_submission_entry entry, const render_context& ctx):
		  admin_shell{screen::inbox, "Contact submission", access_of(ctx.session)},
		  m_store{ctx.contact_store},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_refresh_notifications{ctx.refresh_notifications},
		  m_session{ctx.session},
		  m_formats{ctx.formats},
		  m_entry{std::move(entry)}
		{
			// Read on open, for the viewer only, BEFORE anything renders. The
			// header's badge already refreshed for this request before this
			// screen was dispatched, so it is asked to refresh again now —
			// otherwise the opener's own mail icon goes on counting the message
			// they are reading until their next navigation.
			if(m_session.logged_in)
			{
				m_store.mark_read(m_entry.id, m_session.user_id);
				if(m_refresh_notifications)
				{
					m_refresh_notifications();
				}
			}

			attach_status("inbox-summary");
			m_host    = body()->addNew<Wt::WContainerWidget>();
			m_confirm = body()->addNew<ui::confirm_popup>("inbox-confirm");
			build();
		}

		void inbox_detail_screen::build()
		{
			m_host->clear();

			auto* const back = m_host->addNew<Wt::WAnchor>(ui::page_link(inbox_path()));
			set_plain_text(back, "Back to the inbox");

			// The subject and the facts are typed by a stranger and need no
			// space (a 200-character subject, a 254-character address):
			// .inbox-detail wraps them anywhere rather than letting one push
			// the whole page sideways.
			m_host->setStyleClass("inbox-detail");
			// The subject is optional on the form, and an empty <h2> is a
			// heading with nothing to announce: the mail panel's wording stands in.
			add_heading(m_host, "h2", m_entry.subject.empty() ? std::string{"(no subject)"} : m_entry.subject);

			auto* const facts = add_table(m_host, "Who sent this and when", {"Field", "Value"});
			const auto  add_fact = [facts](const std::string& label, const std::string& value, const std::string& id)
			{
				auto* const row = add_row(facts);
				add_row_header(row, label);
				add_cell(row, value)->setId(id);
			};

			add_fact("From", m_entry.name, "inbox-name");
			add_fact("Email", m_entry.email, "inbox-email");
			add_fact("Received", ui::full_when(m_entry.received_at, m_formats, attendance::team_zone().value_or(nullptr)),
			         "inbox-received");
			add_fact("Status", status_word(m_entry.handled), "inbox-status");
			// Recorded by the contact form's rate limiter and shown because it
			// is the only thing that distinguishes a flood from fifteen people
			// writing in on the same day.
			add_fact("Sender address", m_entry.source_ip, "inbox-source-ip");

			add_heading(m_host, "h3", "Message");

			// A <pre>, so the line breaks a person typed survive, and plain
			// text, because this is the only untrusted content in the system.
			// It never goes near content::markdown_to_html: sub-project 1 drew
			// that line deliberately and this screen is where it holds.
			auto* const message = m_host->addNew<Wt::WText>();
			message->setHtmlTagName("pre");
			message->setInline(false);
			message->setStyleClass("inbox-body");
			set_plain_text(message, m_entry.body);
			message->setId("inbox-body");

			auto* const actions = m_host->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			// Opens the reader's own mail app; never marks anything handled,
			// because the site cannot know whether a mail was sent. Not an
			// external link (mailto:), so no target. Absent without an address.
			{
				const auto* const zone = attendance::team_zone().value_or(nullptr);
				const auto  received = ui::long_day(m_entry.received_at, m_formats, zone);
				const auto href = contact::reply_mailto(m_entry.email, m_entry.subject, m_entry.body, received, m_entry.name);
				if(!href.empty())
				{
					auto* const reply = actions->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::Url, href));
					reply->setId("inbox-reply");
					set_plain_text(reply, "Reply by email");
					ui::style_as_button(reply, ui::button_kind::secondary);
				}
			}

			auto* const toggle = ui::add_button(actions, m_entry.handled ? "Mark as unhandled" : "Mark as handled",
			                                    ui::button_kind::primary, "inbox-mark-handled");
			const bool next = !m_entry.handled;
			toggle->clicked().connect([this, next] { mark(next); });

			// Not offered at all to a session that may no longer edit this
			// site's content. Only the DELETE: the toggle above it is
			// reversible from this same screen with one more press, and this
			// site gates the writes that cannot be taken back. handle_path
			// refreshes before every internal navigation, so this reads the
			// account's CURRENT authority — and remove() re-reads the row
			// itself for the press that beats the next navigation to it.
			if(!may_edit_content(m_session))
			{
				return;
			}

			if(m_asking)
			{
				// Without JavaScript: the question in place of the button, as
				// the popup asks it, with the same ids.
				auto c      = delete_question();
				c.on_cancel = [this]
				{
					auto* const self = this;
					self->m_asking   = false;
					self->build();
					ui::focus_in_place({"inbox-delete"});
				};
				ui::add_inline_confirmation(actions, std::move(c), ui::inline_focus::safe);
				return;
			}
			auto* const destroy =
			  ui::add_button(actions, "Delete this message permanently…", ui::button_kind::destructive, "inbox-delete");
			destroy->clicked().connect(
			  [this, destroy]
			  {
				  if(Wt::WApplication::instance()->environment().ajax())
				  {
					  m_confirm->ask(delete_question(), *destroy);
					  return;
				  }
				  m_asking = true;
				  build();
			  });
		}

		ui::confirmation inbox_detail_screen::delete_question()
		{
			// Named as the screen shows it: the sender, and the subject when
			// there is one.
			const auto named = "Delete the message from " + m_entry.name +
			                   (m_entry.subject.empty() ? std::string{} : ", \"" + m_entry.subject + "\"") + "?";
			return ui::confirmation{
			  .question     = named,
			  .explanation  = "It is deleted for everyone and cannot be undone.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete permanently",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "inbox-delete-confirm",
			  .must_type    = std::nullopt,
			  .on_confirm   = [this](const std::string&)
			  {
				  auto* const self = this;
				  self->m_asking   = false;
				  self->remove();
				  // The message is gone with its opener, or a refusal says why:
				  // focus goes there (a no-op without the popup open).
				  self->m_confirm->focus_after(self->status(), self->m_host->findById("inbox-deleted"));
			  },
			  .on_cancel = {},
			  .details   = {},
			};
		}

		void inbox_detail_screen::mark(bool handled)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "changed"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			if(!m_store.set_handled(m_entry.id, handled))
			{
				report("This message is no longer in the inbox — someone else deleted it.");
				return;
			}
			m_entry.handled = handled;
			announce(handled ? "Marked as handled." : "Marked as unhandled.");
			// The tab's count follows the press, not only the next navigation,
			// and so does the mail icon.
			set_inbox_unhandled(m_store.unhandled_count());
			if(m_refresh_notifications)
			{
				m_refresh_notifications();
			}
			build();
		}

		void inbox_detail_screen::remove()
		{
			// The actor's ROW, re-read here and nowhere earlier.
			// remove_submission is a hard delete: no revision, no soft-delete
			// flag, no backup — this screen's own success message says it
			// cannot be recovered. That makes it strictly less recoverable
			// than a page delete, so it gets the same check and not a weaker
			// one.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			if(!m_store.remove_submission(m_entry.id))
			{
				// Redrawn first, as the refusal above is: without JavaScript
				// the question in place goes (m_asking is already false), so
				// the screen shows the refusal and the Delete button, as the
				// popup's close leaves it with scripts.
				build();
				report("This message is no longer in the inbox — someone else deleted it.");
				return;
			}

			m_host->clear();
			announce("The message was deleted. It cannot be recovered.");
			// Nothing left to act on, so the screen says so and offers the way
			// back rather than leaving an empty frame that looks broken.
			add_paragraph(m_host, "This message has been deleted permanently.")->setId("inbox-deleted");
			auto* const back = m_host->addNew<Wt::WAnchor>(ui::page_link(inbox_path()));
			set_plain_text(back, "Back to the inbox");
			// The tab's count no longer includes it, nor does the bell.
			set_inbox_unhandled(m_store.unhandled_count());
			if(m_refresh_notifications)
			{
				m_refresh_notifications();
			}
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_inbox_list(const render_context& ctx, bool show_handled)
	{
		return std::make_unique<inbox_list_screen>(ctx, show_handled);
	}

	std::unique_ptr<Wt::WWidget> make_inbox_detail(long long id, const render_context& ctx)
	{
		auto entry = ctx.contact_store.find(id);
		if(!entry.has_value())
		{
			return nullptr;
		}
		return std::make_unique<inbox_detail_screen>(std::move(*entry), ctx);
	}
} // namespace admin
