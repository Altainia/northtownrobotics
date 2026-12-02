#include "robot_editor.hpp"

#include <algorithm>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDate.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/album_draft_editor.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "admin/robot_album.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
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
			draft_db&             m_drafts;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		robot_list_screen::robot_list_screen(const render_context& ctx):
		  admin_shell{screen::robots, "Robots"},
		  m_content{ctx.content},
		  m_drafts{ctx.drafts},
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
			// leaves the account present and the write refused. A drafter may
			// create one: it starts Not on site, and only a coach's Publish
			// puts it there.
			if(const auto refusal = draft_write_refusal(m_session, "created"); !refusal.empty())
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
			// Not on site until it is published, as a new page is: an
			// "Untitled robot" is never live from the moment it is created.
			created.published = false;
			const auto id     = m_content.add_robot(created);

			announce("Created a robot. It is not on the site until it is published.");

			// Straight into the editor: the point of the control is to start
			// editing, and a coach left on the list has to find the row they just
			// made.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(editor_path(id), true);
				return;
			}
			build();
		}

		void robot_list_screen::build()
		{
			m_body->clear();

			add_paragraph(m_body,
			              "Every robot, newest first, whether it is on the site or not. A new robot starts Not on "
			              "site: its public page is “page not found” until it is published.");

			auto* const create = ui::add_button(m_body, "New robot", ui::button_kind::primary, "new-robot");
			create->clicked().connect([this] { create_robot(); });

			auto* const rows = ui::add_scrolling_table(m_body, "All robots", {"Name", "Year", "Slug", "Season", "On the site"});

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
				// In words, never a colour: Live or Not on site, and whether a
				// draft is waiting.
				add_cell(row,
				         std::string{robot.published ? "Live" : "Not on site"} +
				           (m_drafts.find(entity_kind::robot, robot.id).has_value() ? ", with a draft" : ""),
				         "robot-row-state");
			}
		}

		// ── One robot's editor ────────────────────────────────────────────────

		// The id of the editor's form: what form_dirty.js marks dirty and
		// what every control it relabels names (data-dirty-for).
		const std::string form_id = "robot-editor-form";
		// Where a robot's hero is used, in a draft's placements.
		const std::string hero_where = "robot-hero";

		std::string preview_path(long long id)
		{
			return editor_path(id) + "/preview";
		}

		bool may_draft(const auth::session_data& session)
		{
			return draft_write_refusal(session, {}).empty();
		}

		// A robot on drafts (drafts spec §7, Part B): the fields, the hero
		// placed from the picker (the tray, and its alt text as used here),
		// the gallery edited in the draft, and the shared frame's banner, bar,
		// "This robot" block and confirmations. Every write is the draft; only
		// Publish changes the robot on the site.
		class robot_editor_screen: public admin_shell
		{
		public:
			robot_editor_screen(const robot_entry& robot, const render_context& ctx);

		private:
			void load();
			void build();
			void build_title();
			frame_state frame_now() const;
			void build_fields(Wt::WContainerWidget* parent);
			void build_gallery(Wt::WContainerWidget* parent);

			// What the form holds now, over the draft (or live) robot.
			robot_entry form_state() const;
			bool may_write_draft(const std::string& verb);
			bool valid_fields(const robot_entry& state, const std::string& refused = "The draft was not saved");
			bool valid_hero(const robot_entry& state);
			std::vector<placement> placements_for(const robot_entry& state) const;
			draft_save write_draft(const robot_entry& state, std::vector<placement> placements,
			                       std::optional<std::vector<album_change>> album_changes = std::nullopt);
			void report_stale();
			void rebuilt(bool just_saved);

			void show_hero_fields(const std::string& key, const placement* with);
			void hide_hero_fields();
			void hero_key_changed();

			void save_draft();
			void discard_draft(int version);
			void start_publish();
			void publish_now(std::optional<int> draft_version);
			void unpublish_now();
			bool may_publish(const std::string& verb);
			void remove_robot();

			// References to the stores, never to the render_context, which is
			// a stack temporary.
			content_db&           m_content;
			revision_db&          m_revisions;
			draft_db&             m_drafts;
			auth::user_db&        m_users;
			// render_context's own sign-out callback: a press by an account
			// that has since been REMOVED must end the session rather than
			// merely refuse (revocation.hpp).
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_robot_id{0};

			// What load() read: the live robot, its draft, and what the form
			// starts from (the draft's robot, or the live one).
			std::optional<robot_entry> m_live;
			std::optional<draft_entry> m_draft;
			robot_entry                m_base;
			bool                       m_draft_unreadable{false};
			// The draft's placements, and any made in the picker since.
			std::vector<placement>     m_placements;
			bool                       m_just_saved{false};
			bool                       m_just_published{false};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_title_pills{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			form_field m_year;
			form_field m_name;
			form_field m_slug;
			form_field m_season;
			form_field m_description;
			form_field m_specs;
			form_field m_awards;
			form_field m_hero_asset_key;
			// The hero's placement fields, plain form fields so a photo from
			// the tray can be described without JavaScript: shown while the
			// key is a tray photo or has a placement, and read for the key
			// they were shown for (m_hero_place_key) only.
			Wt::WContainerWidget* m_hero_place_box{nullptr};
			form_field            m_hero_alt;
			form_field            m_hero_credit;
			std::string           m_hero_place_key;

			// A COPY of the context: the picker's handlers fire long after
			// the render that built this screen has returned.
			render_context    m_ctx;
			// Built here, outside m_body (which build() clears), never in an
			// Ajax update.
			ui::modal_dialog* m_picker{nullptr};
			std::unique_ptr<draft_editor_frame> m_frame;
			// The gallery: the album named by the slug, edited in the draft.
			std::unique_ptr<album_draft_editor> m_album;
		};

		robot_editor_screen::robot_editor_screen(const robot_entry& robot, const render_context& ctx):
		  admin_shell{screen::robots, "Edit robot"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_drafts{ctx.drafts},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_robot_id{robot.id},
		  m_ctx{ctx}
		{
			// The <h1> is the shell's and says only "Edit robot"; this says
			// which robot, with its Live / Not on site pill. build() fills
			// both (page_editor_screen's constructor says why not here).
			auto* const title_row = body()->addNew<Wt::WContainerWidget>();
			title_row->setStyleClass("editor-title-row");
			m_title_text = title_row->addNew<Wt::WText>();
			m_title_text->setHtmlTagName("h2");
			m_title_text->setInline(false);
			m_title_text->setStyleClass("admin-entity-title");
			m_title_text->setId("robot-editor-title");
			m_title_pills = title_row->addNew<Wt::WContainerWidget>();
			m_title_pills->setStyleClass("editor-title-pills");

			// Both outside m_body, which build() clears: a message about
			// what just happened must survive the rebuild it triggered.
			attach_status("robot-editor-summary");
			status().live()->setId("robot-editor-live");

			m_body = body()->addNew<Wt::WContainerWidget>();
			m_body->setStyleClass("page-editor-form");
			m_picker            = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			auto* const dialog  = body()->addNew<ui::modal_dialog>("editor-dialog", "Confirm");
			m_frame             = std::make_unique<draft_editor_frame>(m_body, form_id,
			                                                          frame_words{.kind_noun    = "robot",
			                                                                      .this_heading = "This robot",
			                                                                      .delete_label = "Delete robot…",
			                                                                      .publish_id   = "publish-robot",
			                                                                      .this_id      = "this-robot"},
			                                                          *dialog, ctx);
			m_frame->set_focus_target(m_title_text);
			m_album = std::make_unique<album_draft_editor>(
			  ctx, *m_picker,
			  album_draft_host{
			    .kind_noun = "robot",
			    .may_write = [this](const std::string& verb) { return may_write_draft(verb); },
			    .exists    = [this] { return m_live.has_value() && m_content.find_robot_by_id(m_robot_id).has_value(); },
			    .placements    = [this]() -> const std::vector<placement>& { return m_placements; },
			    .saved_changes = [this]
			    { return m_draft.has_value() ? m_draft->payload.album_changes : std::vector<album_change>{}; },
			    .write =
			      [this](const std::function<void(std::vector<placement>&)>& edit, std::vector<album_change> changes)
			    {
				    const auto state      = form_state();
				    auto       placements = placements_for(state);
				    edit(placements);
				    return write_draft(state, std::move(placements), std::move(changes));
			    },
			    .rebuilt      = [this] { rebuilt(false); },
			    .report_stale = [this] { report_stale(); },
			    .report       = [this](const std::string& message) { report(message); },
			    .announce     = [this](const std::string& message) { announce(message); }});
			load();
			build();
		}

		void robot_editor_screen::load()
		{
			m_live             = m_content.find_robot_by_id(m_robot_id);
			m_draft            = m_drafts.find(entity_kind::robot, m_robot_id);
			m_draft_unreadable = false;
			m_placements       = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
			if(!m_live.has_value())
			{
				return;
			}
			std::optional<robot_entry> parsed;
			if(m_draft.has_value())
			{
				parsed             = robot_from_json(m_draft->payload.snapshot_json);
				m_draft_unreadable = !parsed.has_value();
			}
			m_base = parsed.value_or(*m_live);
			// The live row's identity and state, whatever the draft says:
			// neither is the draft's to change.
			m_base.id        = m_live->id;
			m_base.published = m_live->published;
		}

		void robot_editor_screen::rebuilt(bool just_saved)
		{
			load();
			m_just_saved     = just_saved;
			m_just_published = false;
			build();
			m_frame->mark_clean();
		}

		void robot_editor_screen::build()
		{
			m_body->clear();
			m_name = m_slug = m_year = m_season = m_description = m_specs = m_awards = m_hero_asset_key = {};
			m_hero_alt = m_hero_credit = {};
			m_hero_place_box = nullptr;
			m_hero_place_key.clear();
			m_title_pills->clear();

			if(!m_live.has_value())
			{
				// Deleted underneath this editor, by another coach or by this
				// one in another tab. Saying so beats a form whose every write
				// silently fails.
				set_plain_text(m_title_text, "");
				add_paragraph(m_body, "This robot no longer exists.");
				return;
			}

			build_title();
			const auto state = frame_now();
			m_frame->add_banner(m_body, state);
			// Without JavaScript a confirmation is part of the page, here at
			// the top, where a page load puts the reader.
			m_frame->add_confirm_host(m_body);
			build_fields(m_body);
			build_gallery(m_body);
			m_frame->add_bar(
			  m_body, state, [this] { save_draft(); }, [this] { start_publish(); },
			  [this](int version) { discard_draft(version); });
			m_frame->add_this_block(
			  m_body, state, [this] { unpublish_now(); }, [this] { remove_robot(); },
			  "Take " + m_live->name + " off the site? It stays here and can be published again.",
			  "Delete the robot '" + m_live->name + "'? It leaves the site at once, with its draft.");
		}

		frame_state robot_editor_screen::frame_now() const
		{
			return frame_state{
			  .live             = m_live->published,
			  .draft            = m_draft,
			  .draft_unreadable = m_draft_unreadable,
			  // A History revert (or any other recorded change to the live
			  // robot) since the draft was started.
			  .draft_older = m_draft.has_value() &&
			                 m_revisions.latest_revision_id(entity_kind::robot, m_robot_id).value_or(0) !=
			                   m_draft->based_on_revision,
			  .just_saved     = m_just_saved,
			  .just_published = m_just_published,
			  .publisher      = publish_refusal(m_session, {}).empty(),
			  .may_delete     = true,
			  .preview_path   = preview_path(m_robot_id)};
		}

		void robot_editor_screen::build_title()
		{
			set_plain_text(m_title_text, m_base.name);
			add_state_pill(m_title_pills, m_live->published);
			if(m_draft.has_value())
			{
				add_pill(m_title_pills, "Draft", "draft");
			}
		}

		void robot_editor_screen::build_fields(Wt::WContainerWidget* parent)
		{
			const auto& robot = m_base;

			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-details");
			add_heading(group, "h3", "Robot details");

			auto* const form = group->addNew<Wt::WContainerWidget>();
			// Deliberately a <div>, not a <form>. Wt's progressive-bootstrap
			// fallback already wraps the page body in an auto-generated
			// <form id="Wt-form">, and HTML5 forbids nesting one inside
			// another. See widgets/contact_form_section.cpp.
			form->setStyleClass("admin-form robot-fields");

			m_name = add_form_field(form, "robot-name", "Name", std::make_unique<Wt::WLineEdit>(), true);
			m_slug = add_form_field(form, "robot-slug", "Slug", std::make_unique<Wt::WLineEdit>(), true);
			// The slug's help sits right under its field, where it is read.
			auto* const help =
			  add_paragraph(form, "The robot's page is at /robots/<slug>. Lowercase letters, digits and hyphens only. "
			                      "Its gallery is the album with the same name, and moves with it when published.",
			                "field-help");
			help->setId("robot-slug-help");
			// add_form_field already pointed aria-describedby at the error
			// element; both ids have to be listed or naming the help text
			// silently unnames the error.
			m_slug.control->setAttributeValue("aria-describedby", "robot-slug-help robot-slug-error");
			m_year = add_form_field(form, "robot-year", "Year", std::make_unique<Wt::WLineEdit>(), false);
			// type=number is a native input attribute, so the field still
			// constrains input with JavaScript off.
			m_year.control->setAttributeValue("type", "number");
			m_season      = add_form_field(form, "robot-season", "Season", std::make_unique<Wt::WLineEdit>(), false);
			m_description = add_form_field(form, "robot-description", "Description",
			                               std::make_unique<Wt::WTextArea>(), false);
			m_specs       = add_form_field(form, "robot-specs", "Specifications",
			                               std::make_unique<Wt::WTextArea>(), false);
			m_awards      = add_form_field(form, "robot-awards", "Awards", std::make_unique<Wt::WTextArea>(), false);
			m_hero_asset_key = add_form_field(form, "robot-hero-asset-key", "Hero image asset key",
			                                  std::make_unique<Wt::WLineEdit>(), false);

			m_name.control->setValueText(Wt::WString::fromUTF8(robot.name));
			m_slug.control->setValueText(Wt::WString::fromUTF8(robot.slug));
			m_year.control->setValueText(std::to_string(robot.year));
			m_season.control->setValueText(Wt::WString::fromUTF8(robot.season));
			// Verbatim, NEEDS-INPUT markers and all: those markers are the
			// record of what the team still owes on this page.
			m_description.control->setValueText(Wt::WString::fromUTF8(robot.description));
			m_specs.control->setValueText(Wt::WString::fromUTF8(robot.specs));
			m_awards.control->setValueText(Wt::WString::fromUTF8(robot.awards));
			// Before the button: its preview reads the field's value as it is
			// built.
			m_hero_asset_key.control->setValueText(Wt::WString::fromUTF8(robot.hero_asset_key));

			// What is chosen is placed: its alt text as used here, kept in
			// the draft as the robot's hero (drafts spec §4).
			add_choose_image_button(
			  form, *m_picker, m_ctx, m_hero_asset_key,
			  "Hero image for " + robot.name + " (" + std::to_string(robot.year) + ")",
			  [this](const std::string& message) { announce(message); },
			  placement_hook{.where   = hero_where,
			                 .current = [this]() -> std::optional<placement>
			                 {
				                 const auto found = std::ranges::find(m_placements, hero_where, &placement::where);
				                 return found != m_placements.end() ? std::optional{*found} : std::nullopt;
			                 },
			                 .placed = [this](const placement& made, const picker_review&)
			                 {
				                 std::erase_if(m_placements, [](const placement& p) { return p.where == hero_where; });
				                 m_placements.push_back(made);
				                 show_hero_fields(made.key, &made);
				                 return true;
			                 }});

			m_hero_place_box = form->addNew<Wt::WContainerWidget>();
			m_hero_place_box->setId("robot-hero-placement");
			m_hero_place_box->setStyleClass("placement-fields");
			m_hero_alt    = add_form_field(m_hero_place_box, "robot-hero-alt", "Alt text, as used here",
			                               std::make_unique<Wt::WLineEdit>(), false);
			m_hero_credit = add_form_field(m_hero_place_box, "robot-hero-credit", "Credit",
			                               std::make_unique<Wt::WLineEdit>(), false);
			m_hero_place_box->hide();
			const auto& key    = robot.hero_asset_key;
			const auto  placed = std::ranges::find_if(m_placements, [&](const placement& p)
			                                          { return p.where == hero_where && p.key == key; });
			const bool  coach  = may_edit_content(m_session);
			if(!key.empty() && (coach || drafter_visible_keys(m_ctx).contains(key)) &&
			   (placed != m_placements.end() || m_ctx.tray.find_by_key(key).has_value()))
			{
				show_hero_fields(key, placed != m_placements.end() ? &*placed : nullptr);
			}
			m_hero_asset_key.control->changed().connect(this, [this] { hero_key_changed(); });
			// A picked image changes the field on the server, which the
			// browser's own dirty marking never sees.
			m_hero_asset_key.control->changed().connect(this, [this] { m_frame->mark_dirty(); });
		}

		void robot_editor_screen::build_gallery(Wt::WContainerWidget* parent)
		{
			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-gallery");
			group->setId("robot-gallery");
			add_heading(group, "h3", "Gallery");
			add_paragraph(group,
			              "The photos on the robot's page, from the album named by its slug. Adding or removing one "
			              "changes the draft; the page changes when the robot is published.",
			              "field-help");
			// The album the robot has now, and the one the draft's changes
			// name: a draft's new slug takes the album there on publish.
			m_album->build(group, album_block{.prefix        = "robot-gallery",
			                                  .names         = [this]
			                                  { return album_names{.live = m_live->slug, .draft = m_base.slug}; },
			                                  .follow        = nullptr,
			                                  .add_label     = {},
			                                  .heading_level = 4});
		}

		robot_entry robot_editor_screen::form_state() const
		{
			robot_entry state = m_base;
			if(m_name.control == nullptr)
			{
				return state;
			}
			state.name   = trim(m_name.control->valueText().toUTF8());
			state.slug   = trim(m_slug.control->valueText().toUTF8());
			state.year   = parse_int(m_year.control->valueText().toUTF8(), m_base.year);
			state.season = trim(m_season.control->valueText().toUTF8());
			// Not trimmed and not filtered: prose, whose leading whitespace
			// may be deliberate and whose NEEDS-INPUT markers are the record.
			state.description    = m_description.control->valueText().toUTF8();
			state.specs          = m_specs.control->valueText().toUTF8();
			state.awards         = m_awards.control->valueText().toUTF8();
			state.hero_asset_key = trim(m_hero_asset_key.control->valueText().toUTF8());
			return state;
		}

		bool robot_editor_screen::may_write_draft(const std::string& verb)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return false;
			}
			// Still signed in is not still permitted: a grant revoked since
			// the render leaves the account present and the write refused.
			if(const auto refusal = draft_write_refusal(m_session, verb); !refusal.empty())
			{
				build();
				report(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_robot_by_id(m_robot_id).has_value())
			{
				report("This robot no longer exists, so nothing was " + verb + ".");
				load();
				build();
				return false;
			}
			return true;
		}

		bool robot_editor_screen::valid_fields(const robot_entry& state, const std::string& refused)
		{
			clear_field_error(m_slug);
			clear_field_error(m_name);
			const auto& slug = state.slug;
			if(state.name.empty())
			{
				set_field_error(m_name, "A robot needs a name.");
				report(refused + ": the robot needs a name.");
				return false;
			}
			if(slug.empty())
			{
				set_field_error(m_slug, "A robot needs a slug.");
				report(refused + ": the robot needs a slug.");
				return false;
			}
			// slugify is what derived every existing slug, so anything it
			// would change is something no URL can carry — a slash above all,
			// which would make /robots/<slug> parse as three segments. The
			// page reserved list is deliberately NOT applied: those are
			// first-segment claims and this slug is the second segment.
			if(paths::slugify(slug) != slug)
			{
				set_field_error(m_slug, "Use lowercase letters, digits and hyphens only.");
				report(refused + ": a slug may contain lowercase letters, digits and hyphens only.");
				return false;
			}
			// Nothing in the schema enforces slug uniqueness, and find_robot
			// resolves a slug through resultValue(), which throws on two rows
			// and takes both robots down with a 500.
			if(std::ranges::any_of(m_content.load_robots(), [&](const robot_entry& other)
			                       { return other.id != m_robot_id && other.slug == slug; }))
			{
				set_field_error(m_slug, "Another robot already uses that slug.");
				report(refused + ": another robot already uses the slug '" + slug + "'.");
				return false;
			}
			// The gallery is the album named by the slug, and it moves on
			// publish: refused now as Publish would refuse it, rather than
			// found out by the coach who publishes.
			if(const auto refusal = robot_album_move_refusal(m_ctx, m_live->slug, slug); !refusal.empty())
			{
				set_field_error(m_slug, refusal);
				report(refused + ". " + refusal);
				return false;
			}
			return true;
		}

		bool robot_editor_screen::valid_hero(const robot_entry& state)
		{
			clear_field_error(m_hero_asset_key);
			const auto& key = state.hero_asset_key;
			if(key.empty())
			{
				return true;
			}
			// Not the drafter's choice: what the live robot shows, or what the
			// saved draft already holds (a coach put it in), is kept as it is.
			if(!may_edit_content(m_session) && !drafter_visible_keys(m_ctx).contains(key))
			{
				const bool kept = m_live->hero_asset_key == key ||
				                  (m_draft.has_value() && !m_draft_unreadable && m_base.hero_asset_key == key);
				if(!kept)
				{
					set_field_error(m_hero_asset_key,
					                "That key is not one you can use here. Choose an image with Choose image….");
					report("The draft was not saved: the hero image key is not one you can use.");
					return false;
				}
			}
			// A photo still in the tray goes on the site only with the alt
			// text its placement carries (drafts spec §4).
			if(m_ctx.tray.find_by_key(key).has_value())
			{
				const auto placements = placements_for(state);
				const auto placed     = std::ranges::find(placements, hero_where, &placement::where);
				if(placed == placements.end() || text::is_blank(placed->alt_text))
				{
					if(m_hero_place_box != nullptr && (m_hero_place_box->isHidden() || m_hero_place_key != key))
					{
						show_hero_fields(key, nullptr);
					}
					set_field_error(m_hero_asset_key,
					                "This photo is not on the site yet, so it needs alt text: say what it shows in "
					                "\"Alt text, as used here\".");
					report("The draft was not saved: the hero photo needs alt text.");
					return false;
				}
			}
			return true;
		}

		std::vector<placement> robot_editor_screen::placements_for(const robot_entry& state) const
		{
			// The hero's fields, when shown for the key the robot has.
			const bool typed = m_hero_place_box != nullptr && !m_hero_place_box->isHidden() &&
			                   !state.hero_asset_key.empty() && m_hero_place_key == state.hero_asset_key;
			const auto from_fields = [this](placement& p)
			{
				p.alt_text = trim(m_hero_alt.control->valueText().toUTF8());
				p.credit   = trim(m_hero_credit.control->valueText().toUTF8());
			};

			std::vector<placement> out;
			bool                   hero = false;
			for(const auto& p: m_placements)
			{
				if(p.where != hero_where)
				{
					out.push_back(p);
					continue;
				}
				// Only while the robot shows the key it was written for.
				if(p.key != state.hero_asset_key || hero)
				{
					continue;
				}
				auto kept = p;
				if(typed)
				{
					from_fields(kept);
				}
				out.push_back(std::move(kept));
				hero = true;
			}
			// Words typed for a key with no placement yet (a tray photo named
			// without the picker).
			if(!hero && typed)
			{
				placement made{.where     = hero_where,
				               .key       = state.hero_asset_key,
				               .from_tray = m_ctx.tray.find_by_key(state.hero_asset_key).has_value()};
				from_fields(made);
				out.push_back(std::move(made));
			}
			return out;
		}

		void robot_editor_screen::show_hero_fields(const std::string& key, const placement* with)
		{
			if(m_hero_place_box == nullptr)
			{
				return;
			}
			m_hero_place_key = key;
			m_hero_alt.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->alt_text : ""));
			m_hero_credit.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->credit : ""));
			m_hero_place_box->show();
		}

		void robot_editor_screen::hide_hero_fields()
		{
			if(m_hero_place_box == nullptr)
			{
				return;
			}
			m_hero_place_key.clear();
			m_hero_place_box->hide();
		}

		void robot_editor_screen::hero_key_changed()
		{
			if(m_hero_place_box == nullptr)
			{
				return;
			}
			const auto key = trim(m_hero_asset_key.control->valueText().toUTF8());
			if(!key.empty() && key == m_hero_place_key && !m_hero_place_box->isHidden())
			{
				return;
			}
			const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
			                                         { return p.where == hero_where && p.key == key; });
			if(key.empty())
			{
				hide_hero_fields();
			}
			else if(placed != m_placements.end() &&
			        (may_edit_content(m_session) || drafter_visible_keys(m_ctx).contains(key)))
			{
				show_hero_fields(key, &*placed);
			}
			else if(m_ctx.tray.find_by_key(key).has_value())
			{
				show_hero_fields(key, nullptr);
			}
			else
			{
				hide_hero_fields();
			}
		}

		draft_save robot_editor_screen::write_draft(const robot_entry&                       state,
		                                            std::vector<placement>                   placements,
		                                            std::optional<std::vector<album_change>> album_changes)
		{
			draft_payload payload;
			payload.snapshot_json = to_json(state);
			payload.placements    = std::move(placements);
			payload.album_changes = album_changes.has_value()
			                          ? std::move(*album_changes)
			                          : (m_draft.has_value() ? m_draft->payload.album_changes : std::vector<album_change>{});
			// The robot has one album, the one its slug names: every change
			// (and the words written for its photos) names the slug this write
			// saves, so a slug changed in the draft takes them along. Publish
			// moves the live album there before applying them.
			for(auto& change: payload.album_changes)
			{
				change.album = state.slug;
			}
			for(auto& p: payload.placements)
			{
				if(p.where.starts_with("album:"))
				{
					p.where = "album:" + state.slug;
				}
			}
			// Version-checked: a draft someone else saved since this editor
			// loaded it is refused rather than overwritten.
			const auto expected = m_draft.has_value() ? std::optional<int>{m_draft->version} : std::nullopt;
			const auto based_on = m_draft.has_value()
			                        ? m_draft->based_on_revision
			                        : m_revisions.latest_revision_id(entity_kind::robot, m_robot_id).value_or(0);
			return m_drafts.save(entity_kind::robot, m_robot_id, payload, expected, m_session.user_id, based_on);
		}

		void robot_editor_screen::report_stale()
		{
			// The form is NOT rebuilt: the typing is the person's, and it is
			// still in front of them to copy.
			if(m_drafts.find(entity_kind::robot, m_robot_id).has_value())
			{
				report("Someone else saved this draft since you opened it. Your changes are still here; copy anything "
				       "you need, then reload.");
				return;
			}
			report("Someone else discarded this draft since you opened it. Your changes are still here; copy anything "
			       "you need, then reload.");
		}

		void robot_editor_screen::save_draft()
		{
			if(!may_write_draft("saved"))
			{
				return;
			}
			const auto state = form_state();
			if(!valid_fields(state) || !valid_hero(state))
			{
				return;
			}
			switch(write_draft(state, placements_for(state)))
			{
			case draft_save::stale:
				report_stale();
				return;
			case draft_save::failed:
				report("The draft could not be saved. Try again in a moment.");
				return;
			case draft_save::saved:
				break;
			}
			rebuilt(true);
			announce("Saved.");
		}

		void robot_editor_screen::discard_draft(int version)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = draft_write_refusal(m_session, "discarded"); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}
			// Tray photos the draft used stay in the tray. Version-checked: a
			// save that landed while the question was open is not thrown away
			// unseen.
			if(!m_drafts.discard(entity_kind::robot, m_robot_id, version) &&
			   m_drafts.find(entity_kind::robot, m_robot_id).has_value())
			{
				rebuilt(false);
				report("Someone saved this draft again, so it was not discarded.");
				return;
			}
			rebuilt(false);
			announce("Discarded the draft. This is the live robot.");
		}

		bool robot_editor_screen::may_publish(const std::string& verb)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return false;
			}
			if(const auto refusal = publish_refusal(m_session, verb); !refusal.empty())
			{
				build();
				report(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_robot_by_id(m_robot_id).has_value())
			{
				report("This robot no longer exists, so nothing was " + verb + ".");
				load();
				build();
				return false;
			}
			return true;
		}

		void robot_editor_screen::start_publish()
		{
			if(!may_publish("published"))
			{
				return;
			}
			// Save & publish: what is typed goes into the draft first. The
			// server cannot see the browser's dirty mark, so it compares the
			// form with what it loaded — which is also how a browser without
			// JavaScript, whose Publish… is always enabled, gets the same.
			const auto state      = form_state();
			const auto placements = placements_for(state);
			const auto saved      = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
			if(to_json(state) != to_json(m_base) || placements != saved)
			{
				if(!valid_fields(state, "Nothing was published") || !valid_hero(state))
				{
					return;
				}
				switch(write_draft(state, placements))
				{
				case draft_save::stale:
					report_stale();
					return;
				case draft_save::failed:
					report("The draft could not be saved, so nothing was published. Try again in a moment.");
					return;
				case draft_save::saved:
					break;
				}
				rebuilt(true);
			}
			if(!m_draft.has_value() && m_live->published)
			{
				report("There is nothing new to publish.");
				return;
			}
			if(m_draft_unreadable)
			{
				report("The saved draft could not be read, so it cannot be published. Save draft replaces it with "
				       "what this form shows.");
				return;
			}

			const auto preview = describe_robot_publish(m_ctx, m_robot_id);
			// What the question describes is what may be published: a draft
			// saved before the press, where there was none, is refused.
			const auto version = std::optional<int>{m_draft.has_value() ? m_draft->version : expect_no_draft};
			m_frame->ask({.title         = "Publish robot",
			              .question      = m_live->published ? "Publish this draft? The robot's page changes at once."
			                                                 : "Publish this robot? Its page goes on the site at once.",
			              .confirm_label = "Publish",
			              .confirm_id    = "publish-confirm",
			              .action        = [this, version] { publish_now(version); },
			              .confirm_kind  = ui::button_kind::primary,
			              .details = [preview](Wt::WContainerWidget* host) { add_publish_details(host, preview); }});
		}

		void robot_editor_screen::publish_now(std::optional<int> draft_version)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			const auto result = publish_robot_draft(m_ctx, m_robot_id, {}, draft_version);
			switch(result.outcome)
			{
			case publish_outcome::published:
			case publish_outcome::albums_failed:
				load();
				m_just_saved     = false;
				m_just_published = result.outcome == publish_outcome::published;
				build();
				m_frame->mark_clean();
				if(result.outcome == publish_outcome::published)
				{
					announce(result.message);
				}
				else
				{
					report(result.message);
				}
				return;
			case publish_outcome::refused:
				if(!publish_refusal(m_session, {}).empty())
				{
					// The actor lost publish rights: the screen loses its
					// publish controls with the refusal.
					build();
				}
				report(result.message);
				return;
			case publish_outcome::media_failed:
			case publish_outcome::content_failed:
				report(result.message);
				return;
			}
		}

		void robot_editor_screen::unpublish_now()
		{
			if(!may_publish("unpublished"))
			{
				return;
			}
			if(!unpublish_robot(m_ctx, m_robot_id))
			{
				report("The robot could not be taken off the site. It may be off it already; this shows it as it is "
				       "now.");
				load();
				build();
				return;
			}
			load();
			m_just_published = false;
			build();
			announce("Unpublished. The robot's page is off the site; it stays here, with its draft, and can be "
			         "published again.");
		}

		void robot_editor_screen::remove_robot()
		{
			// The actor's ROW, re-read here and nowhere earlier: the only way
			// back is the revision this handler is about to record, so the
			// authority it runs on must come from the database. A drafter
			// never deletes.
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
				load();
				build();
				return;
			}

			// The last chance to record what the robot was.
			const auto summary = "Deleted the robot '" + current->name + "'";

			m_content.delete_robot(m_robot_id);
			m_revisions.record(entity_kind::robot, m_robot_id, to_json(*current), m_session.user_id, summary);
			// Its draft goes with it: nothing could ever publish it.
			m_drafts.discard(entity_kind::robot, m_robot_id);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				m_frame->mark_clean();
				app->setInternalPath(std::string{path_for(screen::robots)}, true);
				return;
			}
			report(summary + ".");
			load();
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
