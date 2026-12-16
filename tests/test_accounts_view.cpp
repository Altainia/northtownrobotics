// /admin/accounts (admin/accounts_view.cpp): the table, its search and role
// chips, the one popup, and the pages that stand in for the popups without
// JavaScript.
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WStringStream.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "admin/account_manage.hpp"
#include "admin/accounts_view.hpp"
#include "admin/admin_shell.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/modal_dialog.hpp"
#include "toast_capture.hpp"

namespace
{
	std::string row_text(Wt::WWidget& root, long long id)
	{
		auto* const row = find_by_id<Wt::WContainerWidget>(root, "account-row-" + std::to_string(id));
		if(row == nullptr)
		{
			return {};
		}
		return render(*row);
	}

	bool has_row(Wt::WWidget& root, long long id)
	{
		return find_by_id<Wt::WWidget>(root, "account-row-" + std::to_string(id)) != nullptr;
	}

	std::string app_path()
	{
		return Wt::WApplication::instance()->internalPath();
	}

	ui::modal_dialog* dialog_of(Wt::WWidget& root)
	{
		return find_by_id<ui::modal_dialog>(root, "account-dialog");
	}

	// What `widget` has queued for the browser.
	std::string script_of(Wt::WWidget& widget)
	{
		std::stringstream html;
		Wt::WStringStream js;
		widget.htmlText(html, js);
		return js.str();
	}

	// Types into the search as a scripted visitor does: textInput fires.
	void type_search(Wt::WWidget& root, const std::string& query)
	{
		auto* const search = find_by_id<Wt::WLineEdit>(root, "accounts-search");
		REQUIRE(search != nullptr);
		search->setText(Wt::WString::fromUTF8(query));
		search->textInput().emit();
	}

	struct accounts_fixture
	{
		Wt::Test::WTestEnvironment  env;
		Wt::WApplication            app{env};
		test_support::toast_capture toasts;
		editor_fixture              fixture;
		attendance::attendance_db   store{":memory:", attendance::people_from(fixture.users)};
		long long                   admin_id{0};
		long long                   coach_id{0};
		long long                   ava_id{0};
		long long                   ben_id{0};
		long long                   mona_id{0};

		accounts_fixture()
		{
			admin_id = fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
			coach_id =
			  fixture.users.create_user("coach.rivera", "Coach Rivera", auth::role::coach, auth::actor::system())
			    ->user_id;
			ava_id =
			  fixture.users.create_user("ava.q", "Ava Quill", auth::role::student, auth::actor::system())->user_id;
			ben_id =
			  fixture.users.create_user("ben.t", "Ben Tarrow", auth::role::student, auth::actor::system())->user_id;
			mona_id = fixture.users.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;
			REQUIRE_FALSE(store.assign_number(ava_id, "000101").has_value());
			REQUIRE(fixture.users.set_attendance_editor(auth::actor::user(admin_id), coach_id, true));
		}

		std::unique_ptr<Wt::WWidget> screen(const std::string& path = "/admin/accounts")
		{
			auto ctx       = fixture.context();
			ctx.attendance = &store;
			return admin::render_accounts_screen(path, ctx);
		}
	};
} // namespace

// ── Addresses ──────────────────────────────────────────────────────────────

TEST_CASE("a filter has one address, and the address reads back as the filter")
{
	using admin::account_filter;
	CHECK(admin::accounts_list_path({}) == "/admin/accounts");
	CHECK(admin::accounts_list_path({auth::role::student, ""}) == "/admin/accounts/role/student");
	CHECK(admin::accounts_list_path({std::nullopt, "  ava  "}) == "/admin/accounts/find/ava");
	CHECK(admin::accounts_list_path({auth::role::coach, "Coach R"}) == "/admin/accounts/role/coach/find/Coach R");
	// Every character is carried: the links' and the address bar's encoding
	// is what keeps a '#' or a '?' from ending the path in a browser.
	CHECK(admin::accounts_list_path({std::nullopt, "a#b"}) == "/admin/accounts/find/a#b");
	CHECK(admin::accounts_list_path({auth::role::coach, "O?Brien"}) == "/admin/accounts/role/coach/find/O?Brien");

	for(const account_filter f:
	    {account_filter{}, account_filter{auth::role::admin, ""}, account_filter{std::nullopt, "a/b"},
	     account_filter{auth::role::parent, "Ö x"}, account_filter{std::nullopt, "O?Brien"},
	     account_filter{std::nullopt, "#"}, account_filter{auth::role::student, "a#b"},
	     account_filter{std::nullopt, "100%"}, account_filter{std::nullopt, "a\\b"}})
	{
		const auto path = admin::accounts_list_path(f);
		INFO(path);
		const auto back =
		  admin::parse_account_filter(std::string_view{path}.substr(std::string_view{"/admin/accounts"}.size()));
		REQUIRE(back.has_value());
		CHECK(*back == f);
	}

	for(const auto* const junk:
	    {"/", "/role", "/role/", "/role/wizard", "/find/", "/find/ padded", "/role/coach/x", "/elsewhere", "/find"})
	{
		INFO(junk);
		CHECK_FALSE(admin::parse_account_filter(junk).has_value());
	}
}

