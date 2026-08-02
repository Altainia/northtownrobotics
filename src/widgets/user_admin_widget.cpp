#include "user_admin_widget.hpp"

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& /*users*/, auth::session_data& /*session*/)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setStyleClass("user-admin");
	return container;
}
