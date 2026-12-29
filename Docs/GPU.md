# Vulkan 性能分析与画质回归

`bEngineSandbox` 提供庭院、受控水面和自定义 glTF 场景。`bEngineWorldSandbox` 使用常规城镇配置，视距 220 米，开启体积云、室内、物理和流送。城镇基准不读取玩家存档，不写入游戏进度。用同一台机器、同一驱动的 Release 构建做成对测量。Python 3.10+ 可汇总 CSV，图像对照还需要 Pillow。

## 从一张可复核的图开始

在构建输出目录运行示例。Windows 下可加 `.exe`。输出目录应存在，文件名应独立。

```sh
./bEngineSandbox --gpu-benchmark night.csv --gpu-size 1280 720 --gpu-msaa 4 --gpu-warmup 1 --gpu-frames 2 --hour 22 --no-hud --gpu-detail --gpu-validate --gpu-capture night.png
./bEngineSandbox --gpu-benchmark water.csv --water-fixture --gpu-reflections --gpu-msaa 1 --gpu-bounds --gpu-size 640 360 --gpu-warmup 1 --gpu-frames 2 --no-hud --gpu-validate --gpu-capture water.png
./bEngineWorldSandbox --gpu-benchmark town.csv --gpu-route stream --gpu-discrete --gpu-power ac --gpu-warmup 120 --gpu-frames 12000
```

从仓库根目录运行工具。以下示例假定原版和候选版均包含同一基准驱动，分别放在 `old/bin` 和 `new/bin` 下。若目标版本没有基准功能，先移植采集器并核对已有截图。请勿把两次运行同一版本的差异当作优化收益。

```sh
python Tools/GpuRegression.py summary night.csv
python Tools/GpuRegression.py image before.png after.png
python Tools/GpuRegression.py overhead basic.csv detailed.csv
python Tools/GpuRegression.py compare --capture-frame 1 --capture-frame 61 old/bin/bEngineSandbox new/bin/bEngineSandbox results/night --gpu-discrete --gpu-power ac --hour 22 --no-hud
python Tools/GpuRegression.py compare --metric stream old/bin/bEngineWorldSandbox new/bin/bEngineWorldSandbox results/stream --gpu-route stream --gpu-discrete --gpu-power ac
python Tests/GpuCache.py new/bin/bEngineSandbox results/cache
```

- 基准默认预热 120 帧，采样 1,200 帧，关闭垂直同步。输出是 1920 × 1080。帧号从 0 开始，`--capture-frame 61` 检查第 61 次提交。每次只在最后一帧抓图。随后继续提交以回收在途查询，尾帧不进入报告。
- `--gpu-route static|turn|cut|weather` 选择静止、转动、每 60 帧切镜头或降雨、积水和干燥循环。这些路线以每步 1/60 秒推进。城镇另外支持 `stream`，沿 X 轴行进 144 米再返回。默认每 1,200 帧一圈。`--gpu-period` 可以缩短路径测试周期，正式比较仍要求默认周期。
- `--gpu-msaa 1|2|4` 给出采样上限。用 `--gpu-cpu-draws`、`--gpu-no-hiz` 分开对照命令生成与深度剔除。庭院中 `--gpu-bounds` 仅在内存里给有包围球的静态网格设置远距离上限，配合单采样测试 Hi-Z。核对 CSV 的 `driven`、`msaa` 与 `hiz` 实际值。
- `--gpu-lights 0|1|8` 限制实际提交的灯数。庭院用 `--hour 22` 获得八盏灯，白天可能没有灯。`--rt` 和 `--gpu-reflections` 分别控制沙盒光追阴影和反射。在干燥庭院与 `--water-fixture` 中分别检查全关、只开阴影、只开反射、全部开启。水面样例左半侧为非反射对照。内置材质只有 `waterSurface` 接收反射，使用静态不透明几何的最近命中与低成本漫反射近似。查询未命中沿用环境光。裁剪表面、动态投影和项目自己的水面着色器需单独核对。
- `--gpu-detail` 增加时间戳。`--gpu-validate` 启用验证层。手工检查同步时同时设置环境变量 `VK_LAYER_VALIDATE_SYNC=1`。建议先开详细采样定位问题，再对相同负载关闭它复测。用 `overhead` 对照无截图的两组预热后数据，查看 GPU、CPU 录制和帧间隔的中位数差值。性能比较将图像检查和计时分为独立进程。
- `--gpu-discrete` 要求选中的设备是独显，`--gpu-power` 记录实测供电模式。标记本身不会切换电源或显卡。沙盒用 `--gpu` 选择适配器。按平台能力检查 `--gpu-hdr`、`--gpu-vsync`、`--gpu-reflex`、`--gpu-fsr quality`、`--gpu-fsr-fg`。沙盒还支持 `--dlss quality`、`--fg 2`。按实际输出、内部尺寸和 SDK 分组，记录不支持的组合。详见 [RTX 集成](RTX.md)。
- `--gpu-cache DIR` 指定可写的本地缓存。默认使用 `prefPath("Vulkan")`。`--gpu-no-cache` 禁用持久化。冷启动使用空目录，热启动复用该目录。驱动自带的内部缓存另行记录。管线缓存按设备、驱动版本、UUID 和格式校验，最大 32 MiB。云噪声资产有独立版本、长度和校验值。更新生成算法需提升文件版本。两种缓存读写失败均可继续渲染。只使用自己可信的缓存目录。

