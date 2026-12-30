#include "core/company.h"
#include "core/outfit.h"
#include "core/phone_menu.h"
#include "core/property_engine.h"
#include "core/roster_engine.h"
#include "catalog.h"
#include "test_support.h"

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
using namespace shellco::test;

namespace {

PropertyDef building(bool verified = true) {
    return {"hq", "HQ", Category::hideout, {10, 0, 1, 90}, verified, 1000, 1500, 100,
        3, 1, 1, true, {"protection", "distribution"}, "category"};
}

PedCandidate candidate(EntityHandle id) { return {id, 0xfedcba9876543210ULL, true, true, false, false, 200, 15, 0, {}}; }

std::string custom_catalog() {
    std::string catalog = starter_catalog;
    constexpr std::string_view flag = "\"coords_verified\": true";
    for (auto index = catalog.find(flag); index != std::string::npos; index = catalog.find(flag))
        catalog.replace(index, flag.size(), "\"coords_verified\": false");
    return catalog;
}

void persistence() {
    TempDirectory folder;
    const auto path = folder.path / "company.json";
    CHECK(load_company(path).source == LoadSource::fresh);
    CompanyState state;
    state.treasury = 1234;
    auto ped = candidate(5);
    ped.outfit.push_back({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 255});
    const auto id = recruit_member(state, ped, 1, {}, 600)->id;
    save_company(path, state);
    const auto first = load_company(path);
    CHECK(first.source == LoadSource::primary && first.state.treasury == 1234);
    CHECK(first.state.members.at(id).model == 0xfedcba9876543210ULL);
    CHECK(first.state.members.at(id).outfit == ped.outfit);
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

void auto_duty() {
    CompanyState state;
    state.settings.max_active_squad = 1;
    state.treasury = 10000;
    auto hq = building();
    auto club = building();
    club.id = "club";
    club.base_daily_income = 3000;
    Catalog catalog{{hq.id, hq}, {club.id, club}};
    CHECK(buy_property(state, hq, 1));
    for (int i = 0; i < 4; ++i) {
        auto recruit = candidate(10 + i);
        if (!i) recruit.equipped_weapon = service_pistol;
        recruit_member(state, recruit, 1, {}, 1)->auto_duty = true;
    }
    CHECK(dispatch_crew(state, catalog, 2));
    CHECK(state.members.at(1).role == Role::guard);
    CHECK(state.members.at(2).role == Role::manager);
    CHECK(state.members.at(3).role == Role::squad);
    CHECK(state.members.at(4).role == Role::bench);
    const auto events = state.activity.size();
    CHECK(!dispatch_crew(state, catalog, 3) && state.activity.size() == events);
    CHECK(select_racket(state, hq, "protection", 4));
    CHECK(property_projection(state, hq).income == 2250);
    state.members.at(2).xp = 90;
    tick_economy(state, catalog, ClockSource::game, 1, 4);
    tick_economy(state, catalog, ClockSource::game, day + 1, 5);
    CHECK(state.members.at(2).rank == 2 && property_projection(state, hq).income == 2268);
    mark_downed(state, state.members.at(1), 6);
    CHECK(property_projection(state, hq).income == 2175);
    CHECK(dispatch_crew(state, catalog, 6));
    CHECK(state.members.at(1).role == Role::bench);
    CHECK(state.properties.at(hq.id).assigned_guard_ids.size() == 1 && squad_size(state) == 1);
    CHECK(recover_members(state, 400));
    CHECK(upgrade_property(state, hq, 401));
    CHECK(dispatch_crew(state, catalog, 401));
    CHECK(state.properties.at(hq.id).assigned_guard_ids.size() == 2);
    state.members.at(2).rank = 100;
    state.members.at(1).rank = 100;
    CHECK(property_projection(state, hq).income == 3796);
    CHECK(select_racket(state, hq, "", 401));
    CHECK(property_projection(state, hq).income == 2812);
    CHECK(assign_member(state, catalog, 2, Role::manager, hq.id));
    CHECK(!state.members.at(2).auto_duty);
    CHECK(buy_property(state, club, 402));
    CHECK(dispatch_crew(state, catalog, 402));
    CHECK(state.properties.at(hq.id).manager_member_id == 2);
    CHECK(state.properties.at(club.id).manager_member_id != 0 && squad_size(state) == 0);
    CHECK(state.properties.at(club.id).assigned_guard_ids.size() == 1);
    CHECK(state.properties.at(hq.id).assigned_guard_ids.size() == 1);
    TempDirectory folder;
    save_company(folder.path / "company.json", state);
    auto restored = load_company(folder.path / "company.json");
    CHECK(restored.source == LoadSource::primary && restored.state.members.at(1).auto_duty);
    CHECK(!restored.state.members.at(2).auto_duty && !dispatch_crew(restored.state, catalog, 403));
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
    std::ofstream(folder.path / "properties.json") << custom_catalog();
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
    for (const auto key : {"\"headquarters\":", "\"protect_player\":", "\"sale_blips\":"}) {
        const auto field = legacy.find(key);
        CHECK(field != std::string::npos);
        legacy.erase(field, legacy.find(',', field) - field + 1);
    }
    const auto version = legacy.find("\"schema_version\": 7");
    CHECK(version != std::string::npos);
    legacy[version + 18] = '2';
    std::ofstream(path, std::ios::trunc) << legacy;
    const auto upgraded = load_company(path);
    CHECK(upgraded.source == LoadSource::primary && upgraded.state.sites.at("laundromat") == entrance);
    CHECK(upgraded.state.headquarters.empty() && upgraded.state.settings.protect_player && upgraded.state.settings.sale_blips);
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

void patrol_playthrough() {
    TempDirectory folder;
    const auto path = folder.path / "data/company.json";
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    const auto catalog = load_catalog(folder.path / "properties.json");
    const auto& home = catalog.at("laundromat");
    const auto* stop = patrol_checkpoint(catalog, home, 0);
    CHECK(stop && stop != patrol_checkpoint(catalog, home, 1));
    CompanyState state;
    state.treasury = home.purchase_price;
    state.settings.sale_blips = false;
    CHECK(buy_property(state, home, 1));
    auto* volunteer = recruit_member(state, candidate(7), 1, {}, 1);
    volunteer->auto_duty = true;
    volunteer->loyalty = 70;
    volunteer->xp = 75;
    save_company(path, state);
    MockGameBackend game;
    PhoneMenu menu;
    Seconds now = 100;
    {
        Company company(game, folder.path);
        auto tick = [&] { company.tick(++now); menu.sync(company); };
        menu.open(company);
        tick();
        CHECK(company.snapshot()->state.members.at(1).role == Role::manager);
        choose(menu, "Gang & turf");
        choose(menu, "Name your gang");
        for (char c : std::string("Night Owls")) CHECK(menu.input(PhoneMenu::Button::character, c));
        CHECK(menu.input(PhoneMenu::Button::select));
        tick();
        CHECK(menu.context() == "Night Owls");
        choose(menu, "Coin Laundry / Turf 0/3");
        tick();
        CHECK(game.destination == home.coords && game.escorts.size() == 1);
        game.current_player->position = home.coords;
        game.nearby = false;
        tick();
        CHECK(company.snapshot()->state.patrol.leg == 0);
        game.nearby = true;
        tick();
        CHECK(game.destination == stop->coords && company.snapshot()->state.patrol.leg == 1);
        CHECK(game.markers.size() == 2);
        game.current_player->position = stop->coords;
        tick();
        CHECK(game.destination == home.coords && company.snapshot()->state.patrol.leg == 2);
        CHECK(company.shutdown());
    }
    Company resumed(game, folder.path);
    CHECK(resumed.snapshot()->state.patrol.leg == 2);
    game.current_player->position = home.coords;
    Command hold;
    hold.action = Action::toggle_follow;
    CHECK(resumed.commands().push(hold));
    resumed.tick(++now);
    CHECK(resumed.snapshot()->state.patrol.leg == 2 && resumed.snapshot()->state.treasury == 0);
    CHECK(resumed.commands().push(hold));
    resumed.tick(++now);
    resumed.tick(++now);
    const auto snapshot = resumed.snapshot();
    const auto& saved = snapshot->state;
    CHECK(saved.patrol.home.empty() && saved.treasury == 300 && saved.respect == 1);
    CHECK(saved.properties.at(home.id).patrolled && saved.properties.at(home.id).control == 1);
    CHECK(saved.members.at(1).role == Role::manager && saved.members.at(1).loyalty == 75);
    CHECK(saved.members.at(1).xp == 100 && saved.members.at(1).rank == 2);
    CHECK(snapshot->daily.income == home.base_daily_income * 121 / 100);
    Command repeat;
    repeat.action = Action::start_patrol;
    repeat.property = home.id;
    CHECK(resumed.commands().push(repeat));
    resumed.tick(++now);
    CHECK(resumed.snapshot()->state.patrol.home.empty() && resumed.snapshot()->state.treasury == 300);
    *game.clock += day;
    resumed.tick(++now);
    CHECK(resumed.commands().push(repeat));
    resumed.tick(++now);
    CHECK(resumed.snapshot()->state.patrol.leg == 1);
    Command cancel;
    cancel.action = Action::cancel_patrol;
    CHECK(resumed.commands().push(cancel));
    resumed.tick(++now);
    CHECK(resumed.snapshot()->state.patrol.home.empty() && resumed.snapshot()->state.respect == 1);
    CHECK(resumed.shutdown());
}

void turf_payday() {
    CompanyState state;
    auto home = building();
    Catalog catalog{{home.id, home}};
    state.treasury = 1000;
    CHECK(buy_property(state, home, 1));
    auto& site = state.properties.at(home.id);
    site.control = 3;
    site.patrolled = true;
    tick_economy(state, catalog, ClockSource::game, 1, 1);
    tick_economy(state, catalog, ClockSource::game, 2 * day + 1, 2);
    CHECK(site.control == 2 && !site.patrolled);
    auto guard = recruit_member(state, candidate(2), 1, {}, 1);
    CHECK(assign_member(state, catalog, guard->id, Role::guard, home.id));
    tick_economy(state, catalog, ClockSource::game, 3 * day + 1, 3);
    CHECK(site.control == 2);
    guard->wage_per_day = 100000;
    tick_economy(state, catalog, ClockSource::game, 4 * day + 1, 4);
    CHECK(site.control == 1);
    guard->status = Status::downed;
    tick_economy(state, catalog, ClockSource::game, 5 * day + 1, 5);
    CHECK(site.control == 0);
    CHECK(patrol_reward(3) == 400 && patrol_reward(9999) == 800);
    state.respect = 3;
    CHECK(recruit_member(state, candidate(3), 1, {}, 2)->xp == 10);
    state.respect = 9999;
    CHECK(recruit_member(state, candidate(4), 1, {}, 2)->xp == 50);
}

void auto_hiring() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.target = candidate(7);
    game.entities[7] = EntityState::alive;
    Company company(game, folder.path);
    PhoneMenu menu;
    Seconds time = 100;
    auto select = [&](std::string_view label) {
        choose(menu, label);
        company.tick(++time);
        menu.sync(company);
    };
    menu.open(company);
    CHECK(menu.input(PhoneMenu::Button::right));
    CHECK(std::ranges::any_of(menu.rows(), [](const auto& row) {
        return row.label == "Hire for auto duty" && row.detail == "Bodyguard / -$100 net/day";
    }));
    CHECK(company.snapshot()->state.members.empty());
    select("Hire for auto duty");
    CHECK(company.snapshot()->state.members.at(1).auto_duty);
    CHECK(game.escorts.size() == 1);
    select("Riley 1");
    select("Lock current duty");
    CHECK(!company.snapshot()->state.members.at(1).auto_duty);
    select("Enable auto duty");
    select("Assign Bench");
    CHECK(!company.snapshot()->state.members.at(1).auto_duty && game.escorts.empty());
    select("Enable auto duty");
    CHECK(game.escorts.size() == 1);
    CHECK(company.shutdown());
}

void crew_equipment() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.target = candidate(7);
    game.target->equipped_weapon = 55;
    game.entities.emplace(7, EntityState::alive);
    Company company(game, folder.path);
    Seconds time = 1700000000;
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    auto tick = [&] { company.tick(++time); menu.sync(company); };
    auto select = [&](std::string_view label) { choose(menu, label); tick(); };
    menu.open(company);
    tick();
    CHECK(menu.input(Button::right));
    select("Hire bodyguard");
    select("Riley 1");
    select("Gear & vehicle");
    select("Duke 1922");
    CHECK(game.equipment.at(7).weapon == service_pistol && menu.rows().front().value == "Selected");
    select("Armor vest");
    select("Banshee");
    CHECK(game.equipment.at(7).car == banshee && game.equipment.at(7).vest);
    select("Copy my weapon");
    CHECK(menu.status() == "Equip a weapon first");
    select("Copy my car");
    CHECK(menu.status() == "Sit in the driver seat of a car");
    CHECK(game.equipment_changes == 3 && game.equipment.at(7).car == banshee);
    game.driven_model = 0xfe40cadba09f3e7dULL;
    game.selected_weapon = 0x81000011u;
    select("Copy my car");
    select("Copy my weapon");
    const CrewKit expected{game.selected_weapon, game.driven_model, true};
    CHECK(game.equipment.at(7) == expected && game.escorts.at(7) == 1);
    CHECK(menu.input(Button::back) && menu.rows().at(menu.selection()).label == "Gear & vehicle");
    tick();
    CHECK(game.equipment_changes == 5 && game.cash == 2000);
    select("Assign Bench");
    CHECK(game.escorts.empty() && game.equipment.empty());
    select("Gear & vehicle");
    select("Make bodyguard");
    CHECK(game.escorts.size() == 1 && game.equipment.begin()->second == expected);
    CHECK(menu.input(Button::back) && menu.input(Button::back));
    select("Hold position");
    CHECK(game.escorts.empty());
    select("Riley 1");
    select("Gear & vehicle");
    select("Resume escort");
    CHECK(game.escorts.size() == 1 && game.equipment_changes == 6);
    CHECK(menu.rows().back().label == "Convoy ready");
    CHECK(company.shutdown() && game.equipment.empty());
    Company restored(game, folder.path);
    restored.tick(++time);
    CHECK(game.equipment.size() == 1 && game.equipment.begin()->second == expected);
    CHECK(restored.snapshot()->state.members.at(1).weapon_loadout == std::vector<std::uint32_t>{55});
    menu.open(restored);
    CHECK(menu.input(Button::right));
    for (const auto label : {"Riley 1", "Gear & vehicle", "Ride with me", "Original weapon", "Armor vest"}) {
        choose(menu, label);
        restored.tick(++time);
        menu.sync(restored);
    }
    CHECK(game.equipment.begin()->second == CrewKit{} && restored.shutdown());
    // A real v4 record has no kit. It must keep its original weapon on migration.
    const auto path = folder.path / "data/company.json";
    auto legacy = std::string(std::istreambuf_iterator<char>(std::ifstream(path).rdbuf()), {});
    legacy.at(legacy.find("\"schema_version\": 7") + 18) = '4';
    const std::string duty = "\"auto_duty\": false,";
    CHECK(legacy.find(duty) != std::string::npos);
    legacy.erase(legacy.find(duty), duty.size());
    const auto start = legacy.find("\"kit\": {");
    CHECK(start != std::string::npos);
    legacy.erase(start, legacy.find("},", start) + 2 - start);
    std::ofstream(path, std::ios::trunc) << legacy;
    const auto migrated = load_company(path);
    CHECK(migrated.source == LoadSource::primary && migrated.state.members.at(1).kit == CrewKit{});
    CHECK(!migrated.state.members.at(1).auto_duty);
    CHECK(migrated.state.members.at(1).weapon_loadout.front() == 55);
}

void delayed_wallet() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.delayed = true;
    game.cash = 6000;
    Company company(game, folder.path);
    auto transfer = [&](Action action, Money amount, Seconds now) {
        Command cmd;
        cmd.action = action;
        cmd.amount = amount;
        CHECK(company.commands().push(cmd));
        company.tick(now);
    };
    auto settle = [&] { game.cash += game.unsettled; game.unsettled = 0; };
    transfer(Action::deposit, 5000, 100);
    CHECK(game.cash == 6000 && game.unsettled == -5000);
    CHECK(company.snapshot()->state.treasury == 5000 && company.snapshot()->wallet == 1000);
    transfer(Action::deposit, 5000, 101);
    CHECK(game.unsettled == -5000 && company.snapshot()->state.transactions.size() == 1);
    settle();
    transfer(Action::deposit, 1000, 102);
    CHECK(company.snapshot()->wallet == 0 && company.snapshot()->state.treasury == 6000);
    game.wallet_offline = true;
    company.tick(103);
    CHECK(company.snapshot()->wallet == 0);
    settle();
    game.wallet_offline = false;
    company.tick(104);
    game.cash = 19900;
    transfer(Action::withdraw, 101, 105);
    CHECK(game.unsettled == 0 && company.snapshot()->state.treasury == 6000);
    transfer(Action::withdraw, 100, 106);
    CHECK(game.unsettled == 100 && company.snapshot()->wallet == 20000);
    settle();
    company.tick(107);
    CHECK(company.shutdown());
    Company restored(game, folder.path);
    CHECK(restored.snapshot()->state.transactions.size() == 3 && restored.snapshot()->state.treasury == 5900);
    CHECK(restored.snapshot()->wallet == 20000);
}

