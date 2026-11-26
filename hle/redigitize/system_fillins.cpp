// Small system calls PortableKit leaves as logging stubs and this game makes
// at start-up.
//
// Names are checked, not recalled: for the scePower functions the NID is the
// first four bytes of SHA-1 of the name, read as a little-endian word, and it
// matches for every one below (checked by hashing the names). The
// SetCompiledSdkVersion family does not follow that rule (the firmware gave
// them their own NIDs), so 0x358CA1BB rests on two independent public NID
// tables naming it so and on what the game does with it: it is the first call
// of module_start and its argument is 0x06060010, "6.06".

#include "registrations.hpp"

#include <cstdio>
#include <string>

namespace redigitize {
namespace {

namespace ext = portablekit::hle_extension;

// The console the game sees: a PSP on its AC adapter with a full battery.
// A player on a laptop is not a reason to tell the game it is about to die.
constexpr std::uint32_t kBatteryPresent = 1u;
constexpr std::uint32_t kBatteryCharging = 0u;  // full: not charging
constexpr std::uint32_t kPowerOnline = 1u;      // AC adapter attached
constexpr std::uint32_t kBatteryLow = 0u;
constexpr std::uint32_t kBatteryPercent = 100u; // the game accepts 0..100, anything else reads as -1

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", value);
    return text;
}

void return_constant(ext::AllegrexContext &ctx, std::uint32_t value) { ext::finish(ctx, value); }

// What PortableKit's ATRAC3+ module answers when a game asks where a looping
// streamed track wants a second buffer (sceAtracGetSecondBufferInfo): none
// ever does, because looping is served from the bytes the game added the first
// time. These two follow that, so the three agree.
constexpr std::uint32_t kAtracSecondBufferNotNeeded = 0x80630022u;

} // namespace

void add_system_fillins(ext::Registry &registry) {
    // sceKernelSetCompiledSdkVersion606(version): records the SDK version the
    // game was built with, which firmware uses to pick compatibility
    // behaviour. Nothing here depends on it. Returns 0.
    registry.add("SysMemUserForUser", 0x358CA1BBu, "sceKernelSetCompiledSdkVersion606",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) {
                     // The first call of module_start, after the host has set up the
                     // memory stick and the disc: the earliest safe moment for the
                     // optional pre-install.
                     run_preinstall_if_requested();
                     ext::log_once("redigitize-sdk",
                                   "[redigitize] SDK version " + hex(ext::arg(ctx, 0)) + " recorded (0x06060010 is 6.06)");
                     return_constant(ctx, 0u);
                 });

    registry.add("scePower", 0x0AFD0D8Bu, "scePowerIsBatteryExist",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, kBatteryPresent); });
    registry.add("scePower", 0x1E490401u, "scePowerIsBatteryCharging",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, kBatteryCharging); });
    registry.add("scePower", 0x2085D15Du, "scePowerGetBatteryLifePercent",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, kBatteryPercent); });
    registry.add("scePower", 0x87440F5Eu, "scePowerIsPowerOnline",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, kPowerOnline); });
    registry.add("scePower", 0xD3075926u, "scePowerIsLowBattery",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, kBatteryLow); });

    // sceAtracIsSecondBufferNeeded(id): 0, no second buffer is needed. The game
    // asks it right after it sets up a streamed track (seen with a0 = 0).
    registry.add("sceAtrac3plus", 0xECA32A99u, "sceAtracIsSecondBufferNeeded",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, 0u); });
    // sceAtracSetSecondBuffer(id, buffer, size): nothing to set one for.
    registry.add("sceAtrac3plus", 0x83BF7AFDu, "sceAtracSetSecondBuffer",
                 [](ext::Runtime &, ext::AllegrexContext &ctx) { return_constant(ctx, kAtracSecondBufferNotNeeded); });
}

} // namespace redigitize
