#pragma once

#include "anime_mode.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace redigitize {

enum class QuickCareAction : std::uint8_t {
    Feed,
    Toilet,
    Medicine,
    Praise,
    Scold,
    Rest,
};

struct AnimeOverlaySnapshot {
    bool valid = false;
    std::uint32_t species_id = 0u;
    std::uint8_t stage = 0u;
    std::uint8_t max_unlocked_stage = 0u;
    std::uint32_t base_rookie_species = 0u;
    std::uint32_t cur_hp = 0u;
    std::uint32_t max_hp = 0u;
    std::uint32_t cur_mp = 0u;
    std::uint32_t max_mp = 0u;
    std::uint16_t offense = 0u;
    std::uint16_t defense = 0u;
    std::uint16_t speed = 0u;
    std::uint16_t brains = 0u;
    std::uint8_t tiredness = 0u;
    std::uint8_t sickness = 0u;
    std::uint8_t care_mistakes = 0u;
    std::array<std::uint32_t, 3> hunger_timers{};
    bool hungry = false;
    float happiness = 0.0f;
    float discipline = 0.0f;
    std::uint32_t lifespan_remaining = 0u;
    std::uint32_t cooldown_remaining_seconds = 0u;
    bool can_evolve = false;
    std::vector<UnlockedForm> unlocked_forms;
};

struct AnimePendingCommand {
    std::optional<QuickCareAction> quick_care;
    std::optional<std::uint32_t> target_species_id;
};

void register_anime_overlay();
void unregister_anime_overlay();
void update_anime_overlay_snapshot(const AnimeOverlaySnapshot &snapshot);
void post_anime_overlay_toast(const std::string &message);
AnimePendingCommand take_anime_pending_command();

} // namespace redigitize
