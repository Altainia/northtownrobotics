#include "inbox_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/revocation.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		std::string detail_path(long long id)
		{
			return std::string{paths::admin_path} + "/inbox/" + std::to_string(id);
		}

		class inbox_list_screen: public admin_shell
		{
		public:
			explicit inbox_list_screen(const render_context& ctx);

		private:
			void build();

			contact_db&           m_store;
			Wt::WContainerWidget* m_rows_host{nullptr};
		};

		inbox_list_screen::inbox_list_screen(const render_context& ctx):
		  admin_shell{screen::inbox, "Contact submissions"}, m_store{ctx.contact_store}
		{
			m_rows_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void inbox_list_screen::build()
		{
			m_rows_host->clear();

			const auto submissions = m_store.list_submissions(false);

			add_paragraph(m_rows_host,
			              "Messages sent through the contact form, newest first. Open one to read it, mark it "
			              "handled once someone has replied, or delete it — deleting is permanent, and it is what "
			              "to do when someone asks for their message to be removed.");

			if(submissions.empty())
			{
				add_paragraph(m_rows_host, "Nobody has sent a message through the contact form yet.")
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
			  add_table(m_rows_host, "Contact submissions", {"Received", "From", "Subject", "Status", "Actions"});

			for(const auto& submission: submissions)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				add_cell(row, submission.received_at.toString("yyyy-MM-dd HH:mm").toUTF8());
				// Every one of these is person-typed and hostile by assumption.
				// add_cell routes through set_plain_text; nothing here may
				// bypass it.
				add_cell(row, submission.name);
				add_cell(row, submission.subject);
				// A word, not a colour. Colour alone must never be what carries
				// the meaning, and "Handled"/"Needs a reply" is also what a
				// screen reader announces.
				add_cell(row, submission.handled ? "Handled" : "Needs a reply");

				auto* const action = row->addNew<Wt::WContainerWidget>();
				action->setHtmlTagName("td");
				auto* const open =
				  action->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, detail_path(submission.id)});
				open->setTextFormat(Wt::TextFormat::Plain);
				// The subject in the link text, not just "Read": a screen reader
				// reading the links out of this table gets fifteen identical
				// ones otherwise.
				open->setText(Wt::WString::fromUTF8("Read the message from " + submission.name));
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

			contact_db&              m_store;
			auth::user_db&           m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. remove() needs it because a delete
			// pressed by an account that has since been REMOVED must end the
			// session rather than merely refuse the press — see revocation.hpp.
			std::function<void()>    m_on_signed_out;
			auth::session_data&      m_session;
			contact_submission_entry m_entry;

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_host{nullptr};
		};

		inbox_detail_screen::inbox_detail_screen(contact_submission_entry entry, const render_context& ctx):
		  admin_shell{screen::inbox, "Contact submission"},
		  m_store{ctx.contact_store},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_entry{std::move(entry)}
		{
			m_summary = add_error_summary(body(), "inbox-summary");
			m_live    = add_live_region(body());
			m_host    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void inbox_detail_screen::build()
		{
			m_host->clear();

			auto* const back =
			  m_host->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/inbox"});
			back->setTextFormat(Wt::TextFormat::Plain);
			back->setText("Back to all submissions");

			add_heading(m_host, "h2", m_entry.subject);

			auto* const facts = add_table(m_host, "Who sent this and when", {"Field", "Value"});
			const auto  add_fact = [facts](const std::string& label, const std::string& value, const std::string& id)
			{
				auto* const row = facts->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");
				auto* const header = row->addNew<Wt::WContainerWidget>();
				header->setHtmlTagName("th");
				header->setAttributeValue("scope", "row");
				set_plain_text(header->addNew<Wt::WText>(), label);
				add_cell(row, value)->setId(id);
			};

			add_fact("From", m_entry.name, "inbox-name");
			add_fact("Email", m_entry.email, "inbox-email");
			add_fact("Received", m_entry.received_at.toString("yyyy-MM-dd HH:mm").toUTF8(), "inbox-received");
			add_fact("Status", m_entry.handled ? "Handled" : "Needs a reply", "inbox-status");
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

			auto* const toggle =
			  actions->addNew<Wt::WPushButton>(m_entry.handled ? "Mark as needing a reply" : "Mark as handled");
			toggle->setId("inbox-mark-handled");
			toggle->setStyleClass("button button-primary");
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

			auto* const destroy = actions->addNew<Wt::WPushButton>("Delete this message permanently");
			destroy->setId("inbox-delete");
			destroy->setStyleClass("button button-danger");
			destroy->clicked().connect([this] { remove(); });
		}

		void inbox_detail_screen::mark(bool handled)
		{
			if(!m_store.set_handled(m_entry.id, handled))
			{
				set_plain_text(m_summary, "This message is no longer in the inbox — someone else deleted it.");
				m_summary->show();
				m_summary->setFocus();
				return;
			}
			m_entry.handled = handled;
			m_summary->hide();
			set_plain_text(m_live, handled ? "Marked as handled." : "Marked as needing a reply.");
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
				set_plain_text(m_summary, refusal);
				m_summary->show();
				m_summary->setFocus();
				return;
			}

			if(!m_store.remove_submission(m_entry.id))
			{
				set_plain_text(m_summary, "This message is no longer in the inbox — someone else deleted it.");
				m_summary->show();
				m_summary->setFocus();
				return;
			}

			m_host->clear();
			m_summary->hide();
			set_plain_text(m_live, "The message was deleted. It cannot be recovered.");
			// Nothing left to act on, so the screen says so and offers the way
			// back rather than leaving an empty frame that looks broken.
			add_paragraph(m_host, "This message has been deleted permanently.")->setId("inbox-deleted");
			auto* const back =
			  m_host->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/inbox"});
			back->setTextFormat(Wt::TextFormat::Plain);
			back->setText("Back to all submissions");
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_inbox_list(const render_context& ctx)
	{
		return std::make_unique<inbox_list_screen>(ctx);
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
