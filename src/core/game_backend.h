#pragma once

#include "core/types.h"

#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>

namespace shellco {

struct Player {
    EntityHandle handle{};
    Position position;
    bool indoors{};
    bool exploring{};
};

struct FocusTarget {
    EntityHandle handle{};
    MemberId member{};
};

// Only offer a proximity interaction in a narrow cone directly in front of the player.
inline bool in_conversation_range(Position from, float forward_x, float forward_y, Position to) {
    if (!valid_position(from) || !valid_position(to)) return false;
    const auto x = to.x - from.x, y = to.y - from.y;
    const auto dot = x * forward_x + y * forward_y;
    const auto length2 = forward_x * forward_x + forward_y * forward_y;
    return distance_squared(from, to) <= 2.5 * 2.5 && std::abs(to.z - from.z) <= 1.f &&
        dot > 0 && dot * dot >= 0.90f * length2 * (x * x + y * y);
}

struct PedestrianSample {
    std::pair<std::uint64_t, std::uint64_t> identity;
    Position position;
    int interior{};
};

struct PedCandidate {
    EntityHandle handle{};
    std::uint64_t model{};
    bool alive{}, human{}, player{}, story{};
    int max_hp{}, armor{};
    std::uint32_t equipped_weapon{};
    std::vector<OutfitKey> outfit;
};

enum class EntityState { missing, alive, dead };
enum class MarkerStyle { for_sale, hideout, warehouse, front_business, garage, club, alert, squad, headquarters };

struct Marker {
    Position position;
    EntityHandle entity{};
    MarkerStyle style{MarkerStyle::for_sale};
    std::string label;
    bool operator==(const Marker&) const = default;
};

class CashUncertain : public std::runtime_error { using std::runtime_error::runtime_error; };

class IGameBackend {
public:
    virtual std::map<std::string, Position> nearby_interiors() const { return {}; }
    virtual std::span<const Position> known_entrances() const { return {}; }
    virtual std::vector<PedestrianSample> pedestrians() const { return {}; }
    virtual ~IGameBackend() = default;
    virtual std::optional<Player> player() = 0;
    virtual EntityHandle interaction_target() = 0;
    virtual std::optional<PedCandidate> recruit_target(const Player&, std::span<const EntityHandle>, EntityHandle focus = 0) = 0;
    virtual EntityState entity_state(EntityHandle) = 0;
    virtual bool near_player(EntityHandle, const Player&, float radius) = 0;
    virtual bool adopt(EntityHandle) = 0;
    virtual EntityHandle spawn(const MemberRecord&, Position) = 0;
    virtual std::uint32_t player_weapon() = 0;
    virtual std::uint64_t player_car() = 0;
    virtual void set_equipment(EntityHandle, const MemberRecord&) = 0;
    virtual bool apply_role(EntityHandle, const MemberRecord&, const Player&, bool follow) = 0;
    virtual void maintain_roles(bool protect_player) = 0;
    virtual bool release(EntityHandle) = 0;
    virtual std::optional<Seconds> game_time() = 0;
    virtual std::optional<Money> player_cash() = 0;
    // A false result means the backend declined the transfer without applying it.
    virtual bool change_player_cash(Money) = 0;
    virtual MarkerHandle add_marker(const Marker&) = 0;
    virtual bool update_marker(MarkerHandle, const Marker&) = 0;
    virtual bool remove_marker(MarkerHandle) = 0;
    virtual bool waypoint(Position) = 0;
    virtual void notify(std::string_view) = 0;
    virtual void warn(std::string_view) = 0;
};

}
