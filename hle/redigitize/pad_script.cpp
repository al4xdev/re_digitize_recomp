// Scripted pad input for headless runs: <prefix>_PAD_SCRIPT.
//
// The framework's own input script (<prefix>_INPUT_SCRIPT) is driven by the
// window's event pump, so it needs the renderer, and a renderer-less run has
// no pad at all. This overlays buttons on what sceCtrlReadBufferPositive and
// sceCtrlPeekBufferPositive return, which is enough to find out whether a game
// is waiting for a button. It does nothing unless the variable is set.
//
// Syntax: "READ:BUTTONS[:HOLD];..." where READ counts the game's calls to
// sceCtrlReadBufferPositive (about two per frame for this game), BUTTONS are
// names joined with '+' (cross, circle, square, triangle, start, select, up,
// down, left, right, l, r) and HOLD is how many reads the press lasts (10 by
// default). Example: "1500:circle;2500:start+circle:20".
//
// The overlay is written after the framework's handler has filled the buffer.
// That handler has already returned its result by then, but nothing runs in
// the guest until this one returns, so the game sees the buttons.

#include "registrations.hpp"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace redigitize {
namespace {

namespace ext = portablekit::hle_extension;

struct Press {
    std::uint64_t first_read;
    std::uint64_t last_read;
    std::uint32_t buttons;
};

// The console's button bits (SceCtrlData::Buttons).
std::uint32_t button_bit(const std::string &name) {
    if (name == "select") return 0x1u;
    if (name == "start") return 0x8u;
    if (name == "up") return 0x10u;
    if (name == "right") return 0x20u;
    if (name == "down") return 0x40u;
    if (name == "left") return 0x80u;
    if (name == "l") return 0x100u;
    if (name == "r") return 0x200u;
    if (name == "triangle") return 0x1000u;
    if (name == "circle") return 0x2000u;
    if (name == "cross") return 0x4000u;
    if (name == "square") return 0x8000u;
    return 0u;
}

std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> parts;
    std::stringstream stream(text);
    for (std::string part; std::getline(stream, part, separator);) parts.push_back(part);
    return parts;
}

const std::vector<Press> &script() {
    static const std::vector<Press> presses = [] {
        std::vector<Press> parsed;
        const char *text = ext::env("PAD_SCRIPT");
        if (text == nullptr) return parsed;
        for (const std::string &step : split(text, ';')) {
            const auto fields = split(step, ':');
            if (fields.size() < 2u) continue;
            std::uint32_t buttons = 0u;
            for (const std::string &name : split(fields[1], '+')) buttons |= button_bit(name);
            const std::uint64_t first = std::strtoull(fields[0].c_str(), nullptr, 10);
            const std::uint64_t hold = fields.size() > 2u ? std::strtoull(fields[2].c_str(), nullptr, 10) : 10u;
            if (buttons != 0u) parsed.push_back({first, first + (hold != 0u ? hold - 1u : 0u), buttons});
        }
        std::cerr << "[redigitize] pad script: " << parsed.size() << " presses\n";
        return parsed;
    }();
    return presses;
}

std::uint32_t held_at(std::uint64_t read) {
    std::uint32_t buttons = 0u;
    for (const Press &press : script())
        if (read >= press.first_read && read <= press.last_read) buttons |= press.buttons;
    return buttons;
}

void overlay(ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous, bool counts) {
    static std::uint64_t reads = 0u;
    static std::uint32_t last = 0u; // buttons of the previous call, to log only changes
    const std::uint32_t buffer = ext::arg(ctx, 0);
    const std::uint32_t requested = std::min<std::uint32_t>(std::max<std::uint32_t>(ext::arg(ctx, 1), 1u), 64u);
    previous(rt, ctx);
    const std::uint32_t buttons = held_at(reads);
    if (counts) ++reads;
    if (buttons == 0u) {
        last = 0u;
        return;
    }
    ext::GuestMemory &memory = rt.memory();
    // The result is the number of samples written, never more than asked for.
    const std::uint32_t written = std::min(ctx.gpr[2], requested);
    for (std::uint32_t i = 0; i < std::max(written, 1u); ++i)
        memory.store32(buffer + i * 16u + 4u, memory.load32(buffer + i * 16u + 4u) | buttons);
    if (std::exchange(last, buttons) != buttons)
        std::cerr << "[redigitize] t=" << ext::now_us() / 1000u << "ms pad script: buttons 0x" << std::hex << buttons << std::dec << " at read " << reads << "\n";
}

} // namespace

void add_pad_script(ext::Registry &registry) {
    if (script().empty()) return;
    registry.override_chained("sceCtrl", 0x1F803938u, "sceCtrlReadBufferPositive",
                              [](ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
                                  overlay(rt, ctx, previous, true);
                              });
    registry.override_chained("sceCtrl", 0x3A622550u, "sceCtrlPeekBufferPositive",
                              [](ext::Runtime &rt, ext::AllegrexContext &ctx, const ext::Handler &previous) {
                                  overlay(rt, ctx, previous, false);
                              });
}

} // namespace redigitize
