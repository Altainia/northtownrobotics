#include <Wt/Dbo/Exception.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <optional>
#include <string>

#include "auth/google_returns.hpp"
#include "auth/google_sign_in.hpp"
#include "auth/user_db.hpp"
#include "google_config.hpp"

// The two resources the browser comes back from Google through
// (google_callback_resource, google_finish_resource), through the answers
// they build, and the finish step's second look at a waiting sign-in.

namespace
{
	struct cookies
	{
		std::map<std::string, std::string> jar;

		auth::cookie_lookup lookup() const
		{
			return [this](const std::string& name) -> const std::string* {
				const auto found = jar.find(name);
				return found == jar.end() ? nullptr : &found->second;
			};
		}
	};

	struct google_fixture
	{
		Wt::Test::WTestEnvironment            env{"", test_support::google_config_file()};
		std::unique_ptr<auth::google_sign_in> google{auth::google_sign_in::from_config(std::nullopt)};
		auth::google_returns                  returns;
	};

	bool has_cookie(const auth::google_http_answer& answer, const std::string& prefix)
	{
		for(const auto& cookie: answer.set_cookies)
		{
			if(cookie.starts_with(prefix))
			{
				return true;
			}
		}
		return false;
	}

	// An account linked to Google, set up with a password first.
	long long linked_member(auth::user_db& db, const std::string& name)
	{
		const auto created = db.create_user(name, name, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
		REQUIRE(
		  db.link_google(created->user_id, "a-fine-passphrase", {"sub-" + name, name + "@school.example"}).error ==
		  auth::credential_error::none);
		return created->user_id;
	}

	auth::google_returns::sign_in waiting(auth::user_db& db, long long id, const std::string& name,
	                                      std::string landing = "/members")
	{
		auth::google_returns::sign_in what;
		what.identity       = {"sub-" + name, name + "@school.example"};
		what.user_id        = id;
		what.event_baseline = db.latest_event_id();
		what.landing        = std::move(landing);
		return what;
	}
} // namespace

// ── The callback ──

TEST_CASE("the callback without a state, or with one that does not decode, is Wt's 400")
{
	google_fixture f;
	cookies        none;
	const auto     bare =
	  auth::google_callback_answer(*f.google, nullptr, nullptr, nullptr, none.lookup(), false, f.returns);
	CHECK(bare.status == 400);
	CHECK(bare.body.find("OAuth Authentication error") != std::string::npos);
	const std::string junk{"not-a-state"};
	CHECK(auth::google_callback_answer(*f.google, &junk, nullptr, nullptr, none.lookup(), false, f.returns).status ==
	      400);
}

TEST_CASE("the callback sends a code on to the press's process, for the browser holding that press's nonce")
{
	google_fixture    f;
	const std::string url   = "http://localhost:9120/?wtd=weak&request=resource";
	const auto        press = f.returns.begin("http://localhost:9120/members?wtd=weak", url);
	cookies           presser;
	presser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	const std::string state                                          = f.google->service().encodeState(url);
	const std::string code                                           = "the code";
	const auto        answer =
	  auth::google_callback_answer(*f.google, &state, &code, nullptr, presser.lookup(), false, f.returns);
	CHECK(answer.status == 302);
	CHECK(answer.location.starts_with("http://localhost:9120/?wtd=weak&request=resource&state="));
	CHECK(answer.location.ends_with("&code=the%20code"));
	// Forwarding spends nothing: the finish step takes the nonce.
	CHECK(answer.set_cookies.empty());
	CHECK(f.returns.outcome_of(press.handle) == auth::google_returns::outcome::waiting);
}

TEST_CASE("a code reaches no process from a browser without the press's nonce")
{
	// The takeover the final review found (C1): an attacker presses, sends
	// the victim the authorize address, and the victim's code would land in
	// the attacker's session. Only the presser's browser may carry it on.
	google_fixture    f;
	const std::string attacker_url = "http://localhost:9120/?wtd=attacker&request=resource";
	const std::string other_url    = "http://localhost:9120/?wtd=other&request=resource";
	const auto        attacker     = f.returns.begin("http://localhost:9120/members?wtd=A", attacker_url);
	const auto        other        = f.returns.begin("http://localhost:9120/members?wtd=O", other_url);
	const std::string state        = f.google->service().encodeState(attacker_url);
	const std::string code         = "the victim's code";

	SECTION("no nonce at all")
	{
		cookies    victim;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, victim.lookup(), false, f.returns);
		CHECK(answer.status == 302);
		CHECK(answer.location == "/members");
		CHECK(answer.location.find("code") == std::string::npos);
	}
	SECTION("another press's nonce, under this press's cookie name")
	{
		cookies victim;
		victim.jar[auth::google_nonce_cookie_name(attacker.handle, false)] = other.nonce;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, victim.lookup(), false, f.returns);
		CHECK(answer.location == "/members");
	}
	SECTION("another press's own cookie")
	{
		cookies victim;
		victim.jar[auth::google_nonce_cookie_name(other.handle, false)] = other.nonce;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, victim.lookup(), false, f.returns);
		CHECK(answer.location == "/members");
	}
	SECTION("a state that names no press, the nonce of some press presented")
	{
		const std::string stray = f.google->service().encodeState("http://localhost:9120/?wtd=gone&request=resource");
		cookies           victim;
		victim.jar[auth::google_nonce_cookie_name(attacker.handle, false)] = attacker.nonce;
		const auto answer =
		  auth::google_callback_answer(*f.google, &stray, &code, nullptr, victim.lookup(), false, f.returns);
		CHECK(answer.location == "/members");
	}
	SECTION("the secure cookie name over HTTPS, the plain one presented")
	{
		cookies victim;
		victim.jar[auth::google_nonce_cookie_name(attacker.handle, false)] = attacker.nonce;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, victim.lookup(), true, f.returns);
		CHECK(answer.location == "/members");
	}
	// Nothing touched either press.
	CHECK(f.returns.outcome_of(attacker.handle) == auth::google_returns::outcome::waiting);
	CHECK(f.returns.outcome_of(other.handle) == auth::google_returns::outcome::waiting);
}

