<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="Docs/Images/logo-dark.png">
    <img alt="bEngine" src="Docs/Images/logo-light.png" width="380">
  </picture>
</p>

<p align="center">
  <b>A modular game engine written in C++23</b><br>
  Vulkan 3D rendering | SDL3 2D and visual novels | Jolt character movement | Inventory
</p>

<p align="center">
  <a href="https://github.com/EggFine/bEngine/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/EggFine/bEngine/actions/workflows/ci.yml/badge.svg"></a>
  <a href="LICENSE"><img alt="License: GPL-3.0 or commercial" src="https://img.shields.io/badge/license-GPL--3.0%20or%20commercial-blue"></a>
  <img alt="C++23" src="https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus">
  <img alt="Vulkan 1.3" src="https://img.shields.io/badge/Vulkan-1.3-AC162C?logo=vulkan">
  <img alt="Platform: Windows x64" src="https://img.shields.io/badge/platform-Windows%20x64-0078D6">
</p>

<p align="center">
  <b>English</b> | <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <img alt="The Sun Court sandbox at dusk with ray-traced sun shadows" src="Docs/Images/sandbox-dusk.jpg" width="100%">
  <br><sub>The sandbox at dusk with ray-traced sun shadows: <code>bEngineSandbox --rt --hour 17.75 --ev -0.25</code></sub>
</p>

> [!NOTE]
> bEngine is at an early stage (0.1.0) and its interfaces may still change. It is developed and tested mainly on Windows x64. Linux has not been verified on a graphical desktop yet.

## Contents

