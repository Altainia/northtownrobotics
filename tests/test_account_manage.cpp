// The Manage body and the create form behind /admin/accounts
// (admin/account_manage.cpp): every rule the account list on /members
// enforced, moved with it. Most of these cases came from
// test_user_admin_widget.cpp and test_members_section.cpp, rewritten for one
// account at a time.
#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "admin/account_manage.hpp"
#include "attendance/attendance_db.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/modal_dialog.hpp"
#include "auth/user_db.hpp"
#include "sign_in_fixture.hpp"
#include "temp_path.hpp"
#include "qr/qr.hpp"
#include "toast_capture.hpp"

namespace
{
	// main.cpp's own fallback when NORTHTOWN_SITE_URL is unset. Named once so
	// a claim-URL assertion and the widget it asserts against cannot be given
	// different hosts by accident.
	const std::string test_site_url = "https://northtownrobotics.com";

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// Wt's own find() searches objectName, not id; these controls set ids
	// because ids are what a <label for> and an e2e selector address.
	template<class T>
	T* find_by_id(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<T*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(child == nullptr)
			{
				continue;
			}
			if(auto* const found = find_by_id<T>(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	std::string text_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const text = find_by_id<Wt::WText>(root, id);
		return text == nullptr ? std::string{} : text->text().toUTF8();
	}

	// A confirmation's explanation (ui::confirmation::explanation), which
	// carries no id of its own: the first text with its class under `root`.
	std::string explanation_in(Wt::WWidget& root)
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(&root);
		   text != nullptr && text->hasStyleClass("confirm-explanation"))
		{
			return text->text().toUTF8();
		}
		for(auto* const child: root.children())
		{
			if(child == nullptr)
			{
				continue;
			}
			if(auto found = explanation_in(*child); !found.empty())
			{
				return found;
			}
		}
		return {};
	}

	// What a must-type field holds when the press arrives.
	void type_into(Wt::WWidget& root, const std::string& id, const std::string& text)
	{
		auto* const field = find_by_id<Wt::WLineEdit>(root, id);
		REQUIRE(field != nullptr);
		field->setText(Wt::WString::fromUTF8(text));
	}

	// A button's accessible name: its markup with the tags removed, which is the
	// short visible word plus the .visually-hidden rest.
	std::string name_of(const Wt::WPushButton* button)
	{
		std::string out;
		bool        in_tag = false;
		for(const char c: button->text().toUTF8())
		{
			if(c == '<')
			{
				in_tag = true;
			}
			else if(c == '>')
			{
				in_tag = false;
			}
			else if(!in_tag)
			{
				out += c;
			}
		}
		return out;
	}

	// Every handler rebuilds, so a pointer found before a press dangles after
	// it: look things up again, never cache them across a press.
	void click(Wt::WWidget& root, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(root, id);
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
	}

	int role_index(auth::role r)
	{
		for(std::size_t i = 0; i < auth::all_roles.size(); ++i)
		{
			if(auth::all_roles[i] == r)
			{
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	admin::account_deps deps_for(auth::user_db& db, auth::session_data& session,
	                             attendance::attendance_db* attendance = nullptr)
	{
		return admin::account_deps{.users      = db,
		                           .session    = session,
		                           .site_url   = test_site_url,
		                           .attendance = attendance,
		                           .formats    = {},
		                           .zone       = nullptr,
		                           .google_on  = true};
	}

	// The failure summary and the success line of a Manage or Create body.
	std::string summary_of(Wt::WWidget& root, const std::string& summary_id)
	{
		auto* const summary = find_by_id<Wt::WText>(root, summary_id);
		REQUIRE(summary != nullptr);
		return summary->isHidden() ? std::string{} : summary->text().toUTF8();
	}

	std::string manage_failure(Wt::WWidget& w)
	{
		return summary_of(w, "account-manage-summary");
	}
	// A confirmation is a toast: what the page's toasts last said.
	std::string manage_success(Wt::WWidget& w)
	{
		(void)w;
		return test_support::toast_said();
	}
	std::string create_failure(Wt::WWidget& w)
	{
		return summary_of(w, "account-create-summary");
	}
	std::string create_success(Wt::WWidget& w)
	{
		(void)w;
		return test_support::toast_said();
	}

	// A coach, a member, and a Manage popup for the member, with the hooks
	// counted, and the screen's confirmation popup it asks in.
	struct manage_fixture
	{
		Wt::Test::WTestEnvironment             env;
		Wt::WApplication                       app{env};
		test_support::toast_capture            toasts;
		ui::confirm_popup*                     confirm{app.root()->addNew<ui::confirm_popup>("account-confirm")};
		auth::user_db                          db{":memory:"};
		auth::session_data                     session;
		long long                              coach_id{0};
		long long                              member_id{0};
		int                                    changed{0};
		int                                    gone{0};
		std::string                            deleted;
		std::string                            title;
		std::unique_ptr<admin::account_manage> widget;

		manage_fixture()
		{
			coach_id  = db.create_user("coach", "Coach", auth::role::coach, auth::actor::system())->user_id;
			member_id = db.create_user("ada", "Ada Quill", auth::role::student, auth::actor::system())->user_id;
			REQUIRE(sign_in_for_test(db, coach_id, session));
			open(member_id);
		}

		void open(long long target, admin::account_mode mode = admin::account_mode::popup,
		          attendance::attendance_db* attendance = nullptr)
		{
			admin::account_manage::hooks on;
			on.changed = [this] { ++changed; };
			on.gone    = [this] { ++gone; };
			on.deleted = [this](const std::string& message) { deleted = message; };
			on.retitle = [this](const std::string& t) { title = t; };
			on.confirm = confirm;
			widget =
			  std::make_unique<admin::account_manage>(deps_for(db, session, attendance), target, mode, std::move(on));
		}

		void        mint_a_claim_link() { click(*widget, "new-claim-link-" + std::to_string(member_id)); }
		std::string claim_link_text() const { return text_of(*widget, "claim-link"); }

		// The URL as a coach reads it off the screen, lifted out of the
		// visible sentence rather than rebuilt from the token.
		std::string claim_url_from_link_text() const
		{
			const auto text = claim_link_text();
			const auto at   = text.find("https://");
			return at == std::string::npos ? std::string{} : text.substr(at);
		}

		std::string qr_svg_markup() const { return text_of(*widget, "claim-qr-image"); }

		// The confirmation popup's heading, or "" while it is closed.
		std::string question() const
		{
			auto* const dialog = find_by_id<ui::modal_dialog>(*confirm, "account-confirm");
			return confirm->is_open() && dialog != nullptr ? dialog->title() : std::string{};
		}
	};
} // namespace

// ── The body ───────────────────────────────────────────────────────────────

TEST_CASE("the popup's heading is the person's name, and its sections are role, links and delete")
{
	manage_fixture f;
	CHECK(f.title == "Ada Quill");

	const auto html = render(*f.widget);
	// A visible label tied to the role select: the popup is for one person,
	// and its heading names them.
	CHECK(html.find("for=\"role-select-" + std::to_string(f.member_id) + "\"") != std::string::npos);
	REQUIRE(find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + std::to_string(f.member_id)) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "apply-role-" + std::to_string(f.member_id)) != nullptr);
	auto* const reclaim = find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + std::to_string(f.member_id));
	REQUIRE(reclaim != nullptr);
	CHECK(reclaim->text().toUTF8() == "New claim link (with QR code)");

	// The popup carries the heading; the body adds none of its own, bar the
	// h3 over the permission rows and the one over the name history (which a
	// manage_users viewer sees here).
	CHECK(html.find("<h2") == std::string::npos);
	const auto h3 = html.find("<h3");
	REQUIRE(h3 != std::string::npos);
	CHECK(html.find("Permissions", h3) != std::string::npos);
	const auto second = html.find("<h3", h3 + 1);
	REQUIRE(second != std::string::npos);
	CHECK(html.find("Name history", second) != std::string::npos);
	CHECK(html.find("<h3", second + 1) == std::string::npos);

	// username · role · signed in · email, under the heading.
	CHECK(text_of(*f.widget, "account-manage-meta").starts_with("ada · Student · Set up: Not yet"));

	// Set apart at the bottom, the sentence word for word, then the button.
	CHECK(text_of(*f.widget, "account-delete-sentence") ==
	      "Removes the account, its sign-in, its task assignments and its attendance record.");
	auto* const remove = find_by_id<Wt::WPushButton>(*f.widget, "delete-user-" + std::to_string(f.member_id));
	REQUIRE(remove != nullptr);
	CHECK(remove->text().toUTF8() == "Delete account…");
	CHECK(remove->hasStyleClass("button-destructive"));
	CHECK(html.find("id=\"account-delete-sentence\"") < html.find("id=\"delete-user-"));
	CHECK(html.find("id=\"new-claim-link-") < html.find("id=\"account-manage-delete\""));
}

TEST_CASE("Manage shows whether an account can receive mail, and never the address")
{
	// So a coach can answer "why did X not get the reset link" without opening
	// the database. Read-only: an address is the member's own to set, and a
	// coach who could set one could point it at themselves.
	manage_fixture f;

	const auto unconfirmed = f.db.create_user("grace", "Grace", auth::role::mentor, auth::actor::system())->user_id;
	REQUIRE(f.db.set_email(unconfirmed, "grace@example.org", auth::actor::user(unconfirmed)) ==
	        auth::email_error::none);

	const auto confirmed = f.db.create_user("kath", "Katherine", auth::role::mentor, auth::actor::system())->user_id;
	REQUIRE(f.db.set_email(confirmed, "kath@example.org", auth::actor::user(confirmed)) == auth::email_error::none);
	const auto token = f.db.mint_verification_token(confirmed, auth::actor::user(confirmed), "kath@example.org");
	REQUIRE(token.has_value());
	REQUIRE(f.db.redeem_verification(*token));

	const auto none = f.db.create_user("lin", "Lin", auth::role::mentor, auth::actor::system())->user_id;
	f.open(none);
	CHECK(text_of(*f.widget, "account-manage-meta").ends_with(" · No email address"));

	f.open(unconfirmed);
	CHECK(text_of(*f.widget, "account-manage-meta").ends_with(" · Not confirmed"));
	CHECK(render(*f.widget).find("grace@example.org") == std::string::npos);

	f.open(confirmed);
	CHECK(text_of(*f.widget, "account-manage-meta").ends_with(" · Confirmed"));
	CHECK(render(*f.widget).find("kath@example.org") == std::string::npos);
}

TEST_CASE("set up reads Yes once claimed, and Not yet with the link's date before")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};

	const auto created = db.create_user("ada", "Ada", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	auto user = db.find_user_by_id(created->user_id);
	REQUIRE(user.has_value());

	// Today, in the reader's order: no year for this year.
	const auto                        now = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
	const std::chrono::year_month_day today{now};
	const auto                        expected = "Not yet: link created " + display::short_date(today, {}, false);
	CHECK(admin::set_up_text(db, *user, {}, nullptr) == expected);

	// Day first for a reader who chose it.
	const display::date_format day_first{display::date_order::day_first, true};
	CHECK(admin::set_up_text(db, *user, day_first, nullptr) ==
	      "Not yet: link created " + display::short_date(today, day_first, false));

	REQUIRE(db.redeem_claim(created->claim_token, "a-perfectly-fine-passphrase").error == auth::claim_error::none);
	user = db.find_user_by_id(created->user_id);
	CHECK(admin::set_up_text(db, *user, {}, nullptr) == "Yes");
}

TEST_CASE("an account with no recorded link reads Not yet")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};

	auth::user_entry ghost;
	ghost.id       = 999;
	ghost.username = "ghost";
	CHECK(admin::set_up_text(db, ghost, {}, nullptr) == "Not yet");
}

TEST_CASE("the page form draws its own heading and a way back, and links its delete to a page")
{
	manage_fixture f;
	f.open(f.member_id, admin::account_mode::page);

	CHECK(text_of(*f.widget, "account-manage-heading") == "Ada Quill");
	const auto html = render(*f.widget);
	CHECK(html.find("<h2") == html.rfind("<h2"));
	REQUIRE(find_by_id<Wt::WAnchor>(*f.widget, "account-manage-back") != nullptr);

	auto* const remove = find_by_id<Wt::WAnchor>(*f.widget, "delete-user-" + std::to_string(f.member_id));
	REQUIRE(remove != nullptr);
	CHECK(remove->link().url().ends_with("admin/accounts/" + std::to_string(f.member_id) + "/delete"));
}

// ── Role ───────────────────────────────────────────────────────────────────

TEST_CASE("a role change through Manage takes effect")
{
	manage_fixture f;
	auto* const    picker = find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + std::to_string(f.member_id));
	REQUIRE(picker != nullptr);
	// Preselected to the current role.
	CHECK(picker->currentIndex() == role_index(auth::role::student));
	picker->setCurrentIndex(role_index(auth::role::mentor));
	click(*f.widget, "apply-role-" + std::to_string(f.member_id));

	CHECK(f.db.find_user("ada")->user_role == auth::role::mentor);
	CHECK(manage_success(*f.widget) == "Changed the role for 'ada' to Mentor.");
	CHECK(f.changed == 1);
}

TEST_CASE("the last manage_users holder cannot be demoted through Manage")
{
	// change_role does not refuse self-targeting, so the coach's own Manage
	// still has a role control: this is the last-manager guard catching the
	// specific choice, not the UI hiding the control.
	manage_fixture f;
	f.open(f.coach_id);
	auto* const picker = find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + std::to_string(f.coach_id));
	REQUIRE(picker != nullptr);
	picker->setCurrentIndex(role_index(auth::role::student));
	click(*f.widget, "apply-role-" + std::to_string(f.coach_id));

	CHECK(f.db.find_user("coach")->user_role == auth::role::coach);
	CHECK(manage_failure(*f.widget) ==
	      "That is the last account that can manage users. Give someone else the coach or admin role first "
	      "before changing this one.");
}

