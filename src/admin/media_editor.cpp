#include "media_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		class media_editor_screen: public admin_shell
		{
		public:
			explicit media_editor_screen(const render_context& ctx);

		private:
			void build();
			void build_assets();
			void build_items();

			void save_asset(const std::string& key);
			void delete_asset(const std::string& key);
			void save_item(const std::string& asset_key, Wt::WFormWidget* album_control,
			               Wt::WFormWidget* year_control, Wt::WFormWidget* ordinal_control);
			void delete_item(const std::string& asset_key);

			// Applies `mutate` to a fresh load of the manifest and saves the
			// result. Every mutation on this screen goes through here, so the
			// load-mutate-save-report sequence exists once.
			//
			// Reloading rather than editing a held copy is deliberate: the
			// writer refuses a save whose expected text does not match the
			// file, and a screen holding a document from five minutes ago would
			// refuse every save after someone else touched the file once.
			// Reloading means the conflict check catches a real concurrent
			// edit, not merely an old screen.
			//
			// `mutate` returns false when it found nothing to do — the row
			// being edited was removed by someone else between this screen's
			// render and this click — and is responsible for calling report()
			// itself before returning false, so the message names the actual
			// reason. `confirm` is a callable rather than a plain string
			// because it runs AFTER mutate, so a confirmation that depends on
			// something only the freshly reloaded document knows (how many
			// gallery entries a delete actually removed, say) reads real
			// numbers instead of ones this screen was showing when it
			// rendered.
			template<class Mutate, class Confirm>
			void apply(Mutate mutate, Confirm confirm);

			void report(const std::string& message);
			void announce(const std::string& message);
			// Both of apply()'s "the file cannot be parsed at all" refusals —
			// its own reload at the top, and save()'s unreadable_on_disk —
			// are the same failure caught at two different moments, and both
			// need the same guidance: a reload will not fix this, the file
			// itself needs a hand repair. A coach seeing two different
			// messages for the same underlying problem would reasonably infer
			// two different remedies.
			void report_needs_hand_repair(const std::vector<std::string>& detail);

			media::manifest_writer& m_manifest;

			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_host{nullptr};

			// The document the controls were built from, so a save sends back
			// every field including the ones this screen does not edit.
			media::manifest_document m_document;
			std::vector<std::string> m_load_errors;

			// Keyed by asset key, because that is what the manifest keys on and
			// what a control's DOM id is built from.
			std::map<std::string, form_field> m_alt_fields;
			std::map<std::string, form_field> m_credit_fields;
			std::map<std::string, form_field> m_caption_fields;
		};

		media_editor_screen::media_editor_screen(const render_context& ctx):
		  admin_shell{screen::media, "Media"}, m_manifest{ctx.manifest}
		{
			// Loaded ONCE, here, for the initial render. Every mutation below
			// goes through apply(), which reloads fresh rather than trusting
			// this snapshot — see apply()'s own comment.
			const auto loaded = ctx.manifest.load();
			m_document         = loaded.document;
			m_load_errors      = loaded.errors;

			// Outside m_host, which build() clears: a message about what just
			// happened must survive the rebuild it triggered.
			m_summary = add_error_summary(body(), "media-editor-summary");
			m_live    = add_live_region(body());
			// Unlike the error summary, add_live_region takes no id — nothing
			// before this screen needed to assert on a confirmation's exact
			// wording. This one does: the gallery-count regression test below
			// checks the number in the announced text, not just that some
			// text appeared.
			m_live->setId("media-editor-live");

			m_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void media_editor_screen::report(const std::string& message)
		{
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void media_editor_screen::announce(const std::string& message)
		{
			m_summary->hide();
			set_plain_text(m_live, message);
		}

		void media_editor_screen::report_needs_hand_repair(const std::vector<std::string>& detail)
		{
			std::string joined;
			for(const auto& error: detail)
			{
				joined += joined.empty() ? "" : " ";
				joined += error;
			}
			report("The manifest file on disk cannot be parsed at all, so nothing was saved. A reload will not "
			       "help — the file itself needs a hand repair before anything here can save again." +
			       (joined.empty() ? std::string{} : " " + joined));
		}

		void media_editor_screen::build()
		{
			m_host->clear();
			m_alt_fields.clear();
			m_credit_fields.clear();
			m_caption_fields.clear();

			if(!m_load_errors.empty())
			{
				// An empty list on a broken manifest reads as "the store is
				// empty", and a takedown processed in that state did not
				// apply — so this renders the error and NOTHING else. No
				// editing controls, no link onward.
				std::string joined;
				for(const auto& error: m_load_errors)
				{
					joined += joined.empty() ? "" : " ";
					joined += error;
				}
				auto* const message =
				  add_paragraph(m_host, "The media manifest could not be read, so nothing here can be edited: " + joined);
				message->setId("media-load-error");
				return;
			}

			auto* const people_link = m_host->addNew<Wt::WAnchor>(
			  Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/media/people"});
			people_link->setId("media-people-link");
			people_link->setTextFormat(Wt::TextFormat::Plain);
			people_link->setText("Staff and alumni — the people on the site");

			build_assets();
			build_items();
		}

		void media_editor_screen::build_assets()
		{
			add_heading(m_host, "h2", "Assets");
			add_paragraph(m_host,
			              "Every image the site can show. Alt text is what a screen reader says in its place, and "
			              "it is required — an asset without it is refused when the site starts.");

			for(const auto& asset: m_document.assets)
			{
				const auto key = asset.key;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form media-asset-row");

				add_heading(row, "h3", key);

				auto alt_field = add_form_field(row, "asset-alt-" + key, "Alt text for " + key,
				                                std::make_unique<Wt::WLineEdit>(), true);
				alt_field.control->setValueText(Wt::WString::fromUTF8(asset.alt_text));
				// add_form_field's own convention would id this
				// "asset-alt-<key>-error"; renamed to the "asset-alt-error-<key>"
				// selector the test and the e2e suite address, and the
				// describedby link moved with it so the two never drift apart.
				alt_field.error->setId("asset-alt-error-" + key);
				alt_field.control->setAttributeValue("aria-describedby", "asset-alt-error-" + key);

				auto credit_field = add_form_field(row, "asset-credit-" + key, "Credit for " + key,
				                                   std::make_unique<Wt::WLineEdit>(), false);
				credit_field.control->setValueText(Wt::WString::fromUTF8(asset.credit));

				m_alt_fields[key]    = alt_field;
				m_credit_fields[key] = credit_field;

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
				save_button->setId("asset-save-" + key);
				save_button->setStyleClass("button button-primary");
				save_button->clicked().connect([this, key] { save_asset(key); });

				auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete");
				delete_button->setId("asset-delete-" + key);
				delete_button->setStyleClass("button button-danger");
				delete_button->clicked().connect([this, key] { delete_asset(key); });
			}
		}

		void media_editor_screen::build_items()
		{
			add_heading(m_host, "h2", "Gallery entries");
			add_paragraph(m_host, "Each photo placed into an album, with the caption shown beside it.");

			for(const auto& item: m_document.media_items)
			{
				const auto asset_key = item.asset_key;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form media-item-row");

				add_heading(row, "h3", asset_key);

				auto caption_field = add_form_field(row, "item-caption-" + asset_key, "Caption for " + asset_key,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				caption_field.control->setValueText(Wt::WString::fromUTF8(item.caption));

				auto album_field = add_form_field(row, "item-album-" + asset_key, "Album for " + asset_key,
				                                  std::make_unique<Wt::WLineEdit>(), false);
				album_field.control->setValueText(Wt::WString::fromUTF8(item.album));

				auto year_field = add_form_field(row, "item-year-" + asset_key, "Year for " + asset_key,
				                                 std::make_unique<Wt::WLineEdit>(), false);
				year_field.control->setValueText(std::to_string(item.year));
				// type=number is a native input attribute, so the field still
				// constrains input with JavaScript off.
				year_field.control->setAttributeValue("type", "number");

				auto ordinal_field = add_form_field(row, "item-ordinal-" + asset_key, "Order for " + asset_key,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				ordinal_field.control->setValueText(std::to_string(item.ordinal));
				ordinal_field.control->setAttributeValue("type", "number");

				m_caption_fields[asset_key] = caption_field;

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
				save_button->setId("item-save-" + asset_key);
				save_button->setStyleClass("button button-primary");
				// Album, year and ordinal have no error target, so they are
				// captured by pointer straight into the handler rather than
				// routed through a member map the way the alt/credit/caption
				// fields are — nothing else needs to find them later.
				auto* const album_control   = album_field.control;
				auto* const year_control    = year_field.control;
				auto* const ordinal_control = ordinal_field.control;
				save_button->clicked().connect(
				  [this, asset_key, album_control, year_control, ordinal_control]
				  { save_item(asset_key, album_control, year_control, ordinal_control); });

				auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete");
				delete_button->setId("item-delete-" + asset_key);
				delete_button->setStyleClass("button button-danger");
				delete_button->clicked().connect([this, asset_key] { delete_item(asset_key); });
			}
		}

		void media_editor_screen::save_asset(const std::string& key)
		{
			const auto alt_it    = m_alt_fields.find(key);
			const auto credit_it = m_credit_fields.find(key);
			if(alt_it == m_alt_fields.end() || credit_it == m_credit_fields.end())
			{
				// Rebuilt underneath this click by another handler; nothing to
				// read from.
				return;
			}

			clear_field_error(alt_it->second);

			const auto alt = trim(alt_it->second.control->valueText().toUTF8());
			if(alt.empty())
			{
				set_field_error(alt_it->second,
				                "Every image needs alt text — a sentence describing what is in it, for anyone who "
				                "cannot see it. An image without it is refused when the site starts.");
				report("The image was not saved: it needs alt text.");
				return;
			}

			const auto credit = trim(credit_it->second.control->valueText().toUTF8());

			apply(
			  [this, key, alt, credit](media::manifest_document& document) -> bool
			  {
				  for(auto& a: document.assets)
				  {
					  if(a.key == key)
					  {
						  a.alt_text = alt;
						  a.credit   = credit;
						  return true;
					  }
				  }
				  // Someone else deleted this asset between this screen's
				  // render and this click. Saying so, honestly, rather than
				  // announcing a save that did not happen — the coach typed
				  // an edit for something that is no longer there to edit.
				  report("This image is no longer in the media store — someone else removed it while this screen "
				         "was open, and nothing was saved.");
				  return false;
			  },
			  [key] { return "Saved the alt text and credit for " + key + "."; });
		}

		void media_editor_screen::delete_asset(const std::string& key)
		{
			// Filled in by the mutate lambda below, against the FRESHLY
			// reloaded document rather than m_document (what this screen
			// happened to be showing when it rendered) — someone else may
			// have added or removed gallery entries for this asset in the
			// meantime, and the confirmation must name what was actually
			// just deleted, not what this render's snapshot predicted.
			int items_using_it = 0;

			apply(
			  [key, &items_using_it](media::manifest_document& document) -> bool
			  {
				  auto& assets = document.assets;
				  assets.erase(std::remove_if(assets.begin(), assets.end(),
				                              [&key](const asset_entry& a) { return a.key == key; }),
				               assets.end());

				  // A media item pointing at a deleted asset is the one shape
				  // validate_manifest accepts and media_db::load_album then
				  // renders as a gap — so the item goes with the asset, not
				  // left dangling.
				  auto& items = document.media_items;
				  items_using_it = static_cast<int>(std::count_if(
				    items.begin(), items.end(), [&key](const media_item_entry& item) { return item.asset_key == key; }));
				  items.erase(std::remove_if(items.begin(), items.end(),
				                             [&key](const media_item_entry& item) { return item.asset_key == key; }),
				              items.end());
				  // A delete is idempotent even if the asset was already gone
				  // by the time this reload ran: the erase above is a no-op
				  // in that case, and the confirmation below correctly says
				  // zero gallery entries rather than lying about a save that
				  // did not happen the way Finding 3 describes for saves.
				  return true;
			  },
			  [key, &items_using_it]
			  {
				  return "Deleted " + key + ", and the " + std::to_string(items_using_it) +
				         (items_using_it == 1 ? " gallery entry" : " gallery entries") +
				         " that used it. The image file is still in the media store — delete it from the server "
				         "if it must not exist at all.";
			  });
		}

		void media_editor_screen::save_item(const std::string& asset_key, Wt::WFormWidget* album_control,
		                                    Wt::WFormWidget* year_control, Wt::WFormWidget* ordinal_control)
		{
			const auto caption_it = m_caption_fields.find(asset_key);
			if(caption_it == m_caption_fields.end())
			{
				return;
			}

			const auto caption      = trim(caption_it->second.control->valueText().toUTF8());
			const auto album        = trim(album_control->valueText().toUTF8());
			// Read as raw text here, not parsed yet: parse_int's fallback has
			// to be the value actually on disk at save time, not the one
			// this screen rendered with, so parsing waits until the freshly
			// reloaded item is in hand inside the mutate lambda below.
			const auto year_text    = year_control->valueText().toUTF8();
			const auto ordinal_text = ordinal_control->valueText().toUTF8();

			apply(
			  [this, asset_key, caption, album, year_text, ordinal_text](media::manifest_document& document) -> bool
			  {
				  for(auto& item: document.media_items)
				  {
					  if(item.asset_key == asset_key)
					  {
						  item.caption = caption;
						  item.album   = album;
						  // A malformed number must leave the stored value
						  // alone, never silently zero it — and "the stored
						  // value" means THIS item, freshly reloaded, not
						  // whatever this screen was showing when it
						  // rendered.
						  item.year    = parse_int(year_text, item.year);
						  item.ordinal = parse_int(ordinal_text, item.ordinal);
						  return true;
					  }
				  }
				  // Someone else deleted this gallery entry between this
				  // screen's render and this click.
				  report("This gallery entry is no longer in the media store — someone else removed it while "
				         "this screen was open, and nothing was saved.");
				  return false;
			  },
			  [asset_key] { return "Saved the gallery entry for " + asset_key + "."; });
		}

		void media_editor_screen::delete_item(const std::string& asset_key)
		{
			apply(
			  [asset_key](media::manifest_document& document) -> bool
			  {
				  auto& items = document.media_items;
				  items.erase(std::remove_if(items.begin(), items.end(),
				                             [&asset_key](const media_item_entry& item)
				                             { return item.asset_key == asset_key; }),
				              items.end());
				  // Idempotent, same as delete_asset: an entry already gone by
				  // the time this reload ran is not a dishonest "delete", it
				  // is simply already done.
				  return true;
			  },
			  [asset_key] { return "Deleted the gallery entry for " + asset_key + "."; });
		}

		template<class Mutate, class Confirm>
		void media_editor_screen::apply(Mutate mutate, Confirm confirm)
		{
			auto loaded = m_manifest.load();
			if(!loaded.errors.empty())
			{
				// The same failure save() can hit below (unreadable_on_disk),
				// just caught one call earlier: the file went bad sometime
				// between this screen's last render and this click. Same
				// message, because it is the same remedy — a reload will not
				// fix it either way.
				report_needs_hand_repair(loaded.errors);
				return;
			}

			if(!mutate(loaded.document))
			{
				// mutate() has already reported why, honestly — typically
				// that the row being edited is no longer there. Refresh from
				// what was just read so the screen matches reality (the
				// vanished row drops out of the rebuild) without writing
				// anything: there is nothing honest to save.
				m_document = std::move(loaded.document);
				build();
				return;
			}

			const auto result = m_manifest.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				// Three distinct refusals, three distinct next steps — collapsing
				// them into one string would leave a coach guessing which one
				// applies.
				if(result.unreadable_on_disk)
				{
					report_needs_hand_repair(result.errors);
				}
				else if(result.changed_on_disk)
				{
					report("The manifest changed on disk since this screen loaded it — someone edited it by hand, "
					       "or in another window. Nothing was saved. Reload this screen to see the current file "
					       "and make the change again.");
				}
				else
				{
					std::string joined;
					for(const auto& error: result.errors)
					{
						joined += joined.empty() ? "" : " ";
						joined += error;
					}
					report("The change was refused: " + joined);
				}
				return;
			}

			m_document = std::move(loaded.document);
			announce(confirm());
			build();
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_media_editor(const render_context& ctx)
	{
		return std::make_unique<media_editor_screen>(ctx);
	}
} // namespace admin
