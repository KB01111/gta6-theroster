#include "core/phone_menu.h"
#include "core/property_engine.h"
#include "core/roster_engine.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace shellco {
namespace {

constexpr std::array role_names{"Bodyguard", "Guard", "Manager", "Bench"};
constexpr std::array status_names{"Active", "Downed", "Dead"};
const char* yes(bool value) { return value ? "On" : "Off"; }
Command action(Action type) { Command command; command.action = type; return command; }

}

void PhoneMenu::open(Company& company) {
    queue_ = &company.commands();
    snapshot_ = company.snapshot();
    view_ = View::overview;
    owned_filter_ = false;
    pending_ = false;
    message_.clear();
    show(Page::list);
}

void PhoneMenu::interact(Company& company, FocusTarget target) {
    open(company);
    view_ = View::crew;
    focus_ = target.handle;
    show(target.member ? Page::equipment : Page::recruit, target.member);
}

void PhoneMenu::sync(const Company& company) {
    const auto next = company.snapshot();
    if (next == snapshot_) return;
    const auto previous = snapshot_;
    snapshot_ = next;
    if (pending_) message_ = next->result;
    const bool adding_site = pending_ && page_ == Page::walk_in && previous;
    const bool hired = pending_ && page_ == Page::recruit && next->hire.handle == focus_ &&
        next->state.members.contains(next->hire.member);
    pending_ = false;
    if (hired) return show(Page::equipment, next->hire.member);
    if ((page_ == Page::property || page_ == Page::sale) && !next->catalog.contains(property_)) return show(Page::list);
    if (page_ == Page::sale && (!next->state.properties.contains(property_) || !next->state.properties.at(property_).owned)) {
        owned_filter_ = false;
        return show(Page::property, 0, property_);
    }
    if (adding_site) {
        for (const auto& [id, def] : next->catalog)
            if (id.starts_with("walkin-") && !previous->catalog.contains(id)) {
                owned_filter_ = next->state.properties.contains(id) && next->state.properties.at(id).owned;
                return show(Page::property, 0, id);
            }
    }
    if ((page_ == Page::member || page_ == Page::equipment) && !snapshot_->state.members.contains(member_))
        return show(Page::list);
    if (page_ == Page::staff) {
        auto found = snapshot_->state.properties.find(property_);
        const auto def = snapshot_->catalog.find(property_);
        if (found != snapshot_->state.properties.end() && def != snapshot_->catalog.end()) {
            const auto& site = found->second;
            const bool full = pending_role_ == Role::manager ? site.manager_member_id != 0 :
                std::ssize(site.assigned_guard_ids) >= guard_slots(def->second, site.level);
            if (full) return show(Page::property, 0, property_);
        }
    }
    refresh();
}

void PhoneMenu::show(Page page, MemberId member, std::string property) {
    page_ = page;
    member_ = member;
    property_ = std::move(property);
    selection_ = 0;
    edit_.reset();
    refresh();
}

void PhoneMenu::add(std::string label, std::string detail, std::function<void()> run, int loyalty) {
    rows_.push_back({std::move(label), std::move(detail), std::move(run), loyalty, {}, {}});
}

void PhoneMenu::send(Command command) {
    pending_ = queue_ && queue_->push(std::move(command));
    message_ = pending_ ? "Queued" : "Company is busy";
}

void PhoneMenu::command(std::string label, Command cmd, std::string detail) {
    add(std::move(label), std::move(detail), [this, cmd = std::move(cmd)] { send(cmd); });
}

void PhoneMenu::start_edit(Command cmd, std::string prompt, std::string initial) {
    const bool words = cmd.action == Action::name_gang || cmd.action == Action::rename || cmd.action == Action::dismiss || cmd.action == Action::prepare_unload;
    alphabet_ = words ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz-0123456789" : "0123456789";
    picker_index_ = 0;
    edit_ = std::move(cmd);
    edit_prompt_ = std::move(prompt);
    edit_text_ = std::move(initial);
}

std::string PhoneMenu::treasury() const { return dollars(snapshot_->state.treasury); }
std::string PhoneMenu::wallet() const { return snapshot_->wallet ? dollars(*snapshot_->wallet) : "Checking"; }
std::string PhoneMenu::daily_net() const {
    const auto net = snapshot_->daily.net();
    return (net > 0 ? "+" : "") + dollars(net);
}

bool PhoneMenu::can_route() const {
    return !edit_ && selection_ < rows_.size() && !rows_[selection_].destination.empty();
}

