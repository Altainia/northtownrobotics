#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "temp_path.hpp"

// test_support::unique_temp_path: the one way a test names a scratch file or
// directory. ctest runs every TEST_CASE as its own process, concurrently, so a
// fixed name ("ntr-content-partial") is shared by every case that picks it,
// and one case's remove_all() deletes the tree another is reading.
TEST_CASE("unique_temp_path never repeats, and carries the process id", "[temp_path]")
{
	const auto a = test_support::unique_temp_path("ntr-content-partial");
	const auto b = test_support::unique_temp_path("ntr-content-partial");

	CHECK(a != b);
	CHECK(a.parent_path() == std::filesystem::temp_directory_path());
	const auto name = a.filename().string();
	CHECK(name.starts_with("ntr-content-partial-"));
	CHECK(name.find("-" + std::to_string(::getpid()) + "-") != std::string::npos);
}

TEST_CASE("every path unique_temp_path gave out is removed with the process", "[temp_path]")
{
	// Several callers create a directory and never remove it; a unique name
	// per run would leave one behind in /tmp every time. The helper removes
	// what it handed out when the process exits — remove_scratch() is that
	// exit step, callable here so the test can see it.
	const auto dir = test_support::unique_temp_path("ntr-temp-path-cleanup");
	std::filesystem::create_directories(dir / "nested");
	REQUIRE(std::filesystem::exists(dir));

	test_support::remove_scratch();
	CHECK_FALSE(std::filesystem::exists(dir));
}

namespace
{
	void touch(const std::filesystem::path& path)
	{
		std::ofstream{path} << "x";
	}

	// The next name unique_temp_path(stem) will hand out in this process: one
	// past `last`'s serial.
	std::filesystem::path next_after(const std::filesystem::path& last)
	{
		const auto name = last.filename().string();
		const auto dash = name.rfind('-');
		return last.parent_path() / (name.substr(0, dash + 1) + std::to_string(std::stoi(name.substr(dash + 1)) + 1));
	}
} // namespace

TEST_CASE("remove_scratch removes what a caller made from the path with a suffix", "[temp_path]")
{
	// "<path>.sqlite3", and SQLite's own "<path>.sqlite3-journal", are the
	// caller's and SQLite's names, never handed out themselves.
	const auto path  = test_support::unique_temp_path("ntr-temp-path-suffix");
	const auto plain = path.string();
	touch(plain + ".sqlite3");
	touch(plain + ".sqlite3-journal");
	touch(plain + "-wal");
	std::filesystem::create_directories(plain + ".d/nested");
	// Another serial's name that merely starts with this one: "-1" is not "-10".
	const auto other = plain + "0.sqlite3";
	touch(other);

	test_support::remove_scratch();
	CHECK_FALSE(std::filesystem::exists(plain + ".sqlite3"));
	CHECK_FALSE(std::filesystem::exists(plain + ".sqlite3-journal"));
	CHECK_FALSE(std::filesystem::exists(plain + "-wal"));
	CHECK_FALSE(std::filesystem::exists(plain + ".d"));
	CHECK(std::filesystem::exists(other));
	std::filesystem::remove(other);
}

TEST_CASE("a stale file at the next name, from a dead process with this pid, is removed at hand-out",
          "[temp_path]")
{
	const auto last  = test_support::unique_temp_path("ntr-temp-path-stale");
	const auto next  = next_after(last);
	const auto plain = next.string();
	touch(plain + ".sqlite3");
	touch(plain + ".sqlite3-journal");
	std::filesystem::create_directories(next / "nested");
	const auto other = plain + "0.sqlite3";
	touch(other);

	const auto given = test_support::unique_temp_path("ntr-temp-path-stale");
	REQUIRE(given == next);
	CHECK_FALSE(std::filesystem::exists(given));
	CHECK_FALSE(std::filesystem::exists(plain + ".sqlite3"));
	CHECK_FALSE(std::filesystem::exists(plain + ".sqlite3-journal"));
	CHECK(std::filesystem::exists(other));
	std::filesystem::remove(other);
}
