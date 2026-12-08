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
#include <iostream>
#include <list>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "admin/revocation.hpp"
#include "admin/admin_shell.hpp"
#include "admin/content_export.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/history_view.hpp"
#include "admin/image_picker.hpp"
#include "admin/media_review.hpp"
#include "admin/media_worklist.hpp"
#include "admin/needs_input.hpp"
#include "admin/revision_db.hpp"
#include "admin/worklist_pages.hpp"
#include "widgets/confirm_popup.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_store.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"

namespace admin
{
	namespace
	{
		// How far back the Refused terminal entries tile looks (spec §7):
		// derived from each refusal's received_at, nothing stored.
		constexpr auto refused_window = std::chrono::hours{7 * 24};

		// Where the Export button writes.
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

		// "Nov 24, 7:12 pm" in the reader's order and clock, in the team's
		// time zone (UTC when none is configured); the year too when it is
		// not this one. The one rule is ui::short_when.
		std::string change_time(const Wt::WDateTime& at, const display::date_format& formats)
		{
			return ui::short_when(at, formats, attendance::team_zone().value_or(nullptr));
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
			// Places shown with an image but no words (Missing descriptions).
			std::vector<image_reference>      undescribed;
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

		// The overview, and the worklist pages, which are this screen with one
		// list open below the tiles: a review on one list can change another's
		// count (an adopted file stops being unlisted and starts being unused),
		// and the tiles must follow without a reload, so the counts and the
		// list live in one screen.
		class dashboard_screen: public admin_shell
		{
		public:
			dashboard_screen(const render_context& ctx, std::optional<worklist> page);

		private:
			void build();
			void add_image_worklists(const image_worklists& images);
			// Whether this page shows `state`'s list: the overview shows none.
			bool shows(const worklist_state& state) const;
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
			// nothing still refers to its key, and the page says what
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
			// a row; an unlisted row whose file is listed now leaves. The
			// lists this page does not show are counted afresh for the tiles.
			// Focus is the caller's: resolve_row the row acted on first.
			void sync_after_adoption();
			// After a missing key resolved: " Every place that refers to it
			// shows it now.", or, when some of its places have no words, that
			// they show it once described (from sync_after_adoption's read).
			std::string shown_now(const std::string& key) const;
			// The tiles, redrawn from the worklists as they are now: one for
			// each count above zero, the image list's problems as one of their
			// own, and one sentence when nothing needs attention. Called once
			// the worklists are built and again after anything changes them,
			// so a review can take a tile away and an adoption can bring one
			// (or the whole row) back.
			void rebuild_glance();
			// announce(), with "Nothing needs attention right now." after
			// the message when the change it reports emptied the tiles.
			// Polite only: the tiles changing is never an alert.
			void announce_change(const std::string& message);
			void add_recent_changes(Wt::WContainerWidget* parent, const std::vector<revision_entry>& revisions);
			void add_export_section(Wt::WContainerWidget* parent);
			void export_now();

			std::optional<worklist> m_page;
			// A drafter's overview and drafts list (drafts spec §1, §9): the
			// drafts tile and nothing else, because every other count reads a
			// store (the image list, the inbox, the terminals) a drafter does
			// not manage.
			bool m_drafts_only{false};

			// References to the stores, never to the render_context: that
			// struct is built on the stack by the page controller and lives
			// only for the duration of the render, while the export button's
			// handler fires long after it has gone.
			content_db&             m_content;
			media::manifest_writer& m_manifest;
			revision_db&            m_revisions;
			auth::user_db&          m_users;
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
			// every row, and only on a page whose rows open one.
			Wt::WContainerWidget* m_body{nullptr};
			ui::modal_dialog*     m_dialog{nullptr};
			// The question asked over it (a review's delete, adopt or remove,
			// or a re-point), built with it: a <dialog> cannot be created in
			// an Ajax update.
			ui::confirm_popup*    m_confirm{nullptr};

			// The missing list is kept too: an adoption or an Add image can
			// resolve its rows, so they leave it one at a time like the other
			// two lists' rows. Only the one this page shows has rows.
			worklist_state m_missing;
			worklist_state m_unlisted;
			worklist_state m_unused;
			int            m_review_serial{0};
			int            m_add_serial{0};

			// The counts of the image lists this page does not show, for
			// their tiles: worked out at build time and again by every
			// sync_after_adoption. The list it does show counts its rows.
			std::size_t m_missing_count{0};
			std::size_t m_unlisted_count{0};
			std::size_t m_unused_count{0};
			// Missing descriptions: nothing on these pages describes a place,
			// but an adoption can make a key resolve, so it is counted again
			// with the rest.
			std::size_t m_undescribed_count{0};
			// The keys those undescribed places show, from the same read: an
			// upload or adoption that resolves a missing key says whether its
			// places draw it now or still wait for words.
			std::set<std::string> m_undescribed_keys;

			// The tiles' contents, cleared and refilled by rebuild_glance.
			// Inside m_body, so build() clearing that takes it too.
			Wt::WContainerWidget* m_glance{nullptr};
			// What rebuild_glance cannot read off the worklists, read at build
			// time: the NEEDS-INPUT total and the unhandled messages, which
			// nothing on these pages changes; how many entries the terminals
			// refused in the last week (unset for anyone but an admin, or with
			// no attendance store); and whether the image list could be read,
			// or read but failed validation, and how.
			int                        m_markers{0};
			std::size_t                m_unhandled{0};
			std::size_t                m_drafts{0};
			std::optional<long long>   m_refused;
			bool                       m_images_unreadable{false};
			bool                       m_images_invalid{false};
			std::size_t                m_image_errors{0};
			// Whether the tiles showed anything before their last rebuild,
			// and whether that rebuild emptied them with nothing said yet.
			bool m_glance_had_rows{false};
			bool m_glance_emptied{false};
		};

		dashboard_screen::dashboard_screen(const render_context& ctx, std::optional<worklist> page):
		  // The overview is titled for the surface rather than for its nav
		  // label ("Overview" reads as a section heading, not as the name of
		  // the page you have just arrived at), matching the browser title
		  // northtown_app sets alongside it. A worklist page is titled for
		  // its list. Both sit under the Overview tab.
		  admin_shell{screen::dashboard,
		              page.has_value() ? std::string{worklist_for(*page).title} : std::string{"Site administration"},
		              access_of(ctx.session)},
		  m_page{page},
		  m_drafts_only{is_limited(access_of(ctx.session))},
		  m_content{ctx.content},
		  m_manifest{ctx.manifest},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_media_dir{ctx.media_dir},
		  m_ctx{ctx}
		{
			attach_status("dashboard-summary");

			m_body = body()->addNew<Wt::WContainerWidget>();
			if(!m_drafts_only &&
			   (m_page == worklist::missing || m_page == worklist::unlisted || m_page == worklist::unused))
			{
				m_dialog  = body()->addNew<ui::modal_dialog>("review-dialog", "Review");
				m_confirm = body()->addNew<ui::confirm_popup>(m_page == worklist::missing ? "repoint-confirmation"
				                                                                          : "review-confirmation");
			}
			build();
		}

		bool dashboard_screen::shows(const worklist_state& state) const
		{
			return (&state == &m_missing && m_page == worklist::missing) ||
			       (&state == &m_unlisted && m_page == worklist::unlisted) ||
			       (&state == &m_unused && m_page == worklist::unused);
		}

		void dashboard_screen::build()
		{
			m_body->clear();
			m_missing  = worklist_state{};
			m_unlisted = worklist_state{};
			m_unused   = worklist_state{};

			// EVERY read this screen makes, in one place and inside one try.
			//
			// The first version wrapped only serialise_content, with a comment
			// claiming the throw was unreachable because to_json always emits
			// valid JSON. That was true of the serialiser and wrong about the
			// function: serialise_content also does database I/O, and Wt::Dbo
			// throws a std::exception subclass on an unreadable database
			// ("file is not a database"). So the catch was reachable — and
			// useless, because referenced_asset_keys() and revisions.recent()
			// sat on the same broken connection and threw two lines later,
			// outside it. A guard that converts one uncaught throw into a
			// caught one and then throws anyway is worse than none: it tells
			// the next reader the screen is protected when it is not.
			//
			// Gathering first and rendering afterwards is also what keeps a
			// mid-render throw from leaving half a screen on screen.
			//
			// This is precisely the state in which a coach opens /admin to find
			// out what is wrong, so it has to render something rather than 500.
			std::vector<needs_input_hit> hits;
			std::vector<draft_row>       drafts;
			image_worklists              images;
			std::vector<std::string>     image_errors;
			std::vector<revision_entry>  revisions;
			std::size_t                  unhandled = 0;
			std::optional<long long>     refused;
			std::string                  read_error;
			try
			{
				// Only titles, names, times and counts: what a drafter
				// may see too.
				drafts = collect_draft_rows(m_ctx);
				if(!m_drafts_only)
				{
					// Counted over exactly the text an export would write
					// (admin/needs_input.hpp), plus each draft's own markers, which
					// a publish would put on the site.
					hits      = find_needs_input(m_content, m_ctx.drafts);
					unhandled = m_ctx.contact_store.unhandled_count();

					// The door terminals are an admin's alone, by role (attendance
					// spec §1), so a coach is not offered a tile that 404s.
					if(m_ctx.attendance != nullptr && m_ctx.session.user_role == auth::role::admin)
					{
						const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
						refused        = m_ctx.attendance->refused_since(now - refused_window);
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
					image_errors      = loaded.errors;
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
						// sees it. Drafts included: a key a draft uses is not
						// unused, and one it names that nothing holds is missing.
						const auto refs = collect_image_references(m_ctx, loaded.document);
						images.missing  = find_missing_images(refs, loaded.document);
						images.unused   = find_unused_images(refs, loaded.document);
						images.undescribed = find_undescribed_places(refs, loaded.document);
						// The other direction: a file on disk that no entry names.
						// One under img/ is PUBLIC — served from disk without the
						// manifest being consulted — and might be a photograph of
						// a student.
						images.unlisted = media::find_unlisted_files(loaded.document, m_media_dir);
					}

					if(!m_page.has_value())
					{
						revisions = m_revisions.recent(dashboard_revision_limit);
					}
				}
			}
			catch(const std::exception& e)
			{
				read_error = e.what();
			}

			if(!read_error.empty())
			{
				// Said out loud, and the tiles left off entirely rather than
				// drawn with zeroes in them: zero is a number a coach would act
				// on.
				add_paragraph(m_body,
				              m_page.has_value() || m_drafts_only
				                ? "The site's content could not be read, so there is nothing to show here: " + read_error
				                : "The site's content could not be read, so there is nothing to show here and the "
				                  "Export button below will refuse: " +
				                    read_error)
				  ->setId("dashboard-read-error");

				// The export section still renders on the overview. It is the
				// one control on this screen that might help, export_content
				// catches its own failures, and a screen that offered nothing
				// at all would send a coach to the command line with no idea
				// what to run.
				if(!m_page.has_value() && !m_drafts_only)
				{
					add_export_section(m_body);
				}
				return;
			}

			// The tiles, redrawn whenever a worklist below changes. Only work
			// is counted: what the site holds (pages, robots, sponsors,
			// events) is nothing to act on.
			auto* const glance = m_body->addNew<Wt::WContainerWidget>();
			glance->setHtmlTagName("section");
			glance->setId("dashboard-glance");
			glance->setStyleClass("admin-glance");
			add_heading(glance, "h2", "Needs attention")->setId("dashboard-glance-heading");
			glance->setAttributeValue("aria-labelledby", "dashboard-glance-heading");
			m_glance            = glance->addNew<Wt::WContainerWidget>();
			m_markers           = needs_input_total(hits);
			m_drafts            = drafts.size();
			m_unhandled         = unhandled;
			m_refused           = refused;
			m_images_unreadable = images.unreadable;
			m_images_invalid    = images.invalid;
			m_image_errors      = image_errors.size();
			m_missing_count     = images.missing.size();
			m_unlisted_count    = images.unlisted.size();
			m_unused_count      = images.unused.size();
			m_undescribed_count = images.undescribed.size();
			m_glance_had_rows   = false;
			m_glance_emptied    = false;

			if(!images.unfinished_uploads.empty())
			{
				// Key-free, every one of them (finish_pending_uploads' own
				// contract), and each already a whole sentence saying what
				// happened — so no prefix: "an upload is unfinished" in front
				// of "uploads could not be checked" would state something
				// nobody knows.
				report(text::join(images.unfinished_uploads, " "));
			}

			if(m_page == worklist::drafts)
			{
				add_drafts_list(m_body, drafts, m_ctx.formats);
			}
			else if(m_drafts_only)
			{
				// A drafter's overview: the tile alone.
			}
			else if(m_page == worklist::needs_input)
			{
				add_needs_input_list(m_body, hits);
			}
			else if(m_page == worklist::problems)
			{
				add_image_list_problems(m_body, images.unreadable, image_errors);
			}
			else if(m_page == worklist::descriptions)
			{
				if(images.unreadable)
				{
					add_image_list_problems(m_body, images.unreadable, image_errors);
				}
				else
				{
					add_descriptions_list(m_body, images.undescribed);
				}
			}
			else if(m_page.has_value())
			{
				add_image_worklists(images);
			}
			// After the worklists: the tiles count their rows.
			rebuild_glance();

			if(!m_page.has_value() && !m_drafts_only)
			{
				// Side by side where there is room for both (_admin.scss).
				auto* const cards = m_body->addNew<Wt::WContainerWidget>();
				cards->setStyleClass("admin-cards");
				add_recent_changes(cards, revisions);
				add_export_section(cards);
			}
		}

		void dashboard_screen::add_image_worklists(const image_worklists& images)
		{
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
				              "until they are fixed. Open Media to see what they are. The list below is worked "
				              "out from it as it stands.")
				  ->setId("dashboard-images-invalid");
			}

