#include "attachment_review.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/revocation.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "paths.hpp"
#include "tasks/attachment_orphans.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task.hpp"
#include "tasks/task_db.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		// "N bytes" under 1 KB, otherwise one decimal place. A near-copy of
		// comment_thread.cpp's own human_size, duplicated rather than shared
		// for the reason that file gives about its trim(): it is a dozen
		// lines, it lives in an anonymous namespace, and reaching across the
		// tasks/admin boundary for it would be the first time either module
		// did. If one grows a unit the other should grow it too.
		std::string human_size(long long bytes)
		{
			if(bytes < 1024)
			{
				return std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes");
			}
			const double kb = static_cast<double>(bytes) / 1024.0;
			if(kb < 1024.0)
			{
				char buf[32];
				std::snprintf(buf, sizeof(buf), "%.1f KB", kb);
				return buf;
			}
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%.1f MB", kb / 1024.0);
			return buf;
		}

		// /admin/media/tasks. See attachment_review.hpp for the four rules
		// this screen exists to hold.
		//
		// Structurally people_editor_screen's twin — an error summary and a
		// live region OUTSIDE the container build() clears (a message about
		// what just happened has to survive the rebuild it triggered), and
		// every mutation rebuilding rather than patching the row it touched.
		// It is simpler in one way and harder in another. Simpler: rows carry
		// a database id, so there is no index-versus-identity problem to
		// solve, and a click that lands on a row somebody else already removed
		// is caught by remove_attachment reporting no row removed rather than
		// by a check here. Harder: the removal has NO undo at all, which is why the
		// Remove button below only opens a confirm step and a second, distinct
		// press is what actually calls remove_attachment.
		class attachment_review_screen: public admin_shell
		{
		public:
			explicit attachment_review_screen(const render_context& ctx);

		private:
			void build();
			void build_orphan_report();
			void build_row(const tasks::attachment_review_entry& entry, bool can_take_down);
			void build_confirm(Wt::WContainerWidget* row, const tasks::attachment_review_entry& entry);
			void remove_now(long long id);

			void        report(const std::string& message);
			void        announce(const std::string& message);
			std::string uploader_name(long long user_id) const;

			tasks::task_db&       m_db;
			auth::user_db&        m_users;
			std::filesystem::path m_media_dir;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it: the std::function captures the
			// WApplication that owns this widget tree, never the stack-local
			// render_context. remove_now() needs it because a takedown pressed
			// by an account that has since been DELETED must end the session
			// rather than merely refuse the press — see revocation.hpp.
			std::function<void()> m_on_signed_out;

			// The live session by REFERENCE, never a capability_set copied at
			// construction — the same thing page_editor and event_editor hold,
			// and safe for the same reason: the session lives in the
			// WApplication that owns this widget tree (northtown_app.cpp),
			// never in the render_context, which is a stack temporary that
			// dies when the render returns.
			//
			// This screen used to copy ctx.session.capabilities into a
			// std::uint32_t member and re-run permissions_for() over that copy
			// before writing, with a comment claiming the re-run meant "a
			// screen rendered before a coach's role changed cannot act under
			// the old rules." It did not and could not: re-reading a frozen
			// number yields the frozen number, and permissions_for()'s only
			// other input — the board settings — does not mention
			// take_down_attachments at all (permissions.cpp), by design, since
			// no toggle may make a takedown a student's.
			//
			// What the reference buys: the write-time check reads whatever the
			// session holds AT THAT MOMENT, and sign-in and sign-out through
			// the members gate mutate this struct in place (see
			// render_context's own comment on why the member is non-const).
			//
			// The reference alone was never enough, and this comment used to
			// say so: it does not re-read the user's ROW, so a coach demoted
			// by another admin kept this screen's authority until their next
			// page load. remove_now() now closes that by calling
			// admin::refresh_actor immediately before the write, which is
			// user_db::refresh_session — the same "re-read the actor at call
			// time" that list_users and list_users_with_capability do. The
			// reference is what that refresh writes THROUGH: it updates this
			// very struct, so the permission derived on the next line is
			// derived from the database, not from the render.
			auth::session_data& m_session;

			// The one row whose confirm step is open, if any. A row rather
			// than a screen-wide flag, so a coach can see which file the
			// warning is about.
			std::optional<long long> m_confirming;
			// The reason control inside that confirm step, valid only while it
			// is on screen. Cleared before every build(), because build()
			// destroys it.
			Wt::WFormWidget* m_reason{nullptr};

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_host{nullptr};
		};

		attachment_review_screen::attachment_review_screen(const render_context& ctx):
		  admin_shell{screen::media, "Task attachments"},
		  m_db{ctx.tasks_store},
		  m_users{ctx.users},
		  m_media_dir{ctx.media_dir},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session}
		{
			// Outside m_host, which build() clears: a message about what just
			// happened must survive the rebuild it triggered.
			m_summary = add_error_summary(body(), "attachment-review-summary");
			m_live    = add_live_region(body());
			m_live->setId("attachment-review-live");

			m_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void attachment_review_screen::report(const std::string& message)
		{
			// The live region is cleared FIRST, not merely left alone. It sits
			// outside m_host precisely so a message survives the rebuild that
			// produced it — which means a failure that follows a success would
			// otherwise render its error summary directly beside "The file was
			// removed." from the press before it, and the pair reads as though
			// the removal both worked and did not. announce() already hides
			// the summary for the mirror-image reason.
			set_plain_text(m_live, "");
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void attachment_review_screen::announce(const std::string& message)
		{
			m_summary->hide();
			set_plain_text(m_live, message);
		}

		std::string attachment_review_screen::uploader_name(long long user_id) const
		{
			const auto user = m_users.find_user_by_id(user_id);
			// The same wording comment_thread uses for an id that no longer
			// resolves. History keeps ids, never names, so a departed member
			// still leaves a legible trail.
			return user.has_value() ? user->display_name : std::string{"a removed member"};
		}

		void attachment_review_screen::build()
		{
			m_host->clear();
			m_reason = nullptr;

			// Derived here for the controls, and derived AGAIN in remove_now
			// off a session refreshed from the database before anything is
			// written. build() itself does not refresh: it runs on every
			// rebuild, including the ones a refusal triggers, and
			// northtown_app::handle_path has already refreshed before this
			// screen was constructed at all.
			const auto permissions = tasks::permissions_for(m_session.capabilities, m_db.settings());

			add_paragraph(m_host,
			              "Every file attached to a task on the board, newest first — photographs, drawings and "
			              "documents alike, including the ones on archived tasks, which is where the oldest "
			              "photographs are. Removing a file deletes it from the server, so Remove asks to be "
			              "confirmed before it acts.");

			// BEFORE the list, and before the empty-state return below.
			//
			// Before the list because the severe orphan — a file whose row is
			// gone — is still being served to the whole board with nothing in
			// the database naming it, and a coach who came here to take
			// something down needs to see that above the rows rather than
			// under them.
			//
			// Before the empty-state return because "no rows at all" is
			// precisely a state that can hide files: a store whose rows were
			// dropped by a hand edit lists nothing and would otherwise render
			// "there is nothing to review" over a directory full of
			// photographs.
			//
			// Re-run on EVERY rebuild rather than once at construction, which
			// is deliberate and cheap (one directory listing and one query on
			// a board of a few hundred files). A takedown whose unlink failed
			// leaves exactly this kind of orphan, and remove_now() ends in
			// build() — so the file it could not delete appears here
			// immediately, named, on the same press that reported the failure.
			build_orphan_report();

			add_heading(m_host, "h2", "Attachments");

			const auto entries = m_db.all_attachments();
			if(entries.empty())
			{
				// Never a bare empty container. A blank screen reads as
				// broken, and "there is nothing to review" is a different
				// thing from "this page failed to load".
				auto* const empty =
				  add_paragraph(m_host, "No files have been attached to any task yet, so there is nothing to review.");
				empty->setId("attachment-review-empty");
				return;
			}

			for(const auto& entry: entries)
			{
				build_row(entry, permissions.take_down_attachments);
			}
		}

		// The disk half of this screen: what is under <media_dir>/tasks/ that
		// no row names, and what rows name that is not there.
		//
		// REPORTING ONLY. There is no control here that removes anything, and
		// that absence is the design rather than an unfinished edge —
		// tasks/attachment_orphans.hpp carries the full reasoning. In short:
		// media::scan prunes rows on a clean scan because the manifest FILE is
		// its source of truth, and copying that instinct here would run
		// backwards. The database is authoritative for attachments, media/ is
		// not in git and has no other copy, and a database restored from a
		// backup legitimately names files its rows have not caught up with —
		// so an automatic delete would turn a restore into permanent loss of
		// student photographs at exactly the moment somebody reached for this
		// screen. A cleanup control, if the team ever wants one, is its own
		// decision with its own confirm step, on the model of the takedown
		// below.
		void attachment_review_screen::build_orphan_report()
		{
			const auto orphans = tasks::find_attachment_orphans(m_db, m_media_dir);

			add_heading(m_host, "h2", "Files on disk");

			if(orphans.listing_failed)
			{
				// Not "everything is fine" and not "everything is missing":
				// the check could not run, and saying which is the difference
				// between a coach investigating a permissions problem and a
				// coach believing a store was wiped. The same distinction
				// media::scan_result::reconciliation_skipped exists to make.
				auto* const failed = add_paragraph(
				  m_host,
				  "The attachment folder could not be read, so nothing below has been checked against it — this "
				  "is not a report that everything matches, and not a report that anything is missing. "
				  + (orphans.errors.empty() ? std::string{} : orphans.errors.front()),
				  "delete-warning");
				failed->setId("attachment-orphans-failed");
				return;
			}

			if(orphans.in_agreement())
			{
				// One quiet line. The ordinary state is agreement, and a
				// screen that shouts about it teaches a coach to skip the
				// section on the day it says something else.
				auto* const clean = add_paragraph(
				  m_host,
				  orphans.directory_absent
				    ? "No files have been stored on this server yet, and no attachment expects one: the two are in "
				      "agreement. The folder is created by the first upload, so its absence is normal."
				    : "Every file stored on this server is named by an attachment below, and every attachment "
				      "below has its file: the two are in agreement. Checked just now.");
				clean->setId("attachment-orphans-clean");
				return;
			}

			const auto count = orphans.disagreement_count();
			auto* const summary =
			  add_paragraph(m_host,
			                std::to_string(count) + (count == 1 ? " thing does not match up between this server's "
			                                                      "attachment folder and the attachments below."
			                                                    : " things do not match up between this server's "
			                                                      "attachment folder and the attachments below."),
			                "delete-warning");
			summary->setId("attachment-orphans-summary");

			// Said plainly, and said here rather than only in a comment: a
			// coach reading a list of problems will reasonably expect a button
			// beside it, and its absence must be an answer rather than a gap.
			add_paragraph(m_host,
			              "Nothing here is cleaned up automatically, and this screen has no control that will do "
			              "it: deleting a file because no row names it would destroy the attachments of any "
			              "database restored from a backup, and there is no second copy of this folder anywhere. "
			              "Each line below has to be settled by hand, on the server, by someone who knows which "
			              "of the two is right.");

			if(!orphans.files_without_rows.empty())
			{
				add_heading(m_host, "h3", "Files no attachment names");

				// The severe direction, and the sentence says why rather than
				// leaving a coach to infer it: these bytes are live to every
				// member of the task board right now, and nothing in the
				// database records that they exist.
				add_paragraph(m_host,
				              "These are still being served to everyone on the task board, and no attachment "
				              "record mentions them — which is what a takedown whose file deletion failed leaves "
				              "behind. If one of these is a photograph somebody asked to have removed, it has "
				              "not been removed.");

				auto* const list = m_host->addNew<Wt::WContainerWidget>();
				list->setHtmlTagName("ul");
				list->setId("attachment-orphans-files");
				for(const auto& file: orphans.files_without_rows)
				{
					auto* const item = list->addNew<Wt::WContainerWidget>();
					item->setHtmlTagName("li");
					auto* const text = item->addNew<Wt::WText>();
					// Plain text, as everywhere on this screen: a file name
					// read off disk is not this code's own string.
					set_plain_text(text, file.path.string() + " · " + human_size(file.byte_size));
				}
			}

			if(!orphans.rows_without_files.empty())
			{
				add_heading(m_host, "h3", "Attachments whose file is gone");

				add_paragraph(m_host,
				              "These appear in the list below, but the file itself is not on this server: the "
				              "thumbnail and the download link are both broken, and removing one of them here "
				              "would report success having deleted nothing.");

				auto* const list = m_host->addNew<Wt::WContainerWidget>();
				list->setHtmlTagName("ul");
				list->setId("attachment-orphans-rows");
				for(const auto& row: orphans.rows_without_files)
				{
					auto* const item = list->addNew<Wt::WContainerWidget>();
					item->setHtmlTagName("li");
					auto* const text = item->addNew<Wt::WText>();
					// display_name is the uploader's own filename — the same
					// person-typed text every other renderer on this screen
					// sets plain first.
					set_plain_text(text, row.display_name + " · attachment " + std::to_string(row.id) + " on task "
					                       + std::to_string(row.task_id) + " · expected at "
					                       + row.expected_path.string());
				}
			}

			if(!orphans.unrecognised_files.empty())
			{
				add_heading(m_host, "h3", "Files nothing here recognises");

				add_paragraph(m_host,
				              "These are not named the way an attachment is stored, so nothing on this site can "
				              "serve them — a part-finished upload, an editor's backup copy, or something put "
				              "there by hand. They are listed because something nothing on this site wrote is in "
				              "the folder, which is worth knowing even though it is not reachable.");

				auto* const list = m_host->addNew<Wt::WContainerWidget>();
				list->setHtmlTagName("ul");
				list->setId("attachment-orphans-unrecognised");
				for(const auto& name: orphans.unrecognised_files)
				{
					auto* const item = list->addNew<Wt::WContainerWidget>();
					item->setHtmlTagName("li");
					auto* const text = item->addNew<Wt::WText>();
					set_plain_text(text, name);
				}
			}
		}

		void attachment_review_screen::build_row(const tasks::attachment_review_entry& entry, bool can_take_down)
		{
			const auto id_text = std::to_string(entry.id);

			auto* const row = m_host->addNew<Wt::WContainerWidget>();
			row->setId("attachment-row-" + id_text);
			row->setStyleClass("admin-form attachment-review-row");

			// h3 under the h2 above, under the shell's h1 — no level skipped.
			// The same two levels people_editor uses, and for the same reason:
			// this project's axe suite pins heading order and has caught a
			// skip here before.
			add_heading(row, "h3", entry.display_name);

			auto* const figure = row->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->setStyleClass("attachment");

			// "/attachment/<id>.<kind>" — the route, never a file path. It is
			// what runs the membership check; a direct path would bypass it.
			const std::string url = std::string{paths::attachment_prefix} + id_text + "." + entry.kind;

			if(entry.is_image())
			{
				// A plain <img> built by hand rather than Wt::WImage, exactly
				// as comment_thread does and for its reason: WImage writes
				// SOME alt attribute unconditionally, which would make
				// "remove the alt attribute" an impossible mutation to
				// express here and leave the test below with nothing to kill.
				auto* const img = figure->addNew<Wt::WContainerWidget>();
				img->setHtmlTagName("img");
				img->setId("attachment-thumb-" + id_text);
				img->setAttributeValue("src", url);
				// alt="" — the correct explicit marker when the uploader gave
				// none, NEVER an absent attribute, and never a description
				// this code invented. Runs UNCONDITIONALLY, whether or not
				// alt_text is empty: axe's image-alt rule accepts an explicit
				// empty alt beside adjacent visible text (the figcaption
				// below) and flags a missing one outright.
				img->setAttributeValue("alt", Wt::WString::fromUTF8(entry.alt_text));
			}
			else
			{
				// A download link, never an <img>, for anything
				// attachment_guard did not sniff as an image.
				auto* const link = figure->addNew<Wt::WAnchor>(Wt::WLink{url});
				link->setId("attachment-file-" + id_text);
				// Plain BEFORE setText: display_name is the uploader's own
				// filename. Constructing WAnchor with a text argument would
				// build its WText at XHTML first.
				link->setTextFormat(Wt::TextFormat::Plain);
				link->setText(Wt::WString::fromUTF8(entry.display_name));
			}

			auto* const caption = figure->addNew<Wt::WText>();
			caption->setHtmlTagName("figcaption");
			// Not optional, ever: this is what makes alt="" honest rather than
			// a loophole, and what someone who cannot see the image gets in
			// its place.
			caption->setTextFormat(Wt::TextFormat::Plain);
			caption->setText(Wt::WString::fromUTF8(entry.display_name + " · " + human_size(entry.byte_size) + " · " +
			                                       uploader_name(entry.uploader_id) + " · " +
			                                       entry.created_at.toString("d MMM yyyy, HH:mm").toUTF8()));

			// The alt text in full, on its own line, because it is one of the
			// two person-identifying fields a reviewer is reading this screen
			// to find (the filename is the other) and the figcaption does not
			// carry it.
			add_paragraph(row, entry.alt_text.empty() ? std::string{"Alt text: none was given."}
			                                          : "Alt text: " + entry.alt_text);

			auto* const task_line = row->addNew<Wt::WContainerWidget>();
			task_line->setHtmlTagName("p");

			auto* const task_lead = task_line->addNew<Wt::WText>();
			set_plain_text(task_lead, "On task: ");

			auto* const task_link = task_line->addNew<Wt::WAnchor>(
			  Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::tasks_path} + "/" + std::to_string(entry.task_id)});
			task_link->setId("attachment-task-" + id_text);
			task_link->setTextFormat(Wt::TextFormat::Plain);
			// NEVER the raw task_title: all_attachments() deliberately lists an
			// attachment whose task row has gone, with an EMPTY title rather
			// than hiding the row (see task_db_collab.cpp's own comment — an
			// orphaned photograph is precisely the one a takedown request has
			// the hardest time finding). Rendered verbatim that is an anchor
			// with no text at all: an axe `link-name` violation, and a link a
			// coach can neither see nor click. The id stays the same either
			// way, so nothing addressing this row has to know which case it
			// got.
			//
			// Unreachable today — add_attachment refuses a task that does not
			// exist, and tasks are archived rather than deleted — so this is
			// consistency with the query's own choice to surface orphans, not
			// a live defect being fixed.
			task_link->setText(Wt::WString::fromUTF8(
			  entry.task_title.empty() ? "task " + std::to_string(entry.task_id) + " (no longer on the board)"
			                           : entry.task_title));

			if(entry.task_archived)
			{
				// Real words, never a colour or an icon alone: an archived
				// task's attachment is the case this screen most exists for,
				// and "which of these is old" must be legible to a screen
				// reader too.
				auto* const marker = task_line->addNew<Wt::WText>();
				marker->setStyleClass("archived-marker");
				set_plain_text(marker, " — Archived");
			}

			if(!can_take_down)
			{
				// Belt to the route's braces. /admin is gated on
				// administer_site and coach and admin are the only roles
				// holding both that and use_task_board today, but this control
				// must not depend on that coincidence holding forever.
				return;
			}

			if(m_confirming.has_value() && *m_confirming == entry.id)
			{
				build_confirm(row, entry);
				return;
			}

			auto* const actions = row->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const remove = actions->addNew<Wt::WPushButton>("Remove");
			remove->setId("attachment-remove-" + id_text);
			remove->setStyleClass("button button-danger");
			// Opens the confirm step and nothing else. This press must never
			// reach remove_attachment — see the header's rule about the undo
			// that does not exist.
			remove->clicked().connect(
			  [this, id = entry.id]
			  {
				  m_confirming = id;
				  build();
			  });
		}

		void attachment_review_screen::build_confirm(Wt::WContainerWidget* row,
		                                             const tasks::attachment_review_entry& entry)
		{
			const auto id_text = std::to_string(entry.id);

			auto* const box = row->addNew<Wt::WContainerWidget>();
			box->setId("attachment-remove-confirm-box-" + id_text);
			box->setStyleClass("delete-warning");

			// On the screen, not in window.confirm: the admin surface works
			// with JavaScript off, so a scripted dialog is not the gate. The
			// emphasis is a real <strong> element because set_plain_text would
			// (correctly) escape markup inside a plain WText.
			auto* const warning = box->addNew<Wt::WContainerWidget>();
			warning->setHtmlTagName("p");
			warning->setId("attachment-remove-warning-" + id_text);

			auto* const warning_lead = warning->addNew<Wt::WText>();
			set_plain_text(warning_lead, "Removing this file deletes it from the server and from its task's "
			                             "thread immediately, and ");

			auto* const warning_undo = warning->addNew<Wt::WText>();
			warning_undo->setHtmlTagName("strong");
			set_plain_text(warning_undo, "cannot be undone");

			auto* const warning_tail = warning->addNew<Wt::WText>();
			set_plain_text(warning_tail, ". There is no unpublish and no restore for an attachment, unlike a "
			                             "person on the media screen or a deleted comment: after this, the task's "
			                             "timeline is the only surviving record that the file ever existed.");

			// The label is a fixed string, never the filename: WLabel renders
			// at XHTML by default (see form_field.cpp), and display_name is
			// the uploader's own text. Only one confirm step is ever open, so
			// "this file" is unambiguous.
			//
			// The copy says WHO SEES IT and THAT IT IS PERMANENT, and neither
			// half is decoration. What is typed here goes onto the task's
			// timeline as a task_field_change row, and task_editor's
			// rebuild_history() is unconditional — every holder of
			// use_task_board reads "Reason: → <this text>" on that task, not
			// only coaches. And there is no delete path for task_field_change
			// or task_event anywhere in this codebase: unlike a comment, which
			// soft-deletes, this cannot be edited or removed afterwards by any
			// screen or any store method. A coach honouring a request about a
			// student will reach for that student's name here by reflex, and
			// that would publish a new permanent disclosure in the course of
			// removing one. "(optional)" alone did not say any of that.
			auto reason_field =
			  add_form_field(box, "attachment-remove-reason-" + id_text,
			                 "Why is this being removed? (optional — every member of the task board can read "
			                 "this on the task's timeline, permanently: it cannot be edited or removed "
			                 "afterwards, so do not name a student here)",
			                 std::make_unique<Wt::WLineEdit>(), false);
			m_reason = reason_field.control;

			auto* const actions = box->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const confirm = actions->addNew<Wt::WPushButton>("Confirm removal");
			confirm->setId("attachment-remove-confirm-" + id_text);
			confirm->setStyleClass("button button-danger");
			confirm->clicked().connect([this, id = entry.id] { remove_now(id); });

			auto* const cancel = actions->addNew<Wt::WPushButton>("Cancel");
			cancel->setId("attachment-remove-cancel-" + id_text);
			cancel->setStyleClass("button");
			cancel->clicked().connect(
			  [this]
			  {
				  m_confirming.reset();
				  build();
			  });
		}

		void attachment_review_screen::remove_now(long long id)
		{
			// Read BEFORE the rebuild below destroys the control.
			const auto reason = m_reason == nullptr ? std::string{} : m_reason->valueText().toUTF8();
			m_confirming.reset();
			m_reason = nullptr;

			// The actor's ROW, re-read here and nowhere earlier. There is no
			// undo for what the next call does — no soft delete, no
			// unpublish, no restore — so this is the one write on this screen
			// that must not run on authority derived at render time.
			//
			// A removed account is signed out rather than refused: see
			// revocation.hpp. The refusal below then falls out of it anyway,
			// because a cleared session holds no capabilities.
			const auto actor = refresh_actor(m_users, m_session, m_on_signed_out);

			// Re-derived from the session the refresh just wrote through,
			// never trusted from the render that built the button.
			if(!tasks::permissions_for(m_session.capabilities, m_db.settings()).take_down_attachments)
			{
				build();
				report(actor == actor_state::signed_out
				         ? signed_out_message("removed")
				         : access_changed_message("removed", "take down task attachments"));
				return;
			}

			// allow_archived is TRUE here, and this screen is the only caller
			// that passes it. A takedown request does not care that a task was
			// archived, and archived tasks are where the oldest photographs
			// live — see task_db::remove_attachment's own comment on why the
			// exception is named per call rather than built into the method.
			//
			// A blank or whitespace-only reason writes no reason row at all;
			// remove_attachment decides that itself, so nothing here trims.
			//
			// m_session.user_id, read now rather than captured at
			// construction, for the same reason the permission above is: the
			// actor written onto the task's timeline should be whoever is
			// signed in when the row is written.
			const auto outcome =
			  m_db.remove_attachment(id, m_session.user_id, reason, /*allow_archived=*/true, m_media_dir);

			build();

			if(outcome.row_removed && outcome.file_remains)
			{
				// The row went and the BYTES DID NOT, so this is not a
				// takedown yet — /attachment/<id>.<kind> is served straight off
				// disk without consulting the row that just went, and the row
				// was this screen's only way to list that file. Nobody can
				// reach it from here again, so the path has to go in front of
				// the operator now, in the error summary rather than the live
				// region: this is the mirror of people_editor's "backups may
				// remain in <dir>" and it is the same class of half-finished
				// takedown.
				report("Removed from the board, but the file itself could not be deleted from the server, so the "
				       "takedown is NOT complete: it is still being served to everyone on the board. Delete "
				       + outcome.file_path.string() + " by hand — the server said: " + outcome.file_error
				       + ". The removal is recorded on the task's timeline either way, and this screen can no "
				         "longer list this file.");
				return;
			}

			if(outcome.row_removed)
			{
				announce("The file was removed. Its task's timeline records the removal, and the reason if one "
				         "was given.");
				return;
			}
			// Not an error worth a stack trace: the likeliest cause is that
			// someone else took the same file down while this screen was open,
			// which is a race with no bad outcome — the file is gone either
			// way.
			report("That file is no longer there — it was already removed while this screen was open. Nothing "
			       "was changed.");
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_attachment_review(const render_context& ctx)
	{
		return std::make_unique<attachment_review_screen>(ctx);
	}
} // namespace admin
