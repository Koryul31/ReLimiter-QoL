# technical overview

this is the source snapshot for the working prototype. it is based on upstream [v4.1.18](https://github.com/RankFTW/ReLimiter/releases/tag/v4.1.18) and is also compared with [v4.1.17](https://github.com/RankFTW/ReLimiter/releases/tag/v4.1.17). the examples below describe the source build with unassigned keys and no embedded user profile.

## input and presets

[`hotkey_edge.h`](../src/hotkey_edge.h) checks the transition from released to pressed, including ctrl, shift and alt. [`hotkey_poller.cpp`](../src/hotkey_poller.cpp) samples windows virtual keys through `GetAsyncKeyState` in the existing input service. it latches a pending action and drops input if focus was lost or a chord was held through a blocked period. there is a fallback when the service is unavailable.

[`osd.cpp`](../src/osd.cpp) provides the capture editor, collision checks, notification drawing and action application. it consumes queued actions on the configuration-owning thread. existing osd shortcuts and the dedicated limiter shortcuts share collision checks. drawing the settings or listening for a new key suppresses limiter actions.

[`limiter_hotkeys.h`](../src/limiter_hotkeys.h) resolves actions and manages the preset cursor. the eight default rows can each be edited or assigned a key. rows can be added, reordered, excluded from cycling, or removed, up to 32 entries. a cursor keeps equal-fps rows reachable individually. manual changes select the first matching included preset as the cycling anchor. from automatic vrr or a cap with no match, cycling starts at one end of the list.

```mermaid
flowchart LR
    keys["focused game receives a key press"] --> edge["input service detects a new press"]
    edge --> queue["pending limiter action"]
    editor["reshade limiter panel"] --> apply["apply on the settings thread"]
    queue --> apply
    apply --> settings["resolve preset, cap or off state"]
    settings --> pacing["publish target or limiter state"]
    settings --> save["queue ini save when needed"]
    settings --> toast["show optional notification"]
```

## persistence

[`config.cpp`](../src/config.cpp) saves bindings, preset rows, step size and notifications in the game's `[LimiterHotkeys]` section. upstream's shared osd presets remain separate. input from disk is validated before assigning keys or loading preset entries.

`target_fps` keeps the selected positive cap or `0` for automatic vrr. selecting **off (0 fps)** saves `target_fps_off=true` and leaves the previous target available for restore. using the separate toggle or checkbox to suspend an active limiter is normally session-only. enabling after a persisted off clears that flag; choosing a new cap or vrr also clears it. background and fg-off targets keep their own configuration and are bypassed while the limiter is off.

## suspension and frame generation

the suspension action republishes the pipeline in its existing `reflex_only` mode. relimiter yields pacing and allows the game's reflex sleep path. an atomic generation is changed on both edges, with odd values representing suspension. the frame generation plan handoff carries this generation. [`fg_present_order.cpp`](../src/fg_present_order.cpp) and [`fg_flip_gate_rule.h`](../src/fg_flip_gate_rule.h) accept plans from the active generation and clear the prior grid, phase and fit when the generation changes. an off/on pair between two flips still invalidates the old plan.

```mermaid
flowchart TD
    active["enabled: current even generation"]
    off["off: odd generation and pass-through"]
    resume["enabled: new even generation"]
    retire["retire the previous fg plan and timing history"]
    active -->|suspend| off
    off -->|resume| resume
    off --> retire
    resume --> retire
```

## waits at low fps

the cutoff uses the effective output cap, after selecting the active target or an applicable background or fg-off cap. a preset supplies the same target as manual entry. [`scheduler.cpp`](../src/scheduler.cpp) carries the selected setting through planning; [`pacing_sleep.h`](../src/pacing_sleep.h) limits the extension to positive caps below 30.

| case | behavior |
| --- | --- |
| effective cap at least 30 fps | the original 500 ms wait guard and 250 ms unified gap reset apply. the low-cap token is empty. pre-sleep's 500 ms guard also remains in place. |
| effective cap from 1 to 29 fps | the main wait ceiling rises above 500 ms only if the nominal real-frame interval needs it. the unified gap reset uses the larger of 250 ms and the relevant planned interval. |
| off or cap changes during a long wait | the timer path checks the selected cap and suspension generation in chunks up to 250 ms. an invalid token cancels the old wait. the existing coarse timer stays armed across checks. |

for example, at 1 fps output with 6x frame generation, one real frame supplies six outputs, so a nominal real-frame interval can reach six seconds. this is the outer **6 s** guard for the supported low-cap range, not a blanket timeout. an fg-off cap uses a divisor of one. the vrr/lfc calculation still comes from the normal scheduler path.

the fork added guard and cancellation plumbing in [`sleep.cpp`](../src/sleep.cpp), [`nvapi_hooks.cpp`](../src/nvapi_hooks.cpp), [`source_stage.cpp`](../src/source_stage.cpp) and [`unified_pacer.cpp`](../src/unified_pacer.cpp). the positive-cap cadence formulas, gpu queue wait and fg input wait placement rules, reflex integration, and vrr/lfc calculations are inherited from 4.1.18. the code review verifies the normal-cap guards and low-cap gating. it does not imply the same scheduling traces or measured latency on every system.

## comparison with upstream

| scope | what changed |
| --- | --- |
| upstream 4.1.17 to 4.1.18 | upstream changed streamline base present handling, feedback device identity and queue readiness, and vsync handling. upstream also updated its regression tests and release notes. |
| fork applied to 4.1.18 | new input actions and editor, editable fps presets and notifications, ini persistence, a real off state, limiter-generation checks in the fg handoff, and the bounded low-cap wait and reset rules above. |
| this presentation | readme, docs and ignore entries. the source, tests and dependency pins match the working prototype snapshot. |

the upstream external-limiter bypass and its diagnostic modes already existed. the fork uses that policy for manual suspension. its extra state and timing checks are real engine differences, even though the normal-cap bounds come from upstream. [upstream comparison](https://github.com/RankFTW/ReLimiter/compare/v4.1.17...v4.1.18)

## validation

| check | verified outcome |
| --- | --- |
| unit and component tests | the wait-policy tests cover 1, 5, 10, 29, 30, 55, 60, 120 and 240 fps from fg off through 6x. tests also cover key edges, preset selection, cap transitions, foreground input gating, ini round trips and generation changes during suspension. |
| release builds and integration suites | 95 ctest cases passed on x64 for each of the default and embedded-profile builds. 74 passed on win32 for the embedded-profile source, and 139 python tests passed from the default source tree. these suites include loading, export and reload checks. six relevant x64 tests also passed in a fresh targeted rerun during preparation. |
| isolated dx12 | with the embedded-profile 0 fps build, the control path switched 60 to 0 to 60. the pipeline reported `off` and `passthrough` at 0, then returned to the capped present route at roughly 60 app presents per second. |
| real game | an earlier v4.1.18 prototype in a separate stellar blade copy accepted 60 to 1 to 60 with active frame generation and reflex markers. it returned to the fg input wait route. the logged generated-frame count was one per rendered frame at the command snapshots, equivalent to 2x. an older build was also checked with physical keybinds and off/on in that copy. |
| still open | no controlled latest-build comparison of display pacing or latency against upstream. the current persistent 0 fps selection has isolated dx12 coverage. other fg multipliers, graphics apis, game configurations and long-run low-cap behavior have not been established in a real game. |

see [wait policy tests](../tests/test_pacing_sleep.cpp), [pacer tests](../tests/test_unified_pacer.cpp), [key and preset tests](../tests/test_limiter_hotkeys.cpp), [fg gate tests](../tests/test_fg_flip_gate_rule.cpp) and [configuration tests](../tests/test_config_async.cpp).


## file inventory

<details>
<summary>fork changes against v4.1.18</summary>

- modified `.agents/skills/pacing-capture-analysis/scripts/compare_pacing.py`
- modified `CHANGELOG.md`
- modified `CMakeLists.txt`
- modified `README.md`
- modified `docs/DEVELOPER_REFERENCE.md`
- modified `docs/USER_GUIDE.md`
- modified `src/config.cpp`
- modified `src/config.h`
- modified `src/fg_flip_gate_rule.h`
- modified `src/fg_present_order.cpp`
- modified `src/fg_present_order.h`
- modified `src/gpu_present_gate_d3d12.cpp`
- modified `src/hotkey_edge.h`
- modified `src/hotkey_poller.cpp`
- modified `src/hotkey_poller.h`
- added `src/limiter_hotkeys.h`
- modified `src/nvapi_hooks.cpp`
- modified `src/osd.cpp`
- modified `src/pacing_sleep.h`
- modified `src/scheduler.cpp`
- modified `src/scheduler.h`
- modified `src/sleep.cpp`
- modified `src/source_stage.cpp`
- modified `src/streamline_gpu_handoff.h`
- modified `src/unified_pacer.cpp`
- modified `src/unified_pacer.h`
- modified `src/version.rc`
- modified `tests/CMakeLists.txt`
- modified `tests/data/pacing_schema.txt`
- modified `tests/test_config_async.cpp`
- modified `tests/test_feedback_device_identity.cpp`
- modified `tests/test_fg_flip_gate_rule.cpp`
- modified `tests/test_gpu_present_gate.cpp`
- modified `tests/test_hotkey_edge.cpp`
- added `tests/test_limiter_hotkeys.cpp`
- modified `tests/test_pacing_sleep.cpp`
- modified `tests/test_unified_pacer.cpp`

</details>

<details>
<summary>upstream changes from v4.1.17 to v4.1.18</summary>

- modified `CHANGELOG.md`
- modified `VERSION`
- modified `src/AGENTS.md`
- modified `src/feedback_device_identity.cpp`
- modified `src/feedback_device_identity.h`
- modified `src/gpu_readiness_d3d12_queue.cpp`
- modified `src/streamline_base_present.cpp`
- modified `src/vsync_control.cpp`
- modified `src/vsync_control.h`
- modified `tests/CMakeLists.txt`
- modified `tests/test_feedback_device_identity.cpp`
- modified `tests/test_gpu_readiness.cpp`
- modified `tests/test_hook_regressions.cpp`

</details>
