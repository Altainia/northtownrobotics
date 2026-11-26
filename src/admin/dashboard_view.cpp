#include "dashboard_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WImage.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WServer.h>
#include <Wt/WText.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/content_export.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/image_picker.hpp"
#include "admin/media_review.hpp"
#include "admin/media_worklist.hpp"
#include "admin/revision_db.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_store.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"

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

		// The row a popup step's buttons sit in (_dialog.scss), as the review
		// popups' own (media_review.cpp).
		Wt::WContainerWidget* add_button_row(Wt::WContainerWidget* parent)
		{
			auto* const row = parent->addNew<Wt::WContainerWidget>();
			row->setStyleClass("review-actions");
			return row;
		}

		// What the dashboard's image section needs, gathered before anything
		// is drawn (see build()'s comment on why gathering comes first).
		struct image_worklists
		{
			// Set when media/manifest.json could not be read: the three lists
			// are then not computed at all, because a list worked out from a
			// partly-parsed manifest would report every entry the parse
			// dropped as missing or every file it named as unlisted.
			bool                              unreadable{false};
			// Set when it parsed but failed validation: the lists are worked
			// out from the whole document, and a sentence says the list has
			// errors to fix on Media.
			bool                              invalid{false};
			std::vector<std::string>          unfinished_uploads;
			std::vector<missing_image>        missing;
			std::vector<media::unlisted_file> unlisted;
			std::vector<asset_entry>          unused;
		};

		// One of the two lists whose rows a review can resolve, as it is on
		// screen now: rows leave it one at a time, so it is kept rather than
		// re-rendered, and focus can move to the row beside the one that went.
		struct worklist_state
		{
			struct row
			{
				Wt::WContainerWidget* item{nullptr};
				// The row's Review or Add image button: null until the
				// scripted slot builds it, and without JavaScript for good.
				Wt::WPushButton*      review{nullptr};
				media::unlisted_file  file;  // the unlisted list's rows
				// The unused list's rows; for the missing list's, only the key.
				asset_entry           asset;
				// A missing row's lines saying where the key is used, redrawn
				// when a re-point leaves the row in the list.
				Wt::WContainerWidget* uses{nullptr};
			};

			std::string           id;
			std::string           empty_sentence;
			std::string           explanation;
			Wt::WContainerWidget* section{nullptr};
			Wt::WText*            heading{nullptr};
			Wt::WText*            explanation_text{nullptr};
			Wt::WText*            empty_text{nullptr};
			Wt::WContainerWidget* list{nullptr};
			// A std::list, so a row's address — which its Review button's
			// handler holds — survives the others being erased.
			std::list<row> rows;
		};

		class dashboard_screen: public admin_shell
		{
		public:
			explicit dashboard_screen(const render_context& ctx);

		private:
			void build();
			void add_image_worklists(const image_worklists& images);
			// A section with a heading, a sentence on what it lists, and the
			// list — or, when there is nothing in it, a sentence instead of an
			// empty <ul>. Fills `out`; out.list is null when the list is empty.
			void add_worklist_section(worklist_state&    out,
			                          const std::string& id,
			                          const std::string& heading,
			                          const std::string& explanation,
			                          bool               empty,
			                          const std::string& empty_sentence);
			// The <ul> for a list gaining its first row after it was empty.
			Wt::WContainerWidget* ensure_list(worklist_state& state);
			void add_unlisted_row(const media::unlisted_file& file);
			void add_unused_row(const asset_entry& asset);
			// The Review button, or the sentence that stands in for it
			// without JavaScript.
			void add_review_slot(worklist_state& state, worklist_state::row& row, const std::string& subject,
			                     const std::string& without_script);
			// A row's one button — `label`, named "<label> <subject>" — or the
			// sentence that stands in for it without JavaScript.
			void add_action_slot(worklist_state::row& row, const std::string& label,
			                     const std::string& button_id, const std::string& subject,
			                     const std::string& without_script, std::function<void()> action);
			void open_review(worklist_state& state, worklist_state::row& row);
			// A missing row's lines saying where its key is used.
			void fill_uses(worklist_state::row& row, const std::vector<image_reference>& uses);
			// A missing row's Add image: the picker on its Add tab with the key
			// filled in, and a Choose tab whose Use re-points every reference
			// to the key at the chosen image, after a summary.
			void open_add_image(worklist_state::row& row);
			// The summary a re-point is confirmed from, inside the picker.
			void show_repoint_summary(const picker_review& step, const std::string& missing_key,
			                          const std::string& chosen_key, std::shared_ptr<repoint_outcome> result);
			// After a confirmed re-point: the row leaves the list only when
			// nothing still refers to its key, and the dashboard says what
			// changed, was skipped, or was not editable.
			void finish_repoint(worklist_state::row& row, const std::string& missing_key,
			                    const std::string& chosen_key, const repoint_outcome& outcome);
			// After a review resolved `row`: it leaves the list, the counts
			// follow, and focus moves to the next row's Review button, else
			// the previous one's, else the section's heading.
			void resolve_row(worklist_state& state, worklist_state::row& row);
			// Takes `it` off its list, giving way to the empty sentence when it
			// was the last, and updates the count. Focus is the caller's.
			void remove_row(worklist_state& state, std::list<worklist_state::row>::iterator it);
			// After the image list or a reference changed (an adoption, an Add
			// image upload, a re-point), from a fresh read: a missing row whose
			// key is listed now, or that nothing refers to any more, leaves;
			// one still missing has its uses redrawn; an unused row whose
			// image is used now leaves; and an image nothing uses yet gains
			// a row; an unlisted row whose file is listed now leaves. Focus is the
			// caller's: resolve_row the row acted on first.
			void sync_after_adoption();
			// "At a glance", redrawn from the worklists as they are on
			// screen now: a row only for a count above zero, the image list
			// being unreadable as a row of its own, and one sentence when
			// nothing needs attention. Called once the worklists are built
			// and again after anything changes them, so a review can take a
			// row away and an adoption can bring one (or the whole table)
			// back.
			void rebuild_glance();
			// announce(), with "Nothing needs attention right now." after
			// the message when the change it reports emptied the glance.
			// Polite only: the glance changing is never an alert.
			void announce_change(const std::string& message);
			void add_export_section();
			void export_now();

			// References to the stores, never to the render_context: that
			// struct is built on the stack by the page controller and lives
			// only for the duration of the render, while the export button's
			// handler fires long after it has gone.
			content_db&             m_content;
			media::manifest_writer& m_manifest;
			revision_db&            m_revisions;
			// A value, not a reference, for the same reason: the worklists
			// need it inside build(), which export_now()'s own handler
			// pattern shows runs long after the render_context that carried
			// it has gone. std::filesystem::path is cheap to copy.
			std::filesystem::path m_media_dir;
			// A COPY of the whole context for the review popups, whose
			// actions take one (media_editor.hpp): media_editor_screen's
			// m_ctx comment says why a copy is safe where a reference is not.
			render_context m_ctx;

			// Both live outside m_body, which build() clears: the sentence
			// saying what an export just did — or refused to do — must survive
			// the rebuild it triggers. The review dialog too: one, shared by
			// every row.
			Wt::WContainerWidget* m_body{nullptr};
			ui::modal_dialog*     m_dialog{nullptr};

			// The missing list is kept too: an adoption or an Add image can
			// resolve its rows, so they leave it one at a time like the other
			// two lists' rows.
			worklist_state m_missing;
			worklist_state m_unlisted;
			worklist_state m_unused;
			int            m_review_serial{0};
			int            m_add_serial{0};

			// The glance's contents, cleared and refilled by rebuild_glance.
			// Inside m_body, so build() clearing that takes it too.
			Wt::WContainerWidget* m_glance{nullptr};
			// What rebuild_glance cannot read off the worklists: the
			// NEEDS-INPUT total, which nothing on this screen changes, and
			// whether the image list could be read, or read but failed
			// validation, at build time.
			int  m_markers{0};
			bool m_images_unreadable{false};
			bool m_images_invalid{false};
			// Whether the glance showed anything before its last rebuild,
			// and whether that rebuild emptied it with nothing said yet.
			bool m_glance_had_rows{false};
			bool m_glance_emptied{false};
		};

		dashboard_screen::dashboard_screen(const render_context& ctx):
		  // Titled for the surface rather than for its nav label ("Overview"
		  // reads as a section heading, not as the name of the page you have
		  // just arrived at), and matching the browser title northtown_app
		  // sets alongside it.
		  admin_shell{screen::dashboard, "Site administration"},
		  m_content{ctx.content},
		  m_manifest{ctx.manifest},
		  m_revisions{ctx.revisions},
		  m_media_dir{ctx.media_dir},
		  m_ctx{ctx}
		{
			attach_status("dashboard-summary");

			m_body   = body()->addNew<Wt::WContainerWidget>();
			m_dialog = body()->addNew<ui::modal_dialog>("review-dialog", "Review");
			build();
		}

		void dashboard_screen::build()
		{
			m_body->clear();
			m_missing  = worklist_state{};
			m_unlisted = worklist_state{};
			m_unused   = worklist_state{};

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
			image_worklists          images;
			std::vector<revision_entry> revisions;
			int                      markers   = 0;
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

				// An entry still naming pending/ is an upload interrupted
				// after its entry was saved (media/media_store.hpp). Finished
				// here as well as at startup, BEFORE the lists are worked out,
				// so a finished upload is listed as the image it now is rather
				// than as a file nothing serves yet.
				images.unfinished_uploads = media::finish_pending_uploads(m_manifest, m_media_dir);

				// The manifest as it is on disk now, not the database derived
				// from it: the manifest is authoritative, and the derived
				// tables lag it whenever a rescan was incomplete.
				//
				// Only a PARSE failure stops the lists. load() also reports
				// validate_manifest's errors (an entry whose file was removed
				// by hand, empty alt text), and then returns the whole parsed
				// document on purpose — so the lists are still right, and one
				// bad entry must not hide all three. The entry's own fault is
				// said in a sentence pointing at Media, which can fix it.
				const auto loaded = m_manifest.load();
				images.invalid    = !loaded.errors.empty() && !loaded.parse_failed;
				if(loaded.parse_failed)
				{
					images.unreadable = true;
				}
				else
				{
					// Assets are absent at build time by design, so content
					// pointing at an image the media store does not provide is
					// invisible everywhere except startup's stderr — which
					// nobody reads on a running server. This is where a coach
					// sees it.
					const auto refs = collect_image_references(m_content, loaded.document);
					images.missing  = find_missing_images(refs, loaded.document);
					images.unused   = find_unused_images(refs, loaded.document);
					// The other direction: a file on disk that no entry names.
					// One under img/ is PUBLIC — served from disk without the
					// manifest being consulted — and might be a photograph of
					// a student.
					images.unlisted = media::find_unlisted_files(loaded.document, m_media_dir);
				}

				revisions = m_revisions.recent(dashboard_revision_limit);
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

			// One section, its contents redrawn whenever a worklist below
			// changes. Only work is counted here: what the site holds
			// (pages, robots, sponsors, events) is nothing to act on, and
			// unhandled contact messages are counted on the Inbox tab.
			auto* const glance = m_body->addNew<Wt::WContainerWidget>();
			glance->setHtmlTagName("section");
			glance->setId("dashboard-glance");
			add_heading(glance, "h2", "At a glance")->setId("dashboard-glance-heading");
			glance->setAttributeValue("aria-labelledby", "dashboard-glance-heading");
			m_glance            = glance->addNew<Wt::WContainerWidget>();
			m_markers           = markers;
			m_images_unreadable = images.unreadable;
			m_images_invalid    = images.invalid;
			m_glance_had_rows   = false;
			m_glance_emptied    = false;

			add_image_worklists(images);
			// After the worklists: the glance counts their rows.
			rebuild_glance();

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
			set_plain_text(history_link, "See the full history, and revert a change");

			add_export_section();

			// The door terminals are an admin's alone, by role (attendance
			// spec §1), so a coach is not offered a link that 404s.
			if(m_ctx.session.user_role == auth::role::admin)
			{
				add_heading(m_body, "h2", "Attendance terminals");
				add_paragraph(m_body,
				              "Register the numpad by the door, revoke its key, and see the entries the site "
				              "refused from it.");
				auto* const terminals = m_body->addNew<Wt::WAnchor>(
				  Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::attendance_terminals_path}});
				terminals->setId("dashboard-terminals-link");
				set_plain_text(terminals, "Manage attendance terminals");
			}
		}

		void dashboard_screen::add_image_worklists(const image_worklists& images)
		{
			if(!images.unfinished_uploads.empty())
			{
				// Key-free, every one of them (finish_pending_uploads' own
				// contract), and each already a whole sentence saying what
				// happened — so no prefix: "an upload is unfinished" in front
				// of "uploads could not be checked" would state something
				// nobody knows.
				report(text::join(images.unfinished_uploads, " "));
			}

			if(images.unreadable)
			{
				add_paragraph(m_body,
				              "The image list (media/manifest.json) could not be read, so the images that are "
				              "missing, unused or not in the list cannot be worked out. Open Media to see what is "
				              "wrong with it.")
				  ->setId("dashboard-images-unreadable");
				return;
			}

			if(images.invalid)
			{
				add_paragraph(m_body,
				              "The image list (media/manifest.json) has errors, so no change to it can be saved "
				              "until they are fixed. Open Media to see what they are. The lists below are worked "
				              "out from it as it stands.")
				  ->setId("dashboard-images-invalid");
			}

			add_worklist_section(m_missing, "dashboard-missing", "Images referenced but missing",
			                     "Content refers to these image keys, and the image list has no image for them, so "
			                     "each place below shows alt text or nothing where its picture should be.",
			                     images.missing.empty(), "No content refers to an image that is missing.");
			if(auto* const list = m_missing.list; list != nullptr)
			{
				for(const auto& row: images.missing)
				{
					auto& kept     = m_missing.rows.emplace_back();
					kept.asset.key = row.key;
					kept.item      = list->addNew<Wt::WContainerWidget>();
					auto* const item = kept.item;
					item->setHtmlTagName("li");
					item->setStyleClass("worklist-row");

					auto* const details = item->addNew<Wt::WContainerWidget>();
					details->setStyleClass("worklist-details");
					add_text(details, row.key, "worklist-key");
					kept.uses = details->addNew<Wt::WContainerWidget>();
					fill_uses(kept, row.uses);

					add_action_slot(kept, "Add image", "dashboard-missing-add-" + std::to_string(++m_add_serial),
					                "for " + row.key,
					                "Adding or choosing an image for \"" + row.key +
					                  "\" needs JavaScript, which is off in this browser. Without it, add the image "
					                  "to media/img/ on the server and its entry to media/manifest.json by hand, or "
					                  "type an existing image's key into each place listed above.",
					                [this, &kept] { open_add_image(kept); });
				}
			}

			add_worklist_section(m_unlisted, "dashboard-unlisted", "Image files not in the image list",
			                     "No entry in the image list names these files. A file under img/ is reachable by "
			                     "anyone who knows its address until it is deleted or added to the list; one under "
			                     "pending/ is left over from an upload that did not finish, and is not served but is "
			                     "still on the server.",
			                     images.unlisted.empty(), "Every image file is in the image list.");
			for(const auto& file: images.unlisted)
			{
				add_unlisted_row(file);
			}

			add_worklist_section(m_unused, "dashboard-unused", "Unused images",
			                     "These images are in the image list, but no page, robot, sponsor, gallery entry, "
			                     "staff photo or alumni photo uses them. They are still reachable by anyone who "
			                     "knows their address.",
			                     images.unused.empty(), "Every image in the image list is used.");
			for(const auto& asset: images.unused)
			{
				add_unused_row(asset);
			}
		}

		void dashboard_screen::add_worklist_section(worklist_state&    out,
		                                            const std::string& id,
		                                            const std::string& heading,
		                                            const std::string& explanation,
		                                            bool               empty,
		                                            const std::string& empty_sentence)
		{
			out.id             = id;
			out.explanation    = explanation;
			out.empty_sentence = empty_sentence;

			out.section = m_body->addNew<Wt::WContainerWidget>();
			out.section->setHtmlTagName("section");
			out.section->setId(id);
			out.section->setStyleClass("worklist");

			// An id on the heading, and the section labelled by it: focus
			// moves here when the last row of a list is resolved.
			out.heading = add_heading(out.section, "h2", heading);
			out.heading->setId(id + "-heading");
			out.section->setAttributeValue("aria-labelledby", id + "-heading");

			if(empty)
			{
				out.empty_text = add_paragraph(out.section, empty_sentence);
				out.empty_text->setId(id + "-empty");
				return;
			}
			ensure_list(out);
		}

		Wt::WContainerWidget* dashboard_screen::ensure_list(worklist_state& state)
		{
			if(state.list != nullptr)
			{
				return state.list;
			}
			if(state.empty_text != nullptr)
			{
				state.section->removeWidget(std::exchange(state.empty_text, nullptr));
			}
			state.explanation_text = add_paragraph(state.section, state.explanation);
			state.list             = state.section->addNew<Wt::WContainerWidget>();
			state.list->setHtmlTagName("ul");
			state.list->setStyleClass("worklist-list");
			return state.list;
		}

		void dashboard_screen::add_unlisted_row(const media::unlisted_file& file)
		{
			auto* const list = ensure_list(m_unlisted);
			auto&       row  = m_unlisted.rows.emplace_back();
			row.file         = file;
			row.item         = list->addNew<Wt::WContainerWidget>();
			auto* const item = row.item;
			item->setHtmlTagName("li");
			item->setStyleClass("worklist-row");

			// The picture comes from the admin-only preview, never /asset/: a
			// file nobody published is not loaded from the public route.
			// Empty alt, as for an unused image: the path is right beside it.
			// A file whose bytes are not an image sniff knows gets words instead,
			// because the preview answers it 404 and an <img> there would be a
			// broken image.
			if(file.is_image)
			{
				auto* const thumb = item->addNew<Wt::WImage>(
				  Wt::WLink{Wt::LinkType::Url, unlisted_preview_url(file.relative_path)}, "");
				thumb->setStyleClass("worklist-thumb");
				thumb->setAttributeValue("width", "44");
				thumb->setAttributeValue("height", "44");
				thumb->setAttributeValue("loading", "lazy");
			}
			else
			{
				add_text(item, "Not an image", "worklist-badge");
			}

			auto* const details = item->addNew<Wt::WContainerWidget>();
			details->setStyleClass("worklist-details");
			// Plain text: a filename read off disk is not this code's own
			// string.
			add_text(details, file.relative_path, "worklist-key");
			add_text(details, text::human_size(file.size) + " · " + format_modified(file.modified), "worklist-meta");

			add_review_slot(m_unlisted, row, file.relative_path,
			                "Reviewing " + file.relative_path +
			                  " needs JavaScript, which is off in this browser. Without it, delete the file from "
			                  "media/" + file.relative_path +
			                  " on the server, or upload it again from the Media screen once JavaScript is on.");
		}

		void dashboard_screen::add_unused_row(const asset_entry& asset)
		{
			auto* const list = ensure_list(m_unused);
			auto&       row  = m_unused.rows.emplace_back();
			row.asset        = asset;
			row.item         = list->addNew<Wt::WContainerWidget>();
			auto* const item = row.item;
			item->setHtmlTagName("li");
			item->setStyleClass("worklist-row");

			// Only an image /asset/ serves. An entry still naming pending/ is
			// an upload that could not be finished, and its address would be
			// a broken image.
			if(!media::is_pending_path(asset.path))
			{
				// Empty alt, deliberately: the key and the alt text are right
				// beside it, so a screen reader would otherwise hear the alt
				// text twice.
				auto* const thumb = item->addNew<Wt::WImage>(
				  Wt::WLink{Wt::LinkType::Url, std::string{paths::media_prefix} + asset.path}, "");
				thumb->setStyleClass("worklist-thumb");
				thumb->setAttributeValue("width", "44");
				thumb->setAttributeValue("height", "44");
				thumb->setAttributeValue("loading", "lazy");
			}

			auto* const details = item->addNew<Wt::WContainerWidget>();
			details->setStyleClass("worklist-details");
			add_text(details, asset.key, "worklist-key");
			add_text(details, asset.alt_text, "worklist-meta");

			add_review_slot(m_unused, row, asset.key,
			                "Reviewing \"" + asset.key +
			                  "\" needs JavaScript, which is off in this browser. Without it, delete it from the "
			                  "Media screen.");
		}

		void dashboard_screen::add_review_slot(worklist_state&      state,
		                                       worklist_state::row& row,
		                                       const std::string&   subject,
		                                       const std::string&   without_script)
		{
			add_action_slot(row, "Review", state.id + "-review-" + std::to_string(++m_review_serial), subject,
			                without_script, [this, &state, &row] { open_review(state, row); });
		}

		void dashboard_screen::add_action_slot(worklist_state::row&  row,
		                                       const std::string&    label,
		                                       const std::string&    button_id,
		                                       const std::string&    subject,
		                                       const std::string&    without_script,
		                                       std::function<void()> action)
		{
			auto* const slot = row.item->addNew<ui::scripted_slot>(
			  [&row, label, subject, button_id, action = std::move(action)](Wt::WContainerWidget* const parent)
			  {
				  auto* const button = parent->addNew<Wt::WPushButton>();
				  button->setId(button_id);
				  button->setStyleClass("button");
				  ui::set_plain_text(button, label);
				  // The visible words first (WCAG 2.5.3), then what they act
				  // on, so a list of the same button is told apart.
				  button->setAttributeValue("aria-label", label + " " + subject);
				  // Every one of them opens the popup.
				  button->setAttributeValue("aria-haspopup", "dialog");
				  button->clicked().connect(action);
				  row.review = button;
			  },
			  [without_script](Wt::WContainerWidget* const parent)
			  { add_paragraph(parent, without_script, "script-needed"); });
			slot->setStyleClass("worklist-action");
		}

		void dashboard_screen::open_review(worklist_state& state, worklist_state::row& row)
		{
			auto done = [this, &state, &row](bool resolved, const std::string& announcement)
			{
				if(resolved)
				{
					resolve_row(state, row);
				}
				announce_change(announcement);
			};
			if(&state == &m_unlisted)
			{
				open_unlisted_review(*m_dialog, m_ctx, row.file, std::move(done));
			}
			else
			{
				open_unused_review(*m_dialog, m_ctx, row.asset, std::move(done));
			}
		}

		void dashboard_screen::fill_uses(worklist_state::row& row, const std::vector<image_reference>& uses)
		{
			row.uses->clear();
			// Not a nested list: one <li> per missing KEY is what the count
			// above says, and what a screen reader announces as the list's
			// length.
			for(const auto& use: uses)
			{
				auto* const line = row.uses->addNew<Wt::WContainerWidget>();
				line->setStyleClass("worklist-use");
				add_text(line, use.label, "worklist-meta");
				add_text(line, " ");

				auto* const view = line->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, use.view_path});
				add_text(view, "View");
				// The visible word starts the accessible name (WCAG 2.5.3);
				// the rest tells several View links apart.
				add_text(view, ": " + use.label, "visually-hidden");
			}
		}

		void dashboard_screen::open_add_image(worklist_state::row& row)
		{
			const auto key = row.asset.key;
			// Set by the summary's confirm, which is what tells the close
			// below a re-point from an upload. Shared: the summary's handlers
			// and the close both hold it, and both go with this use.
			auto repointed = std::make_shared<repoint_outcome>();
			auto confirmed = std::make_shared<bool>(false);
			// What an upload's SVG cleaner removed, set inside the close just
			// before the callback below reads it.
			auto removed = std::make_shared<std::string>();
			open_image_picker(*m_dialog, m_ctx,
			                  {.title           = "An image for \"" + key + "\"",
			                   .prefill_key     = key,
			                   .initial_tab     = picker_tab::add,
			                   .show_choose_tab = true,
			                   .review          = [this, key, repointed, confirmed](const picker_review& step,
			                                                                        const std::string& chosen)
			                   {
				                   *confirmed = false;
				                   show_repoint_summary(
				                     picker_review{.host    = step.host,
				                                   .back    = step.back,
				                                   .confirm = [confirmed, confirm = step.confirm]
				                                   {
					                                   *confirmed = true;
					                                   confirm();
				                                   },
				                                   .report = step.report},
				                     key, chosen, repointed);
			                   },
			                   .removed    = [removed](const std::string& sentence) { *removed = sentence; },
			                   // Adopting an unlisted file under the missing key IS the
			                   // resolution: no re-point summary, just the adopt.
			                   .on_adopted = [this, &row, key, removed](const std::string& adopted)
			                   {
				                   // The chooser offers every missing key, so the file may
				                   // have gone in under another row's: asked before the
				                   // sync below takes that row away.
				                   const bool was_missing =
				                     std::ranges::any_of(m_missing.rows, [&adopted](const worklist_state::row& r)
				                                         { return r.asset.key == adopted; });
				                   if(adopted == key)
				                   {
					                   resolve_row(m_missing, row);
				                   }
				                   sync_after_adoption();
				                   const auto added = "Added the file to the image list as \"" + adopted + "\".";
				                   std::string message;
				                   if(adopted == key)
				                   {
					                   message = added + " Every place that refers to it shows it now.";
				                   }
				                   else if(was_missing)
				                   {
					                   message = added + " Every place that refers to \"" + adopted +
					                             "\" shows it now, but \"" + key + "\" is still missing.";
				                   }
				                   else
				                   {
					                   message = added + " Nothing refers to it yet, so \"" + key + "\" is still missing.";
				                   }
				                   announce_change(message + (removed->empty() ? "" : " " + *removed));
			                   }},
			                  [this, &row, key, repointed, confirmed, removed](const std::string& uploaded)
			                  {
				                  if(*confirmed)
				                  {
					                  finish_repoint(row, key, uploaded, *repointed);
					                  return;
				                  }
				                  // The key field can be changed before uploading, and
				                  // then this row is still missing: only an upload under
				                  // ITS key resolves it.
				                  if(uploaded == key)
				                  {
					                  resolve_row(m_missing, row);
				                  }
				                  // Either way the image list has a new image: one a
				                  // missing row was waiting for, or one nothing uses yet.
				                  sync_after_adoption();
				                  announce_change((uploaded == key
				                              ? "Uploaded the image for \"" + key +
				                                  "\". Every place that refers to it shows it now."
				                              : "Uploaded the image for \"" + uploaded +
				                                  "\". Nothing refers to it yet, so \"" + key + "\" is still missing.") +
				                           (removed->empty() ? "" : " " + *removed));
			                  });
		}

		void dashboard_screen::show_repoint_summary(const picker_review&             step,
		                                            const std::string&               missing_key,
		                                            const std::string&               chosen_key,
		                                            std::shared_ptr<repoint_outcome> result)
		{
			auto* const host = step.host;

			const auto add_step_button = [](Wt::WContainerWidget* parent, const std::string& id,
			                                const std::string& label, bool primary)
			{
				auto* const button = parent->addNew<Wt::WPushButton>();
				button->setId(id);
				button->setStyleClass(primary ? "button button-primary" : "button");
				button->setAttributeValue("type", "button");
				set_plain_text(button, label);
				return button;
			};

			// From a fresh read, not from the row as it was drawn: the
			// summary must be what Confirm will act on.
			const auto loaded = m_manifest.load();
			if(loaded.parse_failed)
			{
				auto* const row  = add_button_row(host);
				auto* const back = add_step_button(row, "repoint-back", "Choose a different image", false);
				back->clicked().connect(step.back);
				step.report("The image list (media/manifest.json) could not be read, so nothing can be changed. Open "
				            "Media to see what is wrong with it.");
				back->setFocus();
				return;
			}

			missing_image shown{.key = missing_key, .uses = {}};
			std::vector<image_reference> editable;
			std::size_t                  gallery = 0;
			bool                         person  = false;
			for(const auto& ref: collect_image_references(m_content, loaded.document))
			{
				if(ref.key != missing_key)
				{
					continue;
				}
				shown.uses.push_back(ref);
				if(ref.kind == reference_kind::gallery_entry)
				{
					++gallery;
					continue;
				}
				person = person || ref.kind == reference_kind::alumni || ref.kind == reference_kind::staff_photo;
				editable.push_back(ref);
			}

			const auto quoted_missing = "\"" + missing_key + "\"";
			const auto quoted_chosen  = "\"" + chosen_key + "\"";
			const auto gallery_words  = std::to_string(gallery) + (gallery == 1 ? " gallery entry" : " gallery entries");

			auto* const group = host->addNew<Wt::WContainerWidget>();
			group->setId("repoint-confirmation");
			group->setAttributeValue("role", "group");
			group->setAttributeValue("aria-labelledby", "repoint-question");

			if(editable.empty())
			{
				add_paragraph(group, gallery == 0
				                       ? "Nothing refers to " + quoted_missing + " any more, so there is nothing to "
				                                                                 "change."
				                       : "Only " + gallery_words + " " + (gallery == 1 ? "uses " : "use ") +
				                           quoted_missing +
				                           ", and gallery entries are not changed here: change them on Media.")
				  ->setId("repoint-question");
				auto* const row  = add_button_row(group);
				auto* const back = add_step_button(row, "repoint-back", "Choose a different image", false);
				back->clicked().connect(step.back);
				back->setFocus();
				return;
			}

			const auto places = std::to_string(editable.size()) + (editable.size() == 1 ? " place" : " places");
			add_paragraph(group, "Use " + quoted_chosen + " for all of these? " + places +
			                       (editable.size() == 1 ? " refers" : " refer") + " to " + quoted_missing +
			                       ", and will show " + quoted_chosen + " instead:")
			  ->setId("repoint-question");

			auto* const list = group->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setId("repoint-uses");
			for(const auto& ref: editable)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");
				add_text(item, ref.label);
			}

			if(gallery > 0)
			{
				add_paragraph(group, gallery_words + " also " + (gallery == 1 ? "uses " : "use ") + quoted_missing +
				                       ". Gallery entries are not changed here: change them on Media. Until they are, " +
				                       quoted_missing + " stays in the list.")
				  ->setId("repoint-gallery");
			}
			add_paragraph(group, std::string{"A page, robot or sponsor changed here is recorded in the history, where "
			                                 "it can be reverted."} +
			                       (person ? " A staff or alumni photo is changed in the image list, which keeps no "
			                                 "history."
			                               : ""));

			auto* const row     = add_button_row(group);
			auto* const confirm = add_step_button(row, "repoint-confirm", "Use " + chosen_key + " for all of these", true);
			auto* const back    = add_step_button(row, "repoint-back", "Choose a different image", false);
			back->clicked().connect(step.back);
			confirm->clicked().connect(
			  [this, step, shown, chosen_key, result]
			  {
				  auto outcome = repoint_references(m_ctx, shown, chosen_key, m_ctx.session.user_id);
				  if(outcome.changed.empty() && !outcome.error.empty())
				  {
					  // Nothing happened, so the popup stays, where it can
					  // be tried again with another image.
					  step.report(outcome.error);
					  return;
				  }
				  *result = std::move(outcome);
				  step.confirm();
			  });
			// The least destructive choice, as an alert dialog's is.
			back->setFocus();
		}

		void dashboard_screen::finish_repoint(worklist_state::row& row,
		                                      const std::string&   missing_key,
		                                      const std::string&   chosen_key,
		                                      const repoint_outcome& outcome)
		{
			const auto labels = [](const std::vector<image_reference>& refs)
			{ return text::join_with(refs, ", ", [](const image_reference& r) { return r.label; }); };
			const auto quoted_missing = "\"" + missing_key + "\"";

			std::string message;
			if(outcome.changed.empty())
			{
				message = "Nothing was changed.";
			}
			else
			{
				message = "Changed " + std::to_string(outcome.changed.size()) +
				          (outcome.changed.size() == 1 ? " place" : " places") + " to use \"" + chosen_key +
				          "\" instead of " + quoted_missing + ": " + labels(outcome.changed) + ".";
			}
			if(!outcome.skipped.empty())
			{
				message += " Left " + std::to_string(outcome.skipped.size()) + " alone, because " +
				           (outcome.skipped.size() == 1 ? "it was" : "they were") +
				           " changed by someone else meanwhile: " + labels(outcome.skipped) + ".";
			}
			if(!outcome.not_editable.empty())
			{
				const auto n = outcome.not_editable.size();
				message += " " + std::to_string(n) + (n == 1 ? " gallery entry still uses " : " gallery entries still use ") +
				           quoted_missing + "; change " + (n == 1 ? "it" : "them") + " on Media.";
			}
			if(!outcome.error.empty())
			{
				message += " " + outcome.error;
			}

			// Whether the row goes is a fresh question, not one the outcome
			// answers: a skipped reference, a gallery entry or one added
			// meanwhile all keep the key missing.
			const auto loaded = m_manifest.load();
			bool       still_used = true;
			if(!loaded.parse_failed)
			{
				const auto refs = collect_image_references(m_content, loaded.document);
				still_used      = std::ranges::any_of(refs, [&missing_key](const image_reference& r)
				                                      { return r.key == missing_key; });
			}
			if(still_used)
			{
				message += " " + quoted_missing + " stays in the list until nothing refers to it.";
			}
			else
			{
				resolve_row(m_missing, row);
			}
			sync_after_adoption();

			if(outcome.error.empty())
			{
				announce_change(message);
			}
			else
			{
				// A failure is reported as one; the glance's own change is
				// in the table for anyone who looks, and not worth an alert.
				m_glance_emptied = false;
				report(message);
			}
		}

		void dashboard_screen::resolve_row(worklist_state& state, worklist_state::row& row)
		{
			const auto it = std::ranges::find_if(state.rows, [&row](const worklist_state::row& r) { return &r == &row; });
			if(it == state.rows.end())
			{
				return;
			}

			// Where focus goes: the next row's Review button, else the
			// previous row's, else the heading (given tabindex="-1" by
			// dialog.js when focus lands on it, never before).
			Wt::WWidget* target = state.heading;
			if(auto next = std::next(it); next != state.rows.end() && next->review != nullptr)
			{
				target = next->review;
			}
			else if(it != state.rows.begin() && std::prev(it)->review != nullptr)
			{
				target = std::prev(it)->review;
			}
			m_dialog->return_focus_to(*target);

			remove_row(state, it);
			if(&state == &m_unlisted)
			{
				sync_after_adoption();
			}
			rebuild_glance();
		}

		void dashboard_screen::remove_row(worklist_state& state, std::list<worklist_state::row>::iterator it)
		{
			state.list->removeWidget(it->item);
			state.rows.erase(it);
			if(state.rows.empty())
			{
				state.section->removeWidget(state.list);
				state.section->removeWidget(state.explanation_text);
				state.list             = nullptr;
				state.explanation_text = nullptr;
				state.empty_text       = add_paragraph(state.section, state.empty_sentence);
				state.empty_text->setId(state.id + "-empty");
			}
		}

		void dashboard_screen::sync_after_adoption()
		{
			const auto loaded = m_manifest.load();
			if(loaded.parse_failed)
			{
				return;
			}

			const auto refs    = collect_image_references(m_content, loaded.document);
			const auto missing = find_missing_images(refs, loaded.document);
			const auto unused  = find_unused_images(refs, loaded.document);

			// A missing key that is listed now, or that nothing refers to any
			// more, is no longer missing; one that still is shows its uses as
			// they are now.
			for(auto it = m_missing.rows.begin(); it != m_missing.rows.end();)
			{
				const auto& key  = it->asset.key;
				const auto  now  = std::ranges::find_if(missing, [&key](const missing_image& m) { return m.key == key; });
				const auto  next = std::next(it);
				if(now == missing.end())
				{
					remove_row(m_missing, it);
				}
				else if(it->uses != nullptr)
				{
					fill_uses(*it, now->uses);
				}
				it = next;
			}

			// An image that is used now is no longer unused.
			for(auto it = m_unused.rows.begin(); it != m_unused.rows.end();)
			{
				const auto& key  = it->asset.key;
				const auto  next = std::next(it);
				if(std::ranges::none_of(unused, [&key](const asset_entry& a) { return a.key == key; }))
				{
					remove_row(m_unused, it);
				}
				it = next;
			}

			for(const auto& asset: unused)
			{
				const bool shown = std::ranges::any_of(m_unused.rows, [&asset](const worklist_state::row& r)
				                                       { return r.asset.key == asset.key; });
				if(!shown)
				{
					add_unused_row(asset);
				}
			}

			// A file adopted from elsewhere — the picker's unlisted group —
			// is no longer unlisted.
			const auto unlisted = media::find_unlisted_files(loaded.document, m_media_dir);
			for(auto it = m_unlisted.rows.begin(); it != m_unlisted.rows.end();)
			{
				const auto& path = it->file.relative_path;
				const auto  next = std::next(it);
				const auto is_it = [&path](const media::unlisted_file& f) { return f.relative_path == path; };
				if(std::ranges::none_of(unlisted, is_it))
				{
					remove_row(m_unlisted, it);
				}
				it = next;
			}

			rebuild_glance();
		}

		void dashboard_screen::rebuild_glance()
		{
			m_glance->clear();

			struct count_row
			{
				const char* label;
				std::size_t count;
				const char* id;
			};
			// The ids are the ones these rows have always had, so a bookmark
			// or a test addressing a count keeps working.
			std::vector<count_row> counts;
			if(!m_images_unreadable)
			{
				counts.push_back({"Images referenced but missing", m_missing.rows.size(), "count-unresolved"});
				counts.push_back({"Image files not in the image list", m_unlisted.rows.size(), "count-orphans"});
				counts.push_back({"Unused images", m_unused.rows.size(), "count-unused"});
			}
			counts.push_back({"NEEDS-INPUT markers", static_cast<std::size_t>(m_markers), "count-needs-input"});
			std::erase_if(counts, [](const count_row& row) { return row.count == 0; });

			// An unreadable image list is itself a to-do. Its three counts
			// cannot be worked out, so without this row a broken manifest.json
			// would read as "nothing needs attention" — the one thing the
			// glance must never claim while something is wrong. An image
			// list that parses but fails validation is the same: its counts
			// are real, but no change to it can be saved until it is fixed,
			// and zero of everything above "The image list has errors"
			// would read as a contradiction.
			const bool has_rows = m_images_unreadable || m_images_invalid || !counts.empty();
			// Kept across rebuilds until announced: one change can rebuild
			// twice (resolve_row after sync_after_adoption), and the second,
			// from empty to empty, must not forget that the first emptied it.
			if(has_rows)
			{
				m_glance_emptied = false;
			}
			else if(m_glance_had_rows)
			{
				m_glance_emptied = true;
			}
			m_glance_had_rows = has_rows;

			if(!has_rows)
			{
				// Not an empty table: the worklists below each say they are
				// empty too, but this is the answer a coach came for.
				add_paragraph(m_glance, "Nothing needs attention right now.")->setId("dashboard-glance-empty");
				return;
			}

			auto* const rows = add_table(m_glance, "What needs attention", {"What", "How many"});
			// A row header holding the link, so the row is named by it; the
			// count cell is left empty because there is no count.
			const auto add_flag_row = [rows](const char* id, const char* label) {
				auto* const row    = add_row(rows);
				auto* const header = row->addNew<Wt::WContainerWidget>();
				header->setHtmlTagName("th");
				header->setAttributeValue("scope", "row");
				auto* const link = header->addNew<Wt::WAnchor>(
				  Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/media"});
				link->setId(id);
				set_plain_text(link, label);
				ui::add_data_cell(row);
			};
			if(m_images_unreadable)
			{
				add_flag_row("glance-images-unreadable", "The image list can't be read");
			}
			else if(m_images_invalid)
			{
				add_flag_row("glance-images-invalid", "The image list has errors");
			}
			for(const auto& count: counts)
			{
				// A row header, not a column one — add_row_header supplies
				// the scope attribute a screen reader needs to tell them
				// apart, and axe flags the table without it.
				auto* const row = add_row(rows);
				add_row_header(row, count.label);
				add_cell(row, std::to_string(count.count))->setId(count.id);
			}
		}

		void dashboard_screen::announce_change(const std::string& message)
		{
			auto spoken = message;
			if(std::exchange(m_glance_emptied, false))
			{
				spoken += (spoken.empty() ? "" : " ") + std::string{"Nothing needs attention right now."};
			}
			if(!spoken.empty())
			{
				announce(spoken);
			}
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
