#include "attendance/schedules_view.hpp"

namespace attendance
{
	std::unique_ptr<Wt::WWidget> make_schedules_view(const render_context& /*ctx*/, const route& /*r*/,
	                                                 now_fn /*now*/)
	{
		// The screens arrive with the list (plan Task 5); until then every
		// schedules path is the ordinary 404.
		return nullptr;
	}
} // namespace attendance
