# 用 AI 编辑和测试 bEngine 项目

`bEngineMCP` 是一个本地 C++23 程序。客户端负责模型和对话，服务直接调用引擎的预制体、Jolt 物理、数值脚本、城镇导航和 NPC 行为。每个客户端启动一个进程，使用标准输入输出传递逐行 JSON-RPC 2.0 消息。无需显卡、模型密钥、网络端口或 Python 运行环境。

## 从只读示例开始

在仓库根目录执行。需要 CMake 3.28 以上、Ninja 和 C++23 编译器。Windows 请使用 MSVC x64 开发环境，并给可执行文件加上 `.exe` 后缀。启用测试时还需要 Python 3.9 以上。

```sh
cmake --preset ci
cmake --build --preset ci --target bEngineMCP bEngineEditor bEnginePlayerTests
ctest --preset ci -R "^(engine.mcp|engine.player.*|editor.smoke)$" --output-on-failure
out/build/ci/bin/bEngineMCP --project Samples/World/Assets --read-only --print-config codex
```

最后一行会打印带绝对路径的 TOML。把输出合并到当前项目的 `.codex/config.toml`，保留已有配置。在信任该项目的 Codex 会话中检查 `/mcp`。也可以用 `--print-config json` 生成带 `mcpServers.bengine` 的 JSON，合并到支持标准输入输出的客户端。两个命令都只打印配置。客户端启动服务时使用生成的 command 和 args，无需手动常驻进程。

使用安装包时，在解压目录运行 `./bEngineMCP --project Assets --read-only --print-config codex`。其他顶层构建可以加 `-DBENGINE_MCP=ON`，它会开启世界运行时。只需要服务时可用 `-DBENGINE_3D=OFF -DBUILD_TESTING=OFF`。普通游戏子项目无需链接 JSON 或启动服务。

先试这条请求。

> 用 bengine-scene 查看 Lantern.beprefab，给我预览图，说明它有几个碰撞体。然后用 bengine-playtest 加载 Town.be，破坏入口门，观察一秒内守卫的状态变化。不要改文件。

要练习写入，可以先将 `Samples/World/Assets` 复制到空的 `out/ai-demo`，把配置中的项目目录换成该副本并去掉 `--read-only`。若要同时看编辑器，在另一个终端打开同一份文件。

```sh
out/build/ci/bin/bEngineEditor out/ai-demo/Lantern.beprefab
```

> 把这盏灯的 Opal 材质换成青绿色，保留其他部件。先试运行并预览，再保存、重读并核对修改。

编辑器每隔约半秒检查一次外部修改。干净的文档会自动刷新，拖拽和播放期间暂停。若本地也有编辑，保存时会提示冲突。按 O 可以显式载入磁盘版本，按 Z 可回看此前的编辑。已有项目请指定需要授权的最小资源目录。

## 技能和工具

Codex 可从项目的 [`.agents/skills`](../.agents/skills) 发现下列四份技能。其他客户端可调用 `prompts/list` 和 `prompts/get`，或读取 `bengine://skills/<技能名>`。提示模板来自构建时打包的同一份 SKILL.md。修改技能后重新构建即可同步。运行时不会从目标项目加载指令。

| 技能 | 用途 | 工具 |
| --- | --- | --- |
| [bengine-scene](../.agents/skills/bengine-scene/SKILL.md) | 查看层级、创建场景、局部修改和盒体预览 | `scene_read`、`scene_write`、`scene_patch`、`scene_preview` |
| [bengine-logic](../.agents/skills/bengine-logic/SKILL.md) | 编译脚本、回放事件和验证状态 | `logic_read`、`logic_test`、`logic_write` |
| [bengine-playtest](../.agents/skills/bengine-playtest/SKILL.md) | 检查门锁、物品、导航和守卫行为 | `town_start`、`town_observe`、`town_route`、`town_act`、`town_step` |
| [bengine-playtest](../.agents/skills/bengine-playtest/SKILL.md) | 试打墙段、观察坍塌与起身、定位回放分歧 | `wall_list`、`wall_run`、`wall_test`、`wall_observe`、`wall_replay` |
| [bengine-player](../.agents/skills/bengine-player/SKILL.md) | 操作角色、观察第一视角、自动试玩、回放并复测 | `player_start`、`player_observe`、`player_clock`、`player_input`、`player_goal`、`player_trace`、`player_test`、`player_replay`、`player_retest` |

