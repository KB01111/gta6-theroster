#include "core/property_engine.h"

#include <algorithm>
#include <limits>

namespace shellco {

PropertyDef walk_in_site(bool business, int number, Position coords) {
    const auto suffix = std::to_string(number);
    return {(business ? "walkin-shop-" : "walkin-base-") + suffix,
            (business ? "Local Business " : "Safehouse ") + suffix,
            business ? Category::front_business : Category::hideout, coords, true,
            business ? 3000 : 1500, business ? 650 : 300, business ? 150 : 100,
            4, business ? 1 : 2, 1, true, {"protection", "hospitality"}, "category"};
}

namespace {

int racket_bonus(std::string_view racket) {
    if (racket == "distribution") return 35;
    if (racket == "protection") return 25;
    if (racket == "hospitality") return 20;
    return racket.empty() ? 0 : 10;
}

bool active_manager(const CompanyState& state, const PropertyDef& def, const PropertyState& property) {
    const auto member = state.members.find(property.manager_member_id);
    return member != state.members.end() && member->second.status == Status::active &&
           member->second.role == Role::manager && member->second.assigned_property_id == def.id;
}

void charge(CompanyState& state, Money cost, Seconds now, std::string description) {
    state.treasury -= cost;
    record_balance(state, now, -cost, description);
    add_activity(state, now, std::move(description));
}

}

const PropertyDef* patrol_checkpoint(const Catalog& catalog, const PropertyDef& home, int respect) {
    std::vector<const PropertyDef*> choices;
    for (const auto& [id, site] : catalog) {
        if (id != home.id && site.coords_verified && valid_site(site.coords) &&
            distance_squared(home.coords, site.coords) >= 100 * 100) choices.push_back(&site);
    }
    if (choices.empty()) return nullptr;
    std::ranges::stable_sort(choices, {}, [&](const PropertyDef* site) {
        return distance_squared(home.coords, site->coords);
    });
    return choices[static_cast<std::size_t>(respect) % choices.size()];
}

int respect_tier(int respect) {
    return std::min(5, respect / 3);
}

Money patrol_reward(int respect) {
    return 300 + 100 * respect_tier(respect);
}

bool defended(const CompanyState& state, const PropertyState& site) {
    return std::ranges::any_of(site.assigned_guard_ids, [&](MemberId id) {
        const auto guard = state.members.find(id);
        return guard != state.members.end() && guard->second.status == Status::active && guard->second.role == Role::guard;
    });
}

void earn_xp(CompanyState& state, MemberRecord& member, std::uint64_t amount, Seconds now) {
    if (member.xp <= std::numeric_limits<std::uint64_t>::max() - amount) member.xp += amount;
    const auto rank = 1 + static_cast<int>(std::min<std::uint64_t>(99, member.xp / 100));
    if (rank > member.rank) {
        member.rank = rank;
        add_activity(state, now, member.name + " promoted to rank " + std::to_string(rank));
    }
}

bool valid_settings(const Settings& s) {
    return s.max_active_squad >= 1 && s.max_active_squad <= 8 &&
           s.spawn_radius >= 25 && s.spawn_radius <= 350 &&
           s.despawn_radius >= s.spawn_radius + 10 && s.despawn_radius <= 500 &&
           s.recovery_duration >= 0 && s.recovery_duration <= 7 * day &&
           s.recovery_cost >= 0 && s.recovery_cost <= unit_price_limit &&
           s.max_catchup_days >= 1 && s.max_catchup_days <= 7;
}

int guard_slots(const PropertyDef& def, int level) {
    return def.guard_slots_base + std::max(0, level - 1) * def.guard_slots_per_level;
}

Money upgrade_cost(const PropertyDef& def, int current_level) {
    return def.purchase_price * (current_level + 1) / 2;
}

Money sale_price(const PropertyDef& def, int current_level) {
    Money invested = def.purchase_price;
    for (int level = 1; level < std::min(current_level, def.max_level); ++level)
        invested += upgrade_cost(def, level);
    return invested / 2;
}

bool buy_property(CompanyState& state, const PropertyDef& def, Seconds now) {
    const auto existing = state.properties.find(def.id);
    if (!def.coords_verified || !valid_position(def.coords) || state.treasury < def.purchase_price ||
        (existing != state.properties.end() && existing->second.owned)) return false;
    state.properties[def.id] = PropertyState{true, 1, {}, 0, {}, 0};
    if (def.category == Category::hideout && state.headquarters.empty()) state.headquarters = def.id;
    charge(state, def.purchase_price, now, "Purchased " + def.name);
    return true;
}

bool upgrade_property(CompanyState& state, const PropertyDef& def, Seconds now) {
    const auto found = state.properties.find(def.id);
    if (found == state.properties.end() || !found->second.owned || found->second.level >= def.max_level) return false;
    const auto cost = upgrade_cost(def, found->second.level);
    if (state.treasury < cost) return false;
    ++found->second.level;
    charge(state, cost, now, "Upgraded " + def.name + " to level " + std::to_string(found->second.level));
    return true;
}

bool select_racket(CompanyState& state, const PropertyDef& def, const std::string& racket, Seconds now) {
    auto property = state.properties.find(def.id);
    if (property == state.properties.end() || !property->second.owned ||
        (!racket.empty() && std::ranges::find(def.available_rackets, racket) == def.available_rackets.end())) return false;
    property->second.active_racket = racket;
    add_activity(state, now, def.name + ": " + (racket.empty() ? "racket disabled" : racket));
    return true;
}

DailyProjection property_projection(const CompanyState& state, const PropertyDef& def,
                                    std::optional<std::string_view> preview_racket) {
    DailyProjection result;
    const auto found = state.properties.find(def.id);
    if (found == state.properties.end() || !found->second.owned) return result;
    const auto& property = found->second;
    const auto level = std::clamp(property.level, 1, def.max_level) - 1;
    const auto selected = preview_racket.value_or(property.active_racket);
    const int racket = std::ranges::find(def.available_rackets, selected) == def.available_rackets.end()
        ? 0 : racket_bonus(selected);
    int staff = 5 * property.control;
    if (active_manager(state, def, property))
        staff += 15 + std::min(10, state.members.at(property.manager_member_id).rank - 1);
    if (racket) {
        int security = 0;
        for (auto id : property.assigned_guard_ids) {
            const auto guard = state.members.find(id);
            if (guard != state.members.end() && guard->second.status == Status::active &&
                guard->second.role == Role::guard && guard->second.assigned_property_id == def.id)
                security += 5 + (guard->second.rank - 1);
        }
        staff += std::min(10, security);
    }
    result.income = def.base_daily_income * (100 + 50 * level) * (100 + racket) * (100 + staff) / 1'000'000;
    result.upkeep = def.base_upkeep * (100 + 25 * level) / 100;
    return result;
}

DailyProjection project_day(const CompanyState& state, const Catalog& catalog) {
    DailyProjection total;
    for (const auto& [id, def] : catalog) {
        const auto projected = property_projection(state, def);
        total.income += projected.income;
        total.upkeep += projected.upkeep;
    }
    for (const auto& [id, member] : state.members) {
        if (member.status == Status::active) total.payroll += member.wage_per_day;
    }
    return total;
}

Payday tick_economy(CompanyState& state, const Catalog& catalog, ClockSource source, Seconds now, Seconds event_time) {
    if (source == ClockSource::none || now <= 0) return {};
    if (state.clock_source != source || !state.last_payday) {
        state.clock_source = source;
        state.last_payday = now;
        return {};
    }
    if (now < state.last_payday) return {};
    const auto elapsed = now - state.last_payday;
    const auto cycles = static_cast<int>(std::min<Seconds>(elapsed / day, state.settings.max_catchup_days));
    if (!cycles) return {};
    state.last_payday = now - elapsed % day;
    Payday result{cycles, 0};
    for (int i = 0; i < cycles; ++i) {
        const auto projected = project_day(state, catalog);
        const auto previous = state.treasury;
        const auto net = projected.net();
        const bool missed = previous + net < 0;
        state.treasury = std::clamp(previous + net, Money{}, balance_limit);
        record_balance(state, event_time, state.treasury - previous, missed ? "Missed payroll" : "Payday");
        for (auto& [id, property] : state.properties) {
            if (!property.owned) continue;
            if (property.control && (missed || (!property.patrolled && !defended(state, property)))) {
                --property.control;
                const auto site = catalog.find(id);
                add_activity(state, event_time, "Lost ground at " + (site == catalog.end() ? id : site->second.name) +
                             (missed ? " / Unpaid crew" : " / No guard"));
            }
            property.patrolled = false;
            property.shift_done = false;
            if (!missed) property.unpaid_cycles = 0;
            else if (property.unpaid_cycles != std::numeric_limits<std::uint32_t>::max()) ++property.unpaid_cycles;
        }
        if (missed) ++result.missed;
        for (auto& [id, member] : state.members) {
            if (member.status != Status::active) continue;
            member.loyalty = std::clamp(member.loyalty + (missed ? -3 : 1), 0, 100);
            if (missed || member.role == Role::bench) continue;
            earn_xp(state, member, 10, event_time);
        }
    }
    add_activity(state, event_time, result.missed ? "Payroll shortfall. Crew loyalty fell" :
                 "Payday settled. Treasury $" + std::to_string(state.treasury));
    return result;
}

std::optional<Money> transfer_cash(CompanyState& state, IGameBackend& game, Money amount, bool deposit) {
    if (amount <= 0 || amount > transfer_limit || (deposit ? state.treasury > balance_limit - amount : state.treasury < amount)) return std::nullopt;
    const auto cash = game.player_cash();
    if (!cash || *cash < 0 || (deposit ? *cash < amount : *cash > wallet_limit - amount)) return std::nullopt;
    const Money delta = deposit ? -amount : amount;
    if (!game.change_player_cash(delta)) return std::nullopt;
    state.treasury -= delta;
    return *cash + delta;
}

}
