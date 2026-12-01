#include "mail/smtp_transport.hpp"

#include <Wt/Mail/Client.h>
#include <Wt/Mail/Mailbox.h>
#include <Wt/Mail/Message.h>
#include <Wt/WString.h>

#include <exception>
#include <iostream>
#include <utility>

#include "text.hpp"

namespace mail
{
	Wt::Mail::TransportEncryption encryption_from(const std::string& name)
	{
		const auto lower = text::to_lower(name);

		if(lower == "starttls")
		{
			return Wt::Mail::TransportEncryption::StartTLS;
		}
		if(lower == "tls")
		{
			return Wt::Mail::TransportEncryption::TLS;
		}
		if(lower == "none")
		{
			return Wt::Mail::TransportEncryption::None;
		}

		// Fall back to the secure default rather than to None. A typo here
		// must cost nothing but convenience — never quietly send credentials
		// or a message in the clear.
		std::cerr << "mail: unrecognized NORTHTOWN_SMTP_ENCRYPTION value \"" << name
		          << "\"; falling back to starttls\n";
		return Wt::Mail::TransportEncryption::StartTLS;
	}

	smtp_transport::smtp_transport(config cfg): m_config{std::move(cfg)} {}

	send_result smtp_transport::send(const message& m)
	{
		// Nothing escapes this function. It runs on the sending thread, and an
		// exception here would take that thread down along with every queued
		// message behind this one — including the ones that would go out fine
		// as soon as the server came back.
		// Before anything touches the network. Wt::Mail writes the recipient
		// into "RCPT TO:<...>\r\n" and the To header, and the subject into its
		// header, escaping nothing, so a line break in either is SMTP command
		// injection: extra recipients, or whole messages sent through the
		// team's account. auth::looks_like_an_address keeps one out of a saved
		// address; this is for a queued row written before it did, and for
		// any future caller that forgets. PERMANENT, because no retry will
		// ever make the message safe to send.
		const auto carries_line_break = [](const std::string& text) {
			return text.find_first_of("\r\n") != std::string::npos;
		};
		if(carries_line_break(m.to) || carries_line_break(m.subject))
		{
			return send_result{false, true, "refused: a line break in the recipient or subject"};
		}

		try
		{
			Wt::Mail::Message out;
			out.setFrom(Wt::Mail::Mailbox{m_config.from_address});
			out.addRecipient(Wt::Mail::RecipientType::To, Wt::Mail::Mailbox{m.to});
			out.setSubject(Wt::WString::fromUTF8(m.subject));
			out.setBody(Wt::WString::fromUTF8(m.body));

			Wt::Mail::Client client;
			if(!m_config.smtp_user.empty())
			{
				// Installed Wt 4.13.1 has no setAuthenticationMethod/setUser/
				// setPassword; the equivalent is this one call.
				client.enableAuthentication(m_config.smtp_user, m_config.smtp_password,
				                             Wt::Mail::AuthenticationMethod::Plain);
			}
			client.setTransportEncryption(encryption_from(m_config.smtp_encryption));

			if(!client.connect(m_config.smtp_host, m_config.smtp_port))
			{
				// TEMPORARY, deliberately. A refused connection means the
				// server is down or restarting; abandoning here would throw
				// away a password reset because SMTP bounced for a minute.
				return send_result{false, false, "could not connect to " + m_config.smtp_host};
			}

			if(!client.send(out))
			{
				// Also temporary. Wt's client does not report the server's
				// status code, so this cannot tell a full mailbox from a
				// rejected address — and treating an unknown failure as
				// permanent loses mail, while treating it as temporary only
				// costs the attempt cap.
				client.disconnect();
				return send_result{false, false, "server refused the message"};
			}

			client.disconnect();
			return send_result{true, false, ""};
		}
		catch(const std::exception& e)
		{
			return send_result{false, false, std::string{"send threw: "} + e.what()};
		}
		catch(...)
		{
			return send_result{false, false, "send threw a non-std::exception"};
		}
	}
} // namespace mail
