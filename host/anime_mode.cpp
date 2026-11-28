#include "anime_mode.hpp"

#include <algorithm>

namespace redigitize {
namespace {

std::uint32_t clamp_u32(std::int64_t v, std::int64_t lo, std::int64_t hi) {
    return static_cast<std::uint32_t>(std::clamp(v, lo, hi));
}

std::uint16_t clamp_u16(std::int32_t v, std::int32_t lo, std::int32_t hi) {
    return static_cast<std::uint16_t>(std::clamp(v, lo, hi));
}

} // namespace

void AnimeModeState::reset() {
    active_species_ = 0u;
    active_stage_ = 0u;
    max_unlocked_stage_ = 0u;
    base_rookie_species_ = 0u;
    lifespan_rem_ = 0u;
    hunger_rem_ = 0u;
    revert_cooldown_until_ = 0u;
    current_bonus_ = {};
    unlocked_forms_.clear();
}

std::uint32_t AnimeModeState::lifespan_drain_quarters(std::uint8_t active_stage) {
    if (active_stage >= 1u && active_stage <= 3u) return 1u;
    if (active_stage == 4u) return 2u;
    if (active_stage == 5u) return 3u;
    if (active_stage >= 6u) return 4u;
    return 2u;
}

EvolutionCost AnimeModeState::evolution_cost_for_stage(std::uint8_t target_stage) {
    if (target_stage == 4u) return EvolutionCost{8u, 1800u};
    if (target_stage == 5u) return EvolutionCost{15u, 3600u};
    if (target_stage == 6u) return EvolutionCost{24u, 5400u};
    return EvolutionCost{0u, 0u};
}

std::uint32_t AnimeModeState::scale_current_resource(std::uint32_t cur, std::uint32_t old_max,
                                                     std::uint32_t new_max) {
    if (cur == 0u || new_max == 0u) return 0u;
    if (old_max == 0u) return std::min(cur, new_max);
    const std::uint64_t scaled = (static_cast<std::uint64_t>(cur) * new_max) / old_max;
    return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(scaled, 1u, new_max));
}

bool AnimeModeState::should_auto_revert(std::uint8_t active_stage, std::uint32_t cur_hp,
                                        std::uint8_t tiredness) {
    return active_stage > 3u && (cur_hp == 0u || tiredness >= 95u);
}

std::uint32_t AnimeModeState::compute_lifespan_refund(std::uint32_t delta, std::uint8_t active_stage) {
    if (delta == 0u) return 0u;
    const std::uint32_t quarters = lifespan_drain_quarters(active_stage);
    const std::uint32_t total = delta * quarters + lifespan_rem_;
    const std::uint32_t effective_drain = total / 4u;
    lifespan_rem_ = total % 4u;
    return delta > effective_drain ? (delta - effective_drain) : 0u;
}

std::uint32_t AnimeModeState::compute_extra_hunger_drain(std::uint32_t delta, std::uint8_t active_stage) {
    if (delta == 0u || active_stage == 0u || max_unlocked_stage_ <= active_stage) return 0u;
    const std::uint32_t gap = std::min<std::uint32_t>(max_unlocked_stage_ - active_stage, 3u);
    const std::uint32_t total = delta * gap + hunger_rem_;
    const std::uint32_t extra = total / 4u;
    hunger_rem_ = total % 4u;
    return extra;
}

void AnimeModeState::on_partner_observed(std::uint32_t species_id, std::uint8_t stage) {
    if (species_id == 0u || stage == 0u) return;
    active_species_ = species_id;
    active_stage_ = stage;
    if (stage > max_unlocked_stage_) {
        max_unlocked_stage_ = stage;
    }
    if (stage == 3u && base_rookie_species_ == 0u) {
        base_rookie_species_ = species_id;
        auto it = std::find_if(unlocked_forms_.begin(), unlocked_forms_.end(),
                               [species_id](const UnlockedForm &f) { return f.species_id == species_id; });
        if (it == unlocked_forms_.end()) {
            unlocked_forms_.push_back(UnlockedForm{species_id, 3u, {}});
        }
    }
}

