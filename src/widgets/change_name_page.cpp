#include "change_name_page.hpp"

#include <Wt/WAnchor.h>

#include <string>

#include "auth/capability.hpp"
#include "auth/display_name.hpp"
#include "auth/display_name_rules.hpp"
#include "paths.hpp"
#include "widgets/name_form.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		void add_back_link(Wt::WContainerWidget* parent)
		{
			auto* const back = parent->addNew<Wt::WAnchor>(page_link(std::string{paths::members_path}));
			set_plain_text(back, "Back to My account");
			back->setId("change-name-done-back");
		}
	} // namespace

	std::unique_ptr<Wt::WContainerWidget> make_change_name_page(auth::user_db&      users,
	                                                            auth::session_data& session,
	                                                            actor_check         check)
	{
		auto        page = std::make_unique<Wt::WContainerWidget>();
		auto* const host = page.get();
		host->setStyleClass("change-name-page");
		add_heading(host, "h1", "Change name", "page-title");

		// The session's grant, read when the page loaded; the press re-checks
		// it in user_db, which refuses with the same sentence.
		if(!auth::can(session.capabilities, auth::capability::change_own_name))
		{
			add_paragraph(host, auth::display_name_by_coach_sentence, "prose")->setId("change-name-coach-note");
			add_back_link(host);
			return page;
		}

		name_form_options options{
		  .id      = "change-name",
		  .current = auth::name_or_username(session.display_name, session.username),
		  .submit  = [&users, &session](std::string typed) {
			  return users.set_display_name(auth::actor::user(session.user_id), session.user_id, typed);
		  },
		  .stored = [&users, &session]() -> std::optional<std::string> {
			  const auto now = users.find_user_by_id(session.user_id);
			  return now.has_value() ? std::optional{auth::name_or_username(now->display_name, now->username)}
			                         : std::nullopt;
		  },
		  .signed_in   = [check = std::move(check)] { return check().has_value(); },
		  .cancel      = name_form_cancel::link,
		  .cancel_path = std::string{paths::members_path},
		};
		auto* const form = host->addNew<name_form>(std::move(options));
		// The link back appears once the change is made, after the form.
		auto* const after = host->addNew<Wt::WContainerWidget>();
		form->saved().connect([&session, form, after](const std::string& stored) {
			session.display_name = stored;
			form->status().announce(name_changed_message);
			if(after->count() == 0)
			{
				add_back_link(after);
			}
		});
		return page;
	}

	std::unique_ptr<Wt::WContainerWidget> make_change_name_page(const render_context& ctx)
	{
		return make_change_name_page(ctx.users, ctx.session, make_actor_check(ctx));
	}
} // namespace ui