std::string PhoneMenu::context() const {
    const auto& state = snapshot_->state;
    if (page_ == Page::gang) return state.name;
    if (page_ == Page::recruit) return "Street recruitment";
    if (page_ == Page::staff) return pending_role_ == Role::guard ? "Choose a guard" : "Choose a manager";
    if (page_ == Page::assign_property) return "Choose a posting";
    if (page_ == Page::ledger) return "Transactions";
    if (page_ == Page::bases) return "Bases";
    if (page_ == Page::walk_in) return "Walk-in properties";
    if (page_ == Page::sale) return "Sell " + snapshot_->catalog.at(property_).name;
    if (page_ == Page::property && snapshot_->catalog.contains(property_)) return snapshot_->catalog.at(property_).name;
    if ((page_ == Page::member || page_ == Page::equipment) && state.members.contains(member_))
        return state.members.at(member_).name;
    if (view_ == View::settings) return "Company settings";
    if (view_ == View::crew) return "Bodyguards  " + std::to_string(squad_size(state)) + " / " +
        std::to_string(state.settings.max_active_squad);
    if (view_ == View::properties) return owned_filter_ ? "Your properties" : "Property market";
    const auto hq = snapshot_->catalog.find(state.headquarters);
    return hq == snapshot_->catalog.end() ? "Company overview" : "HQ  /  " + hq->second.name;
}

void PhoneMenu::overview(const Snapshot& snapshot) {
    const auto& state = snapshot.state;
    const auto open_site = [this](const std::string& id) {
        view_ = View::properties;
        show(Page::property, 0, id);
    };
    if (page_ == Page::gang) {
        add("Name your gang", state.name, [this] { start_edit(action(Action::name_gang), "Gang name"); });
        const auto reward = patrol_reward(state.respect);
        add("Respect " + std::to_string(state.respect), dollars(reward) + " per patrol / " +
            (state.respect >= 15 ? "Top rate" : "+" + dollars(100) + " in " + std::to_string(3 - state.respect % 3) + " runs"));
        add("Recruiting bonus", "+" + std::to_string(10 * respect_tier(state.respect)) + " starting XP / +10 per 3 respect");
        const auto& run = state.patrol;
        if (!run.home.empty()) {
            auto route = action(Action::waypoint);
            route.property = run.destination();
            const auto goal = snapshot.catalog.find(route.property);
            if (goal != snapshot.catalog.end()) {
                constexpr std::array steps{"Meet at ", "Patrol to ", "Return to "};
                command(steps.at(run.leg) + goal->second.name, route, "Set GPS / Get within 30 m");
                rows_.back().destination = route.property;
            }
            if (!state.settings.squad_follow) command("Resume escort", action(Action::toggle_follow), "Patrol paused while holding");
            else add("Bring a bodyguard", "Keep an escort within 45 m");
            command("Cancel patrol", action(Action::cancel_patrol), "End without rewards");
            return;
        }
        bool owned = false;
        for (const auto& [id, site] : state.properties) {
            const auto found = snapshot.catalog.find(id);
            if (!site.owned || found == snapshot.catalog.end() || !found->second.coords_verified) continue;
            owned = true;
            const auto& def = found->second;
            const auto* stop = patrol_checkpoint(snapshot.catalog, def, state.respect);
            auto label = def.name + " / Turf " + std::to_string(site.control) + "/3";
            if (site.patrolled) add(label, "Complete / Resets on payday");
            else if (!stop) add(label, "Need a second site 100 m away");
            else {
                auto start = action(Action::start_patrol);
                start.property = id;
                command(label, start, "Start / Via " + stop->name + " and back");
            }
            rows_.back().destination = id;
        }
        if (!owned) add("Buy your first property", "Patrol routes start at owned sites");
        add("Patrol with a bodyguard", "Resumes follow / Auto crew can escort");
        add("Hold your turf", "+5% per level / Post a paid guard");
        add("Crew rewards", "Returning escorts gain 25 XP and 5 loyalty");
        return;
    }
    if (page_ == Page::bases) {
        for (const auto& [id, def] : snapshot.catalog) {
            const auto property = state.properties.find(id);
            const bool owned = property != state.properties.end() && property->second.owned;
            if (def.category != Category::hideout && !owned) continue;
            const auto slots = guard_slots(def, owned ? property->second.level : 1);
            const auto detail = owned ? (id == state.headquarters ? "Current HQ" : "Owned") : dollars(def.purchase_price);
            add(def.name, detail + " / " + std::to_string(slots) + " guard slots", [open_site, id] { open_site(id); });
            if (def.coords_verified) rows_.back().destination = id;
        }
        if (rows_.empty()) add("Buy a property in Sites");
        return;
    }
    if (page_ == Page::ledger) {
        for (auto it = state.transactions.rbegin(); it != state.transactions.rend(); ++it) {
            add(it->description, dollars(it->amount) + "   Balance " + dollars(it->balance));
        }
        if (rows_.empty()) add("No transactions yet");
        return;
    }
    const auto active = std::ranges::count_if(state.members, [](const auto& member) { return member.second.status == Status::active; });
    const bool first = std::ranges::none_of(state.properties, [](const auto& site) { return site.second.owned; });
    if (first) {
        add("Choose a first property", "Compare prices and set GPS", [this] {
            view_ = View::properties;
            owned_filter_ = false;
            show(Page::list);
        });
    }
    if (state.members.empty()) command("Hire bodyguard", action(Action::recruit_bodyguard), "Recruit someone nearby");
    add("Transactions", "Payroll, purchases and transfers", [this] { show(Page::ledger); });
    const auto base = snapshot.catalog.find(state.headquarters);
    if (base != snapshot.catalog.end() && base->second.coords_verified) {
        add(base->second.name, "Manage base of operations", [open_site, id = base->first] { open_site(id); });
        rows_.back().destination = base->first;
        auto waypoint = action(Action::waypoint);
        waypoint.property = base->first;
        command("Route to HQ", std::move(waypoint));
    }
    add("Browse bases", "Buy or change headquarters", [this] { show(Page::bases); });
    add("Active crew " + std::to_string(active), "Income " + dollars(snapshot.daily.income) + " / Costs " + dollars(snapshot.daily.upkeep + snapshot.daily.payroll),
        [this] { view_ = View::crew; show(Page::list); });
    add("Deposit", snapshot.wallet ? "Wallet " + dollars(*snapshot.wallet) : "Checking wallet",
        [this] { start_edit(action(Action::deposit), "Deposit amount"); });
    const Money room = snapshot.wallet ? std::max<Money>(0, wallet_limit - *snapshot.wallet) : 0;
    add("Withdraw", snapshot.wallet ? "Available " + dollars(std::min(state.treasury, room)) + " / Wallet " + dollars(*snapshot.wallet)
                                    : "Treasury " + dollars(state.treasury),
        [this] { start_edit(action(Action::withdraw), "Withdraw amount"); });
    add("Gang & turf", state.name + (state.patrol.home.empty() ? " / Respect " + std::to_string(state.respect) : " / Patrol active"),
        [this] { show(Page::gang); });
    for (auto it = state.activity.rbegin(); it != state.activity.rend() && it - state.activity.rbegin() < 5; ++it) add(it->message);
}