void intermittent_wallet() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    Company company(game, folder.path);
    PhoneMenu menu;
    menu.open(company);
    auto tick = [&](Seconds now) { company.tick(now); menu.sync(company); };
    tick(100);
    choose(menu, "Deposit");
    const auto index = menu.selection();
    const auto snapshot = company.snapshot();
    game.wallet_offline = true;
    tick(101);
    CHECK(company.snapshot() == snapshot && menu.editing());
    CHECK(menu.input(PhoneMenu::Button::character, '5'));
    CHECK(menu.input(PhoneMenu::Button::select));
    tick(102);
    CHECK(game.cash == 2000 && company.snapshot()->state.treasury == 0);
    CHECK(menu.selection() == index && menu.rows()[index].label == "Deposit");
    CHECK(menu.rows()[index+1].label == "Withdraw");
    choose(menu, "Choose a first property");
    CHECK(menu.rows()[2].detail.find("Can fund") != std::string::npos);
    game.current_player.reset();
    tick(103);
    CHECK(menu.rows()[2].detail.find("Can fund") != std::string::npos);
    tick(108);
    CHECK(!company.snapshot()->wallet && menu.rows()[2].detail.find("Check wallet") != std::string::npos);
    game.current_player = Player{1, {1, 1, 1, 0}};
    game.wallet_offline = false;
    tick(109);
    CHECK(company.snapshot()->wallet == 2000);
    game.current_player->handle = 2;
    game.wallet_offline = true;
    tick(110);
    CHECK(!company.snapshot()->wallet);
    menu.open(company);
    CHECK(menu.rows()[index].label == "Deposit" && menu.rows()[index+1].label == "Withdraw");
    CHECK(company.shutdown());
}

