# 事件、时间轴、回放和局域网

只链接需要的目标。两项均可在不启用渲染器的情况下运行。

```cmake
target_link_libraries(MyGame PRIVATE bEngine::Playback bEngine::Network)
```

## 让界面跟随模拟

`Core/Events.hpp` 中的 `be::Events<T>` 是单线程队列。调用 `emit` 放入数据并获得递增序号。一次 `drain()` 取走当前整批记录，处理时产生的事件留到下一批。调用方管理对象寿命。

```cpp
#include "Animation/Timeline.hpp"
using namespace be::animation;

Timeline throwDice;
throwDice.tween(0, 0, 1, 1.8f, Ease::OutCubic)
         .at(1.1f, 1).at(1.56f, 2)
         .wait(.65f).waitForInput();
Player player;
player.play(throwDice);
player.advance(.016f);
float angle = player.value(0);
for (auto& entry : player.events.drain()) {
    auto impact = entry.payload.id;
}
```

`then` 从前一段的末尾开始，`parallel` 从时间零开始叠加并取较长的结束时间。时间单位为秒。可用 `pause`、`speed` 调整播放。遇到输入等待点时 `waiting()` 为真，调用 `resume` 继续。拖动用 `seek`，直接跳到末尾用 `skip`，两者都不会补发历史音效。界面可以在 `done()` 时请求模拟前进一步。对局规则和资源扣款仍由模拟层负责。

`UI/Controls.hpp` 提供即时命中测试。每帧调用 `begin` 后为可用控件调用 `add`。鼠标命中使用 `hit`，重叠区域中最后提交的控件优先。键盘用 `move` 和 `focus`。键应稳定且可比较，切换页面时用 `reset` 清除旧焦点。`Grid::at` 可计算等尺寸单元的矩形。

## 保存与回看

`Core/Replay.hpp` 提供 `be::Replay`。在权威状态变化后调用 `append(bytes, {eventId, milliseconds})`。应用负责先剔除隐私数据和隐藏信息。每 32 帧写入一个完整状态，其他帧可以引用前一帧的公共前缀和后缀。`frame(i)` 通过最近的完整帧恢复内容，`mark(i)` 返回标记。

`encode` 和 `decode` 处理二进制字符串。单帧上限 1 MiB，总长上限 32 MiB，最多 65,536 帧。追加失败返回 false，解码失败返回空值。游戏还要验证自己的数据格式。回看时应使用单独的模拟状态，结束后恢复现场。引擎不会重新执行命令。

## 房间通信

`Network/Channel.hpp` 提供 IPv4 TCP 通道。房主用 `listen` 和 `accept`，客机用 `connect`。循环中调用 `poll(接收字节上限, 空闲超时)`，再用 `receive` 取出完整消息。用 `send` 提交消息，用 `flush` 尝试发送排队数据。消息头为四字节大端长度。检查 `closed` 并由游戏处理离线。UDP 发现用 `Beacon::listen`、`announce` 和 `receive`。广播仅用于发现服务。

房主可用 `be::difference` 生成增量，接收端先核对前置版本号再调用 `be::patched`，失败时应请求完整状态。房间身份、权限、命令校验及超时策略由使用方定义。此传输没有加密，限可信局域网使用。

运行 `ctest --test-dir out/build/ci -R engine.playback --output-on-failure` 验证这些接口。
