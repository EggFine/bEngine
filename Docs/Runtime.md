# 流式世界、场景实体和资源管理

## 先跑一个城镇

使用 CMake 3.28 以上版本、Ninja、C++23 和包含 Slang 的 Vulkan SDK。在 Windows 上用 MSVC x64 开发者终端。

```sh
cmake --preset release -DBENGINE_WORLD_RUNTIME=ON
cmake --build --preset release --target bEngineWorldSandbox
out/build/release/bin/bEngineWorldSandbox
```

[城镇示例](../Samples/World/main.cpp) 使用种子 20261221，起点在区块 (-83, 21) 上方。首次生成时要计算周边道路。标题栏显示已装入和计划中的地块数、带室内的建筑数及保存状态。

![沿街商铺、骑楼和道路的实际渲染画面](Images/streaming-town.png)

上图由下方命令在 Linux 的 Mesa Vulkan 软件驱动中生成。这个种子在截图模式下加载了 12 个地块和 94 栋建筑，其中 28 栋含室内。截图不代表实体显卡的帧率。

```sh
out/build/release/bin/bEngineWorldSandbox --smoke-test town.png
```

| 操作 | 效果 |
|---|---|
| 按住鼠标左键拖动 | 转动视角 |
| WASD、左 Shift | 移动、加速 |
| Tab | 从相机向下找到可站立面，切换步行和飞行 |
| 空格、左 Ctrl | 飞行时升降，步行时跳跃和蹲下 |
| E | 在视线命中的近处表面放一盏灯 |
| F、L、X | 开关、上锁或解锁、破坏 |
| R、T | 从打开的储物家具取一件物品、放回一件 |
| G、Q | 生成可移动的箱子、抓住或松开 |
| N | 在最近的可用入口放置一名 NPC |
| F3、F6 | 切换性能信息、导出最近 240 帧的 frames.csv 和 [frames-v2.csv](GPU.md) |
| F5、F9 | 保存、重新加载上次保存的城镇和相机位置 |
| Home、Esc | 回到起点、退出 |

存档放在 `be::prefPath("WorldSandbox")` 的 `town.sav` 和 `town/`。退出前按 F5，看到 Saved 后再退出。可以放一盏灯，飞出几百米，回到起点，再保存并重新打开。相同身份的灯应只出现一次。带 `--smoke-test` 时启用 Vulkan 验证，加载起点、放灯、重建起点并检查灯已清除，画三帧后退出，不读写游戏存档。指定 `--smoke-test town.png` 时会等待起点附近最多 12 个地块就绪，输出 1280×720 的截图。

没有图形设备时可跑 `cmake --workflow --preset ci`。仅有控制台且缺少 X11 和 Wayland 开发库的 Linux 机器可分步运行。

```sh
cmake --preset ci -DSDL_UNIX_CONSOLE_BUILD=ON
cmake --build --preset ci
ctest --preset ci -R 'asset_manager|scene_assets|entities|world_runtime|ledger|gameplay|editor|session|logic|server|scale'
```

## 选择模块

作为子项目使用时，在 `add_subdirectory` 之前设置开关。单独使用资产或实体可以关闭 `BENGINE_3D`。

| 链接目标 | 条件和用途 |
|---|---|
| `bEngine::Assets` | 文件、资源包、异步解码和热重载。只需要 Files 和线程 |
| `bEngine::Entities` | `BENGINE_ENTITIES`、`BENGINE_3D` 或 `BENGINE_MIXED`。实体、变换、批量查询和绘制列表 |
| `bEngine::EntityPhysics` | Entities 加 `BENGINE_PHYSICS`。实体和 Jolt 刚体双向同步 |
| `bEngine::EntityAudio` | Entities 加混音器。跟随实体播放空间声音，无需声卡 |
| `bEngine::SceneAssets` | `BENGINE_3D` 或 `BENGINE_WORLD_RUNTIME`。完整 glTF 场景及 PNG/JPEG 导入 |
| `bEngine::WorldRuntime` | `BENGINE_WORLD_RUNTIME`，自动启用实体、角色和物理。支持无窗口运行 |
| `bEngine::WorldRenderer` | 同时开启世界运行时和 3D，将地形和建筑送入现有 Vulkan 渲染器 |

## 资源生命周期

```cpp
#include "Assets/AssetManager.hpp"
#include "Assets/ModelAssets.hpp"
#include "Assets/SceneAssets.hpp"
#include "Assets/AudioAssets.hpp"

be::AssetManager assets({.root = "Overrides", .pack = "Town.bepack", .budget = 256u << 20});
be::assets::registerModels(assets);  // Scene3D 的内嵌 glTF，适合画布
be::assets::registerScenes(assets);  // SceneAssets 的材质场景和纹理
be::assets::registerAudio(assets);   // 链接 bEngine::Mixer
auto model = assets.loadAsync<be::Mesh>("items/lamp.glb");
auto town = assets.loadAsync<be::StaticScene>("town.gltf");
auto chime = assets.loadAsync<be::audio::Clip>("bell.ogg");
if (auto snapshot = town.snapshot()) {
    // 在渲染线程使用 snapshot->mesh。需要时保留这份快照。
}
```