void staged_purchase() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.cash = 20000;
    Company company(game, folder.path);
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    menu.open(company);
    Seconds time = 0;
    auto tick = [&] { company.tick(++time); menu.sync(company); };
    tick();
    choose(menu, "Choose a first property");
    choose(menu, "Palm Estate");
    for (int i = 0; i < 2; ++i) {
        choose(menu, "Deposit amount");
        CHECK(menu.editing());
        for (char c : std::string_view("20000")) CHECK(menu.input(Button::character, c));
        CHECK(menu.input(Button::select));
        tick();
        CHECK(game.cash == 0 && company.snapshot()->state.treasury == 20000 * (i + 1));
        CHECK(company.snapshot()->state.properties.empty());
        game.cash = 20000;
        tick();
    }
    choose(menu, "Deposit $10,000");
    tick();
    CHECK(game.cash == 10000 && company.snapshot()->state.treasury == 50000);
    choose(menu, "Buy $50,000");
    tick();
    CHECK(company.snapshot()->state.treasury == 0 && game.cash == 10000);
    CHECK(company.snapshot()->state.headquarters == "base-estate" && game.markers.size() == 8);
    CHECK(company.shutdown());
}

void outfit_capacity() {
    std::array<OutfitKey, outfit_limit> saved{};
    std::array<std::uint32_t, outfit_limit> worn{};
    for (std::size_t i = 0; i < saved.size(); ++i) {
        saved[i][0] = static_cast<std::uint8_t>(i + 1);
        saved[i][3] = 0xe8;
        saved[i][11] = 0xff;
        worn[i] = outfit_item(saved[i]);
    }
    CHECK(worn[0] == 0xe8000001u);
    CHECK(missing_pieces(saved, worn) == 0);
    worn.back() = 42;
    CHECK(missing_pieces(saved, worn) == 1);
    std::swap(worn.front(), worn.back());
    std::array<std::uint32_t, 54> layered{};
    std::ranges::copy(worn, layered.begin());
    layered[53] = outfit_item(saved.back());
    CHECK(missing_pieces(saved, layered) == 0);
    CHECK(missing_pieces(saved, std::span(layered).first(32)) == 1);
    layered[2] = 0;
    CHECK(missing_pieces(saved, std::span(layered).first(32)) == 2);
}

