#pragma once

#include "core/types.h"

#include <mutex>
#include <vector>

namespace shellco {

enum class Action {
    name_gang, start_patrol, cancel_patrol, recruit, recruit_auto, toggle_auto, toggle_follow, buy_nearby, buy, upgrade, racket, assign, rename, wage, dismiss,
    deposit, withdraw, waypoint, settings, save, capture, place, status, prepare_unload,
    buy_base_here, set_headquarters, recruit_bodyguard, call_bodyguard,
    issue_pistol, copy_weapon, original_weapon, toggle_vest, assign_banshee, copy_car, ride_along,
    buy_room, work_shift, list_room, remove_listing, sell
};

struct Command {
    Action action{};
    MemberId member{};
    Role role{Role::bench};
    Money amount{};
    std::string property;
    std::string text;
    Settings settings;
    EntityHandle focus{};
};

class CommandQueue {
public:
    bool pending() {
        std::scoped_lock lock(mutex_);
        return !queue_.empty();
    }

    bool push(Command command) {
        std::scoped_lock lock(mutex_);
        if (queue_.size() == 256) return false;
        queue_.push_back(std::move(command));
        return true;
    }

    std::vector<Command> drain() {
        std::vector<Command> commands;
        std::scoped_lock lock(mutex_);
        commands.swap(queue_);
        return commands;
    }

private:
    std::mutex mutex_;
    std::vector<Command> queue_;
};

}
