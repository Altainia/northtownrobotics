#include "media_review.hpp"

#include <Wt/WImage.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "admin/editor_widgets.hpp"
#include "admin/key_chooser.hpp"
#include "admin/media_editor.hpp"
#include "admin/media_worklist.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		Wt::WContainerWidget* add_button_row(Wt::WContainerWidget* parent)
		{
			auto* const row = parent->addNew<Wt::WContainerWidget>();
			row->setStyleClass("review-actions");
			return row;
		}

		// A <dt>/<dd> pair in a <dl>.
		void add_fact(Wt::WContainerWidget* list, const std::string& term, const std::string& value,
		              const std::string& value_style = {})
		{
			auto* const dt = list->addNew<Wt::WContainerWidget>();
			dt->setHtmlTagName("dt");
			ui::add_text(dt, term);
			auto* const dd = list->addNew<Wt::WContainerWidget>();
			dd->setHtmlTagName("dd");
			ui::add_text(dd, value, value_style);
		}

		// "Used in": every place that shows `key` as the image list and the
		// content are now, each with its own words ("Decorative", its alt
		// text, or "No description"), since an image has none of its own. A
		// draft is named without words: its words are its placements.
		void add_uses_fact(Wt::WContainerWidget* list, const render_context& ctx, const std::string& key)
		{
			auto* const dt = list->addNew<Wt::WContainerWidget>();
			dt->setHtmlTagName("dt");
			ui::add_text(dt, "Used in");
			auto* const dd = list->addNew<Wt::WContainerWidget>();
			dd->setHtmlTagName("dd");
			dd->setId("review-used-in");

			const auto loaded = ctx.manifest.load();
			std::vector<image_reference> uses;
			if(!loaded.parse_failed)
			{
				for(auto& ref: collect_image_references(ctx, loaded.document))
				{
					if(ref.key == key)
					{
						uses.push_back(std::move(ref));
					}
				}
			}
			if(uses.empty())
			{
				ui::add_text(dd, loaded.parse_failed ? "Cannot be told: the image list could not be read." : "Nowhere");
				return;
			}
			auto* const ul = dd->addNew<Wt::WContainerWidget>();
			ul->setHtmlTagName("ul");
			for(const auto& use: uses)
			{
				auto* const li = ul->addNew<Wt::WContainerWidget>();
				li->setHtmlTagName("li");
				ui::add_text(li, use.words.has_value() ? use.label + ": " + words_summary(*use.words) : use.label);
			}
		}

		Wt::WContainerWidget* add_facts(Wt::WContainerWidget* parent)
		{
			auto* const list = parent->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("dl");
			list->setStyleClass("review-facts");
			return list;
		}

		void add_picture(Wt::WContainerWidget* parent, const std::string& url)
		{
			// Empty alt: the path or key, and the file, are written out
			// right beside it, so a screen reader would hear them twice.
			auto* const picture = parent->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, "");
			picture->setStyleClass("review-picture");
		}

		// One use of the dialog: what both reviews share. Held by the
		// handlers its steps connect (each through shared_from_this), and by
		// the dialog's one-shot close handler, so it lives exactly as long as
		// the dialog's current content does.
		class review: public std::enable_shared_from_this<review>
		{
		public:
			review(ui::modal_dialog& dialog, ui::confirm_popup& confirm, const render_context& ctx, review_done done):
			  m_dialog{dialog}, m_confirm{confirm}, m_ctx{ctx}, m_done{std::move(done)}
			{
			}
			virtual ~review() = default;

			// Fills the dialog and opens it.
			void start(const std::string& title)
			{
				m_dialog.set_title(title);
				auto* const content = m_dialog.content();
				content->clear();
				// Status first, so a refusal is read before anything else.
				// No live region: a success closes the popup, and the
				// dashboard's own region says what happened.
				m_status.attach(content, "review-summary", false);
				describe(content);
				m_actions = content->addNew<Wt::WContainerWidget>();
				show_choices();

				m_dialog.on_next_close(
				  [self = shared_from_this()]
				  {
					  if(self->m_resolved)
					  {
						  self->m_done(true, self->m_announcement);
						  return;
					  }
					  // Re-read only after a refusal: an untouched Cancel
					  // never asks the disk anything.
					  const bool gone = self->m_refused && !self->still_belongs();
					  self->m_done(gone, gone ? self->resolved_elsewhere() : std::string{});
				  });
				m_dialog.open();
			}

		protected:
			// The picture and facts, above the actions.
			virtual void describe(Wt::WContainerWidget* content) = 0;
			// The first step: the buttons the popup opens with.
			virtual void show_choices() = 0;
			virtual bool still_belongs() const = 0;
			virtual std::string resolved_elsewhere() const = 0;

			// A success: close, and let the dashboard say it. The question
			// over the review closes first, so the review's own close is the
			// one that places the focus.
			void succeed(std::string announcement)
			{
				m_resolved     = true;
				m_announcement = std::move(announcement);
				m_confirm.close();
				m_dialog.close();
			}

			// Asks over the review, which stays as it is underneath. The safe
			// button (`safe_label`), Escape or Close return focus to `opener`;
			// the action runs `act`, and a refusal it reports in the review
			// takes the focus when the question closes.
			void ask(std::string question, std::string explanation, std::string safe_label, std::string action_label,
			         ui::button_kind kind, const Wt::WWidget& opener, std::function<void(review&)> act)
			{
				m_confirm.ask(ui::confirmation{.question     = std::move(question),
				                               .explanation  = std::move(explanation),
				                               .safe_label   = std::move(safe_label),
				                               .action_label = std::move(action_label),
				                               .action_kind  = kind,
				                               .id           = "review-confirm",
				                               .must_type    = std::nullopt,
				                               .on_confirm   = [self = shared_from_this(), act](const std::string&)
				                               {
					                               act(*self);
					                               self->point_focus_after_refusal();
				                               },
				                               .on_cancel = {},
				                               .details   = {}},
				              opener);
			}

			// A refusal stays in the popup. When the row has been resolved by
			// someone else there is nothing left to do here but close, so
			// the actions go and the message says so; otherwise `retry` puts
			// back the step the person can try again from.
			template<class Retry>
			void refuse(const std::string& message, Retry retry)
			{
				m_refused = true;
				if(!still_belongs())
				{
					m_actions->clear();
					m_status.report(message + " Close this to return to the dashboard; it will leave the list.");
					return;
				}
				retry();
				m_status.report(message);
			}

			// A refusal known before anything was pressed: the popup opens
			// onto it with no actions, because every action would be refused
			// the same way. Closing re-reads, as after any refusal.
			void refuse_at_open(const std::string& message)
			{
				m_refused = true;
				m_actions->clear();
				m_status.report(still_belongs()
				                  ? message
				                  : message + " Close this to return to the dashboard; it will leave the list.");
			}

			template<class Fn>
			auto handler(Fn fn)
			{
				return [self = shared_from_this(), fn] { fn(*self); };
			}

			// The actor as the database has it now, re-read just before an
			// action writes, as every admin action does. True when the
			// action may go ahead; otherwise the refusal is said and every
			// action goes, since each would be refused the same way.
			// `what_did_not_happen` is the screen's own verb for the act.
			bool actor_may(const std::string& what_did_not_happen)
			{
				const auto refusal =
				  content_delete_refusal(m_ctx.users, m_ctx.session, m_ctx.on_signed_out, what_did_not_happen);
				if(refusal.empty())
				{
					return true;
				}
				refuse_at_open(refusal);
				return false;
			}

			ui::modal_dialog& m_dialog;
			ui::confirm_popup& m_confirm;
			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// these handlers fire long after the render that built the
			// dashboard has returned, and every member is a reference to a
			// session-scoped store or a plain value.
			render_context        m_ctx;
			status_region         m_status;
			Wt::WContainerWidget* m_actions{nullptr};

		private:
			void point_focus_after_refusal()
			{
				if(m_resolved || !m_confirm.is_open())
				{
					return;
				}
				if(auto* const summary = m_status.summary(); summary != nullptr && !summary->isHidden())
				{
					m_confirm.return_focus_to(*summary);
				}
			}

			review_done m_done;
			bool        m_resolved{false};
			bool        m_refused{false};
			std::string m_announcement;
		};

		// ── An image file no entry names ─────────────────────────────────

		class unlisted_review final: public review
		{
		public:
			unlisted_review(ui::modal_dialog& dialog, ui::confirm_popup& confirm, const render_context& ctx,
			                media::unlisted_file file, review_done done):
			  review{dialog, confirm, ctx, std::move(done)}, m_file{std::move(file)}
			{
				m_adoption = check_adoption(m_ctx, m_file.relative_path);
			}

		private:
			template<class Fn>
			auto handler(Fn fn)
			{
				return review::handler([fn](review& r) { fn(static_cast<unlisted_review&>(r)); });
			}

			void describe(Wt::WContainerWidget* content) override
			{
				if(m_file.is_image)
				{
					add_picture(content, unlisted_preview_url(m_file.relative_path));
				}
				auto* const facts = add_facts(content);
				add_fact(facts, "File", m_file.relative_path, "review-path");
				add_fact(facts, "Size", text::human_size(m_file.size));
				add_fact(facts, "Last changed", format_modified(m_file.modified, m_ctx.formats, attendance::team_zone().value_or(nullptr)));
				ui::add_paragraph(content,
				                  media::is_pending_path(m_file.relative_path)
				                    ? "Left over from an upload that did not finish. Nothing serves it, but it is "
				                      "still on the server."
				                    : "Reachable by anyone who knows its address until it is deleted or added to "
				                      "the image list.");
			}

			void show_choices() override
			{
				// Gone or listed since the dashboard drew the row, or a file
				// this screen cannot act on at all (the image list will not
				// parse, a link leading outside img/): every action would be
				// refused, so none is offered, and the refusal is not dressed
				// up as "can only be deleted".
				if(!m_adoption.refusal.empty() && !m_adoption.only_delete)
				{
					refuse_at_open(m_adoption.refusal);
					return;
				}
				show_choices_focusing(nullptr);
			}

			void show_choices_focusing(const char* focus_id)
			{
				m_actions->clear();
				// Only a file that is here, unlisted, and breaks the upload
				// rules "can only be deleted".
				if(m_adoption.only_delete)
				{
					ui::add_paragraph(m_actions,
					                  "This file cannot be added to the image list, so it can only be deleted. " +
					                    m_adoption.refusal)
					  ->setId("review-only-delete");
				}
				auto* const row    = add_button_row(m_actions);
				auto* const remove = ui::add_button(row, "Delete file", ui::button_kind::destructive, "review-delete");
				remove->clicked().connect(handler([remove](unlisted_review& r) { r.show_delete_confirmation(*remove); }));
				Wt::WPushButton* adopt = nullptr;
				if(m_adoption.refusal.empty())
				{
					adopt = ui::add_button(row, "Add to image list", ui::button_kind::primary, "review-adopt");
					adopt->clicked().connect(handler([](unlisted_review& r) { r.show_adopt_form(); }));
				}
				if(focus_id != nullptr)
				{
					(adopt != nullptr && std::string_view{focus_id} == "review-adopt" ? adopt : remove)->setFocus();
				}
			}

			void show_delete_confirmation(const Wt::WWidget& opener)
			{
				ask("Delete " + m_file.relative_path + " from the server?", "There is no undo.", "Cancel",
				    "Delete permanently", ui::button_kind::destructive, opener,
				    [](review& base)
				    {
					    auto& r = static_cast<unlisted_review&>(base);
					    if(!r.actor_may("deleted"))
					    {
						    return;
					    }
					    const auto error = delete_unlisted_file(r.m_ctx, r.m_file.relative_path);
					    if(!error.empty())
					    {
						    r.refuse(error, [&r] { r.show_choices_focusing("review-delete"); });
						    return;
					    }
					    r.succeed("Deleted " + r.m_file.relative_path + " from the server.");
				    });
			}

			void show_adopt_form()
			{
				m_actions->clear();
				auto* const form = m_actions->addNew<Wt::WContainerWidget>();
				form->setStyleClass("admin-form");
				ui::add_paragraph(form,
				                  "Its camera details (location, date, camera serial number) are removed and the file "
				                  "is rewritten without them, exactly as an upload's are.");
				// Every key something refers to that the image list lacks, so
				// the file can be added under the one a page is waiting for.
				m_chooser =
				  std::make_unique<key_chooser>(form, "review-adopt", current_missing_images(m_ctx), m_key);

				auto* const row  = add_button_row(form);
				auto* const next = ui::add_button(row, "Continue", ui::button_kind::primary, "review-adopt-continue");
				// Not plain "Cancel": the question this form leads to has a way
				// back of its own, and the two say what each gives up.
				auto* const back = ui::add_button(row, "Cancel adding", ui::button_kind::secondary, "review-cancel");
				next->clicked().connect(handler([next](unlisted_review& r) { r.continue_adopt(*next); }));
				back->clicked().connect(handler(
				  [](unlisted_review& r)
				  {
					  r.m_status.clear();
					  r.show_choices_focusing("review-adopt");
				  }));
				m_chooser->focus_target()->setFocus();
			}

			void continue_adopt(const Wt::WWidget& opener)
			{
				m_key = m_chooser->key();
				// The refusal adopt_unlisted_file would give, given here
				// against its field before a confirmation. No words are
				// asked: each place that shows the image describes it there.
				if(const auto refusal = check_adopt_fields(*m_chooser); !refusal.empty())
				{
					m_status.report(refusal);
					return;
				}
				m_status.clear();
				show_adopt_confirmation(opener);
			}

			// Over the form, which stays filled in underneath: "Back to the
			// details" goes back to it.
			void show_adopt_confirmation(const Wt::WWidget& opener)
			{
				ask("Add " + m_file.relative_path + " to the image list as \"" + m_key + "\"?",
				    "It is rewritten without its camera details.", "Back to the details", "Add to image list",
				    ui::button_kind::primary, opener,
				    [](review& base)
				    {
					    auto& r = static_cast<unlisted_review&>(base);
					    if(!r.actor_may("added"))
					    {
						    return;
					    }
					    std::vector<std::string> notes;
					    const auto error = adopt_unlisted_file(r.m_ctx, r.m_file.relative_path, r.m_key, &notes);
					    if(!error.empty())
					    {
						    r.refuse(error, [&r] { r.show_adopt_form(); });
						    return;
					    }
					    const auto removed = notes_sentence(notes);
					    r.succeed("Added " + r.m_file.relative_path + " to the image list as \"" + r.m_key + "\"." +
					              (removed.empty() ? "" : " " + removed));
				    });
			}

			bool still_belongs() const override { return is_still_unlisted(m_ctx, m_file.relative_path); }

			std::string resolved_elsewhere() const override
			{
				return m_file.relative_path + " was dealt with elsewhere, so it has left the list.";
			}

			media::unlisted_file m_file;
			adoption_check       m_adoption;
			std::unique_ptr<key_chooser> m_chooser;
			std::string          m_key;
		};

		// ── An image nothing uses ────────────────────────────────────────

		class unused_review final: public review
		{
		public:
			unused_review(ui::modal_dialog& dialog, ui::confirm_popup& confirm, const render_context& ctx,
			              asset_entry asset, review_done done):
			  review{dialog, confirm, ctx, std::move(done)}, m_asset{std::move(asset)}
			{
			}

		private:
			void describe(Wt::WContainerWidget* content) override
			{
				// Only an image /asset/ serves: an entry still naming
				// pending/ is an upload that could not be finished.
				if(!media::is_pending_path(m_asset.path))
				{
					add_picture(content, std::string{paths::media_prefix} + m_asset.path);
				}
				auto* const facts = add_facts(content);
				add_fact(facts, "Key", m_asset.key, "review-path");
				add_fact(facts, "File", m_asset.path);
				add_uses_fact(facts, m_ctx, m_asset.key);
				ui::add_paragraph(content,
				                  "No page, robot, sponsor, gallery entry, staff photo or alumni photo uses this image, "
				                  "but it is reachable by anyone who knows its address until it is removed.");
			}

			template<class Fn>
			auto handler(Fn fn)
			{
				return review::handler([fn](review& r) { fn(static_cast<unused_review&>(r)); });
			}

			void show_choices() override { show_choices_focusing(false); }

			void show_choices_focusing(bool focus)
			{
				m_actions->clear();
				auto* const row    = add_button_row(m_actions);
				auto* const remove = ui::add_button(row, "Remove image", ui::button_kind::destructive, "review-remove");
				remove->clicked().connect(handler([remove](unused_review& r) { r.show_remove_confirmation(*remove); }));
				if(focus)
				{
					remove->setFocus();
				}
			}

			void show_remove_confirmation(const Wt::WWidget& opener)
			{
				ask("Remove \"" + m_asset.key + "\" from the image list and delete its file?", "There is no undo.",
				    "Cancel", "Remove permanently", ui::button_kind::destructive, opener,
				    [](review& base)
				    {
					    auto& r = static_cast<unused_review&>(base);
					    if(!r.actor_may("removed"))
					    {
						    return;
					    }
					    const auto error = remove_unused_image(r.m_ctx, r.m_asset.key);
					    if(!error.empty())
					    {
						    r.refuse(error, [&r] { r.show_choices_focusing(true); });
						    return;
					    }
					    r.succeed("Removed \"" + r.m_asset.key + "\" from the image list and deleted its file.");
				    });
			}

			bool still_belongs() const override { return is_still_unused(m_ctx, m_asset.key); }

			std::string resolved_elsewhere() const override
			{
				return "\"" + m_asset.key + "\" was dealt with elsewhere, so it has left the list.";
			}

			asset_entry m_asset;
		};
	} // namespace

	void open_unlisted_review(ui::modal_dialog&           dialog,
	                          ui::confirm_popup&          confirm,
	                          const render_context&       ctx,
	                          const media::unlisted_file& file,
	                          review_done                 done)
	{
		std::make_shared<unlisted_review>(dialog, confirm, ctx, file, std::move(done))->start("Review an image file");
	}

	void open_unused_review(ui::modal_dialog&     dialog,
	                        ui::confirm_popup&    confirm,
	                        const render_context& ctx,
	                        const asset_entry&    asset,
	                        review_done           done)
	{
		std::make_shared<unused_review>(dialog, confirm, ctx, asset, std::move(done))->start("Review an unused image");
	}
} // namespace admin
