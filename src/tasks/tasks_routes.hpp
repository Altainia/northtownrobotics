#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "paths.hpp"
#include "tasks/task.hpp"
#include "tasks/task_search.hpp"

namespace tasks
{
	enum class screen
	{
		board,
		timeline,
		archive,
		settings,
	};

	struct screen_info
	{
		screen           id;
		std::string_view path;
		std::string_view label;
		// The settings screen is the only one a member may not reach. The
		// shell filters its sub-nav on this, because a nav link to something
		// that 404s is worse than no link — the same rule admin_routes.hpp's
		// `implemented` flag encodes.
		bool requires_manage;
	};

	// Notifications are not here: they are a page of their own,
	// /notifications (notifications_root below), whose unread count is the
	// bell's alone.
	inline constexpr std::array<screen_info, 4> tasks_screens{{
	  {screen::board, "/tasks", "Board", false},
	  {screen::timeline, "/tasks/timeline", "Timeline", false},
	  // requires_manage is false: archiving is a coach's write, but LOOKING
	  // at what was archived is not. A member who watched a card vanish from
	  // the board needs somewhere to find it, exactly as the timeline and the
	  // per-field history are already visible to everyone. The screen carries
	  // no write controls at all — the Archive/Unarchive button lives on the
	  // editor, gated on archive_tasks.
	  {screen::archive, "/tasks/archive", "Archive", false},
	  {screen::settings, "/tasks/settings", "Settings", true},
	}};

	// Exact match only, resolved BEFORE any task id. Screen names are never
	// numeric and ids always are, so the two can never collide.
	constexpr const screen_info* find_screen(std::string_view path)
	{
		const auto found = std::ranges::find(tasks_screens, path, &screen_info::path);
		return found == tasks_screens.end() ? nullptr : &*found;
	}

