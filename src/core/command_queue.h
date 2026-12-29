#pragma once

#include "core/types.h"

#include <mutex>
#include <vector>

namespace shellco {

enum class Action {
    recruit, toggle_follow, buy_nearby, buy, upgrade, racket, assign, rename, wage, dismiss,
    deposit, withdraw, waypoint, settings, save, capture, place, status, prepare_unload,
    buy_base_here, set_headquarters, recruit_bodyguard, call_bodyguard
};

struct Command {
    Action action{};
    MemberId member{};
    Role role{Role::bench};
    Money amount{};
    std::string property;
    std::string text;
    Settings settings;
};

class CommandQueue {
public:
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
