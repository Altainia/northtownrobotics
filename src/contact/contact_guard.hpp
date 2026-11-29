#pragma once

#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace contact
{
	struct submission_input
	{
		std::string name;
		std::string email;
		std::string subject;
		std::string body;
		std::string honeypot; // must stay empty; hidden from sight and from AT
		std::string source_ip;
		long long   form_rendered_at_ms{0};
		long long   submitted_at_ms{0};
	};

	struct limits
	{
		std::size_t max_name{100};
		std::size_t max_email{254}; // RFC 5321 maximum path length
		std::size_t max_subject{200};
		std::size_t max_body{5000};
		long long   min_submit_ms{3000}; // faster than a human could type
		int         max_per_ip_per_hour{5};
	};

	enum class reject_reason
	{
		none,
		honeypot,
		too_fast,
		field_too_long,
		missing_required,
		bad_email,
		rate_limited
	};

	// Everything except the rate limit, which needs state.
	reject_reason validate(const submission_input& in, const limits& lim);

	// User-facing text. Abuse rejections share one generic message: naming the
	// control that fired teaches a spammer how to avoid it. Genuine user errors
	// say what to fix.
	std::string_view message_for(reject_reason reason);

	// The contact form's per-IP hourly cap, from NORTHTOWN_CONTACT_MAX_PER_HOUR
	// (pass std::getenv's result; null is unset).
	//
	// EXISTS FOR THE E2E SUITE and must not be set in production: every e2e
	// request comes from 127.0.0.1 to one shared server, so the default
	// would give the whole suite five valid submissions an hour.
	//
	// Unset gives limits{}.max_per_ip_per_hour, silently. A whole number from
	// 1 to 10000 (digits only) replaces it, with a message saying so and that
	// it is test-only. Anything else (empty, non-numeric, zero, negative,
	// above 10000, out of range) falls back to the default with a warning.
	// Never "unlimited", nor large enough to be so in effect: a typo must not
	// switch off the only volume cap on the site's one unauthenticated form.
	struct resolved_rate_limit
	{
		int                        max_per_hour;
		// One line for the operator's terminal, or nothing.
		std::optional<std::string> message;
	};
	resolved_rate_limit resolve_max_per_hour(const char* configured);

	// The sign-in per-address hourly cap's default: northtown_app.cpp's
	// shared_login_ip_limiter, which the sign-in form, the forgot-password
	// form and Change password all spend. A flood cap, not the defense against guessing (that is
	// the per-username cap, which has no override).
	inline constexpr int sign_in_max_per_ip_per_hour = 100;

	// That cap, from NORTHTOWN_SIGNIN_MAX_PER_HOUR, by exactly the rule above
	// (unset is the default, silently; 1 to 10000 overrides it and says it is
	// test-only; anything else warns and keeps the default). EXISTS FOR THE
	// E2E SUITE and must not be set in production: the whole suite signs in
	// from 127.0.0.1, more than a hundred times within the hour.
	resolved_rate_limit resolve_sign_in_max_per_hour(const char* configured);

	// Per-IP sliding window over the last hour. In-memory and per-process, which
	// is sufficient for this single-process deployment; a shared store becomes
	// necessary only if the site is ever run multi-process.
	//
	// Single-process is NOT single-threaded. Wt's built-in httpd serves
	// concurrent sessions from a thread pool, and one shared limiter instance
	// necessarily sees every visitor's submissions — so allow() is called from
	// multiple request threads at once and MUST synchronise. Without the lock,
	// two simultaneous submissions race on the map and deque, which is undefined
	// behaviour and would silently corrupt the only volume cap on the site's one
	// unauthenticated surface.
	class rate_limiter
	{
	public:
		explicit rate_limiter(int max_per_hour);

		// Records the attempt and reports whether it is within the cap.
		// Thread-safe.
		bool allow(const std::string& ip, long long now_ms);

		// How many distinct keys are currently tracked. Present so the eviction
		// below is testable — an unbounded map is invisible from allow() alone.
		std::size_t tracked_keys() const;

	private:
		// Drop keys whose attempts have all aged out. Runs at most once an hour,
		// so the O(n) pass is amortised to nothing; without it the map grows by
		// one entry per distinct address and never shrinks, and this process is
		// meant to run for months. Assumes the caller holds the lock.
		void sweep_locked(long long now_ms);

		int                                                    m_max_per_hour;
		mutable std::mutex                                     m_mutex;
		long long                                              m_last_sweep_ms{0};
		std::unordered_map<std::string, std::deque<long long>> m_attempts;
	};
} // namespace contact
