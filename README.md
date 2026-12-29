# Relimiter QoL

this unofficial fork of [relimiter v4.1.18](https://github.com/RankFTW/ReLimiter/releases/tag/v4.1.18) is just a working prototype for a feature proposal. it shows how the idea works so rankftw can decide if it fits and, if it does, implement it his own way. the original relimiter remains the main project.

## what this fork adds

- **limiter hotkeys.** bind keys to toggle, enable or disable the limiter, switch to vrr cap, or move the fps target up and down. keys start unassigned.
- **editable fps presets.** start with 15, 30, 40, 60, 80, 100, 120 and 240 fps. assign a key to each preset or pick which ones to cycle through.
- **off at 0 fps.** turn off all of relimiter's caps and save that choice for the next launch. the toggle can also pause the limiter for the current session. re-enabling restores the previous target.
- **caps below 30 fps.** select a positive target as low as 1 fps.
- **per-game settings.** bindings, presets and optional change notifications are set per game.

## getting started

open **relimiter**, then **limiter hotkeys** in reshade. use **bind** next to an action or a preset. shortcuts work while the game has focus. use **off (0 fps)** in the main panel to keep the limiter off across launches.

existing ini files with `target_fps=0` still select vrr cap unless `target_fps_off=true` is set. for installation and the rest of relimiter's controls, see the [upstream readme](https://github.com/RankFTW/ReLimiter#readme).

## screenshots

<details>
<summary>limiter hotkeys with example bindings</summary>

[![limiter hotkeys with example bindings](docs/images/limiter-hotkeys.png)](docs/images/limiter-hotkeys.png)

</details>

<details>
<summary>editable fps presets with individual shortcuts</summary>

[![editable fps presets with individual shortcuts](docs/images/fps-presets.png)](docs/images/fps-presets.png)

</details>

<details>
<summary>off selected at 0 fps</summary>

[![off selected at 0 fps](docs/images/limiter-off.png)](docs/images/limiter-off.png)

</details>

## building from source

use visual studio 2022 with the c++ desktop workload, a windows sdk and cmake 3.20 or newer.

```powershell
git submodule update --init --recursive
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

the add-on is at `build/bin/Release/relimiter.addon64`.

## project notes

if rankftw decides to pass on the idea, anyone is welcome to use this fork directly or build on it and make a better version under the [mit license](LICENSE).

see the [technical overview](docs/technical-overview.md) for suspension, low-cap timing, testing and the differences from upstream.

original project by rankftw, with credit to mat, laz and the upstream contributors. [third-party notices](docs/third-party-notices.md)