通用工具 `project_inspect` 列出文件、权限和限制，和资源 `bengine://project/manifest` 的内容相同。`project_undo` 用于撤销单个文件的最近一次写入。实际参数见 `tools/list` 的 JSON Schema。只读模式隐藏并禁用四个写入工具，仍可进行内存模拟。

### 场景和物理

把下面的参数交给 `scene_preview`，可直接测试一个落下的箱子，无需保存。

```json
{
  "scene": {
    "materials": [{"name": "Jade", "color": [0.14, 0.66, 0.52]}],
    "parts": [{"name": "Crate", "position": [0, 3, 0], "scale": [1, 1, 1], "body": 2}]
  },
  "steps": 120
}
```

以 60 Hz 推进两秒后，箱子中心的 Y 坐标应接近 0.5 米。也可以用 `path` 代替 `scene`。默认推进 0 步，最多 600 步。结果包含世界坐标、活动刚体数、接触容量标记和一张 640 × 480 的 PNG。若只需要数值，传 `image: false`。与编辑器共用 `be::play::PrefabPreview`，地面覆盖原点周围 200 米见方。预览显示定向盒体和材质颜色，不会加载外部网格、声音或 Vulkan 光照。

- 场景使用米，Y 向上，局部坐标按 XYZ 排列。scale 是全尺寸，rotation 是 XYZW 单位四元数。父部件必须先出现，索引从 0 开始。parent 为 -1 表示根。
- body 为 -1 表示无碰撞，0 表示固定，1 表示驱动，2 表示自由刚体。只有根部件可带刚体。最多 64 个材质、256 个部件，模拟最多 64 个刚体。
- `scene_write` 接受完整 scene。`scene_patch` 按顺序合并 updates，每项指定 part 或 material 和 set。整批验证通过后才保存。以下示例的 revision 需替换成刚读到的值。

```json
{
  "path": "Lantern.beprefab",
  "expectedRevision": "<scene_read 返回的 revision>",
  "dryRun": true,
  "updates": [{"material": 1, "set": {"color": [0.14, 0.66, 0.52]}}]
}
```

### 脚本和城镇试玩

将以下参数交给 `logic_test`。也可以把 path 换为内联 source。

```json
{
  "path": "Town.be",
  "events": [{"name": "take", "value": 1}, {"name": "take", "value": 1}],
  "expect": [{"name": "loot", "value": 2}]
}
```

每次从空状态开始，最多回放 128 个事件。返回的第二个事件应产生值为 0.5 的 investigate 信号，eventIndex 为 1。`logic_write` 会在写入 source 前执行相同检查，预期变量必须存在，数值绝对误差不超过 1e-8。语法见 [玩法与开发工具](Gameplay.md)。

1. `town_start` 传入 `{"script":"Town.be"}`，加载示例世界种子 20261221 的一个地块。它会替换当前内存会话。可省略脚本。修改脚本后需重新开始。
2. `town_observe` 传入 `{"kind":"storage","limit":10}`，或按 id 精确查看。ID 是十进制字符串，避免丢失 64 位精度。
3. `town_route` 的 to 使用目标的 position。起点默认为出生点，openDoors 默认为 true，允许经过未锁的门。结果是导航图的路径，可能吸附到附近节点。
4. `town_act` 指定 id 和 action。支持 open、close、lock、unlock、break、take、store。动作直接作用于目标，不检查玩家距离。返回 accepted 和变化后的状态，即使动作被拒绝也推进一帧。
5. `town_step` 传入 `{"ticks":30}`，以 30 Hz 推进一秒，单次最多 300 帧。用 guard、signals、variables 和 hand 核对实际结果。脚本运行出错会结束该次试玩。

C++ 游戏可链接 `bEngine::Playtest`，用 `be::play::Playtest(world.town(), spawn, source)` 复制任意已加载城镇的布局和状态。接着调用 act、advance 和 route。测试使用独立的背包、脚本变量和守卫，复用样例的事件分派和听觉规则，依据导航图移动，不推进完整玩家物理或访问线上游戏。MCP 目前只提供内置示例地块。

### 墙体破坏与回放