TEST_CASE("google_returns::holds answers the nonce of a live press and spends nothing")
{
	auth::google_returns returns;
	const auto           start = auth::google_returns::clock::now();
	const auto           press = returns.begin("http://localhost/members", "http://localhost/?wtd=x", {}, start);
	CHECK(returns.holds(press.handle, press.nonce, start));
	CHECK(returns.holds(press.handle, press.nonce, start));
	CHECK_FALSE(returns.holds(press.handle, "", start));
	CHECK_FALSE(returns.holds(press.handle, press.nonce + "0", start));
	CHECK_FALSE(returns.holds("0000000000000000", press.nonce, start));
	CHECK_FALSE(
	  returns.holds(press.handle, press.nonce, start + auth::google_returns::lifetime + std::chrono::seconds{1}));
}

TEST_CASE("a cancel goes back only to the press its state names, for the browser holding that press's nonce")
{
	google_fixture    f;
	const std::string victim_url   = "http://localhost:9120/?wtd=victim&request=resource";
	const std::string attacker_url = "http://localhost:9120/?wtd=attacker&request=resource";
	const auto        victim       = f.returns.begin("http://localhost:9120/claim/t?wtd=V", victim_url);
	const auto        attacker     = f.returns.begin("http://localhost:9120/members?wtd=A", attacker_url);
	const std::string denied       = "access_denied";

	// A cross-site link carrying the attacker's own state, opened in the
	// victim's browser: the victim's press is untouched, and the browser is
	// never sent into the attacker's session.
	cookies victim_browser;
	victim_browser.jar[auth::google_nonce_cookie_name(victim.handle, false)] = victim.nonce;
	const std::string attacker_state = f.google->service().encodeState(attacker_url);
	const auto        forged         = auth::google_callback_answer(*f.google, &attacker_state, nullptr, &denied,
	                                                                victim_browser.lookup(), false, f.returns);
	CHECK(forged.status == 302);
	CHECK(forged.location == "/members");
	CHECK(f.returns.outcome_of(victim.handle) == auth::google_returns::outcome::waiting);
	CHECK(f.returns.outcome_of(attacker.handle) == auth::google_returns::outcome::waiting);

	// The victim's own cancel: back to the victim's page, marked cancelled.
	const std::string victim_state = f.google->service().encodeState(victim_url);
	const auto        own          = auth::google_callback_answer(*f.google, &victim_state, nullptr, &denied,
	                                                              victim_browser.lookup(), false, f.returns);
	CHECK(own.location == "http://localhost:9120/claim/t?wtd=V");
	CHECK(f.returns.outcome_of(victim.handle) == auth::google_returns::outcome::cancelled);
}

