#pragma once

#include "core/command_queue.h"

#include <Windows.h>
#include <optional>

namespace shellco::host {

struct KeyPress { DWORD key{}; bool shift{}; };

// F6 opens the shared panel. F7 through F10 are available with the panel closed.
constexpr DWORD panel_key = VK_F6;
std::optional<Action> fallback_action(DWORD key) noexcept;
bool game_has_focus() noexcept;

}
