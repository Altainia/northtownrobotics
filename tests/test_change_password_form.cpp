#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <unistd.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "actor_check_fixture.hpp"
#include "auth/password_rules.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/mail_service.hpp"
#include "sign_in_fixture.hpp"
#include "widgets/change_password_form.hpp"
#include "toast_capture.hpp"

namespace
{
	constexpr auto old_password = "a-fine-passphrase";
	constexpr auto new_password = "another-fine-passphrase";

	enum class mail_state
	{
		unconfigured,
		configured_unverified,
		configured_verified,
	};

	// A real file per fixture, read back through a second mail::queue, as
	// test_mail_service.cpp does: the outbox is the only place a queued
	// notice can be seen without a transport.
	std::filesystem::path unique_mail_db()
	{
		static int counter = 0;
		return std::filesystem::temp_directory_path() /
		       ("change-password-form-" + std::to_string(::getpid()) + "-" + std::to_string(++counter) + ".sqlite3");
	}

	mail::config mail_cfg_for(mail_state state)
	{
		mail::config cfg;
		if(state != mail_state::unconfigured)
		{
			// Nothing listens on 127.0.0.1:1; nothing here waits on it either,
			// since no test starts the service's thread.
			cfg.smtp_host    = "127.0.0.1";
			cfg.smtp_port    = 1;
			cfg.from_address = "site@example.org";
		}
		return cfg;
	}

	struct fixture
	{
		Wt::Test::WTestEnvironment  env;
		Wt::WApplication            app{env};
		test_support::toast_capture toasts;

		std::filesystem::path                     mail_db{unique_mail_db()};
		auth::user_db                             db{":memory:"};
		contact::rate_limiter                     ip_limiter{100};
		contact::rate_limiter                     username_limiter{10};
		mail::config                              cfg;
		mail::service                             mail_service;
		auth::session_data                        session;
		long long                                 user_id{0};
		std::string                               this_browser;
		std::string                               other_browser;
		int                                       done_calls{0};
		ui::change_password_form*                 form{nullptr};
		std::unique_ptr<ui::change_password_form> owned;

