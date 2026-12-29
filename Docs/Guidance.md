# 共用手柄与引导界面

这些头文件可以单独使用。规则、演示进度和布局计算都能在无窗口测试中运行。

## 配置选项

`Core/Features.hpp` 的 `be::Features<N>` 用 1 至 32 个比特表示开关。`needs[i]` 是第 i 项依赖的位掩码。配置在应用侧定义。

```cpp
constexpr be::Features<3> features{{0, 1, 2}};
auto suggestion = features.include(4);  // 7
auto reduced = features.exclude(7, 2);  // 1
static_assert(!features.valid(4));
```

`include` 补全直接与间接依赖，`exclude` 关闭指定选项和失去依赖的选项。循环依赖视作一组。导入之前用 `valid` 拒绝未知位或不完整配置。建议先向玩家展示变化，确认后再写入。

## 菜单和教学

每帧调用 `Controls::begin` 后，按绘制顺序提交可用控件和稳定键。`select` 设置焦点，`steer(dx,dy)` 沿一个轴寻找同排或同列的相邻目标。`move` 仍可顺序循环。`bounds` 返回控件的矩形，页面切换时用 `reset` 清除旧焦点。

`UI/Guide.hpp` 中的 `flow` 由内容宽度、最小单元宽度和间距确定行列数。`fontSize` 缩放文字并限制高度。`spotlight` 返回目标矩形外围的四块遮罩，可用任意渲染器绘制。输入限制由应用负责。

```cpp
be::ui::Guide guide;
constexpr be::ui::GuideStep steps[]{{10, 2.f}, {20, 0.f}};
guide.start(steps);
if (guide.advance(dt)) {
    // Dispatch once and accept only after the application succeeds.
    if (apply(guide.target())) guide.accept(guide.target());
}
```

零时长的步骤只接受对应动作。正时长的步骤支持暂停和进度采样，适合播放自动示范。一次更新最多到达一个目标，避免长帧越过需要确认的步骤。调用方负责隔离练习和正式存档。

## 手柄轮流操作

将项目链接到 `bEngine::Engine`，在视频系统初始化后创建 `be::SharedPads`。用 `read(event)` 处理 SDL 设备事件、方向键、左摇杆和确认或返回操作。首个有效操作认领当前回合，其他手柄暂不响应。断开后自动释放，换人时调用 `handOff()`。鼠标和键盘可以保留各自的入口。只需一个固定设备的项目仍可使用 `be::Gamepad`。

测试命令为 `ctest --test-dir out/build/ci -R engine.guidance --output-on-failure`。
