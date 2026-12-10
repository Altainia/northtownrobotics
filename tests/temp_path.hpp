#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>
#include <string_view>
#include <unistd.h>

namespace test_support
{
	namespace detail
	{
		// Every path handed out, removed (recursively, errors ignored) when
		// the process exits: several callers create a directory and never
		// remove it, and a fresh name per run would otherwise leave one behind
		// in /tmp every time.
		struct scratch_registry
		{
			std::mutex                         lock;
			std::vector<std::filesystem::path> paths;

			void remove_all()
			{
				const std::scoped_lock held{lock};
				for(const auto& path: paths)
				{
					std::error_code ignored;
					std::filesystem::remove_all(path, ignored);
				}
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
	// when the process exits (a caller may remove it sooner).
	//
	// Every test that needs a scratch path uses this rather than a name of its
	// own: the copies this replaced each solved the same problem, and the ones
	// that did not are the race.
	inline std::filesystem::path unique_temp_path(std::string_view stem)
	{
		static std::atomic<int> serial{0};
		auto                    path = std::filesystem::temp_directory_path() /
		            (std::string{stem} + "-" + std::to_string(::getpid()) + "-" + std::to_string(serial.fetch_add(1)));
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