void conversation_range() {
    const Position origin{10, 10, 2, 0};
    CHECK(in_conversation_range(origin, 0, 1, {10, 12.5f, 2, 0}));
    CHECK(in_conversation_range(origin, -1, 0, {8, 10.4f, 2, 0}));
    CHECK(!in_conversation_range(origin, 0, 1, {10, 9, 2, 0}));
    CHECK(!in_conversation_range(origin, 0, 1, {11, 11, 2, 0}));
    CHECK(!in_conversation_range(origin, 0, 1, {10, 13, 2, 0}));
    CHECK(!in_conversation_range(origin, 0, 1, {10, 11, 4, 0}));
    CHECK(!in_conversation_range(origin, 0, 0, {10, 11, 2, 0}));
}

void known_entrances() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    const Position door{-2812.59f, -6321.16f, 4.34f, 0};
    game.doors = {door, door, {}};
    game.current_player->position = door;
    game.routes["route-1"] = {-2829.95f, -6319.1f, 6.45f, 0};
    Company company(game, folder.path);
    company.tick(100);
    CHECK(company.snapshot()->state.sites.size() == 1);
    CHECK(company.snapshot()->state.sites.at("entry-1") == door);
    CHECK(company.snapshot()->nearby.empty());
    CHECK(game.markers.size() == 9);
    game.current_player->position = {-2817.56f, -6319.35f, 4.36f, 0};
    game.current_player->indoors = game.current_player->exploring = true;
    Command listing;
    listing.action = Action::list_room;
    listing.text = "hideout";
    CHECK(company.commands().push(listing));
    company.tick(101);
    CHECK(company.shutdown());
    Company loaded(game, folder.path);
    CHECK(loaded.snapshot()->state.sites.size() == 1);
    CHECK(loaded.snapshot()->state.sites.begin()->first.starts_with("walkin-"));
}

