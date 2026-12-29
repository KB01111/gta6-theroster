#pragma once

#include "core/phone_menu.h"
#include "host/fallback_menu.h"
#include "host/logger.h"

#include <vise/game_ui.hpp>

#include <chrono>

namespace shellco::host {

class NativePhone {
public:
    explicit NativePhone(Logger& logger) : logger_(logger) {}
    void frame(Company&, std::span<const KeyPress>);
    bool shutdown() noexcept;
    void release_overlay() noexcept { close(); }
    bool toast(const std::string&) const;
    bool mission_active() const;

private:
    PhoneMenu menu_;
    void connect();
    void mount();
    void poll_launch(Company&);
    void close() noexcept;
    void key(Company&, KeyPress);
    bool draw() const;

    Logger& logger_;
    vise_gameui_api_v1 api_{};
    std::uint32_t app_id_{};
    std::uint64_t icon_{};
    std::uint64_t generation_{};
    std::chrono::steady_clock::time_point retry_{};
    bool mounted_{};
    bool hook_tile_{};
    bool shown_{};
    bool logged_error_{};
    bool phone_open_{};
    bool fallback_open_{};
};

}
