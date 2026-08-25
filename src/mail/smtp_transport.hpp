#pragma once

#include <Wt/Mail/Client.h>

#include <string>

#include "mail/config.hpp"
#include "mail/transport.hpp"

namespace mail
{
	// Maps config::smtp_encryption to Wt's enum. Case-insensitive over
	// "starttls", "tls", "none"; anything else falls back to StartTLS — the
	// secure default — and logs the bad value to std::cerr rather than
	// silently downgrading. A typo in this setting must never cost security,
	// only convenience.
	//
	// Pulled out as a free function, tested without a network, so
	// smtp_transport::send() (the one class in this module a unit test
	// cannot really exercise) stays as thin as the comment below says.
	Wt::Mail::TransportEncryption encryption_from(const std::string& name);

	// Wt's own SMTP client, which ships with the framework (Wt/Mail/Client.h)
	// and speaks STARTTLS/TLS with PLAIN or LOGIN auth — so outbound mail adds
	// no dependency to this project.
	//
	// Deliberately thin. This is the one class in the mail module a unit test
	// cannot really exercise, so it holds no policy: what to retry, what to
	// abandon, and what a digest says all live in classes that can be tested.
	class smtp_transport: public transport
	{
	public:
		explicit smtp_transport(config cfg);

		send_result send(const message& m) override;

	private:
		config m_config;
	};
} // namespace mail
