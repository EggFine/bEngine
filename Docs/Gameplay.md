# 从编辑场景到运行联机城镇

这些模块都是可选的，打开 `BENGINE_WORLD_RUNTIME` 即可。引擎以子目录引入时只提供库，示例程序和工具由顶层工程构建。默认的 3D 工程仍可关闭世界运行时。

## 先运行

有 Vulkan SDK 时，在仓库根目录构建完整示例。

```sh
cmake --preset release -DBENGINE_WORLD_RUNTIME=ON
cmake --build --preset release
out/build/release/bin/bEngineWorldSandbox
```

无 GPU 时，`cmake --workflow --preset ci` 构建编辑器、专用服务端、脚本示例插件和测试。没有 X11 或 Wayland 开发包的机器可使用[控制台构建步骤](Runtime.md)。下文的 `bin` 指构建目录内的 bin，在 Windows 上程序名加 `.exe`。默认联机地址是 127.0.0.1，端口为 31230。

## 交互和存档

1. 在城镇中按住鼠标左键转向，用 WASD 飞到临街入口附近，Tab 落地。按 N 在最近的可用入口生成一名守卫。守卫用两段竖直标记表示。
2. 将屏幕中心对准三米内的门，F 开关，关闭后 L 上锁或解锁。X 会破坏目标。打开门后等新碰撞体提交再穿过。上楼找到柜子，F 打开后用 R 取一件或 T 放回一件。标题栏显示随身数量和当前操作。单机示例使用一种可堆叠物品，最多 99 件。
3. G 生成箱子，Q 抓住或释放一个自由刚体。E 放灯。飞出当前街区后返回，F5 保存，看到 Saved 后用 F9 重载。Home 回到起点，保留背包和 NPC。世界数据、相机、背包、守卫、时间和脚本变量使用同一存档头。支持读取旧的 WALK1 相机存档。
4. F3 显示最近 240 帧的耗时图和 P95，横线约为 16.7 毫秒。F6 导出到 `prefPath("WorldSandbox")/frames.csv`，含帧耗时、渲染调用耗时、物理步进、地块数、几何预算和绘制计数。GPU 时间按提交编号与交换链代次配对，未完成或不支持计时的帧留空。另存的 [frames-v2.csv](GPU.md) 提供有效位与 CPU 各阶段耗时。

### 在自己的项目中使用

- 链接 `bEngine::Gameplay`，将 `WorldOptions::interactive` 设为 true。内置生成器会为有室内细节的区块生成门窗、可交互家具和房间路径。区块的修改以地块、建筑、楼层、种类与局部序号定位。账本中的记录类型 `0x42545731` 留给建筑变化。自定义 `generate` 回调自行负责几何、碰撞和交互数据。
- 在拥有运行时的线程调用 `town().select`、`find`、`act`。射线选取使用目标的朝向包围盒，调用者可利用物理射线缩短射程。取放物品将游戏定义的类型、堆叠上限和手持物品传给 `act`。容器保存件数，示例固定物品类型。带嵌套内容或状态的物品不能放入这种容器。物品规则复杂时可用 [Inventory](../Engine/Modules/Inventory/Inventory.hpp) 和 WorldObject 的自定义数据。
- 修改会先写入账本或内存。后台重建地块时旧碰撞体仍有效。下一次 `update` 可能替换整个 District，跨帧保存 ID，用前重新查询。每帧取一次 `events()`，把同一批事件分发给音效、NPC 和脚本。重载与网络恢复使用 `restore`，不会重复发出交互事件。
- `Town::route` 在街道、房间、门槛和楼梯采样点组成的图上执行 A*。上锁的门和传入的临时障碍阻断路线。侧门外有高挡土墙时不会生成街道入口。生成器只处理当前驻留地块，路径是引导点，狭窄处的精确碰撞仍由角色控制器负责。
- `Crowd::tick` 在感知后按预算轮转寻路，默认行为包含巡逻、视野和遮挡判断、追踪、循声调查和搜索。可用 `sequence` 和 `selector` 替换决策。示例的守卫按路径移动，联机玩家通过 Jolt 的 Motor 移动。调用 `Agent::save/load` 保留决策状态和巡逻点，回到驻留地块后重新寻路。
- `play::Animator` 接受打包好的 [Motion](Motion.md) 动作库。用 `play` 切换动作，`advance` 返回姿态、根运动增量和本步跨过的标记。用 `reach` 修正手或脚的位置，然后用 `applyPose` 将姿态写入与骨架顺序相同的实体树。根运动由游戏传给角色控制器。

## 场景与材质编辑器

先复制 [Lantern.beprefab](../Samples/World/Assets/Lantern.beprefab) 到工作文件。在两个终端中打开同一文件，编辑后按 S，城镇示例会轮询文件并在相机前的固定位置刷新预览。

```sh
bin/bEngineEditor Scene.beprefab
bin/bEngineWorldSandbox --prefab Scene.beprefab
```

| 操作 | 效果 |
|---|---|
| 单击、拖动、双击空地 | 选取、在地面平移、新建盒子 |
| 右键拖动、滚轮、Home、Tab | 平移视野、缩放、复位、切换俯视和等距视图 |
| B、D、Delete、R、G | 新建、复制当前节点、删除子树、绕 Y 轴转 15 度、切换 25 厘米吸附 |
| P、H、C | 在先前节点与根之间轮选父级、切换可见性、切换无碰撞或固定、驱动、自由刚体 |
| M、N、右侧滑条 | 切换共享材质、复制独立材质、调整位置尺寸、颜色、粗糙度、金属度、自发光和点光源 |
| S、O、Z、Y | 原子写入、重载、撤销、重做，最多 64 次撤销 |
| Space、F3 | 开始或停止独立物理预览、切换碰撞边框和耗时图 |

