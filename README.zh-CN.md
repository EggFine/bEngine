<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="Docs/Images/logo-dark.png">
    <img alt="bEngine" src="Docs/Images/logo-light.png" width="380">
  </picture>
</p>

<p align="center">
  <b>用 C++23 编写的模块化游戏引擎</b><br>
  Vulkan 3D 渲染 | SDL3 2D 与视觉小说 | Jolt 角色运动 | 背包系统
</p>

<p align="center">
  <a href="https://github.com/EggFine/bEngine/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/EggFine/bEngine/actions/workflows/ci.yml/badge.svg"></a>
  <a href="LICENSE"><img alt="License: GPL-3.0 or commercial" src="https://img.shields.io/badge/license-GPL--3.0%20or%20commercial-blue"></a>
  <img alt="C++23" src="https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus">
  <img alt="Vulkan 1.3" src="https://img.shields.io/badge/Vulkan-1.3-AC162C?logo=vulkan">
  <img alt="Platform: Windows x64" src="https://img.shields.io/badge/platform-Windows%20x64-0078D6">
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b>
</p>

<p align="center">
  <img alt="黄昏时的日晷庭院，使用光追日照阴影" src="Docs/Images/sandbox-dusk.jpg" width="100%">
  <br><sub>黄昏时的沙盒，开启光追日照阴影：<code>bEngineSandbox --rt --hour 17.75 --ev -0.25</code></sub>
</p>

> [!NOTE]
> bEngine 处于早期阶段（0.1.0），接口仍可能变化。主要在 Windows x64 上开发和测试，Linux 尚未在图形桌面上验证。

## 目录

