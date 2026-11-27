#include "gameplay_mods.hpp"

#include "anime_mode.hpp"
#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace redigitize {
namespace {

constexpr std::uint32_t kBattleAiUpdateAddr = 0x088293A4u;
constexpr std::uint32_t kBattleSteeringUpdateAddr = 0x0882F198u;
constexpr std::uint32_t kActionWaitUpdateAddr = 0x08841D8Cu;
constexpr std::uint32_t kEvalTimerWaitResetAddr = 0x08A07B84u;
constexpr std::uint32_t kPartnerAdvanceTimeAddr = 0x08894694u;
constexpr std::uint32_t kPartnerEvolveAddr = 0x088955C0u;
constexpr std::uint32_t kPlayerMoveUpdateAddr = 0x088B9364u;
constexpr std::uint32_t kGetGlobalKeepHandleAddr = 0x089084F4u;
constexpr std::uint32_t kGetResourceDataPtrAddr = 0x089D047Cu;
constexpr std::uint32_t kPadIndexAddr = 0x08B4BB68u;
constexpr std::uint32_t kTextSpeedTableAddr = 0x08B46F20u;

constexpr std::uint32_t kBattleAiCooldownTimerOff = 0xF8u;
constexpr std::uint32_t kBattleAiCooldownFlagOff = 0xFCu;
constexpr std::uint32_t kBattleSteeringDxOff = 0x34u;
constexpr std::uint32_t kBattleSteeringDzOff = 0x38u;
constexpr std::uint32_t kActionWaitElapsedOff = 0x24u;
constexpr std::uint32_t kEvalTimerWaitTicksOff = 0x08u;

constexpr std::uint32_t kPlayerMoveActiveOff = 0x58u;
constexpr std::uint32_t kPlayerMoveRunSpeedOff = 0x64u;
constexpr std::uint32_t kPlayerMoveWalkSpeedOff = 0x68u;
constexpr std::uint32_t kPadStickXOff = 0x14u;
constexpr std::uint32_t kPadStickYOff = 0x18u;

constexpr std::uint32_t kSaveStateBase = 0x08B7B220u;
constexpr std::uint32_t kPartnerArrayOff = 0x0F24u;
constexpr std::uint32_t kPartnerStride = 0x58u;
constexpr std::uint32_t kPartnerMaxHpOff = 0x10u;
constexpr std::uint32_t kPartnerMaxMpOff = 0x18u;
constexpr std::uint32_t kPartnerOffenseOff = 0x1Cu;
constexpr std::uint32_t kPartnerDefenseOff = 0x1Eu;
constexpr std::uint32_t kPartnerSpeedOff = 0x20u;
constexpr std::uint32_t kPartnerBrainsOff = 0x22u;
constexpr std::uint32_t kActivePartnerIdxOff = 0x12D8u;
constexpr std::uint32_t kLifespanRemainingOff = 0x1384u;
constexpr std::uint32_t kDyingCountdownOff = 0x1398u;
constexpr std::uint32_t kHungerTimer1Off = 0x13BCu;
constexpr std::uint32_t kHungerTimer2Off = 0x13C0u;
constexpr std::uint32_t kHungerTimer3Off = 0x13C4u;
constexpr std::uint32_t kKcapMagic = 0x5041434Bu;

psprecomp::Runtime::RecompiledFunction g_orig_battle_ai_update = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_battle_steering_update = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_action_wait_update = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_eval_timer_wait_reset = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_partner_advance_time = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_partner_evolve = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_player_move_update = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_get_global_keep_handle = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_get_resource_data_ptr = nullptr;

AnimeModeState g_anime_state;
std::uint32_t g_species_handle = 0u;
std::uint32_t g_species_kcap_ptr = 0u;

bool env_truthy(const char *name) {
    const char *v = std::getenv(name);
    return v != nullptr && *v != '\0' && std::strcmp(v, "0") != 0;
}

float load_f32(psprecomp::CorpusRuntime &mem, std::uint32_t address) {
    const std::uint32_t bits = mem.aot_load32(address);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

void store_f32(psprecomp::CorpusRuntime &mem, std::uint32_t address, float v) {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    mem.aot_store32(address, bits);
}

void get_global_keep_handle_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t table_index = ctx.gpr[4];
    if (g_orig_get_global_keep_handle != nullptr) g_orig_get_global_keep_handle(runtime, ctx);
    if (table_index == 0u && ctx.gpr[2] != 0u) {
        g_species_handle = ctx.gpr[2];
    }
}

void get_resource_data_ptr_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t handle = ctx.gpr[4];
    if (g_orig_get_resource_data_ptr != nullptr) g_orig_get_resource_data_ptr(runtime, ctx);
    if (g_species_handle != 0u && handle == g_species_handle && ctx.gpr[2] != 0u) {
        g_species_kcap_ptr = ctx.gpr[2];
    }
}

