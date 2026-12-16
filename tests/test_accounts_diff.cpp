// What changed in /admin/accounts' table between what a tab drew and a fresh
// load (admin/accounts_diff.hpp; spec 2026-12-15-dynamic-updates-design.md,
// "Accounts, updating in place"). Pure: rows by id and fingerprint.
#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "admin/accounts_diff.hpp"

using admin::account_changes;
using admin::diff_accounts;
using admin::drawn_account_row;

namespace
{
	drawn_account_row row(long long id, const char* fingerprint = "same")
	{
		return drawn_account_row{.id = id, .fingerprint = fingerprint};
	}

	bool empty(const account_changes& c)
	{
		return c.added.empty() && c.removed.empty() && c.changed.empty();
	}

	using ids = std::vector<long long>;
} // namespace

TEST_CASE("the same table is no change")
{
	const std::vector before{row(3), row(1), row(2)};
	CHECK(empty(diff_accounts(before, before)));
	CHECK(empty(diff_accounts({}, {})));
}

TEST_CASE("an account created is added, in the list's own order")
{
	const std::vector before{row(1), row(3)};
	const std::vector after{row(5), row(1), row(4), row(3)};
	const auto        c = diff_accounts(before, after);
	// The list's order (after), never the ids'.
	CHECK(c.added == ids{5, 4});
	CHECK(c.removed.empty());
	CHECK(c.changed.empty());
}

TEST_CASE("an account deleted, or no longer matching the search or chip, is removed")
{
	const std::vector before{row(4), row(1), row(3)};
	const std::vector after{row(1)};
	const auto        c = diff_accounts(before, after);
	CHECK(c.removed == ids{4, 3});
	CHECK(c.added.empty());
	CHECK(c.changed.empty());
}

TEST_CASE("a row whose drawn facts differ is changed, and its neighbours are not")
{
	// A claim: "Not yet" became "Yes".
	const std::vector before{row(1, "Ava|Student|Not yet"), row(2, "Ben|Student|Yes")};
	const std::vector after{row(1, "Ava|Student|Yes"), row(2, "Ben|Student|Yes")};
	const auto        c = diff_accounts(before, after);
	CHECK(c.changed == ids{1});
	CHECK(c.added.empty());
	CHECK(c.removed.empty());
}

TEST_CASE("a row out of order among the rows that stayed is changed, so it is drawn at its new place")
{
	// A rename moves Ava after Ben; her fingerprint is unchanged here to
	// show the order alone counts.
	const std::vector before{row(1), row(2), row(3)};
	const std::vector after{row(2), row(1), row(3)};
	const auto        c = diff_accounts(before, after);
	CHECK(c.changed.size() == 1);
	CHECK(c.added.empty());
	CHECK(c.removed.empty());
	// Whichever is redrawn, the rest keep their order: the kept rows of
	// `after` less the changed one are in their drawn order.
	std::vector<long long> kept;
	for(const auto& r: after)
	{
		if(r.id != c.changed.front())
		{
			kept.push_back(r.id);
		}
	}
	std::vector<long long> drawn;
	for(const auto& r: before)
	{
		if(r.id != c.changed.front())
		{
			drawn.push_back(r.id);
		}
	}
	CHECK(kept == drawn);
}

TEST_CASE("added, removed and changed together, each in the list's order")
{
	const std::vector before{row(1), row(2, "old"), row(3), row(6, "old")};
	const std::vector after{row(7), row(1), row(6, "new"), row(2, "new"), row(5)};
	const auto        c = diff_accounts(before, after);
	CHECK(c.added == ids{7, 5});
	CHECK(c.removed == ids{3});
	CHECK(c.changed == ids{6, 2});
}