- [Features](#features)
- [Gallery](#gallery)
- [Built with bEngine](#built-with-bengine)
- [Quick start](#quick-start)
- [Samples](#samples)
- [Build and test](#build-and-test)
- [Using bEngine in a project](#using-bengine-in-a-project)
- [Documentation](#documentation)
- [Contributing and license](#contributing-and-license)

## Features

Each part builds as its own module, so a 2D game never pulls in Vulkan and a headless tool never opens a window.

**3D rendering**
- Vulkan 1.3 and Slang. Static glTF 2.0 scenes with metallic-roughness materials, normal, occlusion and emissive maps, and automatic LOD.
- Linear FP16 HDR pipeline with bloom and tone mapping. HDR10 and scRGB output.
- Dynamic sun and moon, weather cycles, volumetric clouds and probe-based global illumination. Local lights can be point lights or spot lights.
- A simple calendar with seasons, air temperature through the day and weather, and a felt temperature for wind, wet clothes and warmth.
- Ray-traced shadows and reflections through Vulkan ray queries, with shadow-map and planar fallbacks.
- GPU-driven drawing for large scenes: culling, LOD choice and draw commands per part and per cluster, with two-phase occlusion. A test scene keeps 1.1 million parts resident with about 0.7 ms of CPU recording per frame.
- Streaming while the scene runs: chunks can bring their own geometry, textures and materials, uploaded within a per-frame budget. Streamed content is not part of ray-traced effects yet.
- On Windows x64: DLSS, DLAA, FSR, DLSS and FSR frame generation, and NVIDIA Reflex.

**Procedural worlds** (in progress)
- An endless world layout from a seed: terrain, rivers, settlements, roads, city blocks and building plots. Any piece can be generated on its own and still fits its neighbours, and all decisions use integers so every machine agrees.
- Building interiors with rooms, furniture and households, checked by rules such as reachability, daylight and no overlaps: walk-up flats, self-built houses and arcade shophouses.
- Modules that turn both into meshes for the renderer.

**2D and visual novels**
- SDL3 canvas with images, text and audio.
- [3D layers on the 2D canvas](Docs/Mixed.md) for pieces, dice and model previews. The CPU rasterizer uses the same mesh format as the Vulkan renderer.
- A visual novel runtime with a script format, skip-read, history rewind, saves and save migration, plus a ready-made reader UI.

**Gameplay**
- Jolt character movement with stairs, slopes, crouching, jumping and ledge climbing, an orbiting follow camera, extra agents in the same scene, and collision built from a level's own triangles.
- [Rigid bodies and ragdolls](Docs/Physics.md) with per-body continuous collision detection and interruptible get-up motions from prone and supine poses. Grounded recoveries check foot support, clearance and headroom at each physics step.
- XPBD cloth for garments.
- An inventory module with slot-based storage, containers that keep their contents wherever they go, drag-and-drop moves, item piles in the world and text saves. It has no rendering dependency.

**AI tools**
- [bengine-player](.agents/skills/bengine-player/SKILL.md) drives the character controller in a test tile. Inspect the first-person view, control the player in real time, capture failures, replay inputs and retest edited scripts.
- [Breakable walls](Docs/Destruction.md) with cumulative damage, secondary fracture, supported beams and slabs, and physics-driven recovery. Run `bEngineDestruction` and press 8, then E to lift the beam when pinned. Reproduce the room with the MCP wall tools.
- [Local MCP server and Agent Skills](Docs/AI.md) for inspecting projects, editing prefabs, previewing physics, testing numeric gameplay scripts and exercising town interactions. The server uses standard I/O and needs no GPU or model key.
- Use the four [bundled skills](.agents/skills) directly in Codex or as MCP prompts. Changes support dry runs, revision checks and per-session undo.

**Tooling**
- Dependencies are pinned and verified by SHA-256 at configure time. Nothing third-party is committed.
- Automated tests run without a GPU, and optional GPU tests run with Vulkan validation.

## Gallery

<table>
  <tr>
    <td width="50%"><img width="350" alt="The Sun Court at midday" src="Docs/Images/sandbox-day.jpg"><br><sub>The Sun Court at midday, with eight local lights and baked occlusion</sub></td>
    <td width="50%"><img width="350" alt="The Sun Court at night" src="Docs/Images/sandbox-night.jpg"><br><sub>Night, with moonlight, stars and warm point lights</sub></td>
  </tr>
  <tr>
    <td width="50%"><img width="350" alt="Mechanical gyroscope sample" src="Docs/Images/sandbox-gyroscope.jpg"><br><sub>The mechanical gyroscope sample: <code>bEngineSandbox --p1</code></sub></td>
    <td width="50%"><img width="350" alt="Letters on the Tide visual novel sample" src="Docs/Images/tide.jpg"><br><sub><i>Letters on the Tide</i>, the 2D visual novel sample</sub></td>
  </tr>
</table>

## Built with bEngine

These games use different combinations of engine modules. The screenshots come from their automated tests.

### [Richman](https://github.com/EggFine/Richman)

Richman is a property trading game for two to eight players, with computer opponents and LAN play. It uses [mixed rendering](Docs/Mixed.md) to place 3D dice, buildings and playing pieces between the 2D board and its controls. [Models.cpp](https://github.com/EggFine/Richman/blob/main/Source/Models.cpp) shows how to cache still pieces and render a new pose as the dice tumble. Richman also uses the [timeline and replay API](Docs/Playback.md) for dice impacts, manual steps and match history, and Network for LAN state updates. In 8.3, the [city camera](https://github.com/EggFine/Richman/blob/main/Source/Director.cpp) tracks moving pieces as players switch between the flat board and the playable city.

<table>
  <tr>
    <td width="33%"><img width="225" alt="Richman main menu" src="https://raw.githubusercontent.com/EggFine/Richman/main/Docs/Menu.png"><br><sub>Main menu</sub></td>
    <td width="33%"><img width="225" alt="Two 3D dice over the Grand Tour board" src="https://raw.githubusercontent.com/EggFine/Richman/main/Docs/Turn.png"><br><sub>Dice and turn results</sub></td>
    <td width="33%"><img width="225" alt="Six players and miniature buildings on Island Hop" src="https://raw.githubusercontent.com/EggFine/Richman/main/Docs/Islands.png"><br><sub>Island Hop</sub></td>
  </tr>
</table>

### Project Ember

A third-person exploration game set in an old town with changing weather, built on the 3D renderer and the character and inventory modules.

<table>
  <tr>
    <td width="33%"><img width="225" alt="Real-time 3D main menu" src="Docs/Images/ember-menu.jpg"><br><sub>Real-time 3D main menu with depth of field</sub></td>
    <td width="33%"><img width="225" alt="Canal bridge under volumetric clouds" src="Docs/Images/ember-canal.jpg"><br><sub>Volumetric clouds and the third-person character</sub></td>
    <td width="33%"><img width="225" alt="Park after rain" src="Docs/Images/ember-park.jpg"><br><sub>Wet ground and planar reflections after rain</sub></td>
  </tr>
  <tr>
    <td width="33%"><img width="225" alt="River with ray-traced reflections" src="Docs/Images/ember-river-rtx.jpg"><br><sub>Ray-traced reflections on the river</sub></td>
    <td width="33%"><img width="225" alt="Street puddles with ray-traced reflections" src="Docs/Images/ember-road-rtx.jpg"><br><sub>Ray-traced reflections in street puddles</sub></td>
    <td width="33%"><img width="225" alt="Shop interior" src="Docs/Images/ember-interior.jpg"><br><sub>Interiors lit by global illumination probes</sub></td>
  </tr>
</table>

### Project Iris

*Tomorrow Is Tuesday*, a romance visual novel built on the 2D renderer and the visual novel modules.

<table>
  <tr>
    <td width="33%"><img width="225" alt="Title menu of Tomorrow Is Tuesday" src="Docs/Images/iris-menu.jpg"><br><sub>Title menu</sub></td>
    <td width="33%"><img width="225" alt="Two characters talking on the riverbank" src="Docs/Images/iris-riverbank.jpg"><br><sub>Immersive reading mode, with dialogue over the scene</sub></td>
    <td width="33%"><img width="225" alt="A branching choice" src="Docs/Images/iris-choices.jpg"><br><sub>Branching choices</sub></td>
  </tr>
</table>

## Quick start

You need CMake 3.28 or later, Ninja and a C++23 compiler. On Windows, use an MSVC x64 developer environment with the Windows SDK. The 3D modules also need a Vulkan SDK that includes `slangc`, `spirv-val` and the validation layers.

```sh
git clone https://github.com/EggFine/bEngine.git
cd bEngine

# No GPU or Vulkan SDK needed: 2D, audio, visual novel, character and inventory
cmake --workflow --preset ci

# Everything, including the 3D sandbox
cmake --workflow --preset release
```

On Windows you can also double-click `Run.cmd` to build and open the 3D sandbox, or `RunNovel.cmd` for the visual novel.

### Connect an AI client

The `ci` preset builds `bEngineMCP` and uses Python 3.9+ to run its tests. For other top-level builds, pass `-DBENGINE_MCP=ON`. Print a read-only configuration for the sample project from the repository root.

```sh
out/build/ci/bin/bEngineMCP --project Samples/World/Assets --read-only --print-config codex
```

Use `--print-config json` for clients with an `mcpServers` configuration. On Windows, use `bEngineMCP.exe`. To edit, point the server at your own asset directory and omit `--read-only`. See [setup, limits and examples](Docs/AI.md).

Run the [door and inventory regression](Samples/World/Tests/Collect.json) without a model or a GPU. In a 3D build, use `bEngineWorldSandbox --ai-playtest` to watch the automated pickup in first person.

```sh
out/build/ci/bin/bEngineMCP --project Samples/World/Assets --test Samples/World/Tests/Collect.json
```

## Samples

### Streaming town

[Explore a generated town](Docs/Runtime.md) on foot or in flight. Drag with the left mouse button to look around, move with WASD and switch modes with Tab. Press E to place a lamp, F5 to save and F9 to reload. Requires the Vulkan SDK.

[Gameplay and tools](Docs/Gameplay.md) covers prefab editing, hot reload, multiplayer, benchmarks and packaging. Use F on doors, windows and cabinets, R to take, T to store and N to spawn an NPC near an entrance.

```sh
cmake --preset release -DBENGINE_WORLD_RUNTIME=ON
cmake --build --preset release --target bEngineWorldSandbox
out/build/release/bin/bEngineWorldSandbox
```

### 3D sandbox

The sandbox (milestone P3) renders static glTF 2.0 scenes with SDL3, Vulkan 1.3 and Slang. It opens the "Sun Court" by default. Walk into the cloister or fly up to look at sunlight, materials and shadows. The free camera has no collision or gravity yet.

Run `out/bEngine-P3/bEngineSandbox.exe` after installing, or `.\Run.cmd` from source, which builds Debug. Use `.\Run.cmd release` for an optimized build. The Windows x64 build always includes native rendering and the DLSS runtime and needs a Vulkan 1.3 driver. When you move the program, keep the `Assets`, `Shaders`, `Licenses`, `Streamline` and `FidelityFX` folders beside it.

<details>
<summary><b>Controls</b></summary>

| Input | Action |
| --- | --- |
| W, A, S, D | Move forward, back or sideways along the view |
| Q, E | Down, up |
| Hold Shift | Fly faster |
| Drag with the left or right mouse button | Look around |
| Mouse wheel | Change the field of view |
| F2 | Toggle wireframe. Needs non-solid fill support on the GPU |
| F3 | Cycle through dusk, night, morning and afternoon |
| F4 | Start or stop the day-night cycle |
| + and − | Change exposure by 0.25 EV, from −4 to +4 |
| F7 | Show motion vectors. Move the camera to check direction and length |
| R | Restore the starting position, direction and field of view |
| F1 | Show or hide shortcuts, resolution and frame rate |
| F11 or Alt + Enter | Switch between borderless fullscreen and windowed |
| Drag a window edge | Resize. The title bar shows the actual pixel size |
| Esc or the close button | Quit and flush the log |

</details>

<details>
<summary><b>Opening other scenes</b></summary>

Drag a local `.glb` or `.gltf` file onto `bEngineSandbox.exe`, or name it on the command line. External buffers and textures resolve relative to the model file, so keep its folder layout.

```powershell
.\bEngineSandbox.exe --scene "D:\Models\Courtyard.glb"
.\bEngineSandbox.exe "D:\Models\Sample\scene.gltf"
```

The engine reads the default scene and bakes node transforms into static vertices. It uses the first perspective camera, or frames the geometry's bounding sphere when there is none. It supports indexed and non-indexed triangles, strips and fans, vertex colors, two UV sets, texture transforms, and external, embedded or Base64 PNG and JPEG images.

Materials use five texture slots: base color, metallic-roughness, tangent-space normal, occlusion and emission. Base color and emission are sRGB. The others are read as linear data. Without a texture cache the GPU generates mipmaps; up to 8× anisotropic filtering is used where supported. With `setTextureCache(directory)` the loader cooks every texture once: it builds the mip chain on the CPU (colour filtered in linear light, normal maps renormalized), compresses it with bEngine's own BC7 encoder (modes 1, 3, 5 and 6) or to BC5 for normal maps, and stores it by a hash of the source image. Later loads read the cooked file and skip image decoding. Tests check the BC7 output bit for bit against the GPU's own decoder. Shaders rebuild normal Z from X and Y, so both kinds of normal map work. Translucent primitives are sorted by center distance, so overlapping ones may draw in the wrong order.

Only static meshes are imported for now. Skinning, morph targets, Draco, Meshopt and KTX2 compression are not supported yet. The sample uses dynamic sunlight and moonlight, eight local point lights and baked vertex occlusion. The sky layers a day-night gradient, sun, moon and stars over a panorama sphere. The cloister, sundial and pennants were made for this project. The statue, plants, textures and panorama are listed in the [scene attribution](Samples/Sandbox/Assets/Attribution.md).

</details>

<details>
<summary><b>Lighting and graphics options</b></summary>

The native path supports MSAA. The scene renders into a linear FP16 HDR color buffer, then goes through exposure, bloom and tone mapping before the UI is composited at display resolution. The sandbox outputs SDR. Games built on the engine can request HDR10 or scRGB with `RendererOptions::hdrOutput` and read the active format from `Renderer::displayOutput()`. Environment reflections sample the panorama's mip chain. Ray-traced reflections and global illumination are not enabled in the sandbox.

Scenes with materials are drawn from indirect buffers. Each part has a draw record (placement and material) in a storage buffer, and every material indexes one array of all scene textures, so a pass submits all of its parts in a handful of draw commands. Opaque and mask surfaces write depth in a prepass first, so the main pass shades about one surface per pixel; translucent and coverage surfaces follow as before. With single-sample depth the main view also culls placed parts on the GPU in two phases: it draws the depth of what was visible last frame, builds a hierarchical depth pyramid, tests everything else against it and fills in what became visible, so nothing appears a frame late. Placed parts are culled in clusters of up to 128 consecutive triangles, each with its own bounding sphere, so the visible side of a large building no longer draws the rest; reflection captures cull clusters against their own frustum. Indirect commands live in device memory the CPU can map. `SceneView::occlusionCulling` turns culling off for diagnostics or A/B timing. With a near shadow cascade (`Mesh::nearShadowRadius`) static casters are cached: they are redrawn into one of two maps, spread over four frames, only when the camera drifts or the sun steps, and each frame starts from a copy of the ready map and adds the casters that move, skipping those whose shadow cannot reach anything the main view or a reflection sees. Mark every material whose shadow deforms, skinned or swaying in the wind, with `Material::animatedCaster`. Reflection captures draw nearest first and choose LODs by the error their resolution allows.

`--rt` uses Vulkan ray queries for sun and moon shadows on opaque geometry. Foliage keeps alpha-tested shadow maps. Devices without ray queries fall back to shadow maps. Run these commands from the program folder.

```powershell
.\bEngineSandbox.exe --rt --hour 17.75 --ev -0.25
.\bEngineSandbox.exe --hour 22 --cycle
.\bEngineSandbox.exe --motion
```

On Windows x64, use these commands to query driver support, run DLSS or turn on 2× frame generation. The scene still renders with Vulkan. Generated frames are presented through a DXGI queue on the same GPU. Capabilities and frame counts go to the log. See the [RTX integration notes](Docs/RTX.md).

```powershell
.\bEngineSandbox.exe --rtx-info
.\bEngineSandbox.exe --rt --dlss quality
.\bEngineSandbox.exe --dlss balanced
.\bEngineSandbox.exe --dlss performance
.\bEngineSandbox.exe --dlss dlaa
.\bEngineSandbox.exe --rt --dlss quality --fg 2
```

</details>

<details>
<summary><b>Command-line options</b></summary>

Run these from the folder that contains the program. The GPU name is matched as a case-sensitive substring. By default a suitable discrete GPU is preferred. Debug builds enable the Khronos validation layer. Release builds enable it with `--validate`.

```powershell
.\bEngineSandbox.exe --gpu 610M
.\bEngineSandbox.exe --wireframe
.\bEngineSandbox.exe --no-hud
.\bEngineSandbox.exe --validate --smoke-test preview.png
.\bEngineSandbox.exe --gpu-test
.\bEngineSandbox.exe --p1
.\bEngineSandbox.exe --p0
```

`--smoke-test [path]` freezes animation time in a 1280 × 720 window, presents 5 frames and exits. With a path, it reads the last frame back from the swapchain and saves it as PNG, which needs a surface that supports transfer source. `--gpu-test` enables validation, presents 48 frames in a row, toggles wireframe and resizes the window three times. Automated tests exit non-zero on any Vulkan validation warning or error.

`--p1` opens the mechanical gyroscope, with Space to pause and W to toggle wireframe. `--p0` opens the static launch screen. Both support `--smoke-test`.

</details>

On Windows the log is `%APPDATA%\bEngine\Sandbox\Logs\bEngine.log`. Each file is capped at 2 MiB and 3 older files are kept. If the file can't be written, the log still goes to standard error and the Windows debugger.

### 2D visual novel

Double-click `RunNovel.cmd` to build and run the short Chinese story *Letters on the Tide*. Edit and save [Tide.vn](Samples/Tide/Assets/Tide.vn) and the running development build tries to reload the script. Click to advance, press A for auto-play, S to skip, H for history, and F5 and F9 to quick save and load.

The separate `novel` preset uses only SDL3 and C++23. It needs no Vulkan SDK, Slang or RTX runtime. See the [build, integration and script guide](Docs/VisualNovel.md).

## Build and test

The first configure downloads [SDL 3.4.22](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22), [spdlog 1.17.0](https://github.com/gabime/spdlog/releases/tag/v1.17.0), [GLM 1.0.3](https://github.com/g-truc/glm), [VMA 3.5.0](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator), [cgltf](https://github.com/jkuhlmann/cgltf) and [stb_image](https://github.com/nothings/stb), verifies their SHA-256 and keeps them in `out/downloads`. All build configurations share that cache. Their build outputs stay separate.

| Preset | Builds | Needs |
| --- | --- | --- |
| `ci` | 2D, audio, visual novel, character and inventory modules with their tests. Continuous integration uses it. | No GPU or Vulkan SDK |
| `novel` | The visual novel sample and its tests | No GPU or Vulkan SDK |
| `debug`, `release` | Everything, including the 3D sandbox | Vulkan SDK |

Each preset has a workflow that configures, builds and tests, for example `cmake --workflow --preset release`. Build outputs go to `out/build/<preset>/bin`. After a Release build you can install a self-contained folder.

```sh
cmake --install out/build/release --prefix out/bEngine-P3
```

`ctest --preset debug` and `ctest --preset release` rerun the tests on their own. The default tests cover window input, log fallback, Unicode paths, external buffers, mirrored nodes, automatic framing, the cloister GLB, material channels, camera movement, HUD layout and the P0 launch screen.

On a machine with a graphical desktop and a Vulkan device, you can enable GPU tests per configuration. CTest adds synchronization validation for those runs.

```sh
cmake --preset debug -DBENGINE_GPU_TESTS=ON
cmake --build --preset debug
ctest --preset debug -L gpu -V
```

Windows x64 builds download and verify [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16). With a compatible GPU and a graphical desktop, you can enable the extra NVIDIA tests.

```sh
cmake --preset release -DBENGINE_GPU_TESTS=ON -DBENGINE_NVIDIA_TESTS=ON
cmake --build --preset release
ctest --preset release -L nvidia
```

On Linux, use the same Debug and Release presets. First install your distribution's development packages as described in [SDL's Linux notes](https://wiki.libsdl.org/SDL3/README-linux), then run `./out/build/debug/bin/bEngineSandbox`. The Linux graphical desktop still needs testing on real hardware.

## Using bEngine in a project

Set build options in the parent project before `add_subdirectory`, then link the targets you use. As a subproject, bEngine does not build its samples or tests.

```cmake
set(BENGINE_CHARACTER ON)   # Only when you need character movement
add_subdirectory(external/bEngine)
add_executable(MyGame main.cpp)
target_link_libraries(MyGame PRIVATE bEngine::Engine bEngine::Character bEngine::Inventory)
```

| Target | Build option | Contents |
| --- | --- | --- |
| `bEngine::Engine` | Always. `BENGINE_3D` is on by default | Files, logging, windows and input. With 3D it also includes scene import and Vulkan rendering. |
| `bEngine::Files` | Always | C++23 file I/O and UTF-8 paths. Usable without a window. |
| `bEngine::Assets` | On demand | Async handles, file dependencies, hot reload, budgeted eviction and the bEnginePack tool. |
| `bEngine::Entities` | `BENGINE_ENTITIES`, mixed rendering or 3D | Transforms, persistent IDs, component queries and draw lists. Optional EntityPhysics and EntityAudio adapters. |
| `bEngine::SceneAssets` | `BENGINE_WORLD_RUNTIME` or 3D | Async glTF, PNG and JPEG import from files or packs. |
| `bEngine::WorldRuntime` | `BENGINE_WORLD_RUNTIME` | Tile scheduling, nearby interiors and collision, floating origin and saved changes. Link WorldRenderer for Vulkan. |
| `bEngine::Gameplay` | `BENGINE_WORLD_RUNTIME` | [Interaction and editing](Docs/Gameplay.md), prefabs, NPC perception and routing, animation and frame profiling. |
| `bEngine::Logic` | `BENGINE_WORLD_RUNTIME` | Numeric event scripts and reloadable native modules. |
| `bEngine::Playtest` | `BENGINE_WORLD_RUNTIME` | Character controls and navigation goals in a running world. Isolated guard, inventory and script tests. |
| `bEngine::Session` | `BENGINE_WORLD_RUNTIME` | Weather, resident schedules, fixed-step server and interpolated client snapshots. |
| `bEngine::Scene3D` | `BENGINE_ENTITIES` / `BENGINE_MIXED` or `BENGINE_3D` | [Scene nodes and camera](Docs/Mixed.md#交互场景), path sampling, ray picking, daylight and static glTF caching. |
| `bEngine::Playback` | On demand | [Events, timelines and state replay](Docs/Playback.md), usable without a window. |
| `bEngine::Network` | On demand | Nonblocking framed IPv4 connections and LAN announcements. |
| `bEngine::Audio` | `BENGINE_AUDIO` or `BENGINE_2D` | `AudioDevice` manages the SDL device and `AudioPlayer` plays WAV files. Usable on its own. |
| `bEngine::Renderer2D` | `BENGINE_2D` | SDL canvas, images and text. Still pulls in audio for existing projects. |
| `bEngine::Renderer2D` | `BENGINE_MIXED` | [Mixed 2D and 3D](Docs/Mixed.md). Render depth-tested `be::Mesh` instances to transparent images and interleave them with canvas drawing. Enables 2D and GLM. Works without a Vulkan device. D3D11 on Windows supports instancing and directional shadows. [Named model parts](Docs/Mixed.md#从-blender-到独立部件) add roughness and emission. D3D11 supports optional 4× MSAA. |
| `bEngine::VisualNovel` | Built when linked | Windowless scripts, playback clock, skip-read, history rewind, saves and migration. Depends only on C++23 and Files. |
| `bEngine::VisualNovel2D` | `BENGINE_2D` | A [ready-made reader](Docs/VisualNovel.md#接入通用阅读器) with stage, dialogue box, quick menu, choices, history and save screens. |
| `bEngine::Inventory` | Built when linked | Item catalog, slot runs with size limits, nested containers such as pockets and backpacks, drag-and-drop moves, item piles in the world and text saves. A dropped container keeps its contents. Single items carry a counter, such as rounds loaded. No rendering dependency. Depends only on C++23. |
| `bEngine::Physics` | `BENGINE_PHYSICS` or `BENGINE_CHARACTER` | [Rigid bodies](Docs/Physics.md) in one world that characters, level collision and movable things share: boxes, balls, capsules, cylinders, hulls and compounds with mass from their material, hinges with limits, friction and locks, contact events for sound and damage, carrying and throwing, and whole areas taken out and put back. Fixed steps on a set number of threads with the same result whatever that number. Sleeping bodies cost next to nothing. No Jolt types in its interface. |
| `bEngine::Character` | `BENGINE_CHARACTER` | Jolt character movement, follow camera and an [XPBD cloth solver](Engine/Modules/Character/Cloth.hpp). Works with both renderers turned off. `Drive::jump` doubles as climb and checks once per press: it mounts a reachable top ahead, rounded edges such as a car's included, or jumps. Pressing it again in the air mounts a top within standing reach. `Drive::face` turns the body to the heading, for example while aiming, and `OrbitCamera::aim` eases the camera in over the shoulder. `Motor::loadModels` cooks static collision straight from render models: each model is welded and simplified once, within a set error (1.5 cm by default) that is measured on the result in both directions rather than taken from the simplifier's estimate, so a model that cannot meet it is simplified less or kept as it is. Models cook in parallel, every placement shares its model's shape, and nearby placements become one body per cell. No separate collision meshes or LOD picking are needed. `Motor::loadMesh` takes world-space triangles instead, split into cells. `Motor::addAgent` adds further characters to the same scene, such as crowds or creatures the game steers, which collide with the world, the player and each other. `Motor(world)` puts all of them into a shared `bEngine::Physics` world, where they push crates, kick cans and are stopped by doors. |

`BENGINE_2D`, `BENGINE_AUDIO`, `BENGINE_PHYSICS` and `BENGINE_CHARACTER` are off by default. A default 3D project keeps using `bEngine::Engine`. For 2D only, turn `BENGINE_3D` off explicitly. The physics and character modules bring in GLM and Jolt. Gamepad input and menu navigation don't need it.

<details>
<summary><b>Source layout</b></summary>

| Folder | Main entry points and conventions |
| --- | --- |
| [Core](Engine/Core) | `readFile` limits file length. `writeFileReplacing` writes a temporary file in the same folder, then replaces the original. Use one writer per path. Callers handle errors. `Utf8.hpp` decodes strictly and slices by code point. |
| [Platform](Engine/Platform) | `basePath` and `prefPath` give the program and user folders. Each frame, dispatch with `Window::pollEvent` or collect with `Window::events`. Both share one queue. `Gamepad` manages a single active controller. `MenuStick` supports repeat and return-to-center navigation. `ActionLatch` switches actions such as crouch between hold and toggle. |
| [UI](Engine/UI) | Navigation provides hit testing, focus wrapping, slider steps and timers. MenuInput unifies keyboard, mouse, gamepad and window focus. Drawing2D provides aligned layout and the paper plane marker. |
| [Scene](Engine/Scene) and [Assets](Engine/Assets) | Scene defines data such as `Mesh` and `StaticScene`. Assets handles glTF parsing, transforms, decoding, LOD generation and texture cooking ([TextureCook](Engine/Assets/TextureCook.hpp)), with `parallelFor` on a persistent worker pool. |
| [Renderer](Engine/Renderer) | `SceneView` is the per-frame input. `perspectiveView` takes a vertical field of view in radians. `LodSelection` picks LOD levels at runtime. `TemporalHistory` and `Daylight` manage frame history and lighting. `Renderer::timings` gives the GPU time of each pass of the last finished frame from timestamp queries, with the CPU recording time, the parts drawn and the draw commands that carried them, and per pass the submitted triangles and the vertex, primitive and fragment counts from pipeline statistics; `Renderer::memoryUse` gives device memory in use against the driver's budget. A `PointLight` with a `spot` direction and cone lights only inside the cone, in every shader and in the global illumination bake. Several skinned characters can share a frame: a material's `palette` picks one of `SceneView::actorPoses`, up to `MaxActors` palettes of 64 joints. |
| [RHI/Vulkan](Engine/RHI/Vulkan) | `VulkanRenderer.cpp` implements `be::Renderer`. Devices, swapchains, resources, drawing and readback stay in the backend. Each swapchain image owns its own present semaphore. See the [Vulkan synchronization guide](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html). |
| [RHI/Presentation](Engine/RHI/Presentation) | `PresentationSession` coordinates native Vulkan presentation, Streamline and FidelityFX. The `Windows` folder holds the DXGI interop and D3D12 code. |
| [Modules](Engine/Modules) | `be::character::Motor` and `OrbitCamera`, `be::inventory::Item` and `Ground`, and `be::vn::Story` and `Playback` are independent of each other. Items store ids, counts and nested contents. Names, icons, equipment rules and effects come from the game. |
| [Samples](Samples) and [Tests](Tests) | Sandbox owns the sandbox shortcuts. Tide shows the visual novel flow. The window tests and sandbox shortcut tests run separately. |
| [Tools](Tools) and [Resources](Resources) | Project font scripts reuse `SubsetFont.py`. The shared wordmark path is in the CMake variable `BENGINE_WORDMARK`. The runtime file is still named `Wordmark.png`. |

</details>

### Customization

- The window layer only reports close, redraw and fullscreen events. The application decides what keys do. [Sandbox/Controls.cpp](Samples/Sandbox/Controls.cpp) shows how the sandbox maps Esc, W, wireframe, time of day and similar actions. `FreeCamera::update` takes a `CameraInput` and a `Movement`.
- Open worlds stream placed parts in chunks: set `RendererOptions::streamedParts` to the room needed, then `Renderer::addChunk(parts)` and `removeChunk(id)` between frames. Chunk parts use the scene mesh's geometry and materials, like a module library placed many times. Changes never wait for the GPU: a removed part's slot is reused once no frame in flight reads it, the near shadow cache rebuilds only when a change touches its window, and the distant shadow map is patched where parts came or went. Set `Mesh::farShadowRadius` as well, and the distant shadow map follows the camera instead of covering the mesh's bounds: it is a window of that half width in a fixed light frame, snapped to texels, rebuilt over eight frames when the camera drifts a fifth of the way or the sun steps, and swapped in when done, so the world can extend without limit. Not streamed yet: textures and geometry themselves, ray query scenes and irradiance.
- Projects can replace the scene shaders with `BENGINE_SHADER_Model`, `BENGINE_SHADER_Sun` and `BENGINE_SHADER_Mirror`. Each vertex entry point calls `useDraw(id)` with `uint id : SV_VulkanInstanceID` and passes `id` to its fragment shader in a `nointerpolation` varying, where `useDraw` is called again. After that, `material`, `part` (the draw record: `originHeight`, `placement`) and the texture names work as before. The Model shader also provides `depthMain` for the depth prepass. It must discard every pixel `fragmentMain` discards; set `Material::depthPrepass` to false for surfaces it cannot predict. Material scenes need a device with descriptor indexing (partially bound sampled image arrays).
- `RendererOptions::applicationName` sets the Vulkan application name. For custom post-processing, set `BENGINE_SHADER_Post`. SPIR-V and DXIL compile from the same source file. `BENGINE_SURFACE_VELOCITY` turns on material motion vectors in both C++ and Slang. `BENGINE_FLOAT_UI` selects floating-point UI targets.
- 3D applications can reuse the [weather, volumetric cloud and global illumination interfaces](Docs/Environment.md). The application supplies the weather sequence, scene bounds, lights and art parameters. `Environment/Climate.hpp` turns a `Calendar` and the current weather into a season and air temperature.
- After changes to build scripts or shared headers, reconfigure CMake and rebuild. If a game builds part of its code as a hot-reload module, rebuild the module and the executable together.

## Documentation

The detailed guides are in Simplified Chinese.

| Guide | Covers |
| --- | --- |
| [Runtime](Docs/Runtime.md) | Resources, scene entities, streamed worlds, physics and saves |
| [Environment](Docs/Environment.md) | Weather cycles, volumetric clouds, rain and global illumination |
| [GPU profiling](Docs/GPU.md) | Frame timings, fixed camera runs, image comparisons and cache tests |
| [RTX](Docs/RTX.md) | DLSS, FSR, frame generation, Reflex and ray-traced reflections |
| [Automatic LOD](Docs/AutoLOD.md) | How LOD levels are generated and chosen |
| [World layout](Docs/World.md) | Regions, terrain, rivers, roads, towns and plots, and their meshes |
| [Buildings](Docs/Buildings.md) | How buildings are generated and checked |
| [Visual novel](Docs/VisualNovel.md) | Building, integrating the reader and writing scripts |

## Contributing and license

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) first.

bEngine is dual-licensed.

- **Open source**: the [GNU General Public License version 3](LICENSE). You may use, change and share bEngine under its terms. A program that includes bEngine and is distributed must be released under the GPL as well, with its source code.
- **Commercial**: to ship a program without releasing its source under the GPL, buy a commercial license from the copyright holder. Open an issue in this repository to ask for one.

As an additional permission under section 7 of the GPL, you may combine bEngine with the NVIDIA Streamline, DLSS and Reflex runtime libraries and distribute the result. The exact wording is in [NOTICE](NOTICE).

When you distribute bEngine or a program built with it, include `LICENSE` and [NOTICE](NOTICE). `cmake --install` copies them into the `Licenses` folder as `bEngine.txt` and `bEngine-NOTICE.txt`. Third-party components and sample assets keep their own licenses, listed in [THIRD_PARTY.md](THIRD_PARTY.md).

Versions up to and including commit `ccf5a7c` were released under the Apache License 2.0 and remain available under it.
