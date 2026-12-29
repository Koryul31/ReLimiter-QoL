# third-party notices

relimiter enhanced uses the same pinned submodules as upstream v4.1.18. the [root license](../LICENSE) retains the original copyright and mit text. submodules carry their own notices at these revisions.

| dependency | license and notice |
| --- | --- |
| reshade | [3-clause bsd](https://github.com/crosire/reshade/blob/e84422699aaa575748f0a32c0c2e7e0df0e9d926/LICENSE.md) |
| nvapi | [mit notice for nvapi libraries](https://github.com/NVIDIA/nvapi/blob/9b181ea572f680327fe01a14a0f1f41c78034104/License.txt). see the notices in the sdk headers as well. |
| presentmon | [mit](https://github.com/GameTechDev/PresentMon/blob/3e06c7dcb922e411bae38503b51ab501be61c37f/LICENSE.txt) |
| vulkan headers | [apache 2.0 or mit according to the file](https://github.com/KhronosGroup/Vulkan-Headers/blob/f07ffc2cf2cd356927dee964fc0a35b5cfaeb789/LICENSE.md) |
| dear imgui via reshade | [mit](https://github.com/ocornut/imgui/blob/3912b3d9a9c1b3f17431aebafd86d2f40ee6e59c/LICENSE.txt) |
| minhook via reshade | [2-clause bsd](https://github.com/TsudaKageyu/minhook/blob/8fda4f5481fed5797dc2651cd91e238e9b3928c6/LICENSE.txt), including the notices for its bundled disassembly code |

the source branch keeps the dependency links in [`.gitmodules`](../.gitmodules) and does not redistribute built libraries. anyone making a separate source or binary bundle should keep the applicable notices with it.