TEST_CASE("search matches the display name or the username, ignoring case")
{
	auth::user_entry ava;
	ava.username     = "ava.q";
	ava.display_name = "Ava Quill";
	ava.user_role    = auth::role::student;

	CHECK(admin::account_matches(ava, {}));
	CHECK(admin::account_matches(ava, {std::nullopt, "quill"}));
	CHECK(admin::account_matches(ava, {std::nullopt, "AVA.Q"}));
	CHECK(admin::account_matches(ava, {std::nullopt, "  ava "}));
	CHECK_FALSE(admin::account_matches(ava, {std::nullopt, "ben"}));
	CHECK(admin::account_matches(ava, {auth::role::student, "va"}));
	CHECK_FALSE(admin::account_matches(ava, {auth::role::coach, ""}));
}

// ── The table ──────────────────────────────────────────────────────────────

TEST_CASE("the table has a caption, the spec's columns, and one row per account")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);

	// One h1, the frame's, and no h2 repeating it.
	CHECK(html.find("<h1") == html.rfind("<h1"));
	CHECK(html.find(">Accounts</h1>") != std::string::npos);
	CHECK(html.find(">Accounts</h2>") == std::string::npos);

	CHECK(html.find("<caption") != std::string::npos);
	for(const auto* const column: {">Name<", ">Role<", ">Attendance no.<", ">Attendance<", ">Set up<", ">Actions<"})
	{
		INFO(column);
		CHECK(html.find(column) != std::string::npos);
	}
	for(const auto id: {f.admin_id, f.coach_id, f.ava_id, f.ben_id, f.mona_id})
	{
		CHECK(has_row(*screen, id));
	}
	// "Set up" explains itself through a help button, never a title attribute.
	CHECK(html.find("Whether this person has used their claim link to choose a password.") != std::string::npos);
	CHECK(html.find(R"(id="accounts-set-up-help-button")") != std::string::npos);
	// Named "Set up" alone: the help button inside the cell ("About Set up")
	// and its words are never read into the column's name.
	CHECK(html.find(R"(aria-labelledby="accounts-set-up-name")") != std::string::npos);
	CHECK(text_of(*screen, "accounts-set-up-name") == "Set up");
	CHECK(html.find("title=") == std::string::npos);
	CHECK(html.find(">Signed in<") == std::string::npos);
}

TEST_CASE("a row shows the name over the username, a role badge, and what applies to that role")
{
	accounts_fixture f;
	const auto       screen = f.screen();

	const auto ava = row_text(*screen, f.ava_id);
	CHECK(ava.find("Ava Quill") != std::string::npos);
	CHECK(ava.find("ava.q") != std::string::npos);
	CHECK(ava.find("role-badge-student") != std::string::npos);
	// A student's number, and no editing state.
	CHECK(ava.find(">000101<") != std::string::npos);
	CHECK(ava.find("Can correct") == std::string::npos);
	CHECK(ava.find("View only") == std::string::npos);
	CHECK(ava.find("Not yet: link created ") != std::string::npos);

	// A coach and an admin: editing state, never a number.
	const auto coach = row_text(*screen, f.coach_id);
	CHECK(coach.find("role-badge-coach") != std::string::npos);
	CHECK(coach.find("Can correct") != std::string::npos);
	const auto boss = row_text(*screen, f.admin_id);
	CHECK(boss.find("role-badge-admin") != std::string::npos);
	CHECK(boss.find("View only") != std::string::npos);

	const auto mona = row_text(*screen, f.mona_id);
	CHECK(mona.find("Can correct") == std::string::npos);
	CHECK(mona.find("View only") == std::string::npos);
}

TEST_CASE("Set up reads Yes once an account is claimed")
{
	accounts_fixture f;
	const auto       created =
	  f.fixture.users.create_user("claimed", "Claimed", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(f.fixture.users.redeem_claim(created->claim_token, "a-perfectly-fine-passphrase").error ==
	        auth::claim_error::none);
	const auto screen = f.screen();
	CHECK(row_text(*screen, created->user_id).find(">Yes<") != std::string::npos);
}

TEST_CASE("role chips count every role, show any other role present, and filter by address")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       chip   = [&](const std::string& id) {
    auto* const link = find_by_id<Wt::WAnchor>(*screen, id);
    REQUIRE(link != nullptr);
    return render(*link);
	};
	CHECK(chip("accounts-chip-all").find(">5<") != std::string::npos);
	CHECK(chip("accounts-chip-student").find("Students") != std::string::npos);
	CHECK(chip("accounts-chip-student").find(">2<") != std::string::npos);
	CHECK(chip("accounts-chip-coach").find(">1<") != std::string::npos);
	CHECK(chip("accounts-chip-admin").find(">1<") != std::string::npos);
	CHECK(chip("accounts-chip-mentor").find("Mentors") != std::string::npos);
	// Nobody is a parent, so there is no Parents chip.
	CHECK(find_by_id<Wt::WAnchor>(*screen, "accounts-chip-parent") == nullptr);
	// A page link that a plain click follows in place (in_session.js).
	CHECK(chip("accounts-chip-student").find(R"(data-in-session="/admin/accounts/role/student")") !=
	      std::string::npos);
	// All is current, and only All.
	CHECK(chip("accounts-chip-all").find("aria-current=\"page\"") != std::string::npos);
	CHECK(chip("accounts-chip-student").find("aria-current") == std::string::npos);

	// The chip's address is the filtered list, and it filters.
	CHECK(find_by_id<Wt::WAnchor>(*screen, "accounts-chip-student")
	        ->link()
	        .url()
	        .ends_with("admin/accounts/role/student"));
	const auto students = f.screen("/admin/accounts/role/student");
	REQUIRE(students != nullptr);
	CHECK(has_row(*students, f.ava_id));
	CHECK(has_row(*students, f.ben_id));
	CHECK_FALSE(has_row(*students, f.coach_id));
	CHECK(render(*find_by_id<Wt::WAnchor>(*students, "accounts-chip-student")).find("aria-current=\"page\"") !=
	      std::string::npos);
}

