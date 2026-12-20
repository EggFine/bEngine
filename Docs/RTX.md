# bEngine P3 图形功能与实测范围

## 建议的运行方式

Windows x64 的沙盒和游戏均默认包含 Streamline。沙盒可运行 `.\out\bEngine-P3\bEngineSandbox.exe --rt --dlss quality` 开启光追阴影和 DLSS 质量模式。游戏通过「设置 → 图形」切换 DLSS、FSR、NVIDIA Reflex 和光追阴影。沙盒可追加 `--fg 2` 验证帧生成。

## RTX 4070 Laptop 上的结果

测试环境为 Windows 11、RTX 4070 Laptop 8 GiB、驱动 621.14、Vulkan 1.3 和 [Streamline 2.14.16](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16)。表中的分辨率是输出为 1280 × 720 时 SDK 给出的建议值，分辨率改变时会重新查询。

| 功能 | 本机验证结果 |
| --- | --- |
| 光追阴影 | 已用硬件光线查询追踪 230,433 个不透明三角形，带透明裁剪的植被单独走光栅路径 |
| DLSS 质量 | 853 × 480 → 1280 × 720 |
| DLSS 平衡 | 742 × 418 → 1280 × 720 |
| DLSS 性能 | 640 × 360 → 1280 × 720 |
| DLAA | 1280 × 720 原生分辨率评估 |
| DLSS 帧生成 | DXGI 路径前台实测 300 个基础帧，SDK 呈现 600 帧。默认关闭 |
| 多帧生成 | 按 SDK 返回的倍率上限拦截超限请求。本机最大 2×，未实测 3× 到 6× |
| 动态多帧生成 | SDK 在本机返回不支持。此 Vulkan 构建未开放动态倍率 |
| 光线重建 | 已查询适配器支持，未执行 RR 推理 |
| DLSS 5 神经渲染 | 此 SDK 的头文件有功能标识，发布包未包含对应插件，未启用 |

## Windows 帧生成与验证

以下以基于 bEngine 的游戏 Project Ember 为例，该游戏不随本仓库提供。Project Ember 只在玩家操作角色且无弹窗、转场时允许帧生成。进入菜单、地图和读档等界面会暂停插帧。恢复时清空时间历史并保留超分、Reflex 和倍率偏好。DLSS-G 接收无界面颜色与界面透明度并启用界面重合成。FSR 让交换链在插帧后合成独立的预乘透明界面。程序截图保存的是合成后的基础帧。

## 水面反射

Project Ember 的两个镜像层各为 1536 × 864。在支持线性缩小的设备上，每层生成五级纹理。颜色按表面覆盖率预乘，深度单独采样。雨滴和积水的过滤范围由每个像素对应的地面宽度决定，斜视路面时沿较长的方向增加采样。反射占比高的区域使用虚像距离修正运动矢量。

游戏相机与镜像相机采用反向 Z，近裁面写入 1，远裁面写入 0。调用 `perspectiveView` 时，最后一个参数须与 `RendererOptions::reverseDepth` 保持一致。DLSS 和 FSR 使用相同的深度方向，方向光投影依然使用普通深度。未选择反向 Z 的引擎应用保持原来的行为。

街面积水与河面按世界高度分开捕获镜像，材质按视角、路面湿度、风浪和雨滴法线采样。RTX 光追反射与光追阴影可以独立切换，共享同一套静态几何加速结构。启用反射时，Vulkan RayQuery 查找最近的不透明交点，再按交点位置和深度匹配镜像颜色。镜像范围外的实例使用简化材质色，动画植被和透明裁剪物仍通过光栅捕获。当前实现只处理水面与湿地的单次反射。

在 `--qa out/reflections --water-test --validate` 下，程序依次对同一机位的平面倒影和硬件光追进行截图，检查开关、HDR 与阴影组合，并保存设置页。该检查不改动用户配置与正式存档。

## 帧生成测试记录

运行 `bEngineSandbox.exe --rt --dlss quality --fg 2` 后，保持测试窗口在前台。后台或失去焦点时 SDK 可能停止插帧。HUD 的 BASE FPS 统计引擎渲染吞吐，日志中的 SDK presented 统计 Streamline 报告的呈现次数，不代表显示器实测刷新率或端到端延迟。

