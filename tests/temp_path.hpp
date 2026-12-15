#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include <unistd.h>

namespace test_support
{
	namespace detail
	{
		// Whether `other` is a name made from `name`: `name` followed by '.'
		// or '-' and then anything ("<path>.sqlite3", "<path>.sqlite3-journal",
		// "<path>-wal"), never another serial's ("x-1-1" is not "x-1-10").
		inline bool made_from(std::string_view other, std::string_view name)
		{
			return other.size() > name.size() && other.starts_with(name) &&
			       (other[name.size()] == '.' || other[name.size()] == '-');
		}

		// Removes each of `paths` (all in one directory, the temp directory)
		// and every sibling made from one, in one pass over the directory:
		// recursively, errors ignored.
		inline void remove_with_suffixes(const std::vector<std::filesystem::path>& paths)
		{
			if(paths.empty())
			{
				return;
			}
			std::error_code          ignored;
			std::vector<std::string> names;
			for(const auto& path: paths)
			{
				std::filesystem::remove_all(path, ignored);
				names.push_back(path.filename().string());
			}
			std::error_code listing;
			for(std::filesystem::directory_iterator it{paths.front().parent_path(), listing}, end; !listing && it != end;
			    it.increment(listing))
			{
				const auto other = it->path().filename().string();
				for(const auto& name: names)
				{
					if(made_from(other, name))
					{
						std::filesystem::remove_all(it->path(), ignored);
						break;
					}
				}
			}
		}

		// Every path handed out, removed with what was made from it
		// (remove_with_suffixes) when the process exits: several callers create a directory and never
		// remove it, and a fresh name per run would otherwise leave one behind
		// in /tmp every time.
		struct scratch_registry
		{
			std::mutex                         lock;
			std::vector<std::filesystem::path> paths;

			void remove_all()
			{
				const std::scoped_lock held{lock};
				remove_with_suffixes(paths);
				paths.clear();
			}

			~scratch_registry() { remove_all(); }
		};

		inline scratch_registry& registry()
		{
			static scratch_registry instance;
			return instance;
		}
	} // namespace detail

	// A path under the system temp directory that no other test case, and no
	// other call in this process, is given: "<stem>-<pid>-<serial>".
	//
	// The pid separates test cases, because ctest runs each TEST_CASE as its
	// own process and runs them concurrently: a fixed name is shared by every
	// case that picks it, and one case's remove_all() deletes the tree another
	// is reading (test_seed_loader's two "partial" cases failed 3 runs in 30
	// under ctest -j16). The serial separates calls within one process, where
	// a binary is run on its own or a case makes several. Nothing is created:
	// the caller makes the file or directory, and whatever is there is removed
	// when the process exits (a caller may remove it sooner), with every file
	// named for it plus a '.' or '-' suffix ("<path>.sqlite3" and its
	// journal). Whatever a dead process with the same pid left under the name
	// is removed before it is handed out.
	//
	// Every test that needs a scratch path uses this rather than a name of its
	// own: the copies this replaced each solved the same problem, and the ones
	// that did not are the race.
	inline std::filesystem::path unique_temp_path(std::string_view stem)
	{
		static std::atomic<int> serial{0};
		auto                    path = std::filesystem::temp_directory_path() /
		            (std::string{stem} + "-" + std::to_string(::getpid()) + "-" + std::to_string(serial.fetch_add(1)));
		// A dead process with this pid may have left files under this very
		// name (a pid is reused): a database already holding the rows a test
		// is about to insert. Gone before the name is handed out.
		detail::remove_with_suffixes({path});
		auto&                  scratch = detail::registry();
		const std::scoped_lock held{scratch.lock};
		scratch.paths.push_back(path);
		return path;
	}

	// The exit step, callable early: remove every path handed out so far.
	inline void remove_scratch()
	{
		detail::registry().remove_all();
	}
} // namespace test_support