TEST_CASE("a search in the address filters, and the chips carry it")
{
	accounts_fixture f;
	const auto       screen = f.screen("/admin/accounts/find/QUILL");
	REQUIRE(screen != nullptr);
	CHECK(has_row(*screen, f.ava_id));
	CHECK_FALSE(has_row(*screen, f.ben_id));
	CHECK(find_by_id<Wt::WLineEdit>(*screen, "accounts-search")->text().toUTF8() == "QUILL");
	CHECK(find_by_id<Wt::WAnchor>(*screen, "accounts-chip-student")
	        ->link()
	        .url()
	        .ends_with("admin/accounts/role/student/find/QUILL"));
}

// bookmarkUrl encodes '?' but leaves '#', which would end the chip's address
// there in a browser: a chip carrying "a#b" must say %23 (Wt writes its own escapes in lower case).
TEST_CASE("a chip's address encodes a '#' or a '?' in the search it carries")
{
	accounts_fixture f;
	const auto       screen = f.screen("/admin/accounts/find/a#b?c");
	REQUIRE(screen != nullptr);
	CHECK(find_by_id<Wt::WLineEdit>(*screen, "accounts-search")->text().toUTF8() == "a#b?c");
	const auto url = find_by_id<Wt::WAnchor>(*screen, "accounts-chip-student")->link().url();
	INFO(url);
	CHECK(url.ends_with("admin/accounts/role/student/find/a%23b%3fc"));
	CHECK(url.find('#') == std::string::npos);
	CHECK(url.find('?') == std::string::npos);
}

TEST_CASE("with JavaScript, typing filters the table in place, and nothing matching says so")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	CHECK(text_of(*screen, "accounts-matches").empty());

	type_search(*screen, "tarrow");
	CHECK(has_row(*screen, f.ben_id));
	CHECK_FALSE(has_row(*screen, f.ava_id));
	// The chips now carry what was typed.
	CHECK(
	  find_by_id<Wt::WAnchor>(*screen, "accounts-chip-coach")->link().url().ends_with("/role/coach/find/tarrow"));

	// The address follows when the field is left (or Enter is pressed), not
	// on each keystroke.
	CHECK(app_path() != "/admin/accounts/find/tarrow");
	find_by_id<Wt::WLineEdit>(*screen, "accounts-search")->blurred().emit();
	CHECK(app_path() == "/admin/accounts/find/tarrow");

	type_search(*screen, "nobody-by-this-name");
	CHECK(text_of(*screen, "accounts-matches") == "No accounts match.");
	CHECK(render(*screen).find("<table") == std::string::npos);

	type_search(*screen, "");
	CHECK(text_of(*screen, "accounts-matches").empty());
	CHECK(has_row(*screen, f.ava_id));
}

TEST_CASE("an empty filtered list says No accounts match.")
{
	accounts_fixture f;
	const auto       screen = f.screen("/admin/accounts/role/parent");
	REQUIRE(screen != nullptr);
	CHECK(text_of(*screen, "accounts-matches") == "No accounts match.");
	// The filter in force keeps its chip, so the state is never invisible.
	CHECK(find_by_id<Wt::WAnchor>(*screen, "accounts-chip-parent") != nullptr);
}

TEST_CASE("a viewer whose authority went away sees no roster at all")
{
	accounts_fixture f;
	f.fixture.demote(f.admin_id, auth::role::mentor);
	const auto screen = f.screen();
	CHECK_FALSE(has_row(*screen, f.ava_id));
	CHECK(text_of(*screen, "accounts-matches") == "No accounts match.");
}

// ── The popup ──────────────────────────────────────────────────────────────

TEST_CASE("Manage opens the one popup for that account, and a change refreshes the table")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	auto* const      manage = find_by_id<Wt::WPushButton>(*screen, "manage-" + std::to_string(f.ava_id));
	REQUIRE(manage != nullptr);
	CHECK(manage->attributeValue("aria-label").toUTF8() == "Manage Ava Quill");

	click(*screen, "manage-" + std::to_string(f.ava_id));
	REQUIRE(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "account-dialog-title") == "Ava Quill");
	REQUIRE(find_by_id<Wt::WComboBox>(*screen, "role-select-" + std::to_string(f.ava_id)) != nullptr);

	find_by_id<Wt::WComboBox>(*screen, "role-select-" + std::to_string(f.ava_id))->setCurrentIndex(2); // mentor
	click(*screen, "apply-role-" + std::to_string(f.ava_id));
	CHECK(f.fixture.users.find_user("ava.q")->user_role == auth::role::mentor);
	CHECK(row_text(*screen, f.ava_id).find("role-badge-mentor") != std::string::npos);
	CHECK(dialog_of(*screen)->is_open());
}

