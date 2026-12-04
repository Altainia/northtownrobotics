#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "text.hpp"
#include "temp_path.hpp"

// src/text.hpp — the utilities that used to exist two to eight times each, in
// nine files, in three spellings.
//
// Worth testing directly rather than only through the callers, because the
// consolidation moved the risk: before, a mistake in one copy of trim broke
// one screen; now it breaks every field a coach types, every task title, and
// every stored filename at once. These are the properties the old copies
// relied on without any of them asserting it.

TEST_CASE("trim takes whitespace off both ends and leaves the middle alone", "[text]")
{
	CHECK(text::trim("  hello  ") == "hello");
	CHECK(text::trim("hello") == "hello");
	CHECK(text::trim("\t\r\n hello \n\r\t") == "hello");
	CHECK(text::trim("") == "");
	CHECK(text::trim("   ") == "");

	// Interior whitespace survives: this trims, it does not normalise.
	CHECK(text::trim("  two  words  ") == "two  words");
}

TEST_CASE("trim covers every ASCII space, not just the four obvious ones", "[text]")
{
	// admin::trim used to strip only " \t\r\n" while site_url's copy used
	// std::isspace, which also takes \v and \f. Unified on the wider set, so
	// a field holding nothing but a vertical tab counts as blank on every
	// screen rather than on some of them.
	CHECK(text::trim("\v\fx\v\f") == "x");
	CHECK(text::is_blank("\v"));
	CHECK(text::is_blank("\f"));
}

TEST_CASE("is_blank is true for empty and for whitespace only", "[text]")
{
	CHECK(text::is_blank(""));
	CHECK(text::is_blank(" "));
	CHECK(text::is_blank("\t\n  \r"));
	CHECK_FALSE(text::is_blank("x"));
	CHECK_FALSE(text::is_blank("  x  "));
}

TEST_CASE("to_lower folds ASCII and touches nothing else", "[text]")
{
	CHECK(text::to_lower("MiXeD") == "mixed");
	CHECK(text::to_lower("already") == "already");
	CHECK(text::to_lower("") == "");

	// Digits and punctuation are left exactly as they are.
	CHECK(text::to_lower("A1-B_2.C") == "a1-b_2.c");

	// Bytes above ASCII are NOT touched. This is the property the old
	// std::tolower copies did not actually guarantee — tolower is
	// locale-dependent, and under a locale this process never sets today it
	// could start rewriting them. A display name is UTF-8, and folding one
	// byte of a multi-byte sequence would corrupt it.
	const std::string accented = "\xC3\x89t\xC3\xA9"; // "Été"
	CHECK(text::to_lower(accented) == accented);
}

TEST_CASE("iequals compares ASCII case-insensitively", "[text]")
{
	CHECK(text::iequals("Mechanical", "mechanical"));
	CHECK(text::iequals("HTTPS", "https"));
	CHECK(text::iequals("", ""));
	CHECK_FALSE(text::iequals("mechanical", "mechanicals"));
	CHECK_FALSE(text::iequals("electrical", "mechanical"));

	// Length is checked first, so a prefix is not a match.
	CHECK_FALSE(text::iequals("abc", "ab"));
}

TEST_CASE("istarts_with matches a case-insensitive prefix", "[text]")
{
	CHECK(text::istarts_with("HTTPS://x.org", "https://"));
	CHECK(text::istarts_with("http://x.org", "http://"));
	CHECK(text::istarts_with("anything", ""));
	CHECK_FALSE(text::istarts_with("ftp://x.org", "http://"));

	// A prefix longer than the subject cannot match.
	CHECK_FALSE(text::istarts_with("ht", "http://"));
}

TEST_CASE("join puts the separator between elements and never after the last", "[text]")
{
	const std::vector<std::string> three{"a", "b", "c"};
	CHECK(text::join(three, ", ") == "a, b, c");

	const std::vector<std::string> one{"only"};
	CHECK(text::join(one, ", ") == "only");

	const std::vector<std::string> none;
	CHECK(text::join(none, ", ") == "");

	// An empty element still gets a separator — it is a member of the list,
	// not an absence. The eight hand-written copies all behaved this way.
	const std::vector<std::string> with_empty{"a", "", "c"};
	CHECK(text::join(with_empty, "-") == "a--c");
}

TEST_CASE("join_with projects each element on the way out", "[text]")
{
	const std::vector<int> ids{1, 2, 3};
	CHECK(text::join_with(ids, ", ", [](int i) { return std::to_string(i * 10); }) == "10, 20, 30");
	CHECK(text::join_with(std::vector<int>{}, ", ", [](int i) { return std::to_string(i); }) == "");
}

TEST_CASE("join_and reads as a sentence list with no serial comma", "[text]")
{
	CHECK(text::join_and(std::vector<std::string>{}) == "");
	CHECK(text::join_and(std::vector<std::string>{"A"}) == "A");
	CHECK(text::join_and(std::vector<std::string>{"A", "B"}) == "A and B");
	CHECK(text::join_and(std::vector<std::string>{"A", "B", "C"}) == "A, B and C");
	CHECK(text::join_and(std::vector<std::string>{"A", "B", "C", "D"}) == "A, B, C and D");
}

TEST_CASE("slugify lowercases, collapses runs, and trims the edges", "[text]")
{
	CHECK(text::slugify("Hello World") == "hello-world");
	CHECK(text::slugify("  Leading and trailing  ") == "leading-and-trailing");
	CHECK(text::slugify("Lots---of___separators") == "lots-of-separators");
	CHECK(text::slugify("2024 Robot!") == "2024-robot");

	// Entirely punctuation slugifies to nothing, and both callers have to
	// handle that: media::filename_for refuses rather than producing a bare
	// ".png", which is a hidden file rather than a filename.
	CHECK(text::slugify("---") == "");
	CHECK(text::slugify("") == "");
}

TEST_CASE("read_file tells a missing file apart from an empty one", "[text]")
{
	const auto dir = test_support::unique_temp_path("ntr-text-test");
	std::filesystem::create_directories(dir);

	const auto missing = dir / "not-here.txt";
	std::filesystem::remove(missing);
	CHECK_FALSE(text::read_file(missing).has_value());

	const auto empty = dir / "empty.txt";
	{
		std::ofstream out{empty, std::ios::binary};
	}
	const auto read_empty = text::read_file(empty);
	REQUIRE(read_empty.has_value());
	CHECK(read_empty->empty());

	// The distinction the six hand-written copies could not make: five of
	// them took the default-constructed "" for both cases, so seed_loader and
	// manifest_writer reported "this JSON is malformed" for a file that was
	// never there.
	CHECK(text::read_file(missing).has_value() != read_empty.has_value());

	const auto content = dir / "content.bin";
	{
		std::ofstream out{content, std::ios::binary};
		out << std::string{"line one\nline two\n\0embedded", 26};
	}
	const auto read_content = text::read_file(content);
	REQUIRE(read_content.has_value());
	// Binary mode: an embedded NUL and the bytes after it both survive.
	CHECK(read_content->size() == 26);
	CHECK(read_content->substr(0, 8) == "line one");

	std::filesystem::remove_all(dir);
}

TEST_CASE("human_size names bytes under a kilobyte and one decimal place above", "[text]")
{
	CHECK(text::human_size(0) == "0 bytes");
	CHECK(text::human_size(1) == "1 byte");
	CHECK(text::human_size(1023) == "1023 bytes");
	CHECK(text::human_size(1024) == "1.0 KB");
	CHECK(text::human_size(1536) == "1.5 KB");
	CHECK(text::human_size(8 * 1024 * 1024) == "8.0 MB");
}