## 门口、碎片和水面

在构建输出目录运行以下正确性检查。使用同一画质比较不同版本，避免将独立的小场景与完整的城镇穿行合并统计。

```sh
./bEngineWorldSandbox --gpu-benchmark entry.csv --gpu-route entry --gpu-size 640 360 --gpu-warmup 1 --gpu-frames 40 --gpu-detail --gpu-validate --gpu-capture entry.png
./bEngineWorldSandbox --gpu-benchmark wall.csv --gpu-route knockdown --gpu-size 640 360 --gpu-warmup 1 --gpu-frames 62 --gpu-detail --gpu-validate --gpu-capture wall.png
./bEngineSandbox --gpu-benchmark rain.csv --water-fixture --gpu-route weather --gpu-size 640 360 --gpu-msaa 1 --gpu-bounds --gpu-warmup 1 --gpu-frames 3 --gpu-detail --gpu-validate --gpu-capture rain.png --no-hud
```

- `entry` 复用自动化玩家测试的单地块建筑。实际角色先用 30 Hz 步长走过门槛，验证开门、碰撞和关门，再从开门时刻开始往返重放视角。每次门状态改变都等碰撞和显示完成切换。低太阳角和降雨用来检查室内遮挡与云历史。此路径有意包含同步等待。
- `knockdown` 先运行并核验破墙和布娃娃的 480 步物理用例。Vulkan 每帧接收原有模型的实际刚体变换，从击倒时刻起按 60 Hz 循环，使用动态阴影。几何生成与上传计入帧间隔。两条路径都在采样之前产生轨迹，不能用来测实时物理速度。
- `weather` 请求两个不同高度的平面。对于没有项目镜像着色器的构建，可在单独的 CMake 构建目录设置 `-DBENGINE_SHADER_Mirror=/绝对路径/bEngine/Tests/Planar.slang` 和 `-DBENGINE_GPU_TESTS=ON`。运行 `engine.submission.vulkan` 检查双层捕获、关闭捕获、空图复用及第二层初始化。核对降雨样例中的 `mirror_layers` 为 2。测试着色器只写镜像图集，内置水面的光追查询独立验证。项目水面对图集的采样效果仍需用实际着色器核对。

## 一行对应一次提交