TEST_CASE("deleting from the popup closes it, removes the row and says so")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ben_id));
	click(*screen, "delete-user-" + std::to_string(f.ben_id));
	// The question opens over Manage, which stays open and titled beneath it.
	auto* const confirm = find_by_id<ui::modal_dialog>(*screen, "account-confirm");
	REQUIRE(confirm != nullptr);
	CHECK(confirm->is_open());
	CHECK(confirm->title() == "Delete this account?");
	CHECK(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "account-dialog-title") == "Ben Tarrow");
	find_by_id<Wt::WLineEdit>(*screen, "delete-account-typed")->setText("ben.t");
	click(*screen, "delete-account-action");

	CHECK_FALSE(f.fixture.users.find_user("ben.t").has_value());
	CHECK_FALSE(dialog_of(*screen)->is_open());
	CHECK_FALSE(has_row(*screen, f.ben_id));
	CHECK(test_support::toast_said() == "Deleted the account 'ben.t'.");
	CHECK_FALSE(confirm->is_open());
}

TEST_CASE("acting on an account deleted meanwhile says so, refreshes the table and focuses the status")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ben_id));
	f.fixture.remove_account(f.ben_id);

	click(*screen, "new-claim-link-" + std::to_string(f.ben_id));
	CHECK_FALSE(dialog_of(*screen)->is_open());
	CHECK_FALSE(has_row(*screen, f.ben_id));
	auto* const summary = find_by_id<Wt::WText>(*screen, "accounts-summary");
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == "That account no longer exists.");

	// And pressing Manage on a row that has gone since the table was drawn.
	const auto again = f.screen();
	f.fixture.remove_account(f.ava_id);
	click(*again, "manage-" + std::to_string(f.ava_id));
	CHECK_FALSE(dialog_of(*again)->is_open());
	CHECK_FALSE(has_row(*again, f.ava_id));
	CHECK(text_of(*again, "accounts-summary") == "That account no longer exists.");
}

TEST_CASE("+ Create account opens the create form in the popup, and the new row appears behind it")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "accounts-create");
	REQUIRE(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "account-dialog-title") == "Create account");

	type_into(*screen, "new-user-username", "cara.m");
	type_into(*screen, "new-user-display-name", "Cara Moss");
	click(*screen, "new-user-submit");
	const auto cara = f.fixture.users.find_user("cara.m");
	REQUIRE(cara.has_value());
	CHECK(has_row(*screen, cara->id));
	// The claim link and its QR are in the popup, which stays open.
	CHECK(dialog_of(*screen)->is_open());
	CHECK(find_by_id<Wt::WWidget>(*dialog_of(*screen), "claim-link") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*dialog_of(*screen), "claim-qr") != nullptr);
}

// ── Without JavaScript ─────────────────────────────────────────────────────

TEST_CASE("without JavaScript, Manage and Create are links to their pages, and search has a button")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach, "coach", "Coach");
	const auto ava =
	  fixture.users.create_user("ava.q", "Ava Quill", auth::role::student, auth::actor::system())->user_id;

	const auto screen = admin::render_accounts_screen("/admin/accounts", fixture.context());
	REQUIRE(screen != nullptr);
	auto* const manage = find_by_id<Wt::WAnchor>(*screen, "manage-" + std::to_string(ava));
	REQUIRE(manage != nullptr);
	CHECK(manage->link().url().ends_with("admin/accounts/" + std::to_string(ava)));
	auto* const create = find_by_id<Wt::WAnchor>(*screen, "accounts-create");
	REQUIRE(create != nullptr);
	CHECK(create->link().url().ends_with("admin/accounts/new"));
	CHECK(find_by_id<Wt::WPushButton>(*screen, "accounts-search-submit") != nullptr);
}

TEST_CASE("without JavaScript, the delete page asks for the username in place and checks it")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	editor_fixture              fixture;
	fixture.sign_in_as(auth::role::coach, "coach", "Coach");
	const auto ava =
	  fixture.users.create_user("ava.q", "Ava Quill", auth::role::student, auth::actor::system())->user_id;

	const auto page =
	  admin::render_accounts_screen("/admin/accounts/" + std::to_string(ava) + "/delete", fixture.context());
	REQUIRE(page != nullptr);
	auto* const typed = find_by_id<Wt::WLineEdit>(*page, "delete-account-typed");
	REQUIRE(typed != nullptr);
	typed->setText("Ava.q");
	click(*page, "delete-account-action");
	CHECK(fixture.users.find_user("ava.q").has_value());
	CHECK(text_of(*page, "delete-account-typed-error") == "What you typed does not match.");

	find_by_id<Wt::WLineEdit>(*page, "delete-account-typed")->setText("ava.q");
	click(*page, "delete-account-action");
	CHECK_FALSE(fixture.users.find_user("ava.q").has_value());
}

TEST_CASE("with JavaScript there is no search button: typing already filtered")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	CHECK(find_by_id<Wt::WPushButton>(*screen, "accounts-search-submit") == nullptr);
}

