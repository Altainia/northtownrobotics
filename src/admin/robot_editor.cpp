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
#include "admin/draft_item_editor.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/placed_image_field.hpp"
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

		// A robot on drafts: draft_item_editor's lifecycle, with the robot's
		// fields, its hero placed through placed_image_field, and its gallery
		// (the album named by the slug) edited in the draft.
		class robot_editor_screen final: public draft_item_editor<robot_entry>
		{
		public:
			robot_editor_screen(const robot_entry& robot, const render_context& ctx);

		private:
			void reset_fields() override;
			void build_fields(Wt::WContainerWidget* parent) override;
			robot_entry form_state() const override;
			std::vector<placement> form_placements(const robot_entry& state) const override;
			bool valid(robot_entry& state, const std::string& refused) override;
			draft_payload payload_for(const robot_entry&                       state,
			                          std::vector<placement>                   placements,
			                          std::optional<std::vector<album_change>> album_changes) override;

			bool valid_fields(const robot_entry& state, const std::string& refused);
			void build_gallery(Wt::WContainerWidget* parent);

			form_field m_year;
			form_field m_name;
			form_field m_slug;
			form_field m_season;
			form_field m_description;
			form_field m_specs;
			form_field m_awards;
			form_field m_hero_asset_key;
			placed_image_field m_hero;
			// The gallery: the album named by the slug, edited in the draft.
			std::unique_ptr<album_draft_editor> m_album;
		};

		robot_editor_screen::robot_editor_screen(const robot_entry& robot, const render_context& ctx):
		  draft_item_editor{robot.id, ctx,
		                    item_editor_words{.shell_title  = "Edit robot",
		                                      .publish_live = "Publish this draft? The robot's page changes at once.",
		                                      .publish_new  = "Publish this robot? Its page goes on the site at once.",
		                                      .off_where    = "the site",
		                                      .unpublished  = "Unpublished. The robot's page is off the site; it "
		                                                      "stays here, with its draft, and can be published again.",
		                                      .publish      = publish_robot_draft,
		                                      .unpublish    = unpublish_robot,
		                                      .describe     = describe_robot_publish}},
		  m_hero{placed_image_words{.where = "robot-hero", .key_noun = "hero image key", .photo_noun = "hero photo"},
		         m_ctx, m_placements}
		{
			m_album = std::make_unique<album_draft_editor>(
			  ctx, *m_picker,
			  album_draft_host{
			    .kind_noun = "robot",
			    .may_write = [this](const std::string& verb) { return may_write_draft(verb); },
			    .exists    = [this] { return m_live.has_value() && m_content.find_robot_by_id(m_id).has_value(); },
			    .placements    = [this]() -> const std::vector<placement>& { return m_placements; },
			    .saved_changes = [this]
			    { return m_draft.has_value() ? m_draft->payload.album_changes : std::vector<album_change>{}; },
			    .write =
			      [this](const std::function<void(std::vector<placement>&)>& edit, std::vector<album_change> changes)
			    {
				    const auto state      = form_state();
				    auto       placements = form_placements(state);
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

		void robot_editor_screen::reset_fields()
		{
			m_name = m_slug = m_year = m_season = m_description = m_specs = m_awards = m_hero_asset_key = {};
			m_hero.reset();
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

			m_hero.build(form, *m_picker, m_hero_asset_key,
			             "Hero image for " + robot.name + " (" + std::to_string(robot.year) + ")",
			             [this](const std::string& message) { announce(message); }, [this] { m_frame->mark_dirty(); });

			build_gallery(parent);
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

		std::vector<placement> robot_editor_screen::form_placements(const robot_entry& state) const
		{
			return m_hero.placements_for(state.hero_asset_key);
		}

		bool robot_editor_screen::valid(robot_entry& state, const std::string& refused)
		{
			return valid_fields(state, refused) &&
			       m_hero.valid(state.hero_asset_key, image_kept(state.hero_asset_key),
			                    [this](const std::string& message) { report(message); });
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
			                       { return other.id != m_id && other.slug == slug; }))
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

		draft_payload robot_editor_screen::payload_for(const robot_entry&                       state,
		                                               std::vector<placement>                   placements,
		                                               std::optional<std::vector<album_change>> album_changes)
		{
			auto payload = draft_item_editor::payload_for(state, std::move(placements), std::move(album_changes));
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
			return payload;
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