void PhoneMenu::crew(const Snapshot& snapshot) {
    const auto& state = snapshot.state;
    if (page_ == Page::recruit) {
        auto hire = action(Action::recruit_bodyguard);
        hire.focus = focus_;
        command("Recruit bodyguard", hire, "$100/day / Choose gear next");
        hire.action = Action::recruit_auto;
        command("Recruit for auto duty", hire, "$100/day / Auto assignment");
        add("Stay within 5 m", "Only the selected person can join");
        return;
    }
    if (page_ == Page::assign_property) {
        for (const auto& [id, def] : snapshot.catalog) {
            const auto p = state.properties.find(id);
            if (p == state.properties.end() || !p->second.owned || !def.coords_verified) continue;
            if (pending_role_ == Role::manager && (!def.allows_manager || p->second.manager_member_id)) continue;
            if (pending_role_ == Role::guard && std::ssize(p->second.assigned_guard_ids) >= guard_slots(def, p->second.level)) continue;
            auto cmd = action(Action::assign);
            cmd.member = member_;
            cmd.role = pending_role_;
            cmd.property = id;
            command(def.name, std::move(cmd));
        }
        if (rows_.empty()) add("No eligible owned property");
        return;
    }
    if (page_ == Page::member || page_ == Page::equipment) {
        const auto selected = state.members.find(member_);
        if (selected == state.members.end()) { add("Member no longer in the roster"); return; }
        const auto& member = selected->second;
        const auto& kit = member.kit;
        const std::string gun = !kit.weapon ? "Original" : kit.weapon == service_pistol ? "Duke 1922" : "Copied weapon";
        const std::string car = !kit.car ? "Passenger" : kit.car == banshee ? "Banshee" : "Copied car";
        if (page_ == Page::equipment && member.status != Status::dead) {
            const auto option = [&](Action type, const char* title, const char* hint, bool selected = false) {
                auto cmd = action(type);
                cmd.member = member_;
                command(title, cmd, hint);
                if (selected) rows_.back().value = "Selected";
            };
            option(Action::issue_pistol, "Duke 1922", "Service pistol / Close menu to equip", kit.weapon == service_pistol);
            option(Action::copy_weapon, "Copy my weapon", "Match your equipped weapon type", kit.weapon && kit.weapon != service_pistol);
            option(Action::original_weapon, "Original weapon", "Return to recruitment gear", !kit.weapon);
            option(Action::toggle_vest, "Armor vest", "+100 max health when deployed");
            rows_.back().value = yes(kit.vest);
            option(Action::assign_banshee, "Banshee", "Drive a separate escort car", kit.car == banshee);
            option(Action::copy_car, "Copy my car", "Match the car you are driving", kit.car && kit.car != banshee);
            option(Action::ride_along, "Ride with me", "Use a free passenger seat", !kit.car);
            if (member.status == Status::downed) {
                add("Recovering", "Gear applies on return to duty");
            } else if (member.role != Role::squad) {
                option(Action::call_bodyguard, "Make bodyguard", "Leave current post and follow you");
            } else if (!state.settings.squad_follow) {
                option(Action::call_bodyguard, "Resume escort", "End Hold for all bodyguards");
            } else if (kit.car) {
                add("Convoy ready", "Close menu / Stop on a clear road");
            } else {
                add("Passenger", "Leave a free seat in your vehicle");
            }
            return;
        }
        const auto status = status_names.at(static_cast<std::size_t>(member.status));
        add(member.name, std::string(status) + " / Loyalty " + std::to_string(member.loyalty) + "%", {}, member.loyalty);
        const auto def = snapshot.catalog.find(member.assigned_property_id);
        add(role_names.at(static_cast<std::size_t>(member.role)), def != snapshot.catalog.end() ? def->second.name : member.origin_note);
        add("Rank " + std::to_string(member.rank) + "   " + std::to_string(member.xp) + " XP", "Wage " + dollars(member.wage_per_day) + " / day");
        if (member.status == Status::downed) {
            add("Recovery " + dollars(state.settings.recovery_cost), "Paid automatically when ready");
        }
        if (member.status != Status::dead) {
            add("Gear & vehicle", gun + (kit.vest ? " / Vest / " : " / ") + car,
                [this, id = member_] { show(Page::equipment, id); });
            if (member.status == Status::active && (member.role != Role::squad || !state.settings.squad_follow)) {
                auto bodyguard = action(Action::call_bodyguard);
                bodyguard.member = member_;
                command("Make bodyguard", bodyguard, "Call to you and resume follow");
            }
            if (member.role == Role::squad && !state.headquarters.empty()) {
                auto post = action(Action::assign);
                post.member = member_;
                post.role = Role::guard;
                post.property = state.headquarters;
                command("Post at HQ", post, "Switch to base guard duty");
            }
            auto duty = action(Action::toggle_auto);
            duty.member = member_;
            command(member.auto_duty ? "Lock current duty" : "Enable auto duty", duty,
                    member.auto_duty ? "Stop automatic transfers" : "Manage, guard, then escort");
            add("Set daily wage", dollars(member.wage_per_day), [this, id = member_] {
                auto cmd = action(Action::wage);
                cmd.member = id;
                start_edit(cmd, "Daily wage");
            });
            for (const auto role : {Role::guard, Role::manager, Role::bench}) {
                auto cmd = action(Action::assign);
                cmd.member = member_;
                cmd.role = role;
                const auto label = std::string("Assign ") + role_names.at(static_cast<std::size_t>(role));
                if (role == Role::guard || role == Role::manager) {
                    add(label, "Choose an owned property", [this, role, id = member_] { pending_role_ = role; show(Page::assign_property, id); });
                } else command(label, std::move(cmd));
            }
        }
        add("Rename", {}, [this, id = member_, name = member.name] {
            auto cmd = action(Action::rename);
            cmd.member = id;
            start_edit(cmd, "Edit name", name);
        });
        add("Dismiss", "Remove from your crew", [this, id = member_] {
            auto cmd = action(Action::dismiss);
            cmd.member = id;
            start_edit(cmd, "Type DISMISS to confirm");
        });
        return;
    }
    const auto count = squad_size(state);
    const auto capacity = std::to_string(count) + " / " + std::to_string(state.settings.max_active_squad);
    command("Hire bodyguard", action(Action::recruit_bodyguard), "Follow you / $100 a day");
    command(state.settings.squad_follow ? "Hold position" : "Follow me", action(Action::toggle_follow), "Bodyguards " + capacity);
    auto protection = action(Action::settings);
    protection.settings = state.settings;
    protection.settings.protect_player = !state.settings.protect_player;
    command("Protect me", protection, yes(state.settings.protect_player));
    command("Recruit nearby", action(Action::recruit), count < state.settings.max_active_squad ? "Join bodyguards" : "Join bench");
    if (state.members.size() < roster_limit) {
        // Preview the same assignment and payroll rules without adopting a world entity.
        auto preview = state;
        auto& hire = preview.members[preview.next_member_id];
        hire.id = preview.next_member_id;
        hire.auto_duty = true;
        dispatch_crew(preview, snapshot.catalog, 0);
        const auto delta = project_day(preview, snapshot.catalog).net() - snapshot.daily.net();
        std::string duty = role_names.at(static_cast<std::size_t>(hire.role));
        if (!hire.assigned_property_id.empty()) duty += " / " + snapshot.catalog.at(hire.assigned_property_id).name;
        command("Hire for auto duty", action(Action::recruit_auto), duty + " / " +
                (delta > 0 ? "+" : "") + dollars(delta) + " net/day");
    } else {
        add("Roster full", "Dismiss a member before hiring");
    }
    for (const auto& [id, member] : state.members) {
        const auto status = status_names.at(static_cast<std::size_t>(member.status));
        const auto role = role_names.at(static_cast<std::size_t>(member.role));
        const auto post = snapshot.catalog.find(member.assigned_property_id);
        std::string detail = std::string(status) + (member.auto_duty ? " / Auto " : " / ") + role;
        if (post != snapshot.catalog.end()) detail += " / " + post->second.name;
        add(member.name, detail, [this, id] { show(Page::member, id); }, member.loyalty);
        rows_.back().value = std::to_string(member.loyalty) + "%";
        if (post != snapshot.catalog.end() && post->second.coords_verified) rows_.back().destination = post->first;
    }
}