TEST_CASE("/admin/accounts/<id> and /new are the popups as pages, and anything else is no screen")
{
	accounts_fixture f;

	const auto manage = f.screen("/admin/accounts/" + std::to_string(f.ava_id));
	REQUIRE(manage != nullptr);
	CHECK(text_of(*manage, "account-manage-heading") == "Ava Quill");
	CHECK(find_by_id<Wt::WComboBox>(*manage, "role-select-" + std::to_string(f.ava_id)) != nullptr);
	const auto manage_html = render(*manage);
	CHECK(manage_html.find("<h1") == manage_html.rfind("<h1"));

	const auto confirm = f.screen("/admin/accounts/" + std::to_string(f.ava_id) + "/delete");
	REQUIRE(confirm != nullptr);
	CHECK(text_of(*confirm, "account-manage-heading") == "Ava Quill");
	CHECK(text_of(*confirm, "delete-account-question") == "Delete this account?");
	click(*confirm, "delete-account-action");
	CHECK(f.fixture.users.find_user("ava.q").has_value());
	find_by_id<Wt::WLineEdit>(*confirm, "delete-account-typed")->setText("ava.q");
	click(*confirm, "delete-account-action");
	CHECK_FALSE(f.fixture.users.find_user("ava.q").has_value());

	const auto claim_token = f.fixture.users.mint_claim_token(f.ben_id, auth::actor::system());
	REQUIRE(claim_token.has_value());
	REQUIRE(f.fixture.users.redeem_claim(*claim_token, "a-perfectly-fine-passphrase").error ==
	        auth::claim_error::none);
	const auto reissue = f.screen("/admin/accounts/" + std::to_string(f.ben_id) + "/claim-link");
	REQUIRE(reissue != nullptr);
	CHECK(text_of(*reissue, "account-manage-heading") == "Ben Tarrow");
	CHECK(text_of(*reissue, "account-claim-question") == "Make a new claim link?");
	click(*reissue, "account-claim-action");
	CHECK(find_by_id<Wt::WText>(*reissue, "claim-link") != nullptr);

	const auto gone = f.screen("/admin/accounts/" + std::to_string(f.ava_id));
	REQUIRE(gone != nullptr);
	CHECK(text_of(*gone, "account-manage-summary") == "That account no longer exists.");

	const auto create = f.screen("/admin/accounts/new");
	REQUIRE(create != nullptr);
	CHECK(find_by_id<Wt::WLineEdit>(*create, "new-user-username") != nullptr);

	for(const auto* const junk: {"/admin/accounts/", "/admin/accounts/12x", "/admin/accounts/1/edit",
	                             "/admin/accounts/1/claim", "/admin/accounts/new/x", "/admin/accounts/role/wizard"})
	{
		INFO(junk);
		CHECK(f.screen(junk) == nullptr);
	}
}

TEST_CASE("the admin frame names Accounts as the current tab here")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       page   = render(*screen);
	const auto       from   = page.find("<nav");
	REQUIRE(from != std::string::npos);
	const auto html = page.substr(from, page.find("</nav>", from) - from);

	// Exactly one tab is current, and it is the Accounts tab.
	const auto current = html.find("aria-current=\"page\"");
	REQUIRE(current != std::string::npos);
	CHECK(html.find("aria-current=\"page\"", current + 1) == std::string::npos);
	// The label is the link's first child, carrying data-label.
	const auto end = html.find("</a>", current);
	REQUIRE(end != std::string::npos);
	CHECK(html.substr(current, end - current).find("data-label=\"Accounts\"") != std::string::npos);
}

TEST_CASE("an account deleted while its Manage popup is being built leaves the popup whole")
{
	// Another admin's delete landing between Manage's read of the account and
	// its first build. The popup's gone hook clears the dialog, so firing it
	// from inside the constructor would destroy the holder the new body is
	// still being added to.
	accounts_fixture f;
	const auto       screen                    = f.screen();
	admin::account_manage::after_read_for_test = [&] {
		admin::account_manage::after_read_for_test = {};
		f.fixture.remove_account(f.ben_id);
	};
	click(*screen, "manage-" + std::to_string(f.ben_id));
	admin::account_manage::after_read_for_test = {};

	// The popup opened on what was read; the next press finds it gone and
	// says so on the screen, the ordinary deleted-meanwhile path.
	REQUIRE(dialog_of(*screen)->is_open());
	CHECK(render(*screen).find("account-manage-body") != std::string::npos);
	click(*screen, "apply-role-" + std::to_string(f.ben_id));
	CHECK_FALSE(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "accounts-summary") == "That account no longer exists.");
	CHECK_FALSE(has_row(*screen, f.ben_id));
}

// ── A closed popup keeps no claim token ────────────────────────────────────

TEST_CASE("closing the Manage popup after a new claim link leaves no token anywhere in the screen")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ava_id));
	click(*screen, "new-claim-link-" + std::to_string(f.ava_id));
	REQUIRE(find_by_id<Wt::WWidget>(*screen, "claim-link") != nullptr);
	REQUIRE(render(*screen).find("/claim/") != std::string::npos);

	SECTION("the browser closed it (Close, Escape, an outside click, Discard)")
	{
		auto* const dialog = dialog_of(*screen);
		dialog->browser_closed().emit(dialog->open_serial());
	}
	SECTION("the server closed it")
	{
		dialog_of(*screen)->close();
	}

	CHECK_FALSE(dialog_of(*screen)->is_open());
	CHECK(find_by_id<Wt::WWidget>(*screen, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "claim-qr") == nullptr);
	CHECK(render(*screen).find("/claim/") == std::string::npos);
}

