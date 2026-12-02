#pragma once

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/draft_payload.hpp"
#include "admin/draft_publish.hpp"
#include "admin/entity_snapshot.hpp"
#include "media/manifest_document.hpp"
#include "media/tray_db.hpp"
#include "widgets/render_context.hpp"

// The publish sequence every kind of draft goes through (drafts spec §3, Part
// B's "one sequence, never a second copy"): the media step, History, the
// kind's own content step, the album step, then the draft deleted. A kind
// supplies only what is its own — reading its row and draft, its field
// refusals, the image keys its content shows, its History entry, its content
// write and its words — through publish_kind_ops, and run_publish does the
// rest in the one order.
namespace admin
{
	// True when the image list holds `key`.
	bool image_list_holds(const media::manifest_document& doc, const std::string& key);

	// A tray photo the media step lists, with the alt text and credit the
	// draft wrote for it.
	struct tray_listing
	{
		media::tray_photo photo;
		std::string       alt_text;
		std::string       credit;
	};

	// A listed image whose alt text the media step changes.
	struct alt_rewrite
	{
		std::string key;
		std::string alt_text;
	};

	// Step 1's work, worked out before anything is written.
	struct media_plan
	{
		std::vector<tray_listing> tray;
		std::vector<alt_rewrite>  rewrites;
		// Non-empty: nothing may be published.
		std::string refusal;
	};

	// The media step's plan for a draft. `used_keys` is every image key the
	// kind's content shows once live (a page its sections' images, a robot its
	// hero, a sponsor its logo, an event nothing); the photos the payload's
	// album changes add are counted here, and the placements are read from the
	// payload. A placement whose key is in neither puts nothing on the site.
	media_plan plan_media(const render_context&           ctx,
	                      const draft_payload&            payload,
	                      const std::set<std::string>&    used_keys,
	                      const media::manifest_document& doc);

	// Alt-text rewrites in one save. `previous` receives what each key said
	// before, for the undo. "" on success, else the sentence to show.
	std::string rewrite_alt_texts(const render_context&           ctx,
	                              const std::vector<alt_rewrite>& rewrites,
	                              std::vector<alt_rewrite>*       previous);

	// Step 3: every album change in one save. "" on success, else a clause
	// ("the image list refused the change") for the caller's sentence.
	std::string apply_album_changes(const render_context& ctx, const draft_payload& payload);

	// Step 1 applied: the plan's tray photos listed, then its alt texts
	// rewritten. undo() puts both back (the alt texts first, then each photo
	// back in the tray, last listed first); commit() removes the listed
	// photos' tray rows, once the content naming them is live.
	class media_step
	{
	public:
		// nullopt with `why` set when a listing or the rewrite failed; whatever
		// it had done by then is already undone.
		static std::optional<media_step> apply(const render_context& ctx, const media_plan& plan, std::string& why);

		void undo() const;
		void commit() const;

	private:
		explicit media_step(const render_context& ctx): m_ctx{&ctx} {}

		const render_context*          m_ctx;
		std::vector<media::tray_photo> m_listed;
		std::vector<alt_rewrite>       m_previous_alts;
	};

	// What a kind's read step found to publish.
	struct publish_source
	{
		// The draft; empty (version 0, no payload) when `from_live`.
		draft_entry draft;
		// No draft: an item not on the site, published as it stands (how an
		// Unpublish is undone).
		bool        from_live{false};
	};

	// The History entry recorded before the content step.
	struct publish_history
	{
		// The item as it is live now, in to_json's format.
		std::string before_json;
		std::string summary;
	};

