#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "actor_check_fixture.hpp"
#include "auth/google_sign_in.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/mail_service.hpp"
#include "google_config.hpp"
#include "temp_path.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/sign_in_methods.hpp"

// My account's ways in: the Signing in card's rows, and linking, unlinking
// and removing, each proved by the current password (spec
// 2026-12-08-google-sign-in, revised: Google is never a proof).

namespace
{
	using namespace std::chrono_literals;

	constexpr auto password = "a-fine-passphrase";

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget == nullptr)
		{
			return nullptr;
		}
		if(widget->id() == id)
		{
			return widget;
		}
		for(auto* const child: widget->children())
		{
			if(auto* const found = find_by_id(child, id))
			{
				return found;
			}
		}
		return nullptr;
	}

	// The text of every WText under `root`, in order, one per line.
	void texts_of(const Wt::WWidget* root, std::string& out)
	{
		if(const auto* const text = dynamic_cast<const Wt::WText*>(root))
		{
			out += text->text().toUTF8() + "\n";
		}
		if(const auto* const anchor = dynamic_cast<const Wt::WAnchor*>(root))
		{
			out += anchor->text().toUTF8() + "\n";
		}
		if(const auto* const button = dynamic_cast<const Wt::WPushButton*>(root))
		{
			out += button->text().toUTF8() + "\n";
		}
		for(const auto* const child: root->children())
		{
			texts_of(child, out);
		}
	}

	std::string texts(const Wt::WWidget* root)
	{
		std::string out;
		texts_of(root, out);
		return out;
	}

	// What a short button says to the eye and to a screen reader.
	std::string short_label(std::string_view shown, std::string_view rest)
	{
		return std::string{shown} + "<span class=\"visually-hidden\"> " + std::string{rest} + "</span>";
	}

	bool contains(const std::string& haystack, std::string_view needle)
	{
		return haystack.find(needle) != std::string::npos;
	}

	mail::config unreachable_mail()
	{
		mail::config cfg;
		cfg.smtp_host    = "127.0.0.1";
		cfg.smtp_port    = 1;
		cfg.from_address = "site@example.org";
		return cfg;
	}

	// A signed-in member with a password, and a second browser of theirs
	// signed in too, on a server with Google on (link tests answer for Google
	// through start_for_test, never leaving).
	struct fixture
	{
		Wt::Test::WTestEnvironment            env{"", test_support::google_config_file()};
		std::unique_ptr<Wt::WApplication>     app;
		std::unique_ptr<auth::google_sign_in> google_service;

		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		mail::service         mail_service{unreachable_mail(), ":memory:", "https://northtownrobotics.com"};
		auth::session_data    session;
		long long             user_id{0};
		std::string           other_browser_token;
		std::chrono::steady_clock::time_point clock_now{std::chrono::steady_clock::time_point{} + 100s};
		const auth::google_sign_in*           google{nullptr};
		std::string                           this_browser_token;
		ui::actor_check                       check{live_actor()};

		std::vector<std::string>     done;
		std::vector<ui::proved_mark> to_google;

		explicit fixture(bool ajax = true)
		{
			env.setAjax(ajax);
			app            = std::make_unique<Wt::WApplication>(env);
			google_service = auth::google_sign_in::from_config(std::nullopt);
			REQUIRE(google_service != nullptr);
			google          = google_service.get();
			const auto made = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
			REQUIRE(made.has_value());
			user_id = made->user_id;
			REQUIRE(db.redeem_claim(made->claim_token, password).error == auth::claim_error::none);
			REQUIRE(db.authenticate("alice", password, session));
			session.browser_id = "this-browser";
			this_browser_token = db.create_session_token(session);
			auth::session_data other;
			REQUIRE(db.authenticate("alice", password, other));
			other.browser_id    = "other-browser";
			other_browser_token = db.create_session_token(other);
		}

		void link(const std::string& sub = "sub-alice")
		{
			REQUIRE(db.link_google(user_id, password, {sub, "alice@school.example"}).error ==
			        auth::credential_error::none);
		}

		ui::sign_in_methods_deps deps()
		{
			return ui::sign_in_methods_deps{.users                  = db,
			                                .session                = session,
			                                .login_ip_limiter       = ip_limiter,
			                                .login_username_limiter = username_limiter,
			                                .source_ip              = "203.0.113.10",
			                                .mail                   = mail_service,
			                                .check                  = check,
			                                .google                 = google,
			                                .clock                  = [this] { return clock_now; }};
		}

		bool other_browser_signed_in()
		{
			auth::session_data out;
			return db.verify_session_token(other_browser_token, out);
		}

		// This session's proof of `password`, as Continue makes it.
		ui::proved_mark mark()
		{
			auto made = ui::prove(deps(), password);
			REQUIRE(made.has_value());
			return *made;
		}

		bool this_browser_signed_in()
		{
			auth::session_data out;
			return db.verify_session_token(this_browser_token, out);
		}
	};

	// A form on its own page (no popup) or in a popup over which `popup`
	// asks.
	struct form_host
	{
		fixture&                f;
		Wt::WContainerWidget*   root;
		ui::confirm_popup*      popup{nullptr};
		ui::method_change_form* form{nullptr};

		form_host(fixture& fx, ui::method_change change, ui::method_form_mode mode): f{fx}
		{
			root = f.app->root()->addNew<Wt::WContainerWidget>();
			if(mode == ui::method_form_mode::popup)
			{
				popup = root->addNew<ui::confirm_popup>("account-page-confirm");
			}
			form = root->addNew<ui::method_change_form>(
			  f.deps(), change, mode, popup, [this](ui::proved_mark mark) { f.to_google.push_back(std::move(mark)); },
			  [this](std::string_view sentence) { f.done.emplace_back(sentence); });
		}

		void type(const std::string& text)
		{
			auto* const field = dynamic_cast<Wt::WLineEdit*>(form->password_field());
			REQUIRE(field != nullptr);
			field->setText(text);
		}
	};
} // namespace

