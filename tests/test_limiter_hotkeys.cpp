#include "limiter_hotkeys.h"

#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {

using namespace limiter_hotkeys;

void Check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
}
#define CHECK(expression) Check(!!(expression), #expression, __LINE__)

State Apply(const Settings& settings, Action action, const State& state, int vrr_fps = 0) {
    return ResolveAction(settings, static_cast<int>(action), state, vrr_fps);
}

void CheckDefaultsAndCapture() {
    const Settings defaults;
    constexpr int expected[] = {15, 30, 40, 60, 80, 100, 120, 240};
    CHECK(defaults.preset_count == static_cast<int>(std::size(expected)));
    for (int index = 0; index < defaults.preset_count; ++index) {
        CHECK(defaults.presets[index].fps == expected[index]);
        CHECK(defaults.presets[index].cycle);
    }
    for (int index = 0; index < kBindingCount; ++index)
        CHECK(BindingAt(defaults, index) == 0);
    CHECK(defaults.notification_ms == 1500);
    CHECK(!defaults.notifications);

    constexpr uint32_t chord = hotkey_edge::Pack({0x71, true, false, true});
    CHECK(DecideCapture(true, false, chord) == CaptureDecision::Cancel);
    CHECK(DecideCapture(false, true, chord) == CaptureDecision::Wait);
    CHECK(DecideCapture(false, false, 0) == CaptureDecision::Wait);
    CHECK(DecideCapture(false, false, chord) == CaptureDecision::Assign);
    CHECK(hotkey_edge::Unpack(chord).ctrl);
    CHECK(hotkey_edge::Unpack(chord).shift);
    CHECK(!hotkey_edge::Unpack(chord).alt);
    CHECK(SanitizeBinding(0x100 | 0x1b) == 0);  // Escape
    CHECK(SanitizeBinding(0x200 | 0x12) == 0);  // modifier alone
    CHECK(SanitizeBinding(0x100 | 0x01) == 0);  // mouse
    CHECK(SanitizeBinding(0x800 | 0x71) == 0);  // unsupported flags
    CHECK(SanitizeBinding(0x60) == 0x60);      // numpad zero
}

void CheckConflicts() {
    Settings settings;
    LegacyBindings legacy{};
    constexpr uint32_t chord = hotkey_edge::Pack({0x71, true, false, true});
    constexpr uint32_t different = hotkey_edge::Pack({0x71, true, true, false});
    settings.bindings[0] = chord;
    settings.presets[0].binding = different;
    CHECK(!HasConflict(settings, 0, chord, legacy));
    CHECK(HasConflict(settings, 1, chord, legacy));
    CHECK(!HasConflict(settings, kActionCount, different, legacy));
    CHECK(HasConflict(settings, 1, different, legacy));
    CHECK(!HasConflict(settings, 1, 0, legacy));
    legacy[0] = chord;
    CHECK(HasConflict(settings, 0, chord, legacy));
    CHECK(!HasConflict(settings, kActionCount, different, legacy));
    CHECK(IsLimiterBinding(settings, chord));
    settings.preset_count = 0;
    CHECK(!IsLimiterBinding(settings, different));
}

void CheckCycling() {
    Settings settings;
    settings.preset_count = 4;
    settings.presets[0] = {"Start", 30};
    settings.presets[1] = {"Excluded", 40, 0, false};
    settings.presets[2] = {"First 60", 60};
    settings.presets[3] = {"Second 60", 60};

    State state = Apply(settings, Action::Next, {false, 0, -1});
    CHECK(state.enabled && state.target_fps == 30 && state.current_preset == 0);
    state = Apply(settings, Action::Next, state);
    CHECK(state.target_fps == 60 && state.current_preset == 2);
    state = Apply(settings, Action::Next, state);
    CHECK(state.target_fps == 60 && state.current_preset == 3);
    CHECK(Apply(settings, Action::Next, state).target_fps == 30);
    CHECK(Apply(settings, Action::Previous, state).current_preset == 2);
    CHECK(Apply(settings, Action::Previous, {true, 30, -1}).current_preset == 3);
    CHECK(Apply(settings, Action::Previous, {true, 53, -1}).current_preset == 3);
    CHECK(Apply(settings, Action::Next, {true, 53, -1}).current_preset == 0);
    CHECK(Apply(settings, Action::Previous, {true, 0, -1}).current_preset == 3);
    CHECK(Apply(settings, Action::Next, {true, 60, -1}).current_preset == 3);

    state = ResolveAction(settings, kActionCount + 1, state, 0);
    CHECK(state.target_fps == 40 && state.current_preset == 1);
    CHECK(Apply(settings, Action::Previous, state).target_fps == 30);
    CHECK(Apply(settings, Action::Next, state).current_preset == 2);

    settings.preset_count = 1;
    CHECK(Apply(settings, Action::Next, {true, 60, 3}).current_preset == 0);
    CHECK(Apply(settings, Action::Previous, {true, 30, 0}).current_preset == 0);
    settings.presets[0].cycle = false;
    CHECK(!Apply(settings, Action::Next, {false, 120, -1}).enabled);
    settings.preset_count = 0;
    CHECK(!Apply(settings, Action::Next, {false, 120, -1}).enabled);
    CHECK(!ResolveAction(settings, kBindingCount, {false, 120, -1}, 0).enabled);
}