	// The sentences only a kind can word ("page", "robot", …). Everything
	// else run_publish says is the same for every kind.
	struct publish_words
	{
		// expect_no_draft was asked and a draft exists now.
		std::string draft_saved_since;
		// The content step (or History) failed, from a draft / from_live.
		std::string content_failed;
		std::string content_failed_from_live;
		// Leads an albums_failed message, before the album step's clause.
		std::string albums_failed_lead;
		// The published message when no newer draft was left behind.
		std::string published;
		// Added to the message when after_content throws (the content is
		// live by then, so it is said, never thrown past).
		std::string after_content_failed{"Something went wrong after the content went live; look it over."};
	};

	// A kind's part of the sequence. Every function is called at most once,
	// in the order listed, and only after the ones before it succeeded; they
	// share whatever state the caller captures (the typed snapshot `read`
	// parsed, the `before` row `history` loaded).
	struct publish_kind_ops
	{
		// The live row and its draft, or nullopt with `why` set.
		std::function<std::optional<publish_source>(std::string& why)> read;
		// Every field the draft holds that would break the live item, as the
		// sentence to show; "" when usable.
		std::function<std::string()> field_refusal;
		// The image keys the content shows once live (see plan_media).
		std::function<std::set<std::string>()> used_keys;
		// What History records, read after the media step, inside the
		// History step: a throw is a History failure (media undone).
		std::function<publish_history()> history;
		// The content step: writes the item in one transaction, calling
		// `hooks.during_content` inside it before it commits. Throws on any
		// failure, having rolled back.
		std::function<void(const publish_hooks& hooks)> write_content;
		// The item as it is live now, in to_json's format, for the draft an
		// album failure leaves holding only the album changes.
		std::function<std::string()> live_json;
		// Optional. Runs once the content is live, BEFORE the album step:
		// what the content's change obliges elsewhere (a robot's slug change
		// moves its album, and the draft's album changes already name the
		// new slug). A non-empty sentence is added to the message; a throw
		// adds words.after_content_failed instead and is never passed on.
		std::function<std::string()> after_content{};
		publish_words                words;
	};

	// The one publish sequence:
	//   1. re-check the sign-in, then publish_refusal;
	//   2. ops.read, then `expected_version` (expect_no_draft, or the draft
	//      version the confirmation described), then ops.field_refusal;
	//   3. the media step: plan_media over ops.used_keys, then media_step;
	//   4. History recorded (a failure undoes the media step: content_failed);
	//   5. ops.write_content (a failure undoes the media step and keeps the
	//      History entry, a truthful no-op: content_failed);
	//   6. the listed photos' tray rows removed;
	//   7. ops.after_content (never throws past: a failure is a sentence);
	//   8. album changes (a failure: albums_failed, the draft rewritten to
	//      hold only its album changes over ops.live_json);
	//   9. the draft deleted at the version published (a newer one stays).
	publish_result run_publish(const render_context&   ctx,
	                           entity_kind             kind,
	                           long long               id,
	                           std::optional<int>      expected_version,
	                           const publish_hooks&    hooks,
	                           const publish_kind_ops& ops);
	// What a kind's unpublish reads first: whether the item is on the site,
	// and, for the History entry, the item as it is now and the summary
	// ("Unpublished the robot 'Rex'").
	struct unpublish_target
	{
		bool        live{false};
		std::string before_json;
		std::string summary;
	};

	// A kind's part of Unpublish.
	struct unpublish_kind_ops
	{
		// The item now, or nullopt when it is gone.
		std::function<std::optional<unpublish_target>()> read;
		// Takes it off the site (its published flag false). False when the
		// row was not updated; may throw.
		std::function<bool()> take_off;
		// Whether the item is off the site now (after a failure, what is
		// true is what the row says).
		std::function<bool()> is_off_now;
	};

	// The one Unpublish: re-check the sign-in and publish_refusal, then take a
	// live item off the site keeping it and its draft, and record History.
	// False when it was not live, is gone, or the actor may not publish; on a
	// failure of the write or of History, whether the item is off now.
	bool run_unpublish(const render_context& ctx, entity_kind kind, long long id, const unpublish_kind_ops& ops);
} // namespace admin
