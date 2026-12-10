#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace media
{
	// The size of one request the running server accepts, and the one
	// sentence every upload screen says when Wt refuses a file for it
	// (fileTooLarge: a size and no name, before any application code runs).
	// Header-only, with no Wt, so the admin screens and the task comment
	// thread share it.

	// wt_config.template.xml's <max-request-size>, in KB: the value held
	// until the running server's own is noted. test_attachment_guard fails
	// when the template stops saying this.
	inline constexpr std::int64_t template_max_request_kb = 51200;

	namespace detail
	{
		inline std::atomic<std::int64_t> max_request_bytes{template_max_request_kb * 1024};
	}

	// Noted from the running server's configuration (WApplication::
	// maximumRequestSize, the value Wt enforces) as each session starts, so
	// an operator who raises max-request-size raises every limit stated from
	// it. Tests set it through test_support::request_limit_guard.
	inline void set_max_request_bytes(std::int64_t bytes)
	{
		detail::max_request_bytes.store(bytes);
	}

	inline std::int64_t max_request_bytes()
	{
		return detail::max_request_bytes.load();
	}

	// What a request carries besides the file (the multipart boundaries, a
	// key or alt-text field, Wt's own form fields), kept out of every size a
	// screen states: tasks::request_margin_mb, in bytes.
	inline constexpr std::int64_t request_margin_bytes = 2 * 1024 * 1024;

	// A size for a sentence: "N MB" from 1 MB up, "N KB" from 1 KB, and below
	// that "N bytes" ("1 byte" for one), each rounded down (understating a
	// limit is safe).
	inline std::string request_limit_text(std::int64_t bytes)
	{
		constexpr std::int64_t mb = 1024 * 1024;
		if(bytes >= mb)
		{
			return std::to_string(bytes / mb) + " MB";
		}
		if(bytes >= 1024)
		{
			return std::to_string(bytes / 1024) + " KB";
		}
		if(bytes == 1)
		{
			return "1 byte";
		}
		return std::to_string(std::max<std::int64_t>(bytes, 0)) + " bytes";
	}

	// "That file is larger than the server accepts (50 MB). Nothing was
	// uploaded." from the recorded size; `nothing_was` is the verb's past
	// participle ("uploaded", "attached").
	inline std::string server_refused_sentence(std::string_view nothing_was)
	{
		return "That file is larger than the server accepts (" + request_limit_text(max_request_bytes()) +
		       "). Nothing was " + std::string{nothing_was} + ".";
	}
} // namespace media
