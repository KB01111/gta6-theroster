#include "host/vicehook_backend.h"
#include "host/phone_app.h"
#include "host/verified_natives.h"
#include "core/outfit.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace shellco::host {
namespace {

constexpr std::uint32_t expected_game_version = 1794606036;
#ifdef SHELLCO_VISE
constexpr std::uint32_t expected_hook_version = 20u << 8;
#else
constexpr std::uint32_t expected_hook_version = 37u << 8;
#endif
// VISE 0.9.5 trainer ePedScriptConfigFlags, verified for 1.0.2.1.
constexpr int attack_friendly = 33;
constexpr int avoid_player_vehicle = 41;
constexpr int never_leave_group = 222;

Vector3 vector(Position p) { return {p.x, p.y, p.z, 0}; }

Position position(Entity e) {
    const auto coords = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    return {coords.x, coords.y, coords.z, ENTITY::GET_ENTITY_HEADING(e) * 180.f / std::numbers::pi_v<float>};
}

bool exists(Entity entity) { return entity.valid() && ENTITY::DOES_ENTITY_EXIST(entity); }

bool dead(Ped ped) { return ENTITY::IS_ENTITY_DEAD(ped) || PED::IS_PED_DEAD_OR_DYING(ped, TRUE); }

void vest_health(Ped ped, int& original, bool enable) {
    const int hp = ENTITY::GET_ENTITY_HEALTH(ped);
    if (enable) original = ENTITY::GET_ENTITY_MAX_HEALTH(ped, FALSE);
    if (hp <= 0 || original <= 0 || original > 100000) return;
    const int limit = original + (enable ? 100 : 0);
    ENTITY::SET_ENTITY_MAX_HEALTH(ped, limit);
    ENTITY::SET_ENTITY_HEALTH(ped, std::min(hp + (enable ? 100 : 0), limit), Entity{}, FALSE, FALSE);
}

bool road_node(Vector3 near_point, Vector3& point, float& angle) {
    // Both output arguments are script cells. Vector writes need 16-byte alignment.
    alignas(16) Vector3 node{};
    alignas(16) std::array<float, 4> heading{};
    if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(near_point, reinterpret_cast<Any>(&node),
        reinterpret_cast<Any>(heading.data()), 1, 3.f, FALSE) ||
        !valid_site({node.x, node.y, node.z, heading[0]})) return false;
    point = node;
    angle = heading[0];
    return true;
}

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

#ifndef SHELLCO_VISE
// An empty result means the pass is still running. Otherwise return the number missing.
std::optional<std::size_t> restore_piece(Ped ped, const std::vector<OutfitKey>& saved, std::size_t& next) {
    // Random spawns can wear more than the company save's 32 stored keys.
    std::array<VhWornPiece, 96> pieces{};
    const auto count = pedWorn(ped, pieces.data(), static_cast<int>(pieces.size()));
    std::array<std::uint32_t, 96> items{};
    const auto end = pieces.begin() + std::clamp(count, 0, static_cast<int>(pieces.size()));
    std::transform(pieces.begin(), end, items.begin(), [](auto piece) { return piece.item; });
    while (next < saved.size() && std::ranges::find(items, outfit_item(saved[next])) != items.end()) ++next;
    if (next == saved.size()) return missing_pieces(saved, items);

    // Equip can yield. Check the actual worn list on a later tick before caching.
    pedWornEquip(ped, saved[next++].data());
    return std::nullopt;
}
#endif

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

bool ViceHookBackend::script_thread() const noexcept {
#ifdef SHELLCO_VISE
    return std::this_thread::get_id() == thread_;
#else
    // Suspect can resume the same ViceHook script fiber on another worker.
    // Compare the fiber itself, not the OS thread that first entered it.
    return (IsThreadAFiber() && GetCurrentFiber() == fiber_) || std::this_thread::get_id() == reload_thread_;
#endif
}

void ViceHookBackend::warn_once(std::string_view message) {
    if (warnings_.emplace(message).second) warn(message);
}

void ViceHookBackend::clear_path() {
    if (path_ >= 0) PATHFIND::_NAVMESH_CLEAR_REQUESTED_PATH(path_);
    path_ = -1;
}

void ViceHookBackend::prune_looks(const CompanyState& state) {
#ifndef SHELLCO_VISE
    std::erase_if(looks_, [&](const auto& look) {
        if (state.members.contains(look.first)) return false;
        outfitRelease(look.second);
        return true;
    });
#else
    (void)state;
#endif
}

std::map<std::string, Position> ViceHookBackend::nearby_interiors() const {
    std::map<std::string, Position> result;
    for (const auto& [room, pin] : routes_)
        result.emplace("route-" + std::to_string(pin.number), pin.point);
    return result;
}

