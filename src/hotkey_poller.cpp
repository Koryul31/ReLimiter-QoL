#include "hotkey_poller.h"

#include "hotkey_edge.h"
#include "focus_lock.h"

#include <Windows.h>

#include <array>
#include <atomic>

namespace {

constexpr size_t kSlotCount = static_cast<size_t>(HotkeySlot::Count);
constexpr size_t kFirstLimiterSlot = static_cast<size_t>(HotkeySlot::LimiterFirst);

struct Slot {
    // Handed over by the config owner.
    std::atomic<uint32_t> binding{0};
    std::atomic<bool> rearm{false};
    // Handed back to the config owner: 0 none, else (the transition generation the sample was
    // taken under) + 1.
    std::atomic<uint64_t> trigger{0};
    // The poller thread's alone.
    hotkey_edge::State state;
    uint32_t seen_binding = 0;
};

std::array<Slot, kSlotCount> s_slots;
std::atomic<bool> s_pending{false};
std::atomic<bool> s_suppressed{false};
std::atomic<bool> s_suppress_latch{false};
// Advanced by every transition of what a sample may not straddle: a capture beginning or ending
// (Hotkeys_SetSuppressed changing value), a slot rearm, a binding change. A poll freezes it before
// it reads the suppression flag or a key; a trigger it publishes carries it and Hotkeys_Take
// rejects a trigger whose generation is no longer the current one, so a poll in flight across a
// transition (a capture that begins and ends while it is paused) publishes nothing that is applied.
std::atomic<uint64_t> s_generation{0};
// A service thread polls (blackout.cpp); false: the present callback polls.
std::atomic<bool> s_service_polling{false};

// The limiter keeps distinct, ordered edges even if several arrive before Present.
// The poller owns the tail, the config owner owns the head. A full queue drops
// the newest edge and leaves existing entries in order.
struct LimiterEdge {
    int index;
    uint64_t generation;
    uint64_t limiter_generation;
};
constexpr uint32_t kLimiterQueueSize = 64;
std::array<LimiterEdge, kLimiterQueueSize> s_limiter_queue{};
std::atomic<uint32_t> s_limiter_head{0};
std::atomic<uint32_t> s_limiter_tail{0};
std::atomic<unsigned> s_limiter_bindings{0};
std::atomic<uint64_t> s_limiter_generation{0};
std::atomic<bool> s_limiter_typing{false};
std::atomic<bool> s_limiter_rearm{false};
bool s_limiter_poll_focused = false;  // poller only

bool AsyncKeyDown(int vk) noexcept {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

Slot& SlotOf(HotkeySlot slot) noexcept {
    return s_slots[static_cast<size_t>(slot)];
}

void PushLimiterEdge(const LimiterEdge& edge) noexcept {
    const uint32_t tail = s_limiter_tail.load(std::memory_order_relaxed);
    if (tail - s_limiter_head.load(std::memory_order_acquire) == kLimiterQueueSize) return;
    s_limiter_queue[tail % kLimiterQueueSize] = edge;
    s_limiter_tail.store(tail + 1, std::memory_order_release);
    s_pending.store(true, std::memory_order_release);
}

}  // namespace

void Hotkeys_SetBinding(HotkeySlot slot, uint32_t packed_binding) noexcept {
    Slot& target = SlotOf(slot);
    if (static_cast<size_t>(slot) >= kFirstLimiterSlot) {
        const bool was_bound = hotkey_edge::Unpack(target.binding.exchange(
            packed_binding, std::memory_order_acq_rel)).vk != 0;
        const bool bound = hotkey_edge::Unpack(packed_binding).vk != 0;
        if (bound && !was_bound) s_limiter_bindings.fetch_add(1, std::memory_order_release);
        if (!bound && was_bound) s_limiter_bindings.fetch_sub(1, std::memory_order_release);
    } else {
        target.binding.store(packed_binding, std::memory_order_release);
    }
    // A parked service may not have observed the cleared state between
    // clearing and rebinding the same key. Require release in that case too.
    target.rearm.store(true, std::memory_order_release);
    s_generation.fetch_add(1, std::memory_order_acq_rel);
}

bool Hotkeys_HasBindings() noexcept {
    for (size_t i = 0; i < kFirstLimiterSlot; ++i)
        if (hotkey_edge::Unpack(s_slots[i].binding.load(std::memory_order_relaxed)).vk != 0) return true;
    return s_limiter_bindings.load(std::memory_order_relaxed) != 0;
}

void Hotkeys_Rearm(HotkeySlot slot) noexcept {
    SlotOf(slot).rearm.store(true, std::memory_order_release);
    s_generation.fetch_add(1, std::memory_order_acq_rel);
}

void Hotkeys_SetSuppressed(bool suppressed) noexcept {
    // The latch first: a poll that reads the flag false after this call has already seen the latch.
    if (suppressed) s_suppress_latch.store(true, std::memory_order_release);
    // The flag before the generation: a poll that froze the new generation sees the new flag.
    if (s_suppressed.exchange(suppressed, std::memory_order_acq_rel) != suppressed)
        s_generation.fetch_add(1, std::memory_order_acq_rel);
}

bool Hotkeys_Take(HotkeySlot slot) noexcept {
    std::atomic<uint64_t>& trigger = SlotOf(slot).trigger;
    if (trigger.load(std::memory_order_relaxed) == 0) return false;
    const uint64_t sampled = trigger.exchange(0, std::memory_order_acq_rel);
    return sampled != 0 && sampled - 1 == s_generation.load(std::memory_order_acquire);
}

void Hotkeys_SetLimiterTyping(bool typing) noexcept {
    if (typing) s_limiter_rearm.store(true, std::memory_order_release);
    if (s_limiter_typing.exchange(typing, std::memory_order_acq_rel) != typing)
        s_limiter_generation.fetch_add(1, std::memory_order_acq_rel);
}

bool Hotkeys_GameFocused() noexcept {
    const HWND foreground = FocusLock_RealGetForegroundWindow();
    if (!foreground) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(foreground, &process);
    return process == GetCurrentProcessId();
}

bool Hotkeys_HasLimiterPending() noexcept {
    return s_limiter_head.load(std::memory_order_relaxed) != s_limiter_tail.load(std::memory_order_acquire);
}

int Hotkeys_TakeLimiter(bool focused) noexcept {
    const uint32_t tail = s_limiter_tail.load(std::memory_order_acquire);
    uint32_t head = s_limiter_head.load(std::memory_order_relaxed);
    if (!focused) {
        s_limiter_rearm.store(true, std::memory_order_release);
        s_limiter_generation.fetch_add(1, std::memory_order_acq_rel);
        s_limiter_head.store(tail, std::memory_order_release);
        return -1;
    }
    while (head != tail) {
        const LimiterEdge edge = s_limiter_queue[head % kLimiterQueueSize];
        s_limiter_head.store(++head, std::memory_order_release);
        if (edge.generation == s_generation.load(std::memory_order_acquire) &&
            edge.limiter_generation == s_limiter_generation.load(std::memory_order_acquire) &&
            !s_limiter_typing.load(std::memory_order_relaxed))
            return edge.index;
    }
    return -1;
}

bool Hotkeys_HasPending() noexcept {
    return s_pending.load(std::memory_order_acquire);
}

void Hotkeys_BeginDrain() noexcept {
    s_pending.exchange(false, std::memory_order_acq_rel);
}

void Hotkeys_SetServiceThreadPolling(bool polling) noexcept {
    s_service_polling.store(polling, std::memory_order_release);
}

bool Hotkeys_ServiceThreadPolling() noexcept {
    return s_service_polling.load(std::memory_order_acquire);
}

void Hotkeys_PollWith(HotkeyKeyReader read_key, HotkeyFocusReader read_focus) noexcept {
    // Frozen first: everything below is sampled under this generation.
    const uint64_t generation = s_generation.load(std::memory_order_acquire);
    bool suppressed = s_suppressed.load(std::memory_order_acquire);
    if (s_suppress_latch.load(std::memory_order_relaxed) &&
        s_suppress_latch.exchange(false, std::memory_order_acq_rel))
        suppressed = true;
    const auto read_modifiers = [read_key]() noexcept {
        hotkey_edge::Modifiers modifiers;
        modifiers.ctrl = read_key(VK_LCONTROL) || read_key(VK_RCONTROL);
        modifiers.alt = read_key(VK_LMENU) || read_key(VK_RMENU);
        modifiers.shift = read_key(VK_LSHIFT) || read_key(VK_RSHIFT);
        modifiers.super = read_key(VK_LWIN) || read_key(VK_RWIN);
        return modifiers;
    };
    const bool has_limiter_bindings = s_limiter_bindings.load(std::memory_order_acquire) != 0;
    uint64_t limiter_generation = 0;
    bool limiter_suppressed = true;
    if (has_limiter_bindings) {
        limiter_generation = s_limiter_generation.load(std::memory_order_acquire);
        const bool focused = read_focus();
        if (s_limiter_poll_focused && !focused)
            s_limiter_generation.fetch_add(1, std::memory_order_acq_rel);
        // The first focused sample must also establish a release.
        limiter_suppressed = suppressed || !focused || !s_limiter_poll_focused ||
            s_limiter_typing.load(std::memory_order_acquire);
        s_limiter_poll_focused = focused;
        if (s_limiter_rearm.load(std::memory_order_relaxed) &&
            s_limiter_rearm.exchange(false, std::memory_order_acq_rel))
            limiter_suppressed = true;
    } else {
        s_limiter_poll_focused = false;
    }
    const size_t slot_count = has_limiter_bindings ? s_slots.size() : kFirstLimiterSlot;
    for (size_t i = 0; i < slot_count; ++i) {
        Slot& slot = s_slots[i];
        const uint32_t packed = slot.binding.load(std::memory_order_acquire);
        if (packed != slot.seen_binding) {
            slot.seen_binding = packed;
            hotkey_edge::Rearm(&slot.state);
        }
        if (slot.rearm.load(std::memory_order_relaxed) &&
            slot.rearm.exchange(false, std::memory_order_acq_rel))
            hotkey_edge::Rearm(&slot.state);
        const hotkey_edge::Binding binding = hotkey_edge::Unpack(packed);
        const bool limiter = i >= kFirstLimiterSlot;
        const bool triggered = hotkey_edge::Step(
            binding, &slot.state, limiter ? limiter_suppressed : suppressed,
            [read_key, vk = binding.vk]() noexcept { return read_key(vk); }, read_modifiers, limiter);
        if (triggered) {
            if (limiter) {
                PushLimiterEdge({static_cast<int>(i - kFirstLimiterSlot), generation, limiter_generation});
            } else {
                slot.trigger.store(generation + 1, std::memory_order_release);
                s_pending.store(true, std::memory_order_release);
            }
        }
    }
}

void Hotkeys_Poll() noexcept {
    Hotkeys_PollWith(&AsyncKeyDown);
}

void Hotkeys_PollFallbackWith(HotkeyKeyReader read_key) noexcept {
    if (!s_service_polling.load(std::memory_order_acquire)) Hotkeys_PollWith(read_key);
}

void Hotkeys_PollFallback() noexcept {
    Hotkeys_PollFallbackWith(&AsyncKeyDown);
}
