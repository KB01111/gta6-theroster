#include "host/phone_app.h"

#include <main.h>
#ifndef SHELLCO_VISE
#include <nlohmann/json.hpp>
#include <natives.h>
#include <Xinput.h>
#endif

#include <algorithm>
#include <array>
#include <cstdio>

namespace shellco::host {
namespace {

constexpr auto text_color = 0xF1F8F7FFu;
constexpr auto secondary = 0xABC3C9FFu;
constexpr auto accent = 0x79F0C7FFu;
constexpr auto gold = 0xFFD87DFFu;
constexpr auto ink = 0x0B1823FFu;
constexpr auto divider = 0x263D48FFu;

// ViceHook accepts a plugin-defined, nonzero tile ID. Keep it stable across reloads.
constexpr std::uint32_t tile_id = [] {
    std::uint32_t value = 2166136261u;
    for (const auto c : std::string_view(config::id)) value = (value ^ static_cast<unsigned char>(c)) * 16777619u;
    return value;
}();
static_assert(tile_id != 0);

#ifndef SHELLCO_VISE
constexpr Hash control(std::string_view name) {
    Hash hash{};
    for (unsigned char ch : name) {
        hash += ch;
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    return hash + (hash << 15);
}

bool menu_button_held() {
    constexpr std::array keys{VK_GAMEPAD_A, VK_GAMEPAD_B, VK_GAMEPAD_X, VK_GAMEPAD_Y,
        VK_GAMEPAD_DPAD_LEFT, VK_GAMEPAD_DPAD_RIGHT, VK_GAMEPAD_DPAD_UP, VK_GAMEPAD_DPAD_DOWN,
        VK_RETURN, VK_ESCAPE, VK_BACK, VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN};
    return std::ranges::any_of(keys, [](int key) { return keyIsDown(key) != FALSE; });
}

void block_navigation(HMODULE module) {
    // Suspect also reads controllers outside XInput. Suppress the game's
    // action bindings as well as asking ViceHook to hold the physical buttons.
    constexpr std::array actions{
        control("input_game_menu_up"), control("input_game_menu_down"),
        control("input_game_menu_left"), control("input_game_menu_right"),
        control("input_game_menu_up_alt"), control("input_game_menu_down_alt"),
        control("input_game_menu_left_alt"), control("input_game_menu_right_alt"),
        control("input_game_menu_accept"), control("input_game_menu_cancel"),
        control("input_game_menu_option"), control("input_game_menu_extra_option"),
        control("input_game_menu_stick_up"), control("input_game_menu_stick_down"),
        control("input_game_menu_stick_left"), control("input_game_menu_stick_right"),
        control("input_game_menu_left_axis_x"), control("input_game_menu_left_axis_y"),
        control("input_frontend_nav_up"), control("input_frontend_nav_down"),
        control("input_frontend_nav_left"), control("input_frontend_nav_right"),
        control("input_frontend_axis_x"), control("input_frontend_axis_y"),
        control("input_frontend_rdown"), control("input_frontend_rright"),
        control("input_frontend_rleft"), control("input_frontend_rup"),
        control("input_frontend_x"), control("input_frontend_y"),
        control("input_frontend_up"), control("input_frontend_down"),
        control("input_frontend_left"), control("input_frontend_right"),
        control("input_frontend_accept"), control("input_frontend_cancel"),
        control("input_cellphone_cancel"), control("input_phone")
    };
    for (int group = 0; group <= 2; ++group)
        for (auto action : actions) PAD::DISABLE_CONTROL_ACTION(group, action, TRUE);
    holdGamePad(module, config::name, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
        XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B |
        XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y | VH_PADMASK_LEFT_STICK);
}
#endif

void fit_text(std::string text, float x, float y, float size, float width, std::uint32_t color,
              int align = 0, int font = 0) {
    const auto measure = [&](const std::string& value) {
        return font ? getTextWidthFont(value.c_str(), size, font) : getTextWidth(value.c_str(), size);
    };
    const float natural = measure(text);
    if (natural > width) size *= std::max(0.85f, width / natural);
    if (measure(text) > width) {
        while (!text.empty()) {
            auto end = text.size() - 1;
            while (end && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
            text.resize(end);
            if (measure(text + "...") <= width) break;
        }
        text += "...";
    }
    if (font) drawTextFont(text.c_str(), x, y, size, color, align, font);
    else drawText(text.c_str(), x, y, size, color, align);
}

}

#ifdef SHELLCO_VISE
void NativePhone::connect() {
    using GetGameUi = int (VISE_CALL*)(void*, std::uint32_t);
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

#else
void NativePhone::mount() {
    const auto now = std::chrono::steady_clock::now();
    if (mounted_ || now < retry_) return;
    retry_ = now + std::chrono::seconds(3);
    if (!subscription_) {
        subscription_ = eventSubscribe(module_, "phone_select", [](const char*, const char* json, void* context) {
            if (!json) return;
            const auto event = nlohmann::json::parse(json, nullptr, false);
            if (event.is_object() && event.contains("home") && event.at("home") == true &&
                event.contains("focused") && event.at("focused") == tile_id)
                static_cast<NativePhone*>(context)->selected_ = true;
        }, this);
    }
    // ViceHook takes an in-game picture key, not a VISE picture handle.
    constexpr std::uint64_t generic_icon = 0x7F76BAFA77B67264ULL;
    mounted_ = subscription_ && phoneAppAdd(tile_id, generic_icon);
    if (mounted_) logger_.write("INFO", "Registered ViceHook phone tile and selection handler");
    else if (!logged_error_) {
        logger_.write("WARN", "ViceHook phone tile unavailable. F6 opens the company panel.");
        logged_error_ = true;
    }
}

void NativePhone::poll_launch(Company& company) {
    if (!mounted_) return;
    const auto focused = phoneFocusedApp();
    const bool visible = phoneScreenOpen() != FALSE;
    const auto now = std::chrono::steady_clock::now();
    if (visible) last_visible_ = now;
    if (!shown_ && phoneAppShown(tile_id) > 0) {
        shown_ = true;
        logger_.write("INFO", "ViceHook displayed the company tile");
    }
    // The game can change its highlighted home tile beneath our app. Once
    // launched, only Back or a sustained phone close should end the session.
    if (phone_open_) {
        selected_ = false;
        if (visible && !focus_moved_ && focused && focused != tile_id) {
            focus_moved_ = true;
            logger_.write("WARN", "Phone home focus moved while the company panel owned navigation");
        }
        if (now - last_visible_ > std::chrono::milliseconds(600)) close();
        return;
    }
    if (fallback_open_) { selected_ = false; return; }
    if (selected_ && now - last_visible_ <= std::chrono::milliseconds(600)) {
        close();
        phone_open_ = true;
        focus_moved_ = false;
        wait_for_launch_release_ = true;
        using_pad_ = getPadKind() != 0;
        menu_.open(company);
        logger_.write("INFO", "Company app opened from the phone");
        return;
    }
    if (!visible || focused != tile_id) {
        selected_ = false;
        if (displaying_) close();
        return;
    }
    if (!title_layer_) {
        const int layer = layerBegin(0);
        if (layer <= 0) return;
        title_layer_ = layer;
        drawRect(0.25f, 0.85f, 0.50f, 0.065f, 0x15312FFF);
        drawText(config::name, 0.5f, 0.862f, 0.032f, accent, 1);
        layerEnd();
    }
    if (!displaying_) displaying_ = phoneScreenShow(title_layer_) != FALSE;
}

bool NativePhone::toast(const std::string&) const { return false; }

bool NativePhone::mission_active() const {
    VhFlow flow{};
    return getFlowState(&flow) && (flow.busy || (flow.running && !flow.ticking));
}

void NativePhone::close() noexcept {
    if (displaying_) phoneScreenShow(0);
    if (owner_) inputOwnerPop(owner_);
    owner_ = 0;
    redraw_ = true;
    wait_for_launch_release_ = false;
    displaying_ = selected_ = phone_open_ = fallback_open_ = false;
}

bool NativePhone::shutdown() noexcept {
    close();
    if (subscription_) eventUnsubscribe(subscription_);
    subscription_ = 0;
    if (title_layer_) layerFree(title_layer_);
    if (panel_layer_) layerFree(panel_layer_);
    if (prompt_layer_) layerFree(prompt_layer_);
    prompt_layer_ = 0;
    title_layer_ = panel_layer_ = 0;
    if (mounted_ && !phoneAppRemove(tile_id) && phoneAppShown(tile_id) >= 0) return false;
    mounted_ = false;
    return true;
}
#endif

void NativePhone::key(Company& company, KeyPress press) {
    if (press.key == panel_key) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_toggle_ < std::chrono::milliseconds(220)) return;
        last_toggle_ = now;
        using_pad_ = false;
        if (phone_open_ || fallback_open_) close();
        else {
            close();
            fallback_open_ = true;
            menu_.open(company);
            logger_.write("INFO", "Company panel opened with F6");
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
    const bool pad = press.key >= VK_GAMEPAD_A && press.key <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT;
    auto button = Button::character;
    char character{};
    switch (press.key) {
    case VK_GAMEPAD_DPAD_UP:
    case VK_UP: button = Button::up; break;
    case VK_GAMEPAD_DPAD_DOWN:
    case VK_DOWN: button = Button::down; break;
    case VK_GAMEPAD_DPAD_LEFT:
    case VK_LEFT: button = Button::left; break;
    case VK_GAMEPAD_DPAD_RIGHT:
    case VK_TAB:
    case VK_RIGHT: button = Button::right; break;
    case VK_GAMEPAD_A: button = menu_.editing() ? Button::append : Button::select; break;
    case VK_GAMEPAD_Y: if (!menu_.editing()) return; button = Button::select; break;
    case VK_RETURN: button = Button::select; break;
    case VK_GAMEPAD_B:
    case VK_ESCAPE: button = Button::back; break;
    case VK_GAMEPAD_X: button = menu_.editing() ? Button::erase : Button::route; break;
    case 'G':
        if (menu_.editing()) character = press.shift ? 'G' : 'g';
        else button = Button::route;
        break;
    case VK_BACK: button = Button::erase; break;
    case VK_SPACE: character = ' '; break;
    case VK_OEM_MINUS: character = '-'; break;
    default:
        if (press.key >= '0' && press.key <= '9') character = static_cast<char>(press.key);
        else if (press.key >= VK_NUMPAD0 && press.key <= VK_NUMPAD9) character = static_cast<char>('0' + press.key - VK_NUMPAD0);
        else if (press.key >= 'A' && press.key <= 'Z') character = static_cast<char>(press.key + (press.shift ? 0 : 'a' - 'A'));
        else return;
    }
    if (pad && !using_pad_) logger_.write("INFO", "Controller navigation active");
    using_pad_ = pad;
    if (!menu_.input(button, character)) close();
}

bool NativePhone::draw() {
    float x = 0.605f, y = 0.12f, w = 0.35f, h = 0.76f;
#ifdef SHELLCO_VISE
    if (phone_open_ && api_.phone_screen_rect(api_.ctx, &x, &y, &w, &h) != VISE_OK) return false;
    if (!(x >= 0 && y >= 0 && w >= 0.08f && h >= 0.18f && x+w <= 1.01f && y+h <= 1.01f)) return false;
    draw_panel(x, y, w, h);
    return true;
#else
    // Use one complete, retained panel from either entry point. Drawing
    // directly into the game's phone texture competes with its home screen.
    if (redraw_ || !panel_layer_) {
        const int layer = layerBegin(panel_layer_);
        if (layer <= 0) return false;
        panel_layer_ = layer;
        draw_panel(x, y, w, h);
        layerEnd();
        redraw_ = false;
    }
    layerDraw(panel_layer_, 0, 0);
    return true;
#endif
}

void NativePhone::draw_panel(float x, float y, float w, float h) const {
    // All coordinates are relative to the panel, including the VISE phone rectangle.
    const auto box = [=](float left, float top, float width, float height, std::uint32_t color) {
        drawRect(x + left*w, y + top*h, width*w, height*h, color);
    };
    const auto text = [=](const std::string& value, float left, float top, float size, float width,
                          std::uint32_t color, int align = 0, int font = 0) {
        fit_text(value, x + left*w, y + top*h, size*h, width*w, color, align, font);
    };
    const auto line = [=](float x1, float y1, float x2, float y2, float weight, std::uint32_t color) {
        drawLine(x + x1*w, y + y1*h, x + x2*w, y + y2*h, h*weight, color);
    };

    box(0, 0, 1, 1, ink);
    box(0, 0, 1, 0.188f, 0x112A37FFu);
    box(0, 0, 1, 0.005f, accent);
    // Seven ribs fan out from a short base to form the Shell Co. mark.
    for (int i = -3; i <= 3; ++i) {
        const float k = static_cast<float>(i);
        line(0.083f + k*0.003f, 0.065f, 0.083f + k*0.013f, 0.024f + k*k*0.0025f, 0.004f, accent);
    }
    box(0.07f, 0.069f, 0.026f, 0.004f, accent);
    text(config::name, 0.142f, 0.015f, 0.057f, 0.37f, text_color, 0, 2);
    text(menu_.context(), 0.952f, 0.033f, 0.029f, 0.42f, gold, 2, 3);

    const auto stat = [&](const char* label, const std::string& value, float start, std::uint32_t color) {
        text(label, start, 0.096f, 0.022f, 0.28f, secondary, 0, 3);
        text(value, start, 0.124f, 0.042f, 0.28f, color, 0, 3);
    };
    const auto net = menu_.daily_net();
    stat("TREASURY", menu_.treasury(), 0.048f, accent);
    stat("WALLET", menu_.wallet(), 0.371f, text_color);
    stat("DAILY NET", net, 0.688f, net.starts_with('-') ? 0xFFAD91FFu : text_color);
    box(0.345f, 0.106f, 0.002f, 0.057f, divider);
    box(0.662f, 0.106f, 0.002f, 0.057f, divider);

    constexpr std::array tabs{"HQ", "Crew", "Sites", "Setup"};
    box(0, 0.188f, 1, 0.075f, 0x0F212EFFu);
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const float tab = static_cast<float>(i)*0.25f;
        const bool current = i == static_cast<std::size_t>(menu_.view());
        if (current) box(tab + 0.025f, 0.258f, 0.20f, 0.005f, accent);
        text(tabs[i], tab + 0.125f, 0.202f, 0.035f, 0.215f, current ? accent : secondary, 1, 3);
    }

    if (menu_.editing()) {
        text(menu_.prompt(), 0.05f, 0.312f, 0.042f, 0.9f, text_color, 0, 3);
        box(0.05f, 0.384f, 0.90f, 0.115f, 0x1C3744FFu);
        box(0.05f, 0.495f, 0.90f, 0.004f, accent);
        auto value = menu_.text() + "_";
        while (value.size() > 1 && getTextWidth(value.c_str(), h*0.055f) > w*0.84f) value.erase(0, 1);
        text(value, 0.08f, 0.403f, 0.055f, 0.84f, accent);
        if (menu_.number_picker()) {
            for (int i = 0; i < 10; ++i) {
                const float cell = 0.05f + 0.09f*static_cast<float>(i);
                const bool picked = menu_.picker() == '0' + i;
                box(cell, 0.562f, 0.081f, 0.08f, picked ? accent : divider);
                text(std::to_string(i), cell + 0.0405f, 0.575f, 0.04f, 0.076f, picked ? ink : text_color, 1, 3);
            }
        } else {
            const auto choice = menu_.picker() == ' ' ? "Space" : std::string(1, menu_.picker());
            text("<    " + choice + "    >", 0.50f, 0.557f, 0.055f, 0.80f, accent, 1);
        }
        text("D-pad  Choose    A  Add    X  Erase", 0.50f, 0.694f, 0.031f, 0.90f, secondary, 1, 3);
    } else {
        constexpr std::size_t visible = 6;
        constexpr float pitch = 0.094f;
        const auto& rows = menu_.rows();
        const auto selection = menu_.selection();
        const auto start = selection < visible ? 0 : selection - visible + 1;
        for (auto index = start; index < rows.size() && index < start + visible; ++index) {
            const auto top = 0.275f + pitch*static_cast<float>(index - start);
            const auto& row = rows[index];
            const bool focus = index == selection;
            if (focus) {
                box(0.023f, top, 0.946f, 0.09f, accent);
            } else if (index + 1 < rows.size()) {
                box(0.05f, top + 0.091f, 0.89f, 0.001f, divider);
            }
            const auto primary = focus ? ink : text_color;
            const auto detail = focus ? 0x174139FFu : secondary;
            const float available = row.value.empty() ? 0.829f : 0.56f;
            text(row.label, 0.053f, top + (row.detail.empty() ? 0.021f : 0.004f), 0.035f, available, primary);
            if (!row.detail.empty()) text(row.detail, 0.053f, top + 0.048f, 0.027f, 0.841f, detail, 0, 3);
            if (!row.value.empty()) text(row.value, 0.902f, top + 0.009f, 0.032f, 0.27f, focus ? ink : gold, 2, 3);
            if (row.action) {
                line(0.923f, top + 0.035f, 0.935f, top + 0.045f, 0.0028f, primary);
                line(0.935f, top + 0.045f, 0.923f, top + 0.055f, 0.0028f, primary);
            }
            if (row.loyalty >= 0) {
                box(0.053f, top + 0.083f, 0.82f, 0.004f, divider);
                box(0.053f, top + 0.083f, 0.82f*static_cast<float>(row.loyalty)/100.f, 0.004f,
                    row.loyalty < 40 ? 0xF59D70FFu : (focus ? 0x187E69FFu : accent));
            }
        }
        if (rows.size() > visible) {
            const float step = pitch*visible/static_cast<float>(rows.size());
            box(0.982f, 0.275f, 0.005f, pitch*visible, divider);
            box(0.982f, 0.275f + step*static_cast<float>(start), 0.005f, step*visible, accent);
        }
        if (!rows.empty()) text(std::to_string(selection + 1) + " / " + std::to_string(rows.size()),
            0.951f, 0.853f, 0.027f, 0.16f, secondary, 2, 3);
    }
    const auto& status = menu_.status();
    if (!status.empty()) text(status, 0.05f, 0.849f, 0.032f, 0.72f, gold, 0, 3);
    else if (!menu_.editing()) text(menu_.can_route() ? (using_pad_ ? "X   Set GPS" : "G   Set GPS") :
        (using_pad_ ? "Left / Right   Change tab" : "Tab   Change section"), 0.05f, 0.852f, 0.028f, 0.70f, secondary, 0, 3);
    box(0, 0.907f, 1, 0.093f, 0x132C39FFu);
    const auto hints = using_pad_ ? (menu_.editing() ? "Y   Save          B   Cancel" : "D-pad   Move       A   Select       B   Back")
                                  : (menu_.editing() ? "Type       Enter   Save       Esc   Cancel" : "Arrows   Move       Enter   Select       Esc   Back");
    text(hints, 0.50f, 0.933f, 0.031f, 0.92f, text_color, 1, 3);
}

void NativePhone::frame(Company& company, std::span<const KeyPress> keys) {
    mount();
    const bool was_open = phone_open_;
    const bool had_menu = phone_open_ || fallback_open_;
#ifndef SHELLCO_VISE
    if (wait_for_release_) {
        selected_ = false;
        block_navigation(module_);
        wait_for_release_ = menu_button_held();
        return;
    }
#endif
    poll_launch(company);
#ifndef SHELLCO_VISE
    VhPad pad{};
    if (!had_menu && !panel_open() && game_has_focus() && !phoneScreenOpen() &&
        getPadState(&pad) && pad.leftTrigger >= 90) {
        const auto target = company.interaction_target();
        if (target.handle) {
            holdGamePad(module_, config::name, XINPUT_GAMEPAD_DPAD_RIGHT);
            if (std::ranges::any_of(keys, [](auto k) { return k.key == VK_GAMEPAD_DPAD_RIGHT; })) {
                close();
                fallback_open_ = using_pad_ = wait_for_launch_release_ = true;
                menu_.interact(company, target);
                logger_.write("INFO", target.member ? "Focused crew gear opened" : "Focused recruitment opened");
            } else {
                const bool gear = target.member != 0;
                if (!prompt_layer_ || gear != prompt_gear_) {
                    const int layer = layerBegin(prompt_layer_);
                    if (layer > 0) {
                        prompt_layer_ = layer;
                        prompt_gear_ = gear;
                        drawRect(0.674f, 0.63f, 0.291f, 0.052f, ink);
                        drawText(gear ? "D-pad Right   Gear & weapons" : "D-pad Right   Recruit",
                                 0.688f, 0.639f, 0.028f, accent, 0);
                        layerEnd();
                    }
                }
                if (prompt_layer_) layerDraw(prompt_layer_, 0, 0);
            }
        }
    }
#endif
    if (phone_open_ || fallback_open_) menu_.sync(company);
#ifndef SHELLCO_VISE
    if (wait_for_launch_release_) {
        keys = {};
        wait_for_launch_release_ = menu_button_held();
    }
#endif
    if (game_has_focus()) {
        // The key used to launch a home tile belongs to the home screen.
        if (was_open == phone_open_) {
            for (const auto press : keys) {
                key(company, press);
                if (!phone_open_ && !fallback_open_ && had_menu) break;
            }
        }
    }
#ifdef SHELLCO_VISE
    if (phone_open_ || fallback_open_) blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
#else
    if (phone_open_ || fallback_open_) {
        constexpr auto mask = VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV;
        if (!owner_) owner_ = inputOwnerPush(module_, config::name, mask);
        if (!owner_) blockGameInput(mask);
        if (!owner_ || inputOwnerIsTop(owner_)) block_navigation(module_);
        const auto snapshot = company.snapshot();
        redraw_ = redraw_ || !keys.empty() || last_drawn_ != snapshot;
        last_drawn_ = snapshot;
    } else if (had_menu) {
        block_navigation(module_);
        wait_for_release_ = true;
    }
#endif
    if ((phone_open_ || fallback_open_) && !draw()) {
        close();
        fallback_open_ = true;
        logger_.write("WARN", "Phone display unavailable. Switched to the company panel.");
    }
}

}