std::vector<PedestrianSample> ViceHookBackend::pedestrians() const {
    std::vector<PedestrianSample> result;
#ifndef SHELLCO_VISE
    if (!street_ || !script_thread()) return result;
    const auto origin = vector(*street_);
    std::array<Entity, 24> nearby{};
    const int count = worldGetNear(VH_WORLD_PEDS, &origin, 80.f, nearby.data(), static_cast<int>(nearby.size()));
    for (int i = 0; i < std::min(count, static_cast<int>(nearby.size())); ++i) {
        const auto ped = nearby[i];
        if (ped == player_ped_ || !exists(ped) || dead(ped) || !PED::IS_PED_HUMAN(ped) ||
            ENTITY::IS_ENTITY_A_MISSION_ENTITY(ped) || exists(PED::GET_VEHICLE_PED_IS_USING(ped, FALSE))) continue;
        const int room = INTERIOR::GET_INTERIOR_FROM_ENTITY(ped);
        if (room && !INTERIOR::IS_VALID_INTERIOR(room)) continue;
        result.push_back({{ped.a, ped.b}, position(ped), room});
    }
#endif
    return result;
}

void ViceHookBackend::scan_interiors(bool enabled) {
    if (!enabled || !street_ || !exists(player_ped_)) {
        clear_path();
        return;
    }
    // Sample loaded interiors in expanding squares. Never request streaming or move the player.
    static const auto offsets = [] {
        std::vector<Vector3> grid;
        for (int r = 0; r <= 24; ++r)
            for (int x = -r; x <= r; ++x)
                for (int y = -r; y <= r; ++y)
                    if (std::abs(x) == r || std::abs(y) == r)
                        for (float dz : {1.f, 4.f, -2.f}) grid.push_back({4.f*x, 4.f*y, dz, 0});
        return grid;
    }();
    const auto now = std::chrono::steady_clock::now();
    if (path_ >= 0) {
        if (PATHFIND::_NAVMESH_REQUESTED_PATH_WAYPOINTS_FOUND(path_)) {
            const int count = PATHFIND::_NAVMESH_REQUESTED_PATH_NUM_WAYPOINTS(path_);
            if (count > 0 && count <= 512) {
                const auto end = PATHFIND::_NAVMESH_REQUESTED_PATH_WAYPOINT_BY_INDEX(path_, count - 1);
                const Position point{end.x, end.y, end.z, 0};
                if (valid_site(point) && distance_squared(point, *street_) < 160*160 &&
                    INTERIOR::GET_INTERIOR_AT_COORDS(end) == path_room_ &&
                    INTERIOR::IS_VALID_INTERIOR(path_room_)) {
                    routes_.emplace(path_room_, RoutePin{point, ++route_number_});
                    logger_.write("INFO", "Walking route " + std::to_string(route_number_) +
                        " reached interior " + std::to_string(path_room_) + " in " + std::to_string(count) + " points");
                }
            }
            clear_path();
        } else if (++path_frames_ >= 30) clear_path();
        return;
    }
    if (!valid_site(scan_origin_) || distance_squared(scan_origin_, *street_) > 36*36 ||
        (sample_ == offsets.size() && now >= rescan_)) {
        scan_origin_ = *street_;
        sample_ = 0;
        route_attempts_.clear();
        std::erase_if(routes_, [&](const auto& pair) {
            return distance_squared(pair.second.point, scan_origin_) > 145*145 ||
                INTERIOR::GET_INTERIOR_AT_COORDS(vector(pair.second.point)) != pair.first;
        });
    }
    if (sample_ == offsets.size() || routes_.size() >= 16) return;
    if (route_cooldown_) --route_cooldown_;
    for (int i = 0; i < 12 && sample_ < offsets.size(); ++i) {
        const auto offset = offsets[sample_++];
        const Vector3 point{scan_origin_.x + offset.x, scan_origin_.y + offset.y, scan_origin_.z + offset.z, 0};
        const int room = INTERIOR::GET_INTERIOR_AT_COORDS(point);
        if (!room || routes_.contains(room) || !INTERIOR::IS_VALID_INTERIOR(room)) continue;
        auto& attempts = route_attempts_[room];
        if (attempts >= 3) continue;
        // The game can decline a second query immediately after a successful one.
        // Revisit this sample after a short gap instead of losing the entire room.
        if (route_cooldown_) {
            --sample_;
            break;
        }
        ++attempts;
        route_cooldown_ = 12;
        path_room_ = room;
        path_frames_ = 0;
        path_ = PATHFIND::NAVMESH_REQUEST_PATH(player_ped_, vector(*street_), point, 0);
        break;
    }
    if (sample_ == offsets.size()) rescan_ = now + std::chrono::seconds(30);
}

