# 可破坏隔墙

运行 `bEngineDestruction` 即可观察 [Jolt 物理世界](Physics.md) 中的断裂、成组坍塌、击倒和起身。窗口、PNG 和 [MCP 墙体工具](AI.md#墙体破坏与回放) 共用 [WallTrial](../Engine/Runtime/WallTrial.cpp) 和同一套三维模型。场景在固定的 60 Hz 下模拟，播放速度不改变结果。渲染由 CPU 完成，无需 Vulkan。

## 试玩

```sh
cmake --preset ci
cmake --build --preset ci --target bEngineDestruction bEngineWallTrialTests bEngineFractureTests bEngineWorldRuntimeTests bEngineMCP
out/build/ci/bin/bEngineDestruction
```

按数字键选择场景。空格暂停或继续，方向键逐步查看，拖动进度条定位，S 切换四分之一速，R 重置，Esc 退出。青色块仍有地面锚点，蓝色块仍有支撑，橙色块已经脱离。

| 按键 | 用例 | 检查内容 |
| --- | --- | --- |
| 1 | `impact` | 第 1 步的轻击没有断裂。1.6 kg、121 m/s 的连续碰撞弹体在第 2 步打出 20 号块。碎块移开后射线通过缺口，相邻 21 号块仍有碰撞 |
| 2 | `supports` | 第 12 步移除底部中间六块，第 58 步移除左支撑。第 108 步移除右支撑，余下 40 块作为一个刚体下落 |
| 3 | `knockdown` | 碎块撞倒站立角色。测试装置在角色落稳后降下横梁，净空约 1.22 米，角色无法起身。装置抬起横梁并推开脚边的碎块，再请求恢复 |
| 4 | 自由试打 | 点击墙块中心施加 160 N·s，右键轻击 55 N·s。退回较早的步号再击打会替换之后的输入。最多 600 步，128 次输入 |

无窗口环境下，运行下列命令可检查事件，导出某一步的 PNG 或整段序列。Windows 给程序名加 `.exe`。

```sh
out/build/ci/bin/bEngineDestruction determinism
out/build/ci/bin/bEngineDestruction supports 124 collapse.png
out/build/ci/bin/bEngineDestruction knockdown all frames
ctest --preset ci -R 'fracture|wall_trial|sample.destruction|world_runtime|engine.mcp'
```

`determinism` 以单线程、每次更新一步为基线，另跑两个工作线程、每次四步，以及两者组合。逐事件检查步号、断边和分组，在相同步号比较姿势、速度、落地与休眠等状态。只在相同构建中检查重复性。

## 在物理世界中创建一面墙

```cpp
#include "Modules/Physics/Fracture.hpp"

using namespace be::physics;
World world;
world.add({.shape=Shape::box({12,.5f,12}), .motion=Motion::Fixed, .position={0,-.5f,0}});
WallSpec spec;
spec.key = {176, 0, 3};
BreakableWall wall(world,spec);
wall.hit(1,wall.centre(20),{0,0,160});
world.update(1./60);
auto snapshot = wall.save();
```

- `WallSpec::base` 是底边中心的姿势，局部 X 沿墙面，Y 向上，Z 沿厚度。默认宽 4 米、高 3 米、厚 0.15 米、密度 900 kg/m³，按 8 × 6 预切。块号从左下角开始沿行递增。默认网格共 84 条连接，最后两条通向地面。每行至少两块，总数最多 1024。尺寸和材料由应用配置。
- `hit` 接收世界坐标和冲量向量，在下一物理步结算。每面墙使用单调递增的正序号，重复序号或未命中返回 false。真实新接触自动结算，勿将 `World::contacts()` 再传给 `hit`。引擎按固定步收集每对刚体的最重接触，原有帧级接口保持不变。
- 命中对单块的载荷为 `|J| / (1 + 4d²)`，d 为墙面内按各轴块宽、高归一化的距离。取连接两端较大的值，达到阈值时断开。默认相邻连接阈值 100 N·s，地面锚点阈值 35 N·s。用 `strength(index, value)` 调整。按编号处理断边，多个轻击不累积疲劳。
- 完整墙面只有一个固定盒体。固定部分保留完整接缝。脱落块的可见尺寸和碰撞盒都用 `debrisSize()`，左右和上下各去掉至多 10 毫米的灰缝，各边不超过对应块尺寸的 2.5%。厚度、初始块中心与质量保持不变，避免斜向冲量使四周紧贴的碎块卡在原处。失去支撑后，同一连通分量的块共享一个 `Role::Solid` 刚体。各组质量按实际块数计算，冲量只传给受击块所在的新脱落组一次。脱落组能击倒启用了 `Ragdoll::fallOnImpact` 的角色。预切块脱离后不会继续细分，同一墙的碎块不会递归打碎原墙。
- `events()` 返回最近一次 `World::update` 内所有固定步的事件。步号从 1 开始。读取 `broken`、`detached`、`supported`、`anchors`、`merged` 和 `error`。容量紧张时，优先合并本步新脱离的两个小组，每组至多 4 块。若仍无法分配，保留此前的连接和碰撞，报告错误。另检查 `World::stats().full` 判断求解器是否漏掉接触。
- `pieces()` 返回插值后的绘制姿势，`pieces(false)` 返回当前物理姿势。墙体拥有固定和碎块刚体，拆分会替换固定刚体。不要自行删除它们或长期保留其运行时 `Id`。先销毁墙体，最后销毁物理世界。以原规格和快照构造 `BreakableWall` 可重新创建墙体。

## 在流式世界中使用

设置 `WorldOptions::partitionsPerTile = 2` 可让每个带室内细节和碰撞的区块选择至多两段隔墙。默认值 0 保持原来的建筑。生成器只选择长度至少一米、无门窗的普通室内 `Partition`。尺寸从毫米转换到米，并将选中构件从静态绘制与碰撞批次中一起移除。自定义生成器可直接填写区块局部坐标的 `WorldTile::walls`，不要重复生成静态几何。

通过 `WorldRuntime::walls()` 取稳定键，再用 `wall(key)` 查询当前墙体。键由建筑 ID、楼层和墙段 source 组成，跨区后重新查询。自定义建筑需使用唯一 ID，楼层与墙段编号范围为 0 到 65535。自定义命中点使用与物理世界相同的坐标系，绝对世界坐标先经 `WorldRuntime::local` 转换。

初始墙面和区块分页准备完毕后共同发布。每面墙占一个绘制页，更新受 `uploadBytes` 限制。预算只够一部分时，多面活动墙轮流上传，显示可能滞后于碰撞。显存不足时检查 `stats().lastError`。初次发布失败可清理空间后调用 `retry()`。

存档由原墙所属区块管理，记录类型 `0x42455731`，版本 1。记录网格和尺寸、序号、待处理命中、断边和强度改动、每组块号，以及相对墙体的姿势、线速度、角速度与休眠标志。恢复时校验分组完整性并重新分配刚体。无账本时仅在同一运行时的内存中保存。使用账本时调用 [WorldRuntime::save](Runtime.md#世界运行时)，等待写入成功。碎块随原墙卸载，卸载期间暂停模拟。门窗、外墙、导航图、整栋建筑受力和任意网格切割不在本版范围内。

## 性能

`bEngineFractureTests --bench` 在单线程世界中同时打掉每面墙的四个块。每轮从完整墙开始，预热 1 轮，再测 5 轮，每轮 60 步，每步 1/60 秒。下表含断裂和物理更新，排除渲染、读档和构造场景的时间。使用 Linux x86-64、Intel Xeon Platinum 8573C、GCC 14 和 `-O1 -DNDEBUG`。时间仅作参考，不作为回归通过条件。

| 墙数 | 活跃刚体峰值 | 单步中位数 | 单步 P95 |
| --- | --- | --- | --- |
| 1 | 4 | 0.00562 ms | 0.02389 ms |
| 10 | 40 | 0.02405 ms | 0.13715 ms |
