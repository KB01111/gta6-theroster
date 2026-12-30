#include "core/json_store.h"
#include "core/property_engine.h"
#include "core/roster_engine.h"
#include "io/atomic_file.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace shellco {

using Json = nlohmann::json;

NLOHMANN_JSON_SERIALIZE_ENUM(Role, {{Role::bench, "bench"}, {Role::squad, "squad"}, {Role::guard, "guard"}, {Role::manager, "manager"}})
NLOHMANN_JSON_SERIALIZE_ENUM(Status, {{Status::active, "active"}, {Status::downed, "downed"}, {Status::dead, "dead"}})
NLOHMANN_JSON_SERIALIZE_ENUM(ClockSource, {{ClockSource::none, "none"}, {ClockSource::game, "game"}, {ClockSource::wall, "wall"}})
NLOHMANN_JSON_SERIALIZE_ENUM(Category, {{Category::hideout, "hideout"}, {Category::warehouse, "warehouse"},
    {Category::front_business, "front_business"}, {Category::garage, "garage"}, {Category::club, "club"}})

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Position, x, y, z, heading)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(CrewKit, weapon, car, vest)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MemberRecord, id, name, model, appearance, outfit, role, assigned_property_id,
    rank, xp, loyalty, wage_per_day, weapon_loadout, max_hp, armor, status, recovery_end_time, recruited_at_game_time, origin_note, kit, auto_duty)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PropertyDef, id, name, category, coords, coords_verified, purchase_price,
    base_daily_income, base_upkeep, max_level, guard_slots_base, guard_slots_per_level, allows_manager, available_rackets, blip_style)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PropertyState, owned, level, active_racket, manager_member_id, assigned_guard_ids, unpaid_cycles, control, patrolled, shift_done)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Patrol, home, checkpoint, leg)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Transaction, time, amount, balance, description)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ActivityEvent, time, message)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Settings, max_active_squad, permadeath, squad_blips, squad_follow, protect_player,
    spawn_radius, despawn_radius, recovery_duration, recovery_cost, max_catchup_days, sale_blips, entrance_blips, route_blips)