std::uint32_t read_active_partner_species(psprecomp::CorpusRuntime &mem) {
    const std::uint32_t active_idx = mem.aot_load32(kSaveStateBase + kActivePartnerIdxOff);
    if (active_idx >= 8u) return 0u;
    return mem.aot_load32(kSaveStateBase + kPartnerArrayOff + active_idx * kPartnerStride);
}

PartnerStats read_partner_stats(psprecomp::CorpusRuntime &mem, std::uint32_t active_idx) {
    if (active_idx >= 8u) return {};
    const std::uint32_t base = kSaveStateBase + kPartnerArrayOff + active_idx * kPartnerStride;
    return PartnerStats{
        mem.aot_load32(base + kPartnerMaxHpOff),
        mem.aot_load32(base + kPartnerMaxMpOff),
        mem.aot_load16(base + kPartnerOffenseOff),
        mem.aot_load16(base + kPartnerDefenseOff),
        mem.aot_load16(base + kPartnerSpeedOff),
        mem.aot_load16(base + kPartnerBrainsOff),
    };
}

std::uint8_t read_species_stage(psprecomp::CorpusRuntime &mem, std::uint32_t species_id) {
    if (g_species_kcap_ptr == 0u || species_id == 0u) return 0u;

    const std::uint32_t idx = (species_id > 160u ? 160u : species_id) - 1u;
    if (mem.aot_load32(g_species_kcap_ptr) != kKcapMagic) return 0u;

    const std::uint32_t count = mem.aot_load32(g_species_kcap_ptr + 0x10u);
    if (idx >= count) return 0u;

    const std::uint32_t flags = mem.aot_load32(g_species_kcap_ptr + 0x0Cu);
    const std::uint32_t table_off = mem.aot_load32(g_species_kcap_ptr + 0x18u);
    std::uint32_t entry_ptr = 0u;
    if ((flags & 1u) != 0u) {
        const std::uint32_t base_off = mem.aot_load32(g_species_kcap_ptr + table_off);
        const std::uint32_t stride = mem.aot_load32(g_species_kcap_ptr + table_off + 4u);
        entry_ptr = g_species_kcap_ptr + base_off + idx * stride;
    } else {
        const std::uint32_t item_off = mem.aot_load32(g_species_kcap_ptr + table_off + idx * 8u);
        entry_ptr = g_species_kcap_ptr + item_off;
    }
    return mem.aot_load8(entry_ptr + 0x06u);
}

void partner_evolve_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    auto &mem = runtime.memory();
    const std::uint32_t active_idx = mem.aot_load32(kSaveStateBase + kActivePartnerIdxOff);
    const std::uint32_t old_species = read_active_partner_species(mem);
    const std::uint8_t old_stage = read_species_stage(mem, old_species);
    const PartnerStats before = read_partner_stats(mem, active_idx);

    if (g_orig_partner_evolve != nullptr) g_orig_partner_evolve(runtime, ctx);

    const std::uint32_t new_species = read_active_partner_species(mem);
    const std::uint8_t new_stage = read_species_stage(mem, new_species);
    const PartnerStats after = read_partner_stats(mem, active_idx);
    g_anime_state.on_evolution(old_species, old_stage, new_species, new_stage, before, after);
}

