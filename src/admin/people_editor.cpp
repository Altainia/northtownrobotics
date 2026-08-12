#include "people_editor.hpp"

#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		// /admin/media/people. Follows media_editor_screen's load-mutate-save-
		// report-rebuild shape exactly (see apply() below), with the
		// differences tier 2 requires: rows keyed by index rather than by
		// name (a name is person-identifying and changes), a takedown that
		// purges every manifest backup rather than saving one row, and no
		// revision history recorded on any path.
		class people_editor_screen: public admin_shell
		{
		public:
			explicit people_editor_screen(const render_context& ctx);

		private:
			void build();
			void build_staff();
			void build_alumni();

			void save_staff(std::size_t index, form_field name_field, Wt::WFormWidget* role_control,
			                Wt::WFormWidget* email_control, Wt::WFormWidget* ordinal_control);
			void set_staff_published(std::size_t index, bool published);
			void delete_staff(std::size_t index);

			void save_alumni(std::size_t index, form_field name_field, Wt::WFormWidget* year_control,
			                 Wt::WFormWidget* role_control, Wt::WFormWidget* note_control,
			                 Wt::WFormWidget* asset_control);
			void set_alumni_published(std::size_t index, bool published);
			void delete_alumni(std::size_t index);

			// The same load-mutate-save-report sequence as
			// media_editor_screen::apply, with one addition: it reports
			// whether the save actually happened. delete_staff/delete_alumni
			// need that to know it is safe to purge backups — purging before
			// a save that then failed would discard the rollback for a save
			// that never took, which is the worst outcome: the person is
			// still on the site AND the history that could have restored the
			// previous state is gone.
			//
			// `mutate` returns false when it found nothing to do — the row
			// being edited was removed by someone else between this screen's
			// render and this click — and is responsible for calling
			// report() itself before returning false, so the message names
			// the actual reason.
			template<class Mutate, class Confirm>
			bool apply(Mutate mutate, Confirm confirm);

			void report(const std::string& message);
			void announce(const std::string& message);
			// Same wording as media_editor_screen::report_needs_hand_repair.
			// Both screens hit the same underlying failure — the manifest
			// cannot be parsed at all — and a coach seeing two different
			// messages for one problem would reasonably infer two different
			// remedies.
			void report_needs_hand_repair(const std::vector<std::string>& detail);

			media::manifest_writer& m_manifest;

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_host{nullptr};

			// The document the controls were built from, for the initial
			// render and for what a failed mutation reverts to. Every
			// mutation still goes through apply(), which reloads fresh
			// rather than trusting this snapshot.
			media::manifest_document m_document;
			std::vector<std::string> m_load_errors;
		};

		people_editor_screen::people_editor_screen(const render_context& ctx):
		  admin_shell{screen::media, "Staff and alumni"}, m_manifest{ctx.manifest}
		{
			const auto loaded = ctx.manifest.load();
			m_document         = loaded.document;
			m_load_errors      = loaded.errors;

			// Outside m_host, which build() clears: a message about what
			// just happened must survive the rebuild it triggered.
			m_summary = add_error_summary(body(), "people-editor-summary");
			m_live    = add_live_region(body());
			m_live->setId("people-editor-live");

			m_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void people_editor_screen::report(const std::string& message)
		{
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void people_editor_screen::announce(const std::string& message)
		{
			m_summary->hide();
			set_plain_text(m_live, message);
		}

		void people_editor_screen::report_needs_hand_repair(const std::vector<std::string>& detail)
		{
			std::string joined;
			for(const auto& error: detail)
			{
				joined += joined.empty() ? "" : " ";
				joined += error;
			}
			report("The manifest file on disk cannot be parsed at all, so nothing was saved. A reload will not "
			       "help — the file itself needs a hand repair before anything here can save again." +
			       (joined.empty() ? std::string{} : " " + joined));
		}

		void people_editor_screen::build()
		{
			m_host->clear();

			if(!m_load_errors.empty())
			{
				// Same reasoning as media_editor_screen::build: an empty list
				// on a broken manifest reads as "the store is empty", and a
				// takedown processed in that state did not apply — so this
				// renders the error and nothing else.
				std::string joined;
				for(const auto& error: m_load_errors)
				{
					joined += joined.empty() ? "" : " ";
					joined += error;
				}
				auto* const message = add_paragraph(
				  m_host, "The media manifest could not be read, so nothing here can be edited: " + joined);
				message->setId("people-load-error");
				return;
			}

			add_paragraph(m_host,
			              "Everyone who appears on the site by name: staff, mentors and alumni. Deleting someone "
			              "here is the takedown a person asked for; unpublishing hides them without losing their "
			              "details.");

			// The confirmation for deleting is on the screen, not in a
			// dialog: the core admin flow works without JavaScript, so
			// window.confirm is not the gate. This sits above every delete
			// control below it. The emphasis is a real <strong> element —
			// set_plain_text would escape markup inside a plain WText,
			// correctly, so the emphasised words are their own element
			// instead.
			auto* const warning = m_host->addNew<Wt::WContainerWidget>();
			warning->setHtmlTagName("p");
			warning->setId("people-delete-warning");
			warning->setStyleClass("delete-warning");

			auto* const warning_lead = warning->addNew<Wt::WText>();
			set_plain_text(warning_lead,
			               "Deleting someone removes their name, role and any note from the site immediately, and ");

			auto* const warning_undo = warning->addNew<Wt::WText>();
			warning_undo->setHtmlTagName("strong");
			set_plain_text(warning_undo, "cannot be undone");

			auto* const warning_mid = warning->addNew<Wt::WText>();
			set_plain_text(warning_mid,
			               ". It also deletes every backup of the media manifest — including backups of edits "
			               "that had nothing to do with them — because a backup still naming someone is a copy "
			               "of exactly what they asked to have removed. If you only want to hide someone for "
			               "now, use ");

			auto* const warning_unpublish = warning->addNew<Wt::WText>();
			warning_unpublish->setHtmlTagName("strong");
			set_plain_text(warning_unpublish, "Unpublish");

			auto* const warning_tail = warning->addNew<Wt::WText>();
			set_plain_text(warning_tail, " instead.");

			build_staff();
			build_alumni();
		}

		void people_editor_screen::build_staff()
		{
			add_heading(m_host, "h2", "Staff");

			for(std::size_t i = 0; i < m_document.staff.size(); ++i)
			{
				const auto& person    = m_document.staff[i];
				const auto  index_text = std::to_string(i);
				const auto  row_label  = "staff row " + std::to_string(i + 1);

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form people-row");

				add_heading(row, "h3", "Staff row " + std::to_string(i + 1));

				auto name_field = add_form_field(row, "staff-name-" + index_text, "Name for " + row_label,
				                                 std::make_unique<Wt::WLineEdit>(), true);
				name_field.control->setValueText(Wt::WString::fromUTF8(person.name));

				auto role_field = add_form_field(row, "staff-role-" + index_text, "Role for " + row_label,
				                                 std::make_unique<Wt::WLineEdit>(), false);
				role_field.control->setValueText(Wt::WString::fromUTF8(person.role));

				auto email_field = add_form_field(row, "staff-email-" + index_text, "Email for " + row_label,
				                                  std::make_unique<Wt::WLineEdit>(), false);
				email_field.control->setValueText(Wt::WString::fromUTF8(person.email));

				auto ordinal_field = add_form_field(row, "staff-ordinal-" + index_text, "Order for " + row_label,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				ordinal_field.control->setValueText(std::to_string(person.ordinal));
				// type=number is a native input attribute, so the field
				// still constrains input with JavaScript off.
				ordinal_field.control->setAttributeValue("type", "number");

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
				save_button->setId("staff-save-" + index_text);
				save_button->setStyleClass("button button-primary");
				auto* const role_control    = role_field.control;
				auto* const email_control   = email_field.control;
				auto* const ordinal_control = ordinal_field.control;
				save_button->clicked().connect(
				  [this, index = i, name_field, role_control, email_control, ordinal_control]
				  { save_staff(index, name_field, role_control, email_control, ordinal_control); });

				// Published toggles both ways through the one button: its id
				// and label follow the row's current state, so "Unpublish"
				// only ever appears on a published row and vice versa.
				const auto  next_published   = !person.published;
				auto* const publish_button   = actions->addNew<Wt::WPushButton>(person.published ? "Unpublish" : "Publish");
				publish_button->setId((person.published ? "staff-unpublish-" : "staff-publish-") + index_text);
				publish_button->setStyleClass("button");
				publish_button->clicked().connect([this, index = i, next_published]
				                                   { set_staff_published(index, next_published); });

				auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete");
				delete_button->setId("staff-delete-" + index_text);
				delete_button->setStyleClass("button button-danger");
				delete_button->clicked().connect([this, index = i] { delete_staff(index); });
			}
		}

		void people_editor_screen::build_alumni()
		{
			add_heading(m_host, "h2", "Alumni");

			for(std::size_t i = 0; i < m_document.alumni.size(); ++i)
			{
				const auto& person    = m_document.alumni[i];
				const auto  index_text = std::to_string(i);
				const auto  row_label  = "alumni row " + std::to_string(i + 1);

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form people-row");

				add_heading(row, "h3", "Alumni row " + std::to_string(i + 1));

				auto name_field = add_form_field(row, "alumni-name-" + index_text, "Name for " + row_label,
				                                 std::make_unique<Wt::WLineEdit>(), true);
				name_field.control->setValueText(Wt::WString::fromUTF8(person.name));

				auto year_field =
				  add_form_field(row, "alumni-year-" + index_text, "Graduation year for " + row_label,
				                 std::make_unique<Wt::WLineEdit>(), false);
				year_field.control->setValueText(std::to_string(person.grad_year));
				year_field.control->setAttributeValue("type", "number");

				auto role_field = add_form_field(row, "alumni-role-" + index_text, "Team role for " + row_label,
				                                 std::make_unique<Wt::WLineEdit>(), false);
				role_field.control->setValueText(Wt::WString::fromUTF8(person.team_role));

				auto note_field = add_form_field(row, "alumni-note-" + index_text, "Note for " + row_label,
				                                 std::make_unique<Wt::WLineEdit>(), false);
				note_field.control->setValueText(Wt::WString::fromUTF8(person.note));

				auto asset_field = add_form_field(row, "alumni-asset-" + index_text, "Asset key for " + row_label,
				                                  std::make_unique<Wt::WLineEdit>(), false);
				asset_field.control->setValueText(Wt::WString::fromUTF8(person.asset_key));

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
				save_button->setId("alumni-save-" + index_text);
				save_button->setStyleClass("button button-primary");
				auto* const year_control  = year_field.control;
				auto* const role_control  = role_field.control;
				auto* const note_control  = note_field.control;
				auto* const asset_control = asset_field.control;
				save_button->clicked().connect(
				  [this, index = i, name_field, year_control, role_control, note_control, asset_control]
				  { save_alumni(index, name_field, year_control, role_control, note_control, asset_control); });

				const auto  next_published = !person.published;
				auto* const publish_button = actions->addNew<Wt::WPushButton>(person.published ? "Unpublish" : "Publish");
				publish_button->setId((person.published ? "alumni-unpublish-" : "alumni-publish-") + index_text);
				publish_button->setStyleClass("button");
				publish_button->clicked().connect([this, index = i, next_published]
				                                   { set_alumni_published(index, next_published); });

				auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete");
				delete_button->setId("alumni-delete-" + index_text);
				delete_button->setStyleClass("button button-danger");
				delete_button->clicked().connect([this, index = i] { delete_alumni(index); });
			}
		}

		void people_editor_screen::save_staff(std::size_t index, form_field name_field, Wt::WFormWidget* role_control,
		                                      Wt::WFormWidget* email_control, Wt::WFormWidget* ordinal_control)
		{
			clear_field_error(name_field);

			const auto name = trim(name_field.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(name_field, "A name is required.");
				report("Not saved: a name is required.");
				return;
			}

			const auto role         = trim(role_control->valueText().toUTF8());
			const auto email        = trim(email_control->valueText().toUTF8());
			// Read as raw text, not parsed yet: parse_int's fallback has to
			// be the value actually on disk at save time, not the one this
			// screen rendered with, so parsing waits until the freshly
			// reloaded row is in hand inside the mutate lambda below.
			const auto ordinal_text = ordinal_control->valueText().toUTF8();

			apply(
			  [this, index, name, role, email, ordinal_text](media::manifest_document& document) -> bool
			  {
				  if(index >= document.staff.size())
				  {
					  // Someone else deleted this person between this
					  // screen's render and this click.
					  report("This person is no longer in the media store — someone else removed them while "
					         "this screen was open, and nothing was saved.");
					  return false;
				  }
				  auto& person   = document.staff[index];
				  person.name    = name;
				  person.role    = role;
				  person.email   = email;
				  person.ordinal = parse_int(ordinal_text, person.ordinal);
				  return true;
			  },
			  [] { return std::string{"Saved."}; });
		}

		void people_editor_screen::set_staff_published(std::size_t index, bool published)
		{
			apply(
			  [this, index, published](media::manifest_document& document) -> bool
			  {
				  if(index >= document.staff.size())
				  {
					  report("This person is no longer in the media store — someone else removed them while "
					         "this screen was open, and nothing changed.");
					  return false;
				  }
				  document.staff[index].published = published;
				  return true;
			  },
			  [published]
			  {
				  return published ? std::string{"Published. They are visible on the site again."}
				                    : std::string{"Unpublished. They are hidden from the site, but still listed here."};
			  });
		}

		void people_editor_screen::delete_staff(std::size_t index)
		{
			const auto saved = apply(
			  [index](media::manifest_document& document) -> bool
			  {
				  if(index < document.staff.size())
				  {
					  document.staff.erase(document.staff.begin() + static_cast<std::ptrdiff_t>(index));
				  }
				  // Idempotent, same as media_editor_screen::delete_asset: a
				  // row already gone by the time this reload ran is not a
				  // dishonest "delete", it is simply already done.
				  return true;
			  },
			  [] { return std::string{"Removed. Their details are gone from the site and from every backup."}; });

			if(!saved)
			{
				// apply() has already reported why — a broken manifest or a
				// refused save. Purging now would discard the rollback for a
				// save that never took.
				return;
			}

			// AFTER the save, and unconditionally once it succeeded. Every
			// backup, not the ones naming this person — see
			// people_editor.hpp and manifest_writer::purge_backups.
			m_manifest.purge_backups();
			if(!m_manifest.backups_dir_is_empty())
			{
				// purge_backups()'s own count cannot distinguish "removed
				// everything" from "removed most of it", and
				// backups_dir_is_empty() fails closed for the same reason —
				// so "I could not tell" and "there is still a backup" read
				// the same to whoever is watching this screen.
				report("Removed, but backups may remain in " + m_manifest.backups_dir().string() +
				       " and the takedown is not complete. Check that directory by hand.");
			}
		}

		void people_editor_screen::save_alumni(std::size_t index, form_field name_field, Wt::WFormWidget* year_control,
		                                       Wt::WFormWidget* role_control, Wt::WFormWidget* note_control,
		                                       Wt::WFormWidget* asset_control)
		{
			clear_field_error(name_field);

			const auto name = trim(name_field.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(name_field, "A name is required.");
				report("Not saved: a name is required.");
				return;
			}

			const auto year_text = year_control->valueText().toUTF8();
			const auto role      = trim(role_control->valueText().toUTF8());
			const auto note      = trim(note_control->valueText().toUTF8());
			const auto asset_key = trim(asset_control->valueText().toUTF8());

			apply(
			  [this, index, name, year_text, role, note, asset_key](media::manifest_document& document) -> bool
			  {
				  if(index >= document.alumni.size())
				  {
					  report("This person is no longer in the media store — someone else removed them while "
					         "this screen was open, and nothing was saved.");
					  return false;
				  }
				  auto& person     = document.alumni[index];
				  person.name      = name;
				  person.grad_year = parse_int(year_text, person.grad_year);
				  person.team_role = role;
				  person.note      = note;
				  person.asset_key = asset_key;
				  return true;
			  },
			  [] { return std::string{"Saved."}; });
		}

		void people_editor_screen::set_alumni_published(std::size_t index, bool published)
		{
			apply(
			  [this, index, published](media::manifest_document& document) -> bool
			  {
				  if(index >= document.alumni.size())
				  {
					  report("This person is no longer in the media store — someone else removed them while "
					         "this screen was open, and nothing changed.");
					  return false;
				  }
				  document.alumni[index].published = published;
				  return true;
			  },
			  [published]
			  {
				  return published ? std::string{"Published. They are visible on the site again."}
				                    : std::string{"Unpublished. They are hidden from the site, but still listed here."};
			  });
		}

		void people_editor_screen::delete_alumni(std::size_t index)
		{
			const auto saved = apply(
			  [index](media::manifest_document& document) -> bool
			  {
				  if(index < document.alumni.size())
				  {
					  document.alumni.erase(document.alumni.begin() + static_cast<std::ptrdiff_t>(index));
				  }
				  return true;
			  },
			  [] { return std::string{"Removed. Their details are gone from the site and from every backup."}; });

			if(!saved)
			{
				return;
			}

			m_manifest.purge_backups();
			if(!m_manifest.backups_dir_is_empty())
			{
				report("Removed, but backups may remain in " + m_manifest.backups_dir().string() +
				       " and the takedown is not complete. Check that directory by hand.");
			}
		}

		template<class Mutate, class Confirm>
		bool people_editor_screen::apply(Mutate mutate, Confirm confirm)
		{
			auto loaded = m_manifest.load();
			if(!loaded.errors.empty())
			{
				// The same failure save() can hit below (unreadable_on_disk),
				// just caught one call earlier: the file went bad sometime
				// between this screen's last render and this click.
				report_needs_hand_repair(loaded.errors);
				return false;
			}

			if(!mutate(loaded.document))
			{
				// mutate() has already reported why, honestly. Refresh from
				// what was just read so the screen matches reality without
				// writing anything: there is nothing honest to save.
				m_document = std::move(loaded.document);
				build();
				return false;
			}

			const auto result = m_manifest.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				// Three distinct refusals, three distinct next steps —
				// collapsing them into one string would leave a coach
				// guessing which one applies.
				if(result.unreadable_on_disk)
				{
					report_needs_hand_repair(result.errors);
				}
				else if(result.changed_on_disk)
				{
					report("The manifest changed on disk since this screen loaded it — someone edited it by hand, "
					       "or in another window. Nothing was saved. Reload this screen to see the current file "
					       "and make the change again.");
				}
				else
				{
					std::string joined;
					for(const auto& error: result.errors)
					{
						joined += joined.empty() ? "" : " ";
						joined += error;
					}
					report("The change was refused: " + joined);
				}
				return false;
			}

			m_document = std::move(loaded.document);
			announce(confirm());
			build();
			return true;
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx)
	{
		return std::make_unique<people_editor_screen>(ctx);
	}
} // namespace admin
