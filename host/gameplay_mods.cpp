#include "gameplay_mods.hpp"

#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace redigitize {
namespace {

constexpr std::uint32_t kBattleAiUpdateAddr = 0x088293A4u;
constexpr std::uint32_t kActionWaitUpdateAddr = 0x08841D8Cu;
constexpr std::uint32_t kEvalTimerWaitResetAddr = 0x08A07B84u;
constexpr std::uint32_t kPartnerAdvanceTimeAddr = 0x08894694u;
constexpr std::uint32_t kTextSpeedTableAddr = 0x08B46F20u;

constexpr std::uint32_t kBattleAiCooldownTimerOff = 0xF8u;
constexpr std::uint32_t kBattleAiCooldownFlagOff = 0xFCu;
constexpr std::uint32_t kActionWaitElapsedOff = 0x24u;
constexpr std::uint32_t kEvalTimerWaitTicksOff = 0x08u;

constexpr std::uint32_t kSaveStateBase = 0x08B7B220u;
constexpr std::uint32_t kLifespanRemainingOff = 0x1384u;
constexpr std::uint32_t kDyingCountdownOff = 0x1398u;

psprecomp::Runtime::RecompiledFunction g_orig_battle_ai_update = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_action_wait_update = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_eval_timer_wait_reset = nullptr;
psprecomp::Runtime::RecompiledFunction g_orig_partner_advance_time = nullptr;

std::uint32_t g_lifespan_parity = 0u;

bool env_truthy(const char *name) {
    const char *v = std::getenv(name);
    return v != nullptr && *v != '\0' && std::strcmp(v, "0") != 0;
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

void partner_advance_time_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t old_life = runtime.memory().aot_load32(kSaveStateBase + kLifespanRemainingOff);
    const std::uint32_t old_dying = runtime.memory().aot_load32(kSaveStateBase + kDyingCountdownOff);

    if (g_orig_partner_advance_time != nullptr) g_orig_partner_advance_time(runtime, ctx);

    const std::uint32_t new_life = runtime.memory().aot_load32(kSaveStateBase + kLifespanRemainingOff);
    if (old_life > new_life) {
        const std::uint32_t delta = old_life - new_life;
        const std::uint32_t sum = delta + g_lifespan_parity;
        const std::uint32_t refund = sum / 2u;
        g_lifespan_parity = sum & 1u;
        const std::uint32_t adjusted = new_life + refund;
        runtime.memory().aot_store32(kSaveStateBase + kLifespanRemainingOff, adjusted);
        if (new_life == 0u && adjusted > 0u && old_dying == 0u) {
            runtime.memory().aot_store32(kSaveStateBase + kDyingCountdownOff, 0u);
        }
    }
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
    g_orig_action_wait_update = nullptr;
    g_orig_eval_timer_wait_reset = nullptr;
    g_orig_partner_advance_time = nullptr;
    g_lifespan_parity = 0u;

    std::vector<std::string> active;

    if (!env_truthy("REDIGITIZE_NO_SMART_AI")) {
        const bool ok1 = install_hook(runtime, kBattleAiUpdateAddr, &battle_ai_update_wrapper,
                                      g_orig_battle_ai_update, "redigitize_BattleAI_update");
        const bool ok2 = install_hook(runtime, kActionWaitUpdateAddr, &action_wait_update_wrapper,
                                      g_orig_action_wait_update, "redigitize_ActionWait_update");
        const bool ok3 = install_hook(runtime, kEvalTimerWaitResetAddr, &eval_timer_wait_reset_wrapper,
                                      g_orig_eval_timer_wait_reset, "redigitize_EvalTimerWait_reset");
        if (ok1 || ok2 || ok3) active.emplace_back("smart-ai");
    }

    if (!env_truthy("REDIGITIZE_NO_DOUBLE_LIFESPAN")) {
        if (install_hook(runtime, kPartnerAdvanceTimeAddr, &partner_advance_time_wrapper,
                         g_orig_partner_advance_time, "redigitize_Partner_advance_time")) {
            active.emplace_back("double-lifespan");
        }
    }

    if (!env_truthy("REDIGITIZE_NO_FAST_TEXT")) {
        if (patch_text_speed_table(runtime)) {
            active.emplace_back("fast-text");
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