void partner_advance_time_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    auto &mem = runtime.memory();
    const std::uint32_t old_life = mem.aot_load32(kSaveStateBase + kLifespanRemainingOff);
    const std::uint32_t old_dying = mem.aot_load32(kSaveStateBase + kDyingCountdownOff);
    const std::array<std::uint32_t, 3> old_hunger = {
        mem.aot_load32(kSaveStateBase + kHungerTimer1Off),
        mem.aot_load32(kSaveStateBase + kHungerTimer2Off),
        mem.aot_load32(kSaveStateBase + kHungerTimer3Off),
    };

    if (g_orig_partner_advance_time != nullptr) g_orig_partner_advance_time(runtime, ctx);

    const std::uint32_t species_id = read_active_partner_species(mem);
    const std::uint8_t stage = read_species_stage(mem, species_id);
    g_anime_state.on_partner_observed(species_id, stage);

    const std::uint32_t new_life = mem.aot_load32(kSaveStateBase + kLifespanRemainingOff);
    if (old_life > new_life) {
        const std::uint32_t refund = g_anime_state.compute_lifespan_refund(old_life - new_life, stage);
        if (refund > 0u) {
            mem.aot_store32(kSaveStateBase + kLifespanRemainingOff, new_life + refund);
            if (new_life == 0u && old_dying == 0u) {
                mem.aot_store32(kSaveStateBase + kDyingCountdownOff, 0u);
            }
        }
    }

    static constexpr std::array<std::uint32_t, 3> kHungerOffs = {
        kHungerTimer1Off,
        kHungerTimer2Off,
        kHungerTimer3Off,
    };
    for (std::size_t i = 0; i < kHungerOffs.size(); ++i) {
        const std::uint32_t new_h = mem.aot_load32(kSaveStateBase + kHungerOffs[i]);
        if (old_hunger[i] > new_h) {
            const std::uint32_t extra = g_anime_state.compute_extra_hunger_drain(old_hunger[i] - new_h, stage);
            if (extra > 0u) {
                const std::uint32_t drain = std::min(new_h, extra);
                mem.aot_store32(kSaveStateBase + kHungerOffs[i], new_h - drain);
            }
        }
    }
}

void battle_ai_update_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t self = ctx.gpr[4];
    if (self != 0u && runtime.memory().aot_load8(self + kBattleAiCooldownFlagOff) != 0u) {
        const std::uint32_t bits = runtime.memory().aot_load32(self + kBattleAiCooldownTimerOff);
        float timer = 0.0f;
        std::memcpy(&timer, &bits, sizeof(timer));
        timer *= 0.55f;
        std::uint32_t scaled_bits = 0u;
        std::memcpy(&scaled_bits, &timer, sizeof(scaled_bits));
        runtime.memory().aot_store32(self + kBattleAiCooldownTimerOff, scaled_bits);
    }
    if (g_orig_battle_ai_update != nullptr) g_orig_battle_ai_update(runtime, ctx);
}

void action_wait_update_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t self = ctx.gpr[4];
    const std::int32_t before =
        self != 0u ? static_cast<std::int32_t>(runtime.memory().aot_load32(self + kActionWaitElapsedOff)) : 0;
    if (g_orig_action_wait_update != nullptr) g_orig_action_wait_update(runtime, ctx);
    if (self != 0u) {
        const std::int32_t after =
            static_cast<std::int32_t>(runtime.memory().aot_load32(self + kActionWaitElapsedOff));
        if (after > before) {
            runtime.memory().aot_store32(self + kActionWaitElapsedOff,
                                         static_cast<std::uint32_t>(after + (after - before)));
        }
    }
}

void eval_timer_wait_reset_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t self = ctx.gpr[4];
    if (g_orig_eval_timer_wait_reset != nullptr) g_orig_eval_timer_wait_reset(runtime, ctx);
    if (self != 0u) {
        const std::uint32_t wait_ticks = runtime.memory().aot_load32(self + kEvalTimerWaitTicksOff);
        runtime.memory().aot_store32(self + kEvalTimerWaitTicksOff, wait_ticks / 2u);
    }
}

