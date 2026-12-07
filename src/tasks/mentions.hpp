#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tasks
{
	// What the parser matches against. Deliberately id + display name only,
	// mirroring auth::user_db::capability_holder — which is already gated on
	// the actor and already withholds usernames from board users.
	struct roster_entry
	{
		long long   id{0};
		std::string display_name;
	};

	// Every account mentioned in `body`, in order of first appearance,
	// deduplicated, with `author_id` excluded.
	//
	// Mentions are `@` followed by a display name, NOT a username: sub-project
	// 2's list_users_with_capability withholds the login-name roster from
	// board users on purpose (a student calling it gets display names only),
	// and a @username affordance would reverse that decision.
	//
	// Five rules, each of which is a test in tests/test_mentions.cpp:
	//
	//  1. LONGEST match wins at each '@'. Display names are person-typed and
	//     one can be a prefix of another ("Alex Smith" / "Alex Smithers");
	//     the longer must win or the wrong person is notified.
	//  2. A display name shared by two accounts mentions BOTH. Picking one
	//     silently would be a coin flip that reaches the wrong person.
	//  3. Case-insensitive.
	//  4. The RAW body is parsed, so an @name inside a code fence still
	//     mentions. A false positive costs one unwanted notification; a
	//     missed mention costs the thing mentions exist for.
	//  5. Word boundaries: a match must end at the body's end or a non-alphanumeric
	//     character. "@Alex Smith" does not match the prefix in "@Alex Smithsonian's";
	//     "@Alice Nguyen's" and "@Ben Okoro, thanks" both resolve correctly.
	//
	// Display names are self-chosen (My account's Change name), so the bound
	// on what a name can do to a mention is the name rules
	// (auth::display_name_refusal), not who sets names: no name contains '@',
	// so none can start a second mention inside another, and no two names
	// share a key (case-folded ASCII, whitespace collapsed), so rule 2's
	// shared name can only be a database edited by hand. One hazard is still
	// accepted rather than defended against: a superstring name ("Alex
	// Smithers" over "Alex Smith") wins wherever both apply, by rule 1, and
	// a name with leading punctuation may match unintendedly. Because names are
	// self-chosen, someone may pick "Sam's" and so take ordinary prose ("@Sam's
	// idea") from Sam; the comment's "Mentioned:" line shows who was reached,
	// and a coach can rename the account (docs/known-issues.md).
	//
	// Resolution happens at WRITE time and the ids are stored, so a later
	// rename does not rewrite history and no query ever re-parses text.
	std::vector<long long> parse_mentions(std::string_view                 body,
	                                      const std::vector<roster_entry>& roster,
	                                      long long                        author_id);

	// The names the browser's @mention suggestions offer
	// (resources/js/mention_suggest.js), for a field's data-mention-roster: a
	// JSON array of every entry's display name but `viewer_id`'s, in roster
	// order. Display names only, never a username (roster_entry carries none),
	// and a convenience only: what a posted text mentions is parse_mentions'
	// answer against a roster read at the press.
	std::string mention_names_json(const std::vector<roster_entry>& roster, long long viewer_id);
} // namespace tasks