void pedestrian_entrances() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.current_player->exploring = true;
    const Position outside{34, 20, 1, 0};
    game.routes["route-1"] = outside;
    Company company(game, folder.path);
    Command toggle;
    toggle.action = Action::settings;
    toggle.settings.route_blips = false;
    CHECK(company.commands().push(toggle));
    game.walkers = {{{1,2}, outside, 0}, {{3,4}, outside, 0}};
    company.tick(100);
    CHECK(company.snapshot()->nearby.empty() && game.markers.size() == 8);
    game.walkers = {{{1,2}, {35,20,1,0}, 7}, {{3,4}, {60,20,1,0}, 8}, {{1,3}, outside, 7}};
    company.tick(101);
    CHECK(company.snapshot()->state.sites.empty());
    game.walkers[0].interior = 8;
    company.tick(102);
    CHECK(company.snapshot()->state.sites.empty());
    game.walkers = {{{1,2}, outside, 0}};
    company.tick(103);
    game.walkers[0].interior = 7;
    game.walkers[0].position.x += 2;
    company.tick(104);
    company.tick(105);
    CHECK(company.snapshot()->state.sites.at("entry-1") == outside && game.markers.size() == 9);
    CHECK(company.shutdown());
    const auto saved = load_company(folder.path / "data/company.json");
    CHECK(!saved.state.settings.route_blips && saved.state.sites.at("entry-1") == outside);
}

void automatic_walk_ins() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    Company company(game, folder.path);
    auto& player = *game.current_player;
    player.exploring = true;
    player.position = {100, 100, 5, 0};
    const Position destination{150, 100, 5, 0};
    game.routes = {{"route-1", destination}, {"route-2", {}}, {"route-3", {800, 100, 5, 0}}};
    company.tick(100);
    CHECK(company.snapshot()->nearby.size() == 1 && game.markers.size() == 8);
    CHECK(company.snapshot()->state.sites.empty());
    PhoneMenu menu;
    menu.open(company);
    choose(menu, "Choose a first property");
    choose(menu, "Walk-in properties");
    choose(menu, "Possible walk-in 1");
    company.tick(101);
    CHECK(game.destination == destination);
    Command toggle;
    toggle.action = Action::settings;
    toggle.settings.entrance_blips = false;
    CHECK(company.commands().push(toggle));
    company.tick(102);
    CHECK(game.markers.size() == 8 && company.snapshot()->nearby.empty());
    toggle.settings.entrance_blips = true;
    CHECK(company.commands().push(toggle));
    player.position = destination;
    for (int n = 2; n <= 16; ++n)
        game.routes["route-" + std::to_string(n)] = {150.f + n * 2.f, 100, 5, 0};
    company.tick(103);
    CHECK(company.snapshot()->nearby.size() == 16 && game.markers.size() == 8);
    game.routes = {{"route-1", destination}};
    player.indoors = true;
    company.tick(104);
    company.tick(105);
    CHECK(company.snapshot()->nearby.empty() && game.markers.size() == 9);
    CHECK(company.snapshot()->state.sites.size() == 1);
    CHECK(company.shutdown());
}

