#include "draft_item_editor.hpp"

#include <Wt/WApplication.h>

#include <format>

#include "admin/draft_publish_steps.hpp"
#include "admin/review_flow.hpp"
#include "admin/revocation.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	template<typename Entry>
	draft_item_editor<Entry>::draft_item_editor(long long id, const render_context& ctx, item_editor_words words):
	  admin_shell{traits::list, words.shell_title, access_of(ctx.session)},
	  m_content{ctx.content},
	  m_revisions{ctx.revisions},
	  m_drafts{ctx.drafts},
	  m_users{ctx.users},
	  m_on_signed_out{ctx.on_signed_out},
	  m_session{ctx.session},
	  m_id{id},
	  m_words{std::move(words)},
	  m_ctx{ctx}
	{
		const auto kind = noun();
		// The <h1> is the shell's and says only "Edit <noun>"; this says
		// which one, with its Live / Not on site pill. build() fills both
		// (page_editor_screen's constructor says why not here).
		auto* const title_row = body()->addNew<Wt::WContainerWidget>();
		title_row->setStyleClass("editor-title-row");
		m_title_text = title_row->addNew<Wt::WText>();
		m_title_text->setHtmlTagName("h2");
		m_title_text->setInline(false);
		m_title_text->setStyleClass("admin-entity-title");
		m_title_text->setId(kind + "-editor-title");
		m_title_pills = title_row->addNew<Wt::WContainerWidget>();
		m_title_pills->setStyleClass("editor-title-pills");

		// Both outside m_body, which build() clears: a message about what
		// just happened must survive the rebuild it triggered.
		attach_status(kind + "-editor-summary");

		m_body = body()->addNew<working_form>();
		m_body->setStyleClass("page-editor-form");
		// Only for a kind that shows an image: an event's editor has no
		// picker to open, so it carries no dialog for one.
		if constexpr(traits::has_image)
		{
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
		}
		auto* const dialog = body()->addNew<ui::modal_dialog>("editor-dialog", "Confirm");
		m_frame            = std::make_unique<draft_editor_frame>(
      m_body, kind + "-editor-form",
      frame_words{.kind_noun    = kind,
		                         .this_heading = "This " + kind,
		                         .delete_label = "Delete " + kind + "…",
		                         .publish_id   = "publish-" + kind,
		                         .this_id      = "this-" + kind},
      *dialog, ctx,
      working_hooks{.owner     = ctx.session.user_id,
		                           .kind      = traits::kind,
		                           .id        = id,
		                           .may_store = [this](const std::string& verb) { return may_write_draft(verb); },
		                           .payload   = [this] { return payload_now(); },
		                           .rebuilt   = [this] { rebuilt(); },
		                           .report    = [this](const std::string& message) { report(message); },
		                           .alert     = [this](const std::string& message) { status().alert(message); },
		                           .withdraw  = [this](const std::string& message) { status().withdraw(message); }});
		m_frame->set_focus_target(m_title_text);
		// Send back…'s question, like the confirmation popup outside m_body.
		m_frame->set_send_back_popup(*body()->addNew<ui::confirm_popup>("send-back-dialog"));
	}

	template<typename Entry>
	draft_item_editor<Entry>::~draft_item_editor() = default;

	template<typename Entry>
	draft_payload draft_item_editor<Entry>::payload_for(const Entry& state, std::vector<placement> placements,
	                                                    std::optional<std::vector<album_state>> album_states)
	{
		draft_payload payload;
		payload.snapshot_json = to_draft_json(state);
		payload.placements    = std::move(placements);
		payload.album_states  = album_states.has_value() ? std::move(*album_states) : m_album_states;
		return payload;
	}

	template<typename Entry>
	std::map<std::string, std::string> draft_item_editor<Entry>::raw_fields_now() const
	{
		return {};
	}

	template<typename Entry>
	void draft_item_editor<Entry>::restore_raw_fields(const std::map<std::string, std::string>&)
	{
	}

	template<typename Entry>
	draft_payload draft_item_editor<Entry>::payload_now()
	{
		const auto state   = form_state();
		auto       payload = payload_for(state, form_placements(state), m_album_states);
		payload.raw_fields = raw_fields_now();
		return payload;
	}

	template<typename Entry>
	void draft_item_editor<Entry>::read_saved()
	{
		m_live             = traits::find(m_content, m_id);
		m_draft            = m_drafts.find(traits::kind, m_id);
		m_copy             = std::nullopt;
		m_copy_found       = std::nullopt;
		m_typed            = std::nullopt;
		m_copy_at          = std::nullopt;
		m_copy_unreadable  = false;
		m_draft_unreadable = false;
		m_album_states     = m_draft.has_value() ? m_draft->payload.album_states : std::vector<album_state>{};
		if(!m_live.has_value())
		{
			return;
		}
		std::optional<Entry> parsed;
		if(m_draft.has_value())
		{
			parsed             = traits::parse(m_draft->payload.snapshot_json);
			m_draft_unreadable = !parsed.has_value();
		}
		m_saved = parsed.value_or(*m_live);
		// The live row's identity and state, whatever the draft says:
		// neither is the draft's to change.
		m_saved.id        = m_live->id;
		m_saved.published = m_live->published;
		m_base            = m_saved;
		// The image's place starts from its own live words when the draft
		// holds none for the image (alt text per use), and the fields show
		// them, so an untouched form, a draft saved before every place
		// carried words included, is no change: Publish keeps the place's
		// live words when the draft has none.
		m_saved_placements =
		  with_live_words(m_ctx, m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{},
		                  item_image_places(m_saved));
		m_placements = m_saved_placements;

		// This person's working copy: the form starts from it. One that
		// does not read is passed over (the note says so, and the next store
		// replaces it).
		m_copy_found = m_drafts.find_unsaved(m_session.user_id, traits::kind, m_id);
		if(!m_copy_found.has_value())
		{
			return;
		}
		m_copy_at  = m_copy_found->saved_at;
		auto typed = traits::parse(m_copy_found->payload.snapshot_json);
		if(!typed.has_value())
		{
			m_copy_unreadable = true;
			return;
		}
		typed->id        = m_live->id;
		typed->published = m_live->published;
		m_typed          = std::move(typed);
		m_copy           = m_copy_found;
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::previewable(const Entry&, const std::string&)
	{
		return true;
	}

	template<typename Entry>
	void draft_item_editor<Entry>::rebuilt()
	{
		read_saved();
		build();
		// What the form shows is what is stored: nothing typed is waiting.
		m_frame->mark_clean();
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::stored_first(const std::string& verb)
	{
		// The press has re-checked already; the store's own re-check says
		// the same verb if it refuses after all.
		const auto outcome = m_frame->store_now(std::nullopt, false, verb);
		return outcome.has_value() && *outcome != store_outcome::failed && *outcome != store_outcome::other_tab;
	}

	template<typename Entry>
	std::optional<bool> draft_item_editor<Entry>::submit_typing(const std::string& refused,
	                                                            const std::string& failed, bool record)
	{
		if(!m_frame->has_copy())
		{
			return false;
		}
		const auto state = submittable(refused);
		if(!state.has_value())
		{
			return std::nullopt;
		}
		// The draft never holds raw fields: the payload is the entry's.
		const auto payload  = payload_for(*state, form_placements(*state), m_album_states);
		const auto based_on = m_draft.has_value() ? m_draft->based_on_revision
		                                          : m_revisions.latest_revision_id(traits::kind, m_id).value_or(0);
		// Version-checked against the draft this editor loaded: two Submit
		// presses racing, the second refused rather than overwriting.
		// The tray photo the checks accepted is looked for again under the
		// save's lock: a coach's Delete since is refused on the image field.
		// Submit for review keeps what was submitted and what it was
		// compared with, in the save's own transaction.
		const auto submission = record ? submission_for(m_ctx, traits::kind, m_id, payload) : std::nullopt;
		switch(m_drafts.save(traits::kind, m_id, payload,
		                     m_draft.has_value() ? std::optional<int>{m_draft->version} : std::nullopt,
		                     m_session.user_id, based_on, m_checked_tray_keys, submission))
		{
		case draft_save::stale:
			report(stale_copy_sentence(noun()));
			return std::nullopt;
		case draft_save::photo_gone:
		{
			const draft_refusal gone{.sentence     = std::string{photo_left_tray},
			                         .stands_alone = true,
			                         .marks        = {draft_field_mark{.field        = draft_field::image,
			                                                           .message      = std::string{photo_left_tray},
			                                                           .sentence     = std::string{photo_left_tray},
			                                                           .stands_alone = true}}};
			mark_image(*state, gone.marks.front());
			report(gone.led(refused));
			return std::nullopt;
		}
		case draft_save::failed:
			report(failed);
			return std::nullopt;
		case draft_save::saved:
			break;
		}
		// The typing is in the draft now: the copy has done its job.
		m_frame->end_copy();
		rebuilt();
		return true;
	}

	template<typename Entry>
	std::optional<Entry> draft_item_editor<Entry>::submittable(const std::string& refused)
	{
		if(const auto stale = m_frame->stale_sentence(); stale.has_value())
		{
			report(*stale);
			return std::nullopt;
		}
		auto state = form_state();
		// What the entry cannot hold first, naming the field, then Submit's
		// own checks (which complete what they pass: a sponsor's bare
		// domain).
		if(!previewable(state, refused) || !valid(state, refused))
		{
			return std::nullopt;
		}
		return state;
	}

	template<typename Entry>
	album_write draft_item_editor<Entry>::write_typed(std::vector<album_state> states)
	{
		// A store like any other (working-copy spec): it runs no Submit
		// checks, which Submit and Publish ask.
		const auto state   = form_state();
		auto       payload = payload_for(state, form_placements(state), std::move(states));
		payload.raw_fields = raw_fields_now();
		const auto outcome = m_frame->store_now(std::move(payload));
		if(!outcome.has_value())
		{
			// Refused and said (or signed out): the popup repeats it.
			return album_write{.refusal = status().summary()->text().toUTF8()};
		}
		if(*outcome == store_outcome::failed)
		{
			return album_write{.saved = draft_save::failed, .refusal = std::string{working_failed_words}};
		}
		if(*outcome == store_outcome::other_tab)
		{
			return album_write{.saved = draft_save::stale, .refusal = std::string{other_tab_words}};
		}
		return album_write{.saved = draft_save::saved};
	}

	template<typename Entry>
	void draft_item_editor<Entry>::build()
	{
		if(!m_live.has_value())
		{
			build_form();
			return;
		}
		// What is saved first: its payload is the copy's base.
		m_base         = m_saved;
		m_placements   = m_saved_placements;
		m_album_states = m_draft.has_value() ? m_draft->payload.album_states : std::vector<album_state>{};
		build_form();
		auto base = payload_now();
		if(m_copy.has_value() && m_typed.has_value())
		{
			m_base         = *m_typed;
			m_placements   = with_live_words(m_ctx, m_copy->payload.placements, item_image_places(m_base));
			m_album_states = m_copy->payload.album_states;
			build_form();
			restore_raw_fields(m_copy->payload.raw_fields);
		}
		m_frame->loaded(std::move(base), m_copy_found);
	}

	template<typename Entry>
	void draft_item_editor<Entry>::build_form()
	{
		m_body->clear();
		reset_fields();
		m_title_pills->clear();

		if(!m_live.has_value())
		{
			// Deleted underneath this editor, by another coach or by this one
			// in another tab. Saying so beats a form whose every write
			// silently fails.
			ui::set_plain_text(m_title_text, "");
			ui::add_paragraph(m_body, "This " + noun() + " no longer exists.");
			return;
		}

		build_title();
		if(fields_only())
		{
			build_fields(m_body);
			return;
		}
		const auto state = frame_now();
		m_frame->add_banner(m_body, state);
		m_frame->add_unsaved_note(m_body, state);
		// Without JavaScript a confirmation is part of the page, here at the
		// top, where a page load puts the reader.
		m_frame->add_confirm_host(m_body);
		build_fields(m_body);
		m_frame->add_bar(
		  m_body, state, [this] { save_draft(); }, [this] { start_publish(); },
		  [this](int version) { discard_draft(version); }, [this] { preview_now(); },
		  [this] { discard_unsaved_now(); }, [this](const send_back_press& press) { send_back_now(press); });
		const auto& name = traits::name(*m_live);
		m_frame->add_this_block(
		  m_body, state, [this] { unpublish_now(); }, [this] { remove_item(); },
		  "Take " + name + " off " + m_words.off_where + "? It stays here and can be published again.",
		  "Delete the " + noun() + " '" + name + "'? It leaves the site at once, with its draft.");
	}

	template<typename Entry>
	frame_state draft_item_editor<Entry>::frame_now() const
	{
		const auto review = review_state_of(m_ctx, traits::kind, m_id, m_draft.has_value());
		return frame_state{.live             = m_live->published,
		                   .draft            = m_draft,
		                   .draft_unreadable = m_draft_unreadable,
		                   // A History revert (or any other recorded change to the live item)
		                   // since the draft was started.
		                   .draft_older =
		                     m_draft.has_value() && m_revisions.latest_revision_id(traits::kind, m_id).value_or(0) !=
		                                              m_draft->based_on_revision,
		                   .publisher    = publish_refusal(m_session, {}).empty(),
		                   .may_delete   = true,
		                   .preview_path = std::format("{}/{}/preview", path_for(traits::list), m_id),
		                   .changes_path = changes_path(traits::kind, std::to_string(m_id), {.of = changes_of::draft}),
		                   .unsaved_from = m_copy_at,
		                   .unsaved_unreadable    = m_copy_unreadable,
		                   .unsaved_photo_removed = m_copy.has_value() && m_copy->photo_removed,
		                   .has_copy              = m_copy_found.has_value(),
		                   .send_back_to          = review.send_back_to,
		                   .cannot_send_back_to   = review.cannot_send_back_to,
		                   .sent_back_by          = review.sent_back_by,
		                   .review_task_id        = review.task_id};
	}

	template<typename Entry>
	void draft_item_editor<Entry>::build_title()
	{
		ui::set_plain_text(m_title_text, traits::name(m_typed.value_or(m_saved)));
		add_state_pill(m_title_pills, m_live->published, noun() + "-state-text");
		if(m_draft.has_value())
		{
			add_pill(m_title_pills, "Draft", "draft");
		}
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::may_write_draft(const std::string& verb)
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		// Still signed in is not still permitted: a grant revoked since the
		// render leaves the account present and the write refused.
		if(const auto refusal = draft_write_refusal(m_session, verb); !refusal.empty())
		{
			rebuilt();
			report(refusal);
			return false;
		}
		if(!m_live.has_value() || !traits::find(m_content, m_id).has_value())
		{
			report("This " + noun() + " no longer exists, so nothing was " + verb + ".");
			rebuilt();
			return false;
		}
		return true;
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::may_publish(const std::string& verb)
	{
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return false;
		}
		if(const auto refusal = publish_refusal(m_session, verb); !refusal.empty())
		{
			rebuilt();
			report(refusal);
			return false;
		}
		if(!m_live.has_value() || !traits::find(m_content, m_id).has_value())
		{
			report("This " + noun() + " no longer exists, so nothing was " + verb + ".");
			rebuilt();
			return false;
		}
		return true;
	}

	template<typename Entry>
	item_draft_base<Entry> draft_item_editor<Entry>::draft_base() const
	{
		item_draft_base<Entry> base{.live = *m_live};
		if(m_draft.has_value() && !m_draft_unreadable)
		{
			base.draft_image_key = traits::image_key(m_saved);
		}
		return base;
	}

	template<typename Entry>
	draft_refusal draft_item_editor<Entry>::draft_check(const Entry& state) const
	{
		auto refusal        = item_draft_refusal(m_ctx, state, form_placements(state), draft_base());
		m_checked_tray_keys = refusal.tray_keys;
		return refusal;
	}

	template<typename Entry>
	void draft_item_editor<Entry>::mark_image(const Entry&, const draft_field_mark&)
	{
	}

	template<typename Entry>
	void draft_item_editor<Entry>::save_draft()
	{
		if(!may_write_draft("submitted") || !stored_first("submitted"))
		{
			return;
		}
		const auto submitted = submit_typing("The draft was not saved",
		                                     "Your changes could not be submitted. Try again in a moment.", true);
		if(!submitted.has_value())
		{
			return;
		}
		if(!*submitted)
		{
			report("There are no changes to submit.");
			return;
		}
		// The review task follows the draft; a failure there is said and the
		// submit stands.
		const auto note = admin::after_submit(m_ctx, traits::kind, m_id, m_session.user_id);
		announce("Submitted for review.", note.value_or(std::string{}));
	}

	template<typename Entry>
	void draft_item_editor<Entry>::send_back_now(const send_back_press& press)
	{
		if(!may_publish("sent back") || !stored_first("sent back"))
		{
			return;
		}
		const auto refusal = admin::send_back(m_ctx, traits::kind, m_id, press.note, press.draft_version);
		if(refusal.has_value())
		{
			// Empty: the sign-in ended, and the tab is already retired.
			if(!refusal->empty())
			{
				rebuilt();
				report(*refusal);
			}
			return;
		}
		rebuilt();
		announce("Sent back to " + press.author + ".");
	}

	template<typename Entry>
	void draft_item_editor<Entry>::discard_draft(int version)
	{
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(const auto refusal = draft_write_refusal(m_session, "discarded"); !refusal.empty())
		{
			rebuilt();
			report(refusal);
			return;
		}
		// Tray photos the draft used stay in the tray. Version-checked: a
		// save that landed while the question was open is not thrown away
		// unseen.
		if(!m_drafts.discard(traits::kind, m_id, version) && m_drafts.find(traits::kind, m_id).has_value())
		{
			rebuilt();
			report("Someone saved this draft again, so it was not discarded.");
			return;
		}
		// Its review is over: the task archived, said there.
		admin::close(m_ctx, traits::kind, m_id, review_reason_discarded, m_session.user_id);
		// This person's changes were over the draft just discarded: they go
		// with it, rather than staying as a copy nothing could submit.
		m_frame->end_copy();
		rebuilt();
		announce("Discarded the draft. This is the live " + noun() + ".");
	}

	template<typename Entry>
	void draft_item_editor<Entry>::preview_now()
	{
		if(!may_write_draft("previewed") || !stored_first("previewed"))
		{
			return;
		}
		// Only what the entry cannot hold is refused (previewable): a copy
		// may hold anything else typed.
		if(!previewable(form_state()))
		{
			return;
		}
		// The preview shows this person's copy, else the draft, else live.
		m_frame->leave_for(std::format("{}/{}/preview", path_for(traits::list), m_id));
	}

	template<typename Entry>
	void draft_item_editor<Entry>::discard_unsaved_now()
	{
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(const auto refusal = m_frame->discard_refusal(); refusal.has_value())
		{
			report(*refusal);
			return;
		}
		if(!m_frame->end_copy() && m_drafts.find_unsaved(m_session.user_id, traits::kind, m_id).has_value())
		{
			report("Your changes could not be discarded. Try again in a moment.");
			return;
		}
		rebuilt();
		announce(m_draft.has_value() ? "Discarded your changes. This is the draft."
		                             : "Discarded your changes. This is the live " + noun() + ".");
	}

	template<typename Entry>
	void draft_item_editor<Entry>::start_publish()
	{
		if(!may_publish("published") || !stored_first("published"))
		{
			return;
		}
		// This person's copy is what the question describes, and the
		// confirm submits it, then publishes: asked about here, it is
		// checked as Submit checks it, but handed over only on Publish, so a
		// cancelled question leaves it private and the draft untouched.
		const bool           with_copy = m_frame->has_copy();
		std::optional<Entry> checked;
		if(with_copy)
		{
			checked = submittable("Nothing was published");
			if(!checked.has_value())
			{
				return;
			}
		}
		if(!with_copy && !m_draft.has_value() && m_live->published)
		{
			report("There is nothing new to publish.");
			return;
		}
		// A copy replaces an unreadable draft when it is submitted.
		if(!with_copy && m_draft_unreadable)
		{
			report("The saved draft could not be read, so it cannot be published. Submit for review replaces it with "
			       "what this form shows.");
			return;
		}

		std::optional<draft_payload> pending;
		if(checked.has_value())
		{
			pending = payload_for(*checked, form_placements(*checked), m_album_states);
		}
		const auto preview = m_words.describe(m_ctx, m_id, pending.has_value() ? &*pending : nullptr);
		// What the question describes is what may be published: a draft
		// saved before the press, where there was none, is refused.
		const auto version = std::optional<int>{m_draft.has_value() ? m_draft->version : expect_no_draft};
		m_frame->ask({.title         = "Publish " + noun(),
		              .question      = m_live->published ? m_words.publish_live : m_words.publish_new,
		              .confirm_label = "Publish",
		              .confirm_id    = "publish-confirm",
		              .action        = [this, version] { publish_now(version); },
		              .confirm_kind  = ui::button_kind::primary,
		              .details       = [preview, changes = changes_path(traits::kind, std::to_string(m_id), {})](
                               Wt::WContainerWidget* host) { add_publish_details(host, preview, changes); }});
	}

	template<typename Entry>
	void draft_item_editor<Entry>::publish_now(std::optional<int> draft_version)
	{
		if(!may_publish("published") || !stored_first("published"))
		{
			return;
		}
		// The copy goes into the draft now, version-checked against the
		// draft the question described (submit_typing's save compares with
		// the draft this editor loaded, which is that one): Submit's
		// refusals, a stale copy or a draft saved since are said as at the
		// press, and nothing is published.
		const auto submitted = submit_typing("Nothing was published", "Your changes could not be submitted, so "
		                                                              "nothing was published. Try again in a moment.");
		if(!submitted.has_value())
		{
			return;
		}
		const auto expected = *submitted && m_draft.has_value() ? std::optional<int>{m_draft->version} : draft_version;
		const auto result   = m_words.publish(m_ctx, m_id, {}, expected);
		// Handed over, then not published: the person's changes are in the
		// draft now, which the form shows.
		const auto lead = *submitted ? std::string{"Your changes were submitted for review. "} : std::string{};
		switch(result.outcome)
		{
		case publish_outcome::published:
		case publish_outcome::albums_failed:
		case publish_outcome::places_failed:
			// Published: any copy begun since (another tab's typing over the
			// draft just published) is over a draft that is gone now.
			m_frame->end_copy();
			rebuilt();
			if(result.outcome == publish_outcome::published)
			{
				// What must still be acted on stays in place; the rest is a toast.
				announce(result.note.empty() ? result.message
				                             : result.message.substr(0, result.message.size() - result.note.size() - 1),
				         result.note);
			}
			else
			{
				report(result.message);
			}
			return;
		case publish_outcome::refused:
			if(!publish_refusal(m_session, {}).empty())
			{
				// The actor lost publish rights: the screen loses its publish
				// controls with the refusal.
				rebuilt();
			}
			report(lead + result.message);
			return;
		case publish_outcome::media_failed:
		case publish_outcome::content_failed:
			report(lead + result.message);
			return;
		}
	}

	template<typename Entry>
	void draft_item_editor<Entry>::unpublish_now()
	{
		if(!may_publish("unpublished") || !stored_first("unpublished"))
		{
			return;
		}
		// This person's copy goes into the draft first, as Publish does: an
		// Unpublish moves the item on, which would leave the copy stale.
		// Typing Submit would refuse stops the Unpublish, with the typing
		// kept and the reason said.
		const auto saved = submit_typing("Nothing was unpublished",
		                                 "Your changes could not be submitted, so nothing was unpublished. Try again "
		                                 "in a moment.");
		if(!saved.has_value())
		{
			return;
		}
		const auto lead = *saved ? std::string{"Saved your changes to the draft. "} : std::string{};
		if(!m_words.unpublish(m_ctx, m_id))
		{
			rebuilt();
			report(lead + "The " + noun() +
			       " could not be taken off the site. It may be off it already; this shows it as it is now.");
			return;
		}
		rebuilt();
		announce(lead + m_words.unpublished);
	}

	template<typename Entry>
	void draft_item_editor<Entry>::remove_item()
	{
		// The actor's ROW, re-read here and nowhere earlier: the only way
		// back is the revision this handler is about to record, so the
		// authority it runs on must come from the database. A drafter never
		// deletes.
		if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
		{
			rebuilt();
			report(refusal);
			return;
		}

		const auto current = traits::find(m_content, m_id);
		if(!current.has_value())
		{
			report("This " + noun() + " no longer exists.");
			rebuilt();
			return;
		}

		// The last chance to record what it was.
		const auto summary = "Deleted the " + noun() + " '" + traits::name(*current) + "'";

		traits::erase(m_content, m_id);
		m_revisions.record(traits::kind, m_id, to_json(*current), m_session.user_id, summary);
		// Its draft goes with it: nothing could ever publish it. So does
		// everyone's working copy of it, which nobody could save or publish
		// either, and which would otherwise keep its images in use.
		m_drafts.discard(traits::kind, m_id);
		m_drafts.discard_unsaved_for_item(traits::kind, m_id);
		// Its submissions and sent-back mark too: a record of an item that
		// is gone. A failure is logged there and never undoes the delete.
		m_drafts.forget_item(traits::kind, m_id);
		// Its review task is archived: nothing is left to review.
		admin::close(m_ctx, traits::kind, m_id, review_reason_deleted, m_session.user_id);
		// Its image's place goes with it, words and all (alt text per use),
		// once the row is gone: a removal that fails leaves a stale place
		// nothing draws, and is said here rather than on the list.
		std::string left;
		if constexpr(traits::has_image)
		{
			// Only an item showing an image holds a place.
			if(!traits::image_key(*current).empty())
			{
				left = remove_places(m_ctx, {media::place_key{.kind = traits::place_kind, .id = m_id}});
			}
		}

		if(auto* const app = Wt::WApplication::instance(); app != nullptr && left.empty())
		{
			m_frame->mark_clean();
			app->setInternalPath(std::string{path_for(traits::list)}, true);
			return;
		}
		rebuilt();
		report(left.empty() ? summary + "." : summary + ". " + left);
	}

	template class draft_item_editor<robot_entry>;
	template class draft_item_editor<sponsor_entry>;
	template class draft_item_editor<event_entry>;
} // namespace admin
