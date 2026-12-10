#include <Wt/Auth/OAuthService.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <optional>
#include <string>

#include "auth/google_sign_in.hpp"
#include "google_config.hpp"

namespace
{
	std::string config_with(const std::string& redirect_endpoint)
	{
		return test_support::google_config_file(redirect_endpoint);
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
	const auto                 google = auth::google_sign_in::from_config(std::nullopt);
	REQUIRE(google != nullptr);
	// Google comes back to the configured path, where the site's own
	// callback answers; Wt's resource sits beneath it, unused.
	CHECK(google->callback_path() == "/oauth2callback");
	CHECK(google->finish_path() == "/oauth2callback/finish");
	CHECK(google->service().redirectEndpoint() == "https://example.org/oauth2callback");
	CHECK(google->service().redirectEndpointPath() == "/oauth2callback/wt");
	CHECK(google->service().authorizationEndpoint().starts_with("https://accounts.google.com/"));
	// The redirect flow, never Wt's popup: the popup's start is
	// implementJavaScript, which CLAUDE.md's JSlot hazard says does not
	// survive a progressive page load.
	CHECK_FALSE(google->service().popupEnabled());
}

TEST_CASE("the test-only base points every Google endpoint at it")
{
	Wt::Test::WTestEnvironment env{"", config_with("http://127.0.0.1:9120/oauth2callback")};
	const auto                 google = auth::google_sign_in::from_config(std::string{"http://127.0.0.1:9123"});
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
	for(const auto* base:
	    {"http://127.0.0.1:9123", "http://localhost:9123", "http://localhost", "http://127.0.0.1/"})
	{
		CAPTURE(base);
		CHECK(auth::is_local_test_base(base));
	}
	for(const auto* base:
	    {"https://evil.example", "http://127.0.0.1.evil.example", "http://localhost.evil.example:1",
	     "http://localhost@evil.example", "http://evil.example@127.0.0.1", "localhost:9123", "ftp://localhost",
	     "http://", "http://127.0.0.2:9123", "http://[::1]:9123", ""})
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

TEST_CASE("Google stays off while Wt would log what Google answers")
{
	// Wt's Auth.OidcService logs the userinfo body (the Google account id and
	// email) at INFO, and an ID token it cannot read at ERROR: the server's
	// log-config must leave the category out (wt_config.template.xml).
	Wt::Test::WTestEnvironment env{"",
	                               test_support::google_config_file("https://example.org/oauth2callback", false)};
	CHECK(auth::google_sign_in::from_config(std::nullopt) == nullptr);
}

TEST_CASE("the committed template leaves Wt's OIDC logging out")
{
	Wt::Test::WTestEnvironment env{"", std::string{NTR_SOURCE_DIR} + "/wt_config.template.xml"};
	CHECK(auth::google_logging_is_quiet());
}

TEST_CASE("Google stays off while Wt's HTTP client logs at debug")
{
	// Http.Client logs each response body at debug, the token exchange's ID
	// token (the Google account id and email) among them.
	const auto path = test_support::unique_temp_path("ntr-google-debug").string() + ".xml";
	{
		std::ofstream out{path};
		out << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		       "<server><application-settings location=\"*\">\n"
		       "<log-config>* -*:Auth.OidcService</log-config>\n"
		       "<properties>\n"
		       "<property name=\"google-oauth2-client-id\">test-client</property>\n"
		       "<property name=\"google-oauth2-client-secret\">test-secret</property>\n"
		       "<property name=\"google-oauth2-redirect-endpoint\">https://example.org/oauth2callback</property>\n"
		       "</properties></application-settings></server>\n";
	}
	Wt::Test::WTestEnvironment env{"", path};
	CHECK_FALSE(auth::google_logging_is_quiet());
	CHECK(auth::google_sign_in::from_config(std::nullopt) == nullptr);
}

TEST_CASE("startup with Google off warns once, naming how many accounts sign in only with Google")
{
	CHECK_FALSE(auth::google_off_warning(0).has_value());
	const auto one = auth::google_off_warning(1);
	REQUIRE(one.has_value());
	CHECK(one->find("1 account signs in only with Google") != std::string::npos);
	const auto three = auth::google_off_warning(3);
	REQUIRE(three.has_value());
	CHECK(three->find("3 accounts sign in only with Google") != std::string::npos);
	CHECK(three->find("claim link") != std::string::npos);
	// A reset never adds a password, so it is no remedy (the final review's I1).
	CHECK(three->find("reset") == std::string::npos);
	// One line.
	CHECK(three->find('\n') == std::string::npos);
}

TEST_CASE("google_error_code names Google's error and nothing else")
{
	CHECK(auth::google_error_code("Wt.Auth.OAuthService.invalid_client") == "invalid_client");
	CHECK(auth::google_error_code("Wt.Auth.OAuthService.badresponse") == "badresponse");
	CHECK(auth::google_error_code("Wt.Auth.OAuthService.invalid-state") == "invalid-state");
	CHECK(auth::google_error_code("") == "unknown");
	CHECK(auth::google_error_code("Wt.Auth.OAuthService.") == "unknown");
	CHECK(auth::google_error_code("Wt.Auth.OAuthService.bad\ncode") == "unknown");
	CHECK(auth::google_error_code("Wt.Auth.OAuthService.someone@example.org") == "unknown");
	CHECK(auth::google_error_code("Wt.Auth.OAuthService." + std::string(41, 'a')) == "unknown");
	CHECK(auth::google_error_code("invalid_grant") == "invalid_grant");
}
