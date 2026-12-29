#include "core/roster_engine.h"
#include "core/property_engine.h"

#include <algorithm>
#include <array>
#include <limits>
#include <tuple>

namespace shellco {
namespace {

void unassign(CompanyState& state, const MemberRecord& member) {
    if (auto property = state.properties.find(member.assigned_property_id); property != state.properties.end()) {
        if (property->second.manager_member_id == member.id) property->second.manager_member_id = 0;
        std::erase(property->second.assigned_guard_ids, member.id);
    }
}

}

int squad_size(const CompanyState& state) {
    return static_cast<int>(std::ranges::count_if(state.members, [](const auto& pair) {
        return pair.second.role == Role::squad && pair.second.status != Status::dead;
    }));
}

bool valid_member_name(const std::string& name) {
    return !name.empty() && name.size() <= 48 && std::ranges::all_of(name, [](unsigned char ch) {
        return ch >= 32 && ch <= 126 && ch != '~';
    }) && name.find_first_not_of(' ') != std::string::npos;
}

MemberRecord* recruit_member(CompanyState& state, const PedCandidate& ped, EntityHandle player,
                            std::span<const EntityHandle> assigned, Seconds game_time) {
    if (!ped.handle || !ped.model || !ped.alive || !ped.human || ped.player || ped.story || ped.handle == player ||
        std::ranges::find(assigned, ped.handle) != assigned.end() || state.members.size() >= roster_limit ||
        state.next_member_id == std::numeric_limits<MemberId>::max()) return nullptr;
    constexpr std::array names{"Riley", "Ellis", "Morgan", "Remy", "Sasha", "Jules", "Blaire", "Nico"};
    MemberRecord member;
    member.id = state.next_member_id;
    member.name = std::string(names[(member.id - 1) % names.size()]) + " " + std::to_string(member.id);
    member.model = ped.model;
    member.outfit = ped.outfit;
    member.role = squad_size(state) < state.settings.max_active_squad ? Role::squad : Role::bench;
    member.max_hp = std::clamp(ped.max_hp, 0, 100000);
    member.armor = std::clamp(ped.armor, 0, 1000);
    if (ped.equipped_weapon) member.weapon_loadout.push_back(ped.equipped_weapon);
    member.recruited_at_game_time = game_time;
    member.xp = static_cast<std::uint64_t>(10 * respect_tier(state.respect));
    member.origin_note = member.xp ? "Street recruit / " + std::to_string(member.xp) + " starting XP" : "Street recruit";
    auto [it, added] = state.members.emplace(member.id, std::move(member));
    if (!added) return nullptr;
    ++state.next_member_id;
    return &it->second;
}

bool assign_member(CompanyState& state, const Catalog& catalog, MemberId id, Role role, const std::string& property_id) {
    auto found = state.members.find(id);
    if (found == state.members.end() || found->second.status == Status::dead) return false;
    auto& member = found->second;
    if (role == Role::squad && member.role != Role::squad && squad_size(state) >= state.settings.max_active_squad) return false;
    const bool property_role = role == Role::guard || role == Role::manager;
    auto property = state.properties.find(property_id);
    if (property_role) {
        auto def = catalog.find(property_id);
        if (def == catalog.end() || !def->second.coords_verified || property == state.properties.end() || !property->second.owned) return false;
        const auto& p = property->second;
        const bool existing_guard = std::ranges::find(p.assigned_guard_ids, id) != p.assigned_guard_ids.end();
        if (role == Role::guard && !existing_guard && std::ssize(p.assigned_guard_ids) >= guard_slots(def->second, p.level)) return false;
        if (role == Role::manager && (!def->second.allows_manager || (p.manager_member_id && p.manager_member_id != id))) return false;
    }
    unassign(state, member);
    member.auto_duty = false;
    member.role = role;
    member.assigned_property_id = property_role ? property_id : "";
    if (role == Role::guard) property->second.assigned_guard_ids.push_back(id);
    if (role == Role::manager) property->second.manager_member_id = id;
    return true;
}

bool dispatch_crew(CompanyState& state, const Catalog& catalog, Seconds now) {
    // Reserve fixed orders first. Downed volunteers relinquish their post until recovery.
    struct Volunteer {
        MemberRecord* member;
        Role previous;
        std::string site;
    };
    std::vector<Volunteer> pool;
    for (auto& [id, member] : state.members) {
        if (!member.auto_duty || member.status == Status::dead) continue;
        pool.push_back({&member, member.role, member.assigned_property_id});
        unassign(state, member);
        member.role = Role::bench;
        member.assigned_property_id.clear();
    }
    if (pool.empty()) return false;

    auto fill = [&](Role role, const std::string& site) {
        auto score = [&](const Volunteer& v) {
            const auto& m = *v.member;
            const bool armed = m.kit.weapon || !m.weapon_loadout.empty();
            return std::tuple{v.previous == role && v.site == site,
                              role == Role::manager ? !armed : armed, m.rank, m.loyalty};
        };
        Volunteer* best = nullptr;
        for (auto& v : pool) {
            if (v.member->status != Status::active || v.member->role != Role::bench) continue;
            if (!best || score(v) > score(*best)) best = &v;
        }
        if (!best || !assign_member(state, catalog, best->member->id, role, site)) return false;
        best->member->auto_duty = true;
        return true;
    };

    std::vector<const PropertyDef*> sites;
    for (const auto& [id, def] : catalog) {
        const auto p = state.properties.find(id);
        if (def.coords_verified && p != state.properties.end() && p->second.owned) sites.push_back(&def);
    }
    // A patrol needs an escort even when every volunteer normally works a post.
    if (!state.patrol.home.empty() && squad_size(state) < state.settings.max_active_squad &&
        std::ranges::none_of(state.members, [](const auto& pair) {
            return pair.second.role == Role::squad && pair.second.status == Status::active;
        })) fill(Role::squad, {});

    // Cover profitable sites first, then spread security before doubling up.
    std::ranges::stable_sort(sites, [&](const auto* a, const auto* b) {
        return property_projection(state, *a).income > property_projection(state, *b).income;
    });
    for (const auto* def : sites) {
        if (def->allows_manager && !state.properties.at(def->id).manager_member_id && def->base_daily_income)
            fill(Role::manager, def->id);
    }
    std::ranges::stable_sort(sites, std::greater{}, [&](const auto* site) {
        return state.properties.at(site->id).control;
    });
    for (const auto* def : sites) {
        if (state.properties.at(def->id).assigned_guard_ids.empty()) fill(Role::guard, def->id);
    }
    while (squad_size(state) < state.settings.max_active_squad && fill(Role::squad, {})) {}
    for (const auto* def : sites) {
        while (fill(Role::guard, def->id)) {}
    }

    bool changed = false;
    for (const auto& v : pool) {
        const auto& m = *v.member;
        if (m.role == v.previous && m.assigned_property_id == v.site) continue;
        changed = true;
        if (m.status != Status::active) continue;
        std::string duty = m.role == Role::squad ? "on escort" : "on standby";
        if (!m.assigned_property_id.empty())
            duty = (m.role == Role::manager ? "managing " : "guarding ") + catalog.at(m.assigned_property_id).name;
        add_activity(state, now, "Auto: " + m.name + " " + duty);
    }
    return changed;
}

bool dismiss_member(CompanyState& state, MemberId id) {
    const auto member = state.members.find(id);
    if (member == state.members.end()) return false;
    unassign(state, member->second);
    state.members.erase(member);
    return true;
}

void mark_downed(CompanyState& state, MemberRecord& member, Seconds wall_time) {
    if (member.status != Status::active) return;
    if (state.settings.permadeath) {
        unassign(state, member);
        member.status = Status::dead;
        member.assigned_property_id.clear();
        member.role = Role::bench;
    } else {
        member.status = Status::downed;
        member.recovery_end_time = wall_time + state.settings.recovery_duration;
    }
    add_activity(state, wall_time, member.name + (state.settings.permadeath ? " died" : " is downed"));
}

bool recover_members(CompanyState& state, Seconds wall_time) {
    bool changed = false;
    for (auto& [id, member] : state.members) {
        if (member.status != Status::downed || wall_time < member.recovery_end_time || state.treasury < state.settings.recovery_cost) continue;
        state.treasury -= state.settings.recovery_cost;
        record_balance(state, wall_time, -state.settings.recovery_cost, "Recovered " + member.name);
        add_activity(state, wall_time, member.name + " recovered");
        member.status = Status::active;
        member.recovery_end_time = 0;
        changed = true;
    }
    return changed;
}

}
