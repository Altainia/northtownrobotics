#include "mail/config.hpp"

#include <charconv>
#include <utility>

namespace mail
{
	namespace
	{
		std::string or_default(const std::function<std::string(const char*)>& read, const char* name,
		                       const std::string& fallback)
		{
			const auto value = read(name);
			return value.empty() ? fallback : value;
		}
	} // namespace

	std::optional<int> minutes_from_midnight(const std::string& hhmm)
	{
		// Exactly "HH:MM". Length and shape first, so from_chars is never
		// handed something it would parse a prefix of ("07:30:00" must fail,
		// not become 07:30).
		if(hhmm.size() != 5 || hhmm[2] != ':')
		{
			return std::nullopt;
		}
		for(const std::size_t i: {0U, 1U, 3U, 4U})
		{
			if(hhmm[i] < '0' || hhmm[i] > '9')
			{
				return std::nullopt;
			}
		}

		int        hours   = 0;
		int        minutes = 0;
		const auto h       = std::from_chars(hhmm.data(), hhmm.data() + 2, hours);
		const auto m       = std::from_chars(hhmm.data() + 3, hhmm.data() + 5, minutes);
		if(h.ec != std::errc{} || m.ec != std::errc{})
		{
			return std::nullopt;
		}
		if(hours > 23 || minutes > 59)
		{
			return std::nullopt;
		}
		return hours * 60 + minutes;
	}

	std::function<std::string(const char*)> prefer_environment(std::function<std::string(const char*)> environment,
	                                                           std::function<std::string(const char*)> file)
	{
		return [environment = std::move(environment), file = std::move(file)](const char* name) -> std::string {
			auto value = environment(name);
			return value.empty() ? file(name) : value;
		};
	}

	config config_from(const std::function<std::string(const char*)>& read)
	{
		config c;
		c.smtp_host         = read("NORTHTOWN_SMTP_HOST");
		c.smtp_user         = read("NORTHTOWN_SMTP_USER");
		c.smtp_password     = read("NORTHTOWN_SMTP_PASSWORD");
		c.from_address      = read("NORTHTOWN_SMTP_FROM");
		c.contact_notify_to = read("NORTHTOWN_CONTACT_NOTIFY_TO");

		// 587, not 25: submission with STARTTLS is what a real provider
		// offers, and defaulting to 25 would quietly attempt an
		// unauthenticated relay that a provider will refuse and a firewall
		// will often swallow.
		const auto port = read("NORTHTOWN_SMTP_PORT");
		if(!port.empty())
		{
			int        parsed = 0;
			const auto result = std::from_chars(port.data(), port.data() + port.size(), parsed);
			if(result.ec == std::errc{} && result.ptr == port.data() + port.size() && parsed > 0)
			{
				c.smtp_port = parsed;
			}
		}

		c.smtp_encryption   = or_default(read, "NORTHTOWN_SMTP_ENCRYPTION", c.smtp_encryption);
		c.contact_digest_at = or_default(read, "NORTHTOWN_CONTACT_DIGEST_AT", c.contact_digest_at);
		c.digest_default_at = or_default(read, "NORTHTOWN_DIGEST_DEFAULT_AT", c.digest_default_at);
		// The digest's own setting first, so a deployment that set it keeps
		// it; then the team's zone, so a site that sets only that gets one
		// zone everywhere (attendance spec §3); then the old default.
		c.digest_timezone =
		  or_default(read, "NORTHTOWN_DIGEST_TZ", or_default(read, "NORTHTOWN_TIMEZONE", c.digest_timezone));
		return c;
	}
} // namespace mail
