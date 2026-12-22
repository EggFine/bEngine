# bEngine 人物动作

`bEngine::Motion` 用录制的动作片段驱动人物：片段库、过渡、动作匹配，以及让姿势贴合地面和意图的几个小工具。它是纯逻辑模块，只依赖标准库，不碰渲染、物理和 glm，2D 配置也能编译。

| 文件 | 内容 |
|---|---|
| `Motion.hpp` | 骨架、姿势、压缩片段库 `Library` |
| `Import.hpp` | 离线用：读 BVH、换骨架、算落脚和行进路线 |
| `Match.hpp` | 特征库 `Database`、惯性化过渡 `Inertializer`、播放器 `Player` |
| `Adjust.hpp` | 两段骨骼的肢体、脚锁定、视线、倾斜 |

单位是米和秒，`Y` 向上。朝向为 0 时人物面向 `+Z`，左手边是 `+X`。休息姿势里所有关节的旋转都是单位旋转，身材只体现在关节偏移里。

## 离线：从录制到片段库

```cpp
using namespace be::motion;
const Recording take = readBvh(text, .01f);                 // 文件单位是厘米
const Retarget onto(take.skeleton, body, pairs);            // pairs：哪根骨骼带动哪根
Library library(body, 30);
library.add("Walk", convert(take, body, onto, settings), Upright, true);
library.pack();
writeFile("People.motion", library.bytes());
```

- `BonePair` 写明目标骨骼跟随哪根源骨骼。两边休息姿势不同（例如一边双臂平举，一边自然下垂）时填 `aim` 和 `sourceAim`，先把肢体方向对齐；再填 `side` 和 `sourceSide`（例如肘部转轴），连扭转也对齐。录制骨架的脊柱在休息姿势里往往是一条直线，真人站着时却有自然弯曲，直接搬过来头颈会前伸：用 `averageTurn` 取一段安静站立时该骨骼的平均朝向，填进 `stance`，站立时目标骨架就恰好是自己的休息姿势。
- `convert` 按腿长比例缩放位移，把人放到高度 0 的地面上，标出每帧哪只脚踩实，并从骨盆轨迹平滑出人物在地面上的位置和朝向。
- `mirror` 左右互换，一份录制可以当两份用。
- 标签 `tags` 的含义由游戏定义，一个片段可以有几个标签。

每一帧占用的字节数相同：动过的关节各 48 位，没动过的（例如没有录到的手指）不占空间。所以任何一帧都可以单独取出，不用先解前面的帧。

## 运行时：挑选和播放

```cpp
const Database database(library, {body.find("ball_l"), body.find("ball_r")});  // 所有人物共用
Player player;                                                                  // 每个人物一个

const Path path = predict(velocity, wanted, turn, .12f, .12f);  // 未来一秒打算怎么走
player.update(library, database, path, Upright, speed, dt);
const Pose& pose = player.pose();
```

`Database` 给每一帧记 27 个数：两只脚的位置和速度、骨盆速度、未来三分之一秒、三分之二秒和一秒的位置与朝向。`Player` 每 0.1 秒找一次和当前身体最接近、又通往所要路线的帧。只有明显更合适才跳过去，跳过去时新旧姿势的差连同变化速度一起衰减，不会突变。

查找时，脚的状态取自正在播放的帧，速度和路线取自人物本身。刚出现或刚从别的动作接过来时没有可比的姿势，第一帧只看路线。人物在移动时只挑真正在行进的帧：录制里没有合适的过渡也不会出现人站着却被带着走的情况。

人物的位置由游戏自己决定，动作只跟随。片段速度和实际速度不同时，`Player` 在 0.8 到 1.25 倍之间调整播放速度；剩下的差距用 `clipVelocity()` 算出来，由游戏调整步幅。

`search` 用 16 帧和 64 帧两层包围盒跳过不可能的部分，结果和逐帧比较的 `searchAll` 一致。

## 贴合场地

- `FootLock`：录制里踩实的脚，在世界里钉在落脚点；漂得太远或者抬脚时平顺松开。原地转身时脚一直算踩实，松开后追上录制的位置就重新踩住，看起来是小步挪动。只管水平位置，高度由地形决定。
- `bend`：给出手或脚要到的位置，算出肘或膝的位置，够不到时收回到能够到的地方。
- `Turn`：带惯性、有上限的转动，用来转头和转身。
- `lean`：按加速度算身体该往哪边倾，起步、急停和转弯都用它。

顺序是：取姿势，叠加倾斜和视线，锁脚并贴地，降低骨盆直到踩实的脚够得着，最后解两条腿。

## 大量人物在显卡上播放

`Library::matrices(frame, palette)` 直接给出一帧的整套蒙皮矩阵，每根骨骼是 3 行 4 列，按行存放。人群可以预先把要用的帧写进一块缓冲，顶点着色器按"片段起点加帧号"取用，不需要逐个人物在处理器上算姿势。

## 测试

目标 `bEngineMotionTests`，测试名 `engine.motion`。测试自己合成一个会走路的骨架，不需要动作数据，检查以下内容：

- 压缩后关节角度误差、损坏文件会被拒绝；
- 换到另一种身材和休息姿势后肢体方向一致；
- 加速查找和逐帧查找结果相同；
- 跳转时关节角速度的突变和片段自身的突变相当；
- 锁脚后踩实的脚基本不动，肢体长度不变。
