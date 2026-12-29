#pragma once

#include <atomic>
#include <cstdint>

inline constexpr double kMaximumPacingWaitUs = 500'000.0;
inline constexpr unsigned long kLowCapWaitCheckMs = 250;

constexpr bool PacingIsLowCap(int fps) noexcept { return fps > 0 && fps < 30; }

constexpr double PacingWaitLimitUs(int fps, double nominal_interval_us) noexcept {
    if (!PacingIsLowCap(fps) || !(nominal_interval_us > kMaximumPacingWaitUs))
        return kMaximumPacingWaitUs;
    // The supported maximum is one real frame at a 1 FPS output cap and FG x6.
    constexpr double maximum_low_cap_wait_us = 6'000'000.0;
    return nominal_interval_us < maximum_low_cap_wait_us ? nominal_interval_us : maximum_low_cap_wait_us;
}

// A snapshot of the setting driving a low-cap wait. The generation also
// detects OFF/ON pairs that occur between two checks.
struct PacingLowCapWait {
    const std::atomic<int>* setting = nullptr;
    const std::atomic<uint32_t>* suspension = nullptr;
    int fps = 0;
    uint32_t generation = 0;
    double limit_us = kMaximumPacingWaitUs;

    bool Current() const noexcept {
        return !setting || ((generation & 1u) == 0 &&
            suspension->load(std::memory_order_acquire) == generation &&
            setting->load(std::memory_order_relaxed) == fps);
    }
};

// Same owner requirement as DoOwnSleep. False means the target was expired,
// invalid, or waiting did not complete (including shutdown); final error is zero.
// The legacy void DoOwnSleep entry point remains available for cap callers.
bool TryOwnSleep(int64_t target_qpc, const PacingLowCapWait* low_cap = nullptr);

// Pre-Sleep wait on the thread that calls the Reflex
// Sleep, WITHOUT the scheduler owner: a dedicated high-resolution waitable
// timer to PRE_SLEEP_SPIN_LEAD_US before the target (no timer when less is
// left), then the hardware spin of the marker-site wait (HWSpin, the thread
// pinned to its core, as TryOwnSleep) finishes the wait, so the call returns
// at the target (true) or when the runtime stops (false). It does not touch
// the owner's timer or wake guard, so marker hooks on other threads keep
// their owner admission during the wait. Returns false when the target has
// passed, is further than 500 ms away, another pre-Sleep wait is in progress,
// or the runtime is stopping. The lead is one fixed constant: the owner's
// learned wake guard is not read here (it is owner state), and a per-game
// value would be a hand configuration.
constexpr double PRE_SLEEP_SPIN_LEAD_US = 1000.0;
bool PreSleepWaitUntil(int64_t target_qpc);

// PreSleepWaitUntil with one more way out of its timer phase: `wake`, an event handle (null: none).
// Target: the call returned at the target. Woken: `wake` was signalled while the timer ran (the
// timer stays armed; the next pre-Sleep wait sets it again). Failed: every case PreSleepWaitUntil
// returns false for. The spin of the last PRE_SLEEP_SPIN_LEAD_US does not watch `wake`.
enum class PreSleepWaitEnd : uint8_t { Target, Woken, Failed };
PreSleepWaitEnd PreSleepWaitUntilOr(int64_t target_qpc, void* wake);