void visited_entrances() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    Company company(game, folder.path);
    auto& player = *game.current_player;
    player.exploring = true;
    const Position entrance{101, 202, 5, 0};
    player.position = entrance;
    company.tick(100);
    player.indoors = true;
    player.position.x += 40;
    company.tick(101);
    company.tick(102);
    CHECK(company.snapshot()->state.sites.empty());
    player.indoors = false;
    player.position = entrance;
    company.tick(103);
    player.indoors = true;
    player.position.x += 2;
    company.tick(104);
    CHECK(company.snapshot()->state.sites.empty());
    company.tick(105);
    CHECK(company.snapshot()->state.sites.at("entry-1") == entrance);
    CHECK(game.markers.size() == 9 && company.shutdown());
    Company resumed(game, folder.path);
    resumed.tick(106);
    CHECK(game.markers.size() == 9);
    auto settings = resumed.snapshot()->state.settings;
    settings.sale_blips = false;
    Command filter;
    filter.action = Action::settings;
    filter.settings = settings;
    CHECK(resumed.commands().push(filter));
    resumed.tick(106);
    CHECK(game.markers.size() == 1 && game.markers.begin()->second.position == entrance);
    filter.settings.entrance_blips = false;
    CHECK(resumed.commands().push(filter));
    resumed.tick(106);
    CHECK(game.markers.empty());
    filter.settings.entrance_blips = filter.settings.sale_blips = true;
    CHECK(resumed.commands().push(filter));
    resumed.tick(106);
    PhoneMenu menu;
    menu.open(resumed);
    choose(menu, "Choose a first property");
    choose(menu, "Walk-in properties");
    choose(menu, "Walk-in 1");
    resumed.tick(107);
    menu.sync(resumed);
    CHECK(game.destination == entrance);
    choose(menu, "List hideout");
    resumed.tick(108);
    CHECK(game.markers.size() == 9 && !resumed.snapshot()->state.sites.contains("entry-1"));
    CHECK(resumed.shutdown());
}

void property_sales() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    const auto file = folder.path / "data/company.json";
    auto def = walk_in_site(false, 1, {200, 320, 10, 0});
    Catalog catalog{{def.id, def}};
    CompanyState state;
    state.sites[def.id] = def.coords;
    state.treasury = 3000;
    CHECK(buy_property(state, def, 1) && upgrade_property(state, def, 2));
    CHECK(state.treasury == 0 && sale_price(def, 2) == 1500);
    CHECK(recruit_member(state, candidate(7), 1, {}, 1));
    CHECK(recruit_member(state, candidate(8), 1, {}, 2));
    CHECK(assign_member(state, catalog, 1, Role::manager, def.id));
    CHECK(assign_member(state, catalog, 2, Role::guard, def.id));
    state.members.at(2).auto_duty = true;
    state.patrol = {def.id, "laundromat", 0};
    save_company(file, state);
    MockGameBackend game;
    Company company(game, folder.path);
    PhoneMenu menu;
    Seconds time = 1700000000;
    auto tick = [&] { company.tick(++time); menu.sync(company); };
    auto select = [&](std::string_view label) { choose(menu, label); tick(); };
    menu.open(company);
    tick();
    Command sale;
    sale.action = Action::sell;
    sale.property = def.id;
    sale.amount = 1500;
    CHECK(company.commands().push(sale));
    tick();
    CHECK(company.snapshot()->state.treasury == 0 && company.snapshot()->state.headquarters == def.id);
    CHECK(company.commands().push(Command{Action::cancel_patrol}));
    tick();
    sale.amount = 99999;
    CHECK(company.commands().push(sale));
    tick();
    CHECK(company.snapshot()->state.treasury == 0);
    select(def.name);
    select("Sell property");
    CHECK(menu.selection() == 0 && menu.rows().front().label == "Keep property");
    select("Keep property");
    CHECK(company.snapshot()->state.headquarters == def.id);
    select("Sell property");
    select("Confirm sale");
    const auto saved = load_company(file);
    CHECK(saved.source == LoadSource::primary && saved.state.headquarters.empty());
    CHECK(saved.state.treasury == 1500 && saved.state.transactions.back().amount == 1500);
    CHECK(saved.state.members.at(1).role == Role::bench && saved.state.members.at(2).auto_duty);
    CHECK(saved.state.members.at(1).assigned_property_id.empty() && saved.state.members.at(2).assigned_property_id.empty());
    CHECK(!saved.state.properties.contains(def.id) && saved.state.sites.at(def.id) == def.coords);
    CHECK(std::ranges::any_of(game.markers, [&](const auto& pin) {
        return pin.second.position == def.coords && pin.second.style == MarkerStyle::for_sale;
    }));
    sale.amount = 1500;
    CHECK(company.commands().push(sale));
    tick();
    CHECK(company.snapshot()->state.treasury == 1500);
    select("Buy $1,500");
    CHECK(company.snapshot()->state.treasury == 0 && company.snapshot()->state.properties.at(def.id).level == 1);
    CHECK(company.shutdown());
}

