#include "anime_overlay.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <mutex>

#if defined(PORTABLEKIT_HAS_RENDERER)
#include "gpu/vulkan_renderer.hpp"
#include "imgui.h"
#include "ui/layer.hpp"
#include "ui/ui.hpp"

#include <SDL3/SDL.h>
#endif

namespace redigitize {
namespace {

enum class OverlayMenu : std::uint8_t {
    None,
    QuickCare,
    Digivolve,
};

struct OverlaySharedState {
    std::mutex mutex;
    AnimeOverlaySnapshot snapshot;
    AnimePendingCommand pending;
    std::string toast;
    std::chrono::steady_clock::time_point toast_until{};
};

OverlaySharedState &shared_state() {
    static OverlaySharedState state;
    return state;
}

#if defined(PORTABLEKIT_HAS_RENDERER)

struct InputEdges {
    bool lt = false;
    bool rt = false;
    bool up = false;
    bool down = false;
    bool confirm = false;
    bool back = false;
};

OverlayMenu g_open_menu = OverlayMenu::None;
int g_selected_index = 0;
InputEdges g_prev_input{};
std::chrono::steady_clock::time_point g_next_feed_repeat{};

const char *stage_name(std::uint8_t stage) {
    switch (stage) {
    case 1u:
        return "Baby I";
    case 2u:
        return "Baby II";
    case 3u:
        return "Rookie";
    case 4u:
        return "Champion";
    case 5u:
        return "Ultimate";
    case 6u:
        return "Mega";
    default:
        return "Unknown";
    }
}

void set_menu_open(OverlayMenu menu) {
    if (g_open_menu == menu) return;
    g_open_menu = menu;
    g_selected_index = 0;
    g_next_feed_repeat = {};
    if (portablekit::ui::Layer::get().attached()) {
        portablekit::ui::Layer::get().renderer().set_game_input(menu == OverlayMenu::None);
    }
}

InputEdges poll_inputs() {
    InputEdges cur{};
    const bool *keys = SDL_GetKeyboardState(nullptr);
    if (keys != nullptr) {
        cur.lt = keys[SDL_SCANCODE_F1];
        cur.rt = keys[SDL_SCANCODE_F2];
        cur.up = keys[SDL_SCANCODE_UP];
        cur.down = keys[SDL_SCANCODE_DOWN];
        cur.confirm = keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_SPACE];
        cur.back = keys[SDL_SCANCODE_ESCAPE];
    }

    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; ids != nullptr && i < count; ++i) {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(ids[i]);
        if (pad == nullptr) continue;
        const float lt_val = static_cast<float>(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)) / 32767.0f;
        const float rt_val = static_cast<float>(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) / 32767.0f;
        cur.lt = cur.lt || (lt_val > 0.5f);
        cur.rt = cur.rt || (rt_val > 0.5f);
        cur.up = cur.up || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
        cur.down = cur.down || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        cur.confirm = cur.confirm || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH);
        cur.back = cur.back || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST);
    }
    SDL_free(ids);
    return cur;
}

std::vector<UnlockedForm> build_form_choices(const AnimeOverlaySnapshot &snap) {
    std::vector<UnlockedForm> forms;
    if (snap.base_rookie_species != 0u) {
        forms.push_back(UnlockedForm{snap.base_rookie_species, 3u, {}});
    }
    for (const UnlockedForm &form : snap.unlocked_forms) {
        if (form.species_id == 0u || form.species_id == snap.base_rookie_species) continue;
        forms.push_back(form);
    }
    return forms;
}

