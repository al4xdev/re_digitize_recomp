#include "anime_mode.hpp"

#include <cassert>
#include <cstdint>

namespace {

void test_lifespan_drain_by_stage() {
    assert(redigitize::AnimeModeState::lifespan_drain_quarters(1u) == 1u);
    assert(redigitize::AnimeModeState::lifespan_drain_quarters(3u) == 1u);
    assert(redigitize::AnimeModeState::lifespan_drain_quarters(4u) == 2u);
    assert(redigitize::AnimeModeState::lifespan_drain_quarters(5u) == 3u);
    assert(redigitize::AnimeModeState::lifespan_drain_quarters(6u) == 4u);
    assert(redigitize::AnimeModeState::lifespan_drain_quarters(0u) == 2u);

    redigitize::AnimeModeState state;
    std::uint32_t rookie_effective = 0u;
    for (int i = 0; i < 4; ++i) {
        rookie_effective += (1u - state.compute_lifespan_refund(1u, 3u));
    }
    assert(rookie_effective == 1u);

    std::uint32_t champ_effective = 0u;
    for (int i = 0; i < 4; ++i) {
        champ_effective += (1u - state.compute_lifespan_refund(1u, 4u));
    }
    assert(champ_effective == 2u);

    std::uint32_t ult_effective = 0u;
    for (int i = 0; i < 4; ++i) {
        ult_effective += (1u - state.compute_lifespan_refund(1u, 5u));
    }
    assert(ult_effective == 3u);

    assert(state.compute_lifespan_refund(10u, 6u) == 0u);
}

void test_max_stage_hunger_scaling() {
    redigitize::AnimeModeState state;
    state.on_partner_observed(10u, 3u);
    assert(state.compute_extra_hunger_drain(4u, 3u) == 0u);

    state.on_evolution(10u, 3u, 20u, 4u, {1000, 800, 100, 100, 100, 100}, {1500, 1100, 140, 130, 125, 120});
    state.on_evolution(20u, 4u, 30u, 5u, {1500, 1100, 140, 130, 125, 120}, {2200, 1600, 210, 190, 180, 175});
    state.on_evolution(30u, 5u, 40u, 6u, {2200, 1600, 210, 190, 180, 175}, {3200, 2400, 300, 280, 260, 250});

    assert(state.max_unlocked_stage() == 6u);
    assert(state.compute_extra_hunger_drain(4u, 6u) == 0u);
    assert(state.compute_extra_hunger_drain(4u, 3u) == 3u);
    assert(state.compute_extra_hunger_drain(4u, 4u) == 2u);
    assert(state.compute_extra_hunger_drain(4u, 5u) == 1u);
}

void test_stat_bonus_revert_and_rebirth() {
    redigitize::AnimeModeState state;
    const redigitize::PartnerStats rookie_base{1000, 800, 100, 90, 80, 70};
    const redigitize::PartnerStats champ_stats{1500, 1100, 150, 130, 110, 95};
    const redigitize::PartnerStats mega_stats{3000, 2200, 320, 290, 250, 220};

    state.on_partner_observed(10u, 3u);
    state.on_evolution(10u, 3u, 20u, 4u, rookie_base, champ_stats);
    state.on_evolution(20u, 4u, 40u, 6u, champ_stats, mega_stats);

    assert(state.base_rookie_species() == 10u);
    assert(state.unlocked_forms().size() == 3u);

    const redigitize::PartnerStats mega_with_training{3200, 2300, 350, 310, 270, 240};
    const redigitize::PartnerStats reverted = state.compute_form_stats(mega_with_training, 40u, 10u);
    assert(reverted.max_hp == 1200u);
    assert(reverted.max_mp == 900u);
    assert(reverted.offense == 130u);
    assert(reverted.defense == 110u);
    assert(reverted.speed == 100u);
    assert(reverted.brains == 90u);

    const redigitize::PartnerStats re_evolved = state.compute_form_stats(reverted, 10u, 40u);
    assert(re_evolved.max_hp == mega_with_training.max_hp);
    assert(re_evolved.offense == mega_with_training.offense);

    state.on_evolution(40u, 6u, 1u, 1u, re_evolved, {500, 400, 40, 40, 40, 40});
    assert(state.max_unlocked_stage() == 1u);
    assert(state.base_rookie_species() == 0u);
    assert(state.unlocked_forms().empty());
}

void test_cooldown_and_care_guards() {
    redigitize::AnimeModeState state;
    assert(state.can_trigger_evolution(10u, false, 1000u));
    assert(!state.can_trigger_evolution(85u, false, 1000u));
    assert(!state.can_trigger_evolution(10u, true, 1000u));

    state.mark_reverted(1000u, 1800u);
    assert(!state.can_trigger_evolution(10u, false, 1500u));
    assert(state.cooldown_remaining(1500u) == 1300u);
    assert(state.can_trigger_evolution(10u, false, 2800u));
    assert(state.cooldown_remaining(2800u) == 0u);
}

void test_phase_c_helpers_and_round_trip() {
    const auto c4 = redigitize::AnimeModeState::evolution_cost_for_stage(4u);
    const auto c5 = redigitize::AnimeModeState::evolution_cost_for_stage(5u);
    const auto c6 = redigitize::AnimeModeState::evolution_cost_for_stage(6u);
    const auto c3 = redigitize::AnimeModeState::evolution_cost_for_stage(3u);
    assert(c4.tiredness_add == 8u && c4.hunger_drain == 1800u);
    assert(c5.tiredness_add == 15u && c5.hunger_drain == 3600u);
    assert(c6.tiredness_add == 24u && c6.hunger_drain == 5400u);
    assert(c3.tiredness_add == 0u && c3.hunger_drain == 0u);

    assert(redigitize::AnimeModeState::scale_current_resource(0u, 1000u, 2000u) == 0u);
    assert(redigitize::AnimeModeState::scale_current_resource(500u, 1000u, 2000u) == 1000u);
    assert(redigitize::AnimeModeState::scale_current_resource(1000u, 2000u, 1000u) == 500u);
    assert(redigitize::AnimeModeState::scale_current_resource(1u, 10000u, 100u) == 1u);
    assert(redigitize::AnimeModeState::scale_current_resource(2500u, 1000u, 2000u) == 2000u);

    assert(!redigitize::AnimeModeState::should_auto_revert(3u, 0u, 100u));
    assert(redigitize::AnimeModeState::should_auto_revert(4u, 0u, 10u));
    assert(redigitize::AnimeModeState::should_auto_revert(5u, 500u, 95u));
    assert(!redigitize::AnimeModeState::should_auto_revert(5u, 500u, 94u));

    redigitize::AnimeModeState state;
    const redigitize::PartnerStats rookie{1000, 800, 100, 90, 80, 70};
    const redigitize::PartnerStats champ{1500, 1100, 150, 130, 110, 95};
    const redigitize::PartnerStats ult{2200, 1600, 220, 190, 160, 140};

    state.on_partner_observed(10u, 3u);
    state.on_evolution(10u, 3u, 20u, 4u, rookie, champ);
    state.on_evolution(20u, 4u, 30u, 5u, champ, ult);

    const redigitize::PartnerStats reverted = state.compute_form_stats(ult, 30u, 10u);
    state.set_active_form(10u, 3u);
    assert(state.active_species() == 10u);
    assert(state.active_stage() == 3u);
    assert(state.unlocked_forms().size() == 3u);
    assert(reverted.max_hp == rookie.max_hp);
    assert(reverted.offense == rookie.offense);

    const redigitize::PartnerStats to_champ = state.compute_form_stats(reverted, 10u, 20u);
    state.set_active_form(20u, 4u);
    assert(state.active_species() == 20u);
    assert(state.active_stage() == 4u);
    assert(to_champ.max_hp == champ.max_hp);
    assert(to_champ.offense == champ.offense);
}

} // namespace

int main() {
    test_lifespan_drain_by_stage();
    test_max_stage_hunger_scaling();
    test_stat_bonus_revert_and_rebirth();
    test_cooldown_and_care_guards();
    test_phase_c_helpers_and_round_trip();
    return 0;
}
