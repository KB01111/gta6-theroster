#include "host/phone_app.h"

#include <main.h>

#include <algorithm>
#include <array>
#include <cstdio>

namespace shellco::host {
namespace {

using GetGameUi = int (VISE_CALL*)(void*, std::uint32_t);
constexpr auto text_color = 0xEEF4F2FFu;
constexpr auto secondary = 0xA9BEBAFFu;
constexpr auto accent = 0x8DE4BCFFu;

// ViceHook accepts a plugin-defined, nonzero tile ID. Keep it stable across reloads.
constexpr std::uint32_t tile_id = [] {
    std::uint32_t value = 2166136261u;
    for (const auto c : std::string_view(config::id)) value = (value ^ static_cast<unsigned char>(c)) * 16777619u;
    return value;
}();
static_assert(tile_id != 0);

void fit_text(std::string text, float x, float y, float size, float width, std::uint32_t color) {
    if (getTextWidth(text.c_str(), size) > width) {
        while (!text.empty()) {
            auto end = text.size() - 1;
            while (end && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
            text.resize(end);
            if (getTextWidth((text + "...").c_str(), size) <= width) break;
        }
        text += "...";
    }
    drawText(text.c_str(), x, y, size, color, 0);
}

}

void NativePhone::connect() {
    const auto core = GetModuleHandleW(L"vise_core.dll");
    if (!core) return;
    const auto proc = GetProcAddress(core, "vise_core_get_gameui_api");
    if (!proc) return;
    const auto get_api = reinterpret_cast<GetGameUi>(reinterpret_cast<void*>(proc));
    auto api = vise_gameui_api_v1{};
    if (get_api(&api, sizeof(api)) && api.version == VISE_GAMEUI_API_VERSION && api.size >= sizeof(api) && api.ctx) api_ = api;
}

void NativePhone::mount() {
    const auto now = std::chrono::steady_clock::now();
    if (mounted_ || now < retry_) return;
    retry_ = now + std::chrono::seconds(3);
    if (!api_.ctx) connect();
    if (!api_.ctx || !api_.picture_load || !api_.picture_release || !api_.phone_app_add || !api_.phone_app_remove ||
        !api_.phone_app_poll || !api_.phone_screen_state || !api_.phone_screen_rect || !api_.phone_overlay_set) {
        if (!logged_error_) logger_.write("WARN", "VISE phone API unavailable; F6–F10 fallback is active");
        logged_error_ = true;
        return;
    }
    if (!icon_) {
        const auto path = std::string(config::id) + "/icon.png";
        std::uint64_t icon{};
        const auto result = api_.picture_load(api_.ctx, path.c_str(), config::id, &icon);
        if (result != VISE_OK || !icon) {
            if (!logged_error_) logger_.write("WARN", "Phone picture could not load (VISE status " + std::to_string(result) + "): " + path);
            logged_error_ = true;
            return;
        }
        icon_ = icon;
    }
    // VISE 0.9.5 keys phoneAppAdd registrations by this exact name. Upserting
    // the same name supplies a display label and yields its launch-poll token.
    if (!hook_tile_) hook_tile_ = phoneAppAdd(tile_id, icon_) != FALSE;
    char name[32]{};
    std::snprintf(name, sizeof(name), "vh_app_%08X", static_cast<unsigned>(tile_id));
    const auto result = api_.phone_app_add(api_.ctx, hook_tile_ ? name : config::id, config::name, icon_, &app_id_);
    if ((result == VISE_OK || result == VISE_ERR_UNAVAILABLE) && app_id_) {
        logger_.write("INFO", hook_tile_ ? "Registered ViceHook phone tile with VISE launch events" :
                                          "Registered phone tile through the VISE fallback");
        mounted_ = true;
    } else if (!logged_error_) {
        logger_.write("WARN", "Phone tile registration pending or declined (VISE status " + std::to_string(result) + "); F6–F10 fallback is active");
        logged_error_ = true;
    }
}

void NativePhone::poll_launch(Company& company) {
    if (!mounted_) return;
    vise_gameui_phone_state_v1 state{};
    state.size = sizeof(state);
    if (api_.phone_screen_state(api_.ctx, &state) != VISE_OK || !state.home_active) {
        if (phone_open_) close();
        return;
    }
    if (phone_open_ && (state.home_clear_generation != generation_ || state.overlay_token != app_id_)) close();
    if (hook_tile_ && !shown_ && phoneAppShown(tile_id) > 0) {
        shown_ = true;
        logger_.write("INFO", "ViceHook reported the company tile on the phone home screen");
    }
    std::uint32_t launch = 0;
    const auto result = api_.phone_app_poll(api_.ctx, app_id_, &launch);
    if (result == VISE_ERR_NOT_FOUND) {
        close();
        mounted_ = false;
        shown_ = false;
        if (hook_tile_ && phoneAppRemove(tile_id)) hook_tile_ = false;
        app_id_ = 0;
        return;
    }
    if (result != VISE_OK && !logged_error_) {
        logger_.write("WARN", "Phone launch polling unavailable. F6 opens the company panel.");
        logged_error_ = true;
    }
    if (result == VISE_OK && launch == app_id_ && !phone_open_) {
        if (api_.phone_overlay_set(api_.ctx, app_id_, 1, config::name) == VISE_OK) {
            fallback_open_ = false;
            phone_open_ = true;
            generation_ = state.home_clear_generation;
            menu_.open(company);
            logger_.write("INFO", "Company app opened from the phone");
        } else {
            api_.phone_overlay_set(api_.ctx, app_id_, 0, nullptr);
            logger_.write("WARN", "VISE phone overlay is busy or unavailable");
        }
    }
}

bool NativePhone::toast(const std::string& text) const {
    if (!api_.notice_show || text.empty()) return false;
    std::uint32_t id{};
    return api_.notice_show(api_.ctx, VISE_GAMEUI_NOTICE_TOAST, config::name, text.c_str(), 0, 3.5f, nullptr, 0, &id) == VISE_OK;
}

bool NativePhone::mission_active() const {
    std::int32_t active{};
    return api_.mission_flag_get && api_.mission_flag_get(api_.ctx, &active) == VISE_OK && active != 0;
}

void NativePhone::close() noexcept {
    if (phone_open_) api_.phone_overlay_set(api_.ctx, app_id_, 0, nullptr);
    phone_open_ = fallback_open_ = false;
}

bool NativePhone::shutdown() noexcept {
    close();
    mounted_ = false;
    if (hook_tile_) {
        if (!phoneAppRemove(tile_id)) return false;
        hook_tile_ = false;
        app_id_ = 0;
    } else if (app_id_ && api_.phone_app_remove) {
        const auto status = api_.phone_app_remove(api_.ctx, app_id_);
        if (status != VISE_OK && status != VISE_ERR_NOT_FOUND) return false;
        app_id_ = 0;
    }
    if (icon_ && api_.picture_release) {
        const auto status = api_.picture_release(api_.ctx, icon_);
        if (status != VISE_OK && status != VISE_ERR_NOT_FOUND) return false;
        icon_ = 0;
    }
    return true;
}

void NativePhone::key(Company& company, KeyPress press) {
    if (press.key == panel_key) {
        if (phone_open_ || fallback_open_) close();
        else {
            fallback_open_ = true;
            menu_.open(company);
        }
        return;
    }
    if ((!phone_open_ && !fallback_open_) || (press.key == VK_F11 && !menu_.editing())) {
        if (const auto action = fallback_action(press.key)) {
            Command cmd;
            cmd.action = *action;
            if (!company.commands().push(std::move(cmd))) logger_.write("WARN", "Company command queue full");
        }
        return;
    }
    using Button = PhoneMenu::Button;
    auto button = Button::character;
    char character{};
    switch (press.key) {
    case VK_UP: button = Button::up; break;
    case VK_DOWN: button = Button::down; break;
    case VK_LEFT: button = Button::left; break;
    case VK_TAB:
    case VK_RIGHT: button = Button::right; break;
    case VK_RETURN: button = Button::select; break;
    case VK_ESCAPE: button = Button::back; break;
    case VK_BACK: button = Button::erase; break;
    case VK_SPACE: character = ' '; break;
    case VK_OEM_MINUS: character = '-'; break;
    default:
        if (press.key >= '0' && press.key <= '9') character = static_cast<char>(press.key);
        else if (press.key >= VK_NUMPAD0 && press.key <= VK_NUMPAD9) character = static_cast<char>('0' + press.key - VK_NUMPAD0);
        else if (press.key >= 'A' && press.key <= 'Z') character = static_cast<char>(press.key + (press.shift ? 0 : 'a' - 'A'));
        else return;
    }
    if (!menu_.input(button, character)) close();
}

bool NativePhone::draw() const {
    float x = 0.66f, y = 0.18f, w = 0.27f, h = 0.64f;
    if (phone_open_ && api_.phone_screen_rect(api_.ctx, &x, &y, &w, &h) != VISE_OK) return false;
    if (!(x >= 0 && y >= 0 && w >= 0.08f && h >= 0.18f && x+w <= 1.01f && y+h <= 1.01f)) return false;
    const auto left = x + w * 0.055f;
    const auto width = w * 0.89f;
    drawRect(x, y, w, h, 0x0C161AFF);
    drawRect(x, y, w, h * 0.104f, 0x15312FFF);
    fit_text(config::name, left, y + h * 0.022f, h * 0.062f, width, text_color);
    constexpr std::array tabs{"HQ", "Crew", "Sites", "Setup"};
    const float tab_width = width / static_cast<float>(tabs.size());
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const auto tx = left + tab_width * static_cast<float>(i);
        const bool current = i == static_cast<std::size_t>(menu_.view());
        fit_text(tabs[i], tx, y + h * 0.126f, h * 0.038f, tab_width, current ? accent : secondary);
        if (current) drawRect(tx, y + h * 0.174f, tab_width * 0.88f, h * 0.005f, accent);
    }
    if (menu_.editing()) {
        fit_text(menu_.prompt(), left, y + h * 0.28f, h * 0.047f, width, text_color);
        drawRect(left, y + h * 0.36f, width, h * 0.104f, 0x20433FFFu);
        fit_text(menu_.text() + "_", left + w * 0.024f, y + h * 0.382f, h * 0.055f, width * 0.94f, accent);
    } else {
        constexpr std::size_t visible = 6;
        const auto& rows = menu_.rows();
        const auto selection = menu_.selection();
        const auto start = selection < visible ? 0 : selection - visible + 1;
        for (auto index = start; index < rows.size() && index < start + visible; ++index) {
            const auto ry = y + h * (0.212f + 0.102f * static_cast<float>(index - start));
            const auto& row = rows[index];
            if (index == selection) {
                drawRect(left - 0.018f * w, ry - h * 0.009f, width + 0.036f * w, h * 0.095f, 0x21413FFFu);
                drawRect(left - 0.018f * w, ry - h * 0.009f, w * 0.009f, h * 0.095f, accent);
            }
            const auto content_x = left + w * 0.01f;
            const auto label_y = row.detail.empty() ? ry + h * 0.015f : ry;
            fit_text(row.label, content_x, label_y, h * 0.044f, width * 0.96f, text_color);
            if (!row.detail.empty()) fit_text(row.detail, content_x, ry + h * 0.043f, h * 0.034f, width * 0.96f, secondary);
            if (row.loyalty >= 0) {
                drawRect(left, ry + h * 0.081f, width, h * 0.005f, 0x35504EFFu);
                drawRect(left, ry + h * 0.081f, width * static_cast<float>(row.loyalty) / 100.0f,
                         h * 0.005f, row.loyalty < 40 ? 0xF9B974FFu : accent);
            }
        }
        if (rows.size() > visible) {
            const float step = h * 0.61f / static_cast<float>(rows.size());
            drawRect(x + w * 0.976f, y + h * 0.201f + step * static_cast<float>(start),
                     w * 0.006f, step * static_cast<float>(visible), secondary);
        }
    }
    fit_text(menu_.status(), left, y + h * 0.841f, h * 0.038f, width, accent);
    fit_text(menu_.editing() ? "Enter save / Esc cancel" : "Arrows / Enter / Esc", left,
             y + h * 0.921f, h * 0.036f, width, secondary);
    return true;
}

void NativePhone::frame(Company& company, std::span<const KeyPress> keys) {
    mount();
    const bool was_open = phone_open_;
    poll_launch(company);
    if (phone_open_ || fallback_open_) menu_.sync(company);
    if (game_has_focus()) {
        // The key used to launch a home tile belongs to the home screen.
        if (was_open == phone_open_) for (const auto press : keys) key(company, press);
        if (phone_open_ || fallback_open_) blockGameInput(VH_BLOCK_KEYBOARD);
    }
    if ((phone_open_ || fallback_open_) && !draw()) {
        close();
        fallback_open_ = true;
        logger_.write("WARN", "Invalid phone rectangle. Switched to the company panel.");
    }
}

}