`Renderer::lastSubmission()` 返回刚提交的 `FrameKey`，`Renderer::timings()` 返回本次回收到的已完成帧。两者可能都为空，也可能分别属于不同帧。每次调用 `draw` 后都要读取两者，包括返回 `false` 的重试。只按 `submission` 和 `generation` 共同匹配。重建前的查询可以稍后返回，计数缓冲已替换时 `countsValid` 为假。按 `timed`、`workValid` 和 `measured` 判断时间、流水线统计和各细项是否可用。

世界示例按 F6 同时保存原表头的 `frames.csv` 与有完成状态、代次和主机分段的 `frames-v2.csv`。没有完成的样本保留空值。独立基准 CSV 使用自己的版本 1。

| 字段 | 含义 |
| --- | --- |
| `frame_ms`、`host_ms` | 相邻帧返回间隔与本轮 CPU 耗时。首行单列启动到首帧时间 |
| `wait_ms`、`acquire_ms`、`record_ms`、`submit_ms`、`present_ms` | 栅栏、交换链取图、录制、提交、呈现。外部呈现把提交和呈现合在一起 |
| `input_to_submit_ms`、`sdk_rendered`、`sdk_presented` | CPU 输入标记到提交开始，以及 SDK 报告的累计帧数。端到端显示延迟需用外部设备测量 |
| `gpu_ms`、九个主通道 | 从上传前到后处理结束的基础帧。截图文件写入、最终显示和外部插帧不在其中 |
| `detail_*_ms` | 上传、命令生成、分类、排序、展开、阴影级联、两段深度、金字塔、云、材质、雨和显示链路。命令总时长包含分类等子项，避免重复相加 |
| `scene_triangles`、`lod_triangles`、`scene_fragments` | 遮挡剔除前的主通道提交量、选定 LOD 三角形和片元着色器调用次数。降雨等额外绘制会增加主通道总数 |
| `shadow_updates`、`mirror_layers` | 阴影原因位对应太阳改变 1、静态场景变化 2、切镜头 4、完整更新 8、分片 16、动态投影 32、聚光灯 64、首次更新 128。镜像记录实际更新层数 |
| `heap_bytes`、`budget_bytes`、`world_bytes` | VMA 报告的设备本地堆使用量、驱动预算、世界流送自身的资源统计。F6 中的 `gpu_bytes` 对应第三项 |
| `growth_bytes`、`sparse_bytes`、`deferred_bytes` | 设备表扩容复制、新增稀疏绑定和等待回收的旧表容量 |
| `desired`、`queued`、`tile_ready_ms`、`focus_ready` | 目标地块数、待处理数量、本轮提交地块中最长的派发到就绪时间、相机所在地块是否已就绪 |
| `*_init_ms`、`cache_in` | 图形和计算管线创建、BLAS/TLAS 构建、初始材质与贴图准备的主机时间，以及驱动接受的管线缓存字节数。只在首行汇总各项累计时间 |

## 判定规则

`compare` 先用验证层执行指定的帧截图，逐像素比较 RGBA，再交替执行两版程序。默认五轮。工具会拒绝帧号缺口、代次切换、配置不一致以及丢失的时间戳。若场景包含时间累积，增加切镜头前后的连续帧检查。固定负载还会核对原始几何、LOD 和雨粒子计数。城镇流送是异步的，单独用 `--metric stream` 核验到达时的地块状态，图像或负载不同的轮次应检查地块完成情况和碰撞一致性。用同一路径的程序做重复测量时，工具会报告基线波动，收益判定保持 `unmeasured`。

主指标采用 GPU P95，城镇流送采用帧间隔 P99，后者要求每轮至少十圈。每轮计算相对收益，取中位数。至少 80% 的轮次更快，中位收益至少 5% 且超过基线极差占中位数的比例才通过。回退超过 3% 且超过同一波动范围时记为回退。软件设备、非 Release、缺少供电信息、验证层、额外时间戳、垂直同步、插帧、地块欠载或样本不足均不能给出通过结论。查看每组 CSV 的 P50、P95、P99、超过 33.3 毫秒的帧数和内存峰值。
