#pragma once

#include "hotkey_edge.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace limiter_hotkeys {

enum class Action : int {
    Toggle, Enable, Disable, Vrr, Next, Previous, Increase, Decrease, Count
};

inline constexpr int kActionCount = static_cast<int>(Action::Count);
inline constexpr int kMaxPresets = 32;
inline constexpr int kBindingCount = kActionCount + kMaxPresets;
inline constexpr int kMinFps = 0;
inline constexpr int kMinPositiveFps = 1;
inline constexpr int kMaxFps = 1000;
inline constexpr int kDefaultFps = 60;
inline constexpr int kMinStep = 1;
inline constexpr int kMaxStep = kMaxFps - kMinPositiveFps;
inline constexpr int kMinNotificationMs = 250;
inline constexpr int kMaxNotificationMs = 10000;
inline constexpr int kLegacyBindingCount = 6;
using LegacyBindings = std::array<uint32_t, kLegacyBindingCount>;

struct Preset {
    char name[64] = {};
    int fps = kDefaultFps;
    uint32_t binding = 0;
    bool cycle = true;
};

inline constexpr int kDefaultPresetCount = 8;
inline constexpr std::array<Preset, kMaxPresets> kDefaultPresets = {{
    {"15 FPS", 15}, {"30 FPS", 30}, {"40 FPS", 40}, {"60 FPS", 60},
    {"80 FPS", 80}, {"100 FPS", 100}, {"120 FPS", 120}, {"240 FPS", 240},
}};

struct Settings {
    std::array<uint32_t, kActionCount> bindings{};
    std::array<Preset, kMaxPresets> presets = kDefaultPresets;
    int preset_count = kDefaultPresetCount;
    int step = 5;
    bool notifications = false;
    int notification_ms = 1500;
};

constexpr int ClampFps(int fps) noexcept {
    return std::clamp(fps, kMinFps, kMaxFps);
}

constexpr uint32_t SanitizeBinding(uint32_t binding) noexcept {
    const int key = hotkey_edge::Unpack(binding).vk;
    // Virtual-key values shared by all Windows processes. The mouse buttons,
    // modifier keys and Escape are reserved by the editor.
    if ((binding & ~0x7ffu) || key < 0x08 || key >= 0xff ||
        (key >= 0x10 && key <= 0x12) || key == 0x1b ||
        key == 0x5b || key == 0x5c || (key >= 0xa0 && key <= 0xa5))
        return 0;
    return binding;
}

enum class CaptureDecision { Wait, Cancel, Assign };

constexpr CaptureDecision DecideCapture(bool cancel, bool super, uint32_t binding) noexcept {
    if (cancel) return CaptureDecision::Cancel;
    if (super || !SanitizeBinding(binding)) return CaptureDecision::Wait;
    return CaptureDecision::Assign;
}

constexpr int PresetCount(const Settings& settings) noexcept {
    return std::clamp(settings.preset_count, 0, kMaxPresets);
}

constexpr uint32_t BindingAt(const Settings& settings, int index) noexcept {
    if (index >= 0 && index < kActionCount)
        return SanitizeBinding(settings.bindings[index]);
    if (index >= kActionCount && index < kActionCount + PresetCount(settings))
        return SanitizeBinding(settings.presets[index - kActionCount].binding);
    return 0;
}

constexpr bool HasConflict(const Settings& settings, int index, uint32_t candidate,
                           const LegacyBindings& legacy) noexcept {
    if (!candidate) return false;
    for (const uint32_t binding : legacy)
        if (binding == candidate) return true;
    for (int i = 0; i < kActionCount + PresetCount(settings); ++i)
        if (i != index && BindingAt(settings, i) == candidate) return true;
    return false;
}

constexpr bool IsLimiterBinding(const Settings& settings, uint32_t candidate) noexcept {
    if (!candidate) return false;
    for (int i = 0; i < kActionCount + PresetCount(settings); ++i)
        if (BindingAt(settings, i) == candidate) return true;
    return false;
}

// Keep a runtime cursor so equal-FPS entries remain independently reachable.
// A manually set cap anchors to its first included match, and VRR or a cap
// without a match starts at the first entry (Next) or the last (Previous).
constexpr int CyclePreset(const Settings& settings, int saved_target_fps,
                          int current_preset, int direction) noexcept {
    const int count = PresetCount(settings);
    if (count == 0) return -1;
    if (current_preset < 0 || current_preset >= count ||
        settings.presets[current_preset].fps != saved_target_fps) {
        current_preset = -1;
        for (int i = 0; i < count; ++i) {
            const Preset& preset = settings.presets[i];
            if (preset.cycle && preset.fps == saved_target_fps) {
                current_preset = i;
                break;
            }
        }
    }
    const int step = direction < 0 ? -1 : 1;
    int index = current_preset >= 0 ? current_preset : (step > 0 ? count - 1 : 0);
    for (int visited = 0; visited < count; ++visited) {
        index = (index + step + count) % count;
        if (settings.presets[index].cycle) return index;
    }
    return -1;
}

constexpr int StepTarget(int saved_target_fps, int resolved_vrr_fps, int step, int direction,
                         bool target_fps_off = false) noexcept {
    // VRR steps from its effective cap, or 60 before the display resolves.
    int64_t base = 0;
    if (!target_fps_off)
        base = saved_target_fps > 0 ? saved_target_fps
            : (resolved_vrr_fps > 0 ? resolved_vrr_fps : kDefaultFps);
    const int delta = std::clamp(step, kMinStep, kMaxStep);
    const int64_t target = direction < 0 ? base - delta : base + delta;
    return static_cast<int>(std::clamp<int64_t>(target, kMinFps, kMaxFps));
}

struct State {
    bool enabled = true;
    int target_fps = 0;
    int current_preset = -1;
    bool target_fps_off = false;
};

constexpr State SelectCustomTarget(const State& current, int fps, int preset = -1) noexcept {
    const int cap = ClampFps(fps);
    if (cap == 0) return {false, current.target_fps, preset, true};
    return {true, cap, preset};
}

constexpr State ResolveAction(const Settings& settings, int index, const State& current,
                              int resolved_vrr_fps) noexcept {
    int preset = -1;
    if (index >= kActionCount) {
        preset = index - kActionCount;
    } else {
        switch (static_cast<Action>(index)) {
        case Action::Toggle:
            if (current.enabled) return {false, current.target_fps, current.current_preset};
            [[fallthrough]];
        case Action::Enable:
            return {true, current.target_fps, current.target_fps_off ? -1 : current.current_preset};
        case Action::Disable:
            return {false, current.target_fps, current.current_preset, current.target_fps_off};
        case Action::Vrr:
            return {true, 0, -1};
        case Action::Next:
        case Action::Previous:
            // VRR does not match a zero-FPS preset; Off does.
            preset = CyclePreset(settings, current.target_fps_off ? 0 : (current.target_fps > 0 ? current.target_fps : -1),
                                 current.current_preset,
                                 index == static_cast<int>(Action::Next) ? 1 : -1);
            break;
        case Action::Increase:
        case Action::Decrease:
            return SelectCustomTarget(current, StepTarget(current.target_fps, resolved_vrr_fps, settings.step,
                index == static_cast<int>(Action::Increase) ? 1 : -1, current.target_fps_off));
        default:
            return current;
        }
    }
    if (preset < 0 || preset >= PresetCount(settings)) return current;
    return SelectCustomTarget(current, settings.presets[preset].fps, preset);
}

}  // namespace limiter_hotkeys