			if(m_page == worklist::missing)
			{
				add_worklist_section(m_missing, "dashboard-missing", "Images referenced but missing",
				                     "Content refers to these image keys, and the image list has no image for them, "
				                     "so each place below shows nothing where its picture should be.",
				                     images.missing.empty(), "No content refers to an image that is missing.");
			}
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

			if(m_page == worklist::unlisted)
			{
				add_worklist_section(m_unlisted, "dashboard-unlisted", "Image files not in the image list",
				                     "No entry in the image list names these files. A file under img/ is reachable "
				                     "by anyone who knows its address until it is deleted or added to the list; one "
				                     "under pending/ is left over from an upload that did not finish, and is not "
				                     "served but is still on the server.",
				                     images.unlisted.empty(), "Every image file is in the image list.");
				for(const auto& file: images.unlisted)
				{
					add_unlisted_row(file);
				}
			}

			if(m_page == worklist::unused)
			{
				add_worklist_section(m_unused, "dashboard-unused", "Unused images",
				                     "These images are in the image list, but no page, robot, sponsor, gallery "
				                     "entry, staff photo or alumni photo uses them. They are still reachable by "
				                     "anyone who knows their address.",
				                     images.unused.empty(), "Every image in the image list is used.");
				for(const auto& asset: images.unused)
				{
					add_unused_row(asset);
				}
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
			add_text(details, text::human_size(file.size) + " · " + format_modified(file.modified, m_ctx.formats, attendance::team_zone().value_or(nullptr)), "worklist-meta");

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
				// Empty alt, deliberately: the key and the file name are right
				// beside it. An image has no words of its own (alt text per
				// use): its places do.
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
			add_text(details, asset.path, "worklist-meta");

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
				  auto* const button = ui::add_button(parent, label, ui::button_kind::secondary, button_id);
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
			// The sign-in first, as every press that sends server data:
			// signed out, the tab is already on /members and nothing below
			// may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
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
				open_unlisted_review(*m_dialog, *m_confirm, m_ctx, row.file, std::move(done));
			}
			else
			{
				open_unused_review(*m_dialog, *m_confirm, m_ctx, row.asset, std::move(done));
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

				// A page link: a View is something a person opens in a new tab.
				auto* const view = line->addNew<Wt::WAnchor>(ui::page_link(use.view_path));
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
					                   message = added + shown_now(adopted);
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
				                              ? "Uploaded the image for \"" + key + "\"." + shown_now(key)
				                              : "Uploaded the image for \"" + uploaded +
				                                  "\". Nothing refers to it yet, so \"" + key + "\" is still missing.") +
				                           (removed->empty() ? "" : " " + *removed));
			                  });
		}

		std::string dashboard_screen::shown_now(const std::string& key) const
		{
			// A place draws an image only with its own words (alt text per
			// use), so one with none waits for them.
			return m_undescribed_keys.contains(key)
			         ? " The places that refer to it show it once each is described: Missing descriptions lists "
			           "those that are not."
			         : " Every place that refers to it shows it now.";
		}

		void dashboard_screen::show_repoint_summary(const picker_review&             step,
		                                            const std::string&               missing_key,
		                                            const std::string&               chosen_key,
		                                            std::shared_ptr<repoint_outcome> result)
		{
			auto* const host = step.host;

			// From a fresh read, not from the row as it was drawn: the
			// summary must be what Confirm will act on.
			const auto loaded = m_manifest.load();
			if(loaded.parse_failed)
			{
				auto* const row  = add_button_row(host);
				auto* const back = ui::add_button(row, "Choose a different image", ui::button_kind::secondary, "repoint-back");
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
			std::size_t drafts = 0;
			// Someone's unsaved copy: nobody but its owner can change it, so
			// it is never counted as a draft to go and edit.
			std::size_t copies = 0;
			for(const auto& ref: collect_image_references(m_ctx, loaded.document))
			{
				if(ref.key != missing_key)
				{
					continue;
				}
				shown.uses.push_back(ref);
				if(ref.kind == reference_kind::draft)
				{
					// Changed in the draft's own editor, never from here.
					++(ref.unsaved_copy ? copies : drafts);
					continue;
				}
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

			// A draft keeps its own copy of the page, changed in its editor.
			const auto drafts_sentence = (drafts == 1 ? std::string{"A draft also uses "}
			                                          : std::to_string(drafts) + " drafts also use ") +
			                             quoted_missing +
			                             ". Drafts are not changed here: change the image in the draft's editor.";
			if(editable.empty())
			{
				// Nothing to ask: what is true, and the way back.
				auto* const group = host->addNew<Wt::WContainerWidget>();
				group->setId("repoint-summary");
				add_paragraph(group, gallery == 0 && drafts == 0 && copies > 0
				                       ? "Nothing on the site or in a draft refers to " + quoted_missing +
				                           ", so there is nothing to change here."
				                       : gallery == 0 && drafts == 0
				                       ? "Nothing refers to " + quoted_missing + " any more, so there is nothing to "
				                                                                 "change."
				                       : gallery == 0
				                       ? "Only " + std::string{drafts == 1 ? "a draft uses " : "drafts use "} +
				                           quoted_missing + ", and drafts are not changed here: change the image in "
				                                            "the draft's editor."
				                       : "Only " + gallery_words + " " + (gallery == 1 ? "uses " : "use ") +
				                           quoted_missing +
				                           ", and gallery entries are not changed here: change them on Media.")
				  ->setId("repoint-nothing");
				if(gallery > 0 && drafts > 0)
				{
					add_paragraph(group, drafts_sentence)->setId("repoint-drafts");
				}
				if(copies > 0)
				{
					add_paragraph(group, std::string{copies_use_sentence})->setId("repoint-copies");
				}
				auto* const row  = add_button_row(group);
				auto* const back = ui::add_button(row, "Choose a different image", ui::button_kind::secondary, "repoint-back");
				back->clicked().connect(step.back);
				back->setFocus();
				return;
			}

			const auto places = std::to_string(editable.size()) + (editable.size() == 1 ? " place" : " places");
			// Everything below the sentence: the places, then what is not
			// changed here, then where the change is recorded.
			auto details = [editable, gallery, drafts, copies, person, gallery_words, quoted_missing,
			                drafts_sentence](Wt::WContainerWidget* parent)
			{
				auto* const list = parent->addNew<Wt::WContainerWidget>();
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
					add_paragraph(parent, gallery_words + " also " + (gallery == 1 ? "uses " : "use ") +
					                        quoted_missing +
					                        ". Gallery entries are not changed here: change them on Media. Until they "
					                        "are, " +
					                        quoted_missing + " stays in the list.")
					  ->setId("repoint-gallery");
				}
				if(drafts > 0)
				{
					add_paragraph(parent, drafts_sentence)->setId("repoint-drafts");
				}
				if(copies > 0)
				{
					add_paragraph(parent, std::string{copies_use_sentence})->setId("repoint-copies");
				}
				add_paragraph(parent, std::string{"A page, robot or sponsor changed here is recorded in the history, "
				                                  "where it can be reverted."} +
				                        (person ? " A staff or alumni photo is changed in the image list, which keeps "
				                                  "no history."
				                                : ""));
			};

			// Asked over the picker, which goes back underneath to its Choose
			// tab, the image still picked: Cancel, Escape or Close leave the
			// person there, on its Use button, to choose another.
			step.back();
			const Wt::WWidget* opener = m_dialog->findById("picker-use");
			m_confirm->ask(
			  ui::confirmation{
			    .question     = "Use " + quoted_chosen + " for all of these?",
			    .explanation  = places + (editable.size() == 1 ? " refers" : " refer") + " to " + quoted_missing +
			                   ", and will show " + quoted_chosen + " instead:",
			    .safe_label   = "Cancel",
			    .action_label = "Use " + chosen_key + " for all of these",
			    .action_kind  = ui::button_kind::primary,
			    .id           = "repoint-confirm",
			    .must_type    = std::nullopt,
			    .on_confirm   = [this, step, shown, chosen_key, result](const std::string&)
			    {
				    // The sign-in first, as every admin write: signed out, the
				    // tab is already on /members and nothing below may run.
				    if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
				    {
					    return;
				    }
				    // Nothing happened: said in the picker, still open on its
				    // Choose tab, where another image can be tried; the
				    // refusal takes the focus when the question closes.
				    const auto refuse = [this, &step](const std::string& message)
				    {
					    step.report(message);
					    if(auto* const summary = m_dialog->findById("picker-summary"))
					    {
						    m_confirm->return_focus_to(*summary);
					    }
				    };
				    // Still signed in is not still permitted: a demotion since
				    // the render leaves the account present and the write refused.
				    if(const auto refusal = content_write_refusal(m_ctx.session, "changed"); !refusal.empty())
				    {
					    refuse(refusal);
					    return;
				    }
				    auto outcome = repoint_references(m_ctx, shown, chosen_key, m_ctx.session.user_id);
				    if(outcome.changed.empty() && !outcome.error.empty())
				    {
					    refuse(outcome.error);
					    return;
				    }
				    *result = std::move(outcome);
				    // The question first, so the picker's close places the focus.
				    m_confirm->close();
				    step.confirm();
			    },
			    .on_cancel = {},
			    .details   = std::move(details),
			  },
			  opener != nullptr ? *opener : static_cast<const Wt::WWidget&>(*m_dialog));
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
				const auto refs = collect_image_references(m_ctx, loaded.document);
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

			const auto refs    = collect_image_references(m_ctx, loaded.document);
			const auto missing = find_missing_images(refs, loaded.document);
			const auto unused  = find_unused_images(refs, loaded.document);
			const auto undescribed = find_undescribed_places(refs, loaded.document);
			m_undescribed_count    = undescribed.size();
			m_undescribed_keys.clear();
			for(const auto& place: undescribed)
			{
				m_undescribed_keys.insert(place.key);
			}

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

			for(const auto& asset: shows(m_unused) ? unused : std::vector<asset_entry>{})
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
			// The tiles of the lists this page does not show.
			m_missing_count  = missing.size();
			m_unused_count   = unused.size();
			m_unlisted_count = unlisted.size();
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

			struct tile
			{
				const char* count_id;
				const char* link_id;
				const char* label;
				std::string help;
				const char* action;
				std::string path;
				std::size_t count;
			};
			const auto count_of = [this](const worklist_state& state, std::size_t hidden)
			{ return shows(state) ? state.rows.size() : hidden; };
			const auto list_path = [](worklist id) { return std::string{worklist_path(id)}; };

			// The count ids are the ones the glance's rows have always had, so
			// a bookmark or a test addressing a count keeps working.
			std::vector<tile> tiles;
			const tile drafts_tile{"count-drafts", "tile-drafts", "Drafts waiting for review",
			                       "Saved but not yet on the site", "Review them", list_path(worklist::drafts),
			                       m_drafts};
			// A drafter sees the drafts tile alone.
			if(!m_drafts_only)
			{
				tiles.push_back({"count-unhandled", "tile-unhandled", "Unhandled messages", "From the contact form",
				                 "Open the inbox", std::string{path_for(screen::inbox)}, m_unhandled});
				if(!m_images_unreadable)
				{
					tiles.push_back({"count-unresolved", "tile-missing", "Missing images",
					                 "Named on the site or in a draft but not in the image list", "Fix them",
					                 list_path(worklist::missing), count_of(m_missing, m_missing_count)});
					tiles.push_back({"count-orphans", "tile-unlisted", "Unlisted files",
					                 "On the server but named by nothing", "Review them", list_path(worklist::unlisted),
					                 count_of(m_unlisted, m_unlisted_count)});
					tiles.push_back({"count-unused", "tile-unused", "Unused images",
					                 "In the image list but used nowhere", "Review them", list_path(worklist::unused),
					                 count_of(m_unused, m_unused_count)});
					tiles.push_back({"count-undescribed", "tile-descriptions", "Missing descriptions",
					                 "Images not shown until described", "Describe them",
					                 list_path(worklist::descriptions), m_undescribed_count});
				}
				tiles.push_back({"count-needs-input", "tile-needs-input", "Needs input", "Text still marked NEEDS-INPUT",
				                 "See where", list_path(worklist::needs_input), static_cast<std::size_t>(m_markers)});
				// An unreadable image list is itself a to-do. Its three counts
				// cannot be worked out, so without this tile a broken
				// manifest.json would read as "nothing needs attention" — the one
				// thing the tiles must never claim while something is wrong. An
				// image list that parses but fails validation is the same: its
				// counts are real, but no change to it can be saved until it is
				// fixed.
				if(m_images_unreadable)
				{
					tiles.push_back({"count-problems", "glance-images-unreadable", "Image list has problems",
					                 "The image list can't be read", "See what's wrong", list_path(worklist::problems), 1});
				}
				else if(m_images_invalid)
				{
					tiles.push_back({"count-problems", "glance-images-invalid", "Image list has problems",
					                 "The image list has errors", "See what's wrong", list_path(worklist::problems),
					                 std::max<std::size_t>(m_image_errors, 1)});
				}
				if(m_refused.has_value())
				{
					tiles.push_back({"count-refused", "tile-refused", "Refused terminal entries", "In the last 7 days",
					                 "Check terminals", std::string{paths::attendance_terminals_path},
					                 static_cast<std::size_t>(std::max<long long>(*m_refused, 0))});
				}
			}
			tiles.push_back(drafts_tile);
			std::erase_if(tiles, [](const tile& t) { return t.count == 0; });

			const bool has_rows = !tiles.empty();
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
				// Not an empty grid: this is the answer a coach came for.
				add_paragraph(m_glance, m_drafts_only ? "No drafts are waiting for review."
				                                      : "Nothing needs attention right now.")
				  ->setId("dashboard-glance-empty");
				return;
			}

			const std::string current = m_page.has_value() ? std::string{worklist_path(*m_page)} : std::string{};

			auto* const list = m_glance->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setStyleClass("admin-tiles");
			for(const auto& t: tiles)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");

				// A page link: a tile is something a person opens in a new tab,
				// and it works without JavaScript.
				auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(t.path));
				link->setId(t.link_id);
				link->setStyleClass("admin-tile");
				if(t.path == current)
				{
					// The page this tile leads to is the one open below it.
					link->setAttributeValue("aria-current", "page");
					link->addStyleClass("is-current");
				}
				add_text(link, std::to_string(t.count), "admin-tile-count")->setId(t.count_id);
				add_text(link, t.label, "admin-tile-label");
				add_text(link, t.help, "admin-tile-help");
				add_text(link, t.action, "admin-tile-action");
				// The arrow is decoration: the action's words say it already.
				add_text(link, " →", "admin-tile-arrow")->setAttributeValue("aria-hidden", "true");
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

		void dashboard_screen::add_recent_changes(Wt::WContainerWidget* parent, const std::vector<revision_entry>& revisions)
		{
			auto* const section = parent->addNew<Wt::WContainerWidget>();
			section->setHtmlTagName("section");
			section->setId("dashboard-recent");
			section->setStyleClass("admin-card");
			section->setAttributeValue("aria-labelledby", "dashboard-recent-heading");

			auto* const head = section->addNew<Wt::WContainerWidget>();
			head->setStyleClass("admin-card-head");
			add_heading(head, "h2", "Recent changes")->setId("dashboard-recent-heading");
			auto* const all = head->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::history)}));
			all->setId("dashboard-history-link");
			set_plain_text(all, "All history");

			if(revisions.empty())
			{
				// Not an empty list: the sentence says which it is.
				add_paragraph(section, "Nothing has been edited yet, so there is no history to show.")
				  ->setId("dashboard-history-empty");
				return;
			}

			auto* const list = section->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setStyleClass("admin-recent");
			for(const auto& revision: revisions)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");
				// The stored id resolves to a name only here, for the reader;
				// an account removed since says so in the vocabulary every
				// screen uses (auth/display_name.hpp).
				add_text(item, auth::display_name_for(m_users, revision.actor_id), "revision-actor")->setHtmlTagName("strong");
				const auto entity = entity_label(m_content, revision.kind, revision.entity_id);
				// "Ben Tarrow: Changed section content (Page frc) · Nov 24, 7:12 pm".
				add_text(item, ": " + revision.summary + " (" + kind_word(revision.kind) + " " + entity.label + ")",
				         "revision-summary");
				add_text(item, " · " + change_time(revision.created_at, m_ctx.formats), "revision-when");
			}
		}

		void dashboard_screen::add_export_section(Wt::WContainerWidget* parent)
		{
			auto* const section = parent->addNew<Wt::WContainerWidget>();
			section->setHtmlTagName("section");
			section->setId("dashboard-export");
			section->setStyleClass("admin-card");
			section->setAttributeValue("aria-labelledby", "dashboard-export-heading");
			add_heading(section, "h2", "Export the site's text")->setId("dashboard-export-heading");

			// No server path in the copy (spec §7): it means nothing to the
			// person reading it. The confirmation afterwards names where the
			// files went, because --approot is what is most likely wrong.
			add_paragraph(section,
			              "Writes every page, robot, sponsor and event back out as the files the site is first set "
			              "up from, beside the ones it was set up from, so they can be kept in the repository. "
			              "Contact messages, accounts and images are not part of it, and nothing on the public "
			              "site changes.");

			// A button, not a link and not a form: every mutation on this site
			// is a button, and the flow works with JavaScript disabled.
			auto* const export_button = ui::add_button(section, "Export the text", ui::button_kind::secondary, "export-content");
			export_button->clicked().connect([this] { export_now(); });
		}

		void dashboard_screen::export_now()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_ctx.session, "exported"); !refusal.empty())
			{
				report(refusal);
				return;
			}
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
		return std::make_unique<dashboard_screen>(ctx, std::nullopt);
	}

	std::unique_ptr<Wt::WWidget> make_worklist_page(worklist page, const render_context& ctx)
	{
		return std::make_unique<dashboard_screen>(ctx, page);
	}
} // namespace admin