// ── What the card offers ──

TEST_CASE("the card offers each change only in the state the revised rules allow")
{
	using ui::sign_in_offer;
	// Password only, Google on: link, change password.
	const sign_in_offer password_only{.google_on = true, .password_set = true};
	CHECK(password_only.change_password());
	CHECK(password_only.link_google());
	CHECK_FALSE(password_only.unlink_google());
	CHECK_FALSE(password_only.remove_password());
	CHECK_FALSE(password_only.google_only());

	// Both, Google on: unlink and remove, never link.
	const sign_in_offer both{.google_on = true, .password_set = true, .google_linked = true, .google_email = "a@x"};
	CHECK(both.change_password());
	CHECK_FALSE(both.link_google());
	CHECK(both.unlink_google());
	CHECK(both.remove_password());

	// Both, Google off: no Google control; the link still shows.
	const sign_in_offer both_off{.google_on = false, .password_set = true, .google_linked = true};
	CHECK_FALSE(both_off.link_google());
	CHECK_FALSE(both_off.unlink_google());
	CHECK_FALSE(both_off.remove_password());
	CHECK(both_off.google_row());

	// Google only: no Change password, nothing to remove, the note.
	const sign_in_offer google_only{.google_on = true, .password_set = false, .google_linked = true};
	CHECK_FALSE(google_only.change_password());
	CHECK_FALSE(google_only.unlink_google());
	CHECK_FALSE(google_only.remove_password());
	CHECK_FALSE(google_only.link_google());
	CHECK(google_only.google_only());

	// Google off, nothing linked: no Google row at all.
	const sign_in_offer plain_off{.google_on = false, .password_set = true};
	CHECK_FALSE(plain_off.google_row());
	CHECK_FALSE(plain_off.link_google());
}

TEST_CASE("offer_for reads the account as stored, password_set rather than has_password")
{
	fixture f;
	auto    offer = ui::offer_for(f.db, f.user_id, true);
	REQUIRE(offer.has_value());
	CHECK(offer->password_set);
	CHECK_FALSE(offer->google_linked);
	f.link();
	offer = ui::offer_for(f.db, f.user_id, true);
	REQUIRE(offer.has_value());
	CHECK(offer->google_linked);
	CHECK(offer->google_email == "alice@school.example");
	CHECK_FALSE(ui::offer_for(f.db, f.user_id + 99, true).has_value());
}

