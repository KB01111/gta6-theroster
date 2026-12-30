#include "core/blip_sync.h"

namespace shellco {
namespace {

MarkerStyle category_style(Category category) {
    switch (category) {
    case Category::hideout: return MarkerStyle::hideout;
    case Category::warehouse: return MarkerStyle::warehouse;
    case Category::front_business: return MarkerStyle::front_business;
    case Category::garage: return MarkerStyle::garage;
    case Category::club: return MarkerStyle::club;
    }
    return MarkerStyle::hideout;
}

bool needs_replacement(const Marker& current, const Marker& desired) {
    // The safehouse icon is part of the creation style. A colour change alone
    // cannot switch a waypoint pin to or from a safehouse.
    const auto safehouse = [](MarkerStyle style) {
        return style == MarkerStyle::hideout || style == MarkerStyle::headquarters;
    };
    return current.entity != desired.entity || safehouse(current.style) != safehouse(desired.style);
}

}

DesiredMarkers desired_markers(const CompanyState& state, const Catalog& catalog, const Streamer& streamer) {
    DesiredMarkers result;
    if (state.settings.entrance_blips) {
        for (const auto& [id, entrance] : state.sites)
            if (id.starts_with("entry-") && !catalog.contains(id))
                result.emplace("entrance/" + id, Marker{entrance, 0, MarkerStyle::hideout, entrance_name(id) + " | Entry observed"});
    }
    for (const auto& [id, def] : catalog) {
        if (!def.coords_verified || !valid_position(def.coords)) continue;
        auto property = state.properties.find(id);
        Marker marker{def.coords, 0, MarkerStyle::for_sale, {}};
        if (state.patrol.destination() == id) {
            marker.style = MarkerStyle::alert;
            marker.label = "Patrol | " + def.name;
        } else if (property == state.properties.end() || !property->second.owned) {
            if (id.starts_with("walkin-") ? !state.settings.entrance_blips : !state.settings.sale_blips) continue;
            marker.label = def.name + " | For sale " + dollars(def.purchase_price);
        } else {
            const auto& owned = property->second;
            marker.style = owned.unpaid_cycles
                ? MarkerStyle::alert : (def.blip_style == "hideout" ? MarkerStyle::hideout : category_style(def.category));
            marker.label = def.name + " | Level " + std::to_string(owned.level);
            if (state.headquarters == id) {
                marker.style = MarkerStyle::headquarters;
                marker.label = "HQ | " + marker.label;
            }
            if (owned.control) marker.label += " | Turf " + std::to_string(owned.control) + "/3";
            if (owned.unpaid_cycles) marker.label += " | Payroll overdue";
            else if (def.allows_manager && !owned.manager_member_id) marker.label += " | No manager";
            else if (!owned.assigned_guard_ids.empty()) marker.label += " | Guarded";
        }
        result.emplace("property/" + id, std::move(marker));
    }
    if (state.settings.squad_blips) {
        for (const auto& [id, member] : state.members) {
            if (const auto entity = streamer.handle(id); entity && member.role == Role::squad && member.status == Status::active) {
                result.emplace("member/" + std::to_string(id), Marker{{}, entity, MarkerStyle::squad, member.name});
            }
        }
    }
    return result;
}

void BlipSync::reconcile(const DesiredMarkers& desired, IGameBackend& game) {
    for (auto it = active_.begin(); it != active_.end();) {
        const auto target = desired.find(it->first);
        if ((target == desired.end() || needs_replacement(it->second.marker, target->second)) && game.remove_marker(it->second.handle)) {
            it = active_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [key, marker] : desired) {
        const auto it = active_.find(key);
        if (it == active_.end()) {
            if (const auto handle = game.add_marker(marker)) active_.emplace(key, Entry{handle, marker});
        } else if (it->second.marker != marker && !needs_replacement(it->second.marker, marker) && game.update_marker(it->second.handle, marker)) {
            it->second.marker = marker;
        }
    }
}

bool BlipSync::clear(IGameBackend& game) {
    reconcile({}, game);
    return active_.empty();
}

}