TEST_CASE("a role change attempted by an actor demoted mid-session is refused and changes nothing")
{
	// user_db re-derives the actor's authority from their row, never from the
	// session the screen holds — which still says manage_users here.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};
	const auto keeper_id = db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	const auto alice_id  = db.create_user("alice", "Alice", auth::role::student, auth::actor::system())->user_id;
	const auto mallory   = db.create_user("mallory", "Mallory", auth::role::admin, auth::actor::system())->user_id;
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, mallory, session));

	admin::account_manage widget{deps_for(db, session), alice_id, admin::account_mode::popup};
	auto* const           picker = find_by_id<Wt::WComboBox>(widget, "role-select-" + std::to_string(alice_id));
	REQUIRE(picker != nullptr);
	picker->setCurrentIndex(role_index(auth::role::mentor));

	REQUIRE(db.change_role(mallory, auth::role::mentor, auth::actor::user(keeper_id)) == auth::admin_error::none);
	REQUIRE(auth::can(session.capabilities, auth::capability::manage_users));

	click(widget, "apply-role-" + std::to_string(alice_id));
	CHECK(db.find_user("alice")->user_role == auth::role::student);
	CHECK(manage_failure(widget) == "You cannot make that change.");
}

// ── Claim link and QR ──────────────────────────────────────────────────────

namespace
{
	// Gives the account a password, as its holder redeeming a claim link does.
	void claim(auth::user_db& db, long long id)
	{
		const auto token = db.mint_claim_token(id, auth::actor::system());
		REQUIRE(token.has_value());
		REQUIRE(db.redeem_claim(*token, "a-perfectly-fine-passphrase").error == auth::claim_error::none);
	}

	const std::string claim_confirm_sentence =
	  "Anyone with this link can set a new password for Ada Quill (ada) and sign them out everywhere. "
	  "Their current password keeps working until then.";
} // namespace

TEST_CASE("no claim link for the viewer's own account, pointing to My account")
{
	// Whoever is looking at their own row is signed in, and sets their own
	// password from My account; a link for oneself has no use.
	manage_fixture f;
	f.open(f.coach_id);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "new-claim-link-" + std::to_string(f.coach_id)) == nullptr);
	// A sentence with a link inside it: "To change your own password, use
	// My account." — its parts, in order.
	auto* const note = find_by_id<Wt::WContainerWidget>(*f.widget, "account-claim-own-note");
	REQUIRE(note != nullptr);
	REQUIRE(note->count() == 3);
	CHECK(dynamic_cast<Wt::WText*>(note->widget(0))->text().toUTF8() == "To change your own password, use ");
	auto* const link = dynamic_cast<Wt::WAnchor*>(note->widget(1));
	REQUIRE(link != nullptr);
	CHECK(link->id() == "account-claim-own-link");
	CHECK(link->text().toUTF8() == "My account");
	CHECK(link->link().url().ends_with("members"));
	CHECK(dynamic_cast<Wt::WText*>(note->widget(2))->text().toUTF8() == ".");
}

TEST_CASE("an account not yet set up mints a claim link at once")
{
	manage_fixture f;
	f.mint_a_claim_link();
	// Nothing asked, in place or in the popup.
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-claim-action") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.confirm, "account-claim-action") == nullptr);
	CHECK_FALSE(f.confirm->is_open());
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") != nullptr);
	CHECK(manage_success(*f.widget) ==
	      "New claim link for 'ada'. Copy it below — it is shown once, and it replaces any earlier link.");
}

TEST_CASE("a claimed account asks first, naming whom, and only the confirmation mints")
{
	manage_fixture f;
	claim(f.db, f.member_id);
	f.open(f.member_id);
	const auto before = f.db.claim_token_count();

	auto* const opener = find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + std::to_string(f.member_id));
	REQUIRE(opener != nullptr);
	CHECK(opener->text().toUTF8() == "New claim link…");

	// Asked in the screen's popup, over Manage, which keeps its sections and
	// its heading underneath.
	f.mint_a_claim_link();
	CHECK(f.db.claim_token_count() == before);
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") == nullptr);
	CHECK(f.question() == "Make a new claim link?");
	CHECK(explanation_in(*f.confirm) == claim_confirm_sentence);
	CHECK(f.title == "Ada Quill");
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + std::to_string(f.member_id)) != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-claim-action") == nullptr);

	const auto html = render(*f.confirm);
	CHECK(html.find("id=\"account-claim-safe\"") < html.find("id=\"account-claim-action\""));
	auto* const confirm = find_by_id<Wt::WPushButton>(*f.confirm, "account-claim-action");
	REQUIRE(confirm != nullptr);
	CHECK(confirm->text().toUTF8() == "Make a new link");
	CHECK(confirm->hasStyleClass("button-secondary"));
	CHECK_FALSE(confirm->hasStyleClass("button-destructive"));
	CHECK(find_by_id<Wt::WPushButton>(*f.confirm, "account-claim-safe")->text().toUTF8() == "Cancel");

	click(*f.confirm, "account-claim-safe");
	CHECK_FALSE(f.confirm->is_open());
	CHECK(f.db.claim_token_count() == before);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + std::to_string(f.member_id)) != nullptr);
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") == nullptr);

	f.mint_a_claim_link();
	click(*f.confirm, "account-claim-action");
	CHECK_FALSE(f.confirm->is_open());
	CHECK(f.db.claim_token_count() == before + 1);
	CHECK(f.title == "Ada Quill");
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") != nullptr);
	CHECK(manage_success(*f.widget) ==
	      "New claim link for 'ada'. Copy it below — it is shown once, and it replaces any earlier link.");
}

TEST_CASE("a button built before the account was set up still asks once it is")
{
	// Manage left open on a new account while its holder claims it on their
	// phone: the press re-checks, so the takeover link is never one click.
	manage_fixture f;
	REQUIRE(find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + std::to_string(f.member_id)) != nullptr);
	claim(f.db, f.member_id);
	const auto before = f.db.claim_token_count();

	f.mint_a_claim_link();
	CHECK(f.db.claim_token_count() == before);
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") == nullptr);
	CHECK(f.question() == "Make a new claim link?");
	CHECK(explanation_in(*f.confirm) == claim_confirm_sentence);
}

TEST_CASE("a claim confirmation pressed after the actor is demoted mints nothing")
{
	// No popup handed in: the confirmation in place of the sections.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};
	const auto keeper_id = db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	const auto mallory   = db.create_user("mallory", "Mallory", auth::role::admin, auth::actor::system())->user_id;
	claim(db, keeper_id);
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, mallory, session));

	admin::account_manage widget{deps_for(db, session), keeper_id, admin::account_mode::popup};
	click(widget, "new-claim-link-" + std::to_string(keeper_id));
	REQUIRE(find_by_id<Wt::WPushButton>(widget, "account-claim-action") != nullptr);
	REQUIRE(db.change_role(mallory, auth::role::mentor, auth::actor::user(keeper_id)) == auth::admin_error::none);
	const auto before = db.claim_token_count();

	click(widget, "account-claim-action");
	CHECK(db.claim_token_count() == before);
	CHECK(find_by_id<Wt::WText>(widget, "claim-link") == nullptr);
	CHECK(manage_failure(widget) == "You no longer have permission to manage users.");
}

TEST_CASE("the claim confirmation is never offered on one's own account")
{
	// /admin/accounts/<own id>/claim-link, typed or forged.
	manage_fixture f;
	f.open(f.coach_id, admin::account_mode::page);
	const auto before = f.db.claim_token_count();
	f.widget->show_claim_confirm();
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-claim-action") == nullptr);
	CHECK_FALSE(f.confirm->is_open());
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-claim-own-note") != nullptr);
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") == nullptr);
	CHECK(f.db.claim_token_count() == before);
}

TEST_CASE("the claim confirmation page for an account not yet set up mints nothing until pressed")
{
	// Opening /admin/accounts/<id>/claim-link is a page load, and a reload or a
	// restored tab is one too: minting there would replace the link just
	// handed out. The sections instead, whose button mints at once.
	manage_fixture f;
	f.open(f.member_id, admin::account_mode::page);
	const auto token = f.db.mint_claim_token(f.member_id, auth::actor::system());
	REQUIRE(token.has_value());

	f.widget->show_claim_confirm();
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-claim-action") == nullptr);
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") == nullptr);
	CHECK(f.db.claim_token_user(*token) == f.member_id);
	CHECK(text_of(*f.widget, "account-manage-heading") == "Ada Quill");

	f.mint_a_claim_link();
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") != nullptr);
	CHECK_FALSE(f.db.claim_token_user(*token).has_value());
}

TEST_CASE("the page form links a claimed account's new claim link to a page that asks in place")
{
	manage_fixture f;
	claim(f.db, f.member_id);
	f.open(f.member_id, admin::account_mode::page);
	auto* const link = find_by_id<Wt::WAnchor>(*f.widget, "new-claim-link-" + std::to_string(f.member_id));
	REQUIRE(link != nullptr);
	CHECK(link->link().url().ends_with("admin/accounts/" + std::to_string(f.member_id) + "/claim-link"));

	// In place of the sections, never the popup: a page has none.
	f.widget->show_claim_confirm();
	CHECK_FALSE(f.confirm->is_open());
	CHECK(text_of(*f.widget, "account-claim-question") == "Make a new claim link?");
	CHECK(explanation_in(*f.widget) == claim_confirm_sentence);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "role-select-" + std::to_string(f.member_id)) == nullptr);
	const auto html = render(*f.widget);
	CHECK(html.find("id=\"account-claim-safe\"") < html.find("id=\"account-claim-action\""));

	// Cancel goes back to the account's own page.
	click(*f.widget, "account-claim-safe");
	CHECK(f.app.internalPath() == "/admin/accounts/" + std::to_string(f.member_id));
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-claim-action") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "role-select-" + std::to_string(f.member_id)) != nullptr);

	f.widget->show_claim_confirm();
	click(*f.widget, "account-claim-action");
	CHECK(find_by_id<Wt::WText>(*f.widget, "claim-link") != nullptr);
	CHECK(text_of(*f.widget, "account-manage-heading") == "Ada Quill");
}

TEST_CASE("minting a new claim link surfaces a working link and invalidates the old one")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};
	const auto coach   = db.create_user("coach", "Coach", auth::role::coach, auth::actor::system())->user_id;
	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, coach, session));

	admin::account_manage widget{deps_for(db, session), created->user_id, admin::account_mode::popup};
	REQUIRE(find_by_id<Wt::WText>(widget, "claim-link") == nullptr);

	click(widget, "new-claim-link-" + std::to_string(created->user_id));
	const auto shown = text_of(widget, "claim-link");
	const auto slash = shown.rfind('/');
	REQUIRE(slash != std::string::npos);
	const auto token = shown.substr(slash + 1);
	CHECK(token.size() == 64);
	CHECK(db.claim_token_user(token) == created->user_id);
	CHECK_FALSE(db.claim_token_user(created->claim_token).has_value());
	CHECK(manage_success(widget) ==
	      "New claim link for 'alice'. Copy it below — it is shown once, and it replaces any earlier link.");
}

TEST_CASE("minting a new claim link is refused for an actor demoted mid-session")
{
	// A fresh claim link is a complete takeover of the account it names.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};
	const auto keeper_id = db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	const auto mallory   = db.create_user("mallory", "Mallory", auth::role::admin, auth::actor::system())->user_id;
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, mallory, session));

	admin::account_manage widget{deps_for(db, session), keeper_id, admin::account_mode::popup};
	REQUIRE(db.change_role(mallory, auth::role::mentor, auth::actor::user(keeper_id)) == auth::admin_error::none);
	const auto before = db.claim_token_count();

	click(widget, "new-claim-link-" + std::to_string(keeper_id));
	CHECK(db.claim_token_count() == before);
	CHECK(find_by_id<Wt::WText>(widget, "claim-link") == nullptr);
	CHECK(manage_failure(widget) == "You no longer have permission to manage users.");
}

TEST_CASE("the claim link is shown as an absolute URL")
{
	manage_fixture f;
	f.mint_a_claim_link();
	CHECK(f.claim_link_text().find("https://northtownrobotics.com/claim/") != std::string::npos);
	CHECK(f.claim_url_from_link_text().size() == test_site_url.size() + std::string{"/claim/"}.size() + 64);
}

TEST_CASE("a QR code is rendered beside the claim link, inline and nowhere else")
{
	manage_fixture f;
	f.mint_a_claim_link();

	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);
	const auto html = render(*f.widget);
	CHECK(html.find("<svg") != std::string::npos);
	// (The Copy button's data-copied-icon attribute holds escaped markup; text escaped is the fault.)
	CHECK(html.find(">&lt;svg") == std::string::npos);
	// No data: URI and no download: the token reaches the page as inline SVG
	// and in no other form.
	CHECK(html.find("data:") == std::string::npos);
	CHECK(html.find("download") == std::string::npos);
}

TEST_CASE("the QR encodes exactly the URL the link text shows")
{
	manage_fixture f;
	f.mint_a_claim_link();

	const auto shown = f.claim_url_from_link_text();
	REQUIRE(shown.find("https://northtownrobotics.com/claim/") == 0);
	const auto expected_svg = qr::svg_for(shown, "QR code for this claim link");
	REQUIRE(expected_svg.has_value());

	// Compared after the same XHTML filtering the widget's WText applies.
	Wt::WText filtered_expectation;
	filtered_expectation.setTextFormat(Wt::TextFormat::XHTML);
	filtered_expectation.setText(Wt::WString::fromUTF8(*expected_svg));
	CHECK(f.qr_svg_markup() == filtered_expectation.text().toUTF8());
}

TEST_CASE("no QR is shown until a mint, and a fresh Manage starts without one")
{
	manage_fixture f;
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);

	f.mint_a_claim_link();
	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);

	// "Shown once" is a promise about the next opening too: the raw token
	// only ever existed in the response that minted it.
	f.open(f.member_id);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") == nullptr);
}

TEST_CASE("the QR disappears exactly when the link text does")
{
	manage_fixture f;
	const auto     keeper = f.db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	f.mint_a_claim_link();

	// An unrelated rebuild keeps both.
	click(*f.widget, "apply-role-" + std::to_string(f.member_id));
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);

	// A re-mint that fails clears both, together.
	REQUIRE(f.db.change_role(f.coach_id, auth::role::mentor, auth::actor::user(keeper)) == auth::admin_error::none);
	f.mint_a_claim_link();
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") == nullptr);
}

TEST_CASE("the link text comes before the QR in the DOM")
{
	manage_fixture f;
	f.mint_a_claim_link();
	const auto html    = render(*f.widget);
	const auto link_at = html.find("id=\"claim-link\"");
	const auto qr_at   = html.find("id=\"claim-qr\"");
	REQUIRE(link_at != std::string::npos);
	REQUIRE(qr_at != std::string::npos);
	CHECK(link_at < qr_at);
}