void PhoneMenu::shift(const PropertyDef& def, const PropertyState& site) {
    if (site.shift_done) {
        add("Shift complete", "Next shift after payday");
        return;
    }
    auto work = action(Action::work_shift);
    work.property = def.id;
    command("Work a shift", work, def.id.starts_with("walkin-") ? "Inside / +20 staff XP" : "At pin / +20 staff XP");
    rows_.back().value = "+" + dollars(150 * site.level);
}

void PhoneMenu::properties(const Snapshot& snapshot) {
    const auto& state = snapshot.state;
    if (page_ == Page::sale) {
        const auto& def = snapshot.catalog.at(property_);
        const auto& site = state.properties.at(property_);
        auto sale = action(Action::sell);
        sale.property = property_;
        sale.amount = sale_price(def, site.level);
        add("Keep property", "Go back without selling", [this] { show(Page::property, 0, property_); });
        add("Treasury credit", "Half the site and upgrade costs");
        rows_.back().value = "+" + dollars(sale.amount);
        add("Crew stays hired", "Auto crew reassign / others bench");
        add("Site resets", "Lose upgrades, turf and rackets");
        if (state.headquarters == property_) add("HQ will clear", "Choose another HQ under Sites");
        if (state.patrol.home == property_ || state.patrol.checkpoint == property_)
            add("On patrol route", "Finish or cancel before selling");
        else command("Confirm sale", sale, "Return site to For sale");
        return;
    }
    if (page_ == Page::walk_in) {
        if (const auto here = snapshot.catalog.find(snapshot.current_walk_in); here != snapshot.catalog.end()) {
            const auto& id = here->first;
            const bool owned = state.properties.contains(id) && state.properties.at(id).owned;
            add(here->second.name, owned ? "Manage this property" : "View saved listing",
                [this, id] { show(Page::property, 0, id); });
            rows_.back().destination = id;
            if (owned) shift(here->second, state.properties.at(id));
        } else {
            if (snapshot.indoors) add("Interior detected", "Buy or list this spot");
            else add("Enter a building", "On foot / outside missions");
            for (bool business : {false, true}) {
                auto list = action(Action::list_room);
                list.text = business ? "business" : "hideout";
                command(business ? "List business" : "List hideout", list, "Free / save under For sale");
            }
            for (bool business : {false, true}) {
                const auto def = walk_in_site(business, 1, {});
                auto buy = action(Action::buy_room);
                buy.text = business ? "business" : "hideout";
                command(business ? "Buy business" : "Buy hideout", buy,
                        dollars(def.base_daily_income - def.base_upkeep) + "/day before wages");
                rows_.back().value = dollars(def.purchase_price);
                const auto need = def.purchase_price - state.treasury;
                if (need > 0) {
                    auto deposit = action(Action::deposit);
                    deposit.amount = need;
                    command("Deposit " + dollars(need), deposit, "From wallet / then select Buy");
                } else add("Fully funded", "Select Buy above to purchase");
            }
        }
        for (const auto& [id, point] : state.sites) {
            if (!id.starts_with("entry-") || snapshot.catalog.contains(id)) continue;
            auto route = action(Action::waypoint);
            route.property = id;
            command(entrance_name(id), route, "Entry observed / Set GPS");
            rows_.back().destination = id;
        }
        for (const auto& [id, point] : snapshot.nearby) {
            auto route = action(Action::waypoint);
            route.property = id;
            command("Possible walk-in " + id.substr(6), route, "Walking route / Check door");
            rows_.back().destination = id;
        }
        return;
    }
    if (page_ == Page::staff) {
        for (const auto& [id, member] : state.members) {
            if (member.status != Status::active || (member.role == pending_role_ && member.assigned_property_id == property_)) continue;
            auto cmd = action(Action::assign);
            cmd.member = id;
            cmd.role = pending_role_;
            cmd.property = property_;
            command(member.name, std::move(cmd), std::string("Move from ") + role_names.at(static_cast<std::size_t>(member.role)));
        }
        auto hire = action(Action::recruit);
        hire.role = pending_role_;
        hire.property = property_;
        command(pending_role_ == Role::guard ? "Recruit a guard" : "Recruit a manager", hire, "Hire nearby / $100 a day");
        return;
    }
    if (page_ == Page::property) {
        const auto chosen = snapshot.catalog.find(property_);
        if (chosen == snapshot.catalog.end()) { add("Property unavailable"); return; }
        const auto& def = chosen->second;
        const auto found = state.properties.find(property_);
        const bool owned = found != state.properties.end() && found->second.owned;
        const auto plan = owned ? property_projection(state, def) : DailyProjection{def.base_daily_income, def.base_upkeep, 0};
        add(def.name, "Income " + dollars(plan.income) + " / Upkeep " + dollars(plan.upkeep));
        rows_.back().value = dollars(plan.net()) + "/day";
        if (def.coords_verified) rows_.back().destination = property_;
        auto property_command = [&](Action type) { auto cmd = action(type); cmd.property = property_; return cmd; };
        if (!def.coords_verified) {
            if (def.category == Category::hideout && !owned) {
                command("Buy here " + dollars(def.purchase_price), property_command(Action::buy_base_here),
                        "Use your current spot as entrance");
            }
            command("Set entrance here", property_command(Action::place), "Stand at a safe outdoor entrance");
            add("Price " + dollars(def.purchase_price), "Treasury " + dollars(state.treasury));
            return;
        }
        command("Set waypoint", property_command(Action::waypoint), "Route to the permanent map pin");
        if (!owned) {
            const auto need = def.purchase_price - state.treasury;
            if (need > 0) {
                if (need <= wallet_limit && snapshot.wallet && *snapshot.wallet >= need) {
                    auto deposit = action(Action::deposit);
                    deposit.amount = need;
                    command("Deposit " + dollars(need), deposit, "From wallet / then select Buy");
                } else {
                    add("Deposit amount", "Need " + dollars(need) + " / Fund in stages",
                        [this] { start_edit(action(Action::deposit), "Deposit amount"); });
                }
            }
            command("Buy " + dollars(def.purchase_price), property_command(Action::buy),
                    "Treasury " + dollars(state.treasury) + (need > 0 ? " / Need " + dollars(need) : " / Ready"));
            if (property_.starts_with("walkin-"))
                command("Remove listing", property_command(Action::remove_listing), "Forget this site and pin");
            else if (state.sites.contains(property_)) command("Move entrance here", property_command(Action::place), "Locks after purchase");
        }
        else {
            const auto& p = found->second;
            if (def.coords_verified) shift(def, p);
            if (state.headquarters == property_) add("Base of operations", "Active HQ");
            else command("Make headquarters", property_command(Action::set_headquarters), "Move the HQ marker here");
            add("Level " + std::to_string(p.level) + " / " + std::to_string(def.max_level),
                "Guards " + std::to_string(p.assigned_guard_ids.size()) + " / " + std::to_string(guard_slots(def, p.level)));
            if (p.control) add("Turf " + std::to_string(p.control) + "/3",
                "+" + std::to_string(5 * p.control) + "% / " + (defended(state, p) ? "Guarded" :
                p.patrolled ? "Patrolled today" : "Losing ground next payday"));
            if (p.level < def.max_level) {
                const auto cost = upgrade_cost(def, p.level);
                const auto need = cost - state.treasury;
                command("Upgrade " + dollars(cost), property_command(Action::upgrade), need > 0 ?
                    "Need " + dollars(need) + " more" : "Ready for level " + std::to_string(p.level + 1));
                if (need > 0 && snapshot.wallet && *snapshot.wallet >= need && need <= wallet_limit) {
                    auto deposit = action(Action::deposit);
                    deposit.amount = need;
                    command("Deposit " + dollars(need), deposit, "Fund upgrade / then select Upgrade");
                }
            }
            if (def.allows_manager && !p.manager_member_id) add("Assign manager", "+15% income, up to 25% by rank", [this, id = property_] {
                pending_role_ = Role::manager;
                show(Page::staff, 0, id);
            });
            if (std::ssize(p.assigned_guard_ids) < guard_slots(def, p.level)) add("Assign guard", "Secure rackets for up to +10% income", [this, id = property_] {
                pending_role_ = Role::guard;
                show(Page::staff, 0, id);
            });
            if (p.manager_member_id) {
                const auto manager = state.members.find(p.manager_member_id);
                if (manager != state.members.end()) add("Manager", manager->second.name);
            }
            for (const auto guard : p.assigned_guard_ids) {
                const auto& member = state.members.at(guard);
                if (member.status != Status::active) {
                    add(member.name, "Guard recovering");
                    continue;
                }
                auto call = action(Action::call_bodyguard);
                call.member = guard;
                command("Call " + member.name, call, "Leave post and follow you");
            }
            if (!p.active_racket.empty()) command("Stop " + p.active_racket, property_command(Action::racket));
            for (const auto& racket : def.available_rackets) {
                if (racket == p.active_racket) continue;
                auto cmd = property_command(Action::racket);
                cmd.text = racket;
                const auto change = property_projection(state, def, racket).net() - plan.net();
                command("Start " + racket, std::move(cmd), std::string(change > 0 ? "+" : "") + dollars(change) + " / day vs current");
            }
            add("Sell property", "Review sale before confirming", [this] { show(Page::sale, 0, property_); });
            rows_.back().value = dollars(sale_price(def, p.level));
        }
        return;
    }
    add(owned_filter_ ? "Owned" : "For sale", owned_filter_ ? "Show properties for sale" : "Show owned properties",
        [this] { owned_filter_ = !owned_filter_; refresh(); });
    add("Walk-in properties", "Buy a building from inside", [this] { show(Page::walk_in); });
    std::vector<const PropertyDef*> sites;
    for (const auto& [id, def] : snapshot.catalog) sites.push_back(&def);
    std::ranges::stable_sort(sites, {}, &PropertyDef::purchase_price);
    for (const auto* site : sites) {
        const auto& def = *site;
        const auto& id = def.id;
        const auto p = state.properties.find(id);
        const bool owned = p != state.properties.end() && p->second.owned;
        if (owned != owned_filter_) continue;
        const auto detail = owned ? (id == state.headquarters ? "HQ / Level " : "Level ") + std::to_string(p->second.level) +
                                      " / " + std::to_string(p->second.assigned_guard_ids.size()) + " of " +
                                      std::to_string(guard_slots(def, p->second.level)) + " guards" +
                                      (def.allows_manager && !p->second.manager_member_id ? " / No manager" : "")
                                  : dollars(def.base_daily_income - def.base_upkeep) + "/day" + (!def.coords_verified ? " / Choose site" :
                                      (state.treasury >= def.purchase_price ? " / Ready" :
                                       !snapshot.wallet ? " / Check wallet" : (*snapshot.wallet >= def.purchase_price - state.treasury ?
                                           " / Can fund" : " / Low funds")));
        add(def.name, detail, [this, id] { show(Page::property, 0, id); });
        if (def.coords_verified) rows_.back().destination = id;
        rows_.back().value = owned ? dollars(property_projection(state, def).net()) + "/day" : dollars(def.purchase_price);
    }
    if (rows_.size() == 2) add(owned_filter_ ? "No owned properties" : "No properties for sale");
}