namespace {

class FutureSchema : public std::runtime_error { using std::runtime_error::runtime_error; };

[[noreturn]] void invalid(std::string_view field) {
    throw std::runtime_error("invalid JSON field: " + std::string(field));
}

template<class T> void validate_types(const Json& source, const T& object) {
    const Json canonical = object;
    // JSON library numeric conversion permits narrowing and enums have defaults. Round-trip before trusting the values.
    for (auto it = canonical.begin(); it != canonical.end(); ++it) {
        auto& value = source.at(it.key());
        if (it->is_number_integer() && (!value.is_number_integer() ||
            (value.is_number_unsigned() && !it->is_number_unsigned() && it->get<std::int64_t>() < 0) ||
            (!value.is_number_unsigned() && it->is_number_unsigned() && value.get<std::int64_t>() < 0))) invalid(it.key());
        if (it->is_number_float()) {
            if (!value.is_number() || !std::isfinite(value.get<double>()) || !std::isfinite(it->get<double>())) invalid(it.key());
        } else if (*it != value) invalid(it.key());
    }
}

const Json& array(const Json& json, const char* key, std::size_t limit) {
    const auto& value = json.at(key);
    if (!value.is_array() || value.size() > limit) invalid(key);
    return value;
}

Json read(const std::filesystem::path& path) {
    constexpr std::uintmax_t size_limit = 2 * 1024 * 1024;
    if (std::filesystem::file_size(path) > size_limit) throw std::runtime_error("JSON file exceeds size limit");
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open JSON file");
    return Json::parse(file, [](int depth, Json::parse_event_t, const Json&) {
        if (depth > 32) throw std::runtime_error("JSON nesting exceeds limit");
        return true;
    });
}

int schema(const Json& json, int latest = 1) {
    const auto& value = json.at("schema_version");
    if (!value.is_number_integer() || value < 1) invalid("schema_version");
    if (value > latest) throw FutureSchema("format is newer than this plugin");
    return value.get<int>();
}

bool valid_id(const std::string& id) {
    return !id.empty() && id.size() <= 64 && std::ranges::all_of(id, [](const char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    });
}

bool valid_text(const std::string& text, std::size_t limit) {
    return text.size() <= limit && text.find('\0') == std::string::npos;
}

bool in_range(Money n, Money limit = unit_price_limit) { return n >= 0 && n <= limit; }

PropertyDef property(const Json& entry) {
    const auto p = entry.get<PropertyDef>();
    auto attributes = entry;
    attributes["coords"] = p.coords;
    validate_types(attributes, p);
    validate_types(entry.at("coords"), p.coords);
    if (!valid_id(p.id) || !valid_text(p.name, 96) || p.name.empty() ||
        std::abs(p.coords.x) > 100000 || std::abs(p.coords.y) > 100000 || std::abs(p.coords.z) > 100000 ||
        std::abs(p.coords.heading) > 360 || (p.coords_verified && !valid_position(p.coords)) ||
        !in_range(p.purchase_price) || !in_range(p.base_daily_income) || !in_range(p.base_upkeep) ||
        p.max_level < 1 || p.max_level > 10 || p.guard_slots_base < 0 || p.guard_slots_base > 16 ||
        p.guard_slots_per_level < 0 || p.guard_slots_per_level > 4 || p.available_rackets.size() > 16 ||
        !std::ranges::all_of(p.available_rackets, valid_id) || (p.blip_style != "category" && p.blip_style != "hideout")) invalid("property definition");
    auto rackets = p.available_rackets;
    std::ranges::sort(rackets);
    if (std::ranges::adjacent_find(rackets) != rackets.end()) invalid("duplicate racket");
    return p;
}

CompanyState decode_company(Json j) {
    const auto version = schema(j, CompanyState::schema_version);
    if (version == 1) j["sites"] = Json::object();
    if (version < 3) {
        j["headquarters"] = "";
        j.at("settings")["protect_player"] = true;
    }
    CompanyState state;
    const auto& sites = j.at("sites");
    if (!sites.is_object() || sites.size() > catalog_limit) invalid("property sites");
    for (const auto& [id, value] : sites.items()) {
        const auto coords = value.get<Position>();
        validate_types(value, coords);
        if (!valid_id(id) || !valid_site(coords)) invalid("property site");
        state.sites.emplace(id, coords);
    }
    j.at("name").get_to(state.name);
    j.at("treasury").get_to(state.treasury);
    j.at("next_member_id").get_to(state.next_member_id);
    j.at("clock_source").get_to(state.clock_source);
    j.at("last_payday").get_to(state.last_payday);
    auto& settings = j.at("settings");
    if (!settings.contains("sale_blips")) settings["sale_blips"] = true;
    if (!settings.contains("entrance_blips")) settings["entrance_blips"] = true;
    if (!settings.contains("route_blips")) settings["route_blips"] = true;
    settings.get_to(state.settings);
    validate_types(j.at("settings"), state.settings);
    if (!valid_text(state.name, 96) || !in_range(state.treasury, balance_limit) || !state.next_member_id ||
        state.last_payday < 0 || !valid_settings(state.settings)) invalid("company settings or balance");
    if (j.at("clock_source") != Json(state.clock_source) || j.at("treasury") != state.treasury ||
        j.at("last_payday") != state.last_payday || j.at("next_member_id") != state.next_member_id ||
        !j.at("next_member_id").is_number_unsigned() || !j.at("treasury").is_number_integer() ||
        !j.at("last_payday").is_number_integer()) invalid("company metadata");
    for (auto entry : array(j, "members", roster_limit)) {
        if (version < 4) entry["outfit"] = Json::array();
        if (version < 5) entry["kit"] = CrewKit{};
        if (!entry.contains("auto_duty")) entry["auto_duty"] = false;
        const auto& kit = entry.at("kit");
        if (!kit.at("car").is_number_unsigned() || !kit.at("weapon").is_number_unsigned() ||
            kit.at("weapon") > UINT32_MAX || !kit.at("vest").is_boolean()) invalid("crew equipment");
        for (const auto& key : array(entry, "outfit", outfit_limit)) {
            if (!key.is_array() || key.size() != OutfitKey{}.size()) invalid("outfit key");
            for (const auto& byte : key)
                if (!byte.is_number_unsigned() || byte > 255) invalid("outfit byte");
        }
        auto m = entry.get<MemberRecord>();
        validate_types(entry, m);
        if (!m.id || m.id >= state.next_member_id || !m.model || !entry.at("model").is_number_unsigned() ||
            !valid_member_name(m.name) || m.loyalty < 0 || m.loyalty > 100 || m.rank < 1 || m.rank > 100 ||
            !in_range(m.wage_per_day) || m.max_hp < 0 || m.max_hp > 100000 || m.armor < 0 || m.armor > 1000 ||
            m.recruited_at_game_time < 0 || m.recovery_end_time < 0 || m.appearance.size() > 32 ||
            !std::ranges::all_of(m.outfit, valid_outfit_key) ||
            m.weapon_loadout.size() > 16 || !valid_text(m.origin_note, 128) ||
            !state.members.emplace(m.id, std::move(m)).second) invalid("member record");
    }
    for (auto entry : array(j, "properties", catalog_limit)) {
        if (version < 7) entry["shift_done"] = false;
        if (version < 6) {
            entry["control"] = 0;
            entry["patrolled"] = false;
        }
        const auto id = entry.at("id").get<std::string>();
        auto p = entry.get<PropertyState>();
        validate_types(entry, p);
        if (p.control < 0 || p.control > 3 || (!p.owned && (p.control || p.patrolled))) invalid("turf");
        if (!valid_id(id) || (p.owned ? p.level < 1 || p.level > 10 : p.level != 0) ||
            p.assigned_guard_ids.size() > roster_limit || (!p.active_racket.empty() && !valid_id(p.active_racket)) ||
            !state.properties.emplace(id, std::move(p)).second) invalid("property state");
    }
    if (version >= 6) {
        const auto& respect = j.at("respect");
        if (!respect.is_number_integer() || respect < 0 || respect > 9999) invalid("respect");
        state.respect = respect.get<int>();
        auto& run = state.patrol;
        j.at("patrol").get_to(run);
        validate_types(j.at("patrol"), run);
        if (run.home.empty()) {
            if (!run.checkpoint.empty() || run.leg) invalid("idle patrol");
        } else {
            const auto home = state.properties.find(run.home);
            if (home == state.properties.end() || !home->second.owned || home->second.patrolled ||
                !valid_id(run.checkpoint) || run.home == run.checkpoint || run.leg < 0 || run.leg > 2)
                invalid("patrol route");
        }
    }
    j.at("headquarters").get_to(state.headquarters);
    if (!state.headquarters.empty()) {
        const auto hq = state.properties.find(state.headquarters);
        if (hq == state.properties.end() || !hq->second.owned) invalid("headquarters");
    }
    if (squad_size(state) > state.settings.max_active_squad) invalid("squad cap");
    for (const auto& [id, m] : state.members) {
        const auto p = state.properties.find(m.assigned_property_id);
        if (m.role == Role::guard || m.role == Role::manager) {
            if (m.status == Status::dead || p == state.properties.end() || !p->second.owned ||
                (m.role == Role::manager ? p->second.manager_member_id != id :
                std::ranges::count(p->second.assigned_guard_ids, id) != 1)) invalid("member assignment");
        } else if (!m.assigned_property_id.empty()) invalid("member assignment");
    }
    for (const auto& [id, p] : state.properties) {
        auto valid_assignment = [&](MemberId member_id, Role role) {
            const auto m = state.members.find(member_id);
            return m != state.members.end() && m->second.role == role && m->second.assigned_property_id == id;
        };
        if (p.manager_member_id && !valid_assignment(p.manager_member_id, Role::manager)) invalid("manager assignment");
        for (auto guard : p.assigned_guard_ids) if (!valid_assignment(guard, Role::guard)) invalid("guard assignment");
    }
    for (const auto& entry : array(j, "transactions", 128)) {
        auto t = entry.get<Transaction>();
        validate_types(entry, t);
        if (t.time < 0 || t.amount < -balance_limit || t.amount > balance_limit || !in_range(t.balance, balance_limit) ||
            !valid_text(t.description, 256)) invalid("transaction");
        state.transactions.push_back(std::move(t));
    }
    for (const auto& entry : array(j, "activity", 64)) {
        auto e = entry.get<ActivityEvent>();
        validate_types(entry, e);
        if (e.time < 0 || !valid_text(e.message, 256)) invalid("activity");
        state.activity.push_back(std::move(e));
    }
    return state;
}

Json encode(const CompanyState& state) {
    auto members = Json::array();
    auto properties = Json::array();
    for (const auto& [id, m] : state.members) members.push_back(m);
    for (const auto& [id, p] : state.properties) {
        Json entry = p;
        entry["id"] = id;
        properties.push_back(std::move(entry));
    }
    return {{"schema_version", CompanyState::schema_version}, {"name", state.name}, {"treasury", state.treasury},
        {"respect", state.respect}, {"patrol", state.patrol}, {"next_member_id", state.next_member_id}, {"members", members}, {"properties", properties},
        {"sites", state.sites}, {"headquarters", state.headquarters}, {"transactions", state.transactions},
        {"activity", state.activity}, {"settings", state.settings}, {"clock_source", state.clock_source}, {"last_payday", state.last_payday}};
}

}

