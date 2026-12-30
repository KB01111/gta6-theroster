#pragma once

#include "core/game_backend.h"

#include <chrono>
#include <filesystem>
#include <stdexcept>

namespace shellco::test {

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (false)

struct MockGameBackend final : IGameBackend {
    std::map<std::string, Position> routes;
    std::vector<PedestrianSample> walkers;
    std::vector<Position> doors;
    std::span<const Position> known_entrances() const override { return doors; }
    std::vector<PedestrianSample> pedestrians() const override { return walkers; }
    std::map<std::string, Position> nearby_interiors() const override { return routes; }
    std::map<EntityHandle, EntityState> entities;
    std::map<MarkerHandle, Marker> markers;
    std::optional<PedCandidate> target;
    std::optional<Player> current_player{Player{1, {1, 1, 1, 0}}};
    std::optional<Seconds> clock{10 * day};
    std::vector<std::string> notices;
    EntityHandle next{100};
    MarkerHandle marker_id{1};
    int spawns{}, releases{}, creates{}, updates{}, removes{};
    Money cash{2000};
    Money unsettled{};
    bool delayed{};
    bool decline{}, fail_marker_removal{}, wallet_offline{};
    bool protection{};
    std::optional<Position> destination;
    std::map<EntityHandle, MemberId> escorts;
    std::uint32_t selected_weapon{};
    std::uint64_t driven_model{};
    std::map<EntityHandle, CrewKit> equipment;
    int equipment_changes{};
    std::uint32_t player_weapon() override { return selected_weapon; }
    std::uint64_t player_car() override { return driven_model; }
    void set_equipment(EntityHandle id, const MemberRecord& member) override {
        CHECK(entity_state(id) == EntityState::alive);
        equipment[id] = member.kit;
        ++equipment_changes;
    }

    std::optional<Player> player() override { return current_player; }
    EntityHandle focus{};
    EntityHandle interaction_target() override { return focus; }
    std::optional<PedCandidate> recruit_target(const Player&, std::span<const EntityHandle>, EntityHandle = 0) override { return target; }
    EntityState entity_state(EntityHandle id) override {
        const auto it = entities.find(id);
        return it == entities.end() ? EntityState::missing : it->second;
    }
    bool nearby{true};
    bool near_player(EntityHandle id, const Player&, float) override {
        return nearby && entity_state(id) == EntityState::alive;
    }
    bool adopt(EntityHandle id) override { return entity_state(id) == EntityState::alive; }
    EntityHandle spawn(const MemberRecord&, Position coords) override {
        CHECK(valid_position(coords));
        ++spawns;
        entities.emplace(next, EntityState::alive);
        return next++;
    }
    bool apply_role(EntityHandle id, const MemberRecord& member, const Player&, bool follow) override {
        if (entity_state(id) != EntityState::alive) return false;
        if (member.role == Role::squad && follow) escorts[id] = member.id;
        else escorts.erase(id);
        return true;
    }
    void maintain_roles(bool enabled) override { protection = enabled; }
    bool release(EntityHandle id) override {
        ++releases;
        equipment.erase(id);
        escorts.erase(id);
        entities.erase(id);
        return true;
    }
    std::optional<Seconds> game_time() override { return clock; }
    std::optional<Money> player_cash() override { return wallet_offline ? std::nullopt : std::optional{cash}; }
    bool change_player_cash(Money delta) override {
        if (decline) return false;
        if (delayed) unsettled += delta;
        else cash += delta;
        return true;
    }
    MarkerHandle add_marker(const Marker& m) override { ++creates; markers.emplace(marker_id, m); return marker_id++; }
    bool update_marker(MarkerHandle id, const Marker& m) override { ++updates; markers.at(id) = m; return true; }
    bool remove_marker(MarkerHandle id) override { if (fail_marker_removal) return false; ++removes; return markers.erase(id) == 1; }
    bool waypoint(Position p) override { destination = p; return valid_position(p); }
    void notify(std::string_view text) override { notices.emplace_back(text); }
    void warn(std::string_view text) override { notices.emplace_back(text); }
};

struct TempDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("shell-co-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDirectory() { CHECK(std::filesystem::create_directory(path)); }
    ~TempDirectory() { std::error_code error; std::filesystem::remove_all(path, error); }
};

}
