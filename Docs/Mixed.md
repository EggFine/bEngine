# 在画布中插入三维视图

启用 `BENGINE_MIXED`，链接 `bEngine::Renderer2D`。如果项目只用画布，可同时设 `BENGINE_3D=OFF`。混合绘制共用三维模块的 `be::Mesh` 和 GLM。窗口仍使用默认的 `WindowApi`。

```cpp
#include "Renderer/Layer3D.hpp"
#include "Renderer/Renderer2D.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

void preview(be::Renderer2D& r, const be::Mesh& model, float angle) {
    be::Model3D instance{&model, glm::rotate(glm::mat4(1), angle, glm::vec3(0,1,0))};
    be::Layer3D view{std::span(&instance, 1)};
    view.eye = {0, 1, 4};
    view.viewProjection = glm::perspectiveRH_ZO(.85f, 1.f, .1f, 20.f)
        * glm::lookAtRH(view.eye, glm::vec3(0), glm::vec3(0,1,0));
    r.fill({10,10,220,220}, {24,39,58});
    r.render3D("preview", {400,400}, view);
    r.image("preview", {20,20,200,200});
    r.fill({20,215,200,5}, {255,202,80});
}
```

在 `begin` 和 `present` 之间调用这个函数。视图按传入的像素尺寸光栅化。图层用图像名标识，后续可用 `image` 缩放、裁剪、旋转、着色，也可用 `unloadImage` 释放。静态视图只需生成一次，动态视图在变换或光照改变时更新。同名图像会被替换。每次调用结束后即可释放传入的网格和实例。

同一视图内所有实例共用深度缓冲，多个视图之间按画布提交顺序合成。投影矩阵使用 0 到 1 的深度范围，近端为 0，向上是正 Y。世界坐标提供光向量和相机位置。实例变换应为可逆的仿射变换。视图尺寸每边为 1 至 4096 像素。无窗口测试可以用 `LayerBuffer::render` 直接取得 RGBA8 结果。

默认路径在 CPU 上裁剪和光栅化三角形，使用线性顶点色、法线、环境光、方向光和高光，适用于棋子、道具、角色预览等小视图。当前只读取主索引流，不采样材质纹理，不处理半透明网格和骨骼。复杂三维场景仍可用 Vulkan 的 `Renderer` 与 `SceneView::overlay`。两种呈现路径无需共用窗口。

## 可选的 D3D11 路径

在调用 `render3D` 前设置 `view.preferGpu = true`。Windows 的 MSVC 构建在 SDL 使用 direct3d11 驱动并支持延迟上下文时，直接在相同设备上的画布纹理中绘制三维内容。每个视图拥有独立深度缓冲，无需把像素读回 CPU。调用之后的 `r.lastLayerOnGpu()` 表示刚才这次绘制是否走了 GPU。

如驱动不匹配、设备不可用或着色器创建失败，引擎会使用默认光栅器。两个后端的边缘像素可能略有不同。调用方始终使用同一个图像名，透明背景和画布绘制顺序保持一致。Windows 上可在有图形桌面的终端中设置 `SDL_RENDER_DRIVER=direct3d11` 后运行 `bEngineMixedTests --gpu` 来验证硬件路径和合成顺序。

运行 `cmake --workflow --preset ci` 会执行 `engine.mixed`，覆盖深度、裁剪、透明背景、图层更新与前景遮挡。

## 交互场景

`BENGINE_MIXED` 或 `BENGINE_3D` 会提供可单独链接的 `bEngine::Scene3D`。它依赖 Files 和 GLM，可脱离窗口、Vulkan 和物理模块使用。坐标系为右手系，Y 轴向上，角度用弧度。

```cpp
#include "Scene/Stage.hpp"
#include "Assets/ModelCache.hpp"
#include "Renderer/Daylight.hpp"
#include <glm/ext/matrix_transform.hpp>

void drawCity(be::Renderer2D& canvas, be::scene::Orbit& camera, float dt,
              const be::Mesh& body, const be::Mesh& wheel) {
    using namespace be::scene;
    Stage stage;
    const Node car = stage.add(&body);
    stage.add(&wheel, glm::translate(glm::mat4(1), {.5f, .2f, .3f}), car);
    camera.goal.target = {2, 0, 0};
    camera.update(dt);
    View view = camera.view({16, 16, 800, 600});
    be::Layer3D layer{stage.models(true)};
    layer.eye = view.eye;
    layer.viewProjection = view.vp;
    layer.preferGpu = true;
    layer.shadowRadius = 12;
    layer.toLight = be::daylight(10).direction;
    canvas.render3D("street", {800,600}, layer);
    canvas.image("street", {16,16,800,600});
}
```

