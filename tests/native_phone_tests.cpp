#include "host/phone_app.h"
#include "catalog.h"
#include "test_support.h"

#include <main.h>
#include <Xinput.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <set>

using namespace shellco;
using namespace shellco::host;
using namespace shellco::test;

// Exercise the real frame loop and key mapping against the SDK's signatures.
// No ViceHook runtime, hardware input or game profile is used by this test.
namespace {
VhEventHandler on_event{};
void* event_context{};
uint32_t tile{}, focused{}, pad_mask{}, owner_mask{};
bool visible{}, owner{};
BYTE trigger{};
bool valid_calls{true};
int held{}, layers{}, draws{}, recordings{}, frees{};
std::vector<std::string> labels;
std::vector<uint64_t> args;
std::set<uint64_t> groups;
}

bool shellco::host::game_has_focus() noexcept { return true; }
std::optional<Action> shellco::host::fallback_action(DWORD) noexcept { return {}; }

VH_API int eventSubscribe(HMODULE, const char* name, VhEventHandler handler, void* context) {
    if (std::string_view(name) != "phone_select") valid_calls = false;
    on_event = handler;
    event_context = context;
    return 1;
}
VH_API BOOL eventUnsubscribe(int) { on_event = nullptr; return TRUE; }
VH_API BOOL phoneAppAdd(uint32_t id, uint64_t) { tile = id; return TRUE; }
VH_API BOOL phoneAppRemove(uint32_t) { tile = 0; return TRUE; }
VH_API int phoneAppShown(uint32_t) { return visible ? 1 : 0; }
VH_API uint32_t phoneFocusedApp() { return focused; }
VH_API BOOL phoneScreenOpen() { return visible; }
VH_API BOOL phoneScreenShow(int) { return TRUE; }
VH_API BOOL getFlowState(VhFlow*) { return FALSE; }
VH_API int getPadKind() { return 1; }
VH_API BOOL getPadState(VhPad* pad) { pad->leftTrigger = trigger; return TRUE; }
VH_API BOOL keyIsDown(int key) { return held == key; }
VH_API void blockGameInput(uint32_t mask) { owner_mask = mask; }
VH_API int inputOwnerPush(HMODULE, const char*, uint32_t mask) {
    if (owner) valid_calls = false;
    owner = true;
    owner_mask = mask;
    return 1;
}
VH_API BOOL inputOwnerPop(int) {
    if (!owner) valid_calls = false;
    owner = false;
    return TRUE;
}
VH_API BOOL inputOwnerIsTop(int) { return owner; }
VH_API BOOL holdGamePad(HMODULE, const char*, uint32_t mask) { pad_mask = mask; return TRUE; }
VH_API void nativeInit(uint64_t) { args.clear(); }
VH_API void nativePush64(uint64_t value) { args.push_back(value); }
VH_API uint64_t* nativeCall() {
    if (args.size() == 3 && args[2] == TRUE) groups.insert(args[0]);
    else valid_calls = false;
    return nullptr;
}
VH_API int layerBegin(int layer) {
    labels.clear();
    ++recordings;
    return layer ? layer : ++layers;
}
VH_API void layerEnd() {}
VH_API void layerDraw(int, float, float) { ++draws; }
VH_API void layerFree(int) { ++frees; }
VH_API void drawText(const char* label, float, float, float, uint32_t, int) { labels.emplace_back(label); }
VH_API void drawTextFont(const char* label, float x, float y, float size, uint32_t, int, int) {
    if (x < 0 || x > 1 || y < 0 || y + size > 1 || size <= 0) valid_calls = false;
    labels.emplace_back(label);
}
VH_API void drawRect(float x, float y, float w, float h, uint32_t) {
    if (x < 0 || y < 0 || w < 0 || h <= 0 || x + w > 1 || y + h > 1) valid_calls = false;
}
VH_API void drawLine(float x, float y, float x2, float y2, float width, uint32_t) {
    if (std::min({x,y,x2,y2}) < 0 || std::max({x,y,x2,y2}) > 1 || width <= 0) valid_calls = false;
}
// Approximate half-em glyphs on a 16:9 screen so the test exercises text fitting.
VH_API float getTextWidth(const char* label, float size) {
    return static_cast<float>(std::string_view(label).size()) * size * 0.5f * 9.f / 16.f;
}
VH_API float getTextWidthFont(const char* label, float size, int) { return getTextWidth(label, size); }