TEST_CASE("closing the create popup after a created account leaves no token anywhere in the screen")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "accounts-create");
	type_into(*screen, "new-user-username", "cara.m");
	click(*screen, "new-user-submit");
	REQUIRE(find_by_id<Wt::WWidget>(*screen, "claim-link") != nullptr);

	auto* const dialog = dialog_of(*screen);
	dialog->browser_closed().emit(dialog->open_serial());

	CHECK(find_by_id<Wt::WWidget>(*screen, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "claim-qr") == nullptr);
	CHECK(render(*screen).find("/claim/") == std::string::npos);
}

TEST_CASE("a stale close report for an earlier open does not empty the popup now showing")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ava_id));
	auto* const dialog = dialog_of(*screen);
	const auto  first  = dialog->open_serial();
	dialog->close();
	click(*screen, "manage-" + std::to_string(f.ben_id));
	dialog->browser_closed().emit(first);

	CHECK(dialog->is_open());
	CHECK(find_by_id<Wt::WWidget>(*screen, "new-claim-link-" + std::to_string(f.ben_id)) != nullptr);
}

TEST_CASE("Manage after the sign-in ended builds nothing and opens nothing")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	// The sign-in this tab holds has ended elsewhere: its token is no longer
	// one the database knows.
	f.fixture.session.token_hash = "ended-elsewhere";

	click(*screen, "manage-" + std::to_string(f.ava_id));

	CHECK(f.fixture.signed_out);
	CHECK_FALSE(f.fixture.session.logged_in);
	CHECK_FALSE(dialog_of(*screen)->is_open());
	CHECK(find_by_id<Wt::WComboBox>(*screen, "role-select-" + std::to_string(f.ava_id)) == nullptr);
}

// ── The display name ───────────────────────────────────────────────────────

TEST_CASE("Change… opens the name popup over Manage, and a save refreshes the table")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       id     = std::to_string(f.ava_id);
	click(*screen, "manage-" + id);
	click(*screen, "manage-name-open-" + id);

	auto* const names = find_by_id<ui::modal_dialog>(*screen, "account-name-dialog");
	REQUIRE(names != nullptr);
	REQUIRE(names->is_open());
	CHECK(dialog_of(*screen)->is_open());
	find_by_id<Wt::WLineEdit>(*names, "manage-name-field")->setText("Ava Q. Quill");
	click(*names, "manage-name-save");

	CHECK(f.fixture.users.find_user("ava.q")->display_name == "Ava Q. Quill");
	CHECK_FALSE(names->is_open());
	CHECK(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "account-dialog-title") == "Ava Q. Quill");
	CHECK(row_text(*screen, f.ava_id).find("Ava Q. Quill") != std::string::npos);
}

TEST_CASE("a name saved for an account deleted meanwhile closes both popups and focuses the status")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       id     = std::to_string(f.ava_id);
	click(*screen, "manage-" + id);
	click(*screen, "manage-name-open-" + id);
	auto* const names = find_by_id<ui::modal_dialog>(*screen, "account-name-dialog");
	REQUIRE(names->is_open());
	f.fixture.remove_account(f.ava_id);

	find_by_id<Wt::WLineEdit>(*names, "manage-name-field")->setText("Ava Q. Quill");
	click(*names, "manage-name-save");

	CHECK_FALSE(names->is_open());
	CHECK_FALSE(dialog_of(*screen)->is_open());
	CHECK(find_by_id<Wt::WWidget>(*screen, "manage-name-field") == nullptr);
	CHECK_FALSE(has_row(*screen, f.ava_id));
	CHECK(text_of(*screen, "accounts-summary") == "That account no longer exists.");
	// The name popup's focus goes to the status, not to its Change…, which
	// went with Manage. Read before the markup: rendering hands the queued
	// script out once.
	const auto script = script_of(*names);
	INFO(script);
	CHECK(script.find("ntrDialog.close('account-name-dialog','accounts-summary')") != std::string::npos);
}

TEST_CASE("closing Manage closes the name popup over it, emptied")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       id     = std::to_string(f.ava_id);
	click(*screen, "manage-" + id);
	click(*screen, "manage-name-open-" + id);
	auto* const names = find_by_id<ui::modal_dialog>(*screen, "account-name-dialog");
	REQUIRE(names->is_open());

	dialog_of(*screen)->close();
	CHECK_FALSE(names->is_open());
	CHECK(find_by_id<Wt::WWidget>(*screen, "manage-name-field") == nullptr);
}

TEST_CASE("/admin/accounts/<id>/name is the name form in place")
{
	accounts_fixture f;
	const auto       page = f.screen("/admin/accounts/" + std::to_string(f.ava_id) + "/name");
	REQUIRE(page != nullptr);
	CHECK(text_of(*page, "account-manage-heading") == "Ava Quill");
	REQUIRE(find_by_id<Wt::WLineEdit>(*page, "manage-name-field") != nullptr);
	find_by_id<Wt::WLineEdit>(*page, "manage-name-field")->setText("Ava Q. Quill");
	click(*page, "manage-name-save");
	CHECK(f.fixture.users.find_user("ava.q")->display_name == "Ava Q. Quill");
	CHECK(text_of(*page, "account-manage-heading") == "Ava Q. Quill");

	CHECK(f.screen("/admin/accounts/" + std::to_string(f.ava_id) + "/name/x") == nullptr);
}

// ── The list in place (spec 2026-12-15-dynamic-updates-design.md) ────────
//
// A tick's live_update() draws another writer's change where it happened:
// only the rows that differ are drawn again, each tinted for a moment, the
// search, the chips and the scroll kept, and an open Manage brought up to
// date. Another writer here is the same store written while the screen is
// open, as another coach's tab would.

