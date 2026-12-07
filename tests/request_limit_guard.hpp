#pragma once

#include <cstdint>

#include "media/request_limit.hpp"

namespace test_support
{
	// media::set_max_request_bytes is process-wide: this records the size on
	// construction and restores it on destruction, however the scope ends (a
	// failed REQUIRE included), so a size set by one case cannot leak into
	// the next. A test that sets the size holds one first.
	class request_limit_guard
	{
	public:
		request_limit_guard() : m_saved{media::max_request_bytes()} {}
		~request_limit_guard() { media::set_max_request_bytes(m_saved); }
		request_limit_guard(const request_limit_guard&)            = delete;
		request_limit_guard& operator=(const request_limit_guard&) = delete;

	private:
		std::int64_t m_saved;
	};
} // namespace test_support
