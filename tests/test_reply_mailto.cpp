#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "contact/reply_mailto.hpp"

namespace
{
	std::string decode(const std::string& s)
	{
		std::string out;
		for(std::size_t i = 0; i < s.size(); ++i)
		{
			if(s[i] == '%' && i + 2 < s.size())
			{
				out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
				i += 2;
			}
			else
			{
				out += s[i];
			}
		}
		return out;
	}

	std::string body_of(const std::string& href)
	{
		const auto at = href.find("&body=");
		REQUIRE(at != std::string::npos);
		return decode(href.substr(at + 6));
	}

	std::size_t count(const std::string& s, char c)
	{
		return static_cast<std::size_t>(std::count(s.begin(), s.end(), c));
	}
}

TEST_CASE("plain address")
{
	const auto href = contact::reply_mailto("ana@example.org", "Hi", "Hello", "Dec 1, 2026", "Ana");
	REQUIRE(href.starts_with("mailto:ana@example.org?subject=Re%3A%20Hi&body="));
	REQUIRE(body_of(href) == "\r\nOn Dec 1, 2026, Ana wrote:\r\n> Hello\r\n");
}

TEST_CASE("hostile address cannot add headers")
{
	for(const char* bad: {"a@b.org?bcc=x@evil.org", "a@b.org&cc=x"})
	{
		const auto href = contact::reply_mailto(bad, "Hi", "Hello", "Dec 1", "Ana");
		REQUIRE(count(href, '?') == 1);
		const auto address = href.substr(0, href.find('?'));
		REQUIRE((address.find("%3F") != std::string::npos || address.find("%26") != std::string::npos));
		REQUIRE(address.find('&') == std::string::npos);
		REQUIRE(href.find("bcc=") == std::string::npos);
		REQUIRE(href.find("&cc=") == std::string::npos);
		REQUIRE(href.find("?cc=") == std::string::npos);
	}
}

TEST_CASE("address encoding")
{
	const auto href = contact::reply_mailto("o'neil+tag@x.org", "Hi", "x", "d", "n");
	REQUIRE(href.starts_with("mailto:o%27neil%2Btag@x.org?"));
}

TEST_CASE("empty subject")
{
	REQUIRE(contact::reply_mailto("a@b.org", "", "x", "d", "n").find("subject=Re%3A%20your%20message&") !=
	        std::string::npos);
}

TEST_CASE("subject with CR/LF")
{
	const auto href = contact::reply_mailto("a@b.org", "a\r\nBcc: x", "x", "d", "n");
	REQUIRE(href.find('\r') == std::string::npos);
	REQUIRE(href.find('\n') == std::string::npos);
	REQUIRE(href.find("Re%3A%20a%0D%0ABcc%3A%20x&") != std::string::npos);
}

TEST_CASE("multi-line quote")
{
	const auto body = body_of(contact::reply_mailto("a@b.org", "s", "one\ntwo\r\nthree", "d", "n"));
	REQUIRE(body == "\r\nOn d, n wrote:\r\n> one\r\n> two\r\n> three\r\n");
}

TEST_CASE("truncation")
{
	const auto body = body_of(contact::reply_mailto("a@b.org", "s", std::string(2000, 'x'), "d", "n"));
	REQUIRE(body == "\r\nOn d, n wrote:\r\n> " + std::string(contact::reply_quote_limit, 'x') + "\r\n> […]\r\n");

	// 1499 ASCII then a two-byte letter: the 1500th character is whole, the
	// ellipsis (three bytes) is the 1501st and is cut.
	const std::string text = std::string(1499, 'a') + "é…";
	const auto        cut  = body_of(contact::reply_mailto("a@b.org", "s", text, "d", "n"));
	REQUIRE(cut == "\r\nOn d, n wrote:\r\n> " + std::string(1499, 'a') + "é\r\n> […]\r\n");

	// Exactly at the limit: nothing is cut, no marker.
	const auto exact = body_of(contact::reply_mailto("a@b.org", "s", std::string(1500, 'x'), "d", "n"));
	REQUIRE(exact.find("[…]") == std::string::npos);
}

TEST_CASE("blank email")
{
	REQUIRE(contact::reply_mailto("   ", "s", "b", "d", "n").empty());
}

TEST_CASE("non-ASCII")
{
	const auto href = contact::reply_mailto("a@b.org", "s", "b", "d", "Zoë");
	REQUIRE(href.find("Zo%C3%AB") != std::string::npos);
}