- [功能](#功能)
- [画面](#画面)
- [用 bEngine 制作](#用-bengine-制作)
- [快速开始](#快速开始)
- [示例](#示例)
- [构建和验证](#构建和验证)
- [在项目中使用](#在项目中使用)
- [文档](#文档)
- [参与开发与许可](#参与开发与许可)

## 功能

各部分分别构建。2D 游戏不会引入 Vulkan，命令行工具不需要打开窗口。

**3D 渲染**
- Vulkan 1.3 与 Slang。支持 glTF 2.0 静态场景，金属度与粗糙度材质，法线、环境遮蔽和自发光贴图，以及自动 LOD。
- 线性 FP16 HDR 管线，带亮部扩散和色调映射，可输出 HDR10 与 scRGB。
- 动态日月、天气循环、体积云和基于探针的全局光照。局部光源可以是点光源，也可以是聚光灯。
- 简单的日历和季节，气温随昼夜和天气变化，还能算出考虑风、湿衣服和保暖的体感温度。
- 基于 Vulkan 光线查询的光追阴影与反射，设备不支持时回退到阴影贴图和平面倒影。
- 面向大场景的 GPU 驱动绘制：逐件、逐簇的剔除、LOD 选择和绘制命令都在显卡上完成，带两阶段遮挡剔除。测试场景常驻 111 万个部件，每帧 CPU 录制约 0.7 毫秒。
- 运行中流式加载：区块可以自带几何、贴图和材质，按每帧预算上传。流式内容目前还不参与光追效果。
- Windows x64 上支持 DLSS、DLAA、FSR、DLSS 与 FSR 帧生成，以及 NVIDIA Reflex。

**程序化世界**（开发中）
- 由种子生成的无限大世界布局：地形、河流、聚落、道路、城市街块和建筑地块。任意一块都能单独生成并和邻居对得上，所有决策都用整数，每台机器结果一致。
- 带房间、家具和住户的建筑内部，用可达、采光、不重叠等规则自动检查。目前有老式居民楼、自建房和骑楼。
- 把两者变成渲染网格的模块。

**2D 与视觉小说**
- 基于 SDL3 的画布，支持图像、文字和音频。
- [在 2D 画布中插入三维图层](Docs/Mixed.md)，适合棋子、骰子和模型预览。CPU 光栅化与 Vulkan 渲染器共用网格格式。
- 视觉小说运行时，含剧本格式、已读快进、历史回退、存读档和存档迁移，另有可直接接入的阅读界面。

**玩法**
- Jolt 角色运动，支持楼梯、斜坡、蹲下、跳跃和攀爬，配有环绕跟随相机。同一场景可加入更多角色，碰撞可直接由关卡的三角面生成。
- [刚体与布娃娃](Docs/Physics.md)支持为高速物体单独开启连续碰撞检测，人形角色能从仰卧或俯卧撑地起身，途中失去支撑、被障碍挡住或再次受击时可中断动作。
- 用于服装的 XPBD 布料。
- 背包模块，按格子存放物品。容器无论放到哪里都带着里面的东西。支持拖拽移动、世界中的物品堆和文本存档，不依赖渲染。

**AI 开发工具**
- 让 [bengine-player](.agents/skills/bengine-player/SKILL.md) 在测试地块用真实角色控制器移动、观察和交互。支持实时控制、逐帧回放、失败截图和脚本修复后复测。
- [可破坏隔墙](Docs/Destruction.md)支持定点贯穿、失去支撑后成组坍塌、碎块撞倒角色和跨区存档。运行 `bEngineDestruction` 可用鼠标试打，MCP 能逐步回放和定位差异。
- [本地 MCP 服务和 Agent Skills](Docs/AI.md)支持查看项目、编辑预制体、预览物理效果、测试玩法脚本和城镇交互。服务通过标准输入输出通信，无需 GPU 或模型密钥。
- Codex 可直接发现[四份技能](.agents/skills)，其他客户端也可通过 MCP 提示模板使用。写入支持试运行、版本检查和会话内撤销。

**工程**
- 依赖固定版本，配置时按 SHA-256 校验，第三方内容不进版本库。
- 自动测试不需要显卡。可选的 GPU 测试会开启 Vulkan 验证层。

## 画面

<table>
  <tr>
    <td width="50%"><img width="350" alt="正午的日晷庭院" src="Docs/Images/sandbox-day.jpg"><br><sub>正午的日晷庭院，八盏局部光源与烘焙遮蔽</sub></td>
    <td width="50%"><img width="350" alt="夜晚的日晷庭院" src="Docs/Images/sandbox-night.jpg"><br><sub>夜晚，月光、星空与暖色点光源</sub></td>
  </tr>
  <tr>
    <td width="50%"><img width="350" alt="机械陀螺仪示例" src="Docs/Images/sandbox-gyroscope.jpg"><br><sub>机械陀螺仪示例：<code>bEngineSandbox --p1</code></sub></td>
    <td width="50%"><img width="350" alt="视觉小说示例《海风来信》" src="Docs/Images/tide.jpg"><br><sub>2D 视觉小说示例《海风来信》</sub></td>
  </tr>
</table>

## 用 bEngine 制作

下面的游戏展示了引擎模块的不同组合，截图来自各自的自动测试。

### [大富翁 Richman](https://github.com/EggFine/Richman)

一款支持 2 至 8 人的地产桌游，可以单人挑战 AI，也可以局域网联机。游戏通过[混合绘制](Docs/Mixed.md)在 2D 棋盘与操作界面之间放置三维骰子、建筑和棋子。[Models.cpp](https://github.com/EggFine/Richman/blob/main/Source/Models.cpp) 展示了如何缓存静止的棋子，以及如何在骰子翻滚时按姿态重新绘制。 Richman 还用[时间轴和回放](Docs/Playback.md)控制落骰、逐步播放和历史查看，并使用网络模块传输对局状态。 8.3 版的[城市镜头](https://github.com/EggFine/Richman/blob/main/Source/Director.cpp)让玩家在同一回合里切换平面棋盘和可操作的三维城市。

<table>
  <tr>
    <td width="33%"><img width="225" alt="大富翁主菜单" src="https://raw.githubusercontent.com/EggFine/Richman/main/Docs/Menu.png"><br><sub>主菜单</sub></td>
    <td width="33%"><img width="225" alt="神州高铁棋盘上方的两枚三维骰子" src="https://raw.githubusercontent.com/EggFine/Richman/main/Docs/Turn.png"><br><sub>掷骰与回合结果</sub></td>
    <td width="33%"><img width="225" alt="海岛假日六个席位与微缩建筑" src="https://raw.githubusercontent.com/EggFine/Richman/main/Docs/Islands.png"><br><sub>海岛假日</sub></td>
  </tr>
</table>

### Project Ember

第三人称探索游戏，舞台是天气不断变化的老城。使用 3D 渲染、角色运动和背包模块。

<table>
  <tr>
    <td width="33%"><img width="225" alt="实时三维主菜单" src="Docs/Images/ember-menu.jpg"><br><sub>实时三维主菜单与景深</sub></td>
    <td width="33%"><img width="225" alt="体积云下的运河桥" src="Docs/Images/ember-canal.jpg"><br><sub>体积云与第三人称角色</sub></td>
    <td width="33%"><img width="225" alt="雨后的公园" src="Docs/Images/ember-park.jpg"><br><sub>雨后的湿润地面与平面倒影</sub></td>
  </tr>
  <tr>
    <td width="33%"><img width="225" alt="光追反射的河面" src="Docs/Images/ember-river-rtx.jpg"><br><sub>河面的光追反射</sub></td>
    <td width="33%"><img width="225" alt="光追反射的路面积水" src="Docs/Images/ember-road-rtx.jpg"><br><sub>路面积水的光追反射</sub></td>
    <td width="33%"><img width="225" alt="店铺室内" src="Docs/Images/ember-interior.jpg"><br><sub>全局光照探针照亮的室内</sub></td>
  </tr>
</table>

### Project Iris

恋爱视觉小说《明天是星期二》，使用 2D 渲染和视觉小说模块。

<table>
  <tr>
    <td width="33%"><img width="225" alt="《明天是星期二》标题菜单" src="Docs/Images/iris-menu.jpg"><br><sub>标题菜单</sub></td>
    <td width="33%"><img width="225" alt="两人在河堤上对话" src="Docs/Images/iris-riverbank.jpg"><br><sub>沉浸阅读界面，对白直接叠在画面上</sub></td>
    <td width="33%"><img width="225" alt="分支选项" src="Docs/Images/iris-choices.jpg"><br><sub>分支选项</sub></td>
  </tr>
</table>

## 快速开始

需要 CMake 3.28 或更高版本、Ninja 和 C++23 编译器。Windows 上使用 MSVC x64 开发环境和 Windows SDK。3D 模块还需要含 `slangc`、`spirv-val` 和验证层的 Vulkan SDK。

```sh
git clone https://github.com/EggFine/bEngine.git
cd bEngine

# 不需要显卡和 Vulkan SDK：2D、音频、视觉小说、角色运动和背包
cmake --workflow --preset ci

# 全部模块，包括 3D 沙盒
cmake --workflow --preset release
```

Windows 上也可以双击 `Run.cmd` 构建并打开 3D 沙盒，或双击 `RunNovel.cmd` 打开视觉小说。

### 连接 AI 客户端

`ci` 预设会构建 `bEngineMCP`，运行测试需要 Python 3.9 以上版本。其他顶层构建可加 `-DBENGINE_MCP=ON`。在仓库根目录运行下列命令，生成只读的示例项目配置。

```sh
out/build/ci/bin/bEngineMCP --project Samples/World/Assets --read-only --print-config codex
```

支持 `mcpServers` 的客户端可用 `--print-config json`。Windows 使用 `bEngineMCP.exe`。要允许写入，请改用自己的资源目录并移除 `--read-only`。详见[接入、限制和示例](Docs/AI.md)。

无需模型或显卡即可运行[自动进屋取物测试](Samples/World/Tests/Collect.json)。要用第一视角观看自动取物，可在 3D 构建中运行 `bEngineWorldSandbox --ai-playtest`。

```sh
out/build/ci/bin/bEngineMCP --project Samples/World/Assets --test Samples/World/Tests/Collect.json
```

## 示例

### 流式城镇

[世界运行时示例](Docs/Runtime.md)支持飞行、步行、进入建筑和跨区块保存物体。按住鼠标左键转动视角，WASD 移动，Tab 切换步行和飞行。按 E 放灯，F5 保存，F9 重新载入。需要 Vulkan SDK。

[玩法与开发工具](Docs/Gameplay.md)覆盖预制体编辑、热重载、联机、基准测试和发布。按 F 操作门窗或柜子，R 取物，T 存入，N 在附近入口生成 NPC。

```sh
cmake --preset release -DBENGINE_WORLD_RUNTIME=ON
cmake --build --preset release --target bEngineWorldSandbox
out/build/release/bin/bEngineWorldSandbox
```

### 3D 沙盒

沙盒（P3 阶段）使用 SDL3、Vulkan 1.3 和 Slang 渲染 glTF 2.0 静态场景。默认打开「日晷庭院」，可以走进回廊或飞到高处观察日照、材质和阴影。自由相机暂未加入碰撞和重力。

安装后打开 `out/bEngine-P3/bEngineSandbox.exe`，或从源码运行 `.\Run.cmd`，默认构建 Debug。优化构建运行 `.\Run.cmd release`。Windows x64 统一包含原生渲染和 DLSS 运行库，需要 Vulkan 1.3 驱动。移动程序时保留同目录的 `Assets`、`Shaders`、`Licenses`、`Streamline` 和 `FidelityFX` 子目录。

<details>
<summary><b>操作</b></summary>

| 操作 | 结果 |
| --- | --- |
| W、A、S、D | 沿观察方向前后移动或左右平移 |
| Q、E | 下降、上升 |
| 按住 Shift | 加速飞行 |
| 鼠标左键或右键拖动 | 转动视角 |
| 滚轮 | 改变视野角 |
| F2 | 切换线框与实体，需要显卡支持非实心填充 |
| F3 | 依次切换黄昏、夜晚、上午与下午 |
| F4 | 启停连续昼夜变化 |
| + 和 − | 每次调整 0.25 EV，范围为 −4 到 +4 |
| F7 | 查看运动矢量，移动相机检查方向与大小 |
| R | 恢复初始位置、朝向和视野角 |
| F1 | 显示或隐藏快捷键、分辨率和帧率 |
| F11 或 Alt + Enter | 切换桌面全屏和窗口模式 |
| 拖动窗口边缘 | 调整大小，标题栏同步显示实际像素尺寸 |
| Esc 或关闭按钮 | 正常退出并写入日志 |

</details>

<details>
<summary><b>打开其他场景</b></summary>

把本地 `.glb` 或 `.gltf` 文件拖到 `bEngineSandbox.exe` 图标上，也可从命令行指定文件。外部缓冲区和贴图相对于模型文件解析，请保留原有目录结构。

```powershell
.\bEngineSandbox.exe --scene "D:\Models\Courtyard.glb"
.\bEngineSandbox.exe "D:\Models\Sample\scene.gltf"
```

引擎读取默认场景，将节点变换应用到静态顶点。优先使用首个透视相机，没有相机时按几何包围球取景。支持索引及非索引三角形、三角带与扇形、顶点颜色、两套 UV、纹理变换，以及外部、内嵌或 Base64 编码的 PNG 和 JPEG。

基础材质使用颜色、金属度与粗糙度、切线空间法线、环境遮蔽、自发光五个贴图槽。颜色和自发光使用 sRGB，其余按线性数据读取。没有设置贴图缓存时，由显卡生成多级渐远纹理；支持时最多启用 8 倍各向异性过滤。用 `setTextureCache(目录)` 设置缓存后，加载器会把每张贴图烹饪一次：在 CPU 上生成整条 mip 链（颜色在线性光下滤波，法线贴图逐级重新归一化），用 bEngine 自研的 BC7 编码器（模式 1、3、5、6）压缩，法线贴图压成 BC5，再按源图片的哈希存进缓存。以后加载直接读烹饪好的文件，连图片解码都省掉。测试会把 BC7 的结果和显卡自己的解码器逐字节比较。着色器用 X、Y 算出法线的 Z，所以两种法线贴图都能用。半透明图元按中心距离排序，交叠时可能出现顺序误差。

当前导入范围为静态网格。骨骼动画、变形目标、Draco、Meshopt 和 KTX2 压缩资源尚未接入。示例采用动态日照、月光、八盏局部点光源和烘焙顶点遮蔽。天空在全景球上叠加昼夜渐变、日月和星光。回廊、日晷和旗帜为本项目制作，雕像、植被、贴图和全景素材见[场景来源清单](Samples/Sandbox/Assets/Attribution.md)。

</details>

<details>
<summary><b>光照与图形选项</b></summary>

原生路径支持 MSAA。场景先写入线性 FP16 HDR 颜色缓冲，经过曝光、亮部扩散和色调映射，再合成显示分辨率的界面。沙盒默认使用 SDR。接入引擎的游戏可以通过 `RendererOptions::hdrOutput` 请求 HDR10 或 scRGB，使用 `Renderer::displayOutput()` 获取当前生效的格式。环境反射使用全景图的多级采样。沙盒未启用光追反射和全局光照。

带材质的场景从间接缓冲绘制。每个物件在存储缓冲里有一条绘制记录（摆放和材质），所有材质都索引同一个场景贴图数组，所以一个通道的全部物件只需几条绘制命令。不透明和遮罩表面先在深度预通道里写深度，主画面每个像素大约只着色一层；半透明和覆盖表面照旧在后面画。深度是单采样时，主视图还会在 GPU 上分两阶段剔除摆放物件：先画上一帧可见物件的深度，建层级深度图，用它测试其余物件，再把新露出来的补画上，所以不会有物件晚一帧出现。摆放物件按最多 128 个连续三角形一簇剔除，每簇有自己的包围球，所以一栋大楼露出的那一面不再连带画出其余部分；倒影也按各自的视锥剔除簇。间接命令放在 CPU 可以映射的显存里。`SceneView::occlusionCulling` 可以关掉剔除，用来排查问题或做前后对比。设置了近处阴影（`Mesh::nearShadowRadius`）时，静态投影者会被缓存：只在镜头移出一定范围或太阳走过一小步时，才分四帧重画进两张缓存图中的一张；每帧从就绪的那张复制一份，再叠画会动的投影者，影子落不到主视图和倒影里任何可见位置的会被跳过。阴影会变形的材质，不论是蒙皮还是随风摆动，都要设置 `Material::animatedCaster`。倒影从近到远绘制，并按倒影分辨率允许的误差选择 LOD。

`--rt` 使用 Vulkan 光线查询计算不透明几何的日月阴影，植被仍使用裁剪阴影贴图。设备不支持时自动回退到阴影贴图。下列命令从程序目录运行。

```powershell
.\bEngineSandbox.exe --rt --hour 17.75 --ev -0.25
.\bEngineSandbox.exe --hour 22 --cycle
.\bEngineSandbox.exe --motion
```

在 Windows x64 上使用以下命令查询驱动支持、运行 DLSS 或开启 2× 帧生成。Windows 端仍使用 Vulkan 渲染场景，插帧通过同一块显卡上的 DXGI 队列呈现。能力查询与运行计数写入日志，详见 [RTX 集成说明](Docs/RTX.md)。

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
<summary><b>运行参数</b></summary>

在包含程序的目录中使用以下命令。GPU 名称按区分大小写的子串匹配，默认优先选择满足要求的独显。Debug 默认开启 Khronos 验证层，Release 可通过 `--validate` 开启。

```powershell
.\bEngineSandbox.exe --gpu 610M
.\bEngineSandbox.exe --wireframe
.\bEngineSandbox.exe --no-hud
.\bEngineSandbox.exe --validate --smoke-test preview.png
.\bEngineSandbox.exe --gpu-test
.\bEngineSandbox.exe --p1
.\bEngineSandbox.exe --p0
```

`--smoke-test [路径]` 在 1280 × 720 窗口中固定动画时间，呈现 5 帧后退出。指定路径时从交换链读回最后一帧并保存为 PNG，要求窗口表面支持拷贝源。`--gpu-test` 会开启验证层、连续呈现 48 帧、切换线框并调整三次窗口尺寸。自动测试遇到 Vulkan 验证警告或错误会返回非零退出码。

`--p1` 打开机械陀螺仪，保留空格暂停和 W 切换线框。`--p0` 打开静态启动画面。两者均支持 `--smoke-test`。

</details>

Windows 日志在 `%APPDATA%\bEngine\Sandbox\Logs\bEngine.log`。单个文件上限为 2 MiB，额外保留 3 份历史文件。文件无法写入时仍可从标准错误流或 Windows 调试器查看日志。

### 2D 视觉小说

双击 `RunNovel.cmd` 构建并运行中文短篇《海风来信》。编辑 [Tide.vn](Samples/Tide/Assets/Tide.vn) 并保存，运行中的开发版会尝试更新剧本。点击推进对话，按 A 自动播放，按 S 快进，按 H 回看，按 F5 和 F9 快速存读档。

独立的 `novel` 预设只使用 SDL3 和 C++23，不需要 Vulkan SDK、Slang 或 RTX 运行库。详见[构建、接入与剧本指南](Docs/VisualNovel.md)。

## 构建和验证

首次配置会下载 [SDL 3.4.22](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22)、[spdlog 1.17.0](https://github.com/gabime/spdlog/releases/tag/v1.17.0)、[GLM 1.0.3](https://github.com/g-truc/glm)、[VMA 3.5.0](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator)、[cgltf](https://github.com/jkuhlmann/cgltf) 和 [stb_image](https://github.com/nothings/stb)，按 SHA-256 校验后保存在 `out/downloads`。各构建配置共享下载缓存，编译产物相互独立。

| 预设 | 构建内容 | 环境要求 |
| --- | --- | --- |
| `ci` | 2D、音频、视觉小说、角色运动和背包模块及其测试。持续集成使用该预设。 | 不需要显卡和 Vulkan SDK |
| `novel` | 视觉小说示例及其测试 | 不需要显卡和 Vulkan SDK |
| `debug`、`release` | 全部模块，包括 3D 沙盒 | Vulkan SDK |

每个预设都有对应的工作流，可一次完成配置、编译和测试，例如 `cmake --workflow --preset release`。编译产物位于 `out/build/<预设>/bin`。构建 Release 后可生成独立运行目录。

```sh
cmake --install out/build/release --prefix out/bEngine-P3
```

`ctest --preset debug` 和 `ctest --preset release` 可单独重跑测试。默认测试覆盖窗口输入、日志回退、Unicode 路径、外部缓冲区、镜像节点、自动取景、回廊 GLB、材质通道、相机移动、提示层布局和 P0 启动画面。

在有图形桌面和 Vulkan 设备的机器上，可以按配置启用 GPU 测试。CTest 在该进程中额外开启同步验证。

```sh
cmake --preset debug -DBENGINE_GPU_TESTS=ON
cmake --build --preset debug
ctest --preset debug -L gpu -V
```

Windows x64 默认下载并校验 [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16)。有兼容显卡和图形桌面时，可以启用额外的 NVIDIA 测试。

```sh
cmake --preset release -DBENGINE_GPU_TESTS=ON -DBENGINE_NVIDIA_TESTS=ON
cmake --build --preset release
ctest --preset release -L nvidia
```

Linux 可使用通用 Debug 和 Release 预设。先按 [SDL 的 Linux 构建说明](https://wiki.libsdl.org/SDL3/README-linux) 安装对应发行版的开发包，再运行 `./out/build/debug/bin/bEngineSandbox`。Linux 图形桌面仍需实机验证。

## 在项目中使用

父项目在 `add_subdirectory` 前设置构建选项，然后链接用到的目标。作为子项目时不会构建示例和测试。

```cmake
set(BENGINE_CHARACTER ON)   # 需要角色运动时开启
add_subdirectory(external/bEngine)
add_executable(MyGame main.cpp)
target_link_libraries(MyGame PRIVATE bEngine::Engine bEngine::Character bEngine::Inventory)
```

| 目标 | 构建选项 | 内容 |
| --- | --- | --- |
| `bEngine::Engine` | 始终提供，`BENGINE_3D` 默认开启 | 通用文件、日志、窗口、输入。启用 3D 时还包含场景导入和 Vulkan 渲染。 |
| `bEngine::Files` | 始终提供 | C++23 文件读写与 UTF-8 路径，可脱离窗口单独使用。 |
| `bEngine::Assets` | 按需链接 | 异步资源句柄、文件依赖、热重载、按预算回收缓存、离线打包工具 bEnginePack。 |
| `bEngine::Entities` | `BENGINE_ENTITIES`、混合绘制或 3D | 层级变换、持久 ID、组件查询和绘制列表。可选 EntityPhysics、EntityAudio。 |
| `bEngine::SceneAssets` | `BENGINE_WORLD_RUNTIME` 或 3D | 从文件或资源包异步导入 glTF、PNG 和 JPEG。 |
| `bEngine::WorldRuntime` | `BENGINE_WORLD_RUNTIME` | 地块调度、近处室内与碰撞、浮动原点和世界账本。启用 3D 时可链接 WorldRenderer。 |
| `bEngine::Gameplay` | `BENGINE_WORLD_RUNTIME` | [交互与编辑器](Docs/Gameplay.md)、预制体、NPC 感知和寻路、动画控制器、帧耗时记录。 |
| `bEngine::Logic` | `BENGINE_WORLD_RUNTIME` | 事件脚本和支持热重载的原生插件接口。 |
| `bEngine::Playtest` | `BENGINE_WORLD_RUNTIME` | 控制世界中的玩家、执行导航目标，或在独立城镇副本中测试守卫、背包和脚本。 |
| `bEngine::Session` | `BENGINE_WORLD_RUNTIME` | 天气、居民日程、固定步长服务端、客户端快照和插值。 |
| `bEngine::Scene3D` | `BENGINE_ENTITIES` / `BENGINE_MIXED` 或 `BENGINE_3D` | [场景与镜头](Docs/Mixed.md#交互场景)，含父子变换、路径、射线拾取、日照及静态 glTF 模型缓存。 |
| `bEngine::Playback` | 按需链接 | [事件、时间轴与回放](Docs/Playback.md)，支持无窗口运行。 |
| `bEngine::Network` | 按需链接 | 非阻塞 IPv4 消息通道与局域网房间广播。 |
| `bEngine::Audio` | `BENGINE_AUDIO` 或 `BENGINE_2D` | `AudioDevice` 管理 SDL 设备，`AudioPlayer` 播放 WAV。可单独使用。 |
| `bEngine::Renderer2D` | `BENGINE_2D` | SDL 画布、图像和文字。为兼容已有项目继续传递音频依赖。 |
| `bEngine::Renderer2D` | `BENGINE_MIXED` | [混合绘制](Docs/Mixed.md)。把有独立深度缓冲的 `be::Mesh` 实例画成透明图层，在画布里和 2D 指令交错使用。自动启用 2D 和 GLM，不要求 Vulkan 设备。Windows 可用 D3D11 实例化绘制和方向光阴影。 [命名部件](Docs/Mixed.md#从-blender-到独立部件)支持材质粗糙度、自发光和可选四倍多重采样。 |
| `bEngine::VisualNovel` | 按链接需求构建 | 无窗口的剧本、播放时钟、已读快进、历史回退、存读档和迁移。仅依赖 C++23 与 Files。 |
| `bEngine::VisualNovel2D` | `BENGINE_2D` | [可直接接入的阅读器](Docs/VisualNovel.md#接入通用阅读器)，含舞台、对话框、快捷栏、分支、回看和存档界面。 |
| `bEngine::Inventory` | 按链接需求构建 | 物品目录、带尺寸限制的格子、口袋和背包这类可嵌套的容器、拖拽移动、世界中的物品堆，以及文本存读档。放下的容器保留里面的东西。单件物品可带一个计数，比如枪里装了几发子弹。不依赖渲染，仅依赖 C++23。 |
| `bEngine::Physics` | `BENGINE_PHYSICS` 或 `BENGINE_CHARACTER` | [刚体物理](Docs/Physics.md)。角色、场景碰撞和能动的东西在同一个世界里：盒、球、胶囊、圆柱、凸包和它们的组合，质量由材质得出；铰链带限位、摩擦和锁；接触事件可用于声音和受击；能搬、能扔，也能把整块区域取出再放回。固定步长，线程数可设，结果与线程数无关。休眠的物体几乎不花时间。接口里没有 Jolt 类型。 |
| `bEngine::Character` | `BENGINE_CHARACTER` | Jolt 角色运动、跟随相机和 [XPBD 布料求解器](Engine/Modules/Character/Cloth.hpp)，可在关闭两种渲染器时使用。`Drive::jump` 兼作攀爬，每次按下只判断一次：面前有可达的顶面时攀上（包括车顶这类圆角边缘），否则起跳。空中再按一次可攀上面前的平顶，可达高度与站立时相同。`Drive::face` 让身体转向指定方向（比如瞄准时），`OrbitCamera::aim` 让镜头平滑拉近到肩后。`Motor::loadModels` 直接用渲染模型生成静态碰撞：每个模型只焊接、简化一次，误差不超过设定值（默认 1.5 厘米）。这个误差是简化后双向实测的，不采用简化器自己的估算，达不到的模型会少简化一些或保留原样。各模型并行处理，所有摆放共用所属模型的形状，相邻的摆放按格子合成一个物体，不需要另做碰撞模型，也不用挑选 LOD。`Motor::loadMesh` 接收世界坐标下的三角面，按格子拆分。`Motor::addAgent` 在同一场景里加入更多角色，比如人群或由游戏操控的生物，它们会和场景、玩家以及彼此发生碰撞。用 `Motor(world)` 可让他们都进入共用的 `bEngine::Physics` 世界，能推箱子、踢罐子，也会被门挡住。 |

`BENGINE_2D`、`BENGINE_AUDIO`、`BENGINE_PHYSICS`、`BENGINE_CHARACTER` 默认关闭。默认 3D 项目沿用 `bEngine::Engine`。若只需 2D，请显式关闭 `BENGINE_3D`。启用物理或角色模块会引入 GLM 和 Jolt。仅靠手柄输入与菜单导航无需启用它。

<details>
<summary><b>代码结构</b></summary>

| 目录 | 主要入口与约定 |
| --- | --- |
| [Core](Engine/Core) | `readFile` 限制文件长度，`writeFileReplacing` 在同目录写完临时文件再替换原文件。每个路径使用一个写入者。错误由调用方处理。`Utf8.hpp` 负责严格解码与按码点截取。 |
| [Platform](Engine/Platform) | `basePath` 与 `prefPath` 提供程序和用户目录。每帧使用 `Window::pollEvent` 逐条分发，或用 `Window::events` 汇总。两者共享同一队列。`Gamepad` 管理单个活动手柄，`MenuStick` 支持连发和回中两种导航方式。`ActionLatch` 让蹲下等动作在按住和切换之间切换。 |
| [UI](Engine/UI) | Navigation 提供命中、焦点循环、滑块步进和计时。MenuInput 统一处理键鼠、手柄和窗口焦点，Drawing2D 提供对齐排版和纸飞机标记。 |
| [Scene](Engine/Scene) 与 [Assets](Engine/Assets) | 前者定义 `Mesh`、`StaticScene` 等数据，后者负责 glTF 解析、变换、解码、LOD 生成和贴图烹饪（[TextureCook](Engine/Assets/TextureCook.hpp)），并提供跑在常驻线程池上的 `parallelFor`。 |
| [Renderer](Engine/Renderer) | `SceneView` 是每帧的数据入口。`perspectiveView` 接收弧度制垂直视场角。`LodSelection` 负责运行时选级，`TemporalHistory` 和 `Daylight` 各自管理帧历史和光照。`Renderer::timings` 用时间戳查询给出最近一帧每个阶段的 GPU 时间，以及 CPU 录制时间、画到的物件数和实际提交的绘制命令数；每个阶段还有提交的三角形数，以及管线统计查询数出的顶点、图元和片元数；`Renderer::memoryUse` 给出已用显存和驱动报告的预算。给 `PointLight` 设置 `spot` 方向和锥角后，它只照亮锥形范围内，所有着色器和全局光照烘焙都遵守这一点。一帧里可以画多个蒙皮角色：材质的 `palette` 指定使用 `SceneView::actorPoses` 中的哪一套骨骼矩阵，最多 `MaxActors` 套，每套 64 个关节。 |
| [RHI/Vulkan](Engine/RHI/Vulkan) | `VulkanRenderer.cpp` 实现 `be::Renderer`，设备、交换链、资源、绘制与读回保留在后端。每张交换链图像单独持有呈现信号量，参见 [Vulkan 同步指南](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)。 |
| [RHI/Presentation](Engine/RHI/Presentation) | `PresentationSession` 协调 Vulkan 原生呈现、Streamline 与 FidelityFX，`Windows` 子目录包含 DXGI 互操作和 D3D12 相关实现。 |
| [Modules](Engine/Modules) | `be::character::Motor`、`OrbitCamera`、`be::inventory::Item`、`Ground` 与 `be::vn::Story`、`Playback` 互相独立。物品只记录 id、数量和内含物品，名称、图标、装备规则和效果由游戏提供。 |
| [Samples](Samples) 与 [Tests](Tests) | Sandbox 管理沙盒快捷键，Tide 展示视觉小说流程。窗口测试和沙盒快捷键测试单独运行。 |
| [Tools](Tools) 与 [Resources](Resources) | `SubsetFont.py` 供项目字体脚本复用。共用标志通过 CMake 变量 `BENGINE_WORDMARK` 取路径，运行文件仍名为 `Wordmark.png`。 |

</details>

### 自定义

- 窗口层只报告关闭、重绘和全屏事件，按键做什么由应用决定。[Sandbox/Controls.cpp](Samples/Sandbox/Controls.cpp) 演示了沙盒如何解释 Esc、W、线框和日照等动作。`FreeCamera::update` 接收 `CameraInput` 和 `Movement`。
- 开放世界按区块流式载入摆放物件：把 `RendererOptions::streamedParts` 设成需要的容量，然后在两帧之间调用 `Renderer::addChunk(parts)` 和 `removeChunk(id)`。区块里的物件使用场景网格的几何和材质，就像一套被反复摆放的模块库。增删从不等待显卡：删掉的物件要等在途的帧都不再读取后才复用它的槽位；只有变动落进近处阴影窗口时才重建缓存；远处阴影图只在物件进出的地方局部修补。再设置 `Mesh::farShadowRadius`，远处阴影图就改为跟着镜头走，不再覆盖场景网格的包围盒：它是固定光照坐标系里这个半宽的一个窗口，按纹素对齐；镜头移出五分之一或太阳走过一小步时，分八帧重建，建好再换上，所以世界可以无限延伸。还没有流式化的：贴图和几何本身、光追场景和光照探针。
- 项目可以用 `BENGINE_SHADER_Model`、`BENGINE_SHADER_Sun` 和 `BENGINE_SHADER_Mirror` 替换场景着色器。每个顶点入口用 `uint id : SV_VulkanInstanceID` 调用 `useDraw(id)`，再通过 `nointerpolation` 的插值量把 `id` 传给片元着色器，片元着色器里同样先调用 `useDraw`。之后 `material`、`part`（绘制记录，含 `originHeight` 和 `placement`）和各个贴图名的用法不变。Model 着色器还要提供深度预通道用的 `depthMain`，它必须丢弃 `fragmentMain` 会丢弃的每一个像素；它预测不了的材质，把 `Material::depthPrepass` 设为 false。带材质的场景要求显卡支持描述符索引（可部分绑定的采样图像数组）。
- `RendererOptions::applicationName` 指定 Vulkan 应用名。自定义后处理设置 `BENGINE_SHADER_Post`，SPIR-V 与 DXIL 使用同一个源文件。材质运动矢量由 `BENGINE_SURFACE_VELOCITY` 同时控制 C++ 和 Slang。浮点 UI 目标由 `BENGINE_FLOAT_UI` 控制。
- 3D 应用可复用[天气、体积云和全局光照接口](Docs/Environment.md)。天气序列、场景边界、灯光和美术参数由应用提供。`Environment/Climate.hpp` 根据 `Calendar` 和当前天气算出季节和气温。
- 构建脚本或共享头变化后重新运行 CMake 配置并重建项目。游戏若把部分代码编成热重载模块，模块和主程序需要一同重建。

## 文档

| 文档 | 内容 |
| --- | --- |
| [运行时](Docs/Runtime.md) | 资源管理、实体与组件、流式世界、物理和存档 |
| [环境渲染](Docs/Environment.md) | 天气循环、体积云、降雨和全局光照 |
| [GPU 性能分析](Docs/GPU.md) | 同帧采样、固定镜头、画质回归与缓存测试 |
| [RTX 集成](Docs/RTX.md) | DLSS、FSR、帧生成、Reflex 和光追反射 |
| [自动 LOD](Docs/AutoLOD.md) | LOD 的生成和选级方式 |
| [世界布局](Docs/World.md) | 区域、地形、河流、道路、城镇和地块，以及它们的网格 |
| [建筑](Docs/Buildings.md) | 建筑的生成方法和检查规则 |
| [视觉小说](Docs/VisualNovel.md) | 构建、接入阅读器和编写剧本 |

## 参与开发与许可

欢迎提交问题和合并请求，请先阅读 [CONTRIBUTING.md](CONTRIBUTING.md)。

bEngine 采用双重许可。

- **开源许可**：[GNU 通用公共许可证第 3 版](LICENSE)（GPL）。你可以按它的条款使用、修改和分享 bEngine。包含 bEngine 并对外分发的程序，也必须以 GPL 发布并公开源代码。
- **商业授权**：不想以 GPL 公开自己程序的源代码，就需要向版权方购买商业授权。请在本仓库提交问题联系。

按 GPL 第 7 条，版权方另外许可你把 bEngine 和 NVIDIA 的 Streamline、DLSS、Reflex 运行库合在一起使用和分发，原文见 [NOTICE](NOTICE)。

分发 bEngine 或用它构建的程序时，请附上 `LICENSE` 和 [NOTICE](NOTICE)。`cmake --install` 会把它们以 `bEngine.txt` 和 `bEngine-NOTICE.txt` 的名字复制到 `Licenses` 目录。第三方组件和示例素材保留各自的许可，见 [THIRD_PARTY.md](THIRD_PARTY.md)。

提交 `ccf5a7c` 及之前的版本曾以 Apache License 2.0 发布，这些版本仍然可以按该许可使用。