// ── Delete ─────────────────────────────────────────────────────────────────

TEST_CASE("Delete account… asks over Manage, naming whom and what, and only the typed confirmation deletes")
{
	manage_fixture f;
	const auto     opener_id = "delete-user-" + std::to_string(f.member_id);
	click(*f.widget, opener_id);
	CHECK(f.db.find_user("ada").has_value());
	REQUIRE(f.confirm->is_open());
	CHECK(f.question() == "Delete this account?");
	CHECK(explanation_in(*f.confirm) ==
	      "Delete Ada Quill (ada)? Removes the account, its sign-in, its task assignments and its attendance "
	      "record. This cannot be undone.");
	// Manage stays as it was underneath.
	CHECK(f.title == "Ada Quill");
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, opener_id) != nullptr);

	// The way back first, the destructive button second; the field between
	// asks for the username, and the action waits for it in the browser.
	const auto html = render(*f.confirm);
	CHECK(html.find("Type ada to confirm.") != std::string::npos);
	CHECK(html.find("id=\"delete-account-typed\"") < html.find("id=\"delete-account-safe\""));
	CHECK(html.find("id=\"delete-account-safe\"") < html.find("id=\"delete-account-action\""));
	auto* const action = find_by_id<Wt::WPushButton>(*f.confirm, "delete-account-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Delete account");
	CHECK(action->hasStyleClass("button-destructive"));
	CHECK(action->attributeValue("disabled").toUTF8() == "disabled");
	CHECK(
	  find_by_id<Wt::WLineEdit>(*f.confirm, "delete-account-typed")->attributeValue("data-confirm-must").toUTF8() ==
	  "ada");

	click(*f.confirm, "delete-account-safe");
	CHECK_FALSE(f.confirm->is_open());
	CHECK(f.db.find_user("ada").has_value());
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, opener_id) != nullptr);

	// A forged press with the wrong text: refused on the server, kept open.
	click(*f.widget, opener_id);
	type_into(*f.confirm, "delete-account-typed", "Ada");
	click(*f.confirm, "delete-account-action");
	CHECK(f.db.find_user("ada").has_value());
	CHECK(f.confirm->is_open());
	CHECK(text_of(*f.confirm, "delete-account-typed-error") == "What you typed does not match.");

	type_into(*f.confirm, "delete-account-typed", " ada ");
	click(*f.confirm, "delete-account-action");
	CHECK_FALSE(f.db.find_user("ada").has_value());
	CHECK(f.deleted == "Deleted the account 'ada'.");
}

TEST_CASE("perform_delete checks the typed username again before deleting")
{
	// The handler both forms call: whatever the form did, a mismatch deletes
	// nothing and says what to type.
	manage_fixture f;
	const auto     bob = f.db.create_user("bob", "Bob Ray", auth::role::student, auth::actor::system())->user_id;
	f.open(bob, admin::account_mode::page);
	for(const auto* const typed: {"Bob", "b ob", ""})
	{
		INFO(typed);
		f.widget->perform_delete(typed);
		CHECK(f.db.find_user("bob").has_value());
		CHECK(manage_failure(*f.widget) == "Type bob to confirm.");
	}
	f.widget->perform_delete("  bob ");
	CHECK_FALSE(f.db.find_user("bob").has_value());
	CHECK(manage_success(*f.widget) == "Deleted the account 'bob'.");
}

TEST_CASE("no delete control for the viewer's own account, saying why")
{
	// remove_user refuses self-removal, so a button offering it would be a
	// control that always fails.
	manage_fixture f;
	f.open(f.coach_id);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "delete-user-" + std::to_string(f.coach_id)) == nullptr);
	CHECK(render(*f.widget).find("You cannot delete your own account. Ask another coach or admin.") !=
	      std::string::npos);
}

TEST_CASE("no delete control for the last manage_users holder, saying why")
{
	manage_fixture f;
	const auto     other = f.db.create_user("other", "Other", auth::role::coach, auth::actor::system())->user_id;
	REQUIRE(f.db.manager_count() == 2);
	f.open(other);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "delete-user-" + std::to_string(other)) != nullptr);

	// The viewer demoted, so the other coach is the last manager.
	const auto keeper = f.db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	REQUIRE(f.db.change_role(f.coach_id, auth::role::mentor, auth::actor::user(keeper)) == auth::admin_error::none);
	REQUIRE(f.db.remove_user(keeper, auth::actor::user(other)) == auth::admin_error::none);
	REQUIRE(f.db.manager_count() == 1);
	f.open(other);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "delete-user-" + std::to_string(other)) == nullptr);
	CHECK(render(*f.widget).find("That is the last account that can manage users. Give someone else the coach "
	                             "or admin role first.") != std::string::npos);
}

TEST_CASE("a deletion by an actor demoted mid-session is refused and changes nothing")
{
	manage_fixture f;
	const auto     keeper = f.db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	click(*f.widget, "delete-user-" + std::to_string(f.member_id));
	REQUIRE(f.db.change_role(f.coach_id, auth::role::mentor, auth::actor::user(keeper)) == auth::admin_error::none);

	type_into(*f.confirm, "delete-account-typed", "ada");
	click(*f.confirm, "delete-account-action");
	CHECK(f.db.find_user("ada").has_value());
	CHECK_FALSE(f.confirm->is_open());
	CHECK(manage_failure(*f.widget) == "You no longer have permission to manage users.");
	CHECK(f.deleted.empty());
}

TEST_CASE("a page deletion asks for the username in place, and says so in place, with a way back")
{
	manage_fixture f;
	f.open(f.member_id, admin::account_mode::page);
	f.widget->show_delete_confirm();
	CHECK_FALSE(f.confirm->is_open());
	CHECK(text_of(*f.widget, "account-manage-heading") == "Ada Quill");
	CHECK(text_of(*f.widget, "delete-account-question") == "Delete this account?");
	REQUIRE(find_by_id<Wt::WLineEdit>(*f.widget, "delete-account-typed") != nullptr);
	// Without JavaScript nothing would enable it: never disabled in place.
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "delete-account-action")->attributeValue("disabled").empty());

	type_into(*f.widget, "delete-account-typed", "ADA");
	click(*f.widget, "delete-account-action");
	CHECK(f.db.find_user("ada").has_value());
	CHECK(text_of(*f.widget, "delete-account-typed-error") == "What you typed does not match.");

	click(*f.widget, "delete-account-safe");
	CHECK(f.db.find_user("ada").has_value());
	CHECK(f.app.internalPath() == "/admin/accounts/" + std::to_string(f.member_id));
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "delete-user-" + std::to_string(f.member_id)) != nullptr);

	f.widget->show_delete_confirm();
	type_into(*f.widget, "delete-account-typed", "ada");
	click(*f.widget, "delete-account-action");
	CHECK_FALSE(f.db.find_user("ada").has_value());
	CHECK(manage_success(*f.widget) == "Deleted the account 'ada'.");
	CHECK(find_by_id<Wt::WAnchor>(*f.widget, "account-manage-back") != nullptr);
}

// ── Deleted meanwhile ──────────────────────────────────────────────────────

TEST_CASE("acting on an account someone else deleted hands it to the screen")
{
	for(const auto* const action: {"role", "mint", "delete"})
	{
		INFO(action);
		manage_fixture f;
		if(std::string{action} == "delete")
		{
			click(*f.widget, "delete-user-" + std::to_string(f.member_id));
		}
		REQUIRE(f.db.remove_user(f.member_id, auth::actor::system()) == auth::admin_error::none);

		if(std::string{action} == "role")
		{
			click(*f.widget, "apply-role-" + std::to_string(f.member_id));
		}
		else if(std::string{action} == "mint")
		{
			click(*f.widget, "new-claim-link-" + std::to_string(f.member_id));
		}
		else
		{
			type_into(*f.confirm, "delete-account-typed", "ada");
			click(*f.confirm, "delete-account-action");
		}
		CHECK(f.gone == 1);
		CHECK(f.deleted.empty());
	}
}

TEST_CASE("a page for an account deleted meanwhile says That account no longer exists.")
{
	manage_fixture f;
	f.open(f.member_id, admin::account_mode::page);
	REQUIRE(f.db.remove_user(f.member_id, auth::actor::system()) == auth::admin_error::none);
	click(*f.widget, "apply-role-" + std::to_string(f.member_id));
	CHECK(manage_failure(*f.widget) == "That account no longer exists.");
	CHECK(find_by_id<Wt::WAnchor>(*f.widget, "account-manage-back") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "apply-role-" + std::to_string(f.member_id)) == nullptr);

	// And a page opened for it afterwards.
	f.open(f.member_id, admin::account_mode::page);
	CHECK_FALSE(f.widget->found());
	CHECK(manage_failure(*f.widget) == "That account no longer exists.");
}

// ── The attendance-editing grant ───────────────────────────────────────────

namespace
{
	// The browser's side of the environment, fixed before the application
	// is built: the grant rows are switches with JavaScript, buttons without.
	struct grant_environment
	{
		Wt::Test::WTestEnvironment env;
		explicit grant_environment(bool ajax) { env.setAjax(ajax); }
	};

	struct grant_fixture: grant_environment
	{
		Wt::WApplication                       app{env};
		test_support::toast_capture            toasts;
		auth::user_db                          db{":memory:"};
		auth::session_data                     session;
		long long                              admin_id{0};
		long long                              coach_id{0};
		long long                              mentor_id{0};
		long long                              student_id{0};
		long long                              parent_id{0};
		std::unique_ptr<admin::account_manage> widget;

		explicit grant_fixture(bool ajax = false): grant_environment{ajax}
		{
			admin_id   = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			coach_id   = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
			mentor_id  = db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;
			student_id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
			parent_id  = db.create_user("pat", "Pat", auth::role::parent, auth::actor::system())->user_id;
		}

		void view(long long viewer, long long target)
		{
			session = auth::session_data{};
			REQUIRE(sign_in_for_test(db, viewer, session));
			widget = std::make_unique<admin::account_manage>(deps_for(db, session), target, admin::account_mode::popup);
		}

		Wt::WPushButton* control_for(long long id) const
		{
			return find_by_id<Wt::WPushButton>(*widget, "attendance-editor-" + std::to_string(id));
		}
	};
} // namespace

TEST_CASE("an admin sees the attendance-editing control for coaches and admins only")
{
	grant_fixture f;
	for(const auto id: {f.coach_id, f.admin_id})
	{
		f.view(f.admin_id, id);
		REQUIRE(f.control_for(id) != nullptr);
		CHECK(name_of(f.control_for(id)) == "Allow attendance editing");
		CHECK(text_of(*f.widget, "attendance-editor-state-" + std::to_string(id)) == "No");
	}
	for(const auto id: {f.mentor_id, f.student_id, f.parent_id})
	{
		INFO("account " << id);
		f.view(f.admin_id, id);
		CHECK(f.control_for(id) == nullptr);
	}
}

TEST_CASE("a coach sees no attendance-editing control at all")
{
	grant_fixture f;
	REQUIRE(f.db.set_attendance_editor(auth::actor::user(f.admin_id), f.coach_id, true));
	for(const auto id: {f.admin_id, f.coach_id, f.mentor_id, f.student_id, f.parent_id})
	{
		INFO("account " << id);
		f.view(f.coach_id, id);
		CHECK(f.control_for(id) == nullptr);
		CHECK(render(*f.widget).find("attendance editing") == std::string::npos);
	}
}

TEST_CASE("an admin grants and removes attendance editing from Manage")
{
	grant_fixture f;
	f.view(f.admin_id, f.coach_id);

	click(*f.widget, "attendance-editor-" + std::to_string(f.coach_id));
	CHECK(f.db.is_attendance_editor(f.coach_id));
	CHECK(text_of(*f.widget, "attendance-editor-state-" + std::to_string(f.coach_id)) == "Yes");
	REQUIRE(f.control_for(f.coach_id) != nullptr);
	CHECK(name_of(f.control_for(f.coach_id)) == "Remove attendance editing");
	CHECK(manage_success(*f.widget) == "'cass' can now edit attendance.");

	click(*f.widget, "attendance-editor-" + std::to_string(f.coach_id));
	CHECK_FALSE(f.db.is_attendance_editor(f.coach_id));
	CHECK(name_of(f.control_for(f.coach_id)) == "Allow attendance editing");
	CHECK(manage_success(*f.widget) == "'cass' can no longer edit attendance.");

	// Granting themselves: the screen's own session picks it up at once.
	f.view(f.admin_id, f.admin_id);
	click(*f.widget, "attendance-editor-" + std::to_string(f.admin_id));
	CHECK(f.db.is_attendance_editor(f.admin_id));
	CHECK(auth::can(f.session.capabilities, auth::capability::edit_attendance));
}

TEST_CASE("a demoted admin's stale Manage cannot grant attendance editing")
{
	grant_fixture f;
	f.view(f.admin_id, f.coach_id);
	const auto other = f.db.create_user("other", "Other", auth::role::admin, auth::actor::system())->user_id;
	REQUIRE(f.db.change_role(f.admin_id, auth::role::coach, auth::actor::user(other)) == auth::admin_error::none);

	click(*f.widget, "attendance-editor-" + std::to_string(f.coach_id));
	CHECK_FALSE(f.db.is_attendance_editor(f.coach_id));
	CHECK(manage_failure(*f.widget) == "You cannot change attendance editing for 'cass'.");
}

// ── The photo and drafting grants ───────────────────────────────────────────