void AnimeModeState::on_evolution(std::uint32_t old_species, std::uint8_t old_stage,
                                  std::uint32_t new_species, std::uint8_t new_stage,
                                  const PartnerStats &before, const PartnerStats &after) {
    (void)old_species;
    if (new_stage == 1u || (old_stage > 2u && new_stage <= 2u)) {
        reset();
        on_partner_observed(new_species, new_stage);
        return;
    }

    const StatDelta step_delta{
        static_cast<std::int32_t>(after.max_hp) - static_cast<std::int32_t>(before.max_hp),
        static_cast<std::int32_t>(after.max_mp) - static_cast<std::int32_t>(before.max_mp),
        static_cast<std::int16_t>(static_cast<std::int32_t>(after.offense) -
                                  static_cast<std::int32_t>(before.offense)),
        static_cast<std::int16_t>(static_cast<std::int32_t>(after.defense) -
                                  static_cast<std::int32_t>(before.defense)),
        static_cast<std::int16_t>(static_cast<std::int32_t>(after.speed) -
                                  static_cast<std::int32_t>(before.speed)),
        static_cast<std::int16_t>(static_cast<std::int32_t>(after.brains) -
                                  static_cast<std::int32_t>(before.brains)),
    };

    if (new_stage == 3u) {
        base_rookie_species_ = new_species;
        current_bonus_ = {};
        auto it = std::find_if(unlocked_forms_.begin(), unlocked_forms_.end(),
                               [new_species](const UnlockedForm &f) { return f.species_id == new_species; });
        if (it == unlocked_forms_.end()) {
            unlocked_forms_.push_back(UnlockedForm{new_species, 3u, {}});
        }
    } else if (new_stage >= 4u) {
        current_bonus_.hp += step_delta.hp;
        current_bonus_.mp += step_delta.mp;
        current_bonus_.offense = static_cast<std::int16_t>(current_bonus_.offense + step_delta.offense);
        current_bonus_.defense = static_cast<std::int16_t>(current_bonus_.defense + step_delta.defense);
        current_bonus_.speed = static_cast<std::int16_t>(current_bonus_.speed + step_delta.speed);
        current_bonus_.brains = static_cast<std::int16_t>(current_bonus_.brains + step_delta.brains);

        auto it = std::find_if(unlocked_forms_.begin(), unlocked_forms_.end(),
                               [new_species](const UnlockedForm &f) { return f.species_id == new_species; });
        if (it != unlocked_forms_.end()) {
            it->stage = new_stage;
            it->bonus_from_rookie = current_bonus_;
        } else {
            unlocked_forms_.push_back(UnlockedForm{new_species, new_stage, current_bonus_});
        }
    }

    active_species_ = new_species;
    active_stage_ = new_stage;
    if (new_stage > max_unlocked_stage_) {
        max_unlocked_stage_ = new_stage;
    }
}

void AnimeModeState::set_active_form(std::uint32_t species_id, std::uint8_t stage) {
    if (species_id == 0u) return;
    active_species_ = species_id;
    active_stage_ = stage;
    current_bonus_ = bonus_for_species(species_id);
    if (stage > max_unlocked_stage_) {
        max_unlocked_stage_ = stage;
    }
}

StatDelta AnimeModeState::bonus_for_species(std::uint32_t species_id) const {
    for (const UnlockedForm &f : unlocked_forms_) {
        if (f.species_id == species_id) return f.bonus_from_rookie;
    }
    return {};
}

PartnerStats AnimeModeState::compute_form_stats(const PartnerStats &current, std::uint32_t from_species,
                                                  std::uint32_t to_species) const {
    const StatDelta from_b = bonus_for_species(from_species);
    const StatDelta to_b = bonus_for_species(to_species);
    return PartnerStats{
        clamp_u32(static_cast<std::int64_t>(current.max_hp) - from_b.hp + to_b.hp, 1, 9999),
        clamp_u32(static_cast<std::int64_t>(current.max_mp) - from_b.mp + to_b.mp, 1, 9999),
        clamp_u16(static_cast<std::int32_t>(current.offense) - from_b.offense + to_b.offense, 1, 999),
        clamp_u16(static_cast<std::int32_t>(current.defense) - from_b.defense + to_b.defense, 1, 999),
        clamp_u16(static_cast<std::int32_t>(current.speed) - from_b.speed + to_b.speed, 1, 999),
        clamp_u16(static_cast<std::int32_t>(current.brains) - from_b.brains + to_b.brains, 1, 999),
    };
}

bool AnimeModeState::can_trigger_evolution(std::uint8_t tiredness, bool hungry,
                                           std::uint32_t now_seconds) const {
    return !hungry && tiredness < 80u && now_seconds >= revert_cooldown_until_;
}

std::uint32_t AnimeModeState::cooldown_remaining(std::uint32_t now_seconds) const {
    return now_seconds < revert_cooldown_until_ ? (revert_cooldown_until_ - now_seconds) : 0u;
}

void AnimeModeState::mark_reverted(std::uint32_t now_seconds, std::uint32_t cooldown_seconds) {
    revert_cooldown_until_ = now_seconds + cooldown_seconds;
}

} // namespace redigitize
