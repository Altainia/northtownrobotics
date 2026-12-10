#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFileUpload.h>
#include <Wt/WText.h>

#include <cstdint>
#include <string>

namespace ui
{
	// What happens while a chosen file is on its way to the server, for every
	// image upload control: /admin/media's Add an image and the picker's Add
	// tab (admin/upload_form.hpp), the Photos tab and a task attachment.
	// Never a team document, which is stored byte for byte.

	// Binds resources/js/upload_shrink.js to the file control inside
	// `file_group` (the stable wrapper, which must already have its id): a
	// JPEG, PNG or WebP over 1 MB is made 2400 pixels on its long side in the
	// browser before it is sent, and a press of `submit` waits for that. The
	// server's checks and its own shrink are unchanged: the browser's is a
	// convenience, and a file it cannot decode is sent as it is. Only where
	// JavaScript runs (a queued script waits for the Ajax upgrade).
	//
	// The limits the script works to are the server's own constants
	// (media::shrink_long_side, max_received_bytes, max_pixels), written on
	// the group as data-shrink-* attributes; while a press waits, `progress`'s
	// status says "Preparing…", and after a minute the files are sent as they
	// are.
	class upload_progress;
	void shrink_before_upload(Wt::WContainerWidget* file_group, Wt::WWidget* submit, upload_progress* progress);

	// The progress of one send: a bar and its percentage, drawn from the file
	// control's dataReceived() (the server's count of the bytes received, so
	// it needs the server push that WFileUpload::upload() turns on), and a
	// polite live region (no role, so a screen's own role="status" stays the
	// only one) that is announced twice, when the send starts and when it
	// ends, never at each percent (the bar and the number are aria-hidden).
	// The status is in the page from the start, empty, so a screen reader
	// hears its first words. Ids: <prefix>-progress (the whole),
	// <prefix>-progress-status, <prefix>-progress-bar, <prefix>-progress-percent.
	class upload_progress: public Wt::WContainerWidget
	{
	public:
		explicit upload_progress(const std::string& id_prefix);

		// Follows `upload`'s dataReceived(); call again for a control that
		// replaced it.
		void follow(Wt::WFileUpload* upload);

		// The press that calls upload(): "Sending…", the bar at 0. Nothing
		// without JavaScript, where the file arrived with the press itself.
		void start();
		// uploaded() (`arrived`): "Sent.", or fileTooLarge(): the status
		// emptied, for the screen's own refusal to be what is heard. The bar
		// hidden either way; nothing said when it was not started.
		void finish(bool arrived = true);

		// The bar's last percentage (tests), -1 when it is not shown.
		int percent() const { return m_percent; }
		// What the status says now (tests).
		std::string status_text() const;
		// The status's id, which the browser's shrink writes "Preparing…" in.
		std::string status_id() const { return m_status->id(); }

		// dataReceived()'s body, public for tests: bytes received of total.
		void received(std::uint64_t current, std::uint64_t total);

	private:
		Wt::WText*            m_status{nullptr};
		Wt::WContainerWidget* m_visual{nullptr};
		Wt::WContainerWidget* m_fill{nullptr};
		Wt::WText*            m_number{nullptr};
		bool                  m_sending{false};
		int                   m_percent{-1};
	};
} // namespace ui
