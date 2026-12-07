#include <catch2/catch_test_macros.hpp>

#include "media/request_limit.hpp"
#include "request_limit_guard.hpp"

TEST_CASE("request_limit_text says whole MB from 1 MB up and KB below, rounded down", "[request_limit]")
{
	CHECK(media::request_limit_text(51200LL * 1024) == "50 MB");
	CHECK(media::request_limit_text(50LL * 1024 * 1024 + 512LL * 1024) == "50 MB");
	CHECK(media::request_limit_text(128LL * 1024) == "128 KB");
	CHECK(media::request_limit_text(1024LL * 1024) == "1 MB");
	CHECK(media::request_limit_text(1024LL * 1024 - 1) == "1023 KB");
	CHECK(media::request_limit_text(1) == "1 KB");
	CHECK(media::request_limit_text(0) == "1 KB");
}

TEST_CASE("server_refused_sentence is built from the recorded size", "[request_limit]")
{
	test_support::request_limit_guard guard;

	media::set_max_request_bytes(20LL * 1024 * 1024);
	CHECK(media::server_refused_sentence("uploaded") ==
	      "That file is larger than the server accepts (20 MB). Nothing was uploaded.");
	media::set_max_request_bytes(128LL * 1024);
	CHECK(media::server_refused_sentence("attached") ==
	      "That file is larger than the server accepts (128 KB). Nothing was attached.");
}

TEST_CASE("request_limit_guard restores the recorded size", "[request_limit]")
{
	const auto before = media::max_request_bytes();
	{
		test_support::request_limit_guard guard;
		media::set_max_request_bytes(before + 1);
	}
	CHECK(media::max_request_bytes() == before);
}
