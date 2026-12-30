#pragma once

#include "core/game_backend.h"

#include <string_view>

namespace shellco {

inline constexpr int walk_in_limit = 12;
PropertyDef walk_in_site(bool business, int number, Position coords);

const PropertyDef* patrol_checkpoint(const Catalog&, const PropertyDef& home, int respect);
int respect_tier(int respect);
Money patrol_reward(int respect);
bool defended(const CompanyState&, const PropertyState&);
void earn_xp(CompanyState&, MemberRecord&, std::uint64_t amount, Seconds now);
bool valid_settings(const Settings& settings);
int guard_slots(const PropertyDef&, int level);
Money upgrade_cost(const PropertyDef&, int current_level);
Money sale_price(const PropertyDef&, int current_level);
bool buy_property(CompanyState&, const PropertyDef&, Seconds);
bool upgrade_property(CompanyState&, const PropertyDef&, Seconds);
bool select_racket(CompanyState&, const PropertyDef&, const std::string&, Seconds);
DailyProjection property_projection(const CompanyState&, const PropertyDef&,
                                    std::optional<std::string_view> preview_racket = {});
DailyProjection project_day(const CompanyState&, const Catalog&);

struct Payday { int cycles{}; int missed{}; };
Payday tick_economy(CompanyState&, const Catalog&, ClockSource, Seconds now, Seconds event_time);
// On acceptance, return the expected wallet balance, including zero.
std::optional<Money> transfer_cash(CompanyState&, IGameBackend&, Money amount, bool deposit);

}