LoadedCompany load_company(const std::filesystem::path& path) {
    const bool primary_exists = std::filesystem::exists(path);
    auto backup = path;
    backup += ".bak";
    const bool backup_exists = std::filesystem::exists(backup);
    if (!primary_exists && !backup_exists) return {};
    std::string error = "primary missing";
    if (primary_exists) {
        try { return {decode_company(read(path)), LoadSource::primary, {}}; }
        catch (const FutureSchema&) { throw; }
        catch (const std::exception& e) { error = e.what(); }
    }
    if (backup_exists) {
        try { return {decode_company(read(backup)), LoadSource::backup, error}; }
        catch (const FutureSchema&) { throw; }
        catch (const std::exception& e) { error += std::string("; backup: ") + e.what(); }
    }
    throw std::runtime_error("company restore failed: " + error);
}

void save_company(const std::filesystem::path& path, const CompanyState& state) {
    auto json = encode(state);
    static_cast<void>(decode_company(json));
    bool preserve = false;
    if (std::filesystem::exists(path)) {
        try { static_cast<void>(decode_company(read(path))); preserve = true; }
        catch (const FutureSchema&) { throw; }
        catch (const std::exception&) { /* Preserve the last known-good backup. */ }
    }
    io::atomic_write(path, json.dump(2) + '\n', preserve);
}

Catalog load_catalog(const std::filesystem::path& path) {
    auto json = read(path);
    schema(json);
    Catalog result;
    for (const auto& entry : array(json, "properties", catalog_limit)) {
        auto p = property(entry);
        const auto id = p.id;
        if (!result.emplace(id, std::move(p)).second) invalid("duplicate property id");
    }
    return result;
}

std::string capture_property(const std::filesystem::path& path, Position coords, Seconds now) {
    if (!valid_position(coords)) invalid("capture coordinates");
    const bool exists = std::filesystem::exists(path);
    auto json = exists ? read(path) : Json{{"schema_version", 1}, {"properties", Json::array()}};
    schema(json);
    const auto count = array(json, "properties", catalog_limit).size();
    if (count == catalog_limit) throw std::runtime_error("draft catalog is full");
    const auto id = "draft-" + std::to_string(now) + "-" + std::to_string(count + 1);
    PropertyDef draft{id, "Captured property", Category::hideout, coords, true, 5000, 500, 100, 3, 1, 1,
                      true, {"protection"}, "category"};
    Json entry = draft;
    static_cast<void>(property(entry));
    json["properties"].push_back(std::move(entry));
    io::atomic_write(path, json.dump(2) + '\n', exists);
    return id;
}

}