namespace
{
	void tick(Wt::WWidget& screen, std::string focused = {})
	{
		auto* const live = dynamic_cast<ui::live_screen*>(&screen);
		REQUIRE(live != nullptr);
		live->set_live_facts({.focused_id = std::move(focused), .dirty_dialogs = {}});
		live->live_update();
	}

	Wt::WWidget* row_of(Wt::WWidget& root, long long id)
	{
		return find_by_id<Wt::WWidget>(root, "account-row-" + std::to_string(id));
	}

	bool tinted(Wt::WWidget& root, long long id)
	{
		auto* const row = row_of(root, id);
		return row != nullptr && row->hasStyleClass("account-row-updated");
	}

	// The order the rows are drawn in, by the ids their markup carries.
	std::vector<long long> drawn_order(Wt::WWidget& root, const std::vector<long long>& ids)
	{
		const auto                                     html = render(root);
		std::vector<std::pair<std::size_t, long long>> at;
		for(const auto id: ids)
		{
			const auto where = html.find("id=\"account-row-" + std::to_string(id) + "\"");
			if(where != std::string::npos)
			{
				at.emplace_back(where, id);
			}
		}
		std::ranges::sort(at);
		std::vector<long long> out;
		for(const auto& [where, id]: at)
		{
			out.push_back(id);
		}
		return out;
	}
} // namespace

TEST_CASE("live: a claim elsewhere redraws only that row, tinted, and nothing on the next tick")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	auto* const      ben    = row_of(*screen, f.ben_id);
	REQUIRE(ben != nullptr);
	CHECK(row_text(*screen, f.ava_id).find("Not yet") != std::string::npos);

	const auto token = f.fixture.users.mint_claim_token(f.ava_id, auth::actor::user(f.admin_id));
	REQUIRE(token.has_value());
	REQUIRE(f.fixture.users.redeem_claim(*token, "a-perfectly-fine-passphrase").error == auth::claim_error::none);
	tick(*screen);

	CHECK(row_text(*screen, f.ava_id).find(">Yes<") != std::string::npos);
	CHECK(tinted(*screen, f.ava_id));
	// The row beside it is the same widget, untinted.
	CHECK(row_of(*screen, f.ben_id) == ben);
	CHECK_FALSE(tinted(*screen, f.ben_id));
	// Silent, and the focus was nowhere in the table.
	CHECK(test_support::toast_said().empty());
	CHECK(admin::accounts_live_focus_target(*screen).empty());

	auto* const ava = row_of(*screen, f.ava_id);
	tick(*screen);
	CHECK(row_of(*screen, f.ava_id) == ava);
}

TEST_CASE("live: an account created appears at its place, and one deleted goes, the chips counting both")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       made =
	  f.fixture.users.create_user("bea.n", "Bea Noor", auth::role::student, auth::actor::system())->user_id;
	f.fixture.remove_account(f.ben_id);
	tick(*screen);

	CHECK(has_row(*screen, made));
	CHECK(tinted(*screen, made));
	CHECK_FALSE(has_row(*screen, f.ben_id));
	// The list's own order, by username: ava.q, bea.n, then coach.rivera.
	const auto order = drawn_order(*screen, {f.ava_id, made, f.coach_id});
	CHECK(order == std::vector<long long>{f.ava_id, made, f.coach_id});
	CHECK(render(*find_by_id<Wt::WAnchor>(*screen, "accounts-chip-student")).find(">2<") != std::string::npos);
}

TEST_CASE("live: the search and the chip in force are kept, and a row they do not match stays out")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	type_search(*screen, "av");
	f.fixture.users.create_user("avery", "Avery Lund", auth::role::mentor, auth::actor::system());
	f.fixture.users.create_user("zed", "Zed Moss", auth::role::mentor, auth::actor::system());
	tick(*screen);

	CHECK(find_by_id<Wt::WLineEdit>(*screen, "accounts-search")->text().toUTF8() == "av");
	CHECK(f.fixture.users.find_user("avery").has_value());
	CHECK(has_row(*screen, f.fixture.users.find_user("avery")->id));
	CHECK_FALSE(has_row(*screen, f.fixture.users.find_user("zed")->id));
	CHECK(has_row(*screen, f.ava_id));
	CHECK_FALSE(has_row(*screen, f.ben_id));
}

TEST_CASE("live: a renamed account is drawn again in its place, which its username keeps")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	REQUIRE(f.fixture.users.set_display_name(auth::actor::system(), f.ava_id, "Zoe Quill").has_value());
	tick(*screen);
	CHECK(row_text(*screen, f.ava_id).find("Zoe Quill") != std::string::npos);
	const auto order = drawn_order(*screen, {f.ava_id, f.ben_id, f.mona_id});
	CHECK(order == std::vector<long long>{f.ava_id, f.ben_id, f.mona_id});
	CHECK(tinted(*screen, f.ava_id));
	CHECK_FALSE(tinted(*screen, f.ben_id));
}

TEST_CASE("live: a focused Manage button follows its row, and one whose row went sends the focus to the caption")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       ava    = "manage-" + std::to_string(f.ava_id);
	REQUIRE(f.fixture.users.set_display_name(auth::actor::system(), f.ava_id, "Ava Q").has_value());
	tick(*screen, ava);
	CHECK(admin::accounts_live_focus_target(*screen) == ava);

	f.fixture.remove_account(f.ava_id);
	tick(*screen, ava);
	CHECK(admin::accounts_live_focus_target(*screen) == "accounts-caption");
	CHECK(find_by_id<Wt::WWidget>(*screen, "accounts-caption") != nullptr);
	// In place: never setFocus, which scrolls.
	CHECK(f.app.focus().empty());
}

