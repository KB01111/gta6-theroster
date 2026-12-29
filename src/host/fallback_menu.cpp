#include "host/fallback_menu.h"

namespace shellco::host {

std::optional<Action> fallback_action(DWORD key) noexcept {
    switch (key) {
    case VK_F7: return Action::recruit;
    case VK_F8: return Action::toggle_follow;
    case VK_F9: return Action::buy_nearby;
    case VK_F10: return Action::capture;
    case VK_F11: return Action::prepare_unload;
    default: return std::nullopt;
    }
}

bool game_has_focus() noexcept {
    DWORD process = 0;
    if (const auto window = GetForegroundWindow()) GetWindowThreadProcessId(window, &process);
    return process == GetCurrentProcessId();
}

}