TEST_CASE("the rows say Linked to, with Unlink and Remove only while both exist and Google is on")
{
	fixture                        f;
	auto* const                    list                   = f.app->root()->addNew<Wt::WContainerWidget>();
	int                            opened_change_password = 0;
	std::vector<ui::method_change> opened;
	const ui::sign_in_row_actions  actions{.change_password = [&] { ++opened_change_password; },
	                                       .open            = [&](ui::method_change c) { opened.push_back(c); }};

	ui::add_sign_in_rows(
	  list, {.google_on = true, .password_set = true, .google_linked = true, .google_email = "a@school.example"},
	  actions);
	const auto both = texts(list);
	CHECK(contains(both, "Password\n"));
	CHECK(contains(both, "Set\n"));
	CHECK(contains(both, short_label("Change", "password")));
	CHECK(contains(both, "Linked to a@school.example"));
	CHECK(contains(both, short_label("Remove", "Google sign-in")));
	CHECK(contains(both, short_label("Remove", "password")));
	CHECK_FALSE(contains(both, short_label("Link", "Google sign-in")));
	// Three cells a row: label, value, actions.
	for(const auto* const cls: {"signin-label", "signin-value", "signin-actions"})
	{
		CHECK(contains(render(*list), cls));
	}
	CHECK_FALSE(contains(both, "Google (off)"));

	auto* const unlink = dynamic_cast<Wt::WPushButton*>(find_by_id(list, "google-unlink-open"));
	REQUIRE(unlink != nullptr);
	unlink->clicked().emit(Wt::WMouseEvent{});
	auto* const remove = dynamic_cast<Wt::WPushButton*>(find_by_id(list, "password-remove-open"));
	REQUIRE(remove != nullptr);
	CHECK(remove->hasStyleClass("button-destructive"));
	remove->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(opened.size() == 2);
	CHECK(opened[0] == ui::method_change::unlink_google);
	CHECK(opened[1] == ui::method_change::remove_password);

	list->clear();
	ui::add_sign_in_rows(list, {.google_on = true, .password_set = true}, actions);
	const auto password_only = texts(list);
	CHECK(contains(password_only, short_label("Link", "Google sign-in")));
	CHECK(contains(password_only, "Not linked"));
	CHECK_FALSE(contains(password_only, short_label("Remove", "Google sign-in")));
	CHECK_FALSE(contains(password_only, short_label("Remove", "password")));
	REQUIRE(find_by_id(list, "google-link-open") != nullptr);

	list->clear();
	ui::add_sign_in_rows(
	  list, {.google_on = false, .password_set = true, .google_linked = true, .google_email = "a@x.org"}, actions);
	const auto off = texts(list);
	CHECK(contains(off, "Google (off)"));
	CHECK(contains(off, "Linked to a@x.org"));
	CHECK_FALSE(contains(off, short_label("Remove", "Google sign-in")));
	CHECK_FALSE(contains(off, short_label("Remove", "password")));
	CHECK_FALSE(contains(off, short_label("Link", "Google sign-in")));

	list->clear();
	ui::add_sign_in_rows(list, {.google_on = false, .password_set = true}, actions);
	CHECK_FALSE(contains(render(*list), "Google"));

	list->clear();
	ui::add_sign_in_rows(
	  list, {.google_on = true, .password_set = false, .google_linked = true, .google_email = "a@x.org"}, actions);
	const auto google_only = texts(list);
	CHECK(contains(google_only, "Not set"));
	CHECK_FALSE(contains(google_only, short_label("Change", "password")));
	CHECK_FALSE(contains(google_only, "Set a password"));
	CHECK(contains(google_only, "To add a password, ask a coach for a new link. Setting up with a password there "
	                            "replaces Google sign-in; you can link Google again afterwards in My account."));
	CHECK_FALSE(contains(google_only, "Forgot your password?"));
	CHECK_FALSE(contains(google_only, "Unlink Google…"));
	CHECK_FALSE(contains(google_only, short_label("Remove", "Google sign-in")));
}

TEST_CASE("without JavaScript each control is a link to its own page")
{
	fixture     f{false};
	auto* const list = f.app->root()->addNew<Wt::WContainerWidget>();
	ui::add_sign_in_rows(list,
	                     {.google_on = true, .password_set = true, .google_linked = true, .google_email = "a@x.org"},
	                     {.change_password = [] {}, .open = [](ui::method_change) {}});
	std::string links;
	for(const auto* const id: {"google-unlink-page", "password-remove-page"})
	{
		auto* const anchor = dynamic_cast<Wt::WAnchor*>(find_by_id(list, id));
		REQUIRE(anchor != nullptr);
		links += anchor->link().url() + " ";
	}
	const auto html = links;
	CHECK(contains(html, "account/google/unlink"));
	CHECK(contains(html, "account/password/remove"));
	// The same short words, with the same full names.
	CHECK(contains(texts(list), short_label("Remove", "Google sign-in")));
	CHECK(contains(texts(list), short_label("Remove", "password")));
	CHECK(contains(texts(list), short_label("Change", "password")));
	CHECK(find_by_id(list, "google-unlink-open") == nullptr);

	list->clear();
	ui::add_sign_in_rows(list, {.google_on = true, .password_set = true},
	                     {.change_password = [] {}, .open = [](ui::method_change) {}});
	auto* const link = dynamic_cast<Wt::WAnchor*>(find_by_id(list, "google-link-page"));
	REQUIRE(link != nullptr);
	INFO(link->link().url());
	CHECK(contains(link->link().url(), "account/google/link"));
	CHECK(contains(link->text().toUTF8(), short_label("Link", "Google sign-in")));
}