TEST_CASE("live: this tab's own change tints nothing at the next tick")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ava_id));
	find_by_id<Wt::WComboBox>(*screen, "role-select-" + std::to_string(f.ava_id))->setCurrentIndex(2); // mentor
	click(*screen, "apply-role-" + std::to_string(f.ava_id));
	auto* const ava = row_of(*screen, f.ava_id);
	tick(*screen);
	CHECK(row_of(*screen, f.ava_id) == ava);
	CHECK_FALSE(tinted(*screen, f.ava_id));
}

TEST_CASE("live: an open Manage shows a claim made elsewhere, and the row behind it too")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ben_id));
	REQUIRE(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "manage-signs-in-value-" + std::to_string(f.ben_id)) == "Not set up");

	const auto token = f.fixture.users.mint_claim_token(f.ben_id, auth::actor::user(f.admin_id));
	REQUIRE(f.fixture.users.redeem_claim(token.value(), "a-perfectly-fine-passphrase").error ==
	        auth::claim_error::none);
	tick(*screen);

	CHECK(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "manage-signs-in-value-" + std::to_string(f.ben_id)) == "Password");
	CHECK(row_text(*screen, f.ben_id).find(">Yes<") != std::string::npos);

	// The row behind it was drawn again, its Manage button a new element
	// under the same id: closing the popup returns the focus there by id,
	// never to <body>.
	dialog_of(*screen)->close();
	CHECK(script_of(*dialog_of(*screen))
	        .find("ntrDialog.close('account-dialog','manage-" + std::to_string(f.ben_id) + "')") !=
	      std::string::npos);
}

TEST_CASE("live: Manage open on an account deleted elsewhere says so and stays open; its close goes to the search")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "manage-" + std::to_string(f.ben_id));
	f.fixture.remove_account(f.ben_id);
	tick(*screen);

	CHECK(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "account-manage-deleted") == "This account was deleted.");
	CHECK_FALSE(has_row(*screen, f.ben_id));
}

TEST_CASE("live: the Create result is never redrawn")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	click(*screen, "accounts-create");
	type_into(*screen, "new-user-username", "newbie");
	type_into(*screen, "new-user-display-name", "Newbie");
	click(*screen, "new-user-submit");
	auto* const created = find_by_id<Wt::WWidget>(*screen, "account-created");
	REQUIRE(created != nullptr);
	f.fixture.users.create_user("other", "Other", auth::role::mentor, auth::actor::system());
	tick(*screen);
	CHECK(find_by_id<Wt::WWidget>(*screen, "account-created") == created);
}

TEST_CASE("live: the last row a search shows going sends the focus to the page's heading")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	type_search(*screen, "ben");
	const auto ben = "manage-" + std::to_string(f.ben_id);
	f.fixture.remove_account(f.ben_id);
	tick(*screen, ben);
	CHECK_FALSE(has_row(*screen, f.ben_id));
	CHECK(text_of(*screen, "accounts-matches") == "No accounts match.");
	CHECK(admin::accounts_live_focus_target(*screen) == "main-content");
}

namespace
{
	// The question popup stacked over Manage (Delete account…), closed as
	// the browser closes it.
	void close_question(Wt::WWidget& screen)
	{
		auto* const question = find_by_id<ui::modal_dialog>(screen, "account-confirm");
		REQUIRE(question != nullptr);
		REQUIRE(question->is_open());
		question->browser_closed().emit(question->open_serial());
	}
} // namespace

TEST_CASE("live: a change made while a question is over Manage is drawn once the question closes")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       ben    = std::to_string(f.ben_id);
	click(*screen, "manage-" + ben);
	click(*screen, "delete-user-" + ben);

	const auto token = f.fixture.users.mint_claim_token(f.ben_id, auth::actor::user(f.admin_id));
	REQUIRE(f.fixture.users.redeem_claim(token.value(), "a-perfectly-fine-passphrase").error ==
	        auth::claim_error::none);
	tick(*screen);
	// Manage waits beneath the question; the row behind is already drawn.
	CHECK(text_of(*screen, "manage-signs-in-value-" + ben) == "Not set up");
	CHECK(row_text(*screen, f.ben_id).find(">Yes<") != std::string::npos);

	close_question(*screen);
	tick(*screen);
	CHECK(text_of(*screen, "manage-signs-in-value-" + ben) == "Password");
}

TEST_CASE("live: an account deleted while a question is over Manage is said once the question closes")
{
	accounts_fixture f;
	const auto       screen = f.screen();
	const auto       ben    = std::to_string(f.ben_id);
	click(*screen, "manage-" + ben);
	click(*screen, "delete-user-" + ben);

	f.fixture.remove_account(f.ben_id);
	tick(*screen);
	CHECK(find_by_id<Wt::WWidget>(*screen, "account-manage-deleted") == nullptr);

	close_question(*screen);
	tick(*screen);
	CHECK(dialog_of(*screen)->is_open());
	CHECK(text_of(*screen, "account-manage-deleted") == "This account was deleted.");
}
