#include "camera_driver.hpp"

#include "camera/camera_input.hpp"
#include "gameplay_mods.hpp"
#include "profile.hpp"
#include "psprecomp/common.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>

namespace redigitize {
namespace {

constexpr std::uint32_t kSceneTamerCameraInput = 0x088C4A70u;
constexpr std::uint32_t kPitchOffset = 0x0C8u;
constexpr std::uint32_t kYawOffset = 0x0CCu;
constexpr std::uint32_t kPitchBoundAOffset = 0x0D0u;
constexpr std::uint32_t kPitchBoundBOffset = 0x0D4u;
constexpr std::uint32_t kLockFlagOffset = 0x140u;
constexpr float kPi = 3.14159265358979323846f;

psprecomp::Runtime::RecompiledFunction g_orig_camera_input = nullptr;
std::uint32_t g_camera_addr = 0u;
std::uint64_t g_frame = 0u;
std::uint64_t g_seen_frame = 0u;
bool g_driving = false;

float read_f32(const std::uint8_t *base, std::uint32_t offset) {
    float v = 0.0f;
    std::memcpy(&v, base + offset, sizeof(v));
    return v;
}

void write_f32(std::uint8_t *base, std::uint32_t offset, float v) {
    std::memcpy(base + offset, &v, sizeof(v));
}

float wrap_angle(float angle) {
    while (angle >= kPi) angle -= 2.0f * kPi;
    while (angle < -kPi) angle += 2.0f * kPi;
    return angle;
}

void camera_input_wrapper(psprecomp::CorpusRuntime &runtime, psprecomp::AllegrexContext &ctx) {
    g_camera_addr = ctx.gpr[4];
    g_seen_frame = g_frame;
    if (g_orig_camera_input != nullptr) g_orig_camera_input(runtime, ctx);
}

void camera_frame(psprecomp::Runtime &runtime) {
    redigitize::tick_anime_mode(runtime);
    ++g_frame;
    if (portablekit::env_set("NO_ANALOG_CAMERA") || g_camera_addr == 0u || (g_frame - g_seen_frame) > 2u) {
        g_driving = false;
        portablekit::camera::discard();
        return;
    }

    g_driving = true;
    const portablekit::camera::Turn turn = portablekit::camera::take();
    if (turn.yaw_degrees == 0.0f && turn.pitch_degrees == 0.0f) return;

    try {
        std::uint8_t *mem = runtime.memory().raw_pointer(g_camera_addr, 0x148u);
        if (mem[kLockFlagOffset] != 0u) return;

        float pitch = read_f32(mem, kPitchOffset);
        float yaw = read_f32(mem, kYawOffset);
        const float b0 = read_f32(mem, kPitchBoundAOffset);
        const float b1 = read_f32(mem, kPitchBoundBOffset);

        const float deg_to_rad = kPi / 180.0f;
        yaw = wrap_angle(yaw - turn.yaw_degrees * deg_to_rad);
        pitch -= turn.pitch_degrees * deg_to_rad;
        if (std::isfinite(b0) && std::isfinite(b1) && std::fabs(b0 - b1) > 1e-4f) {
            pitch = std::clamp(pitch, std::min(b0, b1), std::max(b0, b1));
        }

        write_f32(mem, kPitchOffset, pitch);
        write_f32(mem, kYawOffset, yaw);
    } catch (const psprecomp::Error &) {
        g_camera_addr = 0u;
        g_driving = false;
    }
}

bool camera_driving() { return g_driving; }

} // namespace

void install_camera_hooks(psprecomp::Runtime &runtime) {
    g_camera_addr = 0u;
    g_frame = 0u;
    g_seen_frame = 0u;
    g_driving = false;
    g_orig_camera_input = runtime.registered_function(kSceneTamerCameraInput);
    if (g_orig_camera_input == nullptr) {
        std::cerr << "[camera] warning: SceneTamerCamera hook target not registered\n";
        return;
    }
    runtime.register_function(kSceneTamerCameraInput, &camera_input_wrapper, "redigitize_SceneTamerCamera_input");
}

const portablekit::CameraDriver &camera_driver() {
    static const portablekit::CameraDriver driver{
        .frame = &camera_frame,
        .driving = &camera_driving,
    };
    return driver;
}

} // namespace redigitize