// ── Unlink and remove: the password, then the question ──

TEST_CASE("a wrong password is refused on its field and asks nothing")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type("not-the-passphrase");
	h.form->submit();
	CHECK_FALSE(h.popup->is_open());
	auto* const error = dynamic_cast<Wt::WText*>(find_by_id(h.root, "google-unlink-current-error"));
	REQUIRE(error != nullptr);
	CHECK(error->text().toUTF8() == "That isn't your current password.");
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.done.empty());
}

TEST_CASE("the sign-in limiters refuse a press before the password is checked")
{
	fixture               f;
	contact::rate_limiter spent{0};
	f.link();
	auto        deps = f.deps();
	auto* const root = f.app->root()->addNew<Wt::WContainerWidget>();
	auto* const form = root->addNew<ui::method_change_form>(
	  ui::sign_in_methods_deps{.users                  = f.db,
	                           .session                = f.session,
	                           .login_ip_limiter       = spent,
	                           .login_username_limiter = f.username_limiter,
	                           .source_ip              = "203.0.113.10",
	                           .mail                   = f.mail_service,
	                           .check                  = f.check,
	                           .google                 = f.google,
	                           .clock                  = deps.clock},
	  ui::method_change::remove_password, ui::method_form_mode::page, nullptr, [](ui::proved_mark) {},
	  [](std::string_view) {});
	dynamic_cast<Wt::WLineEdit*>(form->password_field())->setText(password);
	form->submit();
	CHECK(find_by_id(root, "password-remove-question") == nullptr);
	CHECK(form->status().summary()->text().toUTF8() == "Too many attempts. Try again later.");
}

TEST_CASE("Unlink asks, with Keep it first, naming that Google sign-in stops")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	REQUIRE(h.popup->is_open());
	const auto words = texts(h.popup);
	CHECK(contains(words, "You won't be able to sign in with Google."));
	CHECK(contains(words, "Keep it"));
	CHECK(contains(words, "Remove Google sign-in?"));
	CHECK(contains(words, "Remove Google sign-in\n"));
	const auto html   = render(*h.popup);
	const auto safe   = html.find("id=\"google-unlink-safe\"");
	const auto action = html.find("id=\"google-unlink-action\"");
	REQUIRE(safe != std::string::npos);
	REQUIRE(action != std::string::npos);
	CHECK(safe < action);
	// Nothing changed yet.
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.other_browser_signed_in());
}

TEST_CASE("a press of Unlink within a second of the question is ignored, and the question stays")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	f.clock_now += 400ms;
	h.form->confirm();
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.done.empty());
	CHECK(h.popup->is_open());
}

TEST_CASE("Unlink confirmed unlinks, ends every other browser's sign-in and says so")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	f.clock_now += 1500ms;
	h.form->confirm();
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK_FALSE(f.other_browser_signed_in());
	CHECK(f.this_browser_signed_in());
	REQUIRE(f.done.size() == 1);
	CHECK(f.done[0] == ui::google_unlinked_message);
}

TEST_CASE("Remove password asks, naming that Google is then the only way in, and removes it")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::remove_password, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	REQUIRE(h.popup->is_open());
	CHECK(contains(texts(h.popup), "You'll sign in with Google only."));
	f.clock_now += 2s;
	h.form->confirm();
	const auto user = f.db.find_user_by_id(f.user_id);
	REQUIRE(user.has_value());
	CHECK_FALSE(user->password_set);
	CHECK(user->google_linked);
	CHECK_FALSE(f.other_browser_signed_in());
	REQUIRE(f.done.size() == 1);
	CHECK(f.done[0] == ui::password_removed_message);
}

