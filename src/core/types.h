#pragma once

#include "config.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace shellco {

using MemberId = std::uint64_t;
using EntityHandle = std::uint64_t;
using MarkerHandle = std::uint64_t;
using Money = std::int64_t;
using Seconds = std::int64_t;
inline constexpr Seconds day = 86'400;
inline constexpr Money balance_limit = 1'000'000'000'000LL;
inline constexpr Money unit_price_limit = 1'000'000'000LL;
inline constexpr Money transfer_limit = 999'999'999;
inline constexpr std::size_t roster_limit = 128;
inline constexpr std::size_t catalog_limit = 64;

struct Position {
    float x{}, y{}, z{}, heading{};
    bool operator==(const Position&) const = default;
};

inline bool valid_position(Position p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
           std::isfinite(p.heading) && (p.x != 0 || p.y != 0 || p.z != 0);
}

inline bool valid_site(Position p) {
    return valid_position(p) && std::abs(p.x) <= 100000 && std::abs(p.y) <= 100000 &&
           std::abs(p.z) <= 100000 && std::abs(p.heading) <= 360;
}

inline double distance_squared(Position a, Position b) {
    const double x = static_cast<double>(a.x) - b.x;
    const double y = static_cast<double>(a.y) - b.y;
    const double z = static_cast<double>(a.z) - b.z;
    return x*x + y*y + z*z;
}

enum class Role { squad, guard, manager, bench };
enum class Status { active, downed, dead };
enum class Category { hideout, warehouse, front_business, garage, club };
enum class ClockSource { none, game, wall };

struct MemberRecord {
    MemberId id{};
    std::string name;
    std::uint64_t model{};
    std::map<std::string, int> appearance;
    Role role{Role::bench};
    std::string assigned_property_id;
    int rank{1};
    std::uint64_t xp{};
    int loyalty{100};
    Money wage_per_day{100};
    std::vector<std::uint32_t> weapon_loadout;
    int max_hp{};
    int armor{};
    Status status{Status::active};
    Seconds recovery_end_time{};
    Seconds recruited_at_game_time{};
    std::string origin_note;
};

struct PropertyDef {
    std::string id;
    std::string name;
    Category category{Category::hideout};
    Position coords;
    bool coords_verified{};
    Money purchase_price{};
    Money base_daily_income{};
    Money base_upkeep{};
    int max_level{1};
    int guard_slots_base{};
    int guard_slots_per_level{};
    bool allows_manager{};
    std::vector<std::string> available_rackets;
    std::string blip_style{"category"};
};

struct PropertyState {
    bool owned{};
    int level{};
    std::string active_racket;
    MemberId manager_member_id{};
    std::vector<MemberId> assigned_guard_ids;
    std::uint32_t unpaid_cycles{};
};

struct Transaction {
    Seconds time{};
    Money amount{};
    Money balance{};
    std::string description;
};

struct ActivityEvent {
    Seconds time{};
    std::string message;
};

struct Settings {
    int max_active_squad{4};
    bool permadeath{};
    bool squad_blips{};
    bool squad_follow{true};
    bool protect_player{true};
    float spawn_radius{120};
    float despawn_radius{160};
    Seconds recovery_duration{300};
    Money recovery_cost{250};
    int max_catchup_days{2};
};

struct CompanyState {
    static constexpr int schema_version = 3;
    std::string name{config::name};
    Money treasury{};
    MemberId next_member_id{1};
    std::map<MemberId, MemberRecord> members;
    std::map<std::string, PropertyState> properties;
    std::map<std::string, Position> sites;
    std::string headquarters;
    std::vector<Transaction> transactions;
    std::vector<ActivityEvent> activity;
    Settings settings;
    ClockSource clock_source{ClockSource::none};
    Seconds last_payday{};
};

using Catalog = std::map<std::string, PropertyDef>;

struct DailyProjection {
    Money income{}, upkeep{}, payroll{};
    [[nodiscard]] Money net() const { return income - upkeep - payroll; }
};

inline void add_activity(CompanyState& state, Seconds time, std::string text) {
    if (state.activity.size() == 64) state.activity.erase(state.activity.begin());
    state.activity.push_back({time, std::move(text)});
}

inline void record_balance(CompanyState& state, Seconds time, Money amount, std::string text) {
    if (state.transactions.size() == 128) state.transactions.erase(state.transactions.begin());
    state.transactions.push_back({time, amount, state.treasury, std::move(text)});
}

}