void PhoneMenu::settings(const Snapshot& snapshot) {
    const auto current = snapshot.state.settings;
    auto update = [this](std::string title, Settings value, std::string detail) {
        auto cmd = action(Action::settings);
        cmd.settings = value;
        command(std::move(title), std::move(cmd), std::move(detail));
    };
    auto next = current;
    next.max_active_squad = current.max_active_squad == 8 ? std::max(1, squad_size(snapshot.state)) : current.max_active_squad + 1;
    update("Squad cap", next, std::to_string(current.max_active_squad) + " / Select to cycle");
    next = current;
    next.permadeath = !current.permadeath;
    update("Permadeath", next, yes(current.permadeath));
    next = current;
    next.squad_blips = !current.squad_blips;
    update("Squad map markers", next, yes(current.squad_blips));
    next = current;
    next.sale_blips = !current.sale_blips;
    update("For sale pins", next, current.sale_blips ? "On / Fixed sites" : "Off / Hide fixed listings");
    next = current;
    next.entrance_blips = !current.entrance_blips;
    update("Walk-in pins", next, current.entrance_blips ? "On / Observed entrances" : "Off / Owned still shown");
    next = current;
    next.route_blips = !current.route_blips;
    update("Route suggestions", next, current.route_blips ? "On / Sites list only" : "Off / Observed only");
    add("Streaming radius", std::to_string(static_cast<int>(current.spawn_radius)) + " m spawn / " +
        std::to_string(static_cast<int>(current.despawn_radius)) + " m release", [this, current] {
            auto cmd = action(Action::settings);
            cmd.settings = current;
            start_edit(cmd, "Spawn radius (25-350 m)");
        });
    next = current;
    next.recovery_cost = current.recovery_cost >= 1000 ? 0 : current.recovery_cost + 250;
    update("Recovery fee", next, dollars(current.recovery_cost) + " / Select to cycle");
    next = current;
    next.recovery_duration = current.recovery_duration >= 1800 ? 60 : (current.recovery_duration < 300 ? 300 : current.recovery_duration + 300);
    update("Recovery time", next, std::to_string(current.recovery_duration / 60) + " min / Select to cycle");
    command("Save now", action(Action::save));
    command("Capture current coords", action(Action::capture), "Append a property draft");
    add("Prepare unload", "Save and release game objects", [this] {
        start_edit(action(Action::prepare_unload), "Type UNLOAD to confirm");
    });
}