TEST_CASE("two tabs pressing at once keep their own cancels")
{
	google_fixture    f;
	const std::string url_a = "http://localhost:9120/?wtd=a&request=resource";
	const std::string url_b = "http://localhost:9120/?wtd=b&request=resource";
	const auto        a     = f.returns.begin("http://localhost:9120/members?wtd=A", url_a);
	const auto        b     = f.returns.begin("http://localhost:9120/claim/x?wtd=B", url_b);
	cookies           browser;
	browser.jar[auth::google_nonce_cookie_name(a.handle, false)] = a.nonce;
	browser.jar[auth::google_nonce_cookie_name(b.handle, false)] = b.nonce;

	const std::string error   = "server_error";
	const std::string state_a = f.google->service().encodeState(url_a);
	const auto        answer =
	  auth::google_callback_answer(*f.google, &state_a, nullptr, &error, browser.lookup(), false, f.returns);
	CHECK(answer.location == "http://localhost:9120/members?wtd=A");
	CHECK(f.returns.outcome_of(a.handle) == auth::google_returns::outcome::failed);
	CHECK(f.returns.outcome_of(b.handle) == auth::google_returns::outcome::waiting);
}

// ── The finish step ──

TEST_CASE("the finish step signs in only the browser holding the press's nonce")
{
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/members", "state");
	f.returns.ready(press.handle, waiting(db, id, "alice", "/tasks"));

	// Without the nonce: nothing taken, /members, the nonce cleared, a notice.
	cookies     stranger;
	std::string handle  = press.handle;
	const auto  refused = auth::google_finish_answer(db, &handle, stranger.lookup(), true, f.returns);
	CHECK(refused.status == 302);
	CHECK(refused.location == "/members");
	CHECK_FALSE(has_cookie(refused, "__Host-northtown_session="));
	CHECK(has_cookie(refused, "__Host-northtown_google_" + press.handle + "=;"));

	// With it: a sign-in cookie for this account, its own browser id, the
	// landing page.
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, true)] = press.nonce;
	const auto signed_in = auth::google_finish_answer(db, &handle, browser.lookup(), true, f.returns);
	CHECK(signed_in.status == 302);
	CHECK(signed_in.location == "/tasks");
	CHECK(has_cookie(signed_in, "__Host-northtown_session="));
	CHECK(has_cookie(signed_in, "__Host-northtown_browser="));
	std::string raw;
	for(const auto& cookie: signed_in.set_cookies)
	{
		if(cookie.starts_with("__Host-northtown_session="))
		{
			raw = cookie.substr(std::string{"__Host-northtown_session="}.size());
			raw = raw.substr(0, raw.find(';'));
		}
	}
	auth::session_data verified;
	REQUIRE(db.verify_session_token(raw, verified));
	CHECK(verified.user_id == id);

	// Taken once.
	const auto again = auth::google_finish_answer(db, &handle, browser.lookup(), true, f.returns);
	CHECK(again.location == "/members");
	CHECK_FALSE(has_cookie(again, "__Host-northtown_session="));
}