std::optional<Player> ViceHookBackend::player() {
    street_.reset();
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
    const auto room = INTERIOR::GET_INTERIOR_FROM_ENTITY(ped);
    const bool exploring = !exists(PED::GET_VEHICLE_PED_IS_USING(ped, FALSE)) && (!phone_ || !phone_->mission_active());
    if (exploring && !room && valid_site(coords)) street_ = coords;
    return Player{current_player_, coords, exploring && room && INTERIOR::IS_VALID_INTERIOR(room), exploring};
}

EntityHandle ViceHookBackend::interaction_target() {
    if (!script_thread() || !exists(player_ped_) || PLAYER::PLAYER_PED_ID() != player_ped_ ||
        (phone_ && phone_->mission_active())) return 0;
    verified::EntityBuffer target{};
    const auto index = PLAYER::GET_PLAYER_INDEX();
    const bool targeted = PLAYER::GET_PLAYER_INTERACTION_TARGET_ENTITY(index, target.address(), FALSE, FALSE) ||
        PLAYER::GET_PLAYER_TARGET_ENTITY(index, target.address());
    Entity ped = targeted ? target.entity : Entity{};
#ifndef SHELLCO_VISE
    if (!targeted && !exists(PED::GET_VEHICLE_PED_IS_USING(player_ped_, FALSE))) {
        const auto origin = position(player_ped_);
        const auto center = vector(origin);
        const auto forward = ENTITY::GET_ENTITY_FORWARD_VECTOR(player_ped_);
        std::array<Entity, 12> nearby{};
        const auto count = worldGetNear(VH_WORLD_PEDS, &center, 2.5f, nearby.data(), static_cast<int>(nearby.size()));
        if (count >= static_cast<int>(nearby.size())) return 0;
        for (int i = 0; i < count; ++i) {
            const auto other = nearby[i];
            if (other == player_ped_ || !exists(other) ||
                !in_conversation_range(origin, forward.x, forward.y, position(other)) ||
                !PED::IS_PED_HUMAN(other) || dead(other) || exists(PED::GET_VEHICLE_PED_IS_USING(other, FALSE)) ||
                !ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(player_ped_, other, TRUE, FALSE)) continue;
            if (ped.valid()) return 0; // Wait for explicit focus in a crowd.
            ped = other;
        }
    }
#endif
    if (!exists(ped) || ped == player_ped_ || !ENTITY::IS_ENTITY_A_PED(ped) || !PED::IS_PED_HUMAN(ped) ||
        PED::IS_PED_A_PLAYER(ped) || dead(ped) || distance_squared(position(ped), position(player_ped_)) > 25) return 0;
    for (const auto& [id, entry] : peds_) if (entry.owned && entry.ped == ped) return id;
    if (ENTITY::IS_ENTITY_A_MISSION_ENTITY(ped) || PED::IS_PED_IN_COMBAT(ped, player_ped_) ||
        std::ranges::find(released_ambient_, ped) != released_ambient_.end()) return 0;
    const auto model = vh::invoke<std::uint64_t>(verified::get_model, ped);
    if (!model) return 0;
    if (focused_ped_ != ped || focus_model_ != model) {
        focused_ped_ = ped;
        focus_model_ = model;
        focus_token_ = next_entity_++;
    }
    return focus_token_;
}

