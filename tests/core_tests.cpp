#include "core/company.h"
#include "core/phone_menu.h"
#include "core/property_engine.h"
#include "core/roster_engine.h"
#include "catalog.h"

#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <thread>

using namespace shellco;

namespace {

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (false)

struct MockGameBackend final : IGameBackend {
    std::map<EntityHandle, EntityState> entities;
    std::map<MarkerHandle, Marker> markers;
    std::optional<PedCandidate> target;
    std::optional<Player> current_player{Player{1, {1, 1, 1, 0}}};
    std::optional<Seconds> clock{10 * day};
    std::vector<std::string> notices;
    EntityHandle next{100};
    MarkerHandle marker_id{1};
    int spawns{}, releases{}, creates{}, updates{}, removes{};
    Money cash{2000};
    bool decline{}, fail_marker_removal{};
    bool protection{};
    std::optional<Position> destination;
    std::map<EntityHandle, MemberId> escorts;

    std::optional<Player> player() override { return current_player; }
    std::optional<PedCandidate> recruit_target(const Player&, std::span<const EntityHandle>) override { return target; }
    EntityState entity_state(EntityHandle id) override {
        const auto it = entities.find(id);
        return it == entities.end() ? EntityState::missing : it->second;
    }
    bool adopt(EntityHandle id) override { return entity_state(id) == EntityState::alive; }
    EntityHandle spawn(const MemberRecord&, Position coords) override {
        CHECK(valid_position(coords));
        ++spawns;
        entities.emplace(next, EntityState::alive);
        return next++;
    }
    bool apply_role(EntityHandle id, const MemberRecord& member, const Player&, bool follow) override {
        if (entity_state(id) != EntityState::alive) return false;
        if (member.role == Role::squad && follow) escorts[id] = member.id;
        else escorts.erase(id);
        return true;
    }
    void maintain_roles(bool enabled) override { protection = enabled; }
    bool release(EntityHandle id) override {
        ++releases;
        escorts.erase(id);
        entities.erase(id);
        return true;
    }
    std::optional<Seconds> game_time() override { return clock; }
    std::optional<Money> player_cash() override { return cash; }
    bool change_player_cash(Money delta) override { if (decline) return false; cash += delta; return true; }
    MarkerHandle add_marker(const Marker& m) override { ++creates; markers.emplace(marker_id, m); return marker_id++; }
    bool update_marker(MarkerHandle id, const Marker& m) override { ++updates; markers.at(id) = m; return true; }
    bool remove_marker(MarkerHandle id) override { if (fail_marker_removal) return false; ++removes; return markers.erase(id) == 1; }
    bool waypoint(Position p) override { destination = p; return valid_position(p); }
    void notify(std::string_view text) override { notices.emplace_back(text); }
    void warn(std::string_view text) override { notices.emplace_back(text); }
};

struct TempDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("shell-co-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDirectory() { CHECK(std::filesystem::create_directory(path)); }
    ~TempDirectory() { std::error_code error; std::filesystem::remove_all(path, error); }
};

PropertyDef building(bool verified = true) {
    return {"hq", "HQ", Category::hideout, {10, 0, 1, 90}, verified, 1000, 1500, 100,
        3, 1, 1, true, {"protection", "distribution"}, "category"};
}

PedCandidate candidate(EntityHandle id) { return {id, 0xfedcba9876543210ULL, true, true, false, false, 200, 15}; }

void persistence() {
    TempDirectory folder;
    const auto path = folder.path / "company.json";
    CHECK(load_company(path).source == LoadSource::fresh);
    CompanyState state;
    state.treasury = 1234;
    const auto id = recruit_member(state, candidate(5), 1, {}, 600)->id;
    save_company(path, state);
    const auto first = load_company(path);
    CHECK(first.source == LoadSource::primary && first.state.treasury == 1234);
    CHECK(first.state.members.at(id).model == 0xfedcba9876543210ULL);
    state.treasury = 321;
    save_company(path, state);
    std::ofstream(path, std::ios::trunc) << "{ broken";
    const auto backup = load_company(path);
    CHECK(backup.source == LoadSource::backup && backup.state.treasury == 1234 && !backup.primary_error.empty());
    save_company(path, backup.state);
    CHECK(load_company(path).state.members.at(id).max_hp == 200);
    CHECK(!std::filesystem::exists(path.string() + ".tmp"));
    std::ofstream(path, std::ios::trunc) << "{\"schema_version\": 99}";
    bool rejected = false;
    try { save_company(path, state); } catch (const std::exception&) { rejected = true; }
    CHECK(rejected);
    const auto draft = folder.path / "properties_draft.json";
    capture_property(draft, {100, 200, 8, 40}, 35);
    capture_property(draft, {120, 200, 8, 10}, 35);
    CHECK(load_catalog(draft).size() == 2);
}

void recruitment() {
    CompanyState state;
    state.settings.max_active_squad = 1;
    const std::array<EntityHandle, 1> known{2};
    auto invalid = candidate(3);
    invalid.story = true;
    CHECK(!recruit_member(state, invalid, 1, known, 0));
    invalid.story = false;
    invalid.alive = false;
    CHECK(!recruit_member(state, invalid, 1, known, 0));
    invalid.alive = true;
    invalid.human = false;
    CHECK(!recruit_member(state, invalid, 1, known, 0));
    CHECK(!recruit_member(state, candidate(1), 1, known, 0));
    CHECK(!recruit_member(state, candidate(2), 1, known, 0));
    CHECK(recruit_member(state, candidate(4), 1, known, 0)->role == Role::squad);
    CHECK(recruit_member(state, candidate(5), 1, known, 0)->role == Role::bench);
    CHECK(!assign_member(state, {}, 2, Role::squad, {}));
    auto def = building();
    const Catalog catalog{{def.id, def}};
    state.treasury = 5000;
    CHECK(buy_property(state, def, 1));
    CHECK(assign_member(state, catalog, 1, Role::guard, def.id));
    CHECK(!assign_member(state, catalog, 2, Role::guard, def.id));
    CHECK(assign_member(state, catalog, 2, Role::manager, def.id));
    CHECK(dismiss_member(state, 2) && !state.properties.at(def.id).manager_member_id);
}

void streaming() {
    CompanyState state;
    auto def = building();
    auto catalog = Catalog{{def.id, def}};
    state.treasury = 5000;
    CHECK(buy_property(state, def, 1));
    CHECK(recruit_member(state, candidate(2), 1, {}, 1));
    CHECK(recruit_member(state, candidate(3), 1, {}, 1));
    CHECK(assign_member(state, catalog, 1, Role::guard, def.id));
    MockGameBackend game;
    Streamer stream;
    Player player{1, {130, 0, 1, 0}};
    stream.reconcile(state, catalog, player, 1, game);
    CHECK(!stream.handle(1) && stream.handle(2) && game.spawns == 1);
    game.entities.erase(stream.handle(2));
    stream.reconcile(state, catalog, player, 2, game);
    CHECK(stream.handle(2) && game.spawns == 2);
    player.position.x = 129;
    stream.reconcile(state, catalog, player, 3, game);
    const auto guard = stream.handle(1);
    CHECK(guard && game.spawns == 3);
    player.position.x = 170;
    stream.reconcile(state, catalog, player, 4, game);
    CHECK(stream.handle(1) == guard && game.spawns == 3);
    player.position.x = 171;
    stream.reconcile(state, catalog, player, 5, game);
    CHECK(!stream.handle(1) && state.members.contains(1));
    player.position.x = 140;
    stream.reconcile(state, catalog, player, 6, game);
    CHECK(!stream.handle(1));
    catalog.at(def.id).coords_verified = false;
    player.position.x = 11;
    stream.reconcile(state, catalog, player, 7, game);
    CHECK(!stream.handle(1));
    game.entities.at(stream.handle(2)) = EntityState::dead;
    CHECK(stream.reconcile(state, catalog, player, 8, game));
    CHECK(state.members.at(2).status == Status::downed);
    CHECK(!recover_members(state, 307) && recover_members(state, 308));
    stream.reconcile(state, catalog, player, 308, game);
    CHECK(stream.handle(2));
    state.settings.permadeath = true;
    game.entities.at(stream.handle(2)) = EntityState::dead;
    CHECK(stream.reconcile(state, catalog, player, 309, game));
    CHECK(state.members.at(2).status == Status::dead && !stream.handle(2));
    CHECK(stream.clear(game) && game.entities.empty());
}

void economy() {
    auto def = building();
    const Catalog catalog{{def.id, def}};
    CompanyState state;
    state.treasury = 9000;
    CHECK(buy_property(state, def, 1) && upgrade_property(state, def, 1));
    CHECK(recruit_member(state, candidate(4), 1, {}, 1));
    CHECK(assign_member(state, catalog, 1, Role::manager, def.id));
    CHECK(select_racket(state, def, "distribution", 1));
    const auto projected = project_day(state, catalog);
    CHECK(projected.income == 3493 && projected.upkeep == 125 && projected.payroll == 100);
    CHECK(tick_economy(state, catalog, ClockSource::game, 10 * day, 1).cycles == 0);
    CHECK(tick_economy(state, catalog, ClockSource::game, 30 * day + 13, 1).cycles == 2);
    CHECK(state.last_payday == 30 * day && state.treasury == 7000 + 2 * projected.net());
    CHECK(tick_economy(state, catalog, ClockSource::game, 28 * day, 1).cycles == 0);
    CHECK(tick_economy(state, catalog, ClockSource::game, 30 * day + 13, 1).cycles == 0);
    state.treasury = 0;
    state.members.at(1).loyalty = 4;
    CHECK(tick_economy(state, {}, ClockSource::game, 32 * day, 2).missed == 2);
    CHECK(state.treasury == 0 && state.members.at(1).loyalty == 0);
    CHECK(tick_economy(state, catalog, ClockSource::wall, 1'000'000, 3).cycles == 0);
    MockGameBackend game;
    game.decline = true;
    CHECK(!transfer_cash(state, game, 500, true) && state.treasury == 0 && game.cash == 2000);
    game.decline = false;
    CHECK(transfer_cash(state, game, 500, true) && state.treasury == 500 && game.cash == 1500);
    CHECK(transfer_cash(state, game, 200, false) && state.treasury == 300 && game.cash == 1700);
    CHECK(!transfer_cash(state, game, 500, false) && state.treasury == 300 && game.cash == 1700);
}

void blips() {
    BlipSync sync;
    MockGameBackend game;
    DesiredMarkers desired{{"a", {{1, 2, 3, 0}, 0, MarkerStyle::for_sale, "A"}},
                           {"b", {{}, 50, MarkerStyle::squad, "B"}}};
    sync.reconcile(desired, game);
    sync.reconcile(desired, game);
    CHECK(game.creates == 2 && game.updates == 0);
    desired.at("a").style = MarkerStyle::warehouse;
    sync.reconcile(desired, game);
    CHECK(game.updates == 1 && game.creates == 2);
    desired.at("b").entity = 51;
    game.fail_marker_removal = true;
    sync.reconcile(desired, game);
    CHECK(game.creates == 2 && game.markers.size() == 2);
    game.fail_marker_removal = false;
    sync.reconcile(desired, game);
    CHECK(game.creates == 3 && game.removes == 1 && game.markers.size() == 2);
    desired.at("a").style = MarkerStyle::hideout;
    sync.reconcile(desired, game);
    sync.reconcile(desired, game);
    CHECK(game.creates == 4 && game.removes == 2 && game.markers.size() == 2);
    CHECK(sync.clear(game) && sync.clear(game) && game.removes == 4 && game.markers.empty());
}

void queue_threads() {
    CommandQueue queue;
    std::atomic<int> running{4};
    std::vector<std::jthread> writers;
    for (int i = 0; i < 4; ++i) {
        writers.emplace_back([&, i] {
            for (int j = 0; j < 200; ++j) {
                Command command;
                command.action = Action::rename;
                command.member = static_cast<MemberId>(i * 200 + j);
                while (!queue.push(command)) std::this_thread::yield();
            }
            --running;
        });
    }
    std::set<MemberId> received;
    while (running > 0) {
        for (const auto& command : queue.drain()) CHECK(received.insert(command.member).second);
        std::this_thread::yield();
    }
    for (const auto& command : queue.drain()) CHECK(received.insert(command.member).second);
    CHECK(received.size() == 800);
}

void company_commands() {
    TempDirectory folder;
    MockGameBackend game;
    game.target = candidate(7);
    game.entities.emplace(7, EntityState::alive);
    capture_property(folder.path / "properties.json", {1, 1, 1, 0}, 100);
    auto state = CompanyState{};
    state.treasury = 5500;
    save_company(folder.path / "data/company.json", state);
    Company company(game, folder.path);
    Command recruit;
    recruit.action = Action::recruit;
    CHECK(company.commands().push(recruit));
    CHECK(company.commands().push(recruit));
    Command buy;
    buy.action = Action::buy_nearby;
    CHECK(company.commands().push(buy));
    company.tick(1234);
    CHECK(company.snapshot()->state.members.size() == 1 && company.snapshot()->state.treasury == 500);
    CHECK(game.markers.size() == 1);
    Command unload;
    unload.action = Action::prepare_unload;
    CHECK(company.commands().push(unload));
    company.tick(1235);
    CHECK(company.quiesced());
    CHECK(game.markers.empty());
    CHECK(game.entities.empty());
    CHECK(load_company(folder.path / "data/company.json").state.members.size() == 1);
}

void property_sites() {
    TempDirectory folder;
    const auto path = folder.path / "data/company.json";
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    Company company(game, folder.path);
    Command place;
    place.action = Action::place;
    place.property = "laundromat";
    auto place_here = [&](Position position) {
        game.current_player->position = position;
        CHECK(company.commands().push(place));
        company.tick(1234);
    };
    place_here({});
    CHECK(game.markers.empty() && company.snapshot()->state.sites.empty());
    const Position entrance{16, 8, 2, 45};
    place_here(entrance);
    CHECK(game.markers.size() == 1 && game.markers.begin()->second.position == entrance);
    place.property = "garage";
    place_here({17, 8, 2, 90});
    CHECK(game.markers.size() == 1 && company.snapshot()->state.sites.size() == 1);
    place_here({36, 8, 2, 90});
    CHECK(game.markers.size() == 2);
    place_here({46, 8, 2, 90});
    CHECK(game.creates == 2 && game.updates == 1);
    CHECK(company.shutdown());
    std::ofstream(path, std::ios::trunc) << "broken";
    Company restored(game, folder.path);
    CHECK(restored.snapshot()->catalog.at("laundromat").coords == entrance);
    CHECK(restored.snapshot()->catalog.at("garage").coords.x == 36);
    CHECK(restored.shutdown());

    // Older saves have no selected HQ or bodyguard protection setting.
    auto legacy = std::string(std::istreambuf_iterator<char>(std::ifstream(path).rdbuf()), {});
    for (const auto key : {"\"headquarters\":", "\"protect_player\":"}) {
        const auto field = legacy.find(key);
        CHECK(field != std::string::npos);
        legacy.erase(field, legacy.find(',', field) - field + 1);
    }
    const auto version = legacy.find("\"schema_version\": 3");
    CHECK(version != std::string::npos);
    legacy[version + 18] = '2';
    std::ofstream(path, std::ios::trunc) << legacy;
    const auto upgraded = load_company(path);
    CHECK(upgraded.source == LoadSource::primary && upgraded.state.sites.at("laundromat") == entrance);
    CHECK(upgraded.state.headquarters.empty() && upgraded.state.settings.protect_player);
    legacy[version + 18] = '1';
    const auto start = legacy.find("\"sites\":");
    const auto end = legacy.find("\"transactions\":", start);
    CHECK(start != std::string::npos && end != std::string::npos);
    legacy.erase(start, end - start);
    std::ofstream(path, std::ios::trunc) << legacy;
    const auto migrated = load_company(path);
    CHECK(migrated.source == LoadSource::primary && migrated.state.sites.empty());
}

void choose(PhoneMenu& menu, std::string_view label) {
    const auto& rows = menu.rows();
    const auto row = std::ranges::find(rows, label, &PhoneMenu::Row::label);
    if (row == rows.end()) throw std::runtime_error("Missing menu row " + std::string(label));
    const auto index = static_cast<std::size_t>(row - rows.begin());
    while (menu.selection() < index) CHECK(menu.input(PhoneMenu::Button::down));
    while (menu.selection() > index) CHECK(menu.input(PhoneMenu::Button::up));
    CHECK(menu.input(PhoneMenu::Button::select));
}

void bases_and_bodyguards() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    CompanyState state;
    state.treasury = 20000;
    state.settings.squad_follow = false;
    state.settings.max_active_squad = 1;
    save_company(folder.path / "data/company.json", state);
    Company company(game, folder.path);
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    Seconds time = 1700000000;
    auto select = [&](std::string_view label) {
        choose(menu, label);
        company.tick(++time);
        menu.sync(company);
    };
    auto hq_count = [&] {
        return std::ranges::count_if(game.markers, [](const auto& pair) {
            return pair.second.style == MarkerStyle::headquarters;
        });
    };
    menu.open(company);
    select("Browse bases");
    select("Palm Estate");
    select("Buy here $50,000");
    CHECK(company.snapshot()->state.sites.empty() && game.markers.empty());
    menu.open(company);
    select("Browse bases");
    select("Backstreet Bungalow");
    select("Buy here $2,500");
    CHECK(company.snapshot()->state.headquarters == "base-bungalow" && hq_count() == 1);
    menu.open(company);
    select("Browse bases");
    select("Freight Depot");
    select("Buy here $15,000");
    CHECK(company.snapshot()->state.treasury == 17500 && game.markers.size() == 1);
    const Position depot{120, 45, 8, 170};
    game.current_player->position = depot;
    select("Buy here $15,000");
    CHECK(company.snapshot()->state.treasury == 2500 && company.snapshot()->state.headquarters == "base-bungalow");
    select("Make headquarters");
    CHECK(company.snapshot()->state.headquarters == "base-depot" && hq_count() == 1 && game.markers.size() == 2);
    menu.open(company);
    select("Route to HQ");
    CHECK(game.destination == depot);
    CHECK(menu.input(Button::right));
    game.target = candidate(7);
    game.entities[7] = EntityState::alive;
    select("Hire bodyguard");
    CHECK(game.escorts.at(7) == 1 && game.protection);
    game.target = candidate(8);
    game.entities[8] = EntityState::alive;
    select("Hire bodyguard");
    CHECK(company.snapshot()->state.members.size() == 1);
    game.entities.erase(8);
    select("Hold position");
    CHECK(game.escorts.empty());
    select("Follow me");
    CHECK(game.escorts.at(7) == 1);
    select("Protect me");
    CHECK(!game.protection);
    const auto name = company.snapshot()->state.members.at(1).name;
    select(name);
    select("Post at HQ");
    CHECK(game.escorts.empty() && company.snapshot()->state.properties.at("base-depot").assigned_guard_ids.size() == 1);
    game.current_player->position.x += 200;
    menu.open(company);
    select("Freight Depot");
    CHECK(game.entities.empty());
    select("Call " + name);
    CHECK(game.escorts.size() == 1 && company.snapshot()->state.properties.at("base-depot").assigned_guard_ids.empty());
    const auto old_ped = game.escorts.begin()->first;
    game.entities.erase(old_ped);
    company.tick(++time);
    CHECK(game.escorts.size() == 1 && !game.escorts.contains(old_ped));
    CHECK(company.shutdown() && game.escorts.empty() && game.markers.empty());
    Company restored(game, folder.path);
    restored.tick(++time);
    CHECK(restored.snapshot()->state.headquarters == "base-depot" && hq_count() == 1);
    CHECK(game.escorts.size() == 1 && game.escorts.begin()->second == 1 && !game.protection);
    CHECK(restored.shutdown());
}

