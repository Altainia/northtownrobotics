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
#include "admin/album_state.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_item_editor.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_anchors.hpp"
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
#include "widgets/icons.hpp"
#include "widgets/md_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	// The editor's words: its title, its Publish… and Unpublish… questions
	// and its publish functions (draft_item_editor.hpp's item_editor_words).
	template<>
	const item_editor_words& item_words<robot_entry>()
	{
		static const item_editor_words words{.shell_title  = "Edit robot",
		                                     .publish_live = "Publish this draft? The robot's page changes at once.",
		                                     .publish_new  = "Publish this robot? Its page goes on the site at once.",
		                                     .off_where    = "the site",
		                                     .unpublished  = "Unpublished. The robot's page is off the site; it "
		                                                     "stays here, with its draft, and can be published again.",
		                                     .publish      = publish_robot_draft,
		                                     .unpublish    = unpublish_robot,
		                                     .describe     = describe_robot_publish};
		return words;
	}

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
			content_db& m_content;
			draft_db&   m_drafts;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		robot_list_screen::robot_list_screen(const render_context& ctx):
		  admin_shell{screen::robots, "Robots", access_of(ctx.session)},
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
			m_body = body()->addNew<Wt::WContainerWidget>();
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

			auto* const rows =
			  ui::add_scrolling_table(m_body, "All robots", {"Name", "Year", "Slug", "Season", "On the site"});

			for(const auto& robot: m_content.load_robots())
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const name_cell = row->addNew<Wt::WContainerWidget>();
				name_cell->setHtmlTagName("td");

				auto* const link = name_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(robot.id)));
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
			robot_editor_screen(const robot_entry& robot, const render_context& ctx,
			                    std::optional<album_photo_ref> photo = std::nullopt);

			// Without JavaScript, a gallery photo's own page in place of the
			// form: false when the gallery has no such photo (the 404).
			bool photo_found() const { return m_photo_found; }

		private:
			void                   reset_fields() override;
			void                   build_fields(Wt::WContainerWidget* parent) override;
			robot_entry            form_state() const override;
			std::vector<placement> form_placements(const robot_entry& state) const override;
			bool                   valid(robot_entry& state, const std::string& refused) override;
			void                   mark_image(const robot_entry& state, const draft_field_mark& mark) override
			{
				m_hero.mark(state.hero_asset_key, mark);
			}
			draft_payload payload_for(const robot_entry& state, std::vector<placement> placements,
			                          std::optional<std::vector<album_state>> album_states) override;

			void build_gallery(Wt::WContainerWidget* parent);
			bool fields_only() const override { return m_photo.has_value(); }
			// The gallery's block, the same for the editor and a photo's page.
			album_block gallery_block() const;

			form_field         m_year;
			form_field         m_name;
			form_field         m_slug;
			form_field         m_season;
			form_field         m_description;
			form_field         m_specs;
			form_field         m_awards;
			form_field         m_hero_asset_key;
			placed_image_field m_hero;
			// The gallery: the album named by the slug, edited in the draft.
			std::unique_ptr<album_draft_editor> m_album;
			// Set: this screen is a gallery photo's own page (no JavaScript).
			std::optional<album_photo_ref> m_photo;
			bool                           m_photo_found{true};
		};

		robot_editor_screen::robot_editor_screen(const robot_entry& robot, const render_context& ctx,
		                                         std::optional<album_photo_ref> photo):
		  draft_item_editor{robot.id, ctx, item_words<robot_entry>()},
		  m_hero{placed_image_words{.where = std::string{traits::image_where}}, m_ctx, m_placements},
		  m_photo{std::move(photo)}
		{
			// The album popups, built with the screen like the picker.
			m_album = std::make_unique<album_draft_editor>(
			  ctx, *m_picker, add_album_popups(body()),
			  album_draft_host{
			    .said         = [this] { return status().summary()->text().toUTF8(); },
			    .kind_noun    = "robot",
			    .may_write    = [this](const std::string& verb) { return may_write_draft(verb); },
			    .exists       = [this] { return m_live.has_value() && m_content.find_robot_by_id(m_id).has_value(); },
			    .placements   = [this]() -> const std::vector<placement>& { return m_placements; },
			    .states       = [this] { return m_album_states; },
			    .write        = [this](std::vector<album_state> states) { return write_typed(std::move(states)); },
			    .rebuilt      = [this] { rebuilt(); },
			    .report_stale = [this] { report(std::string{other_tab_words}); },
			    .report       = [this](const std::string& message) { report(message); },
			    .announce = [this](const std::string& message, const std::string& note) { announce(message, note); }});
			read_saved();
			build();
		}

		void robot_editor_screen::reset_fields()
		{
			m_name = m_slug = m_year = m_season = m_description = m_specs = m_awards = m_hero_asset_key = {};
			m_hero.reset();
		}

		void robot_editor_screen::build_fields(Wt::WContainerWidget* parent)
		{
			if(m_photo.has_value())
			{
				m_photo_found = m_album->build_photo_page(
				  parent, photo_page{.block     = gallery_block(),
				                     .n         = m_photo->n,
				                     .back_path = editor_path(m_id),
				                     .go        = [this](const std::string& path, const std::string& fragment) {
                               m_frame->leave_for(path, fragment);
				                     }});
				return;
			}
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
			// The rule a slug must meet sits right under its field, where it
			// is read; what the slug is for is behind the label's "?".
			auto* const help = add_paragraph(form, "Lowercase letters, digits and hyphens only.", "field-help");
			help->setId("robot-slug-help");
			// add_form_field already pointed aria-describedby at the error
			// element; both ids have to be listed or naming the help text
			// silently unnames the error.
			m_slug.control->setAttributeValue("aria-describedby", "robot-slug-help robot-slug-error");
			ui::add_field_help(m_slug, "Slug",
			                   "The robot's page is at /robots/<slug>. Its gallery is the album with the same name, "
			                   "and moves with it when published.");
			m_year = add_form_field(form, "robot-year", "Year", std::make_unique<Wt::WLineEdit>(), false);
			// type=number is a native input attribute, so the field still
			// constrains input with JavaScript off.
			m_year.control->setAttributeValue("type", "number");
			m_season = add_form_field(form, "robot-season", "Season", std::make_unique<Wt::WLineEdit>(), false);
			m_description =
			  add_form_field(form, "robot-description", "Description", std::make_unique<Wt::WTextArea>(), false);
			m_specs  = add_form_field(form, "robot-specs", "Specifications", std::make_unique<Wt::WTextArea>(), false);
			m_awards = add_form_field(form, "robot-awards", "Awards", std::make_unique<Wt::WTextArea>(), false);
			// The hero's field and its placement in one block, the spot a
			// Used in link lands on (editor_anchors.hpp).
			auto* const hero = form->addNew<Wt::WContainerWidget>();
			hero->setId(std::string{robot_hero_anchor});
			m_hero_asset_key = add_form_field(hero, "robot-hero-asset-key", "Hero image asset key",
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
			// The three Markdown fields: a toolbar, Write / Preview and the
			// robot page's own rendering each.
			for(const auto& [field, prefix]: {std::pair{&m_description, "robot-description"},
			                                  std::pair{&m_specs, "robot-specs"}, std::pair{&m_awards, "robot-awards"}})
			{
				auto* const area = dynamic_cast<Wt::WTextArea*>(field->control);
				ui::add_md_editor(area, prefix, m_ctx.site_url);
			}
			// Before the button: its preview reads the field's value as it is
			// built.
			m_hero_asset_key.control->setValueText(Wt::WString::fromUTF8(robot.hero_asset_key));

			m_hero.build(
			  hero, *m_picker, m_hero_asset_key,
			  "Hero image for " + robot.name + " (" + std::to_string(robot.year) + ")",
			  [this](const std::string& message, const std::string& note) { announce(message, note); },
			  [this] { m_frame->recheck_dirty(); }, [this] { m_frame->mark_dirty(); });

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
			m_album->build(group, gallery_block());
		}

		album_block robot_editor_screen::gallery_block() const
		{
			return album_block{.prefix    = "robot-gallery",
			                   .names     = [this] { return album_names{.live = m_live->slug, .draft = m_base.slug}; },
			                   .follow    = nullptr,
			                   .add_label = {},
			                   .heading_level = 4,
			                   .name_missing  = {},
			                   .photo_path    = [id = m_id](std::size_t n) { return robot_album_photo_path(id, n); }};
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
			// Save draft's checks are item_draft_refusal's; this marks the
			// field each answer is about. The hero's own error is cleared
			// only once the check reaches it, as it always was.
			const auto refusal = draft_check(state);
			clear_field_error(m_slug);
			clear_field_error(m_name);
			const auto* const mark = refusal.marks.empty() ? nullptr : &refusal.marks.front();
			if(!refusal || (mark != nullptr && mark->field == draft_field::image))
			{
				m_hero.clear_error();
			}
			if(!refusal)
			{
				// Then every gallery photo the copy added or re-described: the
				// sentence names the photo, so no field is marked.
				if(const auto albums = album_states_refusal(m_ctx, payload_for(state, {}, std::nullopt).album_states);
				   albums)
				{
					report(albums.led(refused));
					return false;
				}
				return true;
			}
			if(mark != nullptr)
			{
				switch(mark->field)
				{
				case draft_field::name:
					set_field_error(m_name, mark->message);
					break;
				case draft_field::slug:
					set_field_error(m_slug, mark->message);
					break;
				case draft_field::image:
					m_hero.mark(state.hero_asset_key, *mark);
					break;
				default:
					break;
				}
			}
			report(refusal.led(refused));
			return false;
		}

		draft_payload robot_editor_screen::payload_for(const robot_entry& state, std::vector<placement> placements,
		                                               std::optional<std::vector<album_state>> album_states)
		{
			auto payload = draft_item_editor::payload_for(state, std::move(placements), std::move(album_states));
			// The robot has one album, the one its slug names: its state names
			// the slug this write saves, so a slug changed in the draft takes it
			// along, keeping its base (the live album under the old slug,
			// which Publish moves there before the album step).
			for(auto& album: payload.album_states)
			{
				album.album = state.slug;
			}
			if(payload.album_states.size() > 1)
			{
				payload.album_states.resize(1);
			}
			if(!payload.album_states.empty())
			{
				// Equal to the album as the editor shows it live (the live
				// slug's photos, then the new slug's) is no change.
				const auto loaded = m_ctx.manifest.load();
				const auto live   = m_live.has_value() ? m_live->slug : state.slug;
				// The live album as the editor shows it; none when the image list
				// could not be read, where every album would read as empty (see
				// the page editor's prune).
				const auto read = [&](const std::string& album) {
					auto photos = album_photos_of(loaded.document.media_items, live);
					if(album != live)
					{
						for(auto& photo: album_photos_of(loaded.document.media_items, album))
						{
							if(!std::ranges::contains(photos, photo.key, &album_photo::key))
							{
								photos.push_back(std::move(photo));
							}
						}
					}
					return photos;
				};
				prune_album_states(payload.album_states, {state.slug},
				                   loaded.parse_failed ? live_album_reader{} : live_album_reader{read});
			}
			return payload;
		}
	} // namespace

	std::string describe_robot_change(const robot_entry& before, const robot_entry& after,
	                                  const std::vector<std::string>& also)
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

		changed.insert(changed.end(), also.begin(), also.end());
		return describe_changes(changed);
	}

	std::unique_ptr<Wt::WWidget> make_robot_list(const render_context& ctx)
	{
		return std::make_unique<robot_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_robot_editor(long long id, const render_context& ctx)
	{
		return make_robot_editor(id, ctx, std::nullopt);
	}

	std::unique_ptr<Wt::WWidget> make_robot_editor(long long id, const render_context& ctx,
	                                               std::optional<album_photo_ref> photo)
	{
		const auto robot = ctx.content.find_robot_by_id(id);
		if(!robot.has_value())
		{
			return nullptr;
		}
		const bool asked  = photo.has_value();
		auto       screen = std::make_unique<robot_editor_screen>(*robot, ctx, std::move(photo));
		if(asked && !screen->photo_found())
		{
			return nullptr;
		}
		return screen;
	}
} // namespace admin
