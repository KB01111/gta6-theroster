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
    void scan_interiors(bool enabled);
    void prune_looks(const CompanyState&);
    std::map<std::string, Position> nearby_interiors() const override;
    std::vector<PedestrianSample> pedestrians() const override;
#ifndef SHELLCO_VISE
    std::span<const Position> known_entrances() const override {
        // Street side of a two-way pedestrian crossing on Suspect Native 3.2.0.
        static constexpr Position doors[] = {{-2812.59f, -6321.16f, 4.34f, 0}};
        return doors;
    }
    void enter_reload_handler() noexcept { reload_thread_ = std::this_thread::get_id(); }
#endif

    std::optional<Player> player() override;
    EntityHandle interaction_target() override;
    std::optional<PedCandidate> recruit_target(const Player&, std::span<const EntityHandle>, EntityHandle focus = 0) override;
    bool near_player(EntityHandle, const Player&, float radius) override;
    EntityState entity_state(EntityHandle) override;
    bool adopt(EntityHandle) override;
    EntityHandle spawn(const MemberRecord&, Position) override;
    std::uint32_t player_weapon() override;
    std::uint64_t player_car() override;
    void set_equipment(EntityHandle, const MemberRecord&) override;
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
        std::string workplace;
        Position post{};
        Ped threat{};
        std::size_t scan_direction{};
        std::optional<EscortFlags> original_flags;
        CrewKit kit{};
        std::uint32_t original_weapon{};
        int base_health{};
        bool pending_weapon{};
        Vehicle car{}, target{};
        std::uint64_t spawned_model{};
        std::chrono::steady_clock::time_point next_drive{};
        bool convoy_waiting{};
#ifndef SHELLCO_VISE
        std::vector<OutfitKey> original_outfit;
        std::size_t next_piece{};
        bool outfit_retry{};
        std::chrono::steady_clock::time_point retry_after{};
        std::uint32_t saved_look{};
        MemberId outfit_owner{};
#endif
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
    void equip(PedEntry&);
    bool convoy(PedEntry&, Vehicle lead, bool allow_spawn);
    void release_car(PedEntry&);
    void leave_escort(PedEntry&);
    using ThreatScans = std::map<std::string, std::vector<Ped>>;
    void defend(PedEntry&, Position center, bool enabled, ThreatScans&);
    void board_vehicle();
    bool sync_marker(MapEntry&, const Marker&);

    Logger& logger_;
    struct RoutePin { Position point; unsigned number; };
    std::map<int, RoutePin> routes_;
    std::map<int, unsigned> route_attempts_;
    unsigned route_cooldown_{};
    Position scan_origin_{};
    std::optional<Position> street_;
    std::size_t sample_{};
    unsigned route_number_{};
    int path_{-1}, path_room_{}, path_frames_{};
    std::chrono::steady_clock::time_point rescan_{};
    void clear_path();
    NativePhone* phone_{};
#ifdef SHELLCO_VISE
    const std::thread::id thread_{std::this_thread::get_id()};
#else
    void* const fiber_{GetCurrentFiber()};
    std::thread::id reload_thread_{};
#endif
    EntityHandle next_entity_{1};
    EntityHandle current_player_{};
    Entity player_ped_;
    Entity focused_ped_{};
    EntityHandle focus_token_{};
    std::uint64_t focus_model_{};
    Entity last_vehicle_{};
    std::chrono::steady_clock::time_point next_boarding_{};
    std::vector<Entity> escort_groups_;
    Hash relationship_group_{};
    std::map<EntityHandle, PedEntry> peds_;
#ifndef SHELLCO_VISE
    std::map<MemberId, std::uint32_t> looks_;
#endif
    std::vector<Ped> released_ambient_;
    std::map<MarkerHandle, MapEntry> markers_;
    std::set<std::string, std::less<>> warnings_;
    MarkerHandle next_marker_{1};
    std::uint32_t next_label_{1};
};

}
