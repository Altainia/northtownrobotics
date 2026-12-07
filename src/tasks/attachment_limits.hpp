#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "media/image_shrink.hpp"
#include "media/upload_guard.hpp"

namespace tasks
{
	// How large a task attachment that is not an image may be: the board's
	// setting (task_settings.max_attachment_mb, 1 to the ceiling below,
	// default 40) — images have the site's own limits instead
	// (media::prepare_upload: image_received_mb received, image_stored_mb
	// stored, below).
	//
	// The ceiling is what the server can receive at all: <max-request-size>
	// in wt_config.xml, less a margin for the request's other parts (the
	// multipart boundaries, the alt-text field, Wt's own form fields). Wt
	// refuses a larger request before any application code sees it, with no
	// way to say why, so the setting may never promise more.
	//
	// Header-only, with no Wt, so the settings screen and the comment thread
	// share it without linking the image pipeline (the two media headers
	// are read for their constants alone).

	inline constexpr std::size_t bytes_per_mb = 1024u * 1024u;

	// The site's image limits, in whole MB, for the sentences that state
	// them: what may be received, and what is stored after resizing.
	inline constexpr std::size_t image_received_mb = media::max_received_bytes / bytes_per_mb;
	inline constexpr std::size_t image_stored_mb   = media::max_upload_bytes / bytes_per_mb;
	static_assert(image_received_mb * bytes_per_mb == media::max_received_bytes &&
	                image_stored_mb * bytes_per_mb == media::max_upload_bytes,
	              "the image limits are stated in whole MB");

	// wt_config.template.xml's <max-request-size>, in KB: the ceiling's
	// basis until the running server's own value is noted. test_attachment_guard
	// fails when the template stops saying this.
	inline constexpr std::int64_t template_max_request_kb = 51200;

	// The margin, in MB, kept for the request's other parts.
	inline constexpr std::int64_t request_margin_mb = 2;

	inline constexpr std::int64_t default_max_attachment_mb = 40;

	// max-request-size in bytes → the largest setting allowed, in MB: whole
	// MB less the margin, and never below 1, the setting's own floor (a
	// server configured below 3 MB cannot honor even that, and Wt's refusal
	// is then what a member sees).
	constexpr std::size_t attachment_ceiling_mb_for(std::int64_t max_request_bytes)
	{
		const auto mb = max_request_bytes / (1024 * 1024) - request_margin_mb;
		return static_cast<std::size_t>(std::max<std::int64_t>(mb, 1));
	}

	namespace detail
	{
		inline std::atomic<std::int64_t> max_request_bytes{template_max_request_kb * 1024};
	}

	// Noted from the running server's configuration (WApplication::
	// maximumRequestSize, the value Wt enforces) as each session starts —
	// northtown_app's constructor — so an operator who raises
	// max-request-size in the data volume's wt_config.xml raises the
	// ceiling with it. Tests set it directly.
	inline void set_max_request_bytes(std::int64_t bytes) { detail::max_request_bytes.store(bytes); }

	inline std::size_t attachment_ceiling_mb() { return attachment_ceiling_mb_for(detail::max_request_bytes.load()); }

	// What the server accepts in one request, in whole MB: what refused a
	// file before any of it reached the application (fileTooLarge).
	inline std::size_t max_request_mb()
	{
		return static_cast<std::size_t>(std::max<std::int64_t>(detail::max_request_bytes.load(), 0)) / bytes_per_mb;
	}

	// The limit an upload is checked against: the board's setting, held to the
	// ceiling (a setting saved before max-request-size was lowered).
	inline std::size_t effective_attachment_limit_mb(int setting_mb)
	{
		const auto setting = static_cast<std::size_t>(std::max(setting_mb, 1));
		return std::min(setting, attachment_ceiling_mb());
	}
} // namespace tasks
