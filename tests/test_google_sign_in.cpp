#include <Wt/Auth/OAuthService.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <optional>
#include <string>

#include "auth/google_sign_in.hpp"
#include "temp_path.hpp"

namespace
{
	// A wt_config.xml holding the three google-oauth2 settings, for a
	// WTestEnvironment whose WServer reads them as the real server does.
	std::string config_with(const std::string& redirect_endpoint)
	{
		const auto path = test_support::unique_temp_path("ntr-google-config").string() + ".xml";
		std::ofstream out{path};
		out << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		       "<server><application-settings location=\"*\"><properties>\n"
		       "<property name=\"google-oauth2-client-id\">test-client</property>\n"
		       "<property name=\"google-oauth2-client-secret\">test-secret</property>\n"
		       "<property name=\"google-oauth2-redirect-endpoint\">"
		    << redirect_endpoint
		    << "</property>\n"
		       "</properties></application-settings></server>\n";
		return path;
	}
} // namespace

TEST_CASE("from_config is null when the google-oauth2 settings are absent")
{
	Wt::Test::WTestEnvironment env;
	CHECK(auth::google_sign_in::from_config(std::nullopt) == nullptr);
}

TEST_CASE("from_config is null when the redirect endpoint's path is the application root")
{
	// Wt would deploy its callback resource at "/", over the application, and
	// every Google sign-in would crash its session (altinf's startup guard).
	for(const auto* endpoint: {"https://example.org/", "https://example.org"})
	{
		CAPTURE(endpoint);
		Wt::Test::WTestEnvironment env{"", config_with(endpoint)};
		CHECK(auth::google_sign_in::from_config(std::nullopt) == nullptr);
	}
}

TEST_CASE("from_config builds the service with a distinct redirect path, with no popup")
{
	Wt::Test::WTestEnvironment env{"", config_with("https://example.org/oauth2callback")};
	const auto google = auth::google_sign_in::from_config(std::nullopt);
	REQUIRE(google != nullptr);
	CHECK(google->service().redirectEndpointPath() == "/oauth2callback");
	CHECK(google->service().authorizationEndpoint().starts_with("https://accounts.google.com/"));
	// The redirect flow, never Wt's popup: the popup's start is
	// implementJavaScript, which CLAUDE.md's JSlot hazard says does not
	// survive a progressive page load.
	CHECK_FALSE(google->service().popupEnabled());
}

TEST_CASE("the test-only base points every Google endpoint at it")
{
	Wt::Test::WTestEnvironment env{"", config_with("http://127.0.0.1:9120/oauth2callback")};
	const auto google = auth::google_sign_in::from_config(std::string{"http://127.0.0.1:9123"});
	REQUIRE(google != nullptr);
	CHECK(google->service().authorizationEndpoint() == "http://127.0.0.1:9123/authorize");
	CHECK(google->service().tokenEndpoint() == "http://127.0.0.1:9123/token");
	CHECK(google->service().userInfoEndpoint() == "http://127.0.0.1:9123/userinfo");
}

TEST_CASE("start makes a process for the current application")
{
	Wt::Test::WTestEnvironment env{"", config_with("https://example.org/oauth2callback")};
	Wt::WApplication           app{env};
	const auto                 google = auth::google_sign_in::from_config(std::nullopt);
	REQUIRE(google != nullptr);
	const auto process = google->start();
	REQUIRE(process != nullptr);
	CHECK(process->scope() == google->service().authenticationScope());
}

TEST_CASE("the test-only base is honored only on this machine")
{
	for(const auto* base: {"http://127.0.0.1:9123", "http://localhost:9123", "http://localhost", "http://127.0.0.1/"})
	{
		CAPTURE(base);
		CHECK(auth::is_local_test_base(base));
	}
	for(const auto* base: {"https://evil.example", "http://127.0.0.1.evil.example", "http://localhost.evil.example:1",
	                       "http://localhost@evil.example", "http://evil.example@127.0.0.1", "localhost:9123",
	                       "ftp://localhost", "http://", "http://127.0.0.2:9123", "http://[::1]:9123", ""})
	{
		CAPTURE(base);
		CHECK_FALSE(auth::is_local_test_base(base));
	}
}

TEST_CASE("a test-only base naming another host leaves Google off")
{
	// A stray NORTHTOWN_E2E_GOOGLE_BASE in production would send the token
	// exchange, the client secret with it, to that host.
	Wt::Test::WTestEnvironment env{"", config_with("https://example.org/oauth2callback")};
	CHECK(auth::google_sign_in::from_config(std::string{"https://evil.example"}) == nullptr);
}
