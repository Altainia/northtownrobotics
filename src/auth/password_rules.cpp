#include "password_rules.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

namespace
{
	std::string lowercased(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		for(const unsigned char c: text)
		{
			out.push_back(static_cast<char>(std::tolower(c)));
		}
		return out;
	}

	// A deliberately small list: the point is to catch the handful of choices a
	// hurried teenager actually makes, not to reimplement a breach corpus.
	// Entries shorter than min_password_length are still listed — the length
	// check runs first, but keeping them documents the intent if that floor
	// ever moves.
	constexpr std::array common_passwords{
	  "password",   "password1", "password123", "12345678",   "123456789",  "1234567890",
	  "qwerty",     "qwertyui",  "qwerty123",   "letmein",    "welcome",    "welcome1",
	  "iloveyou",   "admin",     "administrator", "abc12345", "monkey",     "dragon",
	  "sunshine",   "princess",  "football",    "baseball",   "robotics",   "robotics1",
	  "northtown",  "stinger",   "sting-r",     "team5098",   "changeme",   "trustno1",
	};
} // namespace

namespace auth
{
	password_problem check_password(const std::string& password, const std::string& username)
	{
		if(password.size() < min_password_length)
		{
			return password_problem::too_short;
		}

		const auto lowered = lowercased(password);

		if(std::ranges::find(common_passwords, lowered) != common_passwords.end())
		{
			return password_problem::too_common;
		}

		// Every string contains the empty string, so an unguarded find() here
		// would reject every password whenever the username is blank.
		if(!username.empty() && lowered.find(lowercased(username)) != std::string::npos)
		{
			return password_problem::contains_username;
		}

		return password_problem::none;
	}

	std::string_view password_message(password_problem problem)
	{
		switch(problem)
		{
		case password_problem::none:
			return "";
		case password_problem::too_short:
			return "Please choose a password of at least 8 characters. A short phrase you can "
			       "remember works well — there are no requirements about symbols or capitals.";
		case password_problem::too_common:
			return "That password is one of the most commonly used ones, so it is among the first "
			       "anyone would try. Please choose something else.";
		case password_problem::contains_username:
			return "Please choose a password that does not contain your username.";
		}
		return "";
	}
} // namespace auth