- 每种类型注册一次解码器。`std::string` 内置，能读取任意字节。类型与规范化相对路径共同决定缓存键。名字区分大小写。松散文件优先于包内同名文件。
- `AssetHandle<T>` 可以复制。`snapshot()` 返回不可变共享指针，首次解码成功前为空。`loading()`、`error()` 和 `version()` 可分别查询。快照能跨帧保留，释放管理器后仍可读。
- 游戏可定期调用 `assets.poll()`，按时间戳和大小检查读取过的文件及资源包。编辑器原子替换文件时也适用。相同大小且保留时间戳的覆盖需要更新时间戳。一次解码失败保留上一个有效版本，修复文件后再检测。GPU 上传、音频播放和其他有线程限制的操作留给使用方。
- 每个工作线程解码一份资源。自定义解码器通过 `src.read()` 读取自身，通过 `src.read("../common/palette")` 读取依赖。依赖可以在子目录或同一挂载点内的上级目录。解码器返回 `be::Decoded<T>{value, bytes}`，其中 bytes 是要计入预算的解码结果大小。解码期间完成全部读取，不保留 AssetSource 引用。避免从解码线程等待其他任务。
- `trim(bytes)` 更新预算，按最近使用顺序淘汰没有句柄和快照引用的记录。请求、完成和轮询时也会检查预算。正在使用的资源可令缓存暂时超出预算。`stats()` 可查看占用、引用和正在加载的数量。历史快照与解码临时分配由持有方负责。
- `wait()` 等待现有任务完成，用于加载界面、工具和测试。管理器析构时会等待工作线程。

### 离线预处理

```sh
cmake --build --preset ci --target bEnginePack
out/build/ci/bin/bEnginePack Content Town.bepack --pcm --texture-cache TownTextures
```

包用相对路径排序，保存独立条目，可按需读取。可选的 `--pcm` 会将目录里的 WAV 和 Ogg Vorbis 解码成 16 位 PCM WAV，保留逻辑路径。适合短音效，大段音乐建议保留流式文件。自定义工具可调用 `assets::packDirectory`，传入逐文件处理函数。工具会检查重复名称、拒绝越过根目录的路径，再用临时文件替换目标包。

编译了 `bEngine::SceneAssets` 时可以使用 `--texture-cache`。打包器会遍历静态 glTF 和 GLB，按材质用途生成带 mip 链的 BC5 和 BC7 纹理。相同内容和用途的纹理只烘焙一次。将缓存目录放在输入目录外，随包一起分发。运行时在加载场景之前调用 `be::setTextureCache("TownTextures")`，需要包含 `Assets/TextureCook.hpp`。原始资源仍在包中，可在缓存缺失时重新生成。独立 PNG、JPEG 仍由 Texture 加载器解码为 RGBA8。

## 场景和组件

```cpp
#include "Scene/Entities.hpp"
be::scene::Registry scene;
auto item = scene.create(342, {{2, 0, 4}});
auto child = scene.create(0, {{0, 1, 0}}, item);
scene.emplace<be::scene::MeshRenderer>(item).mesh = model;
scene.emplace<be::scene::Light>(child);
scene.each<be::scene::Light>([](auto, auto& lamp) { lamp.intensity = 3; });
be::scene::DrawList frame;
scene.gather(frame);
```

运行中的 Entity 带代数，旧句柄无法访问复用槽位。非零 PersistentId 在场景内唯一，读档后用 `find(id)` 重新查找。零用于临时对象。变换是局部的，用 `local`、`set`、`worldMatrix` 读写。`attach` 保持局部变换并检查循环，`destroy` 先销毁子树再销毁根。普通 C++ 类型可作为组件。查询时新增的实体在下次查询中可见，删除组件后不要继续使用它的引用。

`gather` 的 models 可交给 Layer3D，lights 可交给 SceneView。渲染结束前要保留 DrawList。动画组件在 `animate(dt)` 中采样局部变换。空间声音用 `SoundStage::update`，在物理和动画之后调用。混音器的生命周期要覆盖 SoundStage。

`scene::bindBody` 用实体的平移和旋转放置刚体，碰撞形状由 Body::shape 给出，尺寸与显示缩放分开。刚体必须在根节点。固定和驱动刚体跟随实体，自由刚体向实体回写插值后的姿态。移除组件或销毁实体会回收刚体。单独使用时每帧调用一次 `scene::simulate`，WorldRuntime 已包含这一步。

