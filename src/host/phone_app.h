#pragma once

#include "core/phone_menu.h"
#include "host/fallback_menu.h"
#include "host/logger.h"

#ifdef SHELLCO_VISE
#include <vise/game_ui.hpp>
#endif

#include <chrono>

namespace shellco::host {

class NativePhone {
public:
    NativePhone(Logger& logger, HMODULE module) : logger_(logger), module_(module) {}
    void frame(Company&, std::span<const KeyPress>);
    bool shutdown() noexcept;
    void release_overlay() noexcept { close(); }
    bool toast(const std::string&) const;
    bool mission_active() const;
    bool panel_open() const { return phone_open_ || fallback_open_; }

private:
    PhoneMenu menu_;
    void mount();
    void poll_launch(Company&);
    void close() noexcept;
    void key(Company&, KeyPress);
    bool draw();
    void draw_panel(float x, float y, float w, float h) const;

    Logger& logger_;
    HMODULE module_;
#ifdef SHELLCO_VISE
    void connect();
    vise_gameui_api_v1 api_{};
    std::uint32_t app_id_{};
    std::uint64_t icon_{};
    std::uint64_t generation_{};
    bool hook_tile_{};
#else
    int subscription_{};
    int title_layer_{};
    int panel_layer_{};
    int prompt_layer_{};
    bool prompt_gear_{};
    int owner_{};
    bool selected_{};
    bool displaying_{};
    bool redraw_{true};
    bool wait_for_release_{};
    bool wait_for_launch_release_{};
    bool focus_moved_{};
    std::shared_ptr<const Snapshot> last_drawn_;
    std::chrono::steady_clock::time_point last_visible_{};
#endif
    bool using_pad_{};
    std::chrono::steady_clock::time_point last_toggle_{};
    std::chrono::steady_clock::time_point retry_{};
    bool mounted_{};
    bool shown_{};
    bool logged_error_{};
    bool phone_open_{};
    bool fallback_open_{};
};

}