TEST_CASE("the finish step's address is encoded")
{
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/members", "state");
	f.returns.ready(press.handle, waiting(db, id, "alice", "/admin/accounts/find/O Briené"));
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	std::string handle                                               = press.handle;
	const auto  answer = auth::google_finish_answer(db, &handle, browser.lookup(), false, f.returns);
	CHECK(answer.location == "/admin/accounts/find/O%20Brien%C3%A9");
}

TEST_CASE("the finish step looks again: an account unlinked since is told so, and not signed in")
{
	auth::user_db db{":memory:"};
	const auto    id   = linked_member(db, "alice");
	const auto    what = waiting(db, id, "alice");
	REQUIRE(db.unlink_google(id, "", "", "a-fine-passphrase").error == auth::credential_error::none);
	const auto again = auth::recheck_google_sign_in(db, what);
	CHECK_FALSE(again.who.has_value());
	CHECK(again.refusal == auth::google_returns::notice::not_linked);
}

TEST_CASE("the finish step looks again: an account removed since is not signed in")
{
	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    id    = linked_member(db, "alice");
	const auto    what  = waiting(db, id, "alice");
	REQUIRE(db.remove_user(id, auth::actor::user(admin)) == auth::admin_error::none);
	CHECK_FALSE(auth::recheck_google_sign_in(db, what).who.has_value());
}

TEST_CASE("the finish step looks again: a password change or a role change since refuses it")
{
	SECTION("password changed, which ends every other sign-in")
	{
		auth::user_db db{":memory:"};
		const auto    id   = linked_member(db, "alice");
		const auto    what = waiting(db, id, "alice");
		REQUIRE(db.change_password(id, "", "", "a-fine-passphrase", "another-fine-passphrase").error ==
		        auth::change_password_error::none);
		const auto again = auth::recheck_google_sign_in(db, what);
		CHECK_FALSE(again.who.has_value());
		CHECK(again.refusal == auth::google_returns::notice::failed);
	}
	SECTION("demoted")
	{
		auth::user_db db{":memory:"};
		const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
		const auto    id    = linked_member(db, "alice");
		REQUIRE(db.change_role(id, auth::role::mentor, auth::actor::user(admin)) == auth::admin_error::none);
		const auto what = waiting(db, id, "alice");
		REQUIRE(db.change_role(id, auth::role::parent, auth::actor::user(admin)) == auth::admin_error::none);
		CHECK_FALSE(auth::recheck_google_sign_in(db, what).who.has_value());
	}
	SECTION("nothing changed: signed in")
	{
		auth::user_db db{":memory:"};
		const auto    id    = linked_member(db, "alice");
		const auto    what  = waiting(db, id, "alice");
		const auto    again = auth::recheck_google_sign_in(db, what);
		REQUIRE(again.who.has_value());
		CHECK(again.who->user_id == id);
	}
}

TEST_CASE("a refused finish leaves the landing page a notice to say why")
{
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/members", "state");
	f.returns.ready(press.handle, waiting(db, id, "alice"));
	REQUIRE(db.unlink_google(id, "", "", "a-fine-passphrase").error == auth::credential_error::none);
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	std::string handle                                               = press.handle;
	const auto  answer = auth::google_finish_answer(db, &handle, browser.lookup(), false, f.returns);
	CHECK(answer.location == "/members");
	CHECK_FALSE(has_cookie(answer, "northtown_session="));
	std::string token;
	for(const auto& cookie: answer.set_cookies)
	{
		if(cookie.starts_with("northtown_google_said="))
		{
			token = cookie.substr(std::string{"northtown_google_said="}.size());
			token = token.substr(0, token.find(';'));
		}
	}
	CHECK(f.returns.told(token)->what == auth::google_returns::notice::not_linked);
}

