#include "dashboard_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WServer.h>
#include <Wt/WText.h>

#include <filesystem>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/content_export.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/revision_db.hpp"
#include "contact/contact_db.hpp"
#include "media/media_scanner.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		// Occurrences of `marker` in `text`, not lines containing it.
		//
		// README.md counts these with `grep -rn NEEDS-INPUT content/`, which
		// counts lines — and a fixture body is one JSON string with embedded
		// \n, so several markers in one page's body are one grep line and
		// several things the team still owes. Occurrences is the honest
		// number; the report says which it is.
		int count_occurrences(const std::string& text, const std::string& marker)
		{
			if(marker.empty())
			{
				return 0;
			}

			int         found = 0;
			std::size_t at    = text.find(marker);
			while(at != std::string::npos)
			{
				++found;
				at = text.find(marker, at + marker.size());
			}
			return found;
		}

		// Where the Export content button writes.
		//
		// The server's app root, which is the same root main.cpp resolves
		// northtown.db and the seed directory against — so an export lands
		// beside the fixtures the site was seeded from, not in whatever
		// directory the server process happened to be started in.
		//
		// WServer::instance() is checked rather than assumed:
		// WApplication::appRoot() dereferences it unconditionally, and a
		// widget constructed under Wt::Test without a server would segfault
		// inside a getter instead of failing a check.
		std::filesystem::path export_destination()
		{
			const auto* const server = Wt::WServer::instance();
			return std::filesystem::path{server == nullptr ? std::string{} : server->appRoot()} / "content";
		}

		class dashboard_screen: public admin_shell
		{
		public:
			explicit dashboard_screen(const render_context& ctx);

		private:
			void build();
			void add_export_section();
			void export_now();
			void report(const std::string& message);
			void announce(const std::string& message);

			// References to the stores, never to the render_context: that
			// struct is built on the stack by the page controller and lives
			// only for the duration of the render, while the export button's
			// handler fires long after it has gone.
			content_db&  m_content;
			media_db&    m_media;
			contact_db&  m_contact;
			revision_db& m_revisions;
			// A value, not a reference, for the same reason: find_orphan_files
			// needs it inside build(), which export_now()'s own handler
			// pattern shows runs long after the render_context that carried
			// it has gone. std::filesystem::path is cheap to copy.
			std::filesystem::path m_media_dir;

			// Both live outside m_body, which build() clears: the sentence
			// saying what an export just did — or refused to do — must survive
			// the rebuild it triggers.
			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_body{nullptr};
		};

		dashboard_screen::dashboard_screen(const render_context& ctx):
		  // Titled for the surface rather than for its nav label ("Overview"
		  // reads as a section heading, not as the name of the page you have
		  // just arrived at), and matching the browser title northtown_app
		  // sets alongside it.
		  admin_shell{screen::dashboard, "Site administration"},
		  m_content{ctx.content},
		  m_media{ctx.media},
		  m_contact{ctx.contact_store},
		  m_revisions{ctx.revisions},
		  m_media_dir{ctx.media_dir}
		{
			m_summary = add_error_summary(body(), "dashboard-summary");
			m_live    = add_live_region(body());

			m_body = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void dashboard_screen::report(const std::string& message)
		{
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void dashboard_screen::announce(const std::string& message)
		{
			m_summary->hide();
			set_plain_text(m_live, message);
		}

		void dashboard_screen::build()
		{
			m_body->clear();

			add_paragraph(m_body,
			              "What the site currently holds, what it is still missing, and what changed recently. "
			              "Choose a section above to edit.");

			// EVERY read this screen makes, in one place and inside one try.
			//
			// The first version wrapped only serialise_content, with a comment
			// claiming the throw was unreachable because to_json always emits
			// valid JSON. That was true of the serialiser and wrong about the
			// function: serialise_content also does database I/O, and Wt::Dbo
			// throws a std::exception subclass on an unreadable database
			// ("file is not a database"). So the catch was reachable — and
			// useless, because referenced_asset_keys() and revisions.recent()
			// sit on the same broken connection and threw two lines later,
			// outside it. A guard that converts one uncaught throw into a
			// caught one and then throws anyway is worse than none: it tells
			// the next reader the screen is protected when it is not.
			//
			// Gathering first and rendering afterwards is also what keeps a
			// mid-render throw from leaving half a dashboard on screen.
			//
			// This is precisely the state in which a coach opens /admin to find
			// out what is wrong, so it has to render something rather than 500.
			serialised_content       snapshot;
			std::vector<std::string> unresolved;
			std::vector<std::string> orphans;
			std::vector<revision_entry> revisions;
			int                      markers   = 0;
			int                      unhandled = 0;
			std::string              read_error;
			try
			{
				// Serialised once and used twice: the counts, and the
				// NEEDS-INPUT total. Counting markers over exactly the bytes an
				// export would write is what keeps this number equal to what
				// `grep -c NEEDS-INPUT` finds in the exported files — a second,
				// separate definition of "tier-1 text" would drift from it the
				// first time a field was added.
				snapshot = serialise_content(m_content);
				for(const auto& file: snapshot.files)
				{
					markers += count_occurrences(file.text, needs_input_marker);
				}

				// Assets are absent at build time by design, so a fixture
				// pointing at an image the media store does not provide is
				// invisible everywhere except startup's stderr — which nobody
				// reads on a running server. This is where a coach sees it.
				unresolved = media::find_unresolved(m_media, m_content.referenced_asset_keys());

				// The other direction from unresolved: a file on disk that no
				// asset names. Harmless — nothing serves it, because nothing
				// names it — but a coach who uploaded something and then hit a
				// refusal deserves to know the file is still there, especially
				// when it might be a photograph of a student.
				orphans = find_orphan_files(m_media, m_media_dir);

				revisions = m_revisions.recent(dashboard_revision_limit);

				unhandled = static_cast<int>(m_contact.unhandled_count());
			}
			catch(const std::exception& e)
			{
				read_error = e.what();
			}

			if(!read_error.empty())
			{
				// Said out loud, and the tables left off entirely rather than
				// drawn with zeroes in them. A dashboard reporting "0 pages" on
				// a site that has eleven is worse than one reporting nothing:
				// zero is a number a coach would act on.
				add_paragraph(m_body,
				              "The site's content could not be read, so there is nothing to show here and the "
				              "Export content button below will refuse: " +
				                read_error)
				  ->setId("dashboard-read-error");

				// The export section still renders. It is the one control on
				// this screen that might help, export_content catches its own
				// failures, and a screen that offered nothing at all would send
				// a coach to the command line with no idea what to run.
				add_export_section();
				return;
			}

			add_heading(m_body, "h2", "At a glance");

			auto* const rows = add_table(m_body, "Content at a glance", {"What", "How many"});

			const auto add_count_row = [rows](const std::string& label, int value, const std::string& id)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const header = row->addNew<Wt::WContainerWidget>();
				header->setHtmlTagName("th");
				// Row header, not a column one. Without the scope a screen
				// reader cannot tell which is which, and axe flags the table.
				header->setAttributeValue("scope", "row");
				auto* const header_text = header->addNew<Wt::WText>();
				set_plain_text(header_text, label);

				add_cell(row, std::to_string(value))->setId(id);
			};

			add_count_row("Pages", snapshot.pages, "count-pages");
			add_count_row("Robots", snapshot.robots, "count-robots");
			add_count_row("Sponsors", snapshot.sponsors, "count-sponsors");
			add_count_row("Events", snapshot.events, "count-events");
			add_count_row("Images referenced but missing", static_cast<int>(unresolved.size()), "count-unresolved");
			add_count_row("Image files with no manifest entry", static_cast<int>(orphans.size()), "count-orphans");
			add_count_row("NEEDS-INPUT markers", markers, "count-needs-input");
			add_count_row("Contact messages needing a reply", unhandled, "count-unhandled");

			if(!unresolved.empty())
			{
				// Named, not just counted. "Three images are missing" is not
				// something anyone can act on; the keys are.
				std::string keys;
				for(const auto& key: unresolved)
				{
					keys += keys.empty() ? "" : ", ";
					keys += key;
				}
				add_paragraph(m_body,
				              "Content refers to these image keys, and the media store has no image for them: " +
				                keys +
				                ". Add them to media/manifest.json, or remove the reference from the content.")
				  ->setId("dashboard-unresolved");
			}

			if(!orphans.empty())
			{
				// Named, not just counted, for the same reason as unresolved
				// above — and because one of these files might be a student's
				// photograph left over from an upload that was never finished.
				std::string names;
				for(const auto& path: orphans)
				{
					names += names.empty() ? "" : ", ";
					names += path;
				}
				add_paragraph(m_body,
				              "These image files are in the media store but no content refers to them: " + names +
				                ". They are not served and they are harmless, but if one of them is a photograph "
				                "of a student it is still on the server.")
				  ->setId("dashboard-orphans");
			}

			add_heading(m_body, "h2", "Recent changes");

			if(revisions.empty())
			{
				// Not an empty table. A table with headings and no rows reads
				// as a broken screen; the sentence says which it is.
				add_paragraph(m_body, "Nothing has been edited yet, so there is no history to show.")
				  ->setId("dashboard-history-empty");
			}
			else
			{
				auto* const revision_rows = add_table(m_body, "The most recent changes", {"When", "Kind", "What changed"});
				for(const auto& revision: revisions)
				{
					auto* const row = revision_rows->addNew<Wt::WContainerWidget>();
					row->setHtmlTagName("tr");

					add_cell(row, revision.created_at.toString("yyyy-MM-dd HH:mm").toUTF8(), "revision-when");
					add_cell(row, kind_word(revision.kind), "revision-kind");
					add_cell(row, revision.summary, "revision-summary");
				}
			}

			auto* const history_link =
			  m_body->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/history"});
			history_link->setTextFormat(Wt::TextFormat::Plain);
			history_link->setText("See the full history, and revert a change");

			add_export_section();
		}

		void dashboard_screen::add_export_section()
		{
			add_heading(m_body, "h2", "Export content");

			add_paragraph(m_body,
			              "Writes every page, robot, sponsor and event back out to " + export_destination().string() +
			                " as the same JSON files the site is seeded from. Nothing else is touched: contact "
			                "submissions, accounts and the media store are not part of an export, and this does not "
			                "change anything on the public site. Commit the result when you want a reviewable "
			                "snapshot of what the site says today.");

			// A button, not a link and not a form: every mutation on this site
			// is a button, and the flow works with JavaScript disabled.
			auto* const export_button = m_body->addNew<Wt::WPushButton>("Export content");
			export_button->setId("export-content");
			export_button->setStyleClass("button button-primary");
			export_button->clicked().connect([this] { export_now(); });
		}

		void dashboard_screen::export_now()
		{
			const auto destination = export_destination();
			const auto result      = export_content(m_content, destination);

			if(!result.errors.empty())
			{
				// Each error names the path it could not write. A message that
				// said only "the export failed" would send a coach looking in
				// the directory they expected rather than the one the server
				// actually used.
				//
				// EVERY error, not just the first. export_content's no-clobber
				// guard pushes one error PER COLLECTION, so a wrong-database
				// export commonly yields two to four of them, and
				// content_export.cpp states the contract in as many words: "An
				// operator who fixed one refusal only to hit the next would
				// reasonably conclude the command was broken rather than that
				// their --approot was." The CLI prints all of them. Reporting
				// only errors.front() here produced exactly the experience that
				// comment calls unacceptable.
				std::string joined;
				for(const auto& error: result.errors)
				{
					if(!joined.empty())
					{
						joined += ' ';
					}
					joined += error;
					// The messages are inconsistently punctuated — some end in
					// a full stop, others in a quoted path. Without this, two
					// of them run together in one paragraph and read as a
					// single sentence.
					if(joined.back() != '.')
					{
						joined += '.';
					}
				}

				report("Nothing was exported. " + joined);
				return;
			}

			announce("Exported " + std::to_string(result.pages) + " pages, " + std::to_string(result.robots) +
			         " robots, " + std::to_string(result.sponsors) + " sponsors and " + std::to_string(result.events) +
			         " events to " + destination.string() + ".");
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_dashboard(const render_context& ctx)
	{
		return std::make_unique<dashboard_screen>(ctx);
	}
} // namespace admin