TEST_CASE("Remove password is refused while Google is off")
{
	fixture f;
	f.link();
	f.google = nullptr;
	form_host h{f, ui::method_change::remove_password, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	f.clock_now += 2s;
	h.form->confirm();
	CHECK(f.db.find_user_by_id(f.user_id)->password_set);
	CHECK(f.done.empty());
}

TEST_CASE("Keep it changes nothing, and the next Continue asks for the password again")
{
	fixture f{false};
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::page};
	h.type(password);
	h.form->submit();
	REQUIRE(find_by_id(h.root, "google-unlink-question") != nullptr);
	h.form->keep();
	CHECK(find_by_id(h.root, "google-unlink-question") == nullptr);
	f.clock_now += 2s;
	h.form->confirm(); // a forged post after Keep it: nothing is asked
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.done.empty());
}

TEST_CASE("without JavaScript the question is drawn in place, Keep it first and focused")
{
	fixture f{false};
	f.link();
	form_host h{f, ui::method_change::remove_password, ui::method_form_mode::page};
	h.type(password);
	h.form->submit();
	auto* const question = dynamic_cast<Wt::WText*>(find_by_id(h.root, "password-remove-question"));
	REQUIRE(question != nullptr);
	auto* const safe = find_by_id(h.root, "password-remove-safe");
	REQUIRE(safe != nullptr);
	CHECK(dynamic_cast<Wt::WPushButton*>(safe)->text().toUTF8() == "Keep it");
	const auto html = render(*h.root);
	CHECK(html.find("id=\"password-remove-safe\"") < html.find("id=\"password-remove-action\""));
	// A native submit without scripts, past the emptied required field.
	for(const auto* const id: {"password-remove-safe", "password-remove-action"})
	{
		auto* const answer = dynamic_cast<Wt::WWebWidget*>(find_by_id(h.root, id));
		REQUIRE(answer != nullptr);
		CHECK(answer->attributeValue("formnovalidate") == "formnovalidate");
	}
	// The Continue button is gone while asking, so a second press where it
	// was never lands on the action.
	auto* const go     = find_by_id(h.root, "password-remove-submit");
	bool        hidden = go == nullptr;
	for(auto* at = go; at != nullptr && !hidden; at = at->parent())
	{
		hidden = at->isHidden();
	}
	CHECK(hidden);

	f.clock_now += 200ms;
	h.form->confirm();
	CHECK(f.db.find_user_by_id(f.user_id)->password_set);
	f.clock_now += 1s;
	h.form->confirm();
	CHECK_FALSE(f.db.find_user_by_id(f.user_id)->password_set);
	REQUIRE(f.done.size() == 1);
}

TEST_CASE("a signed-out press changes nothing")
{
	fixture f;
	f.link();
	f.check = signed_out_actor();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	CHECK_FALSE(h.popup->is_open());
	CHECK(f.db.find_by_google("sub-alice").has_value());
}

// ── Link: the password, then Google ──

TEST_CASE("Link refuses a wrong password and never leaves for Google")
{
	fixture   f;
	form_host h{f, ui::method_change::link_google, ui::method_form_mode::popup};
	h.type("wrong-passphrase-here");
	h.form->submit();
	CHECK(f.to_google.empty());
	auto* const error = dynamic_cast<Wt::WText*>(find_by_id(h.root, "google-link-current-error"));
	REQUIRE(error != nullptr);
	CHECK(error->text().toUTF8() == "That isn't your current password.");
}

TEST_CASE("Link with the right password leaves for Google holding a proof, never the password")
{
	fixture   f;
	form_host h{f, ui::method_change::link_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	REQUIRE(f.to_google.size() == 1);
	const auto& mark = f.to_google[0];
	CHECK(mark.user_id == f.user_id);
	CHECK(mark.token_hash == f.session.token_hash);
	CHECK_FALSE(mark.password_hash.empty());
	CHECK(mark.password_hash != password);
	CHECK(mark.at == f.clock_now);
	CHECK(h.form->password_field()->valueText().empty());
	CHECK_FALSE(h.popup->is_open());
}

TEST_CASE("Google's answer for this press links that account, ends nothing and says so")
{
	fixture                  f;
	ui::google_link_runner   runner{f.deps()};
	std::vector<std::string> said;
	bool                     linked = false;
	runner.start_for_test(f.mark(), [&](bool ok, std::string_view s) {
		linked = ok;
		said.emplace_back(s);
	});
	runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
	CHECK(linked);
	REQUIRE(said.size() == 1);
	CHECK(said[0] == ui::google_linked_message);
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.other_browser_signed_in());
	// One answer per press: a second does nothing.
	runner.answered({auth::google_answer::kind::identity, {"sub-other", "o@school.example"}});
	CHECK(said.size() == 1);
	CHECK_FALSE(f.db.find_by_google("sub-other").has_value());
}