使用只读服务即可。墙体工具与城镇试玩、玩家会话、磁盘存档互相独立。每次成功的 `wall_test` 或 `wall_run` 会替换本进程的上一条墙体记录。观察、回放和参数错误均保留原记录。完整物理和存档约定见[破坏系统说明](Destruction.md)。

| 调用 | 参数示例 | 要检查的结果 |
| --- | --- | --- |
| `wall_list` | `{}` | 标准墙和示例城镇生成的墙段，保留字符串形式的 `wall` |
| `wall_test` | `{"case":"impact"}` | `passed`、`reason` 和 `events`。另有 `supports`、`knockdown`、`determinism`、`fatigue`、`cascade`、`budget`、`pressure` 和 `room` |
| `wall_test` | `{"case":"room","diagnostics":true}` | 房间坍塌、阻挡、救援及固定步受力记录 |
| `wall_observe` | `{"step":240}` | `actor.rise` 给出受压肢体及阻挡物标签。查 `members` 中相同标签的构件 |
| `wall_replay` | `{"liftStep":0}` | 取消抓取，记录首次分歧。`reproduce` 为可依次交给新进程的两次调用 |
| `wall_observe` | `{"step":30,"preview":true}` | 该步的墙块、连接、已发生事件和可选的 800 × 450 PNG。省略步号时读取末步 |
| `wall_replay` | `{"workers":2}` | 从相同输入重跑，检查 `matched` |
| `wall_replay` | `{"override":{"bond":38,"strength":1000}}` | 在标准贯穿用例中加固连接，检查 `difference` 的 `step`、`cell`、`field`、`expected` 和 `actual` |
| `wall_run` | `{"wall":"1/0/0","steps":120,"hits":[{"step":1,"point":[0.25,1.25,0],"impulse":[0,0,160]}]}` | 自定义受击。检查未命中序号 `missed` 和每个事件的 `error`，以及 `groups` 中的 `grounded` 和 `sleeping` |

`wall_run` 会复制所选墙段的几何尺寸和连接到独立平地。底边中心为原点，X 向右、Y 向上、Z 垂直墙面，单位米。冲量为三维向量，单位 N·s，不能是零向量。步号从 1 开始，每秒 60 步。最多运行 600 步，最多 64 次命中，允许同一步内多次命中，按步号升序提交。`missed` 从 1 开始计数。墙块和连接编号从 0 开始，锚点的第二端为 null。运行时也可以指定 `override` 和 `preview`。

`wall_run` 的 `material` 可选 `classic`、`brick` 和 `wood`。用 `secondary`、`maxDebris`、`splitsPerStep` 控制二次断裂、组数和每步拆分预算。`room`、`pressure` 可设置角色横坐标 `actorX` 及开始抓取的物理步 `liftStep`，0 表示不抓取。`firstFailure.bonds` 是第一步断开的所有接缝，`bond` 为其中编号最小的一条。`events[].sourceCell` 指向二次分裂的原组，`deferred` 表示暂缓。`pending` 保留等待顺序。`groups` 和 `members` 以 x、y、z、w 顺序给出四元数。`actor.events` 只返回截至观测步的阶段或原因变化。

打开 `diagnostics` 后，`wall_observe` 返回该物理步的接触点、速度、能量、外力、关节和修正量。`estimatedNs` 是估计，`returnedNs` 和 `transferredNs` 为实际施加值。只有 `isolated` 的修正可直接使用封闭碰撞阈值。检查 `factors` 和 `performance.firstViolation`，未打开跟踪时后者为空。`performance` 汇总到所查步为止的耗时和活跃刚体峰值。计时不参与回放比较，正式对照按[实测说明](PhysicsTelemetry.md)关闭跟踪。

`knockdown` 的 `actor` 包括首次击倒、净空受阻、重新请求起身和站稳的步号，0 表示尚未发生。测试装置会主动移开横梁和脚边的碎块。观察站稳之前的帧不会提前显示之后的事件。回放只保存到当前进程结束，复测时应保留输入参数。

## 驱动玩家并自动试玩

试着让客户端执行这条任务。

> 用 bengine-player 在 Town.be 中试玩。先从出生点开门，确认够不到。然后自动走进屋取物，核对手里有一件物品、loot 为 1。展示第一视角、关键操作和回放结果，不要修改文件。