TEST_CASE("Manage shows the two content-grant rows for a student or mentor, and uploading alone for a parent")
{
	grant_fixture f;
	const auto    key = [](const char* stem, long long id) { return std::string{stem} + std::to_string(id); };
	f.view(f.admin_id, f.parent_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, key("content-drafter-", f.parent_id)) == nullptr);
	CHECK(render(*f.widget).find("Drafting content") == std::string::npos);
	{
		auto* const photos = find_by_id<Wt::WPushButton>(*f.widget, key("photo-uploader-", f.parent_id));
		REQUIRE(photos != nullptr);
		CHECK(name_of(photos) == "Allow uploading photos");
		CHECK(render(*f.widget).find("Included with drafting") == std::string::npos);
	}
	for(const auto id: {f.student_id, f.mentor_id})
	{
		INFO("account " << id);
		f.view(f.admin_id, id);
		auto* const drafting = find_by_id<Wt::WPushButton>(*f.widget, key("content-drafter-", id));
		auto* const photos   = find_by_id<Wt::WPushButton>(*f.widget, key("photo-uploader-", id));
		REQUIRE(drafting != nullptr);
		REQUIRE(photos != nullptr);
		CHECK(name_of(drafting) == "Allow drafting site content");
		CHECK(name_of(photos) == "Allow uploading photos");
	}
	for(const auto id: {f.coach_id, f.admin_id})
	{
		f.view(f.admin_id, id);
		CHECK(find_by_id<Wt::WPushButton>(*f.widget, key("content-drafter-", id)) == nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*f.widget, key("photo-uploader-", id)) == nullptr);
	}
	// A viewer without manage_users never sees them.
	f.view(f.mentor_id, f.student_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, key("content-drafter-", f.student_id)) == nullptr);
}

TEST_CASE("an admin grants and removes drafting and photo uploading from Manage")
{
	grant_fixture f;
	const auto    id = std::to_string(f.student_id);
	f.view(f.admin_id, f.student_id);

	click(*f.widget, "photo-uploader-" + id);
	CHECK(f.db.find_user_by_id(f.student_id)->photo_uploader);
	CHECK(text_of(*f.widget, "photo-uploader-state-" + id) == "Yes");
	CHECK(manage_success(*f.widget) == "'sam' can now upload photos.");
	click(*f.widget, "photo-uploader-" + id);
	CHECK_FALSE(f.db.find_user_by_id(f.student_id)->photo_uploader);

	click(*f.widget, "content-drafter-" + id);
	CHECK(f.db.find_user_by_id(f.student_id)->content_drafter);
	CHECK(text_of(*f.widget, "content-drafter-state-" + id) == "Yes");
	CHECK(manage_success(*f.widget) == "'sam' can now draft site content.");
	// Photos are included with drafting: no button, and the sentence says so.
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "photo-uploader-" + id) == nullptr);
	CHECK(text_of(*f.widget, "photo-uploader-state-" + id) == "Included with drafting");

	click(*f.widget, "content-drafter-" + id);
	CHECK_FALSE(f.db.find_user_by_id(f.student_id)->content_drafter);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "photo-uploader-" + id) != nullptr);
}

TEST_CASE("a demoted admin's stale Manage cannot grant drafting")
{
	grant_fixture f;
	f.view(f.admin_id, f.student_id);
	const auto other = f.db.create_user("other", "Other", auth::role::admin, auth::actor::system())->user_id;
	REQUIRE(f.db.change_role(f.admin_id, auth::role::mentor, auth::actor::user(other)) == auth::admin_error::none);

	click(*f.widget, "content-drafter-" + std::to_string(f.student_id));
	CHECK_FALSE(f.db.find_user_by_id(f.student_id)->content_drafter);
}

// ── Changing their own name, and the task grant ────────────────────────────

namespace
{
	std::vector<std::string> event_types(auth::user_db& db, long long subject)
	{
		std::vector<std::string> out;
		for(const auto& e: db.events_for(subject))
		{
			out.push_back(e.event_type);
		}
		return out;
	}

	bool has_event(auth::user_db& db, long long subject, const std::string& type)
	{
		return std::ranges::contains(event_types(db, subject), type);
	}
} // namespace

TEST_CASE("Permissions lists 'Allow changing their own name' Yes for a new student and 'Allow creating, assigning "
          "and archiving tasks' No")
{
	grant_fixture f;
	const auto    id = std::to_string(f.student_id);
	f.view(f.coach_id, f.student_id);

	auto* const name_button = find_by_id<Wt::WPushButton>(*f.widget, "name-self-service-" + id);
	REQUIRE(name_button != nullptr);
	CHECK(text_of(*f.widget, "name-self-service-state-" + id) == "Yes");
	CHECK(name_of(name_button) == "Remove changing their own name");

	auto* const task_button = find_by_id<Wt::WPushButton>(*f.widget, "task-creator-" + id);
	REQUIRE(task_button != nullptr);
	CHECK(text_of(*f.widget, "task-creator-state-" + id) == "No");
	CHECK(name_of(task_button) == "Allow creating, assigning and archiving tasks");

	const auto html = render(*f.widget);
	CHECK(html.find("Changing their own name") != std::string::npos);
	CHECK(html.find("Creating, assigning and archiving tasks") != std::string::npos);

	// A mentor may hold the task grant too.
	f.view(f.coach_id, f.mentor_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "task-creator-" + std::to_string(f.mentor_id)) != nullptr);
}

TEST_CASE("the task row is absent for a parent and a coach")
{
	grant_fixture f;
	for(const auto id: {f.parent_id, f.coach_id, f.admin_id})
	{
		INFO("account " << id);
		f.view(f.admin_id, id);
		CHECK(find_by_id<Wt::WPushButton>(*f.widget, "task-creator-" + std::to_string(id)) == nullptr);
		CHECK(text_of(*f.widget, "task-creator-state-" + std::to_string(id)).empty());
	}
	// The name row is still there for them: it may be held by any role.
	f.view(f.admin_id, f.parent_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "name-self-service-" + std::to_string(f.parent_id)) != nullptr);
	f.view(f.admin_id, f.coach_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "name-self-service-" + std::to_string(f.coach_id)) != nullptr);
}

TEST_CASE("the name row is absent on one's own account")
{
	grant_fixture f;
	f.view(f.coach_id, f.coach_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "name-self-service-" + std::to_string(f.coach_id)) == nullptr);
	CHECK(text_of(*f.widget, "name-self-service-state-" + std::to_string(f.coach_id)).empty());
}

TEST_CASE("neither row is shown to a viewer without manage_users")
{
	grant_fixture f;
	f.view(f.mentor_id, f.student_id);
	const auto id = std::to_string(f.student_id);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "name-self-service-" + id) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "task-creator-" + id) == nullptr);
}

TEST_CASE("Allow and Remove record auth_event rows")
{
	grant_fixture f;
	const auto    id = std::to_string(f.student_id);
	f.view(f.coach_id, f.student_id);

	click(*f.widget, "task-creator-" + id);
	CHECK(f.db.find_user_by_id(f.student_id)->task_creator);
	CHECK(text_of(*f.widget, "task-creator-state-" + id) == "Yes");
	CHECK(name_of(find_by_id<Wt::WPushButton>(*f.widget, "task-creator-" + id)) ==
	      "Remove creating, assigning and archiving tasks");
	CHECK(manage_success(*f.widget) == "'sam' can now create, assign and archive tasks.");
	CHECK(has_event(f.db, f.student_id, "task_grant_given"));

	click(*f.widget, "task-creator-" + id);
	CHECK_FALSE(f.db.find_user_by_id(f.student_id)->task_creator);
	CHECK(manage_success(*f.widget) == "'sam' can no longer create, assign and archive tasks.");
	CHECK(has_event(f.db, f.student_id, "task_grant_removed"));

	click(*f.widget, "name-self-service-" + id);
	CHECK_FALSE(f.db.find_user_by_id(f.student_id)->name_self_service);
	CHECK(text_of(*f.widget, "name-self-service-state-" + id) == "No");
	CHECK(name_of(find_by_id<Wt::WPushButton>(*f.widget, "name-self-service-" + id)) ==
	      "Allow changing their own name");
	CHECK(manage_success(*f.widget) == "'sam' can no longer change their own name.");
	CHECK(has_event(f.db, f.student_id, "name_permission_removed"));

	click(*f.widget, "name-self-service-" + id);
	CHECK(f.db.find_user_by_id(f.student_id)->name_self_service);
	CHECK(manage_success(*f.widget) == "'sam' can now change their own name.");
	CHECK(has_event(f.db, f.student_id, "name_permission_given"));
}

TEST_CASE("a demoted coach's stale Manage cannot give the task grant, and says so")
{
	grant_fixture f;
	f.view(f.coach_id, f.student_id);
	REQUIRE(f.db.change_role(f.coach_id, auth::role::mentor, auth::actor::user(f.admin_id)) ==
	        auth::admin_error::none);

	click(*f.widget, "task-creator-" + std::to_string(f.student_id));
	CHECK_FALSE(f.db.find_user_by_id(f.student_id)->task_creator);
	CHECK_FALSE(has_event(f.db, f.student_id, "task_grant_given"));
	CHECK(manage_failure(*f.widget) == "You cannot change whether 'sam' can create, assign and archive tasks.");
}

// ── The attendance number ──────────────────────────────────────────────────

namespace
{
	struct number_fixture
	{
		Wt::Test::WTestEnvironment             env;
		Wt::WApplication                       app{env};
		test_support::toast_capture            toasts;
		auth::user_db                          db{":memory:"};
		attendance::attendance_db              store{":memory:", attendance::people_from(db)};
		auth::session_data                     session;
		long long                              admin_id{0};
		long long                              editor_id{0};
		long long                              coach_id{0};
		long long                              student_id{0};
		long long                              other_student_id{0};
		long long                              mentor_id{0};
		std::unique_ptr<admin::account_manage> widget;

		number_fixture()
		{
			admin_id         = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			editor_id        = db.create_user("eddie", "Eddie", auth::role::coach, auth::actor::system())->user_id;
			coach_id         = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
			student_id       = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
			other_student_id = db.create_user("ria", "Ria", auth::role::student, auth::actor::system())->user_id;
			mentor_id        = db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;
			REQUIRE(db.set_attendance_editor(auth::actor::user(admin_id), editor_id, true));
			store.set_editors(attendance::editors_from(db));
		}

		void view(long long viewer, long long target, attendance::attendance_db* attendance)
		{
			session = auth::session_data{};
			REQUIRE(sign_in_for_test(db, viewer, session));
			widget = std::make_unique<admin::account_manage>(deps_for(db, session, attendance), target,
			                                                 admin::account_mode::popup);
		}

		Wt::WLineEdit* field_for(long long id) const
		{
			return find_by_id<Wt::WLineEdit>(*widget, "attendance-number-" + std::to_string(id));
		}

		// Types into the field and presses Save number, on Manage for `id`.
		void save(long long id, const std::string& number)
		{
			if(widget == nullptr || widget->user_id() != id)
			{
				view(session.user_id, id, &store);
			}
			auto* const field = field_for(id);
			REQUIRE(field != nullptr);
			field->setText(Wt::WString::fromUTF8(number));
			click(*widget, "attendance-number-save-" + std::to_string(id));
		}

		// Whichever of the two the last press said.
		std::string said() const
		{
			const auto failure = manage_failure(*widget);
			return failure.empty() ? manage_success(*widget) : failure;
		}
	};
} // namespace

TEST_CASE("an attendance editor sees a number field for students only")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	REQUIRE(f.field_for(f.student_id) != nullptr);
	CHECK(render(*f.widget).find("for=\"attendance-number-" + std::to_string(f.student_id) + "\"") !=
	      std::string::npos);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "attendance-number-save-" + std::to_string(f.student_id))
	        ->text()
	        .toUTF8() == "Save number");

	for(const auto id: {f.admin_id, f.editor_id, f.coach_id, f.mentor_id})
	{
		INFO("account " << id);
		f.view(f.editor_id, id, &f.store);
		CHECK(f.field_for(id) == nullptr);
	}
}

TEST_CASE("the attendance number's rule is a help button beside its label, named by the field's aria-describedby")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	const auto id = std::to_string(f.student_id);
	REQUIRE(f.field_for(f.student_id) != nullptr);
	const auto field_id = "attendance-number-" + id;
	CHECK(f.field_for(f.student_id)->attributeValue("aria-describedby").toUTF8() == field_id + "-help-text");
	const auto* const help = find_by_id<Wt::WText>(*f.widget, field_id + "-help-text");
	REQUIRE(help != nullptr);
	CHECK(help->text().toUTF8() == "The student's 6-digit school ID.");
	CHECK(help->textFormat() == Wt::TextFormat::Plain);
	const auto* const button = find_by_id<Wt::WPushButton>(*f.widget, field_id + "-help-button");
	REQUIRE(button != nullptr);
	// Beside the label, in the label's cell: not a line under the field.
	REQUIRE(button->parent() != nullptr);
	CHECK(dynamic_cast<const Wt::WWebWidget*>(button->parent())->hasStyleClass("account-manage-label"));
	CHECK(find_by_id<Wt::WText>(*f.widget, "attendance-number-hint-" + id) == nullptr);
}

TEST_CASE("a viewer without edit_attendance sees no number field")
{
	number_fixture f;
	REQUIRE_FALSE(f.store.assign_number(f.student_id, "001234").has_value());
	for(const auto viewer: {f.coach_id, f.admin_id})
	{
		INFO("viewer " << viewer);
		f.view(viewer, f.student_id, &f.store);
		CHECK(f.field_for(f.student_id) == nullptr);
		const auto html = render(*f.widget);
		CHECK(html.find("attendance-number") == std::string::npos);
		CHECK(html.find("001234") == std::string::npos);
	}
}

TEST_CASE("no attendance store, no number field")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, nullptr);
	CHECK(f.field_for(f.student_id) == nullptr);
}

TEST_CASE("an attendance editor assigns, changes and removes a number from Manage")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);

	f.save(f.student_id, "001234");
	CHECK(f.store.number_of(f.student_id) == "001234");
	CHECK(f.said() == "'sam' now has attendance number 001234.");
	REQUIRE(f.field_for(f.student_id) != nullptr);
	CHECK(f.field_for(f.student_id)->text().toUTF8() == "001234");

	f.save(f.student_id, " 005678 ");
	CHECK(f.store.number_of(f.student_id) == "005678");

	f.save(f.student_id, "");
	CHECK_FALSE(f.store.number_of(f.student_id).has_value());
	CHECK(f.said() == "Removed the attendance number from 'sam'.");
	CHECK(f.field_for(f.student_id)->text().toUTF8().empty());

	f.save(f.student_id, "");
	CHECK(f.said() == "'sam' has no attendance number.");
}

