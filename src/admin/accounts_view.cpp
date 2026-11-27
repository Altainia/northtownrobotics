#include "accounts_view.hpp"

#include "admin/admin_shell.hpp"
#include "widgets/user_admin_widget.hpp"

namespace admin
{
	std::unique_ptr<Wt::WWidget> make_accounts_view(const render_context& ctx)
	{
		auto shell = std::make_unique<admin_shell>(screen::dashboard, "Accounts");
		shell->body()->addWidget(make_user_admin_widget(ctx.users, ctx.session, ctx.site_url, ctx.attendance));
		return shell;
	}
} // namespace admin
