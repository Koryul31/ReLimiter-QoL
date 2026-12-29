# feature proposal: fps limiter hotkeys and presets

i use relimiter a lot and wanted a way to change targets while testing a scene or switching between a quieter and higher fps cap. the prototype puts these actions on keys so i can leave the reshade panel closed.

- set a key to pause and resume the limiter.
- assign keys to specific fps presets or cycle through a short list.
- adjust the target in steps and show a small optional notification after a change.
- keep the settings per game and leave the keys empty by default.

the [working prototype](../README.md) also lets you save off at 0 fps and choose positive caps down to 1 fps. the [technical overview](technical-overview.md) covers compatibility and the pacing changes behind those controls.

this is a prototype to show what might fit into relimiter. rankftw can implement the idea however it works best for the original project. if it doesn't fit his plans, anyone can use the fork or build their own version under the [mit license](../LICENSE).