TEST_CASE("a Google account linked to another account is refused with the data layer's sentence")
{
	fixture    f;
	const auto other = f.db.create_user("bob", "Bob", auth::role::student, auth::actor::system());
	REQUIRE(other.has_value());
	REQUIRE(
	  f.db.redeem_claim_with_google(other->claim_token, {"sub-bob", "bob@school.example"}, std::nullopt).error ==
	  auth::claim_error::none);

	ui::google_link_runner runner{f.deps()};
	std::string            said;
	bool                   linked = true;
	runner.start_for_test(f.mark(), [&](bool ok, std::string_view s) {
		linked = ok;
		said   = s;
	});
	runner.answered({auth::google_answer::kind::identity, {"sub-bob", "bob@school.example"}});
	CHECK_FALSE(linked);
	const auto expected = f.db.link_google(f.user_id, password, {"sub-bob", "x"}).sentence;
	CHECK(said == expected);
	CHECK_FALSE(contains(said, "Bob"));
	CHECK(f.db.find_by_google("sub-bob")->id == other->user_id);
}

TEST_CASE("a cancel or a failure at Google links nothing and says so")
{
	fixture                f;
	ui::google_link_runner runner{f.deps()};
	std::string            said;
	runner.start_for_test(f.mark(), [&](bool, std::string_view s) { said = s; });
	runner.answered({auth::google_answer::kind::cancelled, {}});
	CHECK(said == auth::google_cancelled_sentence);

	runner.start_for_test(f.mark(), [&](bool, std::string_view s) { said = s; });
	runner.answered({auth::google_answer::kind::failed, {}});
	CHECK(said == auth::google_failed_sentence);
	CHECK_FALSE(f.db.find_user_by_id(f.user_id)->google_linked);
}

TEST_CASE("an answer after the sign-in ended links nothing and says nothing")
{
	fixture f;
	f.check = signed_out_actor();
	ui::google_link_runner runner{f.deps()};
	bool                   called = false;
	runner.start_for_test(f.mark(), [&](bool, std::string_view) { called = true; });
	runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
	CHECK_FALSE(called);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
}

// ── The page without JavaScript ──

TEST_CASE("the unlink page shows the form, then the sentence and a link back")
{
	fixture f{false};
	f.link();
	auto* const page = f.app->root()->addNew<ui::method_change_page>(f.deps(), ui::method_change::unlink_google);
	REQUIRE(page->form() != nullptr);
	CHECK(contains(texts(page), "Remove Google sign-in"));
	dynamic_cast<Wt::WLineEdit*>(page->form()->password_field())->setText(password);
	page->form()->submit();
	f.clock_now += 2s;
	page->form()->confirm();
	const auto after = texts(page);
	CHECK(contains(after, ui::google_unlinked_message));
	CHECK(contains(after, "Back to My account"));
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("a page whose change the account no longer offers says so and offers no form")
{
	fixture f{false};
	// Nothing linked: nothing to unlink, and no password to remove.
	auto* const page = f.app->root()->addNew<ui::method_change_page>(f.deps(), ui::method_change::unlink_google);
	CHECK(page->form() == nullptr);
	CHECK(contains(texts(page), "Back to My account"));
}

// ── The notice mail ──

TEST_CASE("the sign-in notice is queued in the change's transaction for a confirmed address")
{
	const auto path = test_support::unique_temp_path("ntr-sign-in-notice").string() + ".sqlite3";
	{
		mail::queue opened{path}; // creates the outbox in the shared file
	}
	auth::user_db db{path};
	ui::install_sign_in_notices(db);
	const auto made = db.create_user("alice", "Alice", auth::role::mentor, auth::actor::system());
	REQUIRE(made.has_value());
	REQUIRE(db.redeem_claim(made->claim_token, password).error == auth::claim_error::none);
	REQUIRE(db.set_email(made->user_id, "alice@example.org", auth::actor::user(made->user_id)) ==
	        auth::email_error::none);
	const auto token =
	  db.mint_verification_token(made->user_id, auth::actor::user(made->user_id), "alice@example.org");
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));

	REQUIRE(db.link_google(made->user_id, password, {"sub-alice", "alice@school.example"}).error ==
	        auth::credential_error::none);

	mail::queue q{path};
	const auto  pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending[0].msg.to == "alice@example.org");
	CHECK(contains(pending[0].msg.body, "linked a Google account"));
	CHECK_FALSE(contains(pending[0].msg.body, "alice@school.example"));
	CHECK_FALSE(contains(pending[0].msg.body, "sub-alice"));
}

