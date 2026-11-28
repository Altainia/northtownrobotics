#pragma once

#include <string>

#include "attendance/team_clock.hpp"

// set_team_zone_name is process-wide: sets the team zone for one scope and
// unsets it however the scope ends, a failed REQUIRE or a throw included, so a
// zone cannot leak into later cases.
struct team_zone_in_scope
{
	explicit team_zone_in_scope(std::string name) { attendance::set_team_zone_name(std::move(name)); }
	~team_zone_in_scope() { attendance::set_team_zone_name(""); }
	team_zone_in_scope(const team_zone_in_scope&)            = delete;
	team_zone_in_scope& operator=(const team_zone_in_scope&) = delete;
};