TEST_CASE("a refused number is reported, and nothing is assigned")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	f.save(f.student_id, "001234");

	f.save(f.other_student_id, "001234");
	CHECK(f.said() == "That number already belongs to Sam.");
	CHECK_FALSE(f.store.number_of(f.other_student_id).has_value());

	f.save(f.other_student_id, "12-34");
	CHECK(f.said() == "An attendance number is the student's 6-digit school ID, with nothing else in it.");
	CHECK_FALSE(f.store.number_of(f.other_student_id).has_value());
}

TEST_CASE("a Manage left open after the grant is removed cannot change a number")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	REQUIRE(f.db.set_attendance_editor(auth::actor::user(f.admin_id), f.editor_id, false));

	f.save(f.student_id, "001234");
	CHECK_FALSE(f.store.number_of(f.student_id).has_value());
	CHECK(f.said() == "You cannot change attendance numbers.");
}

TEST_CASE("a grant removed between the widget's check and the write writes nothing")
{
	number_fixture f;
	REQUIRE_FALSE(f.store.assign_number(f.student_id, "001234").has_value());
	f.view(f.editor_id, f.other_student_id, &f.store);

	// The widget's own read still says yes; the store's read, under the write
	// lock, is the one that sees the removal.
	bool removed = false;
	f.store.set_editors([&](long long actor) {
		removed = true;
		return actor != f.editor_id && f.db.is_attendance_editor(actor);
	});

	f.save(f.other_student_id, "005678");
	CHECK(removed);
	CHECK_FALSE(f.store.number_of(f.other_student_id).has_value());
	CHECK(f.said() == "You cannot change attendance numbers.");

	f.save(f.student_id, "");
	CHECK(f.store.number_of(f.student_id) == "001234");
	CHECK(f.said() == "You cannot change attendance numbers.");
}

TEST_CASE("a coach sees a link to a student's attendance record, and none for anyone else")
{
	number_fixture f;
	f.view(f.coach_id, f.student_id, &f.store);
	auto* const link = find_by_id<Wt::WAnchor>(*f.widget, "attendance-record-" + std::to_string(f.student_id));
	REQUIRE(link != nullptr);
	// With JavaScript an internal-path link, whose href is the bookmark URL.
	CHECK(link->link().type() == Wt::LinkType::InternalPath);
	CHECK(link->link().internalPath() == "/attendance/student/" + std::to_string(f.student_id));
	for(const auto id: {f.admin_id, f.editor_id, f.coach_id, f.mentor_id})
	{
		INFO("account " << id);
		f.view(f.coach_id, id, &f.store);
		CHECK(find_by_id<Wt::WAnchor>(*f.widget, "attendance-record-" + std::to_string(id)) == nullptr);
	}
}

TEST_CASE("Manage puts the attendance record link and the claim link on rows of their own")
{
	number_fixture f;
	f.view(f.coach_id, f.student_id, &f.store);
	const auto  id     = std::to_string(f.student_id);
	auto* const record = find_by_id<Wt::WAnchor>(*f.widget, "attendance-record-" + id);
	auto* const claim  = find_by_id<Wt::WWidget>(*f.widget, "new-claim-link-" + id);
	REQUIRE(record != nullptr);
	REQUIRE(claim != nullptr);
	auto* const record_row = record->parent();
	auto* const claim_row  = claim->parent();
	REQUIRE(record_row != nullptr);
	REQUIRE(claim_row != nullptr);
	CHECK(record_row != claim_row);
	CHECK(record_row->hasStyleClass("account-manage-link-row"));
	CHECK(claim_row->hasStyleClass("account-manage-link-row"));
}

// ── Create ─────────────────────────────────────────────────────────────────

namespace
{
	struct create_fixture
	{
		Wt::Test::WTestEnvironment             env;
		Wt::WApplication                       app{env};
		test_support::toast_capture            toasts;
		auth::user_db                          db{":memory:"};
		auth::session_data                     session;
		int                                    created{0};
		std::unique_ptr<admin::account_create> widget;

		explicit create_fixture(auth::role viewer_role = auth::role::coach)
		{
			const auto viewer = db.create_user("coach", "Coach", viewer_role, auth::actor::system())->user_id;
			REQUIRE(sign_in_for_test(db, viewer, session));
			open();
		}

		void open(admin::account_mode mode = admin::account_mode::popup)
		{
			widget = std::make_unique<admin::account_create>(deps_for(db, session), mode, [this] { ++created; });
		}

		void submit(const std::string& username, const std::string& display = {}, auth::role r = auth::role::student)
		{
			find_by_id<Wt::WLineEdit>(*widget, "new-user-username")->setValueText(Wt::WString::fromUTF8(username));
			find_by_id<Wt::WLineEdit>(*widget, "new-user-display-name")->setValueText(Wt::WString::fromUTF8(display));
			find_by_id<Wt::WComboBox>(*widget, "new-user-role")->setCurrentIndex(role_index(r));
			click(*widget, "new-user-submit");
		}
	};
} // namespace

TEST_CASE("the create form offers every role")
{
	create_fixture f;
	auto* const    picker = find_by_id<Wt::WComboBox>(*f.widget, "new-user-role");
	REQUIRE(picker != nullptr);
	CHECK(picker->count() == static_cast<int>(auth::all_roles.size()));
}

TEST_CASE("creating an account shows its claim link and QR once, and tells the screen")
{
	create_fixture f;
	f.submit("alice", "Alice");
	REQUIRE(f.db.find_user("alice").has_value());
	CHECK(f.created == 1);
	CHECK(create_success(*f.widget) == "Account created for 'alice'. Copy the claim link below — it is shown once.");
	CHECK(text_of(*f.widget, "claim-link").find("https://northtownrobotics.com/claim/") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);

	// The next opening of the form has neither.
	f.open();
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
}

TEST_CASE("after creating, the form gives way to what was created")
{
	create_fixture f;
	f.submit("sam", "Sam Rivera", auth::role::student);
	CHECK(text_of(*f.widget, "account-created") == "Created sam (Sam Rivera), Student.");
	// No editable field is left behind.
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "new-user-username") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "new-user-display-name") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "new-user-role") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-create-another") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-created-manage") != nullptr);
}

TEST_CASE("Enter in Username or Display name is the same press as Create account")
{
	for(const auto* const field_id: {"new-user-username", "new-user-display-name"})
	{
		INFO(field_id);
		create_fixture f;
		find_by_id<Wt::WLineEdit>(*f.widget, "new-user-username")->setValueText("sam");
		find_by_id<Wt::WLineEdit>(*f.widget, "new-user-display-name")->setValueText("Sam Rivera");
		find_by_id<Wt::WComboBox>(*f.widget, "new-user-role")->setCurrentIndex(role_index(auth::role::student));
		find_by_id<Wt::WLineEdit>(*f.widget, field_id)->enterPressed().emit();
		CHECK(f.db.find_user("sam").has_value());
		CHECK(f.created == 1);
		CHECK(text_of(*f.widget, "account-created") == "Created sam (Sam Rivera), Student.");
	}
	{
		// A refusal is the press's refusal: the field marked, the typing kept.
		create_fixture f;
		find_by_id<Wt::WLineEdit>(*f.widget, "new-user-username")->setValueText("Not Valid");
		find_by_id<Wt::WLineEdit>(*f.widget, "new-user-username")->enterPressed().emit();
		CHECK(f.created == 0);
		auto* const username = find_by_id<Wt::WLineEdit>(*f.widget, "new-user-username");
		REQUIRE(username != nullptr);
		CHECK(username->valueText().toUTF8() == "Not Valid");
		CHECK(username->attributeValue("aria-invalid").toUTF8() == "true");
	}
}

TEST_CASE("Create another account brings back an empty form with no claim link")
{
	create_fixture f;
	f.submit("sam", "Sam Rivera");
	click(*f.widget, "account-create-another");
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "account-created") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
	auto* const username = find_by_id<Wt::WLineEdit>(*f.widget, "new-user-username");
	REQUIRE(username != nullptr);
	CHECK(username->valueText().toUTF8().empty());
}

TEST_CASE("Manage this account hands the new account's id on (popup), or links to it (page)")
{
	{
		create_fixture f;
		long long      opened = 0;
		f.widget              = std::make_unique<admin::account_create>(
      deps_for(f.db, f.session), admin::account_mode::popup, [] {}, [&opened](long long id) { opened = id; });
		f.submit("sam", "Sam");
		click(*f.widget, "account-created-manage");
		CHECK(opened == f.db.find_user("sam")->id);
	}
	{
		create_fixture f;
		f.open(admin::account_mode::page);
		f.submit("sam", "Sam");
		auto* const link = find_by_id<Wt::WAnchor>(*f.widget, "account-created-manage");
		REQUIRE(link != nullptr);
		CHECK(link->link().url().ends_with("admin/accounts/" + std::to_string(f.db.find_user("sam")->id)));
	}
}

TEST_CASE("a rejected username reports the reason and creates nothing")
{
	create_fixture f;
	f.submit("Alice Smith");
	CHECK(f.db.user_count() == 1);
	CHECK(create_failure(*f.widget) ==
	      "A username may contain lowercase letters, digits, and the characters . - _ only, and must be at most 64 "
	      "characters.");
	CHECK(render(*f.widget).find("Use lowercase letters, digits, and . - _ only.") != std::string::npos);
	CHECK(f.created == 0);
}

TEST_CASE("a blank display name whose username cannot be a name says the username was used")
{
	{
		// Over 40 characters: a valid username, not a valid name.
		create_fixture    f;
		const std::string long_name(41, 'a');
		f.submit(long_name, "   ");
		CHECK(f.db.user_count() == 1);
		const auto expected = std::string{
		  "The display name was left blank, so the username was used: A name can be at most 40 characters."};
		CHECK(create_failure(*f.widget) == expected);
		auto* const field = find_by_id<Wt::WLineEdit>(*f.widget, "new-user-display-name");
		REQUIRE(field != nullptr);
		CHECK(field->attributeValue("aria-invalid").toUTF8() == "true");
		CHECK(text_of(*f.widget, "new-user-display-name-error") == expected);
	}
	{
		// Already someone's name.
		create_fixture f;
		REQUIRE(f.db.create_user("bob", "alice", auth::role::student, auth::actor::system()).has_value());
		f.submit("alice");
		CHECK(f.db.user_count() == 2);
		CHECK(create_failure(*f.widget) ==
		      "The display name was left blank, so the username was used: That name is already in use. Choose "
		      "another.");
		CHECK(find_by_id<Wt::WLineEdit>(*f.widget, "new-user-display-name")->attributeValue("aria-invalid").toUTF8() ==
		      "true");
	}
	{
		// A typed name is refused in its own words.
		create_fixture f;
		f.submit("alice", "a@b");
		CHECK(create_failure(*f.widget) == "A name cannot contain @.");
	}
}

TEST_CASE("a duplicate username is reported rather than silently ignored")
{
	create_fixture f;
	REQUIRE(f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system()).has_value());
	f.submit("alice");
	CHECK(f.db.user_count() == 2);
	CHECK(create_failure(*f.widget) == "That username is already taken. Please choose another.");
	CHECK(render(*f.widget).find("That username is already taken.") != std::string::npos);
}

TEST_CASE("a failed creation after a successful one removes the earlier link, not only hides it")
{
	create_fixture f;
	f.submit("alice", "Alice");
	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-link") != nullptr);

	click(*f.widget, "account-create-another");
	f.submit("alice");
	CHECK(create_failure(*f.widget) == "That username is already taken. Please choose another.");
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") == nullptr);
	CHECK(render(*f.widget).find("/claim/") == std::string::npos);
}

TEST_CASE("an account creation attempted by an actor demoted mid-session is refused and leaves no link")
{
	create_fixture f{auth::role::admin};
	const auto     keeper = f.db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system())->user_id;
	REQUIRE(f.db.change_role(f.session.user_id, auth::role::mentor, auth::actor::user(keeper)) ==
	        auth::admin_error::none);
	REQUIRE(auth::can(f.session.capabilities, auth::capability::manage_users));

	f.submit("newbie", "", auth::role::admin);
	CHECK_FALSE(f.db.find_user("newbie").has_value());
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
	CHECK(create_failure(*f.widget) == "You cannot create that account.");
}

TEST_CASE("a failed creation followed by a successful one replaces the stale summary")
{
	create_fixture f;
	f.submit("Alice Smith");
	CHECK_FALSE(create_failure(*f.widget).empty());

	f.submit("alice");
	REQUIRE(f.db.find_user("alice").has_value());
	CHECK(create_failure(*f.widget).empty());
	CHECK(create_success(*f.widget).find("created") != std::string::npos);
}

TEST_CASE("the create page has its own heading and a way back")
{
	create_fixture f;
	f.open(admin::account_mode::page);
	const auto html = render(*f.widget);
	CHECK(html.find(">Create account</h2>") != std::string::npos);
	CHECK(find_by_id<Wt::WAnchor>(*f.widget, "account-create-back") != nullptr);
}

TEST_CASE("without JavaScript the attendance record link is a page link")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	auth::user_db               db{":memory:"};
	const auto         coach   = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
	const auto         student = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, coach, session));

	admin::account_manage widget{deps_for(db, session), student, admin::account_mode::page};
	auto* const           link = find_by_id<Wt::WAnchor>(widget, "attendance-record-" + std::to_string(student));
	REQUIRE(link != nullptr);
	// bookmarkUrl, never one carrying this tab's session: it may be opened in
	// a new tab.
	CHECK(link->link().type() == Wt::LinkType::Url);
	CHECK(link->link().url().ends_with("attendance/student/" + std::to_string(student)));
	CHECK(link->link().url().find("wtd") == std::string::npos);
}

TEST_CASE("the delete question is never offered on one's own account")
{
	// /admin/accounts/<own id>/delete, typed or forged: no "Type coach to
	// confirm." that remove_user would only refuse; the sections, saying why.
	for(const auto mode: {admin::account_mode::page, admin::account_mode::popup})
	{
		manage_fixture f;
		f.open(f.coach_id, mode);
		f.widget->show_delete_confirm();
		CHECK_FALSE(f.confirm->is_open());
		CHECK(find_by_id<Wt::WWidget>(*f.widget, "delete-account-typed") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*f.confirm, "delete-account-typed") == nullptr);
		CHECK(render(*f.widget).find("You cannot delete your own account. Ask another coach or admin.") !=
		      std::string::npos);
		CHECK(f.db.find_user("coach").has_value());
	}
}

// ── The display name and its history ───────────────────────────────────────