## 世界运行时

可选的[隔墙破坏](Destruction.md)由 `WorldOptions::partitionsPerTile` 控制，默认值为 0。开启后，在有室内细节和碰撞的区块中，通过 `runtime.walls()` 枚举稳定键，`runtime.wall(key)` 获取当前实例。保留键即可，更新世界后要重新获取指针。远景仍用建筑外形，碎块随原墙所在区块卸载。

```cpp
#include "Runtime/WorldRuntime.hpp"
be::WorldOptions options;
options.seed = 20261221;
be::ledger::Table table;
table.origin = be::worldOrigin(options.seed);
table.folder = "town";
be::ledger::Ledger book(directory, table, {head});
be::WorldRuntime runtime(options, nullptr, &book);
runtime.update(playerPosition, dt);
if (runtime.ready(be::worldChunk(playerPosition))) {
    // 只在创建游戏物体时执行一次。初始位置是绝对坐标。
    auto id = runtime.spawn(107, playerPosition, {"crate", "closed", {.3f,.3f,.3f}});
    runtime.scene().get<be::WorldObject>(id)->data = "open";
}
```

1. 输入绝对米坐标，X 向东，Y 向上，Z 向南。世界布局的 Z 向北，`worldChunk` 负责转换。相机和刚体使用 `local` 坐标。浮动原点改变后，用 `absolute` 转回世界坐标，给 SceneView 标记 cameraCut。
2. `planWorld` 按相机位置和移动方向预测目标。64、256、1024 米的地块在对齐边界细分。最近的一层有房屋，模拟半径内有碰撞，更近处生成室内。默认让带铰链的门扇敞开。示例启用 `interactive`，外门初始关闭，室内门初始打开。详细说明见[交互与开发工具](Gameplay.md)。暂时没有内部生成器的地块使用简化体块。
3. 每个运行时有一个生成线程，复用生成器和网格缓存。工作线程生成网格、建筑和静态碰撞。相机改变方向后重新排序，已过期的任务在生成阶段之间取消。正在执行的单次网格构建或碰撞烘焙会先返回，结果不会发布。
4. 在两帧之间调用 `update`。上传分页，全部完成且存档区域可读后才发布地块。已有同一地块时保留它直到替换完成。切换不同尺寸的地块时，远景可能等新网格完成才出现。焦点区块没有碰撞前暂停物理步进。需要角色时先用 `motor().reset` 放在地面，再向 `update` 传入 Drive 指针。
5. `maxTiles` 限制计划中的地块数。`uploadBytes`、`commitsPerFrame` 限制每帧几何数据量和发布数量。`commitMilliseconds` 是上传批次之间检查的主线程软限时。单次驱动调用、碰撞装入和对象恢复可能超时。`gpuBytes` 估算常驻顶点、索引和绘制记录，另检查设备报告的可用空间。驱动分配、替换时短暂共存的旧页以及纹理有独立开销。如果优先级提高或其他地块缩小，因几何预算被淘汰的地块有空间时会重新排队。其他错误可通过 `stats()` 中的 rejected 和 lastError 查看，处理后可调用 `retry()`。
6. 渲染时在 Renderer 之后构造 WorldRenderer，作为第二个参数传给 WorldRuntime。初始化 Renderer 时用带材质的基础场景并设置正的 streamedParts。用 WorldOptions::materials 指向该场景的材质。所有页退场前保留 Renderer 和原场景。第三个参数是可选的 Ledger，省略时只在内存中保留改动。
7. `spawn` 创建的根实体由运行时管理。生成全局唯一的非零 ID，保存下一个可用 ID。卸载时存储绝对位置、旋转、缩放、盒形刚体信息、速度、角速度、休眠状态、碰撞检测模式和 WorldObject 的 prefab、data。物体越界时把记录移到新区域。用 `erase` 同时移除实体和记录。自定义组件、子树、关节和形状要由游戏将状态写入 data，并在 instantiate 中重建。直接加入 Registry 的其他实体由游戏管理。
   `WorldObject::collision` 决定根刚体的[碰撞检测方式](Physics.md#高速移动与连续碰撞)。`instantiate` 创建自定义碰撞体时也会应用这个设置。卸载和保存时以实际刚体当前的设置为准。默认模式继续使用第 1 版对象记录，显式选择离散或连续模式的物体使用第 2 版记录。新版本可以加载旧存档，旧版本无法读取第 2 版对象记录。
8. `runtime.save(head, compose)` 将活动对象和已经卸载的对象一起提交。等待 Ledger 的 Saved 通知再报告完成。加载时解析存档头的 Table，校验种子和两个生成器版本，传给新的 Ledger。运行时保留对象记录类型 `0x42454f31` 和墙体记录类型 `0x42455731`。存档槽共享和损坏恢复参见 [世界账本](Ledger.md)。