void battle_steering_update_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t self = ctx.gpr[4];
    if (g_orig_battle_steering_update != nullptr) g_orig_battle_steering_update(runtime, ctx);
    if (self != 0u) {
        auto &mem = runtime.memory();
        const float dx = load_f32(mem, self + kBattleSteeringDxOff);
        const float dz = load_f32(mem, self + kBattleSteeringDzOff);
        if (std::isfinite(dx) && std::isfinite(dz) && (dx != 0.0f || dz != 0.0f)) {
            store_f32(mem, self + kBattleSteeringDxOff, dx * 1.35f);
            store_f32(mem, self + kBattleSteeringDzOff, dz * 1.35f);
        }
    }
}

void player_move_update_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t self = ctx.gpr[4];
    auto &mem = runtime.memory();
    if (self == 0u || mem.aot_load32(self + kPlayerMoveActiveOff) == 0u) {
        if (g_orig_player_move_update != nullptr) g_orig_player_move_update(runtime, ctx);
        return;
    }

    const float base_run = load_f32(mem, self + kPlayerMoveRunSpeedOff);
    const float base_walk = load_f32(mem, self + kPlayerMoveWalkSpeedOff);
    if (!(std::isfinite(base_run) && std::isfinite(base_walk) && base_run > 0.0f && base_walk > 0.0f)) {
        if (g_orig_player_move_update != nullptr) g_orig_player_move_update(runtime, ctx);
        return;
    }

    const std::uint32_t pad_id = mem.aot_load32(kPadIndexAddr);
    const std::uint32_t pad_addr =
        (pad_id == 0u) ? 0x08B823C0u : (pad_id == 0xFFFFFFFDu ? 0x08B823ECu : 0x08B822A0u);
    const float sx = load_f32(mem, pad_addr + kPadStickXOff);
    const float sy = load_f32(mem, pad_addr + kPadStickYOff);
    const float mag = std::clamp(std::hypot(sx, sy), 0.0f, 1.0f);

    if (mag > 0.0f) {
        const float min_walk = base_walk * 0.70f;
        const float max_run = base_run * 1.30f;
        const float analog_speed = min_walk + (max_run - min_walk) * mag;
        const float sprint_speed = base_run * 1.75f * std::max(mag, 0.45f);
        store_f32(mem, self + kPlayerMoveRunSpeedOff, analog_speed);
        store_f32(mem, self + kPlayerMoveWalkSpeedOff, sprint_speed);
    }

    if (g_orig_player_move_update != nullptr) g_orig_player_move_update(runtime, ctx);

    store_f32(mem, self + kPlayerMoveRunSpeedOff, base_run);
    store_f32(mem, self + kPlayerMoveWalkSpeedOff, base_walk);
}

bool install_hook(psprecomp::Runtime &runtime, std::uint32_t address,
                  psprecomp::Runtime::RecompiledFunction wrapper,
                  psprecomp::Runtime::RecompiledFunction &orig_out, const char *name) {
    orig_out = runtime.registered_function(address);
    if (orig_out == nullptr) {
        std::cerr << "[mods] warning: 0x" << std::hex << address << std::dec << " not registered\n";
        return false;
    }
    runtime.register_function(address, wrapper, name);
    return true;
}

bool patch_text_speed_table(psprecomp::Runtime &runtime) {
    static constexpr std::array<std::uint32_t, 5> kExpected = {300u, 450u, 600u, 750u, 900u};
    static constexpr std::array<std::uint32_t, 5> kPatched = {100u, 150u, 200u, 250u, 300u};

    for (std::size_t i = 0; i < kExpected.size(); ++i) {
        const std::uint32_t val =
            runtime.memory().aot_load32(kTextSpeedTableAddr + static_cast<std::uint32_t>(i * 4u));
        if (val != kExpected[i]) {
            std::cerr << "[mods] warning: unexpected text speed table at 0x" << std::hex << kTextSpeedTableAddr
                      << std::dec << "\n";
            return false;
        }
    }
    for (std::size_t i = 0; i < kPatched.size(); ++i) {
        runtime.memory().aot_store32(kTextSpeedTableAddr + static_cast<std::uint32_t>(i * 4u), kPatched[i]);
    }
    return true;
}

} // namespace

