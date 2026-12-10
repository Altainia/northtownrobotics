#include "header_panel.hpp"

#include <Wt/WEvent.h>

#include <utility>

namespace ui
{
	header_panel::header_panel(header_panel_config config):
	  m_config{std::move(config)}, m_outside{this, "outsideClick", m_config.outside_key}
	{
		setStyleClass(m_config.id_prefix + "-badge");

		// Named by the first refresh(): the constructor asks the host nothing.
		m_toggle = ui::add_icon_button(this, m_config.glyph, std::string{});
		m_toggle->setId(m_config.id_prefix + "-toggle");
		m_toggle->setAttributeValue("aria-expanded", "false");

		m_panel = addNew<Wt::WContainerWidget>();
		m_panel->setId(m_config.id_prefix + "-panel");
		m_panel->setStyleClass(m_config.id_prefix + "-panel");
		m_panel->hide();

		m_toggle->clicked().connect([this] {
			if(is_open())
			{
				collapse();
				return;
			}
			// Opening sends the panel's rows from the server (a hidden
			// panel's content is sent when it is shown), so the sign-in
			// first. Signed out, the tab is already on /members and this
			// widget was retired with the member area: nothing after the
			// return.
			const auto held = m_config.check();
			if(!held)
			{
				return;
			}
			m_panel->show();
			m_toggle->setAttributeValue("aria-expanded", "true");
			m_outside.arm(*this);
		});

		// A press outside closes the panel WITHOUT moving focus: the person
		// pressed somewhere else on purpose and focus belongs there.
		m_outside.pressed().connect([this] { collapse(); });

		// Bound on this container, the common ancestor of the button and the
		// panel: right after the opening click focus is still on the button,
		// a sibling of the panel, so a listener on the panel alone would miss
		// it. Guarded on the panel being open.
		keyWentDown().connect([this](const Wt::WKeyEvent& event) {
			if(event.key() == Wt::Key::Escape && is_open())
			{
				close();
			}
		});
	}

	// m_outside's own destructor removes the listener: the member area is
	// destroyed and rebuilt at sign-in and sign-out, and a listener outliving
	// this widget must not fire into a dead one.
	header_panel::~header_panel() = default;

	bool header_panel::is_open() const
	{
		return !m_panel->isHidden();
	}

	void header_panel::collapse()
	{
		m_outside.disarm();
		m_panel->hide();
		m_toggle->setAttributeValue("aria-expanded", "false");
	}

	void header_panel::close()
	{
		collapse();
		m_toggle->setFocus(true);
	}

	void header_panel::refresh()
	{
		// Closed first, and without close()'s focus: a refresh runs on every
		// navigation, including to pages that never touched this panel, and a
		// row focused inside the panel is about to be destroyed by the redraw.
		collapse();

		// The numeral only for a non-zero count: a "0" beside the icon reads
		// as something to look at when there is nothing.
		const auto n = m_config.count();
		ui::set_icon_button(m_toggle, m_config.glyph, m_config.name_for(n),
		                    n == 0 ? std::string{} : std::to_string(n));

		m_panel->clear();
		m_config.fill(m_panel);
	}
} // namespace ui
