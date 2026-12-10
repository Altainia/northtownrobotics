#include "contact_guard.hpp"

#include <charconv>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
	constexpr long long an_hour_ms = 60LL * 60LL * 1000LL;

	// Deliberately permissive: the goal is to catch obvious mistakes, not to
	// adjudicate RFC 5322. A real address that this rejects is a bug.
	bool plausible_email(const std::string& email)
	{
		const auto at = email.find('@');
		if(at == std::string::npos || at == 0 || at + 1 >= email.size())
		{
			return false;
		}
		if(email.find('@', at + 1) != std::string::npos)
		{
			return false;
		}

		const auto domain = email.substr(at + 1);
		const auto dot    = domain.find('.');
		return dot != std::string::npos && dot != 0 && dot + 1 < domain.size();
	}
} // namespace

namespace contact
{
	namespace
	{
		// One rule for every hourly cap an environment variable may
		// override for the e2e suite: `variable` is the name a warning
		// quotes, `what` the cap an override names, `fallback` the default.
		resolved_rate_limit resolve_hourly_cap(const char* configured, std::string_view variable,
		                                       std::string_view what, int fallback)
		{
			// The highest accepted value. Above it a cap is unlimited in
			// effect, so a larger number is refused rather than honoured.
			constexpr int ceiling = 10000;
			if(configured == nullptr)
			{
				return {fallback, std::nullopt};
			}

			const std::string_view text{configured};
			int                    value = 0;
			const auto             end   = text.data() + text.size();
			// Digits only: from_chars accepts a leading '-', which the check
			// below rejects anyway, but not '+' or whitespace — both of which
			// a value is refused for rather than repaired.
			const auto parsed = text.empty() ? std::from_chars_result{text.data(), std::errc::invalid_argument}
			                                 : std::from_chars(text.data(), end, value);
			if(parsed.ec != std::errc{} || parsed.ptr != end || value <= 0 || value > ceiling)
			{
				return {fallback, "warning: " + std::string{variable} + "='" + std::string{text} +
				                    "' is not a whole number from 1 to " + std::to_string(ceiling) +
				                    "; using the default of " + std::to_string(fallback) + " per hour"};
			}
			if(value == fallback)
			{
				return {fallback, std::nullopt};
			}
			return {value, std::string{what} + " overridden to " + std::to_string(value) +
			                 " per hour (test-only; must not be set in production)"};
		}
	} // namespace

	resolved_rate_limit resolve_max_per_hour(const char* configured)
	{
		// The only volume cap on the site's one unauthenticated form.
		return resolve_hourly_cap(configured, "NORTHTOWN_CONTACT_MAX_PER_HOUR", "contact rate limit",
		                          limits{}.max_per_ip_per_hour);
	}

	resolved_rate_limit resolve_sign_in_max_per_hour(const char* configured)
	{
		return resolve_hourly_cap(configured, "NORTHTOWN_SIGNIN_MAX_PER_HOUR", "sign-in per-address rate limit",
		                          sign_in_max_per_ip_per_hour);
	}

	reject_reason validate(const submission_input& in, const limits& lim)
	{
		if(!in.honeypot.empty())
		{
			return reject_reason::honeypot;
		}

		if(in.submitted_at_ms - in.form_rendered_at_ms < lim.min_submit_ms)
		{
			return reject_reason::too_fast;
		}

		if(in.name.size() > lim.max_name || in.email.size() > lim.max_email || in.subject.size() > lim.max_subject ||
		   in.body.size() > lim.max_body)
		{
			return reject_reason::field_too_long;
		}

		if(in.name.empty() || in.email.empty() || in.body.empty())
		{
			return reject_reason::missing_required;
		}

		if(!plausible_email(in.email))
		{
			return reject_reason::bad_email;
		}

		return reject_reason::none;
	}

	std::string_view message_for(reject_reason reason)
	{
		switch(reason)
		{
		case reject_reason::none:
			return "";
		case reject_reason::missing_required:
			return "Please fill in your name, your email address, and a message.";
		case reject_reason::bad_email:
			return "That email address does not look right. Please check it and try again.";
		case reject_reason::field_too_long:
			return "That message is longer than we can accept. Please shorten it and try again.";
		case reject_reason::honeypot:
		case reject_reason::too_fast:
		case reject_reason::rate_limited:
			break;
		}
		// One shared message for every abuse control, so a rejection never
		// reveals which one fired.
		return "We could not send that message. Please try again in a few minutes.";
	}

	rate_limiter::rate_limiter(int max_per_hour): m_max_per_hour{max_per_hour} {}

	void rate_limiter::sweep_locked(long long now_ms)
	{
		if(now_ms - m_last_sweep_ms < an_hour_ms)
		{
			return;
		}
		m_last_sweep_ms = now_ms;

		for(auto it = m_attempts.begin(); it != m_attempts.end();)
		{
			auto& attempts = it->second;
			while(!attempts.empty() && now_ms - attempts.front() >= an_hour_ms)
			{
				attempts.pop_front();
			}
			it = attempts.empty() ? m_attempts.erase(it) : std::next(it);
		}
	}

	bool rate_limiter::allow(const std::string& ip, long long now_ms)
	{
		// Called concurrently from Wt's request threads — see the header.
		const std::scoped_lock guard{m_mutex};

		sweep_locked(now_ms);

		auto& attempts = m_attempts[ip];

		while(!attempts.empty() && now_ms - attempts.front() >= an_hour_ms)
		{
			attempts.pop_front();
		}

		if(static_cast<int>(attempts.size()) >= m_max_per_hour)
		{
			return false;
		}

		attempts.push_back(now_ms);
		return true;
	}

	std::size_t rate_limiter::tracked_keys() const
	{
		const std::scoped_lock guard{m_mutex};
		return m_attempts.size();
	}
} // namespace contact
