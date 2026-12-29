// Link production sleep.cpp and wake_guard.cpp. Only unrelated lifecycle,
// logging, TSC conversion and hardware-spin integration are stubbed here.
// Uses real Windows timer waits for the cancellation cases. The hardware spin is stubbed.
#include "pacing_sleep.h"
#include "sleep.h"
#include "wake_guard.h"
#include "hw_spin.h"
#include "tsc_cal.h"
#include "runtime_lifecycle.h"
#include "logger.h"

#include <cstdio>
#include <thread>

namespace {
bool stopping = false;
bool stop_during_spin = false;
int spin_calls = 0;
int failures = 0;

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::printf("FAIL line %d: %s\n", __LINE__, #condition); \
        ++failures; \
    } \
} while (false)
}

TSCCal g_tsc_cal;
uint64_t TSCCal::QPCToTSC(int64_t) const { return 0; }
bool RuntimeLifecycle_IsStopping() noexcept { return stopping; }
HANDLE RuntimeLifecycle_GetStopEvent() noexcept { return nullptr; }
void HWSpin(int64_t) {
    ++spin_calls;
    if (stop_during_spin) stopping = true;
}
void Log_Write(LogLevel, const char*, ...) {}

int main()
{
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    g_adaptive_wake_guard.last_final_error_us = 1234.0;
    CHECK(!TryOwnSleep(now.QuadPart - 1));
    CHECK(g_adaptive_wake_guard.LastFinalError() == 0.0);

    g_adaptive_wake_guard.last_final_error_us = 5678.0;
    DoOwnSleep(now.QuadPart - 1); // legacy wrapper has identical freshness
    CHECK(g_adaptive_wake_guard.LastFinalError() == 0.0);

    QueryPerformanceCounter(&now);
    g_adaptive_wake_guard.last_final_error_us = 9012.0;
    CHECK(!TryOwnSleep(now.QuadPart + GetQPCFrequency() * 60));
    CHECK(g_adaptive_wake_guard.LastFinalError() == 0.0);

    stopping = true;
    g_adaptive_wake_guard.last_final_error_us = 3456.0;
    CHECK(!TryOwnSleep(now.QuadPart + GetQPCFrequency()));
    CHECK(g_adaptive_wake_guard.LastFinalError() == 0.0);
    CHECK(spin_calls == 0);
    CHECK(g_adaptive_wake_guard.wake_errors.Size() == 0);

    // Force the spin-only branch; the stub signals shutdown rather than
    // waiting. This exercises an interrupted wait, not just entry rejection.
    stopping = false;
    stop_during_spin = true;
    g_adaptive_wake_guard.base = 500000.0;
    g_adaptive_wake_guard.last_final_error_us = 7890.0;
    QueryPerformanceCounter(&now);
    CHECK(!TryOwnSleep(now.QuadPart + GetQPCFrequency() / 4));
    CHECK(spin_calls == 1);
    CHECK(g_adaptive_wake_guard.LastFinalError() == 0.0);
    CHECK(g_adaptive_wake_guard.wake_errors.Size() == 0);

    // PreSleepWaitUntil: the guards are the timer wait's; inside the spin lead no timer is
    // needed and the hardware spin finishes the wait. The pre-Sleep timer is never
    // created here (InitSleepTimer is not called), so nothing waits.
    stopping = false;
    stop_during_spin = false;
    spin_calls = 0;
    QueryPerformanceCounter(&now);
    CHECK(!PreSleepWaitUntil(now.QuadPart - 1) && spin_calls == 0);              // passed
    CHECK(!PreSleepWaitUntil(now.QuadPart + us_to_qpc(kMaximumPacingWaitUs + 100000.0)) && spin_calls == 0);
    CHECK(!PreSleepWaitUntil(now.QuadPart + us_to_qpc(5000.0)) && spin_calls == 0); // needs the timer
    QueryPerformanceCounter(&now);
    CHECK(PreSleepWaitUntil(now.QuadPart + us_to_qpc(PRE_SLEEP_SPIN_LEAD_US / 2.0)) && spin_calls == 1);
    stop_during_spin = true;
    QueryPerformanceCounter(&now);
    CHECK(!PreSleepWaitUntil(now.QuadPart + us_to_qpc(PRE_SLEEP_SPIN_LEAD_US / 2.0)) && spin_calls == 2);
    stopping = false;
    stop_during_spin = false;

    // PreSleepWaitUntilOr: a signalled wake ends the timer phase at once; the timer still ends it
    // at the target when the wake stays silent; inside the spin lead the wake is not watched;
    // the guards are PreSleepWaitUntil's.
    InitSleepTimer();
    const HANDLE wake = CreateEventW(nullptr, TRUE, TRUE, nullptr); // manual reset, signalled
    spin_calls = 0;
    QueryPerformanceCounter(&now);
    CHECK(PreSleepWaitUntilOr(now.QuadPart + GetQPCFrequency() / 4, wake) == PreSleepWaitEnd::Woken &&
          spin_calls == 0);
    QueryPerformanceCounter(&now);
    CHECK(PreSleepWaitUntilOr(now.QuadPart + us_to_qpc(PRE_SLEEP_SPIN_LEAD_US / 2.0), wake) ==
              PreSleepWaitEnd::Target && spin_calls == 1);
    CHECK(PreSleepWaitUntilOr(now.QuadPart - 1, wake) == PreSleepWaitEnd::Failed && spin_calls == 1);
    QueryPerformanceCounter(&now);
    CHECK(PreSleepWaitUntilOr(now.QuadPart + GetQPCFrequency(), wake) == PreSleepWaitEnd::Failed);
    CHECK(!TryOwnSleep(now.QuadPart + GetQPCFrequency()) && spin_calls == 1);
    CHECK(PreSleepWaitUntilOr(now.QuadPart + us_to_qpc(kMaximumPacingWaitUs + 100000.0), wake) ==
          PreSleepWaitEnd::Failed);
    ResetEvent(wake);
    QueryPerformanceCounter(&now);
    CHECK(PreSleepWaitUntilOr(now.QuadPart + us_to_qpc(3000.0), wake) == PreSleepWaitEnd::Target &&
          spin_calls == 2);
    stopping = true;
    CHECK(PreSleepWaitUntilOr(now.QuadPart + GetQPCFrequency() / 4, wake) == PreSleepWaitEnd::Failed);
    stopping = false;
    CloseHandle(wake);

    constexpr int caps[] = {1, 5, 10, 29, 30, 55, 60, 120, 240};
    for (int fps : caps) {
        for (int divisor = 1; divisor <= 6; ++divisor) {
            const double nominal = 1'000'000.0 / fps * divisor;
            const double expected = fps < 30 && nominal > 500'000.0 ? nominal : 500'000.0;
            CHECK(PacingWaitLimitUs(fps, nominal) == expected);
        }
    }
    CHECK(PacingWaitLimitUs(60, 6'000'000.0) == 500'000.0);
    CHECK(PacingWaitLimitUs(1, 7'000'000.0) == 6'000'000.0);

    // Cancel a real coarse timer when the cap moves from 1 to 60 or an OFF/ON
    // pair changes the generation while preserving the saved cap.
    std::atomic<int> cap{1};
    std::atomic<uint32_t> suspension{0};
    for (bool toggle : {false, true}) {
        cap.store(1);
        const PacingLowCapWait low{&cap, &suspension, 1, suspension.load(), 1'000'000.0};
        const int spins_before = spin_calls;
        QueryPerformanceCounter(&now);
        const auto start = now.QuadPart;
        std::thread change([&] {
            Sleep(60);
            if (toggle) {
                suspension.fetch_add(1);
                suspension.fetch_add(1);
            } else {
                cap.store(60);
            }
        });
        CHECK(!TryOwnSleep(start + us_to_qpc(900'000.0), &low));
        QueryPerformanceCounter(&now);
        const auto elapsed = qpc_to_us(now.QuadPart - start);
        change.join();
        CHECK(!low.Current() && spin_calls == spins_before);
        CHECK(elapsed >= 35'000.0 && elapsed < 800'000.0);
    }
    CloseSleepTimer();

    std::printf("pacing sleep: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}