文件格式 `BEPREFAB 1` 记录材质和按父级在前排序的节点。刚体必须是根节点。编辑器用有向盒展示节点，Vulkan 预览显示盒体、材质和灯光。物理预览中的位移不会写回工作文件。网格和音频路径可在文件中指定，由使用 `Prefab::instantiate` 的项目注册相应的资源加载器。编辑器不导入任意模型的三角形。

运行时可在 AssetManager 上调用 `registerPrefabs`，用 `Instance::refresh` 在挂载根下重建节点。解析失败会保留上一个实例。卸载之前调用 `Instance::clear`。材质和灯光预览由 `bEngine::WorldRenderer` 内的 `PrefabView` 管理，销毁顺序在 Renderer 之前。

## 逻辑热重载

编辑运行目录的 `Assets/Town.be`，示例每 250 毫秒检查一次。支持 `on`、`end`、`if`、`set`、`add`、`mul`、`clamp`、`emit`。变量默认 0，`$value` 表示事件参数，其他以 $ 开头的值读取变量。条件比较支持 `<`、`>=`、`==`，# 开始行注释。

```text
on take
    add collected $value
    if collected >= 2
        emit investigate 1
    end
end
```

脚本只能处理数值和发送信号。单文件上限 256 KiB、4096 条语句、16 层条件、1024 个变量，每次事件最多 256 个信号。事件失败会回滚本次变量修改。脚本和原生模块同时变更时，两者全部加载成功后才一起切换。

原生扩展使用 [Plugin.h](../Engine/Runtime/Plugin.h) 中的 C 接口，导出 `bengine_plugin`，通过宿主回调读写状态。仅加载自己信任的本地二进制文件。原生代码具有进程权限，ABI 检查无法隔离崩溃或外部副作用。以 `bin/bEngineWorldSandbox --plugin bin/bEngineGuard.dll` 启动示例，Linux 改用 `.so`。修改 [GuardPlugin.cpp](../Samples/World/GuardPlugin.cpp) 后单独重建 bEngineGuard，每次取物的计分规则会更新。

## 联机与世界模拟

```sh
bin/bEngineServer --save saves/town.sav
bin/bEngineWorldSandbox --connect 127.0.0.1 31230
```

- 可再开一个客户端观察开关门和移动。联机模式只发送移动和 F、L、X、R、T 的操作意图，禁用本地飞行、造物和存档。服务端验证顺序、移动幅度、操作间隔、距离与遮挡，处理库存和碰撞，客户端对两次快照插值。
- 服务端以 30 Hz 更新，10 Hz 发送附近 80 米内的快照。每份最多包含 256 个角色与 8192 项交互变化。默认最多 16 名玩家，活动区域以出生点为中心，半径 48 米。单次会话管理一个区域，未实现跨服迁移。离线时的个人背包和账号不保留。
- 默认只监听回环地址。`--lan` 会绑定全部 IPv4 接口，仅适合可信局域网。此示例使用明文 TCP，不提供身份认证。`--port 0` 让系统分配端口，`--ticks 90` 自动运行三秒，`--compact` 只加载一个区块。带 `--save` 时每 900 步和正常退出时保存世界修改、时间和居民。用 Ctrl+C 正常停止。
- `Clock::sample` 从模拟步数计算日期、温度、风雨与地表含水量。一天为 1200 秒。`Population::step` 按预算更新居民，附近角色寻路，远处居民按作息切换地点和体力。专用服务端设 `renderPages=false`，保留碰撞和交互数据。
- 启用 `WorldOptions::roomLighting` 后，室内地块产生采光网格、开口、遮蔽物和屋顶高度场，浮动原点变化时一同移动。默认材质使用室内间接光，地表湿润效果会考虑遮雨。单栋额外采光数据超过每帧上传预算时省略该栋采光细节。示例中的天气随时间变化。

## 回归、性能与发布

```sh
ctest --preset ci --output-on-failure
out/build/ci/bin/bEngineBenchmark
python Tools/Release.py out/build/ci out/tools.zip --assets Samples/World/Assets --smoke
python Tools/Release.py out/build/release out/game.zip --gpu
python Tools/Release.py --verify out/game.zip
```

基准输出 JSON，固定测量 102400 个节点、500 次短程寻路、128000 次居民更新以及 64 次大范围地块规划。`--quick` 用于 CI，减少图规模和查询次数。耗时只用于本机同配置对比，正确性断言检查路径长度、轮转和地块上限。

发布前先构建对应预设下的全部程序。脚本调用 CMake 安装到临时目录，保留许可证和第三方声明。`--assets` 额外调用 bEnginePack 写入 `Content.bepack`，可加 `--pcm` 预解码音效。`--smoke` 运行已安装的编辑器、基准和服务端，`--gpu` 还运行 Vulkan 示例，需验证层。最后生成文件长度和 SHA-256 清单，逐项核对后替换输出 ZIP。清单用来检查传输损坏，不能验证发布者身份。
