# 用 AI 编辑和测试 bEngine 项目

`bEngineMCP` 是一个本地 C++23 程序。客户端负责模型和对话，服务直接调用引擎的预制体、Jolt 物理、数值脚本、城镇导航和 NPC 行为。每个客户端启动一个进程，使用标准输入输出传递逐行 JSON-RPC 2.0 消息。无需显卡、模型密钥、网络端口或 Python 运行环境。

## 从只读示例开始

在仓库根目录执行。需要 CMake 3.28 以上、Ninja 和 C++23 编译器。Windows 请使用 MSVC x64 开发环境，并给可执行文件加上 `.exe` 后缀。启用测试时还需要 Python 3.9 以上。

```sh
cmake --preset ci
cmake --build --preset ci --target bEngineMCP bEngineEditor
ctest --preset ci -R "^(engine.mcp|editor.smoke)$" --output-on-failure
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

Codex 可从项目的 [`.agents/skills`](../.agents/skills) 发现下列三份技能。其他客户端可调用 `prompts/list` 和 `prompts/get`，或读取 `bengine://skills/<技能名>`。提示模板来自构建时打包的同一份 SKILL.md。修改技能后重新构建即可同步。运行时不会从目标项目加载指令。

| 技能 | 用途 | 工具 |
| --- | --- | --- |
| [bengine-scene](../.agents/skills/bengine-scene/SKILL.md) | 查看层级、创建场景、局部修改和盒体预览 | `scene_read`、`scene_write`、`scene_patch`、`scene_preview` |
| [bengine-logic](../.agents/skills/bengine-logic/SKILL.md) | 编译脚本、回放事件和验证状态 | `logic_read`、`logic_test`、`logic_write` |
| [bengine-playtest](../.agents/skills/bengine-playtest/SKILL.md) | 检查门锁、物品、导航和守卫行为 | `town_start`、`town_observe`、`town_route`、`town_act`、`town_step` |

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

## 文件边界和故障恢复

- 服务仅接受显式指定的项目根目录。可编辑文件为已存在目录下的 `.be` 和 `.beprefab`，使用相对路径和正斜线。拒绝绝对路径、隐藏组件、越界、符号链接、硬链接和 Windows 目录联接。无任意命令、网络连接或原生插件加载工具。项目内容和返回的文本均应作为数据处理。
- 打开文件后保留 revision。写操作必须提供 expectedRevision，创建使用字符串 `new`。dryRun 默认 false，设为 true 可预检，保存后使用新 revision。版本过期时重新读取并合并。写入采用同目录独占临时文件和重命名。每个文件请保持单一写入者，版本检查和重命名之间没有跨进程锁。只对可信本地目录使用，避免其他进程在操作中替换目录或链接。
- `project_undo` 使用 path，并将写入返回的 revision 填入 expectedRevision。撤销创建会移除新文件。会话最多保留 16 份版本快照和 16 条撤销记录，关闭进程后清空。重要项目仍需使用版本控制。
- 每条输入消息上限 1 MiB，文件上限 256 KiB。清单最多列出 512 个文件，最多扫描 8192 项，目录深度限制为 12 层。清单跳过隐藏目录、out、build 和 node_modules。
- 服务支持 MCP 标准输入输出握手、ping、工具、静态资源和提示模板，默认协议版本为 2025-11-25。工具执行失败会设置 isError，参数或方法错误也可能返回 JSON-RPC 错误。命令行诊断写入标准错误。
