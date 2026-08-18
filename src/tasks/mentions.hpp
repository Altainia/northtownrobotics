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
	// Two hazards are accepted rather than defended against, both bounded by
	// display names being set by a manage_users holder and not self-chosen:
	// a superstring name wins wherever both apply, and a display name
	// containing '@' or leading punctuation may match unintendedly.
	//
	// Resolution happens at WRITE time and the ids are stored, so a later
	// rename does not rewrite history and no query ever re-parses text.
	std::vector<long long> parse_mentions(std::string_view                 body,
	                                      const std::vector<roster_entry>& roster,
	                                      long long                        author_id);
} // namespace tasks