namespace
{
	// Two fixed times for history rows, in a past year so the year is
	// always printed: read in UTC, month first and 12-hour, as the
	// fixture's deps (the default format, no zone) have them.
	const Wt::WDateTime dec4{Wt::WDate{2025, 12, 4}, Wt::WTime{9, 5}};
	const Wt::WDateTime dec5{Wt::WDate{2025, 12, 5}, Wt::WTime{15, 12}};

	// Coach Rivera managing Sam, with the screen's two popups: the
	// confirmation, and the name form's dialog stacked over Manage.
	struct name_fixture
	{
		Wt::Test::WTestEnvironment  env;
		Wt::WApplication            app{env};
		test_support::toast_capture toasts;
		ui::confirm_popup*          confirm{app.root()->addNew<ui::confirm_popup>("account-confirm")};
		ui::modal_dialog* name_dialog{app.root()->addNew<ui::modal_dialog>("account-name-dialog", "Change name")};
		// A file, so a test can fix a history row's time from outside.
		std::filesystem::path                  path{test_support::unique_temp_path("manage-names.db")};
		auth::user_db                          db{path.string()};
		auth::session_data                     session;
		long long                              coach_id{0};
		long long                              student_id{0};
		int                                    changed{0};
		int                                    gone{0};
		std::unique_ptr<admin::account_manage> widget;

		name_fixture()
		{
			coach_id   = db.create_user("rivera", "Coach Rivera", auth::role::coach, auth::actor::system())->user_id;
			student_id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
			view(coach_id, student_id);
		}

		void view(long long viewer, long long target, admin::account_mode mode = admin::account_mode::popup)
		{
			widget.reset();
			session = auth::session_data{};
			REQUIRE(sign_in_for_test(db, viewer, session));
			admin::account_manage::hooks on;
			on.changed = [this] { ++changed; };
			// As the screen's: Manage is emptied, which destroys it.
			on.gone = [this] {
				++gone;
				widget.reset();
			};
			on.confirm     = confirm;
			on.name_dialog = name_dialog;
			widget         = std::make_unique<admin::account_manage>(deps_for(db, session), target, mode, std::move(on));
		}

		std::string id() const { return std::to_string(student_id); }

		// The history's rows, top to bottom.
		std::vector<std::string> history() const
		{
			std::vector<std::string> out;
			auto* const              list = find_by_id<Wt::WContainerWidget>(*widget, "manage-name-history-list");
			if(list == nullptr)
			{
				return out;
			}
			for(int i = 0; i < list->count(); ++i)
			{
				out.push_back(text_within(list->widget(i)));
			}
			return out;
		}

		// Every WText under `widget`, in order, joined: a row as it reads.
		static std::string text_within(Wt::WWidget* widget)
		{
			if(auto* const text = dynamic_cast<Wt::WText*>(widget))
			{
				return text->text().toUTF8();
			}
			std::string out;
			if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
			{
				for(int i = 0; i < container->count(); ++i)
				{
					out += text_within(container->widget(i));
				}
			}
			return out;
		}

		// The history's names in their own elements, top to bottom: the
		// texts of the isolated (dir="auto") elements of each row.
		std::vector<std::string> isolated_names() const
		{
			std::vector<std::string> out;
			auto* const              list = find_by_id<Wt::WContainerWidget>(*widget, "manage-name-history-list");
			if(list == nullptr)
			{
				return out;
			}
			for(int i = 0; i < list->count(); ++i)
			{
				auto* const row = dynamic_cast<Wt::WContainerWidget*>(list->widget(i));
				if(row == nullptr)
				{
					continue;
				}
				for(int j = 0; j < row->count(); ++j)
				{
					auto* const text = dynamic_cast<Wt::WText*>(row->widget(j));
					if(text != nullptr && text->attributeValue("dir") == "auto")
					{
						out.push_back(text->htmlTagName() + ":" + text->text().toUTF8());
					}
				}
			}
			return out;
		}

		// Fixes the time of the history row that set `new_name`, so a row
		// reads a known date: the fixture's format is the default (month
		// first, 12-hour) in UTC, and a past year is always printed.
		void stamp(const std::string& new_name, const Wt::WDateTime& at)
		{
			Wt::Dbo::Session raw;
			raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
			Wt::Dbo::Transaction t{raw};
			raw.execute("update auth_display_name_change set changed_at = ? where new_name = ?").bind(at).bind(new_name);
		}
	};
} // namespace

TEST_CASE("Manage's grid has a Display name row with Change… for another account")
{
	name_fixture f;
	CHECK(text_of(*f.widget, "manage-name-value-" + f.id()) == "Sam");
	auto* const change = find_by_id<Wt::WPushButton>(*f.widget, "manage-name-open-" + f.id());
	REQUIRE(change != nullptr);
	CHECK(name_of(change) == "Change… display name");
	CHECK(change->hasStyleClass("button-secondary"));

	// The first row of the grid: label, value, action.
	const auto html = render(*f.widget);
	CHECK(html.find("Display name") < html.find("id=\"role-select-"));
	CHECK(html.find("id=\"manage-name-value-") < html.find("id=\"manage-name-open-"));
}

TEST_CASE("no Change… on one's own account")
{
	name_fixture f;
	for(const auto mode: {admin::account_mode::popup, admin::account_mode::page})
	{
		f.view(f.coach_id, f.coach_id, mode);
		CHECK(text_of(*f.widget, "manage-name-value-" + std::to_string(f.coach_id)) == "Coach Rivera");
		CHECK(find_by_id<Wt::WWidget>(*f.widget, "manage-name-open-" + std::to_string(f.coach_id)) == nullptr);
		// /admin/accounts/<own id>/name, typed or forged: the sections.
		f.widget->show_name_form();
		CHECK_FALSE(f.name_dialog->is_open());
		CHECK(find_by_id<Wt::WWidget>(*f.widget, "manage-name-field") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*f.name_dialog, "manage-name-field") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*f.widget, "role-select-" + std::to_string(f.coach_id)) != nullptr);
	}
}

TEST_CASE("a coach's change records the coach as actor")
{
	name_fixture f;
	// Whether or not the person may change it themselves.
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach_id), f.student_id, false));
	f.view(f.coach_id, f.student_id);

	click(*f.widget, "manage-name-open-" + f.id());
	REQUIRE(f.name_dialog->is_open());
	CHECK(f.name_dialog->title() == "Change name");
	auto* const field = find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field");
	REQUIRE(field != nullptr);
	CHECK(field->text().toUTF8() == "Sam");

	field->setText(Wt::WString::fromUTF8("  Samwise  "));
	click(*f.name_dialog, "manage-name-save");

	CHECK(f.db.find_user_by_id(f.student_id)->display_name == "Samwise");
	const auto history = f.db.name_history(f.student_id);
	REQUIRE(history.size() == 1);
	CHECK(history[0].actor_id == f.coach_id);
	CHECK(history[0].old_name == "Sam");
	CHECK(history[0].new_name == "Samwise");

	// The popup closes, emptied; Manage shows the new name and says so.
	CHECK_FALSE(f.name_dialog->is_open());
	CHECK(find_by_id<Wt::WWidget>(*f.name_dialog, "manage-name-field") == nullptr);
	CHECK(text_of(*f.widget, "manage-name-value-" + f.id()) == "Samwise");
	CHECK(manage_success(*f.widget) == "Changed the display name for 'sam' to Samwise.");
	CHECK(f.changed >= 1);
	f.stamp("Samwise", dec5);
	f.view(f.coach_id, f.student_id);
	CHECK(f.history() == std::vector<std::string>{"“Sam” → “Samwise”, by Coach Rivera, Dec 5, 2025, 3:12 pm"});
}

TEST_CASE("a coach puts back a name the member changed since the form opened: told once, then saved")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach_id), f.student_id, "Alice").has_value());
	f.view(f.coach_id, f.student_id);
	click(*f.widget, "manage-name-open-" + f.id());
	auto* const field = find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field");
	REQUIRE(field != nullptr);
	REQUIRE(field->text().toUTF8() == "Alice");

	// The member renames themselves meanwhile.
	REQUIRE(f.db.set_display_name(auth::actor::user(f.student_id), f.student_id, "Bob").has_value());

	field->setText("Alice");
	click(*f.name_dialog, "manage-name-save");
	CHECK(f.name_dialog->is_open());
	CHECK(f.db.find_user_by_id(f.student_id)->display_name == "Bob");
	CHECK(summary_of(*f.name_dialog, "manage-name-summary") ==
	      "This name was changed to Bob since you opened the form.");
	CHECK(find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field")->text().toUTF8() == "Bob");

	find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field")->setText("Alice");
	click(*f.name_dialog, "manage-name-save");
	CHECK_FALSE(f.name_dialog->is_open());
	CHECK(f.db.find_user_by_id(f.student_id)->display_name == "Alice");
	const auto history = f.db.name_history(f.student_id);
	REQUIRE(history.size() == 3);
	CHECK(history[0].old_name == "Bob");
	CHECK(history[0].new_name == "Alice");
	CHECK(history[0].actor_id == f.coach_id);
	f.stamp("Bob", dec4);
	f.stamp("Alice", dec5);
	f.view(f.coach_id, f.student_id);
	CHECK(f.history().front() == "“Bob” → “Alice”, by Coach Rivera, Dec 5, 2025, 3:12 pm");
}

TEST_CASE("a name already in use is refused in the popup, keeping the typing")
{
	name_fixture f;
	REQUIRE(f.db.create_user("other", "Samwise", auth::role::student, auth::actor::system()).has_value());

	click(*f.widget, "manage-name-open-" + f.id());
	auto* const field = find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field");
	REQUIRE(field != nullptr);
	field->setText(Wt::WString::fromUTF8("samwise"));
	click(*f.name_dialog, "manage-name-save");

	CHECK(f.name_dialog->is_open());
	CHECK(summary_of(*f.name_dialog, "manage-name-summary") == "That name is already in use. Choose another.");
	CHECK(find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field")->text().toUTF8() == "samwise");
	CHECK(f.db.find_user_by_id(f.student_id)->display_name == "Sam");
	CHECK(f.db.name_history(f.student_id).empty());
}

TEST_CASE(
  "a name saved for an account deleted meanwhile closes the name popup and hands the account to the screen")
{
	name_fixture f;
	click(*f.widget, "manage-name-open-" + f.id());
	REQUIRE(f.name_dialog->is_open());
	REQUIRE(f.db.remove_user(f.student_id, auth::actor::user(f.coach_id)) == auth::admin_error::none);

	find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field")->setText("Samwise");
	click(*f.name_dialog, "manage-name-save");

	// Not said in the form over a Manage still showing the account: the
	// popup closed, emptied, and the screen was told.
	CHECK_FALSE(f.name_dialog->is_open());
	CHECK(find_by_id<Wt::WWidget>(*f.name_dialog, "manage-name-field") == nullptr);
	CHECK(f.gone == 1);
	CHECK(f.widget == nullptr);
}

TEST_CASE("a name saved on the page for an account deleted meanwhile says so in place of the form")
{
	name_fixture f;
	f.view(f.coach_id, f.student_id, admin::account_mode::page);
	f.widget->show_name_form();
	REQUIRE(f.db.remove_user(f.student_id, auth::actor::user(f.coach_id)) == auth::admin_error::none);

	find_by_id<Wt::WLineEdit>(*f.widget, "manage-name-field")->setText("Samwise");
	click(*f.widget, "manage-name-save");

	CHECK(find_by_id<Wt::WWidget>(*f.widget, "manage-name-field") == nullptr);
	CHECK(manage_failure(*f.widget) == "That account no longer exists.");
	CHECK(find_by_id<Wt::WAnchor>(*f.widget, "account-manage-back") != nullptr);
	CHECK(f.gone == 0);
}

TEST_CASE("a change pressed after the coach is demoted is refused and changes nothing")
{
	name_fixture f;
	const auto   admin = f.db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	click(*f.widget, "manage-name-open-" + f.id());
	REQUIRE(f.db.change_role(f.coach_id, auth::role::mentor, auth::actor::user(admin)) == auth::admin_error::none);

	find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field")->setText("Samwise");
	click(*f.name_dialog, "manage-name-save");
	CHECK(f.db.find_user_by_id(f.student_id)->display_name == "Sam");
	CHECK(summary_of(*f.name_dialog, "manage-name-summary") == "You cannot change that name.");
}

TEST_CASE("Name history lists 'Sam → Samwise, by Coach Rivera, <date>' newest first")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach_id), f.student_id, "Samwise").has_value());
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach_id), f.student_id, "Samwise Gamgee").has_value());
	f.stamp("Samwise", dec4);
	f.stamp("Samwise Gamgee", dec5);
	f.view(f.coach_id, f.student_id);

	CHECK(f.history() == std::vector<std::string>{
	                       "“Samwise” → “Samwise Gamgee”, by Coach Rivera, Dec 5, 2025, 3:12 pm",
	                       "“Sam” → “Samwise”, by Coach Rivera, Dec 4, 2025, 9:05 am",
	                     });
	const auto html = render(*f.widget);
	// Its own heading, under the grid.
	CHECK(html.find("Name history") != std::string::npos);
	CHECK(html.find("id=\"role-select-") < html.find("Name history"));
	CHECK(html.find("<ul id=\"manage-name-history-list\"") != std::string::npos);
}

TEST_CASE("a name cannot fake a Name history line: each name is one quoted, isolated element")
{
	name_fixture f;
	REQUIRE(
	  f.db.set_display_name(auth::actor::user(f.student_id), f.student_id, "X → Y, by Coach Rivera").has_value());
	f.stamp("X → Y, by Coach Rivera", dec5);
	f.view(f.coach_id, f.student_id);
	CHECK(f.history() ==
	      std::vector<std::string>{"“Sam” → “X → Y, by Coach Rivera”, by themselves, Dec 5, 2025, 3:12 pm"});
	CHECK(f.isolated_names() == std::vector<std::string>{"strong:Sam", "strong:X → Y, by Coach Rivera"});
	const auto html = render(*f.widget);
	CHECK(html.find(R"(dir="auto">X → Y, by Coach Rivera</strong>)") != std::string::npos);
}

TEST_CASE("'by themselves' for a self change")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::user(f.student_id), f.student_id, "Samwise").has_value());
	f.stamp("Samwise", dec5);
	f.view(f.coach_id, f.student_id);
	CHECK(f.history() == std::vector<std::string>{"“Sam” → “Samwise”, by themselves, Dec 5, 2025, 3:12 pm"});
}

