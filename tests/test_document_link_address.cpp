#include <catch2/catch_test_macros.hpp>

#include <string>

#include "documents/link_address.hpp"

TEST_CASE("document links: an address is kept, completed or refused", "[document_links]")
{
	using documents::link_address_from;
	using R = documents::address_refusal;
	CHECK(link_address_from("https://frc-manual.firstinspires.org/2027/manual.pdf") ==
	      "https://frc-manual.firstinspires.org/2027/manual.pdf");
	CHECK(link_address_from("HTTPS://FRC.example.org/Manual.pdf") == "HTTPS://FRC.example.org/Manual.pdf");
	CHECK(link_address_from("  http://example.org/x\n") == "http://example.org/x");
	CHECK(link_address_from("firstinspires.org/resource-library") == "https://firstinspires.org/resource-library");
	CHECK(link_address_from("   ").error() == R::blank);
	for(const char* bad:
	    {"javascript:alert(1)", "file:///etc/passwd", "mailto:coach@example.org", "/documents", "documents/1",
	     "https://", "localhost", "https://example.org/a b", "https://example.org/\x01"})
	{
		INFO(bad);
		CHECK(link_address_from(bad).error() == R::not_web);
	}
	// "https://example.org/" is 20 bytes: 2,000 in all is kept, 2,001 refused.
	CHECK(link_address_from("https://example.org/" + std::string(1980, 'a')).has_value());
	CHECK(link_address_from("https://example.org/" + std::string(1981, 'a')).error() == R::too_long);
	CHECK(documents::address_sentence(R::blank) == "Enter the link's address.");
	CHECK(documents::address_sentence(R::not_web) == "Enter a web address, such as https://www.firstinspires.org.");
	CHECK(documents::address_sentence(R::too_long) == "An address can be at most 2,000 characters.");
}