std::optional<PedCandidate> ViceHookBackend::recruit_target(const Player& player, std::span<const EntityHandle> known, EntityHandle focus) {
    if (!script_thread() || player.handle != current_player_) return std::nullopt;
    if (phone_ && phone_->mission_active()) {
        warn_once("Recruitment is unavailable during a story mission");
        return std::nullopt;
    }
    std::erase_if(peds_, [](const auto& pair) { return !pair.second.owned && !pair.second.spawned; });
    std::erase_if(released_ambient_, [](const auto ped) { return !exists(ped) || dead(ped); });
    auto candidate = [&](Entity ped) -> std::optional<PedCandidate> {
        if (ped == player_ped_ || !exists(ped) || !ENTITY::IS_ENTITY_A_PED(ped) || !PED::IS_PED_HUMAN(ped) ||
            PED::IS_PED_A_PLAYER(ped) || dead(ped) || ENTITY::IS_ENTITY_A_MISSION_ENTITY(ped) ||
            PED::IS_PED_IN_COMBAT(ped, player_ped_)) return std::nullopt;
        if (std::ranges::find(released_ambient_, ped) != released_ambient_.end() || std::ranges::any_of(known, [&](EntityHandle id) {
            const auto entry = peds_.find(id);
            return entry != peds_.end() && entry->second.ped == ped;
        })) return std::nullopt;
        const auto coords = position(ped);
        if (!valid_position(coords) || distance_squared(coords, player.position) > 18 * 18) return std::nullopt;
        const auto model = vh::invoke<std::uint64_t>(verified::get_model, ped);
        if (!model) return std::nullopt;
        const auto id = focus ? focus : next_entity_++;
        const auto hp = ENTITY::GET_ENTITY_MAX_HEALTH(ped, FALSE);
        const auto weapon = vh::invoke<std::uint32_t>(verified::get_selected_weapon, ped);
        peds_.emplace(id, PedEntry{ped});
        PedCandidate result{id, model, true, true, false, false, hp, 0, weapon == verified::unarmed_weapon ? 0u : weapon, {}};
#ifndef SHELLCO_VISE
        std::array<VhWornKey, outfit_limit> pieces{};
        const auto count = pedWornKeys(ped, pieces.data(), static_cast<int>(pieces.size()));
        for (int i = 0; i < std::min(count, static_cast<int>(pieces.size())); ++i) {
            const auto key = std::to_array(pieces[i].key);
            if (pieces[i].hasKey && valid_outfit_key(key)) result.outfit.push_back(key);
        }
#endif
        return result;
    };

    if (focus) {
        if (focus != focus_token_ || !exists(focused_ped_) || peds_.contains(focus) ||
            distance_squared(position(focused_ped_), player.position) > 25 ||
            vh::invoke<std::uint64_t>(verified::get_model, focused_ped_) != focus_model_) return std::nullopt;
        return candidate(focused_ped_);
    }
    verified::EntityBuffer target{};
    if (vh::invoke<BOOL>(verified::get_target, PLAYER::GET_PLAYER_INDEX(), target.address())) {
        if (auto result = candidate(target.entity)) return result;
    }
#ifndef SHELLCO_VISE
    const auto origin = vector(player.position);
    std::array<Entity, 32> nearby{};
    const auto count = worldGetNear(VH_WORLD_PEDS, &origin, 18.f, nearby.data(), static_cast<int>(nearby.size()));
#endif
    // Rank before capturing equipment and outfit data. The world query need not be sorted.
    std::vector<std::pair<double, Entity>> options;
    auto consider = [&](Entity ped) {
        if (!exists(ped) || std::ranges::any_of(options, [&](const auto& item) { return item.second == ped; })) return;
        const auto coords = position(ped);
        if (valid_position(coords)) options.emplace_back(distance_squared(coords, player.position), ped);
    };
#ifndef SHELLCO_VISE
    for (int i = 0; i < std::min(count, static_cast<int>(nearby.size())); ++i) consider(nearby[i]);
#endif
    for (const auto offset : scan_offsets) consider(nearest_ped(player.position, offset));
    std::ranges::stable_sort(options, {}, &std::pair<double, Entity>::first);
    for (const auto& option : options)
        if (auto result = candidate(option.second)) return result;
    return std::nullopt;
}

bool ViceHookBackend::near_player(EntityHandle id, const Player& player, float radius) {
    if (entity_state(id) != EntityState::alive || (phone_ && phone_->mission_active())) return false;
    const auto coords = position(peds_.at(id).ped);
    return valid_position(coords) && distance_squared(coords, player.position) <= radius * radius;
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
    const float radians = coords.heading * std::numbers::pi_v<float> / 180.f;
    if (!spawnPed(member.model, vector(coords), radians, &ped) || !exists(ped)) {
        warn_once("spawnPed failed; the streamer will retry eligible members");
        return 0;
    }
    const auto id = next_entity_++;
    const auto entry = peds_.emplace(id, PedEntry{ped, true}).first;
    if (!own(entry->second)) {
        release(id);
        return 0;
    }
#ifndef SHELLCO_VISE
    entry->second.original_outfit = member.outfit;
    entry->second.outfit_owner = member.id;
    if (const auto look = looks_.find(member.id); look != looks_.end())
        entry->second.saved_look = look->second;
#endif
    if (member.max_hp > 0) {
        ENTITY::SET_ENTITY_MAX_HEALTH(ped, member.max_hp);
        ENTITY::SET_ENTITY_HEALTH(ped, member.max_hp, Entity{}, FALSE, FALSE);
    }
    for (const auto weapon : member.weapon_loadout) {
        if (!weapon || giveWeapon(ped, weapon)) continue;
#ifdef SHELLCO_VISE
        if (nativeExists(verified::give_item) && vh::invoke<int>(verified::give_item, ped, weapon, 1, 0)) continue;
#else
        if (giveItem(ped, weapon, 1)) continue;
#endif
        warn_once("Host could not restore a saved weapon");
    }
    return id;
}

std::uint32_t ViceHookBackend::player_weapon() {
    if (!script_thread() || !exists(player_ped_)) return 0;
    const auto key = vh::invoke<std::uint32_t>(verified::get_selected_weapon, player_ped_);
    return key == verified::unarmed_weapon ? 0u : key;
}