int main() try {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    Company company(game, folder.path);
    Logger logger(folder.path / "test.log");
    NativePhone phone(logger, nullptr);
    auto frame = [&](DWORD key = 0) {
        pad_mask = 0;
        groups.clear();
        const KeyPress press{key};
        const auto before = draws;
        phone.frame(company, std::span(&press, key ? 1 : 0));
        CHECK(valid_calls);
        if (phone.panel_open()) {
            CHECK(owner && owner_mask == (VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV));
            CHECK(draws == before + 1);
            CHECK(groups == std::set<uint64_t>({0, 1, 2}));
            constexpr auto buttons = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
                XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A |
                XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y | VH_PADMASK_LEFT_STICK;
            CHECK((pad_mask & buttons) == buttons);
        }
    };
    auto shows = [](std::string_view text) { return std::ranges::find(labels, text) != labels.end(); };
    frame();
    CHECK(tile && on_event && !owner && !pad_mask);
    visible = true;
    focused = tile;
    frame();
    const auto event = "{\"home\":true,\"focused\":" + std::to_string(tile) + "}";
    on_event("phone_select", event.c_str(), event_context);
    held = VK_GAMEPAD_A;
    frame(VK_GAMEPAD_A);
    frame(VK_GAMEPAD_A);
    held = 0;
    frame();
    CHECK(phone.panel_open() && shows("Choose a first property"));
    CHECK(shows("TREASURY") && shows("WALLET") && shows("DAILY NET"));
    const auto cached = recordings;
    visible = false;
    frame();
    visible = true;
    for (int i = 0; i < 120; ++i) frame();
    CHECK(recordings == cached && phone.panel_open());
    for (int i = 0; i < 5; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_A);
    CHECK(shows("Deposit amount") && shows("0") && shows("9"));
    frame(VK_GAMEPAD_DPAD_UP);
    frame(VK_GAMEPAD_A);
    frame(VK_GAMEPAD_X);
    CHECK(shows("_"));
    frame(VK_GAMEPAD_A);
    frame(VK_GAMEPAD_Y);
    company.tick(100);
    frame();
    CHECK(game.cash == 1999 && company.snapshot()->state.treasury == 1);
    held = VK_GAMEPAD_B;
    frame(VK_GAMEPAD_B);
    CHECK(!owner && !phone.panel_open() && pad_mask);
    frame();
    CHECK(pad_mask);
    held = 0;
    visible = false;
    frame();
    frame();
    CHECK(!pad_mask && !owner && groups.empty());
    frame(VK_F6);
    frame(VK_F6);
    CHECK(phone.panel_open() && shows("Deposit"));
    frame(VK_GAMEPAD_DPAD_RIGHT);
    CHECK(shows("Protect me"));
    game.target = PedCandidate{42, 0xdeadbeef, true, true, false, false, 150, 0, 0, {}};
    game.entities[42] = EntityState::alive;
    frame(VK_GAMEPAD_A);
    company.tick(101);
    frame();
    for (int i = 0; i < 4; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Hire for auto duty"));
    frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Riley 1"));
    frame(VK_GAMEPAD_A);
    for (int i = 0; i < 3; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Gear & vehicle"));
    frame(VK_GAMEPAD_A);
    CHECK(shows("Duke 1922") && shows("Armor vest") && shows("Banshee"));
    frame(VK_GAMEPAD_A);
    company.tick(102);
    frame();
    for (int i = 0; i < 4; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_A);
    company.tick(103);
    frame();
    CHECK(game.equipment.at(42).weapon == service_pistol && game.equipment.at(42).car == banshee);
    frame(VK_GAMEPAD_B);
    CHECK(shows("Duke 1922 / Banshee"));
    frame(VK_GAMEPAD_B);
    frame(VK_GAMEPAD_DPAD_RIGHT);
    frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Walk-in properties"));
    frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Coin Laundry") && shows("$1,000") && shows("X   Set GPS"));
    frame(VK_GAMEPAD_X);
    company.tick(104);
    frame();
    CHECK(game.destination == company.snapshot()->catalog.at("laundromat").coords && shows("GPS to Coin Laundry"));
    frame(VK_GAMEPAD_A);
    frame(VK_GAMEPAD_B);
    frame('G');
    company.tick(105);
    frame();
    CHECK(shows("GPS to Coin Laundry"));
    for (int i = 0; i < 10; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("10 / 10") && shows("Palm Estate") && shows("$50,000"));
    frame(VK_GAMEPAD_DPAD_RIGHT);
    CHECK(shows("For sale pins"));
    game.current_player->indoors = true;
    company.tick(106);
    frame(VK_GAMEPAD_DPAD_LEFT);
    frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_A);
    CHECK(shows("Interior detected") && shows("List hideout"));
    frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_A);
    company.tick(107);
    frame();
    CHECK(shows("Safehouse 1") && shows("Deposit $1,499"));
    frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_A);
    company.tick(108);
    frame();
    CHECK(game.cash == 500 && company.snapshot()->state.treasury == 1500);
    CHECK(shows("Buy $1,500"));
    frame(VK_GAMEPAD_A);
    company.tick(109);
    frame();
    CHECK(company.snapshot()->state.headquarters == "walkin-base-1");
    for (int i = 0; i < 20; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Sell property"));
    frame(VK_GAMEPAD_A);
    CHECK(shows("Keep property") && shows("+$750"));
    frame(VK_GAMEPAD_A);
    CHECK(shows("Work a shift") && company.snapshot()->state.headquarters == "walkin-base-1");
    for (int i = 0; i < 20; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    frame(VK_GAMEPAD_A);
    for (int i = 0; i < 6; ++i) frame(VK_GAMEPAD_DPAD_DOWN);
    CHECK(shows("Confirm sale"));
    frame(VK_GAMEPAD_A);
    company.tick(110);
    frame();
    CHECK(company.snapshot()->state.treasury == 750 && company.snapshot()->state.headquarters.empty());
    CHECK(shows("Remove listing"));
    frame(VK_GAMEPAD_B);
    frame(VK_ESCAPE);
    CHECK(!owner && !phone.panel_open());
    frame();
    frame();
    trigger = 180;
    game.focus = 42;
    frame();
    CHECK(shows("D-pad Right   Gear & weapons") && !owner);
    frame(VK_GAMEPAD_DPAD_RIGHT);
    CHECK(phone.panel_open() && shows("Armor vest"));
    trigger = 0;
    frame(VK_GAMEPAD_B);
    frame(VK_GAMEPAD_B);
    frame(VK_GAMEPAD_B);
    frame();
    CHECK(!phone.panel_open());
    trigger = 200;
    game.focus = 43;
    frame();
    CHECK(shows("D-pad Right   Recruit"));
    frame(VK_GAMEPAD_DPAD_RIGHT);
    CHECK(shows("Recruit bodyguard"));
    trigger = 0;
    frame(VK_GAMEPAD_A);
    company.tick(111);
    frame();
    CHECK(company.snapshot()->state.members.size() == 1);
    CHECK(company.snapshot()->result == "Target left / focus again");
    game.target->handle = 43;
    game.entities[43] = EntityState::alive;
    frame(VK_GAMEPAD_A);
    company.tick(112);
    frame();
    CHECK(company.snapshot()->state.members.size() == 2 && shows("Duke 1922"));
    frame(VK_GAMEPAD_A);
    company.tick(113);
    frame();
    CHECK(game.equipment.at(43).weapon == service_pistol);
    CHECK(phone.shutdown() && !on_event && !tile && frees == layers && valid_calls);
    std::cout << "PASS Native phone and F6 frames, controls and cleanup\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