TEST_CASE("a claim's finish leaves the landing page its one-shot notice")
{
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/claim/x", "state");
	auto           what  = waiting(db, id, "alice");
	what.claimed         = true;
	f.returns.ready(press.handle, what);
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	std::string handle                                               = press.handle;
	const auto  answer = auth::google_finish_answer(db, &handle, browser.lookup(), false, f.returns);
	CHECK(answer.location == "/members");
	CHECK(has_cookie(answer, "northtown_session="));
	std::string token;
	for(const auto& cookie: answer.set_cookies)
	{
		if(cookie.starts_with("northtown_google_said="))
		{
			token = cookie.substr(std::string{"northtown_google_said="}.size());
			token = token.substr(0, token.find(';'));
		}
	}
	CHECK(f.returns.told(token)->what == auth::google_returns::notice::set_up);
}

// ── A press from another browser (login CSRF, 2026-12-09) ──

namespace
{
	std::string notice_token(const auth::google_http_answer& answer)
	{
		for(const auto& cookie: answer.set_cookies)
		{
			if(cookie.starts_with("northtown_google_said="))
			{
				auto token = cookie.substr(std::string{"northtown_google_said="}.size());
				return token.substr(0, token.find(';'));
			}
		}
		return {};
	}
} // namespace

TEST_CASE("a code from a browser other than the one that loaded the page reaches no process")
{
	// A forged post into the attacker's own Wt session presses Link (or a
	// claim's Google) from the victim's browser: the nonce is set in the
	// victim's browser, which comes back holding it. The press was bound to
	// the browser of the session that pressed, and the victim's is another.
	google_fixture    f;
	const std::string url       = "http://localhost:9120/?wtd=attacker&request=resource";
	const std::string attackers = std::string(64, 'a');
	const std::string victims   = std::string(64, 'b');
	const auto press = f.returns.begin("http://localhost:9120/account/google/link?wtd=attacker", url, attackers);
	const std::string state = f.google->service().encodeState(url);
	const std::string code  = "the victim's code";

	SECTION("another browser: refused, the press forgotten, and said")
	{
		cookies victim;
		victim.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
		victim.jar["northtown_browser"]                                 = victims;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, victim.lookup(), false, f.returns);
		CHECK(answer.status == 302);
		CHECK(answer.location == "/members");
		CHECK(has_cookie(answer, "northtown_google_" + press.handle + "=;"));
		CHECK_FALSE(f.returns.handle_for_state(url).has_value());
		const auto heard = f.returns.told(notice_token(answer));
		REQUIRE(heard.has_value());
		CHECK(heard->what == auth::google_returns::notice::other_browser);
	}
	SECTION("no browser id at all: refused")
	{
		cookies victim;
		victim.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, victim.lookup(), false, f.returns);
		CHECK(answer.location == "/members");
		CHECK_FALSE(f.returns.handle_for_state(url).has_value());
	}
	SECTION("a cancel from another browser goes nowhere near the pressing page")
	{
		cookies victim;
		victim.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
		victim.jar["northtown_browser"]                                 = victims;
		const std::string error                                         = "access_denied";
		const auto        answer =
		  auth::google_callback_answer(*f.google, &state, nullptr, &error, victim.lookup(), false, f.returns);
		CHECK(answer.location == "/members");
		CHECK_FALSE(f.returns.handle_for_state(url).has_value());
	}
	SECTION("the browser that pressed: carried on as before")
	{
		cookies presser;
		presser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
		presser.jar["northtown_browser"]                                 = attackers;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, presser.lookup(), false, f.returns);
		CHECK(answer.location.starts_with("http://localhost:9120/?wtd=attacker&request=resource&state="));
		CHECK(answer.set_cookies.empty());
	}
	SECTION("over HTTPS the browser id is read under its __Host- name")
	{
		cookies presser;
		presser.jar[auth::google_nonce_cookie_name(press.handle, true)] = press.nonce;
		presser.jar["__Host-northtown_browser"]                         = attackers;
		const auto answer =
		  auth::google_callback_answer(*f.google, &state, &code, nullptr, presser.lookup(), true, f.returns);
		CHECK(answer.location.starts_with("http://localhost:9120/?wtd=attacker&request=resource&state="));
	}
}

