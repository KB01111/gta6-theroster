#pragma once

#include "core/blip_sync.h"
#include "core/command_queue.h"
#include "core/json_store.h"

#include <atomic>
#include <memory>

namespace shellco {

struct Snapshot {
    CompanyState state;
    Catalog catalog;
    DailyProjection daily;
    std::optional<Money> wallet;
    std::string result;
    bool indoors{};
    std::string current_walk_in;
    FocusTarget hire;
    std::map<std::string, Position> nearby;
};

class Company {
public:
    Company(IGameBackend&, const std::filesystem::path& mod_directory);
    void tick(Seconds wall_time);
    FocusTarget interaction_target();
    bool shutdown() noexcept;
    void flush() noexcept;
    bool quiesced() const { return quiesced_; }
    CommandQueue& commands() { return commands_; }
    std::shared_ptr<const Snapshot> snapshot() const { return snapshot_.load(); }

private:
    void advance_patrol(const Player&, Seconds);
    bool discover_entrance(const Player&, Seconds);
    bool remember_entrance(Position, bool announce = true);
    bool observe_pedestrians(const Player&, Seconds);
    struct Crossing { Position outside; int room{}; Seconds time{}; };
    std::map<std::pair<std::uint64_t, std::uint64_t>, Crossing> crossings_;
    void publish();
    bool save() noexcept;
    bool refresh_wallet(EntityHandle player, Seconds now);
    void execute(const Command&, const Player&, Seconds, Seconds game_time);
    void run_transfer(const Command&, EntityHandle, Seconds);
    std::string mutate(CompanyState&, const Command&, const Player&, Seconds);

    IGameBackend& game_;
    const std::filesystem::path save_path_;
    const std::filesystem::path draft_path_;
    CompanyState state_;
    Catalog catalog_;
    Streamer streamer_;
    BlipSync blips_;
    CommandQueue commands_;
    std::atomic<std::shared_ptr<const Snapshot>> snapshot_;
    std::string result_;
    bool dirty_{};
    bool dispatched_{};
    bool warned_clock_{};
    std::optional<Money> wallet_;
    bool indoors_{};
    std::string current_walk_in_;
    FocusTarget hire_{};
    std::map<std::string, Position> nearby_;
    std::optional<Player> last_outside_;
    std::optional<Position> doorway_;
    Seconds last_outside_time_{};
    std::optional<Money> expected_wallet_;
    EntityHandle wallet_owner_{};
    std::optional<Seconds> last_wallet_read_;
    bool transfers_suspended_{};
    bool preparing_unload_{};
    bool quiesced_{};
    Seconds last_save_attempt_{};
};

}
