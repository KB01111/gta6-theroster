#pragma once

#include "core/game_backend.h"

namespace shellco {

bool valid_settings(const Settings& settings);
int guard_slots(const PropertyDef&, int level);
Money upgrade_cost(const PropertyDef&, int current_level);
bool buy_property(CompanyState&, const PropertyDef&, Seconds);
bool upgrade_property(CompanyState&, const PropertyDef&, Seconds);
bool select_racket(CompanyState&, const PropertyDef&, const std::string&, Seconds);
DailyProjection property_projection(const CompanyState&, const PropertyDef&);
DailyProjection project_day(const CompanyState&, const Catalog&);

struct Payday { int cycles{}; int missed{}; };
Payday tick_economy(CompanyState&, const Catalog&, ClockSource, Seconds now, Seconds event_time);
bool transfer_cash(CompanyState&, IGameBackend&, Money amount, bool deposit);

}