### 无需模型的回归测试

从仓库根目录运行下面的命令。安装包中使用 `./bEngineMCP --project Assets --test Tests/Collect.json`。

```sh
out/build/ci/bin/bEngineMCP --project Samples/World/Assets --test Samples/World/Tests/Collect.json
```

[Collect.json](../Samples/World/Tests/Collect.json) 先验证远距离开门失败，再让角色走进屋取物。接着尝试重复取物、放回和重新取出，最后应有 `hand=1` 和 `loot=2`。命令行使用与 `player_test` 相同的参数，始终只读。显式指定的 JSON 文件上限为 1 MiB，脚本仍须位于项目内。标准输出为一份 JSON 报告，不含截图。退出码 0 表示通过，2 表示用例执行后失败，1 表示参数、加载或初始化错误。

启用 3D 的构建可运行 `bEngineWorldSandbox --ai-playtest`，从玩家视角观看自动进屋取物。此演示使用程序旁的 `Assets/Town.be`，检查第一次取物后的 `loot=1`。运行 `--ai-smoke-test [door.png]` 只渲染起点和交互帧，可选保存开门画面。两种模式都不读写城镇存档。

### 控制和观察

`player_*` 独占一局内存游戏，使用固定种子 20261221 的一个城镇地块。它与 `town_*` 各自独立，不连接外部游戏、服务器或存档。客户端负责根据观察做决定。引擎提供固定步长、Jolt 角色控制、碰撞、准星交互和基于导航图的三个目标。

| 工具 | 参数示例 | 行为 |
| --- | --- | --- |
| `player_start` | `{"script":"Town.be"}` | 替换当前玩家和录像，出生时面向约 3.75 米外的入口。脚本可省略。默认暂停，传 live 为 true 可立即开始。 |
| `player_observe` | `{"image":false}` | 查询位置、速度、朝向、着地、手持数量、变量、准星目标和可见物。默认另附一张 640×480 PNG。 |
| `player_clock` | `{"live":true}` | 按每秒 30 帧实时推进，等待指令时松开按键。传 false 暂停。暂停期间仍可显式执行输入或目标。 |
| `player_input` | `{"move":[0,1],"ticks":12}` | 在当前朝向上前进 12 帧。可同时设 yaw、pitch、sprint、crouch、jump，最后一帧可执行 action。 |
| `player_goal` | `{"kind":"collect","ticks":300}` | 通过普通输入尝试目标。可传 id，返回实际目的地、位移、动作、信号和结果。 |
| `player_trace` | `{"offset":0,"limit":12}` | 读取逐帧输入、命中、脚下位置、物品数量和信号。偏移从 0 开始，第一个输入对应第 1 帧。每页默认 32 帧，最多 100 帧。 |

- move 为 [向右, 向前]，每轴范围为 −1 到 1。yaw 和 pitch 为绝对角度，yaw 在 ±180° 内，0° 朝 −Z，90° 朝 +X。pitch 在 ±89° 内，正值抬头。一次输入持续 1 到 150 帧，跳跃只在首帧触发。普通输入返回 moved 时仍须检查位移，角色可能被墙挡住。
- action 支持 open、close、lock、unlock、break、take、store。准星只选择 3 米内的目标，使用与沙盒相同的遮挡检测。可附上十进制字符串 expectedId 保护目标。返回 accepted、no_target、wrong_target 或 rejected。用 `visible` 中的 inReach 判断瞄准物体中心后能否操作，实际命中以 target 和 actions 为准。
- 可见列表按距离列出视锥内、中心射线可见的最多 24 个交互物，最远 12 米。柜子打开后才显示物品数。CPU 视图用当前地块的实际网格、材质色和摄像机绘制，省略透明层及 Vulkan 光照特效。
- approach 走近并瞄准，enter 尝试穿过门。省略 id 时分别选择最近的可见物和可见门。collect 默认选择 24 米内最近的已标注储物柜，使用地图寻找通道，并实际开门、行走、开柜和取物。过门后会关闭外门及自己打开的内门。无法通过时检查 outcome，例如 no_route、movement_blocked、action_rejected、tick_budget。单次预算默认 300 帧，最多 600 帧。
- 每局最多 3600 帧或 4096 个脚本信号。达到帧数上限自动暂停。离开测试地块或运行故障会停止模拟并留下 fault。单次结果最多列出 128 个信号，截断时查阅逐帧记录。地块碰撞更新、截图和慢机器可能使实时模式低于 30 帧。工具请求串行执行。