TEST_CASE("'by the site' for a change with no person behind it")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::system(), f.student_id, "Samwise").has_value());
	REQUIRE(f.db.name_history(f.student_id).at(0).actor_id == 0);
	f.stamp("Samwise", dec5);
	f.view(f.coach_id, f.student_id);
	CHECK(f.history() == std::vector<std::string>{"“Sam” → “Samwise”, by the site, Dec 5, 2025, 3:12 pm"});
}

TEST_CASE("a removed actor shows auth::removed_member_name")
{
	name_fixture f;
	const auto   gone = f.db.create_user("cass", "Coach Cass", auth::role::coach, auth::actor::system())->user_id;
	REQUIRE(f.db.set_display_name(auth::actor::user(gone), f.student_id, "Samwise").has_value());
	REQUIRE(f.db.remove_user(gone, auth::actor::user(f.coach_id)) == auth::admin_error::none);
	f.stamp("Samwise", dec5);
	f.view(f.coach_id, f.student_id);
	CHECK(f.history() == std::vector<std::string>{"“Sam” → “Samwise”, by " + std::string{auth::removed_member_name} +
	                                              ", Dec 5, 2025, 3:12 pm"});
}

TEST_CASE("'No changes.' with none")
{
	name_fixture f;
	CHECK(f.history().empty());
	CHECK(text_of(*f.widget, "manage-name-history-empty") == "No changes.");
}

TEST_CASE("neither the name's Change… nor its history is shown to a viewer without manage_users")
{
	name_fixture f;
	const auto   mentor = f.db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;
	f.view(mentor, f.student_id);
	CHECK(text_of(*f.widget, "manage-name-value-" + f.id()) == "Sam");
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "manage-name-open-" + f.id()) == nullptr);
	CHECK(render(*f.widget).find("Name history") == std::string::npos);
}

TEST_CASE("the page links Change… to a page that asks in place, and a save shows the sections again")
{
	name_fixture f;
	f.view(f.coach_id, f.student_id, admin::account_mode::page);
	auto* const link = find_by_id<Wt::WAnchor>(*f.widget, "manage-name-open-" + f.id());
	REQUIRE(link != nullptr);
	CHECK(link->link().url().ends_with("admin/accounts/" + f.id() + "/name"));

	// /admin/accounts/<id>/name.
	f.widget->show_name_form();
	CHECK_FALSE(f.name_dialog->is_open());
	auto* const field = find_by_id<Wt::WLineEdit>(*f.widget, "manage-name-field");
	REQUIRE(field != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "role-select-" + f.id()) == nullptr);
	auto* const cancel = find_by_id<Wt::WAnchor>(*f.widget, "manage-name-cancel");
	REQUIRE(cancel != nullptr);
	CHECK(cancel->link().url().ends_with("admin/accounts/" + f.id()));

	field->setText("Samwise");
	click(*f.widget, "manage-name-save");
	CHECK(f.db.find_user_by_id(f.student_id)->display_name == "Samwise");
	CHECK(manage_success(*f.widget) == "Changed the display name for 'sam' to Samwise.");
	CHECK(text_of(*f.widget, "manage-name-value-" + f.id()) == "Samwise");
	CHECK(text_of(*f.widget, "account-manage-heading") == "Samwise");
	CHECK(f.history().size() == 1);
}

TEST_CASE("a refusal on the page keeps the form and the typing")
{
	name_fixture f;
	f.view(f.coach_id, f.student_id, admin::account_mode::page);
	f.widget->show_name_form();
	find_by_id<Wt::WLineEdit>(*f.widget, "manage-name-field")->setText("Sam@home");
	click(*f.widget, "manage-name-save");
	CHECK(summary_of(*f.widget, "manage-name-summary") == "A name cannot contain @.");
	CHECK(find_by_id<Wt::WLineEdit>(*f.widget, "manage-name-field")->text().toUTF8() == "Sam@home");
}

// ── How an account signs in (spec 2026-12-08-google-sign-in, "Manage") ──

TEST_CASE("Signs in with names each way in, and Google (off) for a link while Google is off")
{
	auth::user_entry none;
	CHECK(admin::signs_in_with_text(none, true) == "Not set up");
	CHECK(admin::signs_in_with_text(none, false) == "Not set up");

	auth::user_entry password;
	password.has_password = true;
	password.password_set = true;
	CHECK(admin::signs_in_with_text(password, true) == "Password");
	CHECK(admin::signs_in_with_text(password, false) == "Password");

	auth::user_entry google;
	google.has_password  = true;
	google.google_linked = true;
	CHECK(admin::signs_in_with_text(google, true) == "Google");
	CHECK(admin::signs_in_with_text(google, false) == "Google (off)");

	auth::user_entry both = password;
	both.google_linked    = true;
	CHECK(admin::signs_in_with_text(both, true) == "Password, Google");
	CHECK(admin::signs_in_with_text(both, false) == "Password, Google (off)");
}

TEST_CASE("Manage's grid has a Signs in with row read from the account as stored")
{
	manage_fixture f;
	const auto     id = std::to_string(f.member_id);
	CHECK(text_of(*f.widget, "manage-signs-in-value-" + id) == "Not set up");
	const auto html = render(*f.widget);
	CHECK(html.find("Signs in with") != std::string::npos);

	const auto token = f.db.mint_claim_token(f.member_id, auth::actor::user(f.coach_id));
	REQUIRE(token.has_value());
	REQUIRE(f.db.redeem_claim_with_google(*token, {"sub-ada", "ada@school.example"}, std::nullopt).error ==
	        auth::claim_error::none);

	SECTION("Google on")
	{
		f.open(f.member_id);
		CHECK(text_of(*f.widget, "manage-signs-in-value-" + id) == "Google");
	}
	SECTION("Google off: the link still counts, and says so")
	{
		auto deps      = deps_for(f.db, f.session);
		deps.google_on = false;
		admin::account_manage manage{deps, f.member_id, admin::account_mode::page};
		CHECK(text_of(manage, "manage-signs-in-value-" + id) == "Google (off)");
	}
}

TEST_CASE("Manage says nothing about email for a Student, who cannot hold an address")
{
	// A Student account never holds an address (students-no-email spec), so
	// "No email address" would read as something a coach could fix.
	manage_fixture f;

	const auto meta = text_of(*f.widget, "account-manage-meta");
	CHECK(meta.starts_with("ada · Student · Set up: Not yet"));
	CHECK(meta.find("email") == std::string::npos);
	CHECK(meta.find("Confirmed") == std::string::npos);
	CHECK(meta.find("Not confirmed") == std::string::npos);
}

// ── The grants as switches (with JavaScript) ───────────────────────────────

namespace
{
	std::string switch_id(const std::string& stem, long long id)
	{
		return stem + "switch-" + std::to_string(id);
	}

	// What the browser does when a switch is pressed: the new state, then the
	// change.
	void flip(Wt::WWidget& root, const std::string& id, bool on)
	{
		auto* const sw = find_by_id<ui::form_switch>(root, id);
		REQUIRE(sw != nullptr);
		sw->setChecked(on);
		sw->changed().emit();
	}

	bool checked(Wt::WWidget& root, const std::string& id)
	{
		auto* const sw = find_by_id<ui::form_switch>(root, id);
		REQUIRE(sw != nullptr);
		return sw->isChecked();
	}
} // namespace

TEST_CASE("with scripts every grant is a switch named by its row, checked as stored, with no button")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.coach_id, id);
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach_id), id, true));
	f.view(f.coach_id, id);

	for(const auto* stem: {"content-drafter-", "photo-uploader-", "name-self-service-", "task-creator-"})
	{
		INFO(stem);
		CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id(stem, id)) != nullptr);
		CHECK(find_by_id<Wt::WPushButton>(*f.widget, stem + std::to_string(id)) == nullptr);
		CHECK(text_of(*f.widget, std::string{stem} + "state-" + std::to_string(id)).empty());
	}
	CHECK_FALSE(checked(*f.widget, switch_id("content-drafter-", id)));
	CHECK_FALSE(checked(*f.widget, switch_id("photo-uploader-", id)));
	CHECK(checked(*f.widget, switch_id("name-self-service-", id)));
	CHECK(checked(*f.widget, switch_id("task-creator-", id)));

	const auto html = render(*f.widget);
	for(const auto* label: {"Drafting content", "Uploading photos", "Changing their own name",
	                        "Creating, assigning and archiving tasks"})
	{
		INFO(label);
		CHECK(html.find(std::string{">"} + label + "</span></label>") != std::string::npos);
	}
	CHECK(html.find("role=\"switch\"") != std::string::npos);

	// Attendance editing, for an admin looking at a coach.
	f.view(f.admin_id, f.coach_id);
	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("attendance-editor-", f.coach_id)) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "attendance-editor-" + std::to_string(f.coach_id)) == nullptr);
}

TEST_CASE("flipping a switch runs the grant's write and records the same event")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.coach_id, id);

	flip(*f.widget, switch_id("task-creator-", id), true);
	CHECK(f.db.find_user_by_id(id)->task_creator);
	CHECK(checked(*f.widget, switch_id("task-creator-", id)));
	CHECK(manage_success(*f.widget) == "'sam' can now create, assign and archive tasks.");
	CHECK(has_event(f.db, id, "task_grant_given"));

	flip(*f.widget, switch_id("task-creator-", id), false);
	CHECK_FALSE(f.db.find_user_by_id(id)->task_creator);
	CHECK(manage_success(*f.widget) == "'sam' can no longer create, assign and archive tasks.");
	CHECK(has_event(f.db, id, "task_grant_removed"));

	flip(*f.widget, switch_id("name-self-service-", id), false);
	CHECK_FALSE(f.db.find_user_by_id(id)->name_self_service);
	CHECK(manage_success(*f.widget) == "'sam' can no longer change their own name.");
	CHECK(has_event(f.db, id, "name_permission_removed"));

	flip(*f.widget, switch_id("photo-uploader-", id), true);
	CHECK(f.db.find_user_by_id(id)->photo_uploader);
	CHECK(manage_success(*f.widget) == "'sam' can now upload photos.");

	f.view(f.admin_id, f.coach_id);
	flip(*f.widget, switch_id("attendance-editor-", f.coach_id), true);
	CHECK(f.db.find_user_by_id(f.coach_id)->attendance_editor);
	CHECK(manage_success(*f.widget) == "'cass' can now edit attendance.");
}

TEST_CASE("with drafting on, the photo switch is checked, disabled and says why; flipping drafting redraws it")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.admin_id, id);

	flip(*f.widget, switch_id("content-drafter-", id), true);
	CHECK(f.db.find_user_by_id(id)->content_drafter);
	auto* const photos = find_by_id<ui::form_switch>(*f.widget, switch_id("photo-uploader-", id));
	REQUIRE(photos != nullptr);
	CHECK(photos->isChecked());
	CHECK(photos->isDisabled());
	CHECK(text_of(*f.widget, "photo-uploader-included-" + std::to_string(id)) == "Included with drafting");
	CHECK(photos->attributeValue("aria-describedby") == "photo-uploader-included-" + std::to_string(id));
	CHECK(checked(*f.widget, switch_id("content-drafter-", id)));

	flip(*f.widget, switch_id("content-drafter-", id), false);
	CHECK_FALSE(f.db.find_user_by_id(id)->content_drafter);
	auto* const again = find_by_id<ui::form_switch>(*f.widget, switch_id("photo-uploader-", id));
	REQUIRE(again != nullptr);
	CHECK_FALSE(again->isDisabled());
	CHECK_FALSE(again->isChecked());
	CHECK(text_of(*f.widget, "photo-uploader-included-" + std::to_string(id)).empty());
}

TEST_CASE("a flip refused because the viewer lost the right changes nothing and says why")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.admin_id, id);
	const auto other = f.db.create_user("other", "Other", auth::role::admin, auth::actor::system())->user_id;
	REQUIRE(f.db.change_role(f.admin_id, auth::role::mentor, auth::actor::user(other)) == auth::admin_error::none);

	flip(*f.widget, switch_id("content-drafter-", id), true);
	CHECK_FALSE(f.db.find_user_by_id(id)->content_drafter);
	CHECK(manage_failure(*f.widget) == "You cannot change drafting for 'sam'.");
	// The rebuild shows which: this viewer no longer holds the grants.
	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("content-drafter-", id)) == nullptr);
}

TEST_CASE("a refused flip leaves the other switches as stored and says why")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.coach_id, id);
	// Another tab made the student a parent: the task grant cannot be held.
	REQUIRE(f.db.change_role(id, auth::role::parent, auth::actor::user(f.admin_id)) == auth::admin_error::none);

	flip(*f.widget, switch_id("task-creator-", id), true);
	CHECK_FALSE(f.db.find_user_by_id(id)->task_creator);
	CHECK(manage_failure(*f.widget) == "You cannot change whether 'sam' can create, assign and archive tasks.");
	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("task-creator-", id)) == nullptr);
	CHECK(checked(*f.widget, switch_id("name-self-service-", id)));
}

namespace
{
	// What the summary has queued for the browser: a setFocus on it would be
	// here.
	std::string summary_script(Wt::WWidget& root)
	{
		auto* const summary = find_by_id<Wt::WText>(root, "account-manage-summary");
		REQUIRE(summary != nullptr);
		std::stringstream html;
		Wt::WStringStream js;
		summary->htmlText(html, js);
		return js.str();
	}
} // namespace

TEST_CASE("a refusal that leaves the pressed switch drawn says it as an alert and leaves the focus alone")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.coach_id, id);
	// A write that cannot start (another is open on the connection) refuses
	// the press while the rebuilt screen still draws the same switch.
	f.db.in_one_write([&] {
		flip(*f.widget, switch_id("name-self-service-", id), false);
		return false;
	});
	CHECK(manage_failure(*f.widget) == "You cannot change whether 'sam' can change their own name.");
	const auto sw = switch_id("name-self-service-", id);
	REQUIRE(find_by_id<ui::form_switch>(*f.widget, sw) != nullptr);
	CHECK(checked(*f.widget, sw));
	// report() would have focused the summary; the switch gets the focus.
	CHECK(summary_script(*f.widget).find("focus") == std::string::npos);
}

