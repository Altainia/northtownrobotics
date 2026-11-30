#include <catch2/catch_test_macros.hpp>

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
