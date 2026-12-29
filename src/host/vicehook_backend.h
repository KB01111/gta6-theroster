#pragma once

#include "core/game_backend.h"
#include "host/logger.h"

#include <main.h>

#include <chrono>
#include <set>
#include <thread>

namespace shellco::host {

class NativePhone;

class ViceHookBackend final : public IGameBackend {
public:
    explicit ViceHookBackend(Logger& logger) : logger_(logger) {}
    static bool supported_build();
    void phone(NativePhone* phone) { phone_ = phone; }
    bool cleanup() noexcept;

    std::optional<Player> player() override;
    std::optional<PedCandidate> recruit_target(const Player&, std::span<const EntityHandle>) override;
    EntityState entity_state(EntityHandle) override;
    bool adopt(EntityHandle) override;
    EntityHandle spawn(const MemberRecord&, Position) override;
    bool apply_role(EntityHandle, const MemberRecord&, const Player&, bool follow) override;
    void maintain_roles(bool protect_player) override;
    bool release(EntityHandle) override;
    std::optional<Seconds> game_time() override;
    std::optional<Money> player_cash() override;
    bool change_player_cash(Money) override;
    MarkerHandle add_marker(const Marker&) override;
    bool update_marker(MarkerHandle, const Marker&) override;
    bool remove_marker(MarkerHandle) override;
    bool waypoint(Position) override;
    void notify(std::string_view) override;
    void warn(std::string_view message) override { logger_.write("WARN", message); }

private:
    struct EscortFlags {
        BOOL friendly_fire{};
        BOOL avoid_vehicle{};
        BOOL stay_in_group{};
    };
    struct PedEntry {
        Ped ped;
        bool spawned{};
        bool owned{};
        bool in_group{};
        Hash original_group{};
        bool guard{};
        Position post{};
        Ped threat{};
        std::size_t scan_direction{};
        std::optional<EscortFlags> original_flags;
    };
    struct MapEntry {
        int id{};
        std::uint32_t label{};
        Marker previous;
        std::optional<Marker> pending;
    };

    bool script_thread() const noexcept;
    void warn_once(std::string_view);
    bool own(PedEntry&);
    Entity group_for(Entity);
    void ally(Ped);
    bool follow_player(PedEntry&);
    void leave_escort(PedEntry&);
    void defend(PedEntry&, Position center, bool enabled);
    void board_vehicle();
    bool sync_marker(MapEntry&, const Marker&);

    Logger& logger_;
    NativePhone* phone_{};
    const std::thread::id thread_{std::this_thread::get_id()};
    EntityHandle next_entity_{1};
    EntityHandle current_player_{};
    Entity player_ped_;
    Entity last_vehicle_{};
    std::chrono::steady_clock::time_point next_boarding_{};
    std::vector<Entity> escort_groups_;
    Hash relationship_group_{};
    std::map<EntityHandle, PedEntry> peds_;
    std::vector<Ped> released_ambient_;
    std::map<MarkerHandle, MapEntry> markers_;
    std::set<std::string, std::less<>> warnings_;
    MarkerHandle next_marker_{1};
    std::uint32_t next_label_{1};
};

}