		explicit fixture(mail_state state = mail_state::configured_verified, ui::actor_check check = {}):
		  cfg{mail_cfg_for(state)}, mail_service{cfg, mail_db.string(), "https://northtownrobotics.com"}
		{
			const auto created = db.create_user("alice", "Alice Example", auth::role::mentor, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(db.redeem_claim(created->claim_token, old_password).error == auth::claim_error::none);
			user_id = created->user_id;
			if(state == mail_state::configured_verified)
			{
				REQUIRE(db.set_email(user_id, "alice@example.org", auth::actor::user(user_id)) == auth::email_error::none);
				const auto token = db.mint_verification_token(user_id, auth::actor::user(user_id), "alice@example.org");
				REQUIRE(token.has_value());
				REQUIRE(db.redeem_verification(*token));
			}
			else if(state == mail_state::configured_unverified)
			{
				REQUIRE(db.set_email(user_id, "alice@example.org", auth::actor::user(user_id)) == auth::email_error::none);
			}

			this_browser = db.create_session_token(user_id);
			REQUIRE(db.verify_session_token(this_browser, session));
			other_browser = db.create_session_token(user_id);

			if(!check)
			{
				check = ui::make_actor_check(db, session, [] {});
			}
			owned = std::make_unique<ui::change_password_form>(
			  ui::change_password_deps{.users                  = db,
			                           .session                = session,
			                           .login_ip_limiter       = ip_limiter,
			                           .login_username_limiter = username_limiter,
			                           .source_ip              = "203.0.113.10",
			                           .mail                   = mail_service,
			                           .check                  = std::move(check)},
			  ui::change_password_mode::popup, [this] { ++done_calls; });
			form = owned.get();
		}

		~fixture()
		{
			std::error_code ignored;
			std::filesystem::remove(mail_db, ignored);
		}

		Wt::WLineEdit* field(const std::string& id)
		{
			auto* const found = dynamic_cast<Wt::WLineEdit*>(form->findById(id));
			REQUIRE(found != nullptr);
			return found;
		}

		std::string error_of(const std::string& id)
		{
			auto* const found = dynamic_cast<Wt::WText*>(form->findById(id + "-error"));
			REQUIRE(found != nullptr);
			return found->text().toUTF8();
		}

		void type(const std::string& current, const std::string& replacement, const std::string& again)
		{
			field("change-password-current")->setText(Wt::WString::fromUTF8(current));
			field("change-password-new")->setText(Wt::WString::fromUTF8(replacement));
			field("change-password-again")->setText(Wt::WString::fromUTF8(again));
		}

		void press()
		{
			auto* const button = dynamic_cast<Wt::WPushButton*>(form->findById("change-password-submit"));
			REQUIRE(button != nullptr);
			button->clicked().emit(Wt::WMouseEvent{});
		}

		std::string summary() { return form->status().summary()->text().toUTF8(); }
		bool        summary_shown() { return !form->status().summary()->isHidden(); }
		std::string announced() { return toasts.said(); }

		bool signs_in_with(const std::string& password)
		{
			auth::session_data out;
			return db.authenticate("alice", password, out);
		}

		bool token_live(const std::string& raw)
		{
			auth::session_data out;
			return db.verify_session_token(raw, out);
		}

		std::vector<mail::queued_message> queued()
		{
			mail::queue                       check{mail_db.string()};
			std::vector<mail::queued_message> out;
			for(const auto& m: check.pending(100))
			{
				out.push_back(m);
			}
			return out;
		}

		// Nothing changed: the old password signs in, the new one does not,
		// both browsers are still signed in, and on_done never ran.
		void require_unchanged()
		{
			CHECK(signs_in_with(old_password));
			CHECK_FALSE(signs_in_with(new_password));
			CHECK(token_live(this_browser));
			CHECK(token_live(other_browser));
			CHECK(done_calls == 0);
		}
	};
} // namespace

TEST_CASE("the form has the three password fields, each with its autocomplete, and its two buttons")
{
	fixture f;
	CHECK(f.field("change-password-current")->attributeValue("autocomplete") == "current-password");
	CHECK(f.field("change-password-new")->attributeValue("autocomplete") == "new-password");
	CHECK(f.field("change-password-again")->attributeValue("autocomplete") == "new-password");
	auto* const submit = dynamic_cast<Wt::WPushButton*>(f.form->findById("change-password-submit"));
	REQUIRE(submit != nullptr);
	CHECK(submit->text().toUTF8() == "Change password");
	CHECK(submit->hasStyleClass("button-primary"));
	auto* const cancel = dynamic_cast<Wt::WPushButton*>(f.form->findById("change-password-cancel"));
	REQUIRE(cancel != nullptr);
	CHECK(cancel->text().toUTF8() == "Cancel");
	// In the popup, Cancel is the dialog's own close request: typed work asks.
	CHECK(cancel->attributeValue("data-dialog-action") == "request-close");
}

TEST_CASE("new passwords that do not match are refused against the second field, changing nothing")
{
	fixture f;
	f.type(old_password, new_password, "another-fine-passphrasE");
	f.press();

	CHECK(f.summary_shown());
	CHECK(f.summary() == ui::change_password_form::mismatch_message);
	CHECK(f.error_of("change-password-again") == ui::change_password_form::mismatch_message);
	CHECK(f.field("change-password-again")->attributeValue("aria-invalid") == "true");
	CHECK(f.error_of("change-password-new").empty());
	CHECK(f.error_of("change-password-current").empty());
	f.require_unchanged();
	CHECK(f.queued().empty());
}

TEST_CASE("a new password the rules refuse is refused against the new field, changing nothing")
{
	fixture f;
	f.type(old_password, "short", "short");
	f.press();

	const std::string expected{auth::password_message(auth::password_problem::too_short)};
	CHECK(f.summary() == expected);
	CHECK(f.error_of("change-password-new") == expected);
	CHECK(f.field("change-password-new")->attributeValue("aria-invalid") == "true");
	CHECK(f.error_of("change-password-again").empty());
	CHECK(f.error_of("change-password-current").empty());
	f.require_unchanged();
}

TEST_CASE("a wrong current password is refused against the current field, changing nothing")
{
	fixture f;
	f.type("not-the-passphrase", new_password, new_password);
	f.press();

	CHECK(f.summary() == ui::change_password_form::wrong_current_message);
	CHECK(f.error_of("change-password-current") == ui::change_password_form::wrong_current_message);
	CHECK(f.field("change-password-current")->attributeValue("aria-invalid") == "true");
	CHECK(f.error_of("change-password-new").empty());
	f.require_unchanged();
	CHECK(f.queued().empty());
}

TEST_CASE("with the sign-in budget spent, even the right current password is refused, changing nothing")
{
	fixture f;
	// The sign-in form's per-username budget, spent on this account.
	const auto now =
	  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
	    .count();
	for(int i = 0; i < 10; ++i)
	{
		REQUIRE(f.username_limiter.allow("alice", now));
	}
	f.type(old_password, new_password, new_password);
	f.press();

	CHECK(f.summary() == ui::change_password_form::rate_limited_message);
	CHECK(f.error_of("change-password-current").empty());
	CHECK(f.error_of("change-password-new").empty());
	CHECK(f.error_of("change-password-again").empty());
	f.require_unchanged();
}

TEST_CASE("an attempt spends the sign-in budget, so the change form is not a way around it")
{
	fixture f;
	for(int i = 0; i < 10; ++i)
	{
		f.type("not-the-passphrase", new_password, new_password);
		f.press();
		REQUIRE(f.summary() == ui::change_password_form::wrong_current_message);
	}
	f.type("not-the-passphrase", new_password, new_password);
	f.press();
	CHECK(f.summary() == ui::change_password_form::rate_limited_message);
}

TEST_CASE("a refusal before the limiter costs no attempt")
{
	fixture f;
	for(int i = 0; i < 12; ++i)
	{
		f.type(old_password, new_password, "something-else-entirely");
		f.press();
	}
	f.type(old_password, new_password, new_password);
	f.press();
	CHECK(f.summary_shown() == false);
	CHECK(f.signs_in_with(new_password));
}

TEST_CASE("a change keeps this browser, signs out the others, empties the fields and mails the confirmed address")
{
	fixture f;
	f.type(old_password, new_password, new_password);
	f.press();

	CHECK_FALSE(f.summary_shown());
	CHECK(f.announced() == ui::change_password_form::success_message);
	CHECK(f.field("change-password-current")->text().empty());
	CHECK(f.field("change-password-new")->text().empty());
	CHECK(f.field("change-password-again")->text().empty());
	CHECK(f.done_calls == 1);

	CHECK(f.signs_in_with(new_password));
	CHECK_FALSE(f.signs_in_with(old_password));
	CHECK(f.token_live(f.this_browser));
	CHECK_FALSE(f.token_live(f.other_browser));

	const auto mails = f.queued();
	REQUIRE(mails.size() == 1);
	CHECK(mails.front().msg.to == "alice@example.org");
	CHECK(mails.front().msg.subject == "Your Northtown Robotics password was changed");
}

TEST_CASE("a change sends nothing to an address that was never confirmed")
{
	fixture f{mail_state::configured_unverified};
	f.type(old_password, new_password, new_password);
	f.press();

	CHECK(f.announced() == ui::change_password_form::success_message);
	CHECK(f.signs_in_with(new_password));
	CHECK(f.queued().empty());
}

TEST_CASE("with mail unconfigured, a change still succeeds and sends nothing")
{
	fixture f{mail_state::unconfigured};
	f.type(old_password, new_password, new_password);
	f.press();

	CHECK(f.announced() == ui::change_password_form::success_message);
	CHECK(f.signs_in_with(new_password));
	CHECK(f.done_calls == 1);
	// An unconfigured service opens no database at all.
	CHECK_FALSE(std::filesystem::exists(f.mail_db));
}

TEST_CASE("a tab whose sign-in has ended changes nothing at its press")
{
	fixture f{mail_state::configured_verified, signed_out_actor()};
	f.type(old_password, new_password, new_password);
	f.press();

	CHECK_FALSE(f.summary_shown());
	CHECK(f.announced().empty());
	f.require_unchanged();
	CHECK(f.queued().empty());
}

TEST_CASE("the page's Cancel is a link back to My account")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	auth::user_db              db{":memory:"};
	auth::session_data         session;
	contact::rate_limiter      ip_limiter{100};
	contact::rate_limiter      username_limiter{10};
	mail::service              mail_service{mail::config{}, ":memory:", "https://northtownrobotics.com"};

