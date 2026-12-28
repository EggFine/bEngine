# 第三方组件与素材

bEngine 自身采用双重许可：[GNU 通用公共许可证第 3 版](LICENSE)，或向版权方购买的商业授权。下列第三方组件和素材保留各自的许可。

本仓库不包含第三方源代码或程序库。示例素材里的第三方内容见下方「示例素材」。首次配置 CMake 时，下列依赖会从官方地址下载，按 SHA-256 校验后保存在 `out/downloads`。`cmake --install` 会把各自的许可文本复制到安装目录的 `Licenses`。分发编译好的程序时，请保留该目录。

## 构建时下载的依赖

| 组件 | 版本 | 许可 | 何时使用 |
| --- | --- | --- | --- |
| [SDL](https://github.com/libsdl-org/SDL) | 3.4.22 | zlib | 始终 |
| [spdlog](https://github.com/gabime/spdlog)，含内置的 fmt | 1.17.0 | MIT | 始终 |
| [stb](https://github.com/nothings/stb) | 提交 `21866938` | MIT 或公有领域 | 始终 |
| [JSON for Modern C++](https://github.com/nlohmann/json) | 3.12.0 | MIT | MCP 服务 |
| [GLM](https://github.com/g-truc/glm) | 1.0.3 | MIT 或 Happy Bunny | 3D 或角色模块 |
| [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | 3.5.0 | MIT | 3D |
| [cgltf](https://github.com/jkuhlmann/cgltf) | 提交 `85cd6238` | MIT | 3D |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | 1.3 | MIT | 3D 或角色模块 |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | 5.7.0 | MIT | 角色模块 |
| [NVIDIA Streamline](https://github.com/NVIDIA-RTX/Streamline) | 2.14.16 | MIT | Windows x64 的 3D 构建 |
| Streamline 附带的 DLSS 与 Reflex 运行库 | 随 Streamline | NVIDIA RTX SDKs License、NVIDIA SDK License | Windows x64 的 3D 构建 |
| [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 的 FSR 头文件与签名运行库 | 2.4.0 | MIT，另见 SDK 的第三方声明 | Windows x64 的 3D 构建 |

NVIDIA 与 AMD 的运行库只在构建时取得，不进入版本库。NVIDIA 的运行库是专有许可，[NOTICE](NOTICE) 里按 GPL 第 7 条给出了把它们和 bEngine 合在一起分发的附加许可。随程序分发这些 DLL 时，需要遵守安装目录 `Licenses/Streamline` 和 `Licenses/FidelityFX` 中的条款。

构建还需要 Vulkan SDK 中的 `slangc` 与 `spirv-val`。它们不随程序分发。

## 示例素材

| 素材 | 来源与许可 |
| --- | --- |
| `Resources/Branding/Wordmark.png`、`Samples/Sandbox/Assets/bEngine.ico` | bEngine 的标志和图标，为本项目原创。 |
| `Samples/Sandbox/Assets/Station.png`、`Controls.png`、`Hud.png`、`Lighting.png` | 沙盒的启动画面和界面图集，为本项目原创。 |
| `Samples/Sandbox/Assets/Cloister.glb` | 庭院布局、回廊和日晷为本项目制作。石材、木材、植被、雕像、花瓶和全景来自 Poly Haven，采用 CC0。逐项署名见 [Attribution.md](Samples/Sandbox/Assets/Attribution.md)。 |
| `Samples/Tide/Assets/Tide.ttf` | Noto Sans SC 的子集，采用 SIL Open Font License 1.1，许可文本见 [Noto-OFL.txt](Samples/Tide/Assets/Noto-OFL.txt)。 |
| `Samples/Tide/Assets/*.png` | 使用图像生成工具制作，完整提示词见 [Assets.md](Samples/Tide/Assets.md)。 |
| `Samples/Tide/Assets/*.wav` 与 `Tide.vn` | 为本示例原创。 |
| `Docs/Images` | README 用图。标志由 Wordmark.png 裁切而来。截图来自本仓库的示例，以及作者开发中的游戏 Project Ember 和 Project Iris，均为本项目原创。 |
