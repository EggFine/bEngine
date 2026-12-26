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