void PhoneMenu::refresh() {
    rows_.clear();
    if (!snapshot_) return;
    switch (view_) {
    case View::overview: overview(*snapshot_); break;
    case View::crew: crew(*snapshot_); break;
    case View::properties: properties(*snapshot_); break;
    case View::settings: settings(*snapshot_); break;
    }
    if (!rows_.empty()) selection_ = std::min(selection_, rows_.size() - 1);
}

bool PhoneMenu::input(Button button, char character) {
    if (pending_ && (button == Button::select || button == Button::route)) return true;
    if (!pending_) message_.clear();
    if (button == Button::route) {
        if (can_route()) {
            auto route = action(Action::waypoint);
            route.property = rows_[selection_].destination;
            send(std::move(route));
        }
        return true;
    }
    if (edit_) {
        if (button == Button::back) { edit_.reset(); return true; }
        if (button == Button::erase) { if (!edit_text_.empty()) edit_text_.pop_back(); return true; }
        if (button == Button::left || button == Button::right || button == Button::up || button == Button::down) {
            const auto step = button == Button::left || button == Button::down ? alphabet_.size() - 1 : 1;
            picker_index_ = (picker_index_ + step) % alphabet_.size();
            return true;
        }
        if (button == Button::append) {
            character = picker();
            button = Button::character;
        }
        const bool numeric = edit_->action == Action::withdraw || edit_->action == Action::deposit ||
                             edit_->action == Action::wage || edit_->action == Action::settings;
        if (button == Button::select) {
            auto cmd = *edit_;
            if (numeric) {
                const auto end = edit_text_.data() + edit_text_.size();
                const auto parsed = std::from_chars(edit_text_.data(), end, cmd.amount);
                if (parsed.ec != std::errc{} || parsed.ptr != end || cmd.amount <= 0) { message_ = "Enter a valid amount"; return true; }
                if (cmd.action == Action::settings) {
                    if (cmd.amount < 25 || cmd.amount > 350) { message_ = "Radius must be 25–350 m"; return true; }
                    cmd.settings.spawn_radius = static_cast<float>(cmd.amount);
                    cmd.settings.despawn_radius = cmd.settings.spawn_radius + 40.0f;
                }
            } else if (cmd.action == Action::dismiss) {
                if (edit_text_ != "DISMISS" && edit_text_ != "dismiss") { message_ = "Type DISMISS to confirm"; return true; }
            } else if (cmd.action == Action::prepare_unload) {
                if (edit_text_ != "UNLOAD" && edit_text_ != "unload") { message_ = "Type UNLOAD to confirm"; return true; }
            } else cmd.text = edit_text_;
            send(std::move(cmd));
            edit_.reset();
            return true;
        }
        if (edit_text_.size() >= (numeric ? 9u : 48u)) return true;
        if (button == Button::character && ((character >= '0' && character <= '9') ||
            (!numeric && ((character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
                          character == ' ' || character == '-')))) edit_text_.push_back(character);
        return true;
    }
    if (button == Button::back || button == Button::erase) {
        if (page_ == Page::list || page_ == Page::recruit) return false;
        else if (page_ == Page::equipment || page_ == Page::assign_property) {
            const bool gear = page_ == Page::equipment;
            show(Page::member, member_);
            if (gear) {
                const auto row = std::ranges::find(rows_, "Gear & vehicle", &Row::label);
                if (row != rows_.end()) selection_ = static_cast<std::size_t>(row - rows_.begin());
            }
        }
        else if (page_ == Page::staff || page_ == Page::sale) show(Page::property, 0, property_);
        else if (page_ == Page::property) {
            const auto previous = property_;
            const auto found = snapshot_->state.properties.find(property_);
            owned_filter_ = found != snapshot_->state.properties.end() && found->second.owned;
            show(Page::list);
            const auto row = std::ranges::find(rows_, previous, &Row::destination);
            if (row != rows_.end()) selection_ = static_cast<std::size_t>(row - rows_.begin());
        }
        else show(Page::list);
    } else if (button == Button::left || button == Button::right) {
        view_ = static_cast<View>((static_cast<unsigned>(view_) + (button == Button::left ? 3u : 1u)) % 4u);
        show(Page::list);
    } else if (button == Button::up && selection_ > 0) {
        --selection_;
    } else if (button == Button::down && selection_ + 1 < rows_.size()) {
        ++selection_;
    } else if (button == Button::select && !rows_.empty() && rows_.at(selection_).action) {
        auto run = rows_.at(selection_).action;
        run();
    }
    return true;
}

}