void CheckLimitAndRestore() {
    Settings settings;
    State state{true, 144, -1};
    state = Apply(settings, Action::Disable, state);
    CHECK(!state.enabled && state.target_fps == 144);
    CHECK(!Apply(settings, Action::Disable, state).enabled);
    state = Apply(settings, Action::Enable, state);
    CHECK(state.enabled && state.target_fps == 144);
    state = Apply(settings, Action::Vrr, state);
    CHECK(state.enabled && state.target_fps == 0);
    state = Apply(settings, Action::Toggle, state);
    CHECK(!state.enabled && state.target_fps == 0);
    state = Apply(settings, Action::Toggle, state);
    CHECK(state.enabled && state.target_fps == 0);

    CHECK(Apply(settings, Action::Increase, state, 155).target_fps == 160);
    CHECK(Apply(settings, Action::Decrease, state, 155).target_fps == 150);
    CHECK(Apply(settings, Action::Increase, state).target_fps == 65);
    CHECK(Apply(settings, Action::Increase, {true, 999, -1}).target_fps == kMaxFps);
    CHECK(StepTarget(0, (std::numeric_limits<int>::max)(), 10, -1) == kMaxFps);
    CHECK(StepTarget(31, 0, 0, 1) == 32);
    CHECK(StepTarget(35, 0, -5, -1) == 34);
    CHECK(ClampFps(-1) == kMinFps && ClampFps(50000) == kMaxFps);

    state = {true, 120, -1};
    for (int i = 0; i < 50; ++i) {
        state = Apply(settings, Action::Disable, state);
        state = Apply(settings, Action::Increase, state);
        CHECK(state.enabled && state.target_fps == 125);
        state = Apply(settings, Action::Decrease, state);
    }
    CHECK(state.target_fps == 120);
}

void CheckZeroFps() {
    Settings settings;
    settings.preset_count = 2;
    settings.presets[0] = {"Off", 0};
    settings.presets[1] = {"Play", 60};

    const State off = Apply(settings, Action::Decrease, {true, 1, -1});
    CHECK(!off.enabled && off.target_fps_off && off.target_fps == 1);
    CHECK(Apply(settings, Action::Decrease, off).target_fps_off);
    CHECK(Apply(settings, Action::Disable, off).target_fps_off);
    const State stepped = Apply(settings, Action::Increase, off);
    CHECK(stepped.enabled && !stepped.target_fps_off && stepped.target_fps == settings.step);
    const State restored = Apply(settings, Action::Toggle, off);
    CHECK(restored.enabled && !restored.target_fps_off && restored.target_fps == 1);
    const State vrr = Apply(settings, Action::Vrr, off);
    CHECK(vrr.enabled && !vrr.target_fps_off && vrr.target_fps == 0);

    const State off_preset = Apply(settings, Action::Next, vrr);
    CHECK(!off_preset.enabled && off_preset.target_fps_off && off_preset.current_preset == 0);
    const State play_preset = Apply(settings, Action::Next, off_preset);
    CHECK(play_preset.enabled && !play_preset.target_fps_off && play_preset.target_fps == 60);
    CHECK(ResolveAction(settings, kActionCount, play_preset, 0).target_fps_off);
}

}  // namespace

int main() {
    CheckDefaultsAndCapture();
    CheckConflicts();
    CheckCycling();
    CheckLimitAndRestore();
    CheckZeroFps();
}