void phone_playthrough() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.cash = 5000;
    game.target = candidate(7);
    game.entities.emplace(7, EntityState::alive);
    Company company(game, folder.path);
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    Seconds time = 1700000000;
    auto tick = [&] {
        company.tick(++time);
        menu.sync(company);
    };
    auto select = [&](std::string_view label) { choose(menu, label); };
    auto enter = [&](std::string_view text) {
        CHECK(menu.editing());
        for (auto c : text) CHECK(menu.input(Button::character, c));
        CHECK(menu.input(Button::select));
        CHECK(!menu.editing());
        tick();
    };
    menu.open(company);
    tick();
    CHECK(menu.view() == PhoneMenu::View::overview);
    CHECK(company.snapshot()->catalog.size() == 8 && game.markers.empty());
    select("Deposit");
    CHECK(menu.input(Button::select) && menu.editing());
    game.decline = true;
    enter("3000");
    CHECK(company.snapshot()->state.treasury == 0 && game.cash == 5000);
    game.decline = false;
    select("Deposit");
    enter("3000");
    CHECK(company.snapshot()->wallet == 2000 && game.cash == 2000);
    select("Choose a first property");
    CHECK(menu.view() == PhoneMenu::View::properties);
    select("Coin Laundry");
    select("Set entrance here");
    CHECK(game.markers.empty());
    tick();
    CHECK(game.markers.size() == 1 && game.markers.begin()->second.style == MarkerStyle::for_sale);
    select("Buy $1,000");
    tick();
    CHECK(game.markers.size() == 1 && game.creates == 1 && game.updates == 1);
    CHECK(company.snapshot()->state.treasury == 2000);
    select("Upgrade $1,000");
    CHECK(menu.input(Button::select));
    tick();
    CHECK(company.snapshot()->result == "Upgraded Coin Laundry");
    CHECK(company.snapshot()->state.properties.at("laundromat").level == 2);
    select("Start protection");
    tick();
    CHECK(menu.input(Button::left));
    select("Recruit nearby");
    tick();
    const auto first = company.snapshot()->state.members.at(1).name;
    select(first);
    select("Rename");
    for (std::size_t i = 0; i < first.size(); ++i) CHECK(menu.input(Button::erase));
    enter("Nova");
    select("Set daily wage");
    enter("110");
    CHECK(menu.input(Button::right));
    select("For sale");
    select("Coin Laundry");
    select("Assign manager");
    select("Nova");
    tick();
    CHECK(company.snapshot()->daily.income == 474 && company.snapshot()->daily.payroll == 110);
    CHECK(game.entities.size() == 1);
    game.current_player->position.x = 200;
    tick();
    CHECK(game.entities.empty());
    game.current_player->position.x = 1;
    tick();
    CHECK(game.entities.size() == 1);
    *game.clock += day;
    tick();
    CHECK(company.snapshot()->state.treasury == 1308);
    CHECK(company.snapshot()->state.members.at(1).xp == 10);
    CHECK(menu.input(Button::right));
    CHECK(menu.view() == PhoneMenu::View::settings);
    select("Squad map markers");
    tick();
    select("Streaming radius");
    enter("140");
    select("Capture current coords");
    tick();
    CHECK(load_catalog(folder.path / "data/properties_draft.json").size() == 1);
    CHECK(menu.input(Button::right));
    select("Withdraw");
    enter("308");
    CHECK(game.cash == 2308 && company.snapshot()->state.treasury == 1000);
    select("Transactions");
    CHECK(menu.rows().front().label == "Withdrew $308");
    CHECK(menu.input(Button::back));
    CHECK(!menu.input(Button::back));
    CHECK(company.shutdown() && game.markers.empty() && game.entities.empty());
    Company reloaded(game, folder.path);
    reloaded.tick(++time);
    const auto saved = reloaded.snapshot();
    CHECK(saved->state.settings.squad_blips && saved->state.settings.spawn_radius == 140);
    CHECK(saved->state.properties.at("laundromat").manager_member_id == 1);
    CHECK(saved->state.members.at(1).name == "Nova" && saved->state.treasury == 1000);
    CHECK(game.markers.size() == 1 && game.entities.size() == 1);
    CHECK(reloaded.shutdown());
}

}

int main() {
    const std::array tests{std::pair{"persistence", &persistence}, std::pair{"recruitment", &recruitment},
                           std::pair{"streaming", &streaming}, std::pair{"economy", &economy},
                           std::pair{"blips", &blips}, std::pair{"queue threads", &queue_threads},
                           std::pair{"company commands", &company_commands}, std::pair{"property sites", &property_sites},
                           std::pair{"phone playthrough", &phone_playthrough},
                           std::pair{"bases and bodyguards", &bases_and_bodyguards}};
    int failures = 0;
    for (const auto& [name, run] : tests) {
        try { run(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failures; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    }
    return failures ? 1 : 0;
}