std::uint64_t ViceHookBackend::player_car() {
    if (!script_thread() || !exists(player_ped_)) return 0;
    const auto car = PED::GET_VEHICLE_PED_IS_USING(player_ped_, FALSE);
    if (!exists(car) || VEHICLE::GET_PED_IN_VEHICLE_SEAT(car, -1) != player_ped_) return 0;
    const auto model = vh::invoke<std::uint64_t>(verified::get_model, car);
    return vh::invoke<BOOL>(verified::is_car, model) ? model : 0;
}

void ViceHookBackend::set_equipment(EntityHandle id, const MemberRecord& member) {
    if (entity_state(id) != EntityState::alive) return;
    auto& entry = peds_.at(id);
    entry.original_weapon = member.weapon_loadout.empty() ? verified::unarmed_weapon : member.weapon_loadout.front();
    if (entry.kit.weapon != member.kit.weapon) entry.pending_weapon = true;
    if (entry.kit.vest != member.kit.vest)
        vest_health(entry.ped, entry.base_health, member.kit.vest);
    if (entry.kit.car != member.kit.car) {
        entry.next_drive = {};
        entry.convoy_waiting = false;
        if (entry.in_group) PED::SET_PED_CONFIG_FLAG(entry.ped, avoid_player_vehicle, member.kit.car != 0);
    }
    entry.kit = member.kit;
}

void ViceHookBackend::equip(PedEntry& entry) {
    entry.pending_weapon = false;
    const auto key = entry.kit.weapon ? entry.kit.weapon : entry.original_weapon;
    if (key != verified::unarmed_weapon && !WEAPON::HAS_PED_GOT_WEAPON(entry.ped, key, 0, FALSE) &&
        !giveWeapon(entry.ped, key)) {
        notify("Crew weapon unavailable. Choose another weapon.");
        return;
    }
    if (!exists(entry.ped) || dead(entry.ped)) return;
    WEAPON::SET_CURRENT_PED_WEAPON(entry.ped, key, TRUE, 0, FALSE, FALSE, 0);
#ifndef SHELLCO_VISE
    if (entry.kit.weapon) {
        std::array<VhAmmo, 16> ammo{};
        const auto count = pedAmmo(entry.ped, ammo.data(), static_cast<int>(ammo.size()));
        for (int i = 0; i < std::min(count, static_cast<int>(ammo.size())); ++i) {
            const auto& item = ammo[i];
            if (item.weapon == key && item.magazineSize > 0 && item.total < 90)
                pedAmmoSet(entry.ped, key, std::min(item.magazineSize, 90), 90);
        }
    }
#endif
    logger_.write("INFO", "Crew weapon requested " + std::to_string(key) + ", selected " +
                  std::to_string(vh::invoke<std::uint32_t>(verified::get_selected_weapon, entry.ped)));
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
    PED::SET_PED_CONFIG_FLAG(entry.ped, avoid_player_vehicle, entry.kit.car != 0);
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
    if (entry.car.valid()) release_car(entry);
#ifndef SHELLCO_VISE
    // Keep the original complete look across role changes and respawns in this session.
    // ViceHook outfit handles expire on unload and must never be serialized.
    if (!entry.spawned && !looks_.contains(member.id) && looks_.size() < roster_limit) {
        if (const auto look = outfitSave(entry.ped)) looks_.emplace(member.id, look);
    }
#endif
    entry.guard = member.role == Role::guard;
    entry.workplace = member.assigned_property_id;
    entry.threat = {};
    if (entry.guard) entry.post = position(entry.ped);
    ally(entry.ped);
    leave_escort(entry);
    TASK::CLEAR_PED_TASKS(entry.ped, FALSE, FALSE);
    if (member.role == Role::squad && follow) return follow_player(entry);
    if (member.role != Role::bench) TASK::TASK_STAND_STILL(entry.ped, -1);
    return true;
}