void install_gameplay_mods(psprecomp::Runtime &runtime) {
    g_orig_battle_ai_update = nullptr;
    g_orig_battle_steering_update = nullptr;
    g_orig_action_wait_update = nullptr;
    g_orig_eval_timer_wait_reset = nullptr;
    g_orig_partner_advance_time = nullptr;
    g_orig_partner_evolve = nullptr;
    g_orig_player_move_update = nullptr;
    g_orig_get_global_keep_handle = nullptr;
    g_orig_get_resource_data_ptr = nullptr;
    g_anime_state.reset();
    g_species_handle = 0u;
    g_species_kcap_ptr = 0u;

    std::vector<std::string> active;

    if (!env_truthy("REDIGITIZE_NO_SMART_AI")) {
        const bool ok1 = install_hook(runtime, kBattleAiUpdateAddr, &battle_ai_update_wrapper,
                                      g_orig_battle_ai_update, "redigitize_BattleAI_update");
        const bool ok2 = install_hook(runtime, kActionWaitUpdateAddr, &action_wait_update_wrapper,
                                      g_orig_action_wait_update, "redigitize_ActionWait_update");
        const bool ok3 = install_hook(runtime, kEvalTimerWaitResetAddr, &eval_timer_wait_reset_wrapper,
                                      g_orig_eval_timer_wait_reset, "redigitize_EvalTimerWait_reset");
        const bool ok4 = install_hook(runtime, kBattleSteeringUpdateAddr, &battle_steering_update_wrapper,
                                      g_orig_battle_steering_update, "redigitize_BattleSteering_update");
        if (ok1 || ok2 || ok3 || ok4) active.emplace_back("smart-ai");
    }

    if (!env_truthy("REDIGITIZE_NO_DOUBLE_LIFESPAN") && !env_truthy("REDIGITIZE_NO_STAGE_LIFESPAN")) {
        install_hook(runtime, kGetGlobalKeepHandleAddr, &get_global_keep_handle_wrapper,
                     g_orig_get_global_keep_handle, "redigitize_GetGlobalKeepHandle");
        install_hook(runtime, kGetResourceDataPtrAddr, &get_resource_data_ptr_wrapper,
                     g_orig_get_resource_data_ptr, "redigitize_GetResourceDataPtr");
        install_hook(runtime, kPartnerEvolveAddr, &partner_evolve_wrapper,
                     g_orig_partner_evolve, "redigitize_Partner_evolve");
        if (install_hook(runtime, kPartnerAdvanceTimeAddr, &partner_advance_time_wrapper,
                         g_orig_partner_advance_time, "redigitize_Partner_advance_time")) {
            active.emplace_back("stage-lifespan");
        }
    }

    if (!env_truthy("REDIGITIZE_NO_FAST_TEXT")) {
        if (patch_text_speed_table(runtime)) {
            active.emplace_back("fast-text");
        }
    }

    if (!env_truthy("REDIGITIZE_NO_ANALOG_RUN")) {
        if (install_hook(runtime, kPlayerMoveUpdateAddr, &player_move_update_wrapper,
                         g_orig_player_move_update, "redigitize_PlayerMove_update")) {
            active.emplace_back("analog-run");
        }
    }

    std::cerr << "[mods] active: ";
    if (active.empty()) {
        std::cerr << "none";
    } else {
        for (std::size_t i = 0; i < active.size(); ++i) {
            if (i > 0u) std::cerr << ", ";
            std::cerr << active[i];
        }
    }
    std::cerr << "\n";
}

} // namespace redigitize
