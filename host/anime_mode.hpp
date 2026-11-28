#pragma once

#include <cstdint>
#include <vector>

namespace redigitize {

struct PartnerStats {
    std::uint32_t max_hp = 0u;
    std::uint32_t max_mp = 0u;
    std::uint16_t offense = 0u;
    std::uint16_t defense = 0u;
    std::uint16_t speed = 0u;
    std::uint16_t brains = 0u;
};

struct StatDelta {
    std::int32_t hp = 0;
    std::int32_t mp = 0;
    std::int16_t offense = 0;
    std::int16_t defense = 0;
    std::int16_t speed = 0;
    std::int16_t brains = 0;
};

struct UnlockedForm {
    std::uint32_t species_id = 0u;
    std::uint8_t stage = 0u;
    StatDelta bonus_from_rookie{};
};

struct EvolutionCost {
    std::uint8_t tiredness_add = 0u;
    std::uint32_t hunger_drain = 0u;
};

class AnimeModeState {
public:
    void reset();

    [[nodiscard]] static std::uint32_t lifespan_drain_quarters(std::uint8_t active_stage);
    [[nodiscard]] static EvolutionCost evolution_cost_for_stage(std::uint8_t target_stage);
    [[nodiscard]] static std::uint32_t scale_current_resource(std::uint32_t cur, std::uint32_t old_max,
                                                                std::uint32_t new_max);
    [[nodiscard]] static bool should_auto_revert(std::uint8_t active_stage, std::uint32_t cur_hp,
                                                 std::uint8_t tiredness);

    [[nodiscard]] std::uint32_t compute_lifespan_refund(std::uint32_t delta, std::uint8_t active_stage);
    [[nodiscard]] std::uint32_t compute_extra_hunger_drain(std::uint32_t delta, std::uint8_t active_stage);

    void on_partner_observed(std::uint32_t species_id, std::uint8_t stage);
    void on_evolution(std::uint32_t old_species, std::uint8_t old_stage, std::uint32_t new_species,
                      std::uint8_t new_stage, const PartnerStats &before, const PartnerStats &after);
    void set_active_form(std::uint32_t species_id, std::uint8_t stage);

    [[nodiscard]] PartnerStats compute_form_stats(const PartnerStats &current, std::uint32_t from_species,
                                                    std::uint32_t to_species) const;

    [[nodiscard]] bool can_trigger_evolution(std::uint8_t tiredness, bool hungry,
                                             std::uint32_t now_seconds) const;
    [[nodiscard]] std::uint32_t cooldown_remaining(std::uint32_t now_seconds) const;
    void mark_reverted(std::uint32_t now_seconds, std::uint32_t cooldown_seconds = 1800u);

    [[nodiscard]] std::uint8_t active_stage() const noexcept { return active_stage_; }
    [[nodiscard]] std::uint8_t max_unlocked_stage() const noexcept { return max_unlocked_stage_; }
    [[nodiscard]] std::uint32_t active_species() const noexcept { return active_species_; }
    [[nodiscard]] std::uint32_t base_rookie_species() const noexcept { return base_rookie_species_; }
    [[nodiscard]] const std::vector<UnlockedForm> &unlocked_forms() const noexcept { return unlocked_forms_; }

private:
    StatDelta bonus_for_species(std::uint32_t species_id) const;

    std::uint32_t active_species_ = 0u;
    std::uint8_t active_stage_ = 0u;
    std::uint8_t max_unlocked_stage_ = 0u;
    std::uint32_t base_rookie_species_ = 0u;
    std::uint32_t lifespan_rem_ = 0u;
    std::uint32_t hunger_rem_ = 0u;
    std::uint32_t revert_cooldown_until_ = 0u;
    StatDelta current_bonus_{};
    std::vector<UnlockedForm> unlocked_forms_;
};

} // namespace redigitize
