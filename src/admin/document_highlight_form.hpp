#pragma once

#include <Wt/WContainerWidget.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>

#include "admin/documents_admin.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

namespace Wt
{
	class WButtonGroup;
	class WComboBox;
	class WFormWidget;
	class WRadioButton;
} // namespace Wt

namespace admin
{
	// Highlighting one document (spec 2026-12-15-document-highlights-design.md,
	// "The coach's side"): the form in #documents-highlight-dialog, and on
	// /admin/documents/<id>/highlight without JavaScript. Id
	// "documents-highlight-form": three radios in one group,
	// #documents-highlight-indefinitely, -for and -until, For's
	// #documents-highlight-count and #documents-highlight-unit (days, weeks)
	// and Until's #documents-highlight-date (type="date", "through the end of
	// that day"), each part shown only for its choice with scripts
	// (_admin.scss) and all shown without; then Cancel
	// (#documents-highlight-cancel: a close request in the popup, a link to the
	// list on the page), Highlight (#documents-highlight-save) and, on a
	// document highlighted now, Stop highlighting (#documents-highlight-stop).
	//
	// It opens on the document's current choice: Indefinitely when it is not
	// highlighted now or has no end, else Until with the last day it runs
	// through (a span chosen with For included: only the end is stored).
	//
	// Every press re-checks the sign-in and administer_site first, then reads
	// only the chosen radio's fields (without scripts every field is posted),
	// turns them into an end in `zone` (documents::highlight_end), says a
	// refusal on its field (aria-invalid) and in the summary with the typing
	// kept, and writes through document_db::set_highlight / stop_highlight. A
	// document gone meanwhile is `gone`'s, any other write failure the summary's.
	class document_highlight_form: public Wt::WContainerWidget
	{
	public:
		struct options
		{
			long long document{0};
			// In a popup (Cancel a close request) or on a page (Cancel a link).
			bool popup{false};
			// The summary's id: the popup's, or the page's.
			std::string summary_id;
			// The team's zone; null for UTC.
			const std::chrono::time_zone* zone{nullptr};
			// After a save or a stop: the sentence to announce. Emitted last,
			// so a receiver may close the popup holding the form.
			std::function<void(const std::string& sentence)> saved;
			// The document is gone: its sentence. Emitted last. Unset, the
			// form says it in its own summary.
			std::function<void(const std::string& sentence)> gone;
		};

		document_highlight_form(documents_admin_deps deps, options opts);
		~document_highlight_form() override;

		// False when the document is gone; sentence() says so.
		bool               ready() const { return m_ready; }
		const std::string& sentence() const { return m_sentence; }
		// The popup's heading: Highlight “<title>”.
		const std::string& heading() const { return m_heading; }

		// The radio chosen, for the focus when the popup opens.
		Wt::WFormWidget* chosen_radio() const;

	private:
		void press_save();
		void press_stop();
		void clear_errors();
		// The re-check and the document as it is now: nullopt when the caller
		// must return (signed out, refused or gone, each said already).
		std::optional<documents::document_entry> recheck(const std::string& what_did_not_happen);
		void                                     report_gone(const std::string& sentence);

		documents_admin_deps m_deps;
		options              m_options;
		bool                 m_ready{false};
		std::string          m_sentence;
		std::string          m_heading;
		status_region        m_status;

		std::shared_ptr<Wt::WButtonGroup> m_group;
		Wt::WRadioButton*                 m_indefinitely{nullptr};
		Wt::WRadioButton*                 m_for{nullptr};
		Wt::WRadioButton*                 m_until{nullptr};
		form_field                        m_count;
		Wt::WComboBox*                    m_unit{nullptr};
		form_field                        m_date;
	};
} // namespace admin
