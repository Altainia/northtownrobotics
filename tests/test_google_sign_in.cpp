#include <Wt/Auth/OAuthService.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/Utils.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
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

	// The payload segment of a JWT: base64url, no padding.
	std::string base64url(const std::string& raw)
	{
		auto encoded = Wt::Utils::base64Encode(raw, false);
		for(auto& c: encoded)
		{
			if(c == '+')
			{
				c = '-';
			}
			else if(c == '/')
			{
				c = '_';
			}
		}
		while(!encoded.empty() && encoded.back() == '=')
		{
			encoded.pop_back();
		}
		return encoded;
	}

	Wt::Auth::OAuthAccessToken token_with_id_token(const std::string& id_token)
	{
		return Wt::Auth::OAuthAccessToken{"access", Wt::WDateTime{}, "", id_token};
	}

	std::string id_token_with_payload(const std::string& payload_json)
	{
		return base64url(R"({"alg":"none"})") + "." + base64url(payload_json) + ".";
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
	// The fresh proof's prompt=login reaches Google only in the redirect flow:
	// with a popup, Wt bakes the authorization URL into script inside
	// OAuthProcess's constructor, before the override exists.
	CHECK_FALSE(google->service().popupEnabled());
}

TEST_CASE("the test-only base points every Google endpoint at it")
{
	Wt::Test::WTestEnvironment env{"", config_with("http://127.0.0.1:9120/oauth2callback")};
	const auto google = auth::google_sign_in::from_config(std::string{"http://127.0.0.1:9122"});
	REQUIRE(google != nullptr);
	CHECK(google->service().authorizationEndpoint() == "http://127.0.0.1:9122/authorize");
	CHECK(google->service().tokenEndpoint() == "http://127.0.0.1:9122/token");
	CHECK(google->service().userInfoEndpoint() == "http://127.0.0.1:9122/userinfo");
}

TEST_CASE("a fresh process asks Google for a fresh sign-in, an ordinary one does not")
{
	Wt::Test::WTestEnvironment env{"", config_with("https://example.org/oauth2callback")};
	Wt::WApplication           app{env};
	const auto                 google = auth::google_sign_in::from_config(std::nullopt);
	REQUIRE(google != nullptr);

	const auto fresh = google->start(true);
	REQUIRE(fresh != nullptr);
	const auto fresh_url = auth::google_sign_in::authorization_request(*fresh);
	CHECK(fresh_url.starts_with("https://accounts.google.com/"));
	CHECK(fresh_url.find("prompt=login") != std::string::npos);
	CHECK(fresh_url.find("max_age=0") != std::string::npos);

	const auto ordinary = google->start(false);
	REQUIRE(ordinary != nullptr);
	const auto ordinary_url = auth::google_sign_in::authorization_request(*ordinary);
	CHECK(ordinary_url.starts_with("https://accounts.google.com/"));
	CHECK(ordinary_url.find("prompt=") == std::string::npos);
	CHECK(ordinary_url.find("max_age") == std::string::npos);
}

TEST_CASE("auth_time_of reads the ID token's auth_time claim")
{
	const auto token = token_with_id_token(id_token_with_payload(R"({"sub":"1234","auth_time":1765000000})"));
	const auto when  = auth::google_sign_in::auth_time_of(token);
	REQUIRE(when.has_value());
	CHECK(when->time_since_epoch() == std::chrono::seconds{1765000000});
}

TEST_CASE("auth_time_of decodes base64url, not only base64")
{
	// "??>" and "~~~" encode to characters only base64url spells ('-', '_').
	const auto token = token_with_id_token(
	    id_token_with_payload(R"({"note":"??>~~~??>~~~","sub":"x","auth_time":1765000001})"));
	REQUIRE(id_token_with_payload(R"({"note":"??>~~~??>~~~"})").find_first_of("-_") != std::string::npos);
	const auto when = auth::google_sign_in::auth_time_of(token);
	REQUIRE(when.has_value());
	CHECK(when->time_since_epoch() == std::chrono::seconds{1765000001});
}

TEST_CASE("auth_time_of answers nullopt for a malformed or incomplete ID token")
{
	for(const auto& id_token: {
	        std::string{},
	        std::string{"not-a-jwt"},
	        std::string{"a.b"},
	        std::string{"a.b.c.d"},
	        base64url(R"({"alg":"none"})") + ".%%%." ,
	        id_token_with_payload("not json"),
	        id_token_with_payload(R"(["auth_time",1765000000])"),
	        id_token_with_payload(R"({"sub":"1234"})"),
	        id_token_with_payload(R"({"auth_time":"1765000000"})"),
	        id_token_with_payload(R"({"auth_time":-5})"),
	        id_token_with_payload(R"({"auth_time":null})"),
	    })
	{
		CAPTURE(id_token);
		CHECK_FALSE(auth::google_sign_in::auth_time_of(token_with_id_token(id_token)).has_value());
	}
}
