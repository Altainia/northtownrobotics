#pragma once

#include "mail/config.hpp"
#include "mail/transport.hpp"

namespace mail
{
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