// ── Fix round 1: a proof, never the password; bound to the account and
// sign-in that pressed; five minutes at most ──

TEST_CASE("Continue empties the password field for every change")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	REQUIRE(h.popup->is_open());
	CHECK(h.form->password_field()->valueText().empty());
}

TEST_CASE("an answer after the presser signed out and someone else signed in links nothing and says so")
{
	fixture                f;
	const auto             pressed = f.mark();
	ui::google_link_runner runner{f.deps()};
	bool                   called = false;
	bool                   linked = true;
	std::string            said;
	runner.start_for_test(pressed, [&](bool ok, std::string_view s) {
		called = true;
		linked = ok;
		said   = s;
	});

	// Alice signs out on the shared computer; Bob signs in on the same tab.
	const auto bob = f.db.create_user("bob", "Bob", auth::role::student, auth::actor::system());
	REQUIRE(bob.has_value());
	REQUIRE(f.db.redeem_claim(bob->claim_token, password).error == auth::claim_error::none);
	auth::clear_sign_in(f.session);
	REQUIRE(f.db.authenticate("bob", password, f.session));
	f.db.create_session_token(f.session);

	runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
	// The same sentence Unlink and Remove say (the final review's M7).
	CHECK(called);
	CHECK_FALSE(linked);
	CHECK(said == ui::proof_sign_in_changed_message);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK_FALSE(f.db.find_user_by_id(bob->user_id)->google_linked);
	CHECK_FALSE(f.db.find_user_by_id(f.user_id)->google_linked);
}