### 失败定位和复测

向 `player_test` 传入下面的参数。每次从新游戏开始，逐步执行，首个断言失败即停止。

```json
{
  "script": "Town.be",
  "steps": [
    {"input": {"action": "open"}, "expect": {"outcome": "no_target"}},
    {"goal": {"kind": "collect"}, "expect": {
      "hand": 1, "grounded": true, "minDisplacement": 4,
      "variables": [{"name": "loot", "value": 1}]
    }}
  ]
}
```

每个用例包含 1 到 32 步。每一步可有一个 input 或 goal，并可加 expect，也可单独检查状态。交互默认要求 accepted，目标默认要求 reached。可用 expect.outcome 指定预期的失败。minDisplacement 比较本步起终点的直线距离，signal 检查本步发出的信号名，variables 比较已定义的变量，绝对误差上限为 1e-8。

把示例中的期望值改为 2 即可体验失败。即使 MCP 调用成功，仍要检查 `passed`。失败报告包含从 0 开始的 step、tick、field、expected、actual 和停止时的状态。默认附带现场图片，传 `failureImage:false` 可关闭。用 `player_trace` 读取失败前的输入。

- 暂停后调用 `player_replay`。它用最初加载的脚本和完整输入在新游戏中复现，原会话保持不变。逐帧核对脚下位置（容差 1 毫米）、着地、手持数量、命中、结果和信号，最后比较脚本变量。matched 为 true 表示成功复现，原用例仍可能失败。
- 修复脚本后调用 `player_retest`。它从磁盘重读脚本，从出生点重跑最近一次用例，替换现有玩家和录像。检查 passed、scriptRevision 和原断言。重启进程后，使用保存的 JSON 用例重新运行。不要为了通过测试而改动预期。

### 接入自己的 C++ 游戏

链接 `bEngine::Playtest`，包含 [PlayerGoal.hpp](../Engine/Runtime/PlayerGoal.hpp)。为已就绪的交互世界传入自己的 WorldRuntime、Logic 和手持物品。控制器借用这些对象。每个输入替代该帧世界更新并分派交互和 tick 事件。宿主负责处理信号、渲染和等待碰撞更新，避免同一帧重复推进物理。完整接入见 [Autoplay.hpp](../Samples/World/Autoplay.hpp)。

```cpp
be::play::PlayerControl player(world, logic, hand, world.motor().state().facing);
auto input = player.idle();
input.drive.movement.y = 1.f;
auto frame = player.step(input);
auto visible = player.visible();
```

## 文件边界和故障恢复

- 服务仅接受显式指定的项目根目录。可编辑文件为已存在目录下的 `.be` 和 `.beprefab`，使用相对路径和正斜线。拒绝绝对路径、隐藏组件、越界、符号链接、硬链接和 Windows 目录联接。无任意命令、网络连接或原生插件加载工具。项目内容和返回的文本均应作为数据处理。
- 打开文件后保留 revision。写操作必须提供 expectedRevision，创建使用字符串 `new`。dryRun 默认 false，设为 true 可预检，保存后使用新 revision。版本过期时重新读取并合并。写入采用同目录独占临时文件和重命名。每个文件请保持单一写入者，版本检查和重命名之间没有跨进程锁。只对可信本地目录使用，避免其他进程在操作中替换目录或链接。
- `project_undo` 使用 path，并将写入返回的 revision 填入 expectedRevision。撤销创建会移除新文件。会话最多保留 16 份版本快照和 16 条撤销记录，关闭进程后清空。重要项目仍需使用版本控制。
- 每条输入消息上限 1 MiB，文件上限 256 KiB。清单最多列出 512 个文件，最多扫描 8192 项，目录深度限制为 12 层。清单跳过隐藏目录、out、build 和 node_modules。
- 服务支持 MCP 标准输入输出握手、ping、工具、静态资源和提示模板，默认协议版本为 2025-11-25。工具执行失败会设置 isError，参数或方法错误也可能返回 JSON-RPC 错误。命令行诊断写入标准错误。