	namespace detail
	{
		// A positive id written as digits and nothing else, or 0. The same
		// strictness as task_id_from_path, for the same reason.
		constexpr long long positive_id(std::string_view digits)
		{
			if(digits.empty())
			{
				return 0;
			}
			for(const char c: digits)
			{
				if(c < '0' || c > '9')
				{
					return 0;
				}
			}
			long long  value  = 0;
			const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), value);
			if(result.ec != std::errc{} || result.ptr != digits.data() + digits.size())
			{
				return 0;
			}
			return value > 0 ? value : 0;
		}
	} // namespace detail

	// The task id in "/tasks/<id>", or 0 for anything that is not exactly
	// that. 0 is the rejection value and never a valid id.
	//
	// Deliberately strict. Coercing an unparseable segment would route
	// "/tasks/settings-oops" to task 0 and render an editor for nothing;
	// std::stoll would do exactly that for "42x", and throw for the rest.
	constexpr long long task_id_from_path(std::string_view path)
	{
		if(!path.starts_with(paths::tasks_prefix))
		{
			return 0;
		}
		return detail::positive_id(path.substr(paths::tasks_prefix.size()));
	}

	// A task's page: "/tasks/<id>". Built here so every link to one is
	// spelled once.
	inline std::string task_path(long long id)
	{
		return std::string{paths::tasks_prefix} + std::to_string(id);
	}

	// "Archive this task…" without JavaScript: "/tasks/<id>/archive", the
	// task page's popup as a page of its own (archive_form.hpp).
	inline constexpr std::string_view archive_suffix = "/archive";

	inline std::string archive_task_path(long long id)
	{
		return task_path(id) + std::string{archive_suffix};
	}

	// The id in "/tasks/<id>/archive", or 0 for anything that is not exactly
	// that — task_id_from_path's strictness, for its reason.
	constexpr long long archive_task_id_from_path(std::string_view path)
	{
		if(!path.ends_with(archive_suffix))
		{
			return 0;
		}
		return task_id_from_path(path.substr(0, path.size() - archive_suffix.size()));
	}

	// "Copy…" without JavaScript: "/tasks/<id>/copy", the task page's copy
	// popup as a page of its own (copy_task_form.hpp).
	inline constexpr std::string_view copy_suffix = "/copy";

	inline std::string copy_task_path(long long id)
	{
		return task_path(id) + std::string{copy_suffix};
	}

	// The id in "/tasks/<id>/copy", or 0 for anything that is not exactly
	// that, as archive_task_id_from_path.
	constexpr long long copy_task_id_from_path(std::string_view path)
	{
		if(!path.ends_with(copy_suffix))
		{
			return 0;
		}
		return task_id_from_path(path.substr(0, path.size() - copy_suffix.size()));
	}

	// "Comment on this change" (draft changes and review spec): the task
	// page with its comment box holding a quote of change <change> of
	// submission <number> of the draft a review task reviews,
	// "/tasks/<id>/comment/<number>/<change>". The change is one segment of
	// [A-Za-z0-9._-] (admin::change_anchor's spelling less "change-"); any
	// other spelling is nullopt, and routing the 404.
	struct task_comment_route
	{
		long long   task_id{0};
		int         number{0};
		std::string change;
	};

	inline constexpr std::string_view comment_infix = "/comment/";

	inline std::string task_comment_path(long long task_id, int number, std::string_view change)
	{
		return task_path(task_id) + std::string{comment_infix} + std::to_string(number) + "/" + std::string{change};
	}

	// The longest change segment accepted: far beyond any id the changes
	// view spells, short enough that nothing unbounded is looked up.
	inline constexpr std::size_t max_comment_change_size = 200;

	inline std::optional<task_comment_route> task_comment_route_from(std::string_view path)
	{
		const auto infix = path.find(comment_infix);
		if(infix == std::string_view::npos)
		{
			return std::nullopt;
		}
		const auto task_id = task_id_from_path(path.substr(0, infix));
		const auto rest    = path.substr(infix + comment_infix.size());
		const auto slash   = rest.find('/');
		if(task_id == 0 || slash == std::string_view::npos)
		{
			return std::nullopt;
		}
		const auto number = detail::positive_id(rest.substr(0, slash));
		const auto change = rest.substr(slash + 1);
		if(number == 0 || number > 1'000'000 || change.empty() || change.size() > max_comment_change_size)
		{
			return std::nullopt;
		}
		for(const char c: change)
		{
			const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
			                c == '.' || c == '_';
			if(!ok)
			{
				return std::nullopt;
			}
		}
		return task_comment_route{
		  .task_id = task_id, .number = static_cast<int>(number), .change = std::string{change}};
	}

	// The notifications page, a page of its own outside the task board
	// (paths::notifications_prefix is its claimed prefix). Its older pages
	// without JavaScript are "/notifications/before/<id>", the rows older
	// than <id>; with JavaScript "Show older notifications" appends in place.
	inline constexpr std::string_view notifications_root          = "/notifications";
	inline constexpr std::string_view notifications_before_prefix = "/notifications/before/";

	inline std::string notifications_before_path(long long id)
	{
		return std::string{notifications_before_prefix} + std::to_string(id);
	}

	// The id in exactly that spelling, a positive integer and nothing after
	// it, or nullopt (the site's 404) — task_id_from_path's strictness.
	constexpr std::optional<long long> notifications_before_from(std::string_view path)
	{
		if(!path.starts_with(notifications_before_prefix))
		{
			return std::nullopt;
		}
		const auto id = detail::positive_id(path.substr(notifications_before_prefix.size()));
		if(id == 0)
		{
			return std::nullopt;
		}
		return id;
	}

	// The search segment: "/find/<q>", last in a board or Archive path. The
	// query is the rest of the path, "/" and all (as Accounts' search), in
	// search_query_text's one spelling: anything else after "/find/" (blank,
	// padded, two spaces) is not a query, and routing's 404.
	inline constexpr std::string_view find_segment = "/find/";

	// Whether `query` can be kept in an address: no "/"-separated part of it is
	// exactly "." or "..", which a browser removes from a path (a reload, a
	// copied link) before the server sees it. Such a query still filters in
	// place; it is only never written into the address, and never read from one.
	constexpr bool query_is_addressable(std::string_view query)
	{
		while(true)
		{
			const auto end  = query.find('/');
			const auto part = query.substr(0, end);
			if(part == "." || part == "..")
			{
				return false;
			}
			if(end == std::string_view::npos)
			{
				return true;
			}
			query.remove_prefix(end + 1);
		}
	}

	namespace detail
	{
		// Whether `rest` starts with the whole segment `segment` ("/mine"),
		// which is then taken off it.
		constexpr bool take_segment(std::string_view& rest, std::string_view segment)
		{
			if(rest == segment || (rest.starts_with(segment) && rest[segment.size()] == '/'))
			{
				rest.remove_prefix(segment.size());
				return true;
			}
			return false;
		}

		// The query `segment` spells ("/find/<q>"), or nullopt.
		inline std::optional<std::string> query_from_segment(std::string_view segment)
		{
			if(!segment.starts_with(find_segment))
			{
				return std::nullopt;
			}
			const auto query = segment.substr(find_segment.size());
			if(query.empty() || search_query_text(query) != query || !query_is_addressable(query))
			{
				return std::nullopt;
			}
			return std::string{query};
		}
	} // namespace detail

	// What the board shows: whose tasks, of which type, and matching which
	// search. Filters are path segments, not query parameters or session
	// state, so a filtered board is a URL — bookmarkable, shareable, and
	// reachable without JavaScript (a link, not a script, changes it).
	//
	// The segments come in one order — who, then type, then the search — so
	// each filter has exactly one spelling: /tasks, /tasks/mine,
	// /tasks/unassigned, /tasks/type/3, /tasks/mine/type/3,
	// /tasks/unassigned/type/3, and any of them followed by /find/<q>.
	struct board_filter
	{
		enum who
		{
			all,
			mine,
			unassigned,
		};

		who                      who{all};
		std::optional<long long> type_id;
		// search_query_text's spelling; empty for no search.
		std::string query;

		friend bool operator==(const board_filter&, const board_filter&) = default;
	};

	inline std::string board_path(const board_filter& filter)
	{
		std::string path{paths::tasks_path};
		if(filter.who == board_filter::mine)
		{
			path += "/mine";
		}
		else if(filter.who == board_filter::unassigned)
		{
			path += "/unassigned";
		}
		if(filter.type_id.has_value())
		{
			path += "/type/" + std::to_string(*filter.type_id);
		}
		if(!filter.query.empty())
		{
			path += std::string{find_segment} + filter.query;
		}
		return path;
	}

	// The filter a path spells, or nullopt for anything that is not exactly
	// one of the spellings board_path produces — which routing turns into
	// the site's 404. Optional rather than a bare board_filter (the plan's
	// signature) because "/tasks/mine/extra" must be told apart from "/tasks".
	inline std::optional<board_filter> board_filter_from(std::string_view path)
	{
		if(path == paths::tasks_path)
		{
			return board_filter{};
		}
		if(!path.starts_with(paths::tasks_prefix))
		{
			return std::nullopt;
		}
		// From the prefix's own slash, so every segment below starts with one.
		auto         rest = path.substr(paths::tasks_prefix.size() - 1);
		board_filter filter;
		if(detail::take_segment(rest, "/mine"))
		{
			filter.who = board_filter::mine;
		}
		else if(detail::take_segment(rest, "/unassigned"))
		{
			filter.who = board_filter::unassigned;
		}
		constexpr std::string_view type_segment = "/type/";
		if(rest.starts_with(type_segment))
		{
			rest.remove_prefix(type_segment.size());
			const auto end = std::min(rest.find('/'), rest.size());
			const auto id  = detail::positive_id(rest.substr(0, end));
			if(id == 0)
			{
				return std::nullopt;
			}
			filter.type_id = id;
			rest.remove_prefix(end);
		}
		if(rest.starts_with(find_segment))
		{
			auto query = detail::query_from_segment(rest);
			if(!query.has_value())
			{
				return std::nullopt;
			}
			filter.query = std::move(*query);
			return filter;
		}
		// Anything left over ("/tasks/" included: its "/" is never empty) is
		// not a spelling board_path makes.
		if(!rest.empty())
		{
			return std::nullopt;
		}
		return filter;
	}

	// The Archive, searched or not: "/tasks/archive" and
	// "/tasks/archive/find/<q>", one spelling each.
	inline constexpr std::string_view archive_root = "/tasks/archive";

	inline std::string archive_path(std::string_view query)
	{
		std::string path{archive_root};
		if(!query.empty())
		{
			path += std::string{find_segment} + std::string{query};
		}
		return path;
	}

	// "" for the Archive unsearched, the query for its search path, or
	// nullopt (routing's 404) for anything else.
	inline std::optional<std::string> archive_query_from(std::string_view path)
	{
		if(path == archive_root)
		{
			return std::string{};
		}
		if(!path.starts_with(archive_root))
		{
			return std::nullopt;
		}
		return detail::query_from_segment(path.substr(archive_root.size()));
	}

	// The timeline's view is its path, as the board's filter is:
	// /tasks/timeline[/mine | /unassigned | /person/<id>][/from/<YYYY-MM-DD>][/days/<7|14|30>].
	// Segments come in that one order, each at most once, defaults are never
	// written (everyone, the current week's Monday, 14 days), so a view has
	// exactly one spelling and anything else is the site's 404.
	inline constexpr std::string_view timeline_root = "/tasks/timeline";

	inline constexpr std::array<int, 3> timeline_window_sizes{7, 14, 30};

	struct timeline_filter
	{
		enum who
		{
			all,
			mine,
			unassigned,
			person,
		};

		who       who{all};
		long long person_id{0}; // meaningful only when who == person

		friend bool operator==(const timeline_filter&, const timeline_filter&) = default;
	};

	struct timeline_spec
	{
		timeline_filter                            filter{};
		std::optional<std::chrono::year_month_day> from; // nullopt: this week's Monday
		int                                        days{14};

		friend bool operator==(const timeline_spec&, const timeline_spec&) = default;
	};

	inline std::string timeline_path(const timeline_spec& spec)
	{
		std::string path{timeline_root};
		switch(spec.filter.who)
		{
		case timeline_filter::mine:
			path += "/mine";
			break;
		case timeline_filter::unassigned:
			path += "/unassigned";
			break;
		case timeline_filter::person:
			path += "/person/" + std::to_string(spec.filter.person_id);
			break;
		case timeline_filter::all:
			break;
		}
		if(spec.from.has_value())
		{
			path += std::format("/from/{:04}-{:02}-{:02}", static_cast<int>(spec.from->year()),
			                    static_cast<unsigned>(spec.from->month()), static_cast<unsigned>(spec.from->day()));
		}
		if(spec.days != 14)
		{
			path += "/days/" + std::to_string(spec.days);
		}
		return path;
	}

	// The view a path spells, or nullopt for anything that is not exactly a
	// spelling timeline_path produces (so "/days/14" written out is refused).
	inline std::optional<timeline_spec> timeline_spec_from(std::string_view path)
	{
		if(!path.starts_with(timeline_root))
		{
			return std::nullopt;
		}
		auto rest = path.substr(timeline_root.size());
		if(!rest.empty() && rest.front() != '/')
		{
			return std::nullopt;
		}
		std::vector<std::string_view> segments;
		while(!rest.empty())
		{
			rest.remove_prefix(1); // the slash
			const auto slash = rest.find('/');
			const auto seg   = rest.substr(0, slash);
			if(seg.empty())
			{
				return std::nullopt;
			}
			segments.push_back(seg);
			rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash);
		}

		timeline_spec spec;
		std::size_t   i = 0;
		if(i < segments.size())
		{
			if(segments[i] == "mine")
			{
				spec.filter.who = timeline_filter::mine;
				++i;
			}
			else if(segments[i] == "unassigned")
			{
				spec.filter.who = timeline_filter::unassigned;
				++i;
			}
			else if(segments[i] == "person")
			{
				if(i + 1 >= segments.size())
				{
					return std::nullopt;
				}
				const auto id = detail::positive_id(segments[i + 1]);
				if(id == 0)
				{
					return std::nullopt;
				}
				spec.filter.who       = timeline_filter::person;
				spec.filter.person_id = id;
				i += 2;
			}
		}
		if(i < segments.size() && segments[i] == "from")
		{
			if(i + 1 >= segments.size())
			{
				return std::nullopt;
			}
			const auto d      = segments[i + 1];
			const auto digits = [&](std::size_t from, std::size_t count) {
				int value = 0;
				for(std::size_t k = from; k < from + count; ++k)
				{
					if(d[k] < '0' || d[k] > '9')
					{
						return -1;
					}
					value = value * 10 + (d[k] - '0');
				}
				return value;
			};
			if(d.size() != 10 || d[4] != '-' || d[7] != '-')
			{
				return std::nullopt;
			}
			const int y  = digits(0, 4);
			const int m  = digits(5, 2);
			const int dd = digits(8, 2);
			if(y < 0 || m < 0 || dd < 0)
			{
				return std::nullopt;
			}
			const std::chrono::year_month_day ymd{std::chrono::year{y}, std::chrono::month{static_cast<unsigned>(m)},
			                                      std::chrono::day{static_cast<unsigned>(dd)}};
			if(!ymd.ok())
			{
				return std::nullopt;
			}
			spec.from = ymd;
			i += 2;
		}
		if(i < segments.size() && segments[i] == "days")
		{
			if(i + 1 >= segments.size())
			{
				return std::nullopt;
			}
			const auto n = detail::positive_id(segments[i + 1]);
			if(n == 0 || n == 14 ||
			   std::ranges::find(timeline_window_sizes, static_cast<int>(n)) == timeline_window_sizes.end())
			{
				return std::nullopt;
			}
			spec.days = static_cast<int>(n);
			i += 2;
		}
		if(i != segments.size())
		{
			return std::nullopt;
		}
		return spec;
	}

	// /tasks/new, optionally naming the column the new task starts in:
	// /tasks/new/in_progress. The page a browser without JavaScript gets for
	// the board's "+ New task" and "+ Add to <column>"; the same form the
	// popup holds.
	inline constexpr std::string_view new_task_root = "/tasks/new";

	inline std::string new_task_path(std::optional<status> column)
	{
		std::string path{new_task_root};
		if(column.has_value())
		{
			path += "/" + std::string{to_string(*column)};
		}
		return path;
	}

	struct new_task_route
	{
		std::optional<status> column;
	};

	constexpr std::optional<new_task_route> new_task_route_from(std::string_view path)
	{
		if(path == new_task_root)
		{
			return new_task_route{};
		}
		if(!path.starts_with(new_task_root) || path.substr(new_task_root.size()).size() < 2 ||
		   path[new_task_root.size()] != '/')
		{
			return std::nullopt;
		}
		const auto column = status_from_string(path.substr(new_task_root.size() + 1));
		if(!column.has_value())
		{
			return std::nullopt;
		}
		return new_task_route{column};
	}

	// A task type on the settings screen without JavaScript: the Add and
	// Edit popups as pages, /tasks/settings/types/new and
	// /tasks/settings/types/<id>, and the Delete confirmation as
	// /tasks/settings/types/<id>/delete. The settings screen's own gate
	// (manage_settings) refuses all three with the site's 404.
	inline constexpr std::string_view type_settings_prefix = "/tasks/settings/types/";

	inline std::string new_type_path()
	{
		return std::string{type_settings_prefix} + "new";
	}

	inline std::string edit_type_path(long long id)
	{
		return std::string{type_settings_prefix} + std::to_string(id);
	}

	inline std::string delete_type_path(long long id)
	{
		return edit_type_path(id) + "/delete";
	}

	struct type_route
	{
		enum kind
		{
			add,
			edit,
			remove,
		};

		kind      action{add};
		long long id{0}; // 0 for add

		friend bool operator==(const type_route&, const type_route&) = default;
	};

	// Exactly one of the three spellings above, or nullopt (the site's 404).
	// The id is task_id_from_path's strict positive integer.
	constexpr std::optional<type_route> type_route_from(std::string_view path)
	{
		if(!path.starts_with(type_settings_prefix))
		{
			return std::nullopt;
		}
		auto rest = path.substr(type_settings_prefix.size());
		if(rest == "new")
		{
			return type_route{};
		}
		constexpr std::string_view delete_suffix = "/delete";
		auto                       action        = type_route::edit;
		if(rest.ends_with(delete_suffix))
		{
			action = type_route::remove;
			rest.remove_suffix(delete_suffix.size());
		}
		const auto id = detail::positive_id(rest);
		if(id == 0)
		{
			return std::nullopt;
		}
		return type_route{action, id};
	}
} // namespace tasks