TEST_CASE("an answer after the same account signed in again (a new sign-in) links nothing and says so")
{
	fixture                f;
	const auto             pressed = f.mark();
	ui::google_link_runner runner{f.deps()};
	bool                   called = false;
	bool                   linked = true;
	std::string            said;
	runner.start_for_test(pressed, [&](bool ok, std::string_view s) {
		called = true;
		linked = ok;
		said   = s;
	});
	auth::clear_sign_in(f.session);
	REQUIRE(f.db.authenticate("alice", password, f.session));
	f.db.create_session_token(f.session);
	runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
	// The same sentence Unlink and Remove say (the final review's M7).
	CHECK(called);
	CHECK_FALSE(linked);
	CHECK(said == ui::proof_sign_in_changed_message);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("a cleared runner answers nothing")
{
	fixture                f;
	ui::google_link_runner runner{f.deps()};
	bool                   called = false;
	runner.start_for_test(f.mark(), [&](bool, std::string_view) { called = true; });
	runner.clear();
	runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
	CHECK_FALSE(called);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("an answer more than five minutes after the check says it expired and links nothing")
{
	fixture                f;
	ui::google_link_runner runner{f.deps()};
	std::string            said;
	bool                   linked = true;
	runner.start_for_test(f.mark(), [&](bool ok, std::string_view s) {
		linked = ok;
		said   = s;
	});
	f.clock_now += std::chrono::minutes{5} + 1s;
	runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
	CHECK_FALSE(linked);
	CHECK(said == ui::proof_expired_message);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("a confirmation more than five minutes after the check says it expired and asks again")
{
	fixture f{false};
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::page};
	h.type(password);
	h.form->submit();
	REQUIRE(find_by_id(h.root, "google-unlink-question") != nullptr);
	f.clock_now += std::chrono::minutes{5} + 1s;
	h.form->confirm();
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.done.empty());
	CHECK(find_by_id(h.root, "google-unlink-question") == nullptr);
	CHECK(h.form->status().summary()->text().toUTF8() == ui::proof_expired_message);
	// Pressing the action again (a forged post) does nothing.
	h.form->confirm();
	CHECK(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("a confirmation after the password changed elsewhere is refused and changes nothing")
{
	fixture f;
	f.link();
	form_host h{f, ui::method_change::remove_password, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	REQUIRE(f.db.change_password(f.user_id, "", "", password, "another-fine-passphrase").error ==
	        auth::change_password_error::none);
	f.clock_now += 2s;
	h.form->confirm();
	CHECK(f.db.find_user_by_id(f.user_id)->password_set);
	CHECK(f.done.empty());
	CHECK_FALSE(h.form->status().summary()->isHidden());
}

// ── Leftovers from the Task 4 re-review ──

TEST_CASE("Continue empties the field even when the change is no longer offered")
{
	// Another tab unlinked Google between drawing the form and the press:
	// the typed password must not stay in the field (minor 2).
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	REQUIRE(f.db.unlink_google(f.user_id, f.session.token_hash, f.session.browser_id, password).error ==
	        auth::credential_error::none);
	h.type(password);
	h.form->submit();
	CHECK(h.form->password_field()->valueText().empty());
	CHECK(h.form->status().summary()->text().toUTF8() == ui::method_unavailable_message);
	CHECK_FALSE(h.popup->is_open());
}

TEST_CASE("a confirmation after the tab signed in again says so, and changes nothing")
{
	// other_sign_in at confirm says a sentence, not silence (minor 3).
	fixture f;
	f.link();
	form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
	h.type(password);
	h.form->submit();
	REQUIRE(h.popup->is_open());
	REQUIRE(f.db.authenticate("alice", password, f.session));
	f.db.create_session_token(f.session);
	f.clock_now += 2s;
	h.form->confirm();
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.done.empty());
	CHECK(h.form->status().summary()->text().toUTF8() == ui::proof_sign_in_changed_message);
	CHECK_FALSE(h.form->status().summary()->isHidden());
}

TEST_CASE("a confirmation whose sign-in ended inside the write says so, or leaves for the retired tab")
{
	// The write itself finds the proof's sign-in gone (minor 1): with a
	// sign-in still found by the screen's check, a sentence; with none, the
	// check has retired the tab and nothing more is said.
	SECTION("the screen's check still finds a sign-in")
	{
		fixture f;
		f.link();
		form_host h{f, ui::method_change::remove_password, ui::method_form_mode::popup};
		h.type(password);
		h.form->submit();
		f.db.end_browser_sign_in(f.session.token_hash, "");
		f.clock_now += 2s;
		h.form->confirm();
		CHECK(f.db.find_user_by_id(f.user_id)->password_set);
		CHECK(f.done.empty());
		CHECK(h.form->status().summary()->text().toUTF8() == auth::sign_in_ended_sentence);
	}
	SECTION("the screen's check, asked again, finds it ended")
	{
		fixture f;
		f.link();
		int  asked = 0;
		bool ended = false;
		f.check    = [&]() -> std::optional<auth::capability_set> {
      if(ended && asked++ > 0)
      {
        return std::nullopt;
      }
      return auth::capabilities_for(auth::role::student);
		};
		form_host h{f, ui::method_change::unlink_google, ui::method_form_mode::popup};
		h.type(password);
		h.form->submit();
		f.db.end_browser_sign_in(f.session.token_hash, "");
		ended = true;
		f.clock_now += 2s;
		h.form->confirm();
		CHECK(asked == 2);
		CHECK(f.db.find_by_google("sub-alice").has_value());
		CHECK(f.done.empty());
		CHECK(h.form->status().summary()->isHidden());
	}
}

TEST_CASE("a Google answer whose sign-in ended inside the link's write says so, or leaves for the retired tab")
{
	// Task 5 review, Important 1: the runner as the confirmation does.
	SECTION("the screen's check still finds a sign-in")
	{
		fixture                f;
		ui::google_link_runner runner{f.deps()};
		std::string            said;
		bool                   linked = true;
		runner.start_for_test(f.mark(), [&](bool ok, std::string_view s) {
			linked = ok;
			said   = s;
		});
		f.db.end_browser_sign_in(f.session.token_hash, "");
		runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
		CHECK_FALSE(linked);
		CHECK(said == auth::sign_in_ended_sentence);
		CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	}
	SECTION("the screen's check, asked again, finds it ended")
	{
		fixture f;
		int     asked = 0;
		bool    ended = false;
		f.check       = [&]() -> std::optional<auth::capability_set> {
      if(ended && asked++ > 0)
      {
        return std::nullopt;
      }
      return auth::capabilities_for(auth::role::student);
		};
		ui::google_link_runner runner{f.deps()};
		bool                   called = false;
		runner.start_for_test(f.mark(), [&](bool, std::string_view) { called = true; });
		f.db.end_browser_sign_in(f.session.token_hash, "");
		ended = true;
		runner.answered({auth::google_answer::kind::identity, {"sub-alice", "alice@school.example"}});
		CHECK(asked == 2);
		CHECK_FALSE(called);
		CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	}
}