void ViceHookBackend::defend(PedEntry& guard, Position center, bool enabled, ThreatScans& scans) {
    if (!valid_site(center)) return;
    auto hostile = [&](Ped target) {
        if (target == guard.ped || target == player_ped_ || !exists(target) || !ENTITY::IS_ENTITY_A_PED(target) ||
            PED::IS_PED_A_PLAYER(target) || !PED::IS_PED_HUMAN(target) || dead(target) ||
            ENTITY::IS_ENTITY_A_MISSION_ENTITY(target)) return false;
        const auto target_position = position(target);
        if (!valid_position(target_position) || distance_squared(target_position, center) >= 18 * 18) return false;
        if (PED::IS_PED_IN_COMBAT(target, guard.ped) || PED::IS_PED_IN_COMBAT(target, player_ped_)) return true;
        // Protect coworkers at this post or fellow escorts, including an unarmed manager.
        for (const auto& [id, ally] : peds_) {
            if (!ally.owned || ally.ped == guard.ped || ally.ped == target) continue;
            if (guard.guard ? ally.workplace != guard.workplace : !ally.in_group) continue;
            if (entity_state(id) == EntityState::alive && PED::IS_PED_IN_COMBAT(target, ally.ped)) return true;
        }
        return false;
    };
    if (guard.threat.valid()) {
        if (enabled && hostile(guard.threat)) return;
        TASK::CLEAR_PED_TASKS(guard.ped, FALSE, FALSE);
        guard.threat = {};
        if (guard.in_group) follow_player(guard);
        else if (distance_squared(position(guard.ped), guard.post) > 4)
            TASK::TASK_GO_TO_COORD_ANY_MEANS(guard.ped, vector(guard.post), 1.5f, Entity{}, FALSE, 0, 0.f);
        else TASK::TASK_STAND_STILL(guard.ped, -1);
    }
    if (!enabled) return;
    Ped target{};
#ifndef SHELLCO_VISE
    // Share a nearest-first scan across escorts or coworkers during this tick.
    // Allow for the spread of guard posts, then enforce each guard's own 18 m radius.
    auto [scan, first] = scans.try_emplace(guard.guard ? guard.workplace : std::string{});
    if (first) {
        const auto origin = vector(center);
        std::array<Ped, 48> nearby{};
        const int count = worldGetNear(VH_WORLD_PEDS, &origin, guard.guard ? 25.f : 18.f,
                                       nearby.data(), static_cast<int>(nearby.size()));
        scan->second.assign(nearby.begin(), nearby.begin() + std::clamp(count, 0, static_cast<int>(nearby.size())));
    }
    for (auto candidate : scan->second) {
        if (!hostile(candidate)) continue;
        target = candidate;
        break;
    }
#else
    (void)scans;
#endif
    if (!target.valid()) {
        // VISE and pedestrians not exposed by the streamed handle list.
        target = nearest_ped(center, scan_offsets[guard.scan_direction++ % scan_offsets.size()]);
        if (!hostile(target)) return;
    }
    // NPCs can holster an issued weapon while following. Draw it once on engagement.
    const auto weapon = guard.kit.weapon;
    if (weapon && !guard.pending_weapon && WEAPON::HAS_PED_GOT_WEAPON(guard.ped, weapon, 0, FALSE))
        WEAPON::SET_CURRENT_PED_WEAPON(guard.ped, weapon, TRUE, 0, FALSE, FALSE, 0);
    TASK::TASK_COMBAT_PED(guard.ped, target, 0, 16, 0, 0);
    guard.threat = target;
}

void ViceHookBackend::release_car(PedEntry& entry) {
    // Only cars created by this plugin enter this field. Never delete an occupied car.
    const auto car = entry.car;
    entry.car = entry.target = {};
    entry.spawned_model = 0;
    if (!exists(car)) return;
    const auto driver = VEHICLE::GET_PED_IN_VEHICLE_SEAT(car, -1);
    if (driver == entry.ped && exists(driver) && !dead(driver))
        TASK::TASK_LEAVE_VEHICLE(driver, car, 0, Entity{}, 0, 0);
    verified::EntityBuffer buffer{car};
    if (!exists(driver) && VEHICLE::GET_VEHICLE_NUMBER_OF_PASSENGERS(car) == 0 &&
        (!exists(player_ped_) || PED::GET_VEHICLE_PED_IS_USING(player_ped_, FALSE) != car))
        VEHICLE::DELETE_VEHICLE(buffer.address());
    if (exists(car)) {
        buffer.entity = car;
        ENTITY::SET_VEHICLE_AS_NO_LONGER_NEEDED(buffer.address());
    }
}