- `Stage::add` 接收网格指针、局部变换、父节点和颜色。空指针表示分组。移动父节点会更新后代的世界变换，删除节点会移除整棵子树。网格由调用方持有，必须活到本次绘制完成。再次调用 `models` 或清空场景时，原来的实例视图失效。
- `models(true)` 将引用同一网格的实例相邻排列。D3D11 按连续的同网格实例分批提交，每批最多 64 个。需要严格维护共面覆盖顺序时用 `models()`。按帧更新变换不会写回网格。
- `Orbit` 使用正交镜头，`goal` 是目标姿态。每帧以秒为单位调用 `update`。视口四个分量是逻辑画布上的左、上、宽、高。调用 `view.project` 投影标记，或用 `view.ray(point).box(world,halfSize)` 检查包围盒，取最近的非负距离。画布使用其他旋转或裁剪时，先将输入点变换到视口。
- `along(points,distance,loop)` 按世界距离沿折线采样位置与方向。默认首尾相连，支持负距离。粒子用 `Particle::at(seconds)` 按初速、加速度和寿命取样，便于回放和定位。
- 将图层的 `shadowRadius` 设置为正数，可在 D3D11 上启用 1024 × 1024 方向光深度图。覆盖范围围绕 `shadowCenter`，使用九点过滤。软件路径可用 `groundShadow` 把简化几何投影到水平地面。半透明和纹理仍使用原有的渲染路径。

## 模型缓存

`be::ModelCache::load(path)` 按规范化绝对路径复用网格，引用保持到缓存清空或销毁。混合画布加载器支持静态三角形、节点变换、顶点色和材质底色，仅接受内嵌数据的 glTF 2.0 或 GLB，输入文件与二进制缓冲分别限 32 MiB。资源来自应用自身，不会下载外部引用。读取失败会抛出异常，不会留下无效缓存。含纹理和蒙皮的资源继续用完整 3D 管线的 `loadGltf` 或 `loadSkinnedGltf`。

在 CI 和完整构建中运行 `engine.stage` 可验证层级、镜头、拾取、路径、粒子和缓存。运行 `engine.mixed` 可检查图层合成与实例着色。

## 从 Blender 到独立部件

`decodeModelParts` 和 `be::assets::registerModelParts` 从内嵌 glTF 或 GLB 的默认场景创建 `be::ModelParts`。每个网格节点必须有唯一的名称。顶点保留在节点局部空间，原点就是部件转轴，编辑器中摆放物件的变换不会带入画布。需要整场景世界坐标时继续用 `decodeModel`。两个接口都支持普通顶点色。部件模式下，带法线的索引图元在各自内部复用顶点。

```cpp
#include "Assets/ModelAssets.hpp"
#include "Scene/Stage.hpp"

be::AssetManager assets({.root = "Assets"});
be::assets::registerModelParts(assets);
auto handle = assets.loadAsync<be::ModelParts>("Vehicle.glb");
assets.wait();  // Loading screen
auto parts = handle.snapshot();
if (parts) {
    be::scene::Stage stage;
    auto body = stage.add(&parts->at("body"));
    stage.add(&parts->at("wheel"), glm::mat4(1), body, glm::vec3(1),
              {.roughness = .45f, .specular = .30f, .emission = 1, .mapped = true});
    // Retain parts until render3D consumes stage.models(true).
}
```

`Model3D::surface` 和 `Stage::add` 的最后一个参数使用 `Surface3D`。默认粗糙度为负数，保留旧的逐顶点光照。非负值开启 D3D11 逐像素光照，粗糙度越低，高光越集中。`specular` 控制高光幅度，`emission` 控制底色自发光强度。打开 `mapped` 时，部件解码器用 UV1 的两个分量分别传递材质粗糙度和自发光颜色的最大分量，作为强度遮罩。无需纹理采样，软件路径使用同一组参数近似计算逐顶点光照。

设置 `Layer3D::antialias = true` 可在支持的 D3D11 设备上开启四倍多重采样。颜色和深度缓冲按尺寸复用。解析时按实际覆盖的样本计算 RGB，单独写入覆盖率，便于 SDL 合成透明边缘。此选项只影响当前三维图层。设备不支持时保留单采样。用 `bEngineMixedTests --gpu` 可以验证颜色混合、阴影偏移、自发光和边缘覆盖。