void walk_in_listings() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.cash = 3000;
    const Position entrance{350, 240, 15, 0};
    game.current_player->position = entrance;
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    Seconds time = 1700000000;
    auto select = [&](Company& company, std::string_view label) {
        choose(menu, label);
        company.tick(++time);
        menu.sync(company);
    };
    {
        Company company(game, folder.path);
        menu.open(company);
        select(company, "Choose a first property");
        select(company, "Walk-in properties");
        select(company, "List business");
        CHECK(company.snapshot()->catalog.size() == 8);
        game.current_player->indoors = true;
        select(company, "List business");
        CHECK(menu.context() == "Local Business 1");
        CHECK(menu.input(Button::back));
        select(company, "Walk-in properties");
        CHECK(menu.rows().front().detail == "View saved listing");
        select(company, "Local Business 1");
        CHECK(menu.context() == "Local Business 1");
        CHECK(game.cash == 3000 && company.snapshot()->state.treasury == 0);
        CHECK(std::ranges::any_of(game.markers, [&](const auto& pin) {
            return pin.second.position == entrance && pin.second.style == MarkerStyle::for_sale;
        }));
        CHECK(company.shutdown());
    }
    game.current_player->position.x += 120;
    game.current_player->indoors = false;
    Company loaded(game, folder.path);
    menu.open(loaded);
    select(loaded, "Choose a first property");
    select(loaded, "Local Business 1");
    select(loaded, "Set waypoint");
    CHECK(game.destination == entrance);
    Command move;
    move.action = Action::place;
    move.property = "walkin-shop-1";
    CHECK(loaded.commands().push(move));
    loaded.tick(++time);
    CHECK(loaded.snapshot()->catalog.at(move.property).coords == entrance);
    select(loaded, "Deposit $3,000");
    select(loaded, "Buy $3,000");
    CHECK(game.cash == 0 && loaded.snapshot()->state.properties.at(move.property).owned);
    move.action = Action::remove_listing;
    CHECK(loaded.commands().push(move));
    loaded.tick(++time);
    CHECK(loaded.snapshot()->catalog.contains(move.property));
    CHECK(menu.input(Button::back));
    game.current_player->indoors = true;
    game.current_player->position = entrance;
    select(loaded, "Walk-in properties");
    CHECK(menu.rows().front().detail == "Manage this property");
    game.current_player->position.x += 120;
    loaded.tick(++time);
    menu.sync(loaded);
    CHECK(menu.rows().front().label == "Interior detected");
    select(loaded, "List hideout");
    CHECK(game.markers.size() == 10);
    select(loaded, "Remove listing");
    CHECK(game.markers.size() == 9 && loaded.snapshot()->catalog.size() == 9);
    CHECK(load_company(folder.path / "data/company.json").state.sites.size() == 1);
    CHECK(loaded.shutdown());
}

void walk_in_properties() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    game.cash = 6000;
    game.current_player->position = {305, 230, 15, 0};
    const auto home = game.current_player->position;
    CompanyState initial;
    auto* volunteer = recruit_member(initial, candidate(7), 1, {}, 1);
    volunteer->auto_duty = true;
    volunteer->xp = 80;
    save_company(folder.path / "data/company.json", initial);
    Company company(game, folder.path);
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    Seconds time = 1700000000;
    auto tick = [&] { company.tick(++time); menu.sync(company); };
    auto select = [&](std::string_view label) { choose(menu, label); tick(); };
    menu.open(company);
    tick();
    select("Choose a first property");
    select("Walk-in properties");
    select("Deposit $1,500");
    select("Buy hideout");
    CHECK(company.snapshot()->state.treasury == 1500 && company.snapshot()->catalog.size() == 8);
    game.current_player->indoors = true;
    select("Buy business");
    CHECK(menu.rows().front().label == "Interior detected");
    CHECK(company.snapshot()->state.treasury == 1500);
    select("Buy hideout");
    CHECK(company.snapshot()->state.headquarters == "walkin-base-1" && game.markers.size() == 9);
    select("Set waypoint");
    CHECK(game.destination == home);
    game.current_player->indoors = false;
    select("Work a shift");
    CHECK(company.snapshot()->state.treasury == 0);
    game.current_player->indoors = true;
    game.current_player->position.x += 13;
    select("Work a shift");
    CHECK(company.snapshot()->state.treasury == 0);
    game.current_player->position = home;
    select("Work a shift");
    CHECK(company.snapshot()->state.treasury == 150);
    CHECK(company.snapshot()->state.members.at(1).rank == 2);
    Command repeat;
    repeat.action = Action::work_shift;
    repeat.property = "walkin-base-1";
    CHECK(company.commands().push(repeat));
    tick();
    CHECK(company.snapshot()->state.treasury == 150 && company.snapshot()->state.members.at(1).xp == 100);
    CHECK(menu.input(Button::back));
    select("Walk-in properties");
    CHECK(menu.rows().at(1).label == "Shift complete");
    CHECK(std::ranges::none_of(menu.rows(), [](const auto& row) { return row.label == "Buy business"; }));
    game.current_player->position.x += 50;
    tick();
    select("Deposit $2,850");
    CHECK(company.snapshot()->state.treasury == 3000 && game.markers.size() == 9);
    select("Buy business");
    CHECK(company.snapshot()->state.treasury == 0 && game.markers.size() == 10);
    CHECK(company.shutdown());
    Company resumed(game, folder.path);
    resumed.tick(++time);
    CHECK(resumed.snapshot()->catalog.at("walkin-base-1").coords == home);
    CHECK(resumed.snapshot()->catalog.at("walkin-shop-2").coords == game.current_player->position);
    CHECK(resumed.snapshot()->state.properties.at("walkin-base-1").shift_done);
    game.current_player->position = home;
    CHECK(resumed.commands().push(repeat));
    resumed.tick(++time);
    CHECK(resumed.snapshot()->state.treasury == 0);
    *game.clock += day;
    resumed.tick(++time);
    CHECK(!resumed.snapshot()->state.properties.at("walkin-base-1").shift_done);
    CHECK(resumed.shutdown());
}