旧的 Vulkan 插帧队列已停用。此前前台验证中累计渲染 901 帧，SDK 报告呈现 1,798 帧。稳定区间内渲染计数从 240 增至 480，呈现计数从 476 增至 956。该次运行同时记录了 **33 条 Vulkan 验证错误**，涉及插帧输出镜像布局、NGX 内部复制和清除、呈现信号量与等待顺序。记录见本机 `out/p3-focus2.log`。这条路径不在稳定功能的通过名单里。相关公开报告包括 [Streamline #112](https://github.com/NVIDIA-RTX/Streamline/issues/112) 和 [#84](https://github.com/NVIDIA-RTX/Streamline/issues/84)。

当前实现用显卡 LUID 匹配 Vulkan 与 Direct3D 12 设备。颜色、深度、运动矢量和预乘透明界面通过共享显存与两个时间线信号量传递。最终的色调映射和 UI 合成使用同一套 Slang 源码，分别编译为 SPIR-V 和 DXIL。两种帧生成不同时运行。切换期间会等上一组缓冲完成消费，关闭插帧后可在当前进程保留 DXGI 会话，避免反复卸载 SDK。

Project Ember 在 RTX 4070 Laptop GPU 上实测 HDR10、DLSS 质量、2× 帧生成和 Reflex 增强。前台连续 300 个基础帧内 SDK 共报告 600 帧，Vulkan 同步校验为 0 错误、0 警告。FSR 的测试单独统计 AMD 生成回调成功返回的补帧数量，不把它记作硬件刷新率。集成使用 [AMD FSR SDK 2.4.0](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v2.4.0)。

## 渲染顺序与扩展边界

1. `RayScene.cpp` 为静态不透明几何创建 BLAS 和 TLAS。动态太阳和月亮改变方向时重新生成必要的阴影贴图。局部点光源采用距离衰减，暂不投影。反射来自全景环境图。
2. `Renderer/TemporalHistory.cpp` 保存最近成功呈现的无抖动矩阵、时间与表面控制参数。运动矢量为 RG16F，从当前像素指向前一帧，单位为内部渲染像素，排除投影抖动。分辨率切换、复位及线框切换会重置历史。Project Ember 在超分和 DLAA 下同时写入相机与植被运动。静态场景仍可由深度重建相机运动。
3. `Compositor.cpp` 在色调映射之前调用 [DLSS 超分](https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.16/docs/ProgrammingGuideDLSS.md)。超分和 DLAA 使用单采样与 Halton 抖动，原生路径保留 MSAA。原生 HDR 模式在 FP16 中以绝对亮度合成界面，最后转换为 HDR10 PQ 或 [Windows scRGB](https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range)。帧生成显示路径支持 8 位 SDR 和 10 位 HDR10。
4. 显示分辨率的无界面场景与预乘透明 UI 使用独立图像。[DLSS-G](https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.16/docs/ProgrammingGuideDLSS_G.md) 在呈现前接收深度、运动矢量、无界面颜色和单独的 R8 界面 Alpha，并按 `numFramesToGenerateMax` 检查每帧可生成的额外帧数。
5. [DLSS 5 的 3D 引导神经渲染](https://developer.nvidia.com/blog/whats-new-for-game-developers-dlss-5-with-3d-guided-neural-rendering-nvidia-ace-updates-and-new-rtx-kit-capabilities) 单独处理。已有场景数据和时间序列输入可供后续集成，当前版本没有可执行的 NR 路径。光线重建还需要按实际光追通道提供法线、粗糙度、反照率和命中信息。

## 构建与复查

在 Windows x64 使用 `cmake --workflow --preset release`。构建时校验 SDK 的 SHA-256，运行时按绝对路径校验并加载签名模块。未请求 NVIDIA 功能时不初始化 Streamline。库文件、许可和第三方声明随本地构建放置。

```powershell
.\bEngineSandbox.exe --rtx-info --validate
.\bEngineSandbox.exe --rt --dlss quality --gpu-test
.\bEngineSandbox.exe --rt --hour 17.75 --validate --smoke-test sunset.png
.\bEngineSandbox.exe --dlss performance --validate --smoke-test performance.png
```

`--rtx-info` 的能力结果写入 `%APPDATA%\bEngine\Sandbox\Logs\bEngine.log`。设备支持、启用配置、实际执行和验证结果分别记录。常规自动测试不包含需要前台焦点的插帧测试。SDK 的独立插件日志与 Vulkan 验证层分别统计。
