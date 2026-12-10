#include "contact/reply_mailto.hpp"

#include "text.hpp"

namespace contact
{
	namespace
	{
		void encode_into(std::string& out, std::string_view in, bool keep_at)
		{
			constexpr char hex[] = "0123456789ABCDEF";
			for(const char ch: in)
			{
				const auto c     = static_cast<unsigned char>(ch);
				const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
				                   c == '-' || c == '.' || c == '_' || c == '~' || (keep_at && c == '@');
				if(plain)
				{
					out += ch;
				}
				else
				{
					out += '%';
					out += hex[c >> 4];
					out += hex[c & 0x0F];
				}
			}
		}

		// The first `limit` code points of `s`, never ending inside a UTF-8
		// sequence; sets `cut` when anything was left out.
		std::string_view first_code_points(std::string_view s, std::size_t limit, bool& cut)
		{
			std::size_t points = 0;
			for(std::size_t i = 0; i < s.size(); ++i)
			{
				if((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) // a lead byte
				{
					if(points == limit)
					{
						cut = true;
						return s.substr(0, i);
					}
					++points;
				}
			}
			return s;
		}

		// "> line" per line, each ended by CRLF; the message's own \r\n, \r
		// and \n are all one break.
		std::string quote(std::string_view s)
		{
			std::string out;
			std::size_t i = 0;
			while(true)
			{
				const auto end = s.find_first_of("\r\n", i);
				out += "> ";
				out += s.substr(i, end == std::string_view::npos ? std::string_view::npos : end - i);
				out += "\r\n";
				if(end == std::string_view::npos)
				{
					break;
				}
				i = end + ((s[end] == '\r' && end + 1 < s.size() && s[end + 1] == '\n') ? 2 : 1);
			}
			return out;
		}
	}

	std::string reply_mailto(std::string_view email, std::string_view subject, std::string_view body,
	                         std::string_view received_text, std::string_view name)
	{
		const auto address = text::trim(email);
		if(address.empty())
		{
			return {};
		}

		std::string subject_line = "Re: ";
		subject_line += text::is_blank(subject) ? std::string_view{"your message"} : subject;

		bool       cut    = false;
		const auto quoted = first_code_points(body, reply_quote_limit, cut);

		std::string message = "\r\nOn ";
		message += received_text;
		message += ", ";
		message += name;
		message += " wrote:\r\n";
		message += quote(quoted);
		if(cut)
		{
			message += "> […]\r\n";
		}

		std::string href = "mailto:";
		encode_into(href, address, true);
		href += "?subject=";
		encode_into(href, subject_line, false);
		href += "&body=";
		encode_into(href, message, false);
		return href;
	}
}
