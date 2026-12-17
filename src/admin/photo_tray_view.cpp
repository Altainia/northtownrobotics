#include "photo_tray_view.hpp"

#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFileUpload.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <filesystem>
#include <cctype>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/media_worklist.hpp"
#include "admin/revocation.hpp"
#include "admin/upload_form.hpp"
#include "media/image_shrink.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/upload_send.hpp"
#include "attendance/team_clock.hpp"
#include "auth/display_name.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "media/request_limit.hpp"
#include "media/tray_store.hpp"
#include "media/upload_guard.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/date_text.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view tray_url_prefix = "/unlisted/tray/";

		class photo_tray_screen: public admin_shell
		{
		public:
			explicit photo_tray_screen(const render_context& ctx);

		private:
			void build_upload();
			void build_list();
			void build_card(Wt::WContainerWidget* list, const media::tray_photo& photo, std::size_t position,
			                const std::map<std::string, std::string>& used_by);

			void             handle_uploaded();
			void             ask_to_delete(long long id, const Wt::WWidget& opener);
			ui::confirmation delete_question(long long id);
			void             delete_now(long long id);

			// Each draft's use of a tray key, as the page title it sits on.
			// Each used key's label; `copy_only`, when given, gets the keys
			// only someone's working copy uses (no saved draft).
			std::map<std::string, std::string> draft_uses(std::set<std::string>* copy_only = nullptr);
			bool                               may_delete(const media::tray_photo& photo) const;
			std::set<std::string>              taken_keys();

			media::tray_db&               m_tray;
			draft_db&                     m_drafts;
			content_db&                   m_content;
			auth::user_db&                m_users;
			auth::session_data&           m_session;
			media::manifest_writer&       m_manifest;
			std::filesystem::path         m_media_dir;
			const display::date_format&   m_formats;
			std::function<void()>         m_on_signed_out;
			const std::chrono::time_zone* m_zone{nullptr};

			Wt::WFileUpload* m_file{nullptr};
			// The <label> holding m_file, where a fresh one replaces it after
			// an upload, and whether this is the scripted (several files) form.
			Wt::WContainerWidget* m_file_group{nullptr};
			bool                  m_scripted{false};
			// The chosen files' preview (scripted only).
			Wt::WContainerWidget* m_preview{nullptr};
			// While the files are sent (scripted only).
			ui::upload_progress* m_progress{nullptr};
			// The control just replaced: it is still emitting uploaded() when
			// it is taken out, so it is kept until the next replacement.
			std::unique_ptr<Wt::WWidget> m_retired_file;
			// A new, empty file control in m_file_group, wired to this screen.
			void add_file_control();
			// After an upload: an empty control, so Upload adds nothing more
			// until files are chosen again, and no preview of what went up.
			void                  reset_file_control();
			Wt::WContainerWidget* m_list_host{nullptr};
			Wt::WText*            m_list_heading{nullptr};
			ui::confirm_popup*    m_confirm{nullptr};
			// The photo whose question is on its card, without JavaScript
			// (with it, the question is m_confirm's popup).
			std::optional<long long> m_confirming;
		};

		photo_tray_screen::photo_tray_screen(const render_context& ctx):
		  admin_shell{screen::photos, "Photos", access_of(ctx.session)},
		  m_tray{ctx.tray},
		  m_drafts{ctx.drafts},
		  m_content{ctx.content},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_manifest{ctx.manifest},
		  m_media_dir{ctx.media_dir},
		  m_formats{ctx.formats},
		  m_on_signed_out{ctx.on_signed_out}
		{
			attach_status("photo-tray-summary");

			// Two limits, said apart: each photo's (what every image upload
			// states, media::stated_upload_limit_bytes), and the one request
			// all the photos chosen at once are sent in.
			ui::add_paragraph(
			  body(), "Photos uploaded here wait until a page that uses them is published. Each photo can be up "
			          "to " +
			            media::request_limit_text(media::stated_upload_limit_bytes()) +
			            ", and large photos are made smaller. The photos you choose at once are sent together, up "
			            "to " +
			            media::request_limit_text(media::stated_request_limit_bytes()) + " in all.")
			  ->setId("photo-tray-rules");

			// Built once, here: a <dialog> cannot be created in an Ajax update.
			m_confirm = body()->addNew<ui::confirm_popup>("photo-tray-dialog");

			build_upload();

			m_list_host = body()->addNew<Wt::WContainerWidget>();
			build_list();
		}

		void photo_tray_screen::build_upload()
		{
			auto* const slot = body()->addNew<ui::scripted_slot>(
			  [this](Wt::WContainerWidget* const parent) {
				  auto* const host = parent->addNew<Wt::WContainerWidget>();
				  host->setStyleClass("admin-form");
				  auto* const group = host->addNew<Wt::WContainerWidget>();
				  group->setHtmlTagName("label");
				  group->setStyleClass("field");
				  group->setId("photo-tray-file-group");
				  ui::add_text(group, "Photos to add", "field-caption");
				  m_file_group = group;
				  m_scripted   = true;
				  add_file_control();
				  m_preview = add_upload_preview(host, group, "photo-tray");

				  auto* const submit =
				    ui::add_button(ui::add_form_actions(host), "Upload", ui::button_kind::primary, "photo-tray-submit");
				  m_progress = host->addNew<ui::upload_progress>("photo-tray");
				  m_progress->follow(m_file);
				  ui::shrink_before_upload(group, submit, m_progress);
				  submit->clicked().connect([this] {
					  m_progress->start();
					  m_file->upload();
				  });
			  },
			  [this](Wt::WContainerWidget* const parent) {
				  // Without JavaScript, Wt posts the whole page as a multipart
				  // form on the button press and uploaded() fires on the
				  // server: one file at a time.
				  auto* const host = parent->addNew<Wt::WContainerWidget>();
				  host->setStyleClass("admin-form");
				  auto* const group = host->addNew<Wt::WContainerWidget>();
				  group->setHtmlTagName("label");
				  group->setStyleClass("field");
				  group->setId("photo-tray-file-group");
				  ui::add_text(group, "Photo to add", "field-caption");
				  m_file_group = group;
				  m_scripted   = false;
				  add_file_control();
				  auto* const submit =
				    ui::add_button(ui::add_form_actions(host), "Upload", ui::button_kind::primary, "photo-tray-submit");
				  submit->clicked().connect([this] { m_file->upload(); });
				  ui::add_paragraph(host, "Without JavaScript, photos are added one at a time.", "script-needed");
			  });
			slot->setId("photo-tray-upload");
		}

		void photo_tray_screen::add_file_control()
		{
			m_file = m_file_group->addNew<Wt::WFileUpload>();
			m_file->setId("photo-tray-file");
			m_file->setMultiple(m_scripted);
			m_file->setFilters("image/png,image/jpeg,image/webp,image/svg+xml");
			if(m_scripted)
			{
				hide_upload_iframe(m_file_group, m_file);
			}
			m_file->uploaded().connect([this] {
				if(m_progress != nullptr)
				{
					m_progress->finish();
				}
				handle_uploaded();
			});
			m_file->fileTooLarge().connect([this](::int64_t) {
				if(m_progress != nullptr)
				{
					m_progress->finish(false);
				}
				report(media::server_refused_sentence("uploaded"));
			});
			if(m_progress != nullptr)
			{
				m_progress->follow(m_file);
			}
		}

		void photo_tray_screen::reset_file_control()
		{
			if(m_file == nullptr || m_file_group == nullptr)
			{
				return;
			}
			m_retired_file = m_file_group->removeWidget(m_file);
			add_file_control();
			if(m_preview != nullptr)
			{
				clear_upload_preview(m_preview);
			}
		}

		std::map<std::string, std::string> photo_tray_screen::draft_uses(std::set<std::string>* copy_only)
		{
			// The worklists' naming (subject_of) and keys (image_keys_of).
			std::map<std::string, std::string> uses;
			for(const auto& draft: m_drafts.all())
			{
				// "the draft of the robot Tim": the worklists' label
				// (draft_label), so a sponsor and a page of the same name are
				// told apart, and every screen names a draft the same way.
				std::string label = "a draft of a " + std::string{to_string(draft.kind)};
				if(const auto subject = subject_of(draft, m_content); subject.has_value())
				{
					label = subject->label;
					if(!label.empty())
					{
						label.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(label.front())));
					}
					label = "the " + label;
				}
				for(const auto& key: image_keys_of(draft))
				{
					uses.emplace(key, label);
				}
			}
			// A working copy holds its photos as a draft does, named
			// without its owner ("someone's unsaved changes to the robot
			// Tim"): the copy is private, but whoever cannot delete the
			// photo is told why.
			for(const auto& copy: m_drafts.all_unsaved())
			{
				std::string label = "someone's unsaved changes to a " + std::string{to_string(copy.kind)};
				if(const auto subject = subject_of(copy, m_content); subject.has_value())
				{
					label = subject->label;
					if(!label.empty())
					{
						label.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(label.front())));
					}
				}
				for(const auto& key: image_keys_of(copy))
				{
					// A draft's label, already there, wins.
					if(uses.emplace(key, label).second && copy_only != nullptr)
					{
						copy_only->insert(key);
					}
				}
			}
			return uses;
		}

		bool photo_tray_screen::may_delete(const media::tray_photo& photo) const
		{
			if(auth::can(m_session.capabilities, auth::capability::administer_site))
			{
				return true;
			}
			return photo.uploaded_by == m_session.user_id && m_session.user_id != 0 &&
			       upload_refusal(m_session, "deleted").empty();
		}

		std::set<std::string> photo_tray_screen::taken_keys()
		{
			return tray_taken_keys(m_manifest, m_drafts, m_content);
		}

		void photo_tray_screen::build_list()
		{
			m_zone = attendance::team_zone().value_or(nullptr);
			m_list_host->clear();

			m_list_heading = ui::add_heading(m_list_host, "h2", "Photos in the tray");
			m_list_heading->setId("photo-tray-heading");
			// So focus can return here when the card that opened a popup is gone.
			m_list_heading->setAttributeValue("tabindex", "-1");

			const auto photos = m_tray.list();
			if(photos.empty())
			{
				ui::add_paragraph(m_list_host, "No photos are waiting in the tray.")->setId("photo-tray-empty");
				return;
			}

			const auto  used_by = draft_uses();
			auto* const list    = m_list_host->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setStyleClass("photo-tray-grid");
			std::size_t position = 1;
			for(const auto& photo: photos)
			{
				build_card(list, photo, position++, used_by);
			}
		}

		void photo_tray_screen::build_card(Wt::WContainerWidget* list, const media::tray_photo& photo,
		                                   std::size_t position, const std::map<std::string, std::string>& used_by)
		{
			const auto  id_text = std::to_string(photo.id);
			auto* const card    = list->addNew<Wt::WContainerWidget>();
			card->setHtmlTagName("li");
			card->setStyleClass("photo-tray-card");
			card->setId("photo-card-" + id_text);

			auto* const img = card->addNew<Wt::WContainerWidget>();
			img->setHtmlTagName("img");
			img->setStyleClass("photo-tray-thumb");
			img->setId("photo-thumb-" + id_text);
			// A plain path, like the attachment thumbnails: an image URL never
			// carries this tab's ?wtd=. The file name is "<date>-<n>.<ext>",
			// nothing that needs encoding.
			img->setAttributeValue("src", std::string{tray_url_prefix} + photo.file);
			img->setAttributeValue("alt", "Uploaded photo " + std::to_string(position));
			img->setAttributeValue("loading", "lazy");
			if(photo.width > 0 && photo.height > 0)
			{
				img->setAttributeValue("width", std::to_string(photo.width));
				img->setAttributeValue("height", std::to_string(photo.height));
			}

			ui::add_block(card, auth::display_name_for(m_users, photo.uploaded_by), "photo-tray-uploader");
			ui::add_block(card, ui::short_when(photo.uploaded_at, m_formats, m_zone), "photo-tray-date");

			const auto used = used_by.find(photo.key);
			ui::add_block(card, used == used_by.end() ? std::string{"Not used in a draft"} : "Used in " + used->second,
			              "photo-tray-uses")
			  ->setId("photo-uses-" + id_text);

			if(used != used_by.end() || !may_delete(photo))
			{
				return;
			}

			if(m_confirming == photo.id)
			{
				auto c      = delete_question(photo.id);
				c.on_cancel = [this] {
					m_confirming.reset();
					build_list();
				};
				ui::add_inline_confirmation(card, std::move(c))->setId("photo-delete-box-" + id_text);
				return;
			}

			auto* const opener = ui::add_button(card, "Delete", ui::button_kind::destructive, "photo-delete-" + id_text,
			                                    ui::button_size::small);
			opener->clicked().connect([this, opener, id = photo.id] { ask_to_delete(id, *opener); });
		}

		ui::confirmation photo_tray_screen::delete_question(long long id)
		{
			return ui::confirmation{
			  .question     = "Delete this photo?",
			  .explanation  = "This deletes the photo from the tray and from the server. It cannot be undone.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "photo-delete",
			  .must_type    = std::nullopt,
			  .on_confirm   = [this, id](const std::string&) { delete_now(id); },
			  .on_cancel    = {},
			  .details      = {},
			};
		}

		void photo_tray_screen::ask_to_delete(long long id, const Wt::WWidget& opener)
		{
			// A scripted page asks in the popup; a plain one on the card.
			if(Wt::WApplication::instance()->environment().ajax())
			{
				m_confirm->ask(delete_question(id), opener);
				return;
			}
			m_confirming = id;
			build_list();
		}

		void photo_tray_screen::delete_now(long long id)
		{
			m_confirming.reset();
			const auto finish = [this](bool refused, const std::string& message) {
				build_list();
				if(refused)
				{
					report(message);
				}
				else
				{
					announce(message);
				}
				// The card that opened the popup may be gone: focus the
				// refusal, or the heading. The popup closes after this.
				if(m_confirm->is_open())
				{
					m_confirm->return_focus_to(refused ? static_cast<const Wt::WWidget&>(*status().summary())
					                                   : *m_list_heading);
				}
			};

			// Signed out: the tab has already moved, nothing app-level follows.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = upload_refusal(m_session, "deleted"); !refusal.empty())
			{
				finish(true, refusal);
				return;
			}
			const auto photo = m_tray.find(id);
			if(!photo.has_value())
			{
				finish(true, "That photo is no longer in the tray.");
				return;
			}
			if(!may_delete(*photo))
			{
				finish(true, "Nothing was deleted: you can delete only photos you uploaded.");
				return;
			}
			// Asked under the delete's write lock: drafts and working copies
			// are in the same database file, so none can start using the
			// photo between this answer and the delete.
			const auto in_use = [this](const media::tray_photo& held) -> std::string {
				std::set<std::string> copy_only;
				const auto            used_by = draft_uses(&copy_only);
				if(copy_only.contains(held.key))
				{
					return "Nothing was deleted. " + std::string{copies_use_sentence};
				}
				if(const auto used = used_by.find(held.key); used != used_by.end())
				{
					return "Nothing was deleted. It is used in " + used->second + ".";
				}
				return {};
			};
			if(const auto error = media::delete_tray_photo(m_tray, m_media_dir, id, in_use); !error.empty())
			{
				finish(true, error);
				return;
			}
			finish(false, "Deleted the photo.");
		}

		void photo_tray_screen::handle_uploaded()
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = upload_refusal(m_session, "uploaded"); !refusal.empty())
			{
				report(refusal);
				return;
			}

			const auto date = tray_upload_date();

			std::size_t              added = 0;
			std::vector<std::string> refusals;
			// What an SVG's cleaner removed, a line per file: a consequence,
			// so it stays once the confirmation has faded.
			std::vector<std::string> removals;
			// A copy: the control that holds them is replaced below.
			const auto files = m_file->uploadedFiles();
			reset_file_control();
			if(files.empty())
			{
				report("No file was received. Nothing was uploaded.");
				return;
			}
			for(const auto& file: files)
			{
				const auto               bytes = text::read_file(file.spoolFileName()).value_or(std::string{});
				std::vector<std::string> notes;
				const auto               error =
				  media::accept_tray_upload(m_tray, m_media_dir, taken_keys(), bytes, file.clientFileName(),
				                            m_session.user_id, date, nullptr, &notes);
				if(error.empty())
				{
					++added;
					if(const auto removed = media::notes_sentence(notes); !removed.empty())
					{
						removals.push_back(file.clientFileName() + ": " + removed);
					}
				}
				else
				{
					refusals.push_back(file.clientFileName() + ": " + error);
				}
			}

			build_list();

			std::string message = added == 1 ? std::string{"Added 1 photo."} : std::format("Added {} photos.", added);
			if(refusals.empty())
			{
				announce(message, text::join(removals, " "));
				return;
			}
			for(const auto& line: refusals)
			{
				message += " " + line;
			}
			for(const auto& line: removals)
			{
				message += " " + line;
			}
			report(message);
		}
	} // namespace

	std::set<std::string> tray_taken_keys(media::manifest_writer& manifest, draft_db& drafts, content_db& content)
	{
		std::set<std::string> taken = drafts.keys_in_use();
		const auto            doc   = manifest.load().document;
		for(const auto& asset: doc.assets)
		{
			taken.insert(asset.key);
		}
		// Every key the image list still NAMES, listed or not: a place left
		// behind (a removal that failed) or an entry whose image was removed would otherwise
		// hand its words, or its use, to the next tray photo given that
		// neutral key.
		for(const auto& place: doc.places)
		{
			taken.insert(place.image_key);
		}
		// And every key live content or an entry names, listed or not: a
		// section, robot or sponsor whose photo.* entry was deleted would
		// otherwise show the next tray photo given that key once published.
		for(const auto& ref: collect_image_references(content, doc))
		{
			taken.insert(ref.key);
		}
		taken.erase(std::string{});
		return taken;
	}

	std::string tray_upload_date()
	{
		const auto now  = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		const auto zone = attendance::team_zone().value_or(nullptr);
		const auto day  = zone != nullptr ? attendance::local_day(now, zone)
		                                  : std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(now)};
		return attendance::iso_day(day);
	}

	std::unique_ptr<Wt::WWidget> make_photo_tray_view(const render_context& ctx)
	{
		return std::make_unique<photo_tray_screen>(ctx);
	}
} // namespace admin
