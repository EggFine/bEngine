# bEngine 环境渲染

这套接口属于 3D 渲染模块。二维项目不需要编译天空、降雨或光照探针。环境默认关闭，应用可在每个视图中启用。

## 接入场景

在加载线程完成网格实例摆放后生成探针，然后把场景交给渲染器。场景单位为米，Y 轴向上。示例的边界、太阳高度和探针密度均由应用选择。

```cpp
#include "Environment/Irradiance.hpp"
#include "Environment/Weather.hpp"
#include "Renderer/Daylight.hpp"
#include "Renderer/SceneView.hpp"
#include "Scene/Mesh.hpp"

void prepare(be::Mesh& mesh, std::span<const be::PointLight> fixedLights) {
    be::ProbeSettings bake;
    bake.minimum = {-36, -2, -36};
    bake.maximum = { 36, 16,  36};
    bake.spacing = 1.5f;
    bake.sunDirection = be::daylight(15.f).direction;
    mesh.irradiance = be::bakeIrradiance(mesh, bake, fixedLights);
}

void environment(be::SceneView& view, double playSeconds, bool indoors) {
    static const be::WeatherCycle cycle({
        {{.35f, .8f, 0, .002f, {5, 1}}, 55, 28},
        {{.91f, 1.3f, .83f, .011f, {12, 4}}, 40, 37}
    });
    view.solarHour = 15.f;
    auto& e = view.environment;
    e.enabled = true;
    e.weather = cycle.sample(playSeconds);
    e.rainVisibility = indoors ? 0.f : 1.f;
    e.indirectStrength = 1.f;
    e.clouds = true;
}
```

`WeatherKey` 依次保存天气状态、保持秒数和向下一阶段过渡的秒数。状态包括云量、光学密度、降水量、雾消光系数和水平风速。循环在末尾回到开头。风位移按速度曲线积分，地表余水根据过去一段时间的降雨计算。使用存档中的游戏时长即可恢复天气进度。用 `WeatherCycle::fixed` 可固定天气并保留随时间变化的风位移。

## 渲染与复用

- 默认模型着色器支持环境天空和漫反射全局光照。使用自定义材质时，在 `Material.slang` 之后引入 `Environment.slang`。通过 `weatherSky` 采样环境穹顶与水面反射，通过 `weatherSun` 获取云影衰减后的直射光，再调用 `diffuseEnvironment` 和 `weatherFog`。
- `Clouds.slang` 在球壳内沿视线穿过三维密度场，逐段计算透射率并沿太阳方向采样遮光。结果存入独立的 FP16 半球贴图。相机原地旋转时不必重新生成同一时刻的天空。关闭体积云仍保留大气颜色和天气变化。
- `weatherFog` 沿视线对雾的高度分布积分。大部分雾贴着 `SceneView::hazeBase` 以上几十米，少量伸到高处，山和楼因此一层比一层淡。天空低处和场景尽头以外的平原融进同一个雾色，相接处没有硬边。
- 降雨在主场景透明物体之后、超分和界面之前绘制。相机周围的雨丝参与场景深度测试，沿风向运动。应用提供局部遮蔽系数，雨丝本身不改写底层表面的运动矢量。
- 间接光对静态不透明三角形进行体素化，从每个探针向球面方向追踪一次漫反射。天空可见度、天光反弹、阳光反弹和固定灯光反弹分别保存。云影、天光颜色和光照强度可实时变化。太阳方向与生成探针时相差过大时，旧方向的阳光反弹会减弱。
- 动态角色可以接收间接光。移动物体、透明物体和植被不会实时改变探针，静态结构、灯位或主光方向大幅改变后应重建对应区域。探针间距应结合房间和墙体尺度选择，过稀的探针可能漏光。

## 验证

`engine.environment` 覆盖天气循环边界、累计风位移、雨停后干燥、几何遮挡、材质颜色反弹、固定点光源与实例变换。基于 bEngine 的游戏 Project Ember 另用自己的天气测试检查五种天气、室内外光照开关、暂停与图形设置，该游戏不随本仓库提供。