bool overlay_visible() {
    if (portablekit::ui::menu_over_game()) {
        set_menu_open(OverlayMenu::None);
        g_prev_input = {};
        return false;
    }

    const InputEdges cur = poll_inputs();
    const bool lt_pressed = cur.lt && !g_prev_input.lt;
    const bool rt_pressed = cur.rt && !g_prev_input.rt;
    const bool up_pressed = cur.up && !g_prev_input.up;
    const bool down_pressed = cur.down && !g_prev_input.down;
    const bool confirm_pressed = cur.confirm && !g_prev_input.confirm;
    const bool back_pressed = cur.back && !g_prev_input.back;
    g_prev_input = cur;

    if (lt_pressed) {
        set_menu_open(g_open_menu == OverlayMenu::QuickCare ? OverlayMenu::None : OverlayMenu::QuickCare);
    } else if (rt_pressed) {
        set_menu_open(g_open_menu == OverlayMenu::Digivolve ? OverlayMenu::None : OverlayMenu::Digivolve);
    } else if (back_pressed && g_open_menu != OverlayMenu::None) {
        set_menu_open(OverlayMenu::None);
    }

    if (g_open_menu == OverlayMenu::QuickCare) {
        constexpr int kCareItemCount = 6;
        if (up_pressed) g_selected_index = (g_selected_index + kCareItemCount - 1) % kCareItemCount;
        if (down_pressed) g_selected_index = (g_selected_index + 1) % kCareItemCount;

        static constexpr std::array<QuickCareAction, 6> kActions = {
            QuickCareAction::Feed,   QuickCareAction::Toilet, QuickCareAction::Medicine,
            QuickCareAction::Praise, QuickCareAction::Scold,  QuickCareAction::Rest,
        };
        const auto now = std::chrono::steady_clock::now();
        bool trigger = confirm_pressed;
        if (g_selected_index == 0 && cur.confirm && !confirm_pressed && now >= g_next_feed_repeat) {
            trigger = true;
        }
        if (trigger) {
            if (g_selected_index == 0) {
                g_next_feed_repeat = now + std::chrono::milliseconds(200);
            }
            std::lock_guard<std::mutex> lock(shared_state().mutex);
            shared_state().pending.quick_care = kActions[static_cast<std::size_t>(g_selected_index)];
        }
    } else if (g_open_menu == OverlayMenu::Digivolve) {
        AnimeOverlaySnapshot snap;
        {
            std::lock_guard<std::mutex> lock(shared_state().mutex);
            snap = shared_state().snapshot;
        }
        const std::vector<UnlockedForm> forms = build_form_choices(snap);
        const int count = static_cast<int>(forms.size());
        if (count > 0) {
            if (g_selected_index >= count) g_selected_index = count - 1;
            if (up_pressed) g_selected_index = (g_selected_index + count - 1) % count;
            if (down_pressed) g_selected_index = (g_selected_index + 1) % count;
            if (confirm_pressed) {
                const std::uint32_t target = forms[static_cast<std::size_t>(g_selected_index)].species_id;
                {
                    std::lock_guard<std::mutex> lock(shared_state().mutex);
                    shared_state().pending.target_species_id = target;
                }
                set_menu_open(OverlayMenu::None);
            }
        }
    }

    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(shared_state().mutex);
    const bool has_toast = !shared_state().toast.empty() && now < shared_state().toast_until;
    return g_open_menu != OverlayMenu::None || has_toast;
}

void draw_toast(const std::string &toast) {
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + 24.0f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.82f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##anime_toast", nullptr, kFlags)) {
        ImGui::TextUnformatted(toast.c_str());
    }
    ImGui::End();
}

void draw_quick_care_menu(const AnimeOverlaySnapshot &snap) {
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 28.0f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.0f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.88f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
                                        ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("Quick Care [LT / F1]", nullptr, kFlags)) {
        if (!snap.valid) {
            ImGui::TextUnformatted("Partner data not active yet.");
        } else {
            ImGui::Text("Form: %s (ID %u) | Max Stage: %s", stage_name(snap.stage), snap.species_id,
                        stage_name(snap.max_unlocked_stage));
            ImGui::Text("HP %u/%u | MP %u/%u | Tired %u/100", snap.cur_hp, snap.max_hp, snap.cur_mp, snap.max_mp,
                        snap.tiredness);
            ImGui::Text("Hunger: %s | Sick: %u | Mistakes: %u", snap.hungry ? "Hungry" : "OK", snap.sickness,
                        snap.care_mistakes);
            ImGui::Text("Happiness: %.0f | Discipline: %.0f", snap.happiness, snap.discipline);
            ImGui::Separator();

            static constexpr std::array<const char *, 6> kLabels = {
                "Feed (hold to repeat)", "Toilet", "Medicine", "Praise", "Scold", "Rest",
            };
            for (int i = 0; i < 6; ++i) {
                const bool selected = (g_selected_index == i);
                ImGui::Selectable(kLabels[static_cast<std::size_t>(i)], selected);
            }
            ImGui::Separator();
            ImGui::TextUnformatted("A/Enter: Apply   B/Esc/LT: Close");
        }
    }
    ImGui::End();
}