void fixed_sites_and_controller() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << starter_catalog;
    MockGameBackend game;
    Company company(game, folder.path);
    PhoneMenu menu;
    using Button = PhoneMenu::Button;
    Seconds time = 1700000000;
    auto tick = [&] {
        company.tick(++time);
        menu.sync(company);
    };
    auto select = [&](std::string_view label) {
        choose(menu, label);
        tick();
    };
    menu.open(company);
    tick();
    CHECK(game.markers.size() == 8);
    CHECK(std::ranges::any_of(game.markers, [](const auto& pin) {
        return pin.second.style == MarkerStyle::for_sale && pin.second.label == "Coin Laundry | For sale $1,000";
    }));
    const auto catalog = company.snapshot()->catalog;
    for (const auto& [id, def] : catalog) {
        CHECK(def.coords_verified && valid_site(def.coords));
        for (const auto& [other, site] : catalog)
            if (id != other) CHECK(distance_squared(def.coords, site.coords) >= 100);
    }
    select("Choose a first property");
    CHECK(menu.rows().at(2).label == "Coin Laundry");
    select("Coin Laundry");
    CHECK(std::ranges::none_of(menu.rows(), [](const auto& row) { return row.label == "Set entrance here"; }));
    select("Set waypoint");
    CHECK(game.destination == catalog.at("laundromat").coords);
    select("Deposit $1,000");
    CHECK(game.cash == 1000 && company.snapshot()->state.treasury == 1000);
    select("Buy $1,000");
    CHECK(company.snapshot()->state.treasury == 0 && game.markers.size() == 8);
    select("Make headquarters");
    select("Upgrade $1,000");
    CHECK(menu.status() == "Upgrade needs $1,000 more" && game.cash == 1000);
    game.target = candidate(7);
    game.entities[7] = EntityState::alive;
    select("Assign guard");
    select("Recruit a guard");
    CHECK(company.snapshot()->state.properties.at("laundromat").assigned_guard_ids == std::vector<MemberId>{1});
    CHECK(menu.rows().front().label == "Coin Laundry");
    CHECK(std::ranges::none_of(menu.rows(), [](const auto& row) { return row.label == "Assign guard"; }));
    CHECK(game.entities.empty());
    game.current_player->position = catalog.at("laundromat").coords;
    tick();
    CHECK(game.entities.size() == 1);
    menu.open(company);
    select("Deposit");
    CHECK(menu.editing() && menu.picker() == '0');
    CHECK(menu.wallet() == "$1,000" && menu.treasury() == "$0");
    CHECK(menu.input(Button::left) && menu.picker() == '9');
    CHECK(menu.input(Button::append) && menu.text() == "9");
    CHECK(menu.input(Button::erase) && menu.text().empty());
    CHECK(menu.input(Button::up) && menu.input(Button::right) && menu.input(Button::append));
    CHECK(menu.input(Button::select) && company.commands().pending());
    tick();
    CHECK(!company.commands().pending() && company.snapshot()->state.treasury == 1);
    CHECK(menu.input(Button::left));
    select("For sale pins");
    CHECK(game.markers.size() == 1 && game.markers.begin()->second.style == MarkerStyle::headquarters);
    const auto hq = game.markers.begin()->first;
    CHECK(game.markers.at(hq).label.starts_with("HQ | Coin Laundry | Level 1"));
    CHECK(menu.input(Button::left));
    select("For sale");
    select("Coin Laundry");
    select("Deposit $999");
    CHECK(game.cash == 0 && company.snapshot()->state.treasury == 1000);
    select("Upgrade $1,000");
    CHECK(game.markers.at(hq).label.starts_with("HQ | Coin Laundry | Level 2"));
    CHECK(company.snapshot()->state.treasury == 0);
    CHECK(company.shutdown() && game.markers.empty());
    Company reloaded(game, folder.path);
    reloaded.tick(++time);
    CHECK(reloaded.snapshot()->state.headquarters == "laundromat");
    CHECK(!reloaded.snapshot()->state.settings.sale_blips);
    CHECK(game.markers.size() == 1 && game.entities.size() == 1);
    menu.open(reloaded);
    CHECK(menu.input(Button::left));
    choose(menu, "For sale pins");
    reloaded.tick(++time);
    CHECK(game.markers.size() == 8);
    CHECK(reloaded.shutdown());
}

void bases_and_bodyguards() {
    TempDirectory folder;
    std::ofstream(folder.path / "properties.json") << custom_catalog();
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
    std::ofstream(folder.path / "properties.json") << custom_catalog();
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
                           std::pair{"walk-in properties", &walk_in_properties},
                           std::pair{"walk-in listings", &walk_in_listings},
                           std::pair{"property sales", &property_sales},
                           std::pair{"visited entrances", &visited_entrances},
                           std::pair{"automatic walk-ins", &automatic_walk_ins},
                           std::pair{"outfit capacity", &outfit_capacity},
                           std::pair{"conversation range", &conversation_range},
                           std::pair{"known entrances", &known_entrances},
                           std::pair{"pedestrian entrances", &pedestrian_entrances},
                           std::pair{"patrol playthrough", &patrol_playthrough}, std::pair{"turf payday", &turf_payday},
                           std::pair{"auto duty", &auto_duty}, std::pair{"auto hiring", &auto_hiring},
                           std::pair{"streaming", &streaming}, std::pair{"economy", &economy},
                           std::pair{"blips", &blips}, std::pair{"queue threads", &queue_threads},
                           std::pair{"company commands", &company_commands}, std::pair{"property sites", &property_sites},
                           std::pair{"phone playthrough", &phone_playthrough},
                           std::pair{"crew equipment", &crew_equipment},
                           std::pair{"fixed sites and controller", &fixed_sites_and_controller},
                           std::pair{"intermittent wallet", &intermittent_wallet},
                           std::pair{"delayed wallet", &delayed_wallet},
                           std::pair{"staged purchase", &staged_purchase},
                           std::pair{"bases and bodyguards", &bases_and_bodyguards}};
    int failures = 0;
    for (const auto& [name, run] : tests) {
        try { run(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failures; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    }
    return failures ? 1 : 0;
}