// ── The press handle is never trusted (fix round 3) ──

TEST_CASE("a press that is not exactly sixteen lowercase hex characters sets no cookie at all")
{
	google_fixture f;
	auth::user_db  db{":memory:"};
	cookies        browser;
	for(const std::string press:
	    {std::string{"x\r\nSet-Cookie: evil=1"}, std::string{"0123456789abcdef\r\n"},
	     std::string{"0123456789abc;ef"}, std::string{"0123456789abc=ef"}, std::string{"0123456789abc ef"},
	     std::string{"0123456789abcde"}, std::string{"0123456789abcdef0"}, std::string{"0123456789ABCDEF"},
	     std::string{"0123456789abcdeg"}})
	{
		CAPTURE(press);
		const auto answer = auth::google_finish_answer(db, &press, browser.lookup(), true, f.returns);
		CHECK(answer.status == 302);
		CHECK(answer.location == "/members");
		CHECK(answer.set_cookies.empty());
	}
}

TEST_CASE("a cancel clears its press's nonce cookie")
{
	google_fixture    f;
	const std::string url   = "http://localhost:9120/?wtd=a&request=resource";
	const auto        press = f.returns.begin("http://localhost:9120/members?wtd=A", url);
	cookies           browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	const std::string denied                                         = "access_denied";
	const std::string state                                          = f.google->service().encodeState(url);
	const auto        answer =
	  auth::google_callback_answer(*f.google, &state, nullptr, &denied, browser.lookup(), false, f.returns);
	CHECK(answer.location == "http://localhost:9120/members?wtd=A");
	CHECK(has_cookie(answer, "northtown_google_" + press.handle + "=;"));
}

TEST_CASE("a refused cookie is logged by its name alone, never its value, and on one line")
{
	const Wt::Http::Cookie bad{"northtown_google_\r\nSet-Cookie: evil", "the-secret-nonce"};
	const auto             line = auth::refused_cookie_note(bad);
	CHECK(line.find("the-secret-nonce") == std::string::npos);
	CHECK(line.find("northtown_google_") != std::string::npos);
	CHECK(line.find('\r') == std::string::npos);
	CHECK(line.find('\n') == std::string::npos);

	const Wt::Http::Cookie long_name{std::string(500, 'a'), "v"};
	CHECK(auth::refused_cookie_note(long_name).size() < 200);
}

// ── The re-check's baseline and the mint (Task 3 round-2 re-review, minor 4) ──

TEST_CASE("the answer's baseline is taken before its sign-in, so a change between the two refuses the finish")
{
	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    id    = linked_member(db, "alice");
	// A coach demotes Alice while the answer is being handled, after the
	// baseline and before the answer's own sign-in reads the account.
	auth::google_candidate_between_for_test = [&] {
		REQUIRE(db.change_role(id, auth::role::parent, auth::actor::user(admin)) == auth::admin_error::none);
	};
	const auto candidate                    = auth::google_candidate_for(db, {"sub-alice", "alice@school.example"});
	auth::google_candidate_between_for_test = nullptr;
	REQUIRE(candidate.has_value());
	CHECK(candidate->who.user_id == id);

	auth::google_returns::sign_in what;
	what.identity       = {"sub-alice", "alice@school.example"};
	what.user_id        = id;
	what.event_baseline = candidate->event_baseline;
	what.landing        = "/members";
	CHECK_FALSE(auth::recheck_google_sign_in(db, what).who.has_value());
}