	ui::change_password_form form{ui::change_password_deps{.users                  = db,
	                                                       .session                = session,
	                                                       .login_ip_limiter       = ip_limiter,
	                                                       .login_username_limiter = username_limiter,
	                                                       .source_ip              = "203.0.113.10",
	                                                       .mail                   = mail_service,
	                                                       .check                  = live_actor()},
	                              ui::change_password_mode::page, [] {}};
	CHECK(form.findById("change-password-cancel") == nullptr);
	auto* const back = form.findById("change-password-back");
	REQUIRE(back != nullptr);
}

TEST_CASE("make_actor_check answers a live sign-in's capabilities, and nullopt once its token is gone")
{
	// The production check every screen is handed, over a real user_db: not
	// actor_check_fixture's stand-ins.
	auth::user_db db{":memory:"};
	const auto    coach = db.create_user("coach", "The Coach", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto         raw = db.create_session_token(coach->user_id);
	auth::session_data session;
	REQUIRE(db.verify_session_token(raw, session));

	int        signed_out_calls = 0;
	const auto check            = ui::make_actor_check(db, session, [&] { ++signed_out_calls; });

	const auto held = check();
	REQUIRE(held.has_value());
	CHECK(*held == (auth::capabilities_for(auth::role::coach) | auth::to_set(auth::capability::change_own_name)));
	CHECK(signed_out_calls == 0);
	CHECK(session.logged_in);

	db.delete_session_token(raw);

	CHECK_FALSE(check().has_value());
	CHECK(signed_out_calls == 1);
	CHECK_FALSE(session.logged_in);
}