bool ViceHookBackend::convoy(PedEntry& entry, Vehicle lead, bool allow_spawn) {
    using namespace std::chrono;
    const auto now = steady_clock::now();
    const bool driving = exists(lead) && lead != entry.car && entry.kit.car && !entry.threat.valid();
    if (entry.car.valid() && (!driving || entry.spawned_model != entry.kit.car || !exists(entry.car) ||
        ENTITY::IS_ENTITY_DEAD(entry.car) || VEHICLE::GET_PED_IN_VEHICLE_SEAT(entry.car, -1) != entry.ped)) {
        release_car(entry);
        follow_player(entry);
        entry.next_drive = now + seconds(5);
        return false;
    }
    if (!driving) { entry.convoy_waiting = false; return false; }
    if (!entry.car.valid()) {
        if (!allow_spawn || now < entry.next_drive || ENTITY::GET_ENTITY_SPEED(lead) > 1.5f ||
            ENTITY::IS_ENTITY_IN_AIR(lead) || !PED::IS_PED_SITTING_IN_VEHICLE(player_ped_, lead)) return false;
        entry.next_drive = now + seconds(5);
        const auto seat = PED::GET_VEHICLE_PED_IS_USING(entry.ped, FALSE);
        if (exists(seat)) {
            if (seat == lead) TASK::TASK_LEAVE_VEHICLE(entry.ped, lead, 0, Entity{}, 0, 0);
            return false;
        }
        // A road node can face either way on a two-way street. Stay in the
        // lead car's lane and use its orientation, not the nearest node's.
        const auto origin = ENTITY::GET_ENTITY_COORDS(lead, FALSE);
        const auto rear = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(lead, {0, -1, 0, 0});
        const float dx = rear.x - origin.x, dy = rear.y - origin.y;
        const float heading = ENTITY::GET_ENTITY_HEADING(lead);
        std::optional<Vector3> spot;
        for (const float offset : {-10.f, -17.f, -24.f, -31.f, -38.f}) {
            const auto near_point = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(lead, {0, offset, 0, 0});
            Vector3 at{};
            float node_heading{};
            if (!road_node(near_point, at, node_heading) || std::abs(at.z - near_point.z) > 4.f ||
                std::abs(std::cos(node_heading - heading)) < 0.7f ||
                std::hypot(at.x - near_point.x, at.y - near_point.y) > 10.f) continue;
            const float behind = (at.x - origin.x)*dx + (at.y - origin.y)*dy;
            const float lateral = (at.x - origin.x)*dy - (at.y - origin.y)*dx;
            if (behind < 7.f || std::abs(lateral) > 5.f) continue;
            at.x -= lateral*dy;
            at.y += lateral*dx;
#ifndef SHELLCO_VISE
            Entity nearby{};
            if (worldGetNear(VH_WORLD_VEHICLES, &at, 5.f, &nearby, 1) != 0 ||
                worldGetNear(VH_WORLD_PEDS, &at, 3.f, &nearby, 1) != 0) continue;
#else
            if (MISC::IS_POSITION_OCCUPIED(at, 4.f, FALSE, TRUE, TRUE, FALSE, FALSE, lead, FALSE)) continue;
#endif
            spot = at;
            break;
        }
        if (!spot) {
            if (!entry.convoy_waiting) notify("Escort needs space. Stop on a clear road.");
            entry.convoy_waiting = true;
            return false;
        }
        Vehicle car{};
        if (!spawnVehicle(entry.kit.car, *spot, heading, &car) || !exists(car)) {
            entry.next_drive = steady_clock::now() + seconds(30);
            if (!entry.convoy_waiting) notify("Escort car unavailable. Try another model.");
            entry.convoy_waiting = true;
            return false;
        }
        entry.car = car;
        entry.spawned_model = entry.kit.car;
        // The script fiber yielded during the spawn. Recheck both seats before moving anyone.
        if (!exists(entry.ped) || dead(entry.ped) || !exists(lead) ||
            PED::GET_VEHICLE_PED_IS_USING(player_ped_, FALSE) != lead ||
            !VEHICLE::IS_VEHICLE_SEAT_FREE(car, -1)) {
            release_car(entry);
            return false;
        }
        leave_escort(entry);
        TASK::CLEAR_PED_TASKS(entry.ped, FALSE, FALSE);
        PED::SET_PED_INTO_VEHICLE(entry.ped, car, -1);
        entry.convoy_waiting = false;
        logger_.write("INFO", "Dispatched crew car " + std::to_string(entry.spawned_model));
        return true;
    }
    if (entry.target != lead || (now >= entry.next_drive && ENTITY::GET_ENTITY_SPEED(entry.car) < 1.f &&
        distance_squared(position(lead), position(entry.car)) > 25 * 25)) {
        TASK::TASK_VEHICLE_FOLLOW(entry.ped, entry.car, lead, 26.f, 786603, 9, FALSE);
        if (entry.target != lead) logger_.write("INFO", "Crew driver seated and following");
        entry.target = lead;
        entry.next_drive = now + seconds(10);
    }
    return true;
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
        if (!entry.owned || !entry.in_group || entry.kit.car || entry.threat.valid() || entity_state(id) != EntityState::alive ||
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
    ThreatScans scans;
    const auto center = position(player_ped_);
    const auto lead = PED::GET_VEHICLE_PED_IS_USING(player_ped_, FALSE);
    bool can_stream = !phone_ || !phone_->panel_open();
    for (auto& [id, entry] : peds_) {
        if (!entry.owned || entity_state(id) != EntityState::alive) continue;
        if (can_stream && entry.pending_weapon) {
            equip(entry);
            can_stream = false;
            if (entity_state(id) != EntityState::alive) continue;
        }
        if (!entry.guard && !entry.in_group && !entry.car.valid()) continue;
        if (entry.guard) {
            defend(entry, entry.post, true, scans);
            continue;
        }
        const bool had_car = entry.car.valid();
        if ((had_car || entry.kit.car) && convoy(entry, lead, can_stream)) {
            if (!had_car) can_stream = false;
            continue;
        }
        following = true;
        if (!entry.threat.valid()) {
            const auto group = PED::GET_PED_GROUP_INDEX(player_ped_);
            if (!group.valid() || PED::GET_PED_GROUP_INDEX(entry.ped) != group) follow_player(entry);
        }
        const bool on_foot = !exists(PED::GET_VEHICLE_PED_IS_USING(entry.ped, FALSE));
        defend(entry, center, protect_player && on_foot, scans);
    }
    if (following) board_vehicle();
#ifndef SHELLCO_VISE
    // Streaming a piece can yield for several frames. Keep the menu drawing
    // and holding the pad every frame, then resume outfits after it closes.
    if (!can_stream) return;
    for (auto& [id, entry] : peds_) {
        if (!entry.owned || (!entry.saved_look && entry.original_outfit.empty()) || entity_state(id) != EntityState::alive) continue;
        if (entry.saved_look) {
            const auto look = entry.saved_look;
            entry.saved_look = 0;
            if (outfitApply(entry.ped, look)) entry.original_outfit.clear();
            else {
                looks_.erase(entry.outfit_owner);
                outfitRelease(look);
            }
            break;
        }
        if (entry.outfit_retry && std::chrono::steady_clock::now() < entry.retry_after) continue;
        const auto missing = restore_piece(entry.ped, entry.original_outfit, entry.next_piece);
        if (!missing) break;
        if (*missing && !entry.outfit_retry) {
            entry.outfit_retry = true;
            entry.retry_after = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            entry.next_piece = 0;
            std::ranges::reverse(entry.original_outfit);
            break;
        }
        if (*missing) {
            warn_once("Crew member " + std::to_string(entry.outfit_owner) + " missing " +
                std::to_string(*missing) + " of " + std::to_string(entry.original_outfit.size()) +
                " saved outfit pieces after retry. Outfit not cached.");
        } else if (!looks_.contains(entry.outfit_owner) && entity_state(id) == EntityState::alive) {
            if (const auto look = outfitSave(entry.ped)) looks_.emplace(entry.outfit_owner, look);
        }
        entry.original_outfit.clear();
        break;
    }
#endif
}

bool ViceHookBackend::release(EntityHandle id) {
    if (!script_thread()) return false;
    const auto entry = peds_.find(id);
    if (entry == peds_.end()) return true;
    auto& ped = entry->second;
    if (ped.car.valid()) release_car(ped);
    if (exists(ped.ped)) {
        leave_escort(ped);
        verified::EntityBuffer buffer{ped.ped};
        if (ped.spawned) {
            PED::DELETE_PED(buffer.address());
            if (exists(ped.ped)) { warn_once("DELETE_PED left a plugin entity active; cleanup will retry"); return false; }
        } else if (ped.owned) {
            if (!dead(ped.ped)) {
                if (ped.kit.vest) vest_health(ped.ped, ped.base_health, false);
                if (ped.kit.weapon) WEAPON::SET_CURRENT_PED_WEAPON(ped.ped, ped.original_weapon, TRUE, 0, FALSE, FALSE, 0);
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
        *before + delta < 0 || (delta > 0 && *before + delta > wallet_limit)) return false;
    // ViceHook submits a story transaction. Its receipt is authoritative,
    // while moneyGet can still return the old balance for several frames.
    return moneyAdd(VH_MONEY_WALLET, delta) != FALSE;
}

bool ViceHookBackend::sync_marker(MapEntry& entry, const Marker& marker) {
#ifndef SHELLCO_VISE
    // The Native hook can scale the stock sprites. Leave entity dots alone.
    if (!marker.entity && (entry.previous.label.empty() || entry.previous.style != marker.style)) {
        const float scale = marker.style == MarkerStyle::headquarters ? 1.35f :
            marker.style == MarkerStyle::for_sale ? 0.82f : 1.05f;
        if (!mapMarkerScale(entry.id, scale)) warn_once("Map marker sizing unavailable, keeping stock sizes");
    }
#endif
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
    if (!marker.entity) logger_.write("INFO", "Created map pin: " + marker.label);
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
    if (script_thread()) clear_path();
#ifndef SHELLCO_VISE
    if (script_thread()) {
        for (const auto& [id, look] : looks_) outfitRelease(look);
        looks_.clear();
    }
#endif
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
