#include "robot_editor.hpp"

#include <algorithm>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDate.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "admin/robot_album.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	namespace
	{
		// Keyed on the row id, not on the slug: see make_robot_editor's header
		// comment. The slug is the field this screen exists to repair, so it
		// cannot also be the address of the screen that repairs it.
		std::string editor_path(long long id)
		{
			return std::format("{}/{}", path_for(screen::robots), id);
		}

		// ── The robots list ───────────────────────────────────────────────────

		class robot_list_screen: public admin_shell
		{
		public:
			explicit robot_list_screen(const render_context& ctx);

		private:
			void build();
			void create_robot();

			// A reference to the store, never to the render_context: that struct
			// is built on the stack by the page controller and lives only for the
			// duration of the render, while these handlers fire long after it has
			// gone. Same reasoning as page_editor.cpp.
			content_db&           m_content;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		robot_list_screen::robot_list_screen(const render_context& ctx):
		  admin_shell{screen::robots, "Robots"},
		  m_content{ctx.content},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			// Outside m_body on purpose: build() clears m_body, and a message
			// about what just happened must survive the rebuild that happened
			// because of it.
			attach_status("robot-list-summary", /*with_live_region=*/false);
			m_body    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void robot_list_screen::create_robot()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "created"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			const auto existing = m_content.load_robots();

			std::set<std::string> taken;
			for(const auto& robot: existing)
			{
				taken.insert(robot.slug);
			}

			// Deliberately NOT checked against paths::reserved_slugs(). Those are
			// FIRST-segment claims — Wt's httpd answers under /admin/, /asset/
			// and the rest before a request reaches the application — and a robot
			// slug is the second segment, under /robots/<slug>. Refusing "css"
			// here would reject a legitimate robot name for a collision that
			// cannot occur, and history_view.cpp's robot_slug_usable() already
			// draws the line in the same place.
			std::string slug   = "new-robot";
			int         suffix = 1;
			while(taken.contains(slug))
			{
				++suffix;
				slug = "new-robot-" + std::to_string(suffix);
			}

			robot_entry created;
			created.slug = slug;
			created.name = "Untitled robot";
			// The current year rather than 0. load_robots() orders by year
			// descending, and a robot created at 0 sorts below every real one —
			// so the row a coach just made is the last one on the screen.
			created.year = Wt::WDate::currentDate().year();
			m_content.add_robot(created);

			// Said plainly, because there is nothing this screen can do about it:
			// the robot table has no published column, so unlike a new page there
			// is no draft state to create it in.
			report("Created a robot. It is already on the public site, so give it a name and a slug now.");

			// Straight into the editor: the point of the control is to start
			// editing, and a coach left on the list has to find the row they just
			// made.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				if(const auto found = m_content.find_robot(slug); found.has_value())
				{
					app->setInternalPath(editor_path(found->id), true);
					return;
				}
			}
			build();
		}

		void robot_list_screen::build()
		{
			m_body->clear();

			add_paragraph(m_body,
			              "Every robot the site has a page for, newest first. Robots have no draft state: a robot "
			              "exists on the public site from the moment it is created.");

			auto* const create = ui::add_button(m_body, "New robot", ui::button_kind::primary, "new-robot");
			create->clicked().connect([this] { create_robot(); });

			auto* const rows = ui::add_scrolling_table(m_body, "All robots", {"Name", "Year", "Slug", "Season"});

			for(const auto& robot: m_content.load_robots())
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const name_cell = row->addNew<Wt::WContainerWidget>();
				name_cell->setHtmlTagName("td");

				auto* const link =
				  name_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(robot.id)));
				// Format before text: a robot name is person-typed.
				set_plain_text(link, robot.name);
				// Every row's link would otherwise be named by the robot alone,
				// which says nothing about what following it does. The visible
				// text stays inside the accessible name, as WCAG 2.5.3 requires.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + robot.name));

				add_cell(row, std::to_string(robot.year), "robot-row-year");
				add_cell(row, robot.slug, "robot-row-slug");
				add_cell(row, robot.season, "robot-row-season");
			}
		}

		// ── One robot's editor ────────────────────────────────────────────────

		class robot_editor_screen: public admin_shell
		{
		public:
			robot_editor_screen(const robot_entry& robot, const render_context& ctx);

		private:
			void build();
			void save();
			void remove_robot();

			content_db&           m_content;
			revision_db&          m_revisions;
			auth::user_db&        m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. remove_robot() needs it because a delete
			// pressed by an account that has since been REMOVED must end the
			// session rather than merely refuse the press — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_robot_id{0};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			form_field m_year;
			form_field m_name;
			form_field m_slug;
			form_field m_season;
			form_field m_description;
			form_field m_specs;
			form_field m_awards;
			form_field m_hero_asset_key;

			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// the image picker's handlers fire long after the render that
			// built this screen has returned.
			render_context     m_ctx;
			// One picker for every image-key field here, outside m_body,
			// which build() clears.
			ui::modal_dialog* m_picker{nullptr};
			// True for the build() that follows a successful save: Save then
			// reads "Saved ✓" until the next change.
			bool m_just_saved{false};
		};

		robot_editor_screen::robot_editor_screen(const robot_entry& robot, const render_context& ctx):
		  admin_shell{screen::robots, "Edit robot"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_robot_id{robot.id},
		  m_ctx{ctx}
		{
			// The <h1> is the shell's and says only "Edit robot"; this says which
			// robot. Left empty here and filled by build(), for the reason
			// page_editor_screen's constructor spells out: setting it in both
			// places would mean the second call always ran against an already-Plain
			// widget, which masks a reversed format/text ordering in the first.
			m_title_text = add_heading(body(), "h2", "", "admin-entity-title");

			// Both live outside m_body, which build() clears: a message about what
			// just happened must survive the rebuild it triggered.
			attach_status("robot-editor-summary");

			m_body   = body()->addNew<Wt::WContainerWidget>();
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			build();
		}

		void robot_editor_screen::build()
		{
			m_body->clear();

			const auto robot = m_content.find_robot_by_id(m_robot_id);
			if(!robot.has_value())
			{
				// Deleted underneath this editor, by another coach or by this one
				// in another tab. Saying so beats a form whose every write silently
				// fails.
				add_paragraph(m_body, "This robot no longer exists.");
				return;
			}

			set_plain_text(m_title_text, robot->name);

			add_heading(m_body, "h3", "Robot details");

			auto* const form = m_body->addNew<Wt::WContainerWidget>();
			// Deliberately a <div>, not a <form>. Wt's progressive-bootstrap
			// fallback already wraps the page body in an auto-generated
			// <form id="Wt-form">, and HTML5 forbids nesting one inside another —
			// browsers drop the inner start tag while parsing, which desyncs the
			// DOM from the one Wt's bootstrap script assumes it built. See
			// widgets/contact_form_section.cpp for the full account.
			form->setStyleClass("admin-form robot-fields");
			ui::track_dirty(form, "robot-form");

			m_name = add_form_field(form, "robot-name", "Name", std::make_unique<Wt::WLineEdit>(), true);
			m_slug = add_form_field(form, "robot-slug", "Slug", std::make_unique<Wt::WLineEdit>(), true);
			m_year = add_form_field(form, "robot-year", "Year", std::make_unique<Wt::WLineEdit>(), false);
			// type=number is a native input attribute, so the field still
			// constrains input with JavaScript off; nothing here depends on a
			// script to validate it.
			m_year.control->setAttributeValue("type", "number");
			m_season      = add_form_field(form, "robot-season", "Season", std::make_unique<Wt::WLineEdit>(), false);
			m_description = add_form_field(form, "robot-description", "Description",
			                               std::make_unique<Wt::WTextArea>(), false);
			m_specs       = add_form_field(form, "robot-specs", "Specifications",
			                               std::make_unique<Wt::WTextArea>(), false);
			m_awards      = add_form_field(form, "robot-awards", "Awards", std::make_unique<Wt::WTextArea>(), false);
			m_hero_asset_key =
			  add_form_field(form, "robot-hero-asset-key", "Hero image asset key", std::make_unique<Wt::WLineEdit>(),
			                 false);
			// Before the button: its preview reads the field's value as it is built.
			m_hero_asset_key.control->setValueText(Wt::WString::fromUTF8(robot->hero_asset_key));
			add_choose_image_button(form, *m_picker, m_ctx, m_hero_asset_key,
			                        "Hero image for " + robot->name + " (" + std::to_string(robot->year) + ")",
			                        [this](const std::string& message) { announce(message); });

			// A picked image sets the field on the server, which the browser's
			// own dirty marking never sees.
			m_hero_asset_key.control->changed().connect(this, [] { ui::mark_changed("robot-form"); });

			m_name.control->setValueText(Wt::WString::fromUTF8(robot->name));
			m_slug.control->setValueText(Wt::WString::fromUTF8(robot->slug));
			m_year.control->setValueText(std::to_string(robot->year));
			m_season.control->setValueText(Wt::WString::fromUTF8(robot->season));
			// Verbatim, NEEDS-INPUT markers and all. Those markers are the record
			// of what the team still owes on this page, README.md counts them with
			// grep, and an editor that stripped or "tidied" them would shrink that
			// inventory silently — the one way a missing section stops being
			// missing without anyone writing it.
			m_description.control->setValueText(Wt::WString::fromUTF8(robot->description));
			m_specs.control->setValueText(Wt::WString::fromUTF8(robot->specs));
			m_awards.control->setValueText(Wt::WString::fromUTF8(robot->awards));

			// Through add_paragraph rather than a hand-rolled WText:
			// setInline(false) alone emits a bare <div>, which is not what a
			// screen reader's "next paragraph" command moves to. See
			// editor_widgets.hpp.
			auto* const help =
			  add_paragraph(m_body,
			                "The robot's page is at /robots/<slug>. Lowercase letters, digits and hyphens only.",
			                "field-help");
			help->setId("robot-slug-help");
			// add_form_field already pointed aria-describedby at the error
			// element; both ids have to be listed or naming the help text
			// silently unnames the error.
			m_slug.control->setAttributeValue("aria-describedby", "robot-slug-help robot-slug-error");

			auto* const actions = m_body->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const save_button = ui::add_button(actions, "Save", ui::button_kind::primary, "save-robot");
			ui::follow_dirty(save_button, "robot-form", "Save", "robot-editor-summary", m_just_saved);
			m_just_saved = false;
			save_button->clicked().connect([this] { save(); });

			// Not offered at all to a session that may no longer edit this
			// site's content. handle_path refreshes the session before every
			// internal navigation, so this reads the account's CURRENT
			// authority rather than whatever it held when the tab was opened
			// — and remove_robot() re-reads the row itself for the press that
			// beats the next navigation to it.
			if(!may_edit_content(m_session))
			{
				return;
			}

			auto* const delete_button = ui::add_button(actions, "Delete robot", ui::button_kind::destructive, "delete-robot");
			delete_button->clicked().connect([this] { remove_robot(); });
		}

		void robot_editor_screen::save()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			clear_field_error(m_slug);
			clear_field_error(m_name);

			const auto current = m_content.find_robot_by_id(m_robot_id);
			if(!current.has_value())
			{
				report("This robot no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto name = trim(m_name.control->valueText().toUTF8());
			const auto slug = trim(m_slug.control->valueText().toUTF8());

			if(name.empty())
			{
				set_field_error(m_name, "A robot needs a name.");
				report("The robot was not saved: it needs a name.");
				return;
			}

			if(slug.empty())
			{
				set_field_error(m_slug, "A robot needs a slug.");
				report("The robot was not saved: it needs a slug.");
				return;
			}

			// slugify is what derived every existing slug, so anything it would
			// change is something no URL can carry — a slash above all, which
			// would make /robots/<slug> parse as three segments and never reach
			// the robot.
			//
			// The page reserved list is deliberately NOT applied: those are
			// first-segment claims and this slug is the second segment. See
			// create_robot() and history_view.cpp's robot_slug_usable().
			if(paths::slugify(slug) != slug)
			{
				set_field_error(m_slug, "Use lowercase letters, digits and hyphens only.");
				report("The robot was not saved: a slug may contain lowercase letters, digits and hyphens only.");
				return;
			}

			// Nothing in the schema enforces slug uniqueness, and content_db::
			// find_robot resolves a slug through Dbo's resultValue(), which THROWS
			// on a multi-row result rather than picking one. A duplicate does not
			// leave one robot quietly unreachable — it takes BOTH of them down
			// with a 500, and the only way back is a hand edit to a database this
			// UI would also refuse to open.
			for(const auto& other: m_content.load_robots())
			{
				if(other.id != m_robot_id && other.slug == slug)
				{
					set_field_error(m_slug, "Another robot already uses that slug.");
					report("The robot was not saved: another robot already uses the slug '" + slug + "'.");
					return;
				}
			}

			// The Gallery is the album named by the slug, so a new slug takes
			// the photos with it (after the write, below) — unless the new
			// slug's album already holds photos, which would merge two
			// galleries. Asked before anything is written.
			if(const auto refusal = robot_album_move_refusal(m_ctx, current->slug, slug); !refusal.empty())
			{
				set_field_error(m_slug, refusal);
				report("The robot was not saved. " + refusal);
				return;
			}

			// Snapshot the state BEFORE the write. A revision records what the
			// robot used to be, so reverting to it restores that state;
			// snapshotting after would make every revision a copy of the thing it
			// is supposed to undo.
			const robot_entry before = *current;

			robot_entry updated  = before;
			updated.name         = name;
			updated.slug         = slug;
			updated.year         = parse_int(m_year.control->valueText().toUTF8(), before.year);
			updated.season       = trim(m_season.control->valueText().toUTF8());
			// Not trimmed and not filtered: a description is prose, its leading
			// whitespace may be deliberate, and its NEEDS-INPUT markers are part
			// of the record.
			updated.description  = m_description.control->valueText().toUTF8();
			updated.specs        = m_specs.control->valueText().toUTF8();
			updated.awards       = m_awards.control->valueText().toUTF8();
			updated.hero_asset_key = trim(m_hero_asset_key.control->valueText().toUTF8());

			// The slug is checked again under the write lock, with the write: the
			// check above ran in a transaction of its own, so two saves could
			// each pass it before either wrote.
			bool written    = false;
			bool slug_taken = false;
			{
				content_db::transaction_scope scope{m_content};
				slug_taken = std::ranges::any_of(m_content.load_robots(), [&](const robot_entry& other)
				                                 { return other.id != m_robot_id && other.slug == slug; });
				if(!slug_taken)
				{
					written = m_content.update_robot(updated);
					scope.commit();
				}
			}
			if(slug_taken)
			{
				set_field_error(m_slug, "Another robot already uses that slug.");
				report("The robot was not saved: another robot already uses the slug '" + slug + "'.");
				return;
			}
			if(!written)
			{
				report("This robot no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto summary = describe_robot_change(before, updated);
			// record() stays outside the scope above: revision_db is a separate
			// connection to the same file, so recording from inside one blocks
			// on a lock this thread holds.
			m_revisions.record(entity_kind::robot, m_robot_id, to_json(before), m_session.user_id, summary);

			if(const auto stayed = move_robot_album(m_ctx, before.slug, updated.slug); !stayed.empty())
			{
				report("Saved. " + summary + ". " + stayed);
				m_just_saved = true;
				build();
				return;
			}
			announce("Saved. " + summary);
			m_just_saved = true;
			build();
		}

		void robot_editor_screen::remove_robot()
		{
			// The actor's ROW, re-read here and nowhere earlier. A delete
			// cascades and the only way back is the revision this handler is
			// about to record, so the authority it runs on must come from the
			// database and not from the render that built the button.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			const auto current = m_content.find_robot_by_id(m_robot_id);
			if(!current.has_value())
			{
				report("This robot no longer exists.");
				build();
				return;
			}

			// The last chance to record what the robot was: after this call there
			// is nothing left to snapshot.
			const auto summary = "Deleted the robot '" + current->name + "'";

			m_content.delete_robot(m_robot_id);
			m_revisions.record(entity_kind::robot, m_robot_id, to_json(*current), m_session.user_id, summary);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(std::string{paths::admin_path} + "/robots", true);
				return;
			}
			report(summary + ".");
			build();
		}
	} // namespace

	std::string describe_robot_change(const robot_entry& before, const robot_entry& after)
	{
		std::vector<std::string> changed;

		// Lowercase field names, and the same words the editor's labels use, so a
		// history row reads as a sentence about the form someone filled in.
		note_if_changed(changed, before.name, after.name, "name");
		note_if_changed(changed, before.slug, after.slug, "slug");
		note_if_changed(changed, before.year, after.year, "year");
		note_if_changed(changed, before.season, after.season, "season");
		note_if_changed(changed, before.description, after.description, "description");
		note_if_changed(changed, before.specs, after.specs, "specifications");
		note_if_changed(changed, before.awards, after.awards, "awards");
		note_if_changed(changed, before.hero_asset_key, after.hero_asset_key, "hero image");

		return describe_changes(changed);
	}

	std::unique_ptr<Wt::WWidget> make_robot_list(const render_context& ctx)
	{
		return std::make_unique<robot_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_robot_editor(long long id, const render_context& ctx)
	{
		const auto robot = ctx.content.find_robot_by_id(id);
		if(!robot.has_value())
		{
			return nullptr;
		}
		return std::make_unique<robot_editor_screen>(*robot, ctx);
	}
} // namespace admin
