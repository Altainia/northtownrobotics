#include "draft_item_editor.hpp"

#include <Wt/WApplication.h>

#include <format>

#include "admin/draft_publish_steps.hpp"
#include "admin/revocation.hpp"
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
		status().live()->setId(kind + "-editor-live");

		m_body = body()->addNew<Wt::WContainerWidget>();
		m_body->setStyleClass("page-editor-form");
		// Only for a kind that shows an image: an event's editor has no
		// picker to open, so it carries no dialog for one.
		if constexpr(traits::has_image)
		{
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
		}
		auto* const dialog = body()->addNew<ui::modal_dialog>("editor-dialog", "Confirm");
		m_frame            = std::make_unique<draft_editor_frame>(m_body, kind + "-editor-form",
		                                                         frame_words{.kind_noun    = kind,
		                                                                     .this_heading = "This " + kind,
		                                                                     .delete_label = "Delete " + kind + "…",
		                                                                     .publish_id   = "publish-" + kind,
		                                                                     .this_id      = "this-" + kind},
		                                                         *dialog, ctx);
		m_frame->set_focus_target(m_title_text);
	}

	template<typename Entry>
	draft_item_editor<Entry>::~draft_item_editor() = default;

	template<typename Entry>
	draft_payload draft_item_editor<Entry>::payload_for(const Entry&                             state,
	                                                    std::vector<placement>                   placements,
	                                                    std::optional<std::vector<album_change>> album_changes)
	{
		draft_payload payload;
		payload.snapshot_json = to_json(state);
		payload.placements    = std::move(placements);
		payload.album_changes = album_changes.has_value()
		                          ? std::move(*album_changes)
		                          : (m_draft.has_value() ? m_draft->payload.album_changes : std::vector<album_change>{});
		return payload;
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::form_differs(const Entry& state, const std::vector<placement>& placements) const
	{
		return to_json(state) != to_json(m_saved) || placements != m_saved_placements;
	}

	template<typename Entry>
	void draft_item_editor<Entry>::load()
	{
		m_live             = traits::find(m_content, m_id);
		m_draft            = m_drafts.find(traits::kind, m_id);
		m_copy             = std::nullopt;
		m_copy_at          = std::nullopt;
		m_copy_unreadable  = false;
		m_draft_unreadable = false;
		m_placements       = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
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
		// them. What is saved is the draft's placements (none with no draft)
		// seeded the same way, so an untouched form, a draft saved before
		// every place carried words included, is no change: Publish keeps
		// the place's live words when the draft has none.
		m_saved_placements = with_live_words(
		  m_ctx, m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{},
		  item_image_places(m_saved));
		m_placements       = with_live_words(m_ctx, std::move(m_placements), item_image_places(m_base));

		// This person's unsaved copy, kept by an earlier Preview: the form
		// starts from it, dirty. One that does not read is passed over (and
		// still goes on the next successful write).
		auto copy = m_drafts.find_unsaved(m_session.user_id, traits::kind, m_id);
		if(!copy.has_value())
		{
			return;
		}
		m_copy_at  = copy->saved_at;
		auto typed = traits::parse(copy->payload.snapshot_json);
		if(!typed.has_value())
		{
			// The note says so and offers Discard them; the form is the
			// saved one.
			m_copy_unreadable = true;
			return;
		}
		m_base           = std::move(*typed);
		m_base.id        = m_live->id;
		m_base.published = m_live->published;
		m_placements     = with_live_words(m_ctx, copy->payload.placements, item_image_places(m_base));
		m_copy           = std::move(copy);
	}

	template<typename Entry>
	std::optional<int> draft_item_editor<Entry>::expected_version() const
	{
		if(m_copy.has_value())
		{
			return m_copy->base_version;
		}
		return m_draft.has_value() ? std::optional<int>{m_draft->version} : std::nullopt;
	}

	template<typename Entry>
	std::optional<long long> draft_item_editor<Entry>::copy_base_revision() const
	{
		if(m_copy.has_value())
		{
			return m_copy->base_revision;
		}
		if(m_draft.has_value())
		{
			return std::nullopt;
		}
		return m_revisions.latest_revision_id(traits::kind, m_id).value_or(0);
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::previewable(const Entry&)
	{
		return true;
	}

	template<typename Entry>
	bool draft_item_editor<Entry>::discard_loaded_copy()
	{
		// Never throws (draft_db): this follows a write that succeeded.
		return !m_copy_at.has_value() || m_drafts.discard_unsaved(m_session.user_id, traits::kind, m_id, *m_copy_at);
	}

	template<typename Entry>
	void draft_item_editor<Entry>::enableAjax()
	{
		admin_shell::enableAjax();
		if(m_copy.has_value())
		{
			m_frame->mark_restored();
		}
	}

	template<typename Entry>
	void draft_item_editor<Entry>::rebuilt(bool just_saved, bool just_published)
	{
		load();
		m_just_saved     = just_saved;
		m_just_published = just_published;
		build();
		// A form loaded from a copy is unsaved typing (build() marked it).
		if(!m_copy.has_value())
		{
			m_frame->mark_clean();
		}
	}

	template<typename Entry>
	std::optional<bool> draft_item_editor<Entry>::save_typing(const std::string& refused, const std::string& failed)
	{
		// The server cannot see the browser's dirty mark, so it compares the
		// form with what it loaded — which is also how a browser without
		// JavaScript, whose every button is enabled, gets the same.
		auto       state      = form_state();
		const auto placements = form_placements(state);
		if(!form_differs(state, placements))
		{
			return false;
		}
		if(!valid(state, refused))
		{
			return std::nullopt;
		}
		switch(write_draft(state, form_placements(state)))
		{
		case draft_save::stale:
			report_stale();
			return std::nullopt;
		case draft_save::failed:
			report(failed);
			return std::nullopt;
		case draft_save::saved:
			break;
		}
		rebuilt(true);
		return true;
	}

	template<typename Entry>
	album_write draft_item_editor<Entry>::write_typed(const std::function<void(std::vector<placement>&)>& edit,
	                                                  std::vector<album_change>                          changes)
	{
		auto state = form_state();
		// Save draft's own check and sentence: the write saves what is
		// typed, so it may save only what Save draft would. valid() has
		// reported (field errors, the summary); the popup repeats it.
		if(!valid(state, "The draft was not saved"))
		{
			return album_write{.refusal = status().summary()->text().toUTF8()};
		}
		auto placements = form_placements(state);
		edit(placements);
		return album_write{.saved = write_draft(state, std::move(placements), std::move(changes))};
	}

	template<typename Entry>
	void draft_item_editor<Entry>::build()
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
		const auto state = frame_now();
		m_frame->add_banner(m_body, state);
		m_frame->add_unsaved_note(m_body, state, [this] { discard_unsaved_now(); });
		// Without JavaScript a confirmation is part of the page, here at the
		// top, where a page load puts the reader.
		m_frame->add_confirm_host(m_body);
		build_fields(m_body);
		m_frame->add_bar(
		  m_body, state, [this] { save_draft(); }, [this] { start_publish(); },
		  [this](int version) { discard_draft(version); }, [this] { preview_now(); });
		const auto& name = traits::name(*m_live);
		m_frame->add_this_block(
		  m_body, state, [this] { unpublish_now(); }, [this] { remove_item(); },
		  "Take " + name + " off " + m_words.off_where + "? It stays here and can be published again.",
		  "Delete the " + noun() + " '" + name + "'? It leaves the site at once, with its draft.");
		if(m_copy.has_value())
		{
			m_frame->mark_restored();
		}
	}

	template<typename Entry>
	frame_state draft_item_editor<Entry>::frame_now() const
	{
		return frame_state{
		  .live             = m_live->published,
		  .draft            = m_draft,
		  .draft_unreadable = m_draft_unreadable,
		  // A History revert (or any other recorded change to the live item)
		  // since the draft was started.
		  .draft_older = m_draft.has_value() &&
		                 m_revisions.latest_revision_id(traits::kind, m_id).value_or(0) != m_draft->based_on_revision,
		  .just_saved     = m_just_saved,
		  .just_published = m_just_published,
		  .publisher      = publish_refusal(m_session, {}).empty(),
		  .may_delete     = true,
		  .preview_path   = std::format("{}/{}/preview", path_for(traits::list), m_id),
		  .unsaved_from          = m_copy_at,
		  .unsaved_unreadable    = m_copy_unreadable,
		  .unsaved_photo_removed = m_copy.has_value() && m_copy->photo_removed};
	}

	template<typename Entry>
	void draft_item_editor<Entry>::build_title()
	{
		ui::set_plain_text(m_title_text, traits::name(m_base));
		add_state_pill(m_title_pills, m_live->published);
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
			rebuilt(false);
			report(refusal);
			return false;
		}
		if(!m_live.has_value() || !traits::find(m_content, m_id).has_value())
		{
			report("This " + noun() + " no longer exists, so nothing was " + verb + ".");
			rebuilt(false);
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
			rebuilt(false);
			report(refusal);
			return false;
		}
		if(!m_live.has_value() || !traits::find(m_content, m_id).has_value())
		{
			report("This " + noun() + " no longer exists, so nothing was " + verb + ".");
			rebuilt(false);
			return false;
		}
		return true;
	}

	template<typename Entry>
	draft_save draft_item_editor<Entry>::write_draft(const Entry&                             state,
	                                                 std::vector<placement>                   placements,
	                                                 std::optional<std::vector<album_change>> album_changes)
	{
		const auto payload = payload_for(state, std::move(placements), std::move(album_changes));
		// Version-checked: a draft someone else saved since this editor
		// loaded it (or since the unsaved copy it loaded was made) is
		// refused rather than overwritten.
		const auto based_on = m_draft.has_value() ? m_draft->based_on_revision
		                                          : m_revisions.latest_revision_id(traits::kind, m_id).value_or(0);
		// A copy made with no draft is also checked against the live
		// revision it was made from: a publish since is not undone.
		const auto saved = m_drafts.save(traits::kind, m_id, payload, expected_version(), m_session.user_id, based_on,
		                                 m_copy.has_value() ? m_copy->base_revision : std::nullopt);
		// The typing is in the draft now: this person's copy has done its
		// job. A refused write keeps it.
		if(saved == draft_save::saved)
		{
			discard_loaded_copy();
		}
		return saved;
	}

	template<typename Entry>
	void draft_item_editor<Entry>::report_stale()
	{
		// The form is NOT rebuilt: the typing is the person's, and it is
		// still in front of them to copy.
		report(stale_draft_sentence(m_drafts.find(traits::kind, m_id).has_value(), m_copy.has_value(),
		                            !m_copy.has_value() || m_copy->base_version.has_value()));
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
		return item_draft_refusal(m_ctx, state, form_placements(state), draft_base());
	}

	template<typename Entry>
	void draft_item_editor<Entry>::save_draft()
	{
		if(!may_write_draft("saved"))
		{
			return;
		}
		auto state = form_state();
		if(!valid(state, "The draft was not saved"))
		{
			return;
		}
		switch(write_draft(state, form_placements(state)))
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

	template<typename Entry>
	void draft_item_editor<Entry>::discard_draft(int version)
	{
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(const auto refusal = draft_write_refusal(m_session, "discarded"); !refusal.empty())
		{
			rebuilt(false);
			report(refusal);
			return;
		}
		// Tray photos the draft used stay in the tray. Version-checked: a
		// save that landed while the question was open is not thrown away
		// unseen.
		if(!m_drafts.discard(traits::kind, m_id, version) && m_drafts.find(traits::kind, m_id).has_value())
		{
			rebuilt(false);
			report("Someone saved this draft again, so it was not discarded.");
			return;
		}
		rebuilt(false);
		announce("Discarded the draft. This is the live " + noun() + ".");
	}

	template<typename Entry>
	void draft_item_editor<Entry>::preview_now()
	{
		if(!may_write_draft("previewed"))
		{
			return;
		}
		const auto state      = form_state();
		const auto placements = form_placements(state);
		// Decided here, from what was posted, never from the browser's
		// mark: the same answer with JavaScript and without.
		if(!form_differs(state, placements))
		{
			// Typed back to what is saved: a loaded copy no longer holds
			// anything, and would otherwise bring the old typing back.
			if(m_copy.has_value())
			{
				discard_loaded_copy();
			}
			m_frame->leave_for(std::format("{}/{}/preview", path_for(traits::list), m_id));
			return;
		}
		// Only what the entry cannot hold is refused (previewable): a copy
		// may hold anything else typed. Saving it is checked. Its base is
		// the one it was loaded with, so a copy kept again is still compared
		// with the draft (or the live revision) it was made from.
		if(!previewable(state))
		{
			return;
		}
		if(!m_drafts.put_unsaved(m_session.user_id, traits::kind, m_id, payload_for(state, placements, std::nullopt),
		                         expected_version(), copy_base_revision()))
		{
			report("Your changes could not be kept for the preview. Try again in a moment.");
			return;
		}
		m_frame->leave_for(unsaved_preview_path(traits::kind, m_id));
	}

	template<typename Entry>
	void draft_item_editor<Entry>::discard_unsaved_now()
	{
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		if(!discard_loaded_copy())
		{
			report("Your unsaved changes could not be discarded. Try again in a moment.");
			return;
		}
		rebuilt(false);
		// Another tab of this person's stored newer changes since this one
		// loaded: those are kept, and the form now shows them.
		if(m_copy_at.has_value())
		{
			announce(std::string{newer_unsaved_words});
			return;
		}
		announce(m_draft.has_value() ? "Discarded your unsaved changes. This is the draft."
		                             : "Discarded your unsaved changes. This is the live " + noun() + ".");
	}

	template<typename Entry>
	void draft_item_editor<Entry>::start_publish()
	{
		if(!may_publish("published"))
		{
			return;
		}
		// Save & publish: what is typed goes into the draft first.
		if(!save_typing("Nothing was published",
		                "The draft could not be saved, so nothing was published. Try again in a moment.")
		      .has_value())
		{
			return;
		}
		if(!m_draft.has_value() && m_live->published)
		{
			report("There is nothing new to publish.");
			return;
		}
		if(m_draft_unreadable)
		{
			report("The saved draft could not be read, so it cannot be published. Save draft replaces it with what "
			       "this form shows.");
			return;
		}

		const auto preview = m_words.describe(m_ctx, m_id);
		// What the question describes is what may be published: a draft
		// saved before the press, where there was none, is refused.
		const auto version = std::optional<int>{m_draft.has_value() ? m_draft->version : expect_no_draft};
		m_frame->ask({.title         = "Publish " + noun(),
		              .question      = m_live->published ? m_words.publish_live : m_words.publish_new,
		              .confirm_label = "Publish",
		              .confirm_id    = "publish-confirm",
		              .action        = [this, version] { publish_now(version); },
		              .confirm_kind  = ui::button_kind::primary,
		              .details       = [preview](Wt::WContainerWidget* host) { add_publish_details(host, preview); }});
	}

	template<typename Entry>
	void draft_item_editor<Entry>::publish_now(std::optional<int> draft_version)
	{
		if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		const auto result = m_words.publish(m_ctx, m_id, {}, draft_version);
		switch(result.outcome)
		{
		case publish_outcome::published:
		case publish_outcome::albums_failed:
			// Published: this person's copy, if any, held nothing the draft
			// did not (a differing one was saved into it first, or refused).
			discard_loaded_copy();
			rebuilt(false, result.outcome == publish_outcome::published);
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
				// The actor lost publish rights: the screen loses its publish
				// controls with the refusal.
				rebuilt(false);
			}
			report(result.message);
			return;
		case publish_outcome::media_failed:
		case publish_outcome::content_failed:
			report(result.message);
			return;
		}
	}

	template<typename Entry>
	void draft_item_editor<Entry>::unpublish_now()
	{
		if(!may_publish("unpublished"))
		{
			return;
		}
		// What is typed goes into the draft first, as Save & publish does:
		// the rebuild that shows the item off the site would otherwise drop
		// it. Typing Save draft would refuse stops the Unpublish, with the
		// typing kept and the reason said.
		const auto saved = save_typing(
		  "Nothing was unpublished", "The draft could not be saved, so nothing was unpublished. Try again in a moment.");
		if(!saved.has_value())
		{
			return;
		}
		const auto lead = *saved ? std::string{"Saved your changes to the draft. "} : std::string{};
		if(!m_words.unpublish(m_ctx, m_id))
		{
			rebuilt(*saved);
			report(lead + "The " + noun() +
			       " could not be taken off the site. It may be off it already; this shows it as it is now.");
			return;
		}
		rebuilt(*saved);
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
			rebuilt(false);
			report(refusal);
			return;
		}

		const auto current = traits::find(m_content, m_id);
		if(!current.has_value())
		{
			report("This " + noun() + " no longer exists.");
			rebuilt(false);
			return;
		}

		// The last chance to record what it was.
		const auto summary = "Deleted the " + noun() + " '" + traits::name(*current) + "'";

		traits::erase(m_content, m_id);
		m_revisions.record(traits::kind, m_id, to_json(*current), m_session.user_id, summary);
		// Its draft goes with it: nothing could ever publish it. So does
		// everyone's unsaved copy of it, which nobody could save or publish
		// either, and which would otherwise keep its images in use.
		m_drafts.discard(traits::kind, m_id);
		m_drafts.discard_unsaved_for_item(traits::kind, m_id);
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
		rebuilt(false);
		report(left.empty() ? summary + "." : summary + ". " + left);
	}

	template class draft_item_editor<robot_entry>;
	template class draft_item_editor<sponsor_entry>;
	template class draft_item_editor<event_entry>;
} // namespace admin