void draw_digivolve_menu(const AnimeOverlaySnapshot &snap) {
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 28.0f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always,
                            ImVec2(1.0f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.88f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
                                        ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("On-Demand Digivolve [RT / F2]", nullptr, kFlags)) {
        if (!snap.valid) {
            ImGui::TextUnformatted("Partner data not active yet.");
        } else {
            ImGui::Text("Active: %s (ID %u)", stage_name(snap.stage), snap.species_id);
            if (!snap.can_evolve) {
                if (snap.hungry) {
                    ImGui::TextUnformatted("Evolution blocked: Partner is hungry");
                } else if (snap.tiredness >= 80u) {
                    ImGui::Text("Evolution blocked: Tiredness %u/80", snap.tiredness);
                } else if (snap.cooldown_remaining_seconds > 0u) {
                    ImGui::Text("Evolution blocked: Cooldown %us", snap.cooldown_remaining_seconds);
                }
            }
            ImGui::Separator();

            const std::vector<UnlockedForm> forms = build_form_choices(snap);
            if (forms.empty()) {
                ImGui::TextUnformatted("No unlocked forms recorded yet.");
            } else {
                for (int i = 0; i < static_cast<int>(forms.size()); ++i) {
                    const UnlockedForm &f = forms[static_cast<std::size_t>(i)];
                    const bool selected = (g_selected_index == i);
                    const bool is_current = (f.species_id == snap.species_id);
                    const EvolutionCost cost = AnimeModeState::evolution_cost_for_stage(f.stage);
                    char buf[128];
                    if (f.species_id == snap.base_rookie_species) {
                        std::snprintf(buf, sizeof(buf), "Revert to Rookie (ID %u)%s", f.species_id,
                                      is_current ? " [Active]" : "");
                    } else {
                        std::snprintf(buf, sizeof(buf), "%s (ID %u) | +%u Tired, -%u Hunger%s", stage_name(f.stage),
                                      f.species_id, cost.tiredness_add, cost.hunger_drain,
                                      is_current ? " [Active]" : "");
                    }
                    ImGui::Selectable(buf, selected);
                }
            }
            ImGui::Separator();
            ImGui::TextUnformatted("A/Enter: Switch   B/Esc/RT: Close");
        }
    }
    ImGui::End();
}

void overlay_draw() {
    AnimeOverlaySnapshot snap;
    std::string toast;
    bool show_toast = false;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(shared_state().mutex);
        snap = shared_state().snapshot;
        if (!shared_state().toast.empty() && now < shared_state().toast_until) {
            toast = shared_state().toast;
            show_toast = true;
        }
    }
    if (show_toast) draw_toast(toast);
    if (g_open_menu == OverlayMenu::QuickCare) {
        draw_quick_care_menu(snap);
    } else if (g_open_menu == OverlayMenu::Digivolve) {
        draw_digivolve_menu(snap);
    }
}

#endif // PORTABLEKIT_HAS_RENDERER

} // namespace

void register_anime_overlay() {
#if defined(PORTABLEKIT_HAS_RENDERER)
    set_menu_open(OverlayMenu::None);
    g_prev_input = {};
    portablekit::ui::set_status_overlay(&overlay_visible, &overlay_draw);
#endif
}

void unregister_anime_overlay() {
#if defined(PORTABLEKIT_HAS_RENDERER)
    set_menu_open(OverlayMenu::None);
    g_prev_input = {};
    portablekit::ui::set_status_overlay(nullptr, nullptr);
#endif
}

void update_anime_overlay_snapshot(const AnimeOverlaySnapshot &snapshot) {
    std::lock_guard<std::mutex> lock(shared_state().mutex);
    shared_state().snapshot = snapshot;
}

void post_anime_overlay_toast(const std::string &message) {
    std::lock_guard<std::mutex> lock(shared_state().mutex);
    shared_state().toast = message;
    shared_state().toast_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
}

AnimePendingCommand take_anime_pending_command() {
    std::lock_guard<std::mutex> lock(shared_state().mutex);
    AnimePendingCommand out = shared_state().pending;
    shared_state().pending = {};
    return out;
}

} // namespace redigitize
