#include "core/streamer.h"
#include "core/roster_engine.h"

#include <numbers>

namespace shellco {
namespace {

Position squad_position(Position player, int slot) {
    const auto angle = player.heading * std::numbers::pi_v<float> / 180.0f;
    const auto back = 3.0f + static_cast<float>(slot / 2) * 1.5f;
    const auto side = slot % 2 == 0 ? 1.7f : -1.7f;
    return {player.x + std::sin(angle) * back + std::cos(angle) * side,
            player.y - std::cos(angle) * back + std::sin(angle) * side, player.z, player.heading};
}

}

bool Streamer::attach(const MemberRecord& member, EntityHandle handle, const Player& player, bool follow, IGameBackend& game) {
    if (!handle || active_.contains(member.id) || !game.adopt(handle)) return false;
    auto& active = active_.emplace(member.id, Active{handle, member.role, member.assigned_property_id, player.handle, follow, false}).first->second;
    active.task_applied = game.apply_role(handle, member, player, follow);
    return true;
}

std::vector<EntityHandle> Streamer::handles() const {
    std::vector<EntityHandle> result;
    result.reserve(active_.size());
    for (const auto& [id, active] : active_) result.push_back(active.handle);
    return result;
}

EntityHandle Streamer::handle(MemberId id) const {
    const auto it = active_.find(id);
    return it != active_.end() ? it->second.handle : 0;
}

bool Streamer::detach(MemberId id, IGameBackend& game) {
    const auto it = active_.find(id);
    if (it == active_.end()) return true;
    if (!game.release(it->second.handle)) return false;
    active_.erase(it);
    return true;
}

bool Streamer::reconcile(CompanyState& state, const Catalog& catalog, const Player& player, Seconds now, IGameBackend& game) {
    bool changed = false;
    for (auto it = active_.begin(); it != active_.end();) {
        const auto id = (it++)->first;
        const auto member = state.members.find(id);
        if (member == state.members.end()) {
            detach(id, game);
            continue;
        }
        const auto entity = game.entity_state(handle(id));
        if (entity == EntityState::dead && member->second.status == Status::active) {
            mark_downed(state, member->second, now);
            game.notify(state.activity.back().message);
            changed = true;
        }
        if (entity != EntityState::alive) detach(id, game);
    }
    std::erase_if(retry_after_, [&](const auto& item) { return !state.members.contains(item.first); });
    int squad = 0;
    for (const auto& [id, member] : state.members) {
        auto current = active_.find(id);
        const bool active = member.status == Status::active;
        bool wanted = false;
        Position position;
        if (active && member.role == Role::squad && squad < state.settings.max_active_squad) {
            position = squad_position(player.position, squad++);
            wanted = true;
        }
        if (active && (member.role == Role::guard || member.role == Role::manager)) {
            const auto def = catalog.find(member.assigned_property_id);
            const auto property = state.properties.find(member.assigned_property_id);
            if (def != catalog.end() && property != state.properties.end() && property->second.owned &&
                def->second.coords_verified && valid_position(def->second.coords)) {
                position = def->second.coords;
                const bool at_property = current != active_.end() && current->second.property == member.assigned_property_id;
                const auto radius = at_property ? state.settings.despawn_radius : state.settings.spawn_radius;
                const auto distance = distance_squared(player.position, position);
                wanted = at_property ? distance <= radius * radius : distance < radius * radius;
                // Offset distinct members without changing the property distance used for hysteresis.
                position.x += static_cast<float>(id % 4) * 1.5f;
                position.y += static_cast<float>((id / 4) % 4) * 1.5f;
            }
        }
        if (current != active_.end() && (!wanted || current->second.property != member.assigned_property_id)) {
            if (!detach(id, game)) continue;
            current = active_.end();
        }
        if (!wanted) continue;
        if (current == active_.end()) {
            if (auto retry = retry_after_.find(id); retry != retry_after_.end() && now < retry->second) continue;
            const auto handle = game.spawn(member, position);
            if (!handle) {
                retry_after_[id] = now + 5;
                continue;
            }
            retry_after_.erase(id);
            current = active_.emplace(id, Active{handle, member.role, member.assigned_property_id, player.handle,
                                                state.settings.squad_follow, false}).first;
        }
        auto& live = current->second;
        if (live.kit != member.kit) {
            game.set_equipment(live.handle, member);
            live.kit = member.kit;
        }
        const auto follow = state.settings.squad_follow;
        if (!live.task_applied || live.role != member.role || live.leader != player.handle ||
            (member.role == Role::squad && live.follow != follow)) {
            live.task_applied = game.apply_role(live.handle, member, player, follow);
            live.role = member.role;
            live.leader = player.handle;
            live.follow = follow;
        }
    }
    return changed;
}

bool Streamer::clear(IGameBackend& game) {
    for (auto it = active_.begin(); it != active_.end();) detach((it++)->first, game);
    retry_after_.clear();
    return active_.empty();
}

}