TEST_CASE("an unlinked Google account has no candidate")
{
	auth::user_db db{":memory:"};
	linked_member(db, "alice");
	CHECK_FALSE(auth::google_candidate_for(db, {"sub-nobody", "nobody@school.example"}).has_value());
}

TEST_CASE("the finish step re-checks and mints in one immediate transaction")
{
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/members", "state");
	f.returns.ready(press.handle, waiting(db, id, "alice"));

	bool in_one_write                          = false;
	auth::google_finish_after_recheck_for_test = [&] {
		in_one_write = db.in_transaction() && db.last_transaction_was_immediate();
	};
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, true)] = press.nonce;
	std::string handle                                              = press.handle;
	const auto  signed_in = auth::google_finish_answer(db, &handle, browser.lookup(), true, f.returns);
	auth::google_finish_after_recheck_for_test = nullptr;
	CHECK(has_cookie(signed_in, "__Host-northtown_session="));
	CHECK(in_one_write);
	CHECK_FALSE(db.in_transaction());
}

TEST_CASE("a finish step that cannot get the write lock lands on /members saying it failed")
{
	// SQLITE_BUSY at BEGIN IMMEDIATE throws; the press is spent, so the
	// person must be told (Task 5 review, minor 4).
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/members", "state");
	f.returns.ready(press.handle, waiting(db, id, "alice", "/tasks"));
	auth::google_finish_after_recheck_for_test = [] { throw Wt::Dbo::Exception("database is locked"); };
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	std::string handle                                               = press.handle;
	const auto  answer = auth::google_finish_answer(db, &handle, browser.lookup(), false, f.returns);
	auth::google_finish_after_recheck_for_test = nullptr;
	CHECK(answer.status == 302);
	CHECK(answer.location == "/members");
	CHECK_FALSE(has_cookie(answer, "northtown_session="));
	std::string token;
	for(const auto& cookie: answer.set_cookies)
	{
		if(cookie.starts_with("northtown_google_said="))
		{
			token = cookie.substr(std::string{"northtown_google_said="}.size());
			token = token.substr(0, token.find(';'));
		}
	}
	const auto heard = f.returns.told(token);
	REQUIRE(heard.has_value());
	CHECK(heard->what == auth::google_returns::notice::failed);
	CHECK_FALSE(db.in_transaction());
}

TEST_CASE("a refused finish hands the pressing tab's return page to the landing page")
{
	// The tab was sent to sign in from /tasks/timeline; the finish refuses
	// (the account changed after Google answered). The new Wt session lands
	// on /members, and its notice carries the page back, so the next sign-in
	// as the same account returns there.
	google_fixture f;
	auth::user_db  db{":memory:"};
	const auto     id    = linked_member(db, "alice");
	const auto     press = f.returns.begin("http://localhost/members", "state");
	auto           what  = waiting(db, id, "alice");
	what.kept            = {"/tasks/timeline", id};
	f.returns.ready(press.handle, what);
	REQUIRE(db.unlink_google(id, "", "", "a-fine-passphrase").error == auth::credential_error::none);
	cookies browser;
	browser.jar[auth::google_nonce_cookie_name(press.handle, false)] = press.nonce;
	std::string handle                                               = press.handle;
	const auto  answer = auth::google_finish_answer(db, &handle, browser.lookup(), false, f.returns);
	CHECK(answer.location == "/members");
	CHECK_FALSE(has_cookie(answer, "northtown_session="));
	std::string token;
	for(const auto& cookie: answer.set_cookies)
	{
		if(cookie.starts_with("northtown_google_said="))
		{
			token = cookie.substr(std::string{"northtown_google_said="}.size());
			token = token.substr(0, token.find(';'));
		}
	}
	const auto heard = f.returns.told(token);
	REQUIRE(heard.has_value());
	CHECK(heard->what == auth::google_returns::notice::not_linked);
	CHECK(heard->back.path == "/tasks/timeline");
	CHECK(heard->back.user_id == id);
}
