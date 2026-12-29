#include "host/vicehook_backend.h"
#include "host/phone_app.h"
#include "host/verified_natives.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <stdexcept>

namespace shellco::host {
namespace {

constexpr std::uint32_t expected_game_version = 1794606036;
constexpr std::uint32_t expected_hook_version = 0x001400;
// VISE 0.9.5 trainer ePedScriptConfigFlags, verified for 1.0.2.1.
constexpr int attack_friendly = 33;
constexpr int avoid_player_vehicle = 41;
constexpr int never_leave_group = 222;

Vector3 vector(Position p) { return {p.x, p.y, p.z, 0}; }

Position position(Entity e) {
    const auto coords = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    return {coords.x, coords.y, coords.z, ENTITY::GET_ENTITY_HEADING(e)};
}

bool exists(Entity entity) { return entity.valid() && ENTITY::DOES_ENTITY_EXIST(entity); }

bool dead(Ped ped) { return ENTITY::IS_ENTITY_DEAD(ped) || PED::IS_PED_DEAD_OR_DYING(ped, TRUE); }

constexpr std::array scan_offsets{Vector3{}, Vector3{5, 0, 0, 0}, Vector3{-5, 0, 0, 0},
                                  Vector3{0, 5, 0, 0}, Vector3{0, -5, 0, 0}};

Ped nearest_ped(Position origin, Vector3 offset) {
    const Vector3 center{origin.x + offset.x, origin.y + offset.y, origin.z, 0};
    verified::EntityBuffer target{};
    if (!vh::invoke<BOOL>(verified::get_closest_ped, center, 18.0f, TRUE, TRUE, target.address(), FALSE, FALSE, -1, FALSE)) return {};
    return target.entity;
}

std::uint32_t style_for(MarkerStyle style) {
    if (style == MarkerStyle::squad) return VH_MARKER_FRIENDLY;
    if (style == MarkerStyle::hideout || style == MarkerStyle::headquarters) return VH_MARKER_SAFEHOUSE;
    return VH_MARKER_WAYPOINT;
}

std::uint32_t colour_for(MarkerStyle style) {
    switch (style) {
    case MarkerStyle::for_sale: return VH_MARKER_COLOUR_YELLOW;
    case MarkerStyle::hideout: return VH_MARKER_COLOUR_LIGHT_BLUE;
    case MarkerStyle::headquarters: return VH_MARKER_COLOUR_GOLD;
    case MarkerStyle::warehouse: return VH_MARKER_COLOUR_ORANGE;
    case MarkerStyle::front_business: return VH_MARKER_COLOUR_GREEN;
    case MarkerStyle::garage: return VH_MARKER_COLOUR_PURPLE;
    case MarkerStyle::club: return VH_MARKER_COLOUR_PINK;
    case MarkerStyle::alert: return VH_MARKER_COLOUR_RED;
    case MarkerStyle::squad: return VH_MARKER_COLOUR_GREY;
    }
    return VH_MARKER_COLOUR_WHITE;
}

std::uint32_t joaat(std::string_view key) {
    std::uint32_t hash = 0;
    for (unsigned char ch : key) {
        hash += ch;
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    return hash + (hash << 15);
}

}

bool ViceHookBackend::supported_build() {
    return getGameVersion() == expected_game_version && getHookVersion() == expected_hook_version;
}

bool ViceHookBackend::script_thread() const noexcept { return std::this_thread::get_id() == thread_; }

void ViceHookBackend::warn_once(std::string_view message) {
    if (warnings_.emplace(message).second) warn(message);
}

std::optional<Player> ViceHookBackend::player() {
    if (!script_thread()) return std::nullopt;
    const auto ped = PLAYER::PLAYER_PED_ID();
    if (!exists(ped) || dead(ped)) return std::nullopt;
    const auto coords = position(ped);
    if (!valid_position(coords)) return std::nullopt;
    for (auto& [id, entry] : markers_) {
        if (entry.pending && sync_marker(entry, *entry.pending)) entry.pending.reset();
    }
    for (auto it = peds_.begin(); it != peds_.end();) {
        const auto id = it->first;
        const auto orphaned_spawn = (it->second.spawned && !it->second.owned);
        ++it;
        if (orphaned_spawn) release(id);
    }
    if (ped != player_ped_) {
        player_ped_ = ped;
        current_player_ = next_entity_++;
    }
    return Player{current_player_, coords};
}

std::optional<PedCandidate> ViceHookBackend::recruit_target(const Player& player, std::span<const EntityHandle> known) {
    if (!script_thread() || player.handle != current_player_) return std::nullopt;
    if (phone_ && phone_->mission_active()) {
        warn_once("Recruitment is unavailable during a story mission");
        return std::nullopt;
    }
    std::erase_if(peds_, [](const auto& pair) { return !pair.second.owned && !pair.second.spawned; });
    std::erase_if(released_ambient_, [](const auto ped) { return !exists(ped) || dead(ped); });
    auto candidate = [&](Entity ped) -> std::optional<PedCandidate> {
        if (ped == player_ped_ || !exists(ped) || !ENTITY::IS_ENTITY_A_PED(ped) || !PED::IS_PED_HUMAN(ped) ||
            PED::IS_PED_A_PLAYER(ped) || dead(ped) || ENTITY::IS_ENTITY_A_MISSION_ENTITY(ped)) return std::nullopt;
        if (std::ranges::find(released_ambient_, ped) != released_ambient_.end() || std::ranges::any_of(known, [&](EntityHandle id) {
            const auto entry = peds_.find(id);
            return entry != peds_.end() && entry->second.ped == ped;
        })) return std::nullopt;
        const auto coords = position(ped);
        if (!valid_position(coords) || distance_squared(coords, player.position) > 18 * 18) return std::nullopt;
        const auto model = vh::invoke<std::uint64_t>(verified::get_model, ped);
        if (!model) return std::nullopt;
        const auto id = next_entity_++;
        const auto hp = ENTITY::GET_ENTITY_MAX_HEALTH(ped, FALSE);
        const auto armor = vh::invoke<float>(verified::read_armor, ped);
        const auto armor_value = std::isfinite(armor) ? static_cast<int>(std::clamp(armor, 0.0f, 600.0f)) : 0;
        const auto weapon = vh::invoke<std::uint32_t>(verified::get_selected_weapon, ped);
        peds_.emplace(id, PedEntry{ped});
        return PedCandidate{id, model, true, true, false, false, hp, armor_value, weapon == verified::unarmed_weapon ? 0u : weapon};
    };

    verified::EntityBuffer target{};
    if (vh::invoke<BOOL>(verified::get_target, PLAYER::GET_PLAYER_INDEX(), target.address())) {
        if (auto result = candidate(target.entity)) return result;
    }
    std::optional<PedCandidate> nearest;
    double best = 18 * 18 + 1;
    for (const auto offset : scan_offsets) {
        const auto ped = nearest_ped(player.position, offset);
        if (const auto result = candidate(ped)) {
            const auto distance = distance_squared(position(ped), player.position);
            if (distance < best) { nearest = result; best = distance; }
        }
    }
    return nearest;
}

EntityState ViceHookBackend::entity_state(EntityHandle id) {
    if (!script_thread()) return EntityState::missing;
    const auto it = peds_.find(id);
    if (it == peds_.end() || !exists(it->second.ped)) return EntityState::missing;
    return dead(it->second.ped) ? EntityState::dead : EntityState::alive;
}

bool ViceHookBackend::own(PedEntry& entry) {
    if (!entry.spawned) entry.original_group = PED::GET_PED_RELATIONSHIP_GROUP_HASH(entry.ped);
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(entry.ped, TRUE, TRUE);
    entry.owned = ENTITY::IS_ENTITY_A_MISSION_ENTITY(entry.ped) != FALSE;
    return entry.owned;
}

bool ViceHookBackend::adopt(EntityHandle id) {
    if (!script_thread()) return false;
    const auto it = peds_.find(id);
    if (it == peds_.end() || it->second.owned || entity_state(id) != EntityState::alive ||
        ENTITY::IS_ENTITY_A_MISSION_ENTITY(it->second.ped)) return false;
    if (own(it->second)) return true;
    warn_once("SET_ENTITY_AS_MISSION_ENTITY did not retain the recruit");
    return false;
}

EntityHandle ViceHookBackend::spawn(const MemberRecord& member, Position coords) {
    if (!script_thread() || !member.model || !valid_position(coords)) return 0;
    Ped ped{};
    if (!spawnPed(member.model, vector(coords), coords.heading, &ped) || !exists(ped)) {
        warn_once("spawnPed failed; the streamer will retry eligible members");
        return 0;
    }
    const auto id = next_entity_++;
    const auto entry = peds_.emplace(id, PedEntry{ped, true}).first;
    if (!own(entry->second)) {
        release(id);
        return 0;
    }
    if (member.max_hp > 0) {
        ENTITY::SET_ENTITY_MAX_HEALTH(ped, member.max_hp);
        ENTITY::SET_ENTITY_HEALTH(ped, member.max_hp, Entity{}, FALSE, FALSE);
    }
    if (member.armor > 0) {
        for (int zone = 0; zone < 6; ++zone) {
            vh::invoke<void>(verified::write_armor_zone, ped, static_cast<float>(std::min(member.armor, 600)) / 6.0f, zone, FALSE);
        }
    }
    for (const auto weapon : member.weapon_loadout) {
        if (!weapon || giveWeapon(ped, weapon)) continue;
        if (!nativeExists(verified::give_item) || !vh::invoke<int>(verified::give_item, ped, weapon, 1, 0)) {
            warn_once("VISE::_GIVE_ITEM_TO_PED did not queue a saved weapon key");
        }
    }
    if (!member.appearance.empty()) warn_once("TODO(verify-native): VISE does not expose a persistent outfit snapshot");
    return id;
}

Entity ViceHookBackend::group_for(Entity ped) {
    auto group = PED::GET_PED_GROUP_INDEX(ped);
    if (group.valid() && PED::DOES_GROUP_EXIST(group)) return group;
    group = vh::invoke<Entity>(verified::create_group);
    if (group.valid() && PED::DOES_GROUP_EXIST(group)) {
        PED::SET_PED_AS_GROUP_LEADER(ped, group, TRUE);
        PED::SET_GROUP_SEPARATION_RANGE(group, 250.0f);
        escort_groups_.push_back(group);
        return group;
    }
    return {};
}

void ViceHookBackend::ally(Ped ped) {
    const auto player_group = PED::GET_PED_RELATIONSHIP_GROUP_HASH(player_ped_);
    if (!player_group) return;
    if (!relationship_group_) {
        const auto name = joaat(std::string(config::id) + "_crew");
        Hash result{};
        if (vh::invoke<BOOL>(verified::add_rel_group, name, reinterpret_cast<Any>(&result))) relationship_group_ = result;
    }
    if (relationship_group_) {
        constexpr int like = 2;
        PED::SET_RELATIONSHIP_BETWEEN_GROUPS(like, relationship_group_, player_group);
        PED::SET_RELATIONSHIP_BETWEEN_GROUPS(like, player_group, relationship_group_);
    } else warn_once("Could not create the crew relationship group; using the player's group");
    PED::SET_PED_RELATIONSHIP_GROUP_HASH(ped, relationship_group_ ? relationship_group_ : player_group);
}

bool ViceHookBackend::follow_player(PedEntry& entry) {
    const auto group = group_for(player_ped_);
    if (!group.valid()) { warn_once("No group available for bodyguards"); return false; }
    if (!entry.original_flags) {
        entry.original_flags = EscortFlags{
            PED::GET_PED_CONFIG_FLAG(entry.ped, attack_friendly),
            PED::GET_PED_CONFIG_FLAG(entry.ped, avoid_player_vehicle),
            PED::GET_PED_CONFIG_FLAG(entry.ped, never_leave_group)};
    }
    PED::SET_PED_AS_GROUP_MEMBER(entry.ped, group);
    vh::invoke<void>(verified::escort_teleport, entry.ped, group, TRUE);
    PED::SET_PED_CONFIG_FLAG(entry.ped, attack_friendly, FALSE);
    PED::SET_PED_CONFIG_FLAG(entry.ped, avoid_player_vehicle, FALSE);
    PED::SET_PED_CONFIG_FLAG(entry.ped, never_leave_group, TRUE);
    entry.in_group = true;
    return true;
}

void ViceHookBackend::leave_escort(PedEntry& entry) {
    if (entry.original_flags) {
        const auto flags = *entry.original_flags;
        PED::SET_PED_CONFIG_FLAG(entry.ped, attack_friendly, flags.friendly_fire);
        PED::SET_PED_CONFIG_FLAG(entry.ped, avoid_player_vehicle, flags.avoid_vehicle);
        PED::SET_PED_CONFIG_FLAG(entry.ped, never_leave_group, flags.stay_in_group);
        entry.original_flags.reset();
    }
    if (entry.in_group) PED::REMOVE_PED_FROM_GROUP(entry.ped);
    entry.in_group = false;
}

bool ViceHookBackend::apply_role(EntityHandle id, const MemberRecord& member, const Player& player, bool follow) {
    if (!script_thread() || player.handle != current_player_ || entity_state(id) != EntityState::alive) return false;
    auto& entry = peds_.at(id);
    entry.guard = member.role == Role::guard;
    entry.threat = {};
    if (entry.guard) entry.post = position(entry.ped);
    ally(entry.ped);
    leave_escort(entry);
    TASK::CLEAR_PED_TASKS(entry.ped, FALSE, FALSE);
    if (member.role == Role::squad && follow) return follow_player(entry);
    if (member.role != Role::bench) TASK::TASK_STAND_STILL(entry.ped, -1);
    return true;
}

void ViceHookBackend::defend(PedEntry& guard, Position center, bool enabled) {
    if (!valid_site(center)) return;
    auto hostile = [&](Ped target) {
        if (target == guard.ped || target == player_ped_ || !exists(target) || !ENTITY::IS_ENTITY_A_PED(target) ||
            PED::IS_PED_A_PLAYER(target) || !PED::IS_PED_HUMAN(target) || dead(target) ||
            ENTITY::IS_ENTITY_A_MISSION_ENTITY(target)) return false;
        const auto target_position = position(target);
        return valid_position(target_position) && distance_squared(target_position, center) < 18 * 18 &&
               (PED::IS_PED_IN_COMBAT(target, guard.ped) || PED::IS_PED_IN_COMBAT(target, player_ped_));
    };
    if (guard.threat.valid()) {
        if (enabled && hostile(guard.threat)) return;
        TASK::CLEAR_PED_TASKS(guard.ped, FALSE, FALSE);
        guard.threat = {};
        if (guard.in_group) follow_player(guard);
        else TASK::TASK_STAND_STILL(guard.ped, -1);
    }
    if (!enabled) return;
    // Sample one direction per reconciliation tick to bound work at staffed sites.
    const auto target = nearest_ped(center, scan_offsets[guard.scan_direction++ % scan_offsets.size()]);
    if (!hostile(target)) return;
    TASK::TASK_COMBAT_PED(guard.ped, target, 0, 16, 0, 0);
    guard.threat = target;
}

void ViceHookBackend::board_vehicle() {
    const auto vehicle = PED::GET_VEHICLE_PED_IS_USING(player_ped_, FALSE);
    if (!exists(vehicle)) { last_vehicle_ = {}; return; }
    const auto now = std::chrono::steady_clock::now();
    if (vehicle == last_vehicle_ && now < next_boarding_) return;
    last_vehicle_ = vehicle;
    next_boarding_ = now + std::chrono::seconds(6);
    const int capacity = std::clamp(VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(vehicle), 0, 15);
    int seat = 0;
    for (const auto& [id, entry] : peds_) {
        if (!entry.owned || !entry.in_group || entry.threat.valid() || entity_state(id) != EntityState::alive ||
            exists(PED::GET_VEHICLE_PED_IS_USING(entry.ped, FALSE))) continue;
        while (seat < capacity && !VEHICLE::IS_VEHICLE_SEAT_FREE(vehicle, seat)) ++seat;
        if (seat >= capacity) return;
        TASK::TASK_ENTER_VEHICLE(entry.ped, vehicle, 5000, seat, 1.0f, 0);
        ++seat;
    }
}

void ViceHookBackend::maintain_roles(bool protect_player) {
    if (!script_thread() || !exists(player_ped_) || peds_.empty() || (phone_ && phone_->mission_active())) return;
    bool following = false;
    const auto center = position(player_ped_);
    for (auto& [id, entry] : peds_) {
        if (!entry.owned || (!entry.guard && !entry.in_group) || entity_state(id) != EntityState::alive) continue;
        if (entry.guard) {
            defend(entry, entry.post, true);
            continue;
        }
        following = true;
        if (!entry.threat.valid()) {
            const auto group = PED::GET_PED_GROUP_INDEX(player_ped_);
            if (!group.valid() || PED::GET_PED_GROUP_INDEX(entry.ped) != group) follow_player(entry);
        }
        const bool on_foot = !exists(PED::GET_VEHICLE_PED_IS_USING(entry.ped, FALSE));
        defend(entry, center, protect_player && on_foot);
    }
    if (following) board_vehicle();
}

bool ViceHookBackend::release(EntityHandle id) {
    if (!script_thread()) return false;
    const auto entry = peds_.find(id);
    if (entry == peds_.end()) return true;
    auto& ped = entry->second;
    if (exists(ped.ped)) {
        leave_escort(ped);
        verified::EntityBuffer buffer{ped.ped};
        if (ped.spawned) {
            PED::DELETE_PED(buffer.address());
            if (exists(ped.ped)) { warn_once("DELETE_PED left a plugin entity active; cleanup will retry"); return false; }
        } else if (ped.owned) {
            if (!dead(ped.ped)) {
                if (ped.original_group) PED::SET_PED_RELATIONSHIP_GROUP_HASH(ped.ped, ped.original_group);
                TASK::CLEAR_PED_TASKS(ped.ped, FALSE, FALSE);
            }
            ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(buffer.address());
            if (exists(ped.ped) && ENTITY::IS_ENTITY_A_MISSION_ENTITY(ped.ped)) {
                warn_once("SET_ENTITY_AS_NO_LONGER_NEEDED left the recruit marked; cleanup will retry");
                return false;
            }
            if (exists(ped.ped) && !dead(ped.ped)) {
                if (released_ambient_.size() == 256) released_ambient_.erase(released_ambient_.begin());
                released_ambient_.push_back(ped.ped);
            }
        }
    }
    peds_.erase(entry);
    return true;
}

std::optional<Seconds> ViceHookBackend::game_time() {
    if (!script_thread()) return std::nullopt;
    using namespace std::chrono;
    const int y = CLOCK::GET_CLOCK_YEAR(), m = CLOCK::GET_CLOCK_MONTH(), d = CLOCK::GET_CLOCK_DAY_OF_MONTH();
    const int h = CLOCK::GET_CLOCK_HOURS(), min = CLOCK::GET_CLOCK_MINUTES(), sec = CLOCK::GET_CLOCK_SECONDS();
    if (y < 1970 || y > 2499 || m < 0 || m > 11 || d < 1 || d > 31 || h < 0 || h > 23 || min < 0 || min > 59 || sec < 0 || sec > 59) return std::nullopt;
    const year_month_day date{year{y}, month{static_cast<unsigned>(m + 1)}, std::chrono::day{static_cast<unsigned>(d)}};
    if (!date.ok()) return std::nullopt;
    const auto time = sys_days(date) + hours(h) + minutes(min) + seconds(sec);
    return seconds(time.time_since_epoch()).count();
}

std::optional<Money> ViceHookBackend::player_cash() {
    if (!script_thread()) return std::nullopt;
    const auto balance = moneyGet(VH_MONEY_WALLET);
    if (balance >= 0) return balance;
    return std::nullopt;
}

bool ViceHookBackend::change_player_cash(Money delta) {
    const auto before = player_cash();
    if (!before || !delta || delta < -transfer_limit || delta > transfer_limit || *before > transfer_limit ||
        *before + delta < 0 || *before + delta > transfer_limit) return false;
    const auto accepted = moneyAdd(VH_MONEY_WALLET, delta);
    const auto after = player_cash();
    if (after && *after == *before + delta) return true;
    if (after && *after == *before) {
        if (!accepted) warn_once("moneyAdd declined a wallet transfer");
        return false;
    }
    if (after && *after <= transfer_limit) {
        static_cast<void>(moneyAdd(VH_MONEY_WALLET, *before - *after));
        if (player_cash() == before) return false;
    }
    warn("moneyAdd wallet readback could not confirm or reverse a transfer");
    throw CashUncertain("Wallet readback uncertain. Transfers suspended until the plugin is reloaded.");
}

bool ViceHookBackend::sync_marker(MapEntry& entry, const Marker& marker) {
    const bool label = (entry.previous.label == marker.label || textLabelSet(entry.label, marker.label.c_str())) && mapMarkerName(entry.id, entry.label);
    const bool colour = mapMarkerColour(entry.id, colour_for(marker.style)) != FALSE;
    const bool move = marker.entity || entry.previous.position == marker.position || mapMarkerMove(entry.id, vector(marker.position));
    if (label && colour && move) entry.previous = marker;
    return label && colour && move;
}

MarkerHandle ViceHookBackend::add_marker(const Marker& marker) {
    if (!script_thread() || (!marker.entity && !valid_position(marker.position))) return 0;
    const auto ped = peds_.find(marker.entity);
    const auto id = marker.entity ? (ped != peds_.end() ? mapMarkerAddForEntity(ped->second.ped, style_for(marker.style)) : 0)
                                  : mapMarkerAdd(vector(marker.position), style_for(marker.style));
    if (!id) { warn_once("mapMarkerAdd returned no marker"); return 0; }
    const auto handle = next_marker_++;
    const auto label = joaat(std::string(config::id) + "_marker_" + std::to_string(next_label_++));
    auto& entry = markers_.emplace(handle, MapEntry{id, label, Marker{marker.position, marker.entity, marker.style, {}}, {}}).first->second;
    if (!sync_marker(entry, marker)) {
        warn_once("Host declined a marker label or style. Retrying on the next sync.");
        entry.pending = marker;
    }
    return handle;
}

bool ViceHookBackend::update_marker(MarkerHandle id, const Marker& marker) {
    if (!script_thread()) return false;
    const auto found = markers_.find(id);
    if (found == markers_.end()) return false;
    found->second.pending.reset();
    return sync_marker(found->second, marker);
}

bool ViceHookBackend::remove_marker(MarkerHandle id) {
    if (!script_thread()) return false;
    const auto entry = markers_.find(id);
    if (entry == markers_.end()) return true;
    if (!mapMarkerRemove(entry->second.id)) return false;
    textLabelClear(entry->second.label);
    markers_.erase(entry);
    return true;
}

bool ViceHookBackend::waypoint(Position p) {
    if (!script_thread() || !valid_position(p) || !nativeExists(verified::set_waypoint)) return false;
    vh::invoke<void>(verified::set_waypoint, p.x, p.y, p.z, 0);
    return true;
}

void ViceHookBackend::notify(std::string_view message) {
    if (!script_thread()) return;
    const std::string text(message);
    logger_.write("INFO", text);
    if (!phone_ || !phone_->toast(text)) showNotification(text.c_str());
}

bool ViceHookBackend::cleanup() noexcept {
    try { for (auto it = markers_.begin(); it != markers_.end();) remove_marker((it++)->first); } catch (...) {}
    try { for (auto it = peds_.begin(); it != peds_.end();) release((it++)->first); } catch (...) {}
    if (script_thread() && peds_.empty()) {
        if (relationship_group_) {
            PED::REMOVE_RELATIONSHIP_GROUP(relationship_group_);
            relationship_group_ = 0;
        }
        for (auto group : escort_groups_) {
            if (!PED::DOES_GROUP_EXIST(group)) continue;
            int has_leader = -1, count = -1;
            PED::GET_GROUP_SIZE(group, reinterpret_cast<Any>(&has_leader), reinterpret_cast<Any>(&count));
            if (count == 0) PED::REMOVE_GROUP(group);
        }
        escort_groups_.clear();
    }
    return peds_.empty() && markers_.empty();
}

}
