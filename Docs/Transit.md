# 有向路线、交通演出与交互

## 整数步数和世界距离

`bEngine::Routes` 是无窗口的 C++23 模块。节点由连续整数标识。每条有向边有稳定的插入序号、正整数成本和非零通行掩码。模型移动使用 `bEngine::Scene3D`，不改变逻辑成本。

```cpp
#include "Navigation/Graph.hpp"
be::nav::Graph g(4);
g.connect(0, 1);
g.connect(1, 2);
g.connect(2, 3);
g.connect(3, 0);
int express = g.connect(0, 2, 1, 2);
auto choices = g.exact(0, 2);
auto normal = g.shortest(0, 2, 1);
g.enable(express, false);
bool valid = g.connected();
```

`exact` 返回恰好花完预算可到达的所有节点，按编号去重排序。状态表最多 2²⁴ 个位置。负预算、越界节点或非正成本会抛出异常。`shortest` 使用整数距离，等成本按首次发现的路径决定。无可用路径时返回空值。`connected` 检查指定掩码下是否强连通，适合在地图编辑与导入时校验。用 `enable` 临时封路，用 `setCost` 修改通行成本。

## 曲线、标记与分层

`Scene/Transit.hpp` 提供三次贝塞尔曲线。构造时采样累积弧长，`sample` 的输入为世界距离，`progress` 的输入为 0 到 1 的路程比例。两者都返回位置和单位切线。端点重合时有稳定的回退方向。对多个车厢，可从同一条曲线的当前路程减去各车厢间距分别采样。

```cpp
#include "Scene/Transit.hpp"
be::scene::Curve rail({0,0,0}, {2,0,3}, {7,0,4}, {9,0,0});
auto pose = rail.progress(.5f);
be::Mesh strip;
rail.ribbon(strip, {1,.5f,.1f}, .13f, .45f, .2f, .1f);
```

`ribbon` 向现有网格追加水平路带，参数依次是线性色、宽度、实线段长、间隙和偏移距离。将偏移与动画时钟关联可绘制流动方向。需要每帧重建时，先清空顶点和索引并使旧包围盒失效。

`Stage::add` 末尾可传入 32 位图层掩码。子节点继承与父节点的交集，`models(group,visible)` 只返回匹配的模型。缺省掩码全开，旧代码不受影响。先用 `View::project` 投影三维目标，再用 `Labels::reserve` 为关键控件留位，`place` 会依次尝试首选位置与上下行。放不下时返回空值。

## 关节和决策

`Rig::bone` 按父节点在前的顺序建立刚性关节层级，根节点的父编号为 -1。用 `pose` 在绑定姿势和局部关键姿势之间混合，平移与尺寸使用线性插值，旋转使用四元数球面插值。用 `world` 得到关节的层级矩阵。可配合命名部件控制开门、上下车或步行。

`Network/Decision.hpp` 中的 `be::net::Decision` 提供席位、决策代次、超时和默认选项。由房主保存计时器和合法选项，收到请求先核对席位与代次，再检查规则并执行一次。持久化已选边、当前阶段、剩余步数和代次，回放时只读取快照。

运行 `ctest --test-dir out/build/ci -R engine.transit --output-on-failure` 验证这些接口。