TEST_CASE("a refusal that drops the pressed switch focuses the summary, so the focus never lands on nothing")
{
	grant_fixture f{true};
	const auto    id = f.student_id;
	f.view(f.coach_id, id);
	REQUIRE(f.db.change_role(id, auth::role::parent, auth::actor::user(f.admin_id)) == auth::admin_error::none);

	flip(*f.widget, switch_id("task-creator-", id), true);
	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("task-creator-", id)) == nullptr);
	CHECK(manage_failure(*f.widget) == "You cannot change whether 'sam' can create, assign and archive tasks.");
	CHECK(summary_script(*f.widget).find("focus") != std::string::npos);
}

// ── Manage in place (spec 2026-12-15-dynamic-updates-design.md) ──────────
//
// A tick reaching an open Manage popup draws the account as it is now: every
// part that holds no typing is rebuilt (facts, switches, Change role's value,
// the number, the claim-link offer), a part holding typing is left exactly as
// it is, and the focus stays on the same control by id, else the popup's
// heading. Another writer here is the same store written while Manage is
// open, as another coach's tab would.

namespace
{
	void tick(admin::account_manage& manage, std::string focused = {})
	{
		manage.live_update(ui::live_facts{.focused_id = std::move(focused), .dirty_dialogs = {}});
	}
} // namespace

TEST_CASE("live: a claim elsewhere turns Not set up into Password in the open popup")
{
	manage_fixture f;
	const auto     id = std::to_string(f.member_id);
	CHECK(text_of(*f.widget, "manage-signs-in-value-" + id) == "Not set up");
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + id)->text().toUTF8() ==
	      "New claim link (with QR code)");

	const auto token = f.db.mint_claim_token(f.member_id, auth::actor::user(f.coach_id));
	REQUIRE(token.has_value());
	REQUIRE(f.db.redeem_claim(*token, "a-fine-passphrase").error == auth::claim_error::none);
	tick(*f.widget);

	CHECK(text_of(*f.widget, "manage-signs-in-value-" + id) == "Password");
	CHECK(text_of(*f.widget, "account-manage-meta").starts_with("ada · Student · Set up: Yes"));
	// Set up now, so a new link asks first.
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "new-claim-link-" + id)->text().toUTF8() == "New claim link…");
	// A tick is nobody's press: the screen's own refresh is not asked for,
	// and nothing is said.
	CHECK(f.changed == 0);
	CHECK(manage_failure(*f.widget).empty());
	CHECK(test_support::toast_said().empty());
}

TEST_CASE("live: a tick with nothing new rebuilds nothing")
{
	manage_fixture f;
	const auto     id     = std::to_string(f.member_id);
	auto* const    before = find_by_id<Wt::WText>(*f.widget, "manage-signs-in-value-" + id);
	// A write to another account moves the revision but not this one.
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach_id), f.coach_id, "Coach Rivera").has_value());
	tick(*f.widget);
	tick(*f.widget);
	CHECK(find_by_id<Wt::WText>(*f.widget, "manage-signs-in-value-" + id) == before);
}

TEST_CASE("live: a role change to Parent removes the drafting switch, and Change role shows Parent")
{
	grant_fixture f{true};
	const auto    id = std::to_string(f.mentor_id);
	f.view(f.coach_id, f.mentor_id);
	REQUIRE(find_by_id<ui::form_switch>(*f.widget, switch_id("content-drafter-", f.mentor_id)) != nullptr);

	REQUIRE(f.db.change_role(f.mentor_id, auth::role::parent, auth::actor::user(f.admin_id)) ==
	        auth::admin_error::none);
	tick(*f.widget);

	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("content-drafter-", f.mentor_id)) == nullptr);
	// A parent may still upload, and is no longer offered the task grant.
	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("photo-uploader-", f.mentor_id)) != nullptr);
	CHECK(find_by_id<ui::form_switch>(*f.widget, switch_id("task-creator-", f.mentor_id)) == nullptr);
	auto* const picker = find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + id);
	REQUIRE(picker != nullptr);
	CHECK(picker->currentIndex() == role_index(auth::role::parent));
}

TEST_CASE("live: a grant given elsewhere turns its switch on")
{
	grant_fixture f{true};
	f.view(f.coach_id, f.student_id);
	CHECK_FALSE(checked(*f.widget, switch_id("task-creator-", f.student_id)));
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.admin_id), f.student_id, true));
	tick(*f.widget);
	CHECK(checked(*f.widget, switch_id("task-creator-", f.student_id)));
}

TEST_CASE("live: typing in the attendance number survives a tick, and the rest is drawn as it is now")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	auto* const field = f.field_for(f.student_id);
	REQUIRE(field != nullptr);
	field->setText("0012");

	REQUIRE(f.db.set_display_name(auth::actor::user(f.admin_id), f.student_id, "Samwise").has_value());
	tick(*f.widget);

	// The very same field, with what was typed.
	CHECK(f.field_for(f.student_id) == field);
	CHECK(field->text().toUTF8() == "0012");
	// The name, which holds no typing, is drawn again.
	CHECK(text_of(*f.widget, "manage-name-value-" + std::to_string(f.student_id)) == "Samwise");
	// In order: the number's row is still after the role's.
	const auto html = render(*f.widget);
	CHECK(html.find("id=\"role-select-") < html.find("id=\"attendance-number-" + std::to_string(f.student_id)));
	CHECK(html.find("id=\"attendance-number-" + std::to_string(f.student_id)) <
	      html.find("id=\"manage-name-history\""));
}

TEST_CASE("live: a focused number field is held too, and an untouched one shows a number given elsewhere")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	const auto  field_id = "attendance-number-" + std::to_string(f.student_id);
	auto* const field    = f.field_for(f.student_id);

	// Focused: the next keystroke may be on its way.
	REQUIRE_FALSE(f.store.assign_number(f.student_id, "000123").has_value());
	tick(*f.widget, field_id);
	CHECK(f.field_for(f.student_id) == field);
	CHECK(field->text().toUTF8().empty());

	// Untouched and unfocused: drawn again with the number.
	REQUIRE_FALSE(f.store.assign_number(f.student_id, "000124").has_value());
	tick(*f.widget);
	REQUIRE(f.field_for(f.student_id) != nullptr);
	CHECK(f.field_for(f.student_id)->text().toUTF8() == "000124");
}

TEST_CASE("live: Change role moved but not saved is left as it is")
{
	grant_fixture f{true};
	f.view(f.coach_id, f.student_id);
	const auto  id     = std::to_string(f.student_id);
	auto* const picker = find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + id);
	picker->setCurrentIndex(role_index(auth::role::mentor));

	REQUIRE(f.db.set_task_creator(auth::actor::user(f.admin_id), f.student_id, true));
	tick(*f.widget);

	CHECK(find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + id) == picker);
	CHECK(picker->currentIndex() == role_index(auth::role::mentor));
	CHECK(checked(*f.widget, switch_id("task-creator-", f.student_id)));
}

TEST_CASE("live: the focus stays on its control by id, else goes to the popup's heading")
{
	grant_fixture f{true};
	f.view(f.coach_id, f.mentor_id);
	const auto drafter = switch_id("content-drafter-", f.mentor_id);

	REQUIRE(f.db.set_task_creator(auth::actor::user(f.admin_id), f.mentor_id, true));
	tick(*f.widget, drafter);
	CHECK(f.widget->live_focus_target() == drafter);

	// The focused switch goes with the role that allowed it.
	REQUIRE(f.db.change_role(f.mentor_id, auth::role::parent, auth::actor::user(f.admin_id)) ==
	        auth::admin_error::none);
	tick(*f.widget, drafter);
	CHECK(f.widget->live_focus_target() == "account-dialog-title");

	// Focus outside Manage is none of its business.
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin_id), f.mentor_id, true));
	tick(*f.widget, "accounts-search");
	CHECK(f.widget->live_focus_target().empty());
	// In place: never setFocus, which scrolls.
	CHECK(f.app.focus().empty());
}

TEST_CASE("live: an account deleted elsewhere says so in the popup, with Close")
{
	manage_fixture f;
	const auto     id = std::to_string(f.member_id);
	REQUIRE(f.db.remove_user(f.member_id, auth::actor::user(f.coach_id)) == auth::admin_error::none);
	tick(*f.widget, "role-select-" + id);

	CHECK(text_of(*f.widget, "account-manage-deleted") == "This account was deleted.");
	auto* const close = find_by_id<Wt::WPushButton>(*f.widget, "account-manage-deleted-close");
	REQUIRE(close != nullptr);
	CHECK(close->text().toUTF8() == "Close");
	CHECK(close->attributeValue("data-dialog-action").toUTF8() == "request-close");
	CHECK(find_by_id<Wt::WComboBox>(*f.widget, "role-select-" + id) == nullptr);
	CHECK_FALSE(f.widget->found());
	CHECK(f.widget->live_focus_target() == "account-dialog-title");
	// Said once, and never the gone hook a press takes.
	CHECK(f.gone == 0);
	tick(*f.widget);
	CHECK(find_by_id<Wt::WPushButton>(*f.widget, "account-manage-deleted-close") == close);
}

TEST_CASE("live: a question asked over Manage holds it until the question closes")
{
	manage_fixture f;
	const auto     id = std::to_string(f.member_id);
	click(*f.widget, "delete-user-" + id);
	REQUIRE(f.confirm->is_open());
	auto* const signs_in = find_by_id<Wt::WText>(*f.widget, "manage-signs-in-value-" + id);

	const auto token = f.db.mint_claim_token(f.member_id, auth::actor::user(f.coach_id));
	REQUIRE(f.db.redeem_claim(token.value(), "a-fine-passphrase").error == auth::claim_error::none);
	tick(*f.widget);
	CHECK(find_by_id<Wt::WText>(*f.widget, "manage-signs-in-value-" + id) == signs_in);
	CHECK(f.confirm->is_open());

	f.confirm->close();
	tick(*f.widget);
	CHECK(text_of(*f.widget, "manage-signs-in-value-" + id) == "Password");
}

TEST_CASE("live: a claim link already shown stays shown")
{
	manage_fixture f;
	f.mint_a_claim_link();
	const auto link = f.claim_link_text();
	REQUIRE_FALSE(link.empty());
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach_id), f.member_id, "Ada Q").has_value());
	tick(*f.widget);
	CHECK(f.claim_link_text() == link);
	// Not used: nothing said about it.
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link-used") == nullptr);
}

TEST_CASE("live: a claim link shown is said to have been used once the account is set up with it")
{
	manage_fixture f;
	f.mint_a_claim_link();
	const auto url = f.claim_url_from_link_text();
	const auto at  = url.find("/claim/");
	REQUIRE(at != std::string::npos);
	REQUIRE(f.db.redeem_claim(url.substr(at + 7), "a-fine-passphrase").error == auth::claim_error::none);
	tick(*f.widget);

	CHECK(f.claim_link_text() == url);
	auto* const note = find_by_id<Wt::WWidget>(*f.widget, "claim-link-used");
	REQUIRE(note != nullptr);
	CHECK(text_of(*f.widget, "claim-link-used") == "This link has been used.");
	// Static text, drawn with the section: a live region arriving with its
	// words is often not read, so the toast says it, once.
	CHECK(note->attributeValue("aria-live").empty());
	CHECK(test_support::toast_said() == "This link has been used.");
	const auto used_toasts = [&f] {
		return std::ranges::count(f.toasts.shown(), std::string{"This link has been used."});
	};
	CHECK(used_toasts() == 1);
	// Drawn again (a rename elsewhere): still there, and not said again.
	f.toasts.clear();
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach_id), f.member_id, "Ada Q").has_value());
	tick(*f.widget);
	CHECK(text_of(*f.widget, "claim-link-used") == "This link has been used.");
	CHECK(used_toasts() == 0);
}

TEST_CASE("live: Manage holding a focused number field stays pending, and draws the number once it is let go")
{
	number_fixture f;
	f.view(f.editor_id, f.student_id, &f.store);
	const auto field_id = "attendance-number-" + std::to_string(f.student_id);
	CHECK_FALSE(f.widget->live_pending());

	REQUIRE_FALSE(f.store.assign_number(f.student_id, "000123").has_value());
	tick(*f.widget, field_id);
	CHECK(f.widget->live_pending());
	CHECK(f.field_for(f.student_id)->text().toUTF8().empty());

	// Nothing new written, the focus gone: the held row is drawn as it is now.
	tick(*f.widget);
	CHECK(f.field_for(f.student_id)->text().toUTF8() == "000123");
	CHECK_FALSE(f.widget->live_pending());
}

TEST_CASE("live: Manage waiting beneath a question is pending until it has caught up")
{
	manage_fixture f;
	const auto     id = std::to_string(f.member_id);
	click(*f.widget, "delete-user-" + id);
	const auto token = f.db.mint_claim_token(f.member_id, auth::actor::user(f.coach_id));
	REQUIRE(f.db.redeem_claim(token.value(), "a-fine-passphrase").error == auth::claim_error::none);
	tick(*f.widget);
	CHECK(f.widget->live_pending());
	f.confirm->close();
	tick(*f.widget);
	CHECK_FALSE(f.widget->live_pending());
	CHECK(text_of(*f.widget, "manage-signs-in-value-" + id) == "Password");
}

TEST_CASE("live: a rebuild of Manage after waiting beneath the name popup is no longer pending")
{
	name_fixture f;
	click(*f.widget, "manage-name-open-" + f.id());
	REQUIRE(f.name_dialog->is_open());
	// A change elsewhere while the name popup is over Manage: Manage waits.
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach_id), f.student_id, true));
	f.widget->live_update(ui::live_facts{.focused_id = "manage-name-field", .dirty_dialogs = {}});
	REQUIRE(f.widget->live_pending());

	// The save redraws Manage from a fresh read: nothing is left to catch up.
	auto* const field = find_by_id<Wt::WLineEdit>(*f.name_dialog, "manage-name-field");
	REQUIRE(field != nullptr);
	field->setText(Wt::WString::fromUTF8("Samwise"));
	click(*f.name_dialog, "manage-name-save");
	REQUIRE_FALSE(f.name_dialog->is_open());
	CHECK(text_of(*f.widget, "manage-name-value-" + f.id()) == "Samwise");
	CHECK_FALSE(f.widget->live_pending());
}
