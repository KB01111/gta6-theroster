#pragma once

#include "core/game_backend.h"

namespace shellco {

class Streamer {
public:
    bool attach(const MemberRecord&, EntityHandle, const Player&, bool follow, IGameBackend&);
    [[nodiscard]] std::vector<EntityHandle> handles() const;
    [[nodiscard]] EntityHandle handle(MemberId) const;
    bool detach(MemberId, IGameBackend&);
    bool reconcile(CompanyState&, const Catalog&, const Player&, Seconds, IGameBackend&);
    bool clear(IGameBackend&);

private:
    struct Active {
        EntityHandle handle{};
        Role role{Role::bench};
        std::string property;
        EntityHandle leader{};
        bool follow{};
        bool task_applied{};
        CrewKit kit{};
    };
    std::map<MemberId, Active> active_;
    std::map<MemberId, Seconds> retry_after_;
};

}
