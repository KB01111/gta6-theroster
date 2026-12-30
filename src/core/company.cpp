#include "core/company.h"
#include "core/property_engine.h"
#include "core/roster_engine.h"

#include <algorithm>
#include <stdexcept>

namespace shellco {
namespace {

const PropertyDef* nearby_property(const Catalog& catalog, const CompanyState& state, Position position) {
    const PropertyDef* nearest = nullptr;
    double best = 30 * 30;
    for (const auto& [id, def] : catalog) {
        const auto property = state.properties.find(id);
        if (!def.coords_verified || (property != state.properties.end() && property->second.owned)) continue;
        if (const auto distance = distance_squared(position, def.coords); distance < best) {
            nearest = &def;
            best = distance;
        }
    }
    return nearest;
}

}

Company::Company(IGameBackend& game, const std::filesystem::path& mod)
    : game_(game), save_path_(mod / "data" / "company.json"), draft_path_(mod / "data" / "properties_draft.json") {
    auto loaded = load_company(save_path_);
    if (loaded.source == LoadSource::backup) game_.warn("Loaded company backup: " + loaded.primary_error);
    state_ = std::move(loaded.state);
    try { catalog_ = load_catalog(mod / "properties.json"); }
    catch (const std::exception& e) { game_.warn(std::string("Property catalog unavailable: ") + e.what()); }
    for (int n = 1; n <= walk_in_limit; ++n) {
        for (bool business : {false, true}) {
            const auto def = walk_in_site(business, n, {});
            if (state_.sites.contains(def.id))
                catalog_.emplace(def.id, def);
        }
    }
    for (const auto& [id, site] : state_.sites) {
        if (auto found = catalog_.find(id); found != catalog_.end()) {
            found->second.coords = site;
            found->second.coords_verified = true;
        }
    }
    dirty_ = loaded.source != LoadSource::primary;
    for (const auto& door : game_.known_entrances())
        if (valid_site(door) && remember_entrance(door, false)) dirty_ = true;
    const auto cash = game_.player_cash();
    if (cash && *cash >= 0) wallet_ = cash;
    publish();
}

void Company::publish() {
    snapshot_.store(std::make_shared<const Snapshot>(Snapshot{state_, catalog_, project_day(state_, catalog_), wallet_,
        result_, indoors_, current_walk_in_, hire_, nearby_}));
}

bool Company::refresh_wallet(EntityHandle player, Seconds now) {
    const auto previous = wallet_;
    if (player && wallet_owner_ && player != wallet_owner_) {
        wallet_.reset();
        expected_wallet_.reset();
        last_wallet_read_.reset();
    }
    if (player) wallet_owner_ = player;
    const auto balance = player && !transfers_suspended_ ? game_.player_cash() : std::nullopt;
    if (expected_wallet_ && balance != expected_wallet_ && !transfers_suspended_ &&
        last_wallet_read_ && now >= *last_wallet_read_ && now - *last_wallet_read_ < 8) {
        return false;
    }
    expected_wallet_.reset();
    if (balance && *balance >= 0) {
        wallet_ = balance;
        last_wallet_read_ = now;
    } else if (transfers_suspended_ || !last_wallet_read_ || now < *last_wallet_read_ || now - *last_wallet_read_ >= 8) {
        wallet_.reset();
    }
    return previous != wallet_;
}

bool Company::save() noexcept {
    try {
        save_company(save_path_, state_);
        dirty_ = false;
        return true;
    } catch (const std::exception& e) {
        try { game_.warn(std::string("Company save failed: ") + e.what()); } catch (...) {}
    } catch (...) {
        try { game_.warn("Company save failed with an unknown error"); } catch (...) {}
    }
    return false;
}

void Company::run_transfer(const Command& command, EntityHandle player, Seconds now) {
    if (transfers_suspended_) throw std::runtime_error("Wallet transfers suspended after a failed rollback");
    if (expected_wallet_) {
        refresh_wallet(player, now);
        if (expected_wallet_) throw std::runtime_error("Waiting for the previous transfer");
    }
    if (!save()) throw std::runtime_error("Wallet unchanged because company storage is unavailable");
    auto next = state_;
    const bool deposit = command.action == Action::deposit;
    if (command.amount <= 0 || command.amount > transfer_limit) throw std::runtime_error("Invalid transfer amount");
    const auto delta = deposit ? command.amount : -command.amount;
    const std::string message = std::string(deposit ? "Deposited $" : "Withdrew $") + std::to_string(command.amount);
    add_activity(next, now, message);
    std::optional<Money> expected;
    try {
        expected = transfer_cash(next, game_, command.amount, deposit);
        if (!expected) {
            const auto cash = game_.player_cash();
            if (!cash) throw std::runtime_error("Wallet busy. Try again.");
            if (deposit && *cash < command.amount) throw std::runtime_error("Insufficient wallet funds");
            if (!deposit && state_.treasury < command.amount) throw std::runtime_error("Insufficient company funds");
            if (!deposit && *cash > wallet_limit - command.amount) throw std::runtime_error("Wallet limit is $20,000");
            throw std::runtime_error("Wallet transfer declined");
        }
    } catch (const CashUncertain&) {
        transfers_suspended_ = true;
        throw;
    }
    try {
        record_balance(next, now, delta, message);
        save_company(save_path_, next);
    } catch (...) {
        bool reversed = false;
        try { reversed = game_.change_player_cash(delta); } catch (...) {}
        if (!reversed) {
            // The game accepted the transfer. Keep the corresponding balance and retry saving it.
            state_ = std::move(next);
            dirty_ = true;
            transfers_suspended_ = true;
            game_.warn("Wallet rollback failed; transfer kept and further wallet transfers suspended");
        }
        throw;
    }
    state_ = std::move(next);
    // Show the accepted amount immediately. Block another transfer against
    // stale funds while the game's wallet catches up, without pausing input.
    wallet_owner_ = player;
    last_wallet_read_ = now;
    wallet_ = expected_wallet_ = expected;
    result_ = message;
}

std::string Company::mutate(CompanyState& next, const Command& command, const Player& player, Seconds now) {
    const auto found = catalog_.find(command.property);
    const auto* def = found != catalog_.end() ? &found->second : nullptr;
    switch (command.action) {
    case Action::name_gang:
        if (!valid_member_name(command.text)) throw std::runtime_error("Enter a gang name");
        next.name = command.text;
        add_activity(next, now, "Gang renamed to " + next.name);
        return "Gang name saved";
    case Action::start_patrol: {
        const auto site = next.properties.find(command.property);
        if (!next.patrol.home.empty()) throw std::runtime_error("Finish the current patrol first");
        if (!def || !def->coords_verified || site == next.properties.end() || !site->second.owned)
            throw std::runtime_error("Choose an owned site");
        if (site->second.patrolled) throw std::runtime_error("Patrol again after payday");
        const auto* stop = patrol_checkpoint(catalog_, *def, next.respect);
        if (!stop) throw std::runtime_error("Place another site at least 100 m away");
        next.patrol = {def->id, stop->id, 0};
        dispatch_crew(next, catalog_, now);
        if (std::ranges::none_of(next.members, [](const auto& pair) {
                return pair.second.role == Role::squad && pair.second.status == Status::active;
            })) throw std::runtime_error("Hire a bodyguard or free an auto recruit");
        next.settings.squad_follow = true;
        auto message = "Meet your crew at " + def->name;
        add_activity(next, now, message);
        return message;
    }
    case Action::cancel_patrol:
        if (next.patrol.home.empty()) throw std::runtime_error("No active patrol");
        next.patrol = {};
        add_activity(next, now, "Patrol cancelled");
        return "Patrol cancelled";
    case Action::toggle_follow:
        next.settings.squad_follow = !next.settings.squad_follow;
        return next.settings.squad_follow ? "Bodyguards following" : "Bodyguards holding position";
    case Action::set_headquarters: {
        const auto property = next.properties.find(command.property);
        if (!def || !def->coords_verified || property == next.properties.end() || !property->second.owned)
            throw std::runtime_error("Buy this property before making it HQ");
        next.headquarters = def->id;
        auto message = "Base of operations: " + def->name;
        add_activity(next, now, message);
        return message;
    }
    case Action::buy_nearby:
        def = nearby_property(catalog_, next, player.position);
        if (!def) throw std::runtime_error("No property for sale within 30 m");
        [[fallthrough]];
    case Action::buy:
        if (def && next.treasury < def->purchase_price) throw std::runtime_error("Deposit $" +
            std::to_string(def->purchase_price - next.treasury) + " more at HQ");
        if (def && buy_property(next, *def, now)) return "Purchased " + def->name;
        break;
    case Action::buy_base_here:
    case Action::place: {
        const auto property = next.properties.find(command.property);
        if (!def || def->id.starts_with("walkin-") || (def->coords_verified && !next.sites.contains(def->id)) ||
            (property != next.properties.end() && property->second.owned))
            throw std::runtime_error("This entrance is fixed");
        if (!valid_site(player.position)) throw std::runtime_error("Invalid entrance position");
        for (const auto& [id, site] : catalog_) {
            if (id != def->id && site.coords_verified && distance_squared(site.coords, player.position) < 100)
                throw std::runtime_error("Choose a site at least 10 m away");
        }
        next.sites[def->id] = player.position;
        if (command.action == Action::buy_base_here) {
            if (def->category != Category::hideout || def->coords_verified) throw std::runtime_error("Choose an unplaced base");
            auto base = *def;
            base.coords = player.position;
            base.coords_verified = true;
            if (!buy_property(next, base, now)) throw std::runtime_error("Deposit more funds at HQ");
            return (next.headquarters == base.id ? "New HQ: " : "Purchased ") + base.name;
        }
        auto message = "Set entrance for " + def->name;
        add_activity(next, now, message);
        return message;
    }
    case Action::sell: {
        const auto site = next.properties.find(command.property);
        if (!def || site == next.properties.end() || !site->second.owned)
            throw std::runtime_error("Property no longer owned");
        if (next.patrol.home == def->id || next.patrol.checkpoint == def->id)
            throw std::runtime_error("Finish or cancel the patrol first");
        const auto amount = sale_price(*def, site->second.level);
        if (amount != command.amount) throw std::runtime_error("Recheck the sale price");
        if (next.treasury > balance_limit - amount) throw std::runtime_error("Treasury full");
        for (auto& [id, member] : next.members) {
            if (member.assigned_property_id != def->id) continue;
            member.assigned_property_id.clear();
            member.role = Role::bench;
        }
        next.properties.erase(site);
        if (next.headquarters == def->id) next.headquarters.clear();
        next.treasury += amount;
        record_balance(next, now, amount, "Sold " + def->name);
        auto message = "Sold " + def->name + " / +" + dollars(amount);
        add_activity(next, now, message);
        return message;
    }
    case Action::work_shift: {
        if (!def || !def->coords_verified || !next.properties.contains(def->id) || !next.properties.at(def->id).owned)
            throw std::runtime_error("Buy the site first");
        auto& site = next.properties.at(def->id);
        if (site.shift_done) throw std::runtime_error("Next shift after payday");
        if (!valid_site(player.position) || distance_squared(player.position, def->coords) > 144)
            throw std::runtime_error("Get within 12 m of the pin");
        if (def->id.starts_with("walkin-") && !player.indoors) throw std::runtime_error("Go inside on foot first");
        const Money reward = 150 * site.level;
        if (next.treasury > balance_limit - reward) throw std::runtime_error("Treasury full");
        site.shift_done = true;
        next.treasury += reward;
        for (auto& [id, member] : next.members)
            if (member.status == Status::active && member.assigned_property_id == def->id)
                earn_xp(next, member, 20, now);
        record_balance(next, now, reward, "Shift / " + def->name);
        add_activity(next, now, def->name + " shift +" + dollars(reward));
        return "Shift complete / +" + dollars(reward);
    }
    case Action::upgrade:
        if (def) {
            const auto site = next.properties.find(def->id);
            if (site == next.properties.end() || !site->second.owned) throw std::runtime_error("Buy the site first");
            if (site->second.level >= def->max_level) throw std::runtime_error("Already at maximum level");
            const auto need = upgrade_cost(*def, site->second.level) - next.treasury;
            if (need > 0) throw std::runtime_error("Upgrade needs " + dollars(need) + " more");
        }
        if (def && upgrade_property(next, *def, now)) return "Upgraded " + def->name;
        break;
    case Action::racket:
        if (def && select_racket(next, *def, command.text, now)) return "Racket updated";
        break;
    case Action::toggle_auto: {
        if (!next.members.contains(command.member)) throw std::runtime_error("Crew member unavailable");
        auto& member = next.members.at(command.member);
        if (member.status == Status::dead) throw std::runtime_error("Crew member unavailable");
        member.auto_duty = !member.auto_duty;
        auto message = member.name + (member.auto_duty ? " on auto duty" : " keeping current orders");
        add_activity(next, now, message);
        return message;
    }
    case Action::assign:
        if (assign_member(next, catalog_, command.member, command.role, command.property)) return "Crew assignment updated";
        break;
    case Action::call_bodyguard: {
        const auto member = next.members.find(command.member);
        if (member == next.members.end() || member->second.status != Status::active)
            throw std::runtime_error("Bodyguard unavailable");
        if (!assign_member(next, catalog_, command.member, Role::squad, {}))
            throw std::runtime_error("Bodyguard limit reached");
        next.settings.squad_follow = true;
        auto message = member->second.name + " assigned to follow";
        add_activity(next, now, message);
        return message;
    }
    case Action::issue_pistol:
    case Action::copy_weapon:
    case Action::original_weapon:
    case Action::toggle_vest:
    case Action::assign_banshee:
    case Action::copy_car:
    case Action::ride_along: {
        const auto it = next.members.find(command.member);
        if (it == next.members.end() || it->second.status == Status::dead)
            throw std::runtime_error("Crew member unavailable");
        auto& kit = it->second.kit;
        std::string choice;
        switch (command.action) {
        case Action::issue_pistol:
            kit.weapon = service_pistol;
            choice = "Duke 1922";
            break;
        case Action::copy_weapon:
            kit.weapon = game_.player_weapon();
            if (!kit.weapon) throw std::runtime_error("Equip a weapon first");
            choice = "Your weapon type";
            break;
        case Action::original_weapon:
            kit.weapon = 0;
            choice = "Original weapon";
            break;
        case Action::toggle_vest:
            kit.vest = !kit.vest;
            choice = kit.vest ? "Armor vest" : "Original armor";
            break;
        case Action::assign_banshee:
            kit.car = banshee;
            choice = "Banshee escort";
            break;
        case Action::copy_car:
            kit.car = game_.player_car();
            if (!kit.car) throw std::runtime_error("Sit in the driver seat of a car");
            choice = "Matching escort car";
            break;
        case Action::ride_along:
            kit.car = 0;
            choice = "Ride with you";
            break;
        default: break;
        }
        auto message = it->second.name + " / " + choice + " saved";
        add_activity(next, now, message);
        return message;
    }
    case Action::rename:
        if (auto member = next.members.find(command.member); member != next.members.end() && valid_member_name(command.text)) {
            member->second.name = command.text;
            return "Crew member renamed";
        }
        break;
    case Action::wage: {
        auto member = next.members.find(command.member);
        if (member == next.members.end() || member->second.status == Status::dead ||
            command.amount <= 0 || command.amount > unit_price_limit) throw std::runtime_error("Invalid daily wage");
        member->second.wage_per_day = command.amount;
        auto message = member->second.name + " earns $" + std::to_string(command.amount) + " / day";
        add_activity(next, now, message);
        return message;
    }
    case Action::dismiss:
        if (dismiss_member(next, command.member)) return "Crew member dismissed";
        break;
    case Action::settings:
        if (valid_settings(command.settings) && command.settings.max_active_squad >= squad_size(next)) {
            next.settings = command.settings;
            return "Settings saved";
        }
        break;
    default:
        break;
    }
    throw std::runtime_error("Action declined. Check funds, ownership, slots, and verified coordinates.");
}

FocusTarget Company::interaction_target() {
    const auto handle = game_.interaction_target();
    if (!handle) return {};
    for (const auto& [id, member] : state_.members)
        if (streamer_.handle(id) == handle) return {handle, id};
    return {handle, 0};
}

void Company::execute(const Command& command, const Player& player, Seconds now, Seconds game_time) {
    switch (command.action) {
    case Action::recruit_auto:
    case Action::recruit_bodyguard:
    case Action::recruit: {
        auto next = state_;
        if (command.action == Action::recruit_bodyguard) {
            if (squad_size(next) >= next.settings.max_active_squad) throw std::runtime_error("Bodyguard limit reached");
            next.settings.squad_follow = true;
        }
        const auto known = streamer_.handles();
        const auto ped = game_.recruit_target(player, known, command.focus);
        if (command.focus && (!ped || ped->handle != command.focus))
            throw std::runtime_error("Target left / focus again");
        if (!ped) throw std::runtime_error("No eligible street pedestrian in reach");
        const auto member = recruit_member(next, *ped, player.handle, known, game_time);
        if (!member) throw std::runtime_error("Recruitment declined");
        const auto id = member->id;
        const bool post = command.role == Role::guard || command.role == Role::manager;
        if (post && !assign_member(next, catalog_, id, command.role, command.property))
            throw std::runtime_error("No open position at this property");
        if (command.action == Action::recruit_auto) {
            member->auto_duty = true;
            dispatch_crew(next, catalog_, now);
        }
        const bool at_site = !member->assigned_property_id.empty();
        const auto message = "Recruited " + member->name + (at_site ?
            (member->role == Role::manager ? " to manage " : " to guard ") + catalog_.at(member->assigned_property_id).name :
            (member->role == Role::squad ? " as bodyguard" : " to bench"));
        add_activity(next, now, message);
        // A newly hired employee is standing near the player, not at their post.
        // Stream them at the actual entrance after the assignment is committed.
        auto initial = *member;
        if (at_site) {
            initial.role = Role::bench;
            initial.assigned_property_id.clear();
        }
        if (!streamer_.attach(initial, ped->handle, player, next.settings.squad_follow, game_)) {
            throw std::runtime_error("The host could not retain the recruit");
        }
        try { save_company(save_path_, next); }
        catch (...) { streamer_.detach(id, game_); throw; }
        if (command.focus) hire_ = {command.focus, id};
        state_ = std::move(next);
        dirty_ = false;
        result_ = message;
        return;
    }
    case Action::deposit:
    case Action::withdraw:
        run_transfer(command, player.handle, now);
        return;
    case Action::remove_listing: {
        const auto& id = command.property;
        if (!id.starts_with("walkin-") || !state_.sites.contains(id) || !catalog_.contains(id) ||
            (state_.properties.contains(id) && state_.properties.at(id).owned))
            throw std::runtime_error("Only unowned walk-ins can be removed");
        if (state_.patrol.checkpoint == id) throw std::runtime_error("Finish the patrol first");
        auto next = state_;
        next.sites.erase(id);
        next.properties.erase(id);
        save_company(save_path_, next);
        state_ = std::move(next);
        catalog_.erase(id);
        dirty_ = false;
        result_ = "Listing removed";
        return;
    }
    case Action::list_room:
    case Action::buy_room: {
        if (!player.indoors || !valid_site(player.position)) throw std::runtime_error("Enter an interior on foot off mission");
        const bool business = command.text == "business";
        if (!business && command.text != "hideout") throw std::runtime_error("Choose a property type");
        for (const auto& [id, site] : catalog_)
            if (id.starts_with("walkin-") && distance_squared(site.coords, player.position) < 625)
                throw std::runtime_error("Another walk-in is within 25 m");
        int n = 1;
        while (n <= walk_in_limit && (catalog_.contains(walk_in_site(false, n, {}).id) ||
                                     catalog_.contains(walk_in_site(true, n, {}).id))) ++n;
        if (n > walk_in_limit || catalog_.size() >= catalog_limit || state_.sites.size() >= catalog_limit ||
            state_.properties.size() >= catalog_limit) throw std::runtime_error("Property limit reached");
        const auto site = walk_in_site(business, n, player.position);
        auto next = state_;
        const bool buying = command.action == Action::buy_room;
        if (buying && !buy_property(next, site, now)) throw std::runtime_error("Deposit more funds first");
        std::erase_if(next.sites, [&](const auto& entry) {
            return entry.first.starts_with("entry-") && distance_squared(site.coords, entry.second) < 625;
        });
        next.sites[site.id] = site.coords;
        auto placed = catalog_;
        placed.emplace(site.id, site);
        if (buying) dispatch_crew(next, placed, now);
        save_company(save_path_, next);
        state_ = std::move(next);
        catalog_ = std::move(placed);
        dirty_ = false;
        result_ = (buying ? "Purchased " : "Listed ") + site.name;
        return;
    }
    case Action::capture:
        result_ = "Recorded " + capture_property(draft_path_, player.position, now);
        return;
    case Action::save:
        if (!save()) throw std::runtime_error("Save failed. See the mod log.");
        result_ = "Company saved";
        return;
    case Action::waypoint: {
        if (nearby_.contains(command.property)) {
            if (!game_.waypoint(nearby_.at(command.property))) throw std::runtime_error("Waypoint unavailable");
            result_ = "GPS to possible walk-in";
            return;
        }
        if (command.property.starts_with("entry-") && state_.sites.contains(command.property)) {
            if (!game_.waypoint(state_.sites.at(command.property))) throw std::runtime_error("Waypoint unavailable");
            result_ = "GPS to " + entrance_name(command.property);
            return;
        }
        const auto found = catalog_.find(command.property);
        if (found == catalog_.end() || !found->second.coords_verified || !game_.waypoint(found->second.coords)) {
            throw std::runtime_error("Waypoint unavailable");
        }
        result_ = "GPS to " + found->second.name;
        return;
    }
    case Action::status:
        result_ = state_.name + " | Treasury $" + std::to_string(state_.treasury) + " | Crew " + std::to_string(state_.members.size());
        return;
    default: {
        auto next = state_;
        auto result = mutate(next, command, player, now);
        if (command.action == Action::toggle_follow || command.action == Action::assign || command.action == Action::rename ||
            command.action == Action::dismiss || command.action == Action::settings) add_activity(next, now, result);
        if (command.action == Action::buy_base_here) {
            auto placed = catalog_;
            auto& base = placed.at(command.property);
            base.coords = next.sites.at(command.property);
            base.coords_verified = true;
            dispatch_crew(next, placed, now);
        } else {
            dispatch_crew(next, catalog_, now);
        }
        save_company(save_path_, next);
        if (command.action == Action::place || command.action == Action::buy_base_here) {
            auto& site = catalog_.at(command.property);
            site.coords = next.sites.at(command.property);
            site.coords_verified = true;
        }
        state_ = std::move(next);
        dirty_ = false;
        result_ = std::move(result);
        if (command.action == Action::start_patrol) game_.waypoint(catalog_.at(command.property).coords);
        return;
    }
    }
}

void Company::advance_patrol(const Player& player, Seconds now) {
    auto& run = state_.patrol;
    if (run.home.empty()) return;
    const auto home = catalog_.find(run.home);
    const auto stop = catalog_.find(run.checkpoint);
    if (home == catalog_.end() || stop == catalog_.end() || !home->second.coords_verified ||
        !stop->second.coords_verified || distance_squared(home->second.coords, stop->second.coords) < 100 * 100) {
        run = {};
        result_ = "Patrol cancelled. Route unavailable";
    } else {
        const auto& goal = catalog_.at(run.destination());
        if (!state_.settings.squad_follow || !valid_position(player.position) ||
            distance_squared(goal.coords, player.position) > 30 * 30) return;
        std::vector<MemberId> present;
        for (const auto& [id, member] : state_.members) {
            if (member.role == Role::squad && member.status == Status::active &&
                game_.near_player(streamer_.handle(id), player, 45)) present.push_back(id);
        }
        if (present.empty()) return;
        if (run.leg < 2) {
            ++run.leg;
            const auto& next = catalog_.at(run.destination());
            result_ = (run.leg == 1 ? "Patrol to " : "Return to ") + next.name;
            game_.waypoint(next.coords);
        } else {
            auto& site = state_.properties.at(run.home);
            site.patrolled = true;
            site.control = std::min(3, site.control + 1);
            const auto reward = std::min(balance_limit - state_.treasury, patrol_reward(state_.respect));
            state_.treasury += reward;
            state_.respect = std::min(9999, state_.respect + 1);
            record_balance(state_, now, reward, "Patrol / " + home->second.name);
            for (auto id : present) {
                auto& escort = state_.members.at(id);
                earn_xp(state_, escort, 25, now);
                escort.loyalty = std::min(100, escort.loyalty + 5);
            }
            result_ = "Patrol complete / " + dollars(reward) + " / Respect " + std::to_string(state_.respect);
            run = {};
        }
    }
    dispatch_crew(state_, catalog_, now);
    add_activity(state_, now, result_);
    dirty_ = true;
    save();
    game_.notify(result_);
    publish();
}

bool Company::discover_entrance(const Player& player, Seconds now) {
    if (!player.exploring || !valid_site(player.position)) {
        last_outside_.reset();
        doorway_.reset();
        return false;
    }
    if (!player.indoors) {
        last_outside_ = player;
        last_outside_time_ = now;
        doorway_.reset();
        return false;
    }
    if (!last_outside_ || last_outside_->handle != player.handle || now < last_outside_time_ ||
        now - last_outside_time_ > 4) return false;
    if (!doorway_) {
        if (distance_squared(player.position, last_outside_->position) <= 64)
            doorway_ = last_outside_->position;
        else last_outside_.reset();
        return false;
    }
    // Two indoor observations after an on-foot crossing exclude transient room hits.
    const auto entrance = *doorway_;
    last_outside_.reset();
    doorway_.reset();
    return distance_squared(player.position, entrance) <= 144 && remember_entrance(entrance);
}

bool Company::observe_pedestrians(const Player& player, Seconds now) {
    decltype(crossings_) next;
    bool added = false;
    if (player.exploring && !player.indoors && state_.settings.entrance_blips) {
        for (const auto& ped : game_.pedestrians()) {
            if (!valid_site(ped.position)) continue;
            if (!ped.interior) {
                next.emplace(ped.identity, Crossing{ped.position, 0, now});
                continue;
            }
            const auto prior = crossings_.find(ped.identity);
            if (prior == crossings_.end()) continue;
            const auto& crossing = prior->second;
            if (now < crossing.time || now - crossing.time > 4 ||
                distance_squared(crossing.outside, ped.position) > 64) continue;
            if (!crossing.room)
                next.emplace(ped.identity, Crossing{crossing.outside, ped.interior, crossing.time});
            else if (crossing.room == ped.interior && remember_entrance(crossing.outside)) added = true;
        }
    }
    crossings_.swap(next);
    return added;
}

bool Company::remember_entrance(Position entrance, bool announce) {
    if (state_.sites.size() >= catalog_limit - walk_in_limit) return false;
    for (const auto& [id, point] : state_.sites) {
        if (id.starts_with("entry-") && distance_squared(point, entrance) < 100) return false;
        if (id.starts_with("walkin-") && distance_squared(point, entrance) < 625) return false;
    }
    for (int n = 1; n <= 32; ++n) {
        const auto id = "entry-" + std::to_string(n);
        if (state_.sites.contains(id) || catalog_.contains(id)) continue;
        state_.sites.emplace(id, entrance);
        if (announce) game_.notify(entrance_name(id) + " discovered / Sites");
        return true;
    }
    return false;
}

void Company::tick(Seconds now) {
    if (quiesced_) return;
    auto commands = commands_.drain();
    hire_ = {};
    if (preparing_unload_ || std::ranges::any_of(commands, [](const auto& command) { return command.action == Action::prepare_unload; })) {
        preparing_unload_ = true;
        quiesced_ = shutdown();
        result_ = quiesced_ ? "World cleanup complete" : "Waiting for world cleanup";
        publish();
        return;
    }
    const auto player = game_.player();
    if (!player) {
        crossings_.clear();
        last_outside_.reset();
        doorway_.reset();
        if (refresh_wallet(0, now) || !commands.empty() || indoors_) {
            indoors_ = false;
            current_walk_in_.clear();
            result_ = "Waiting for a story player";
            if (!commands.empty()) game_.notify(result_);
            publish();
        }
        return;
    }
    auto clock = game_.game_time();
    if (!clock && !warned_clock_) {
        game_.warn("Game clock unavailable; paydays use wall-clock time");
        warned_clock_ = true;
    }
    const bool initial_dispatch = !dispatched_ && dispatch_crew(state_, catalog_, now);
    dispatched_ = true;
    const auto previous_source = state_.clock_source;
    const auto previous_payday = state_.last_payday;
    const auto payday = tick_economy(state_, catalog_, clock ? ClockSource::game : ClockSource::wall, clock.value_or(now), now);
    bool changed = initial_dispatch || previous_source != state_.clock_source || previous_payday != state_.last_payday;
    if (payday.cycles) game_.notify(state_.activity.back().message);
    if (recover_members(state_, now)) {
        game_.notify(state_.activity.back().message);
        dispatch_crew(state_, catalog_, now);
        changed = true;
    }
    if (discover_entrance(*player, now)) changed = true;
    if (observe_pedestrians(*player, now)) changed = true;
    dirty_ = dirty_ || changed;
    // Crossing a doorway changes the menu, not the persisted company.
    if (indoors_ != player->indoors) {
        indoors_ = player->indoors;
        changed = true;
    }
    for (const auto& command : commands) {
        try { execute(command, *player, now, clock.value_or(now)); }
        catch (const std::exception& e) { result_ = e.what(); }
        game_.notify(result_);
        changed = true;
    }
    std::string current;
    if (indoors_) {
        for (const auto& [id, point] : state_.sites) {
            if (id.starts_with("walkin-") && catalog_.contains(id) && distance_squared(point, player->position) <= 144) {
                current = id;
                break;
            }
        }
    }
    if (current != current_walk_in_) {
        current_walk_in_ = std::move(current);
        changed = true;
    }
    if (streamer_.reconcile(state_, catalog_, *player, now, game_)) {
        dispatch_crew(state_, catalog_, now);
        dirty_ = true;
        changed = true;
    }
    advance_patrol(*player, now);
    game_.maintain_roles(state_.settings.protect_player);
    auto markers = desired_markers(state_, catalog_, streamer_);
    auto routes = state_.settings.entrance_blips && state_.settings.route_blips ?
        game_.nearby_interiors() : std::map<std::string, Position>{};
    std::erase_if(routes, [&](const auto& route) {
        return !valid_site(route.second) || catalog_.contains(route.first) ||
            distance_squared(route.second, player->position) > 160 * 160 ||
            std::ranges::any_of(state_.sites, [&](const auto& site) {
                return (site.first.starts_with("entry-") || site.first.starts_with("walkin-")) &&
                    distance_squared(route.second, site.second) < 225;
            });
    });
    if (routes != nearby_) {
        nearby_ = std::move(routes);
        changed = true;
    }
    for (const auto& [id, point] : nearby_)
        markers.emplace("route/" + id, Marker{point, 0, MarkerStyle::front_business, "Possible walk-in " + id.substr(6)});
    blips_.reconcile(markers, game_);
    if (refresh_wallet(player->handle, now)) changed = true;
    if (changed) publish();
    if (dirty_ && (now < last_save_attempt_ || now - last_save_attempt_ >= 5)) {
        last_save_attempt_ = now;
        save();
    }
}

bool Company::shutdown() noexcept {
    bool markers = false, entities = false;
    try { markers = blips_.clear(game_); } catch (...) {}
    try { entities = streamer_.clear(game_); } catch (...) {}
    const auto saved = !dirty_ || save();
    return markers && entities && saved;
}

void Company::flush() noexcept { if (dirty_) save(); }

}
