# 在 bEngine 中运行视觉小说

《海风来信》是一段可玩的中文短篇。玩家在海边车站遇见许夏，决定怎样处理七年前的信。两个选项通向不同的结局。示例使用两张背景、两张带透明通道的立绘、循环配乐和车站提示音。

## 运行与修改

在 Windows 上打开 `out/bEngine-Tide/bEngineTide.exe`，移动时保留同目录下的 `Tide` 和 `Licenses`。需要改剧本时从仓库根目录启动 `RunNovel.cmd`。它会构建 Release 版并监听 [Samples/Tide/Assets/Tide.vn](../Samples/Tide/Assets/Tide.vn)。

普通启动读取程序旁的 `Tide/Tide.vn`。开发启动用 `--story` 指定源剧本，图像、字体和音频仍然读自程序旁的 `Tide`。添加图片或声音后重新运行启动脚本，CMake 会复制素材。只改台词无需编译。

| 操作 | 键盘和鼠标 | 手柄 |
| --- | --- | --- |
| 显示整句，再次操作推进 | 点击空白处、空格、回车 | A |
| 选择分支或存档位 | 点击、数字键、上下键与回车 | 方向键与 A |
| 自动播放 | A 或「自动」 | X |
| 快进 | S 或「快进」 | — |
| 回看 | H、滚轮向上或「回看」，用上下键或滚轮翻阅 | Y 与方向键 |
| 返回、取消自动播放、隐藏或恢复界面 | 右键，Tab 可隐藏界面 | B |
| 快速保存和读取第一个存档位 | F5 和 F9 | LB 和 RB |
| 选择三个存档位之一 | 点击「存档」或「读档」 | — |
| 静音、全屏 | M、F11 或 Alt + Enter | — |
| 尝试重新载入剧本 | F6 | — |
| 退出 | 正常阅读时按 Esc 或关闭窗口 | — |

自动播放会等本句配音结束。快进会跳过未读文本。两者均在选项和结局处停止。存档和日志在 `%APPDATA%\bEngine\Tide`，与其他使用 bEngine 的程序互不影响。选择存档位保存会替换该位之前的文件。

## 接入通用阅读器

**只需要剧情状态时**，链接 `bEngine::VisualNovel`，构造 [Reader](../Engine/Modules/VisualNovel/Reader.hpp)。它只依赖标准 C++23 和引擎文件库，不创建窗口、图形设备或声卡。3D 游戏可以用自己的材质、镜头、配音和界面展示它。

**需要完整 2D 阅读界面时**，在父项目里启用 `BENGINE_2D`，链接 `bEngine::VisualNovel2D`。它会带上上面的逻辑模块、Renderer2D、Audio 和平台库。宿主提供字体、资源目录、主题、窗口事件与主菜单。显示画布使用 `be::vn::readerCanvas`，逻辑尺寸 1600 × 900，其他宽高比由 SDL 等比适配。

```cmake
set(BENGINE_2D ON)
set(BENGINE_3D OFF)
add_subdirectory("../bEngine" engine)
target_link_libraries(MyGame PRIVATE bEngine::VisualNovel2D)
```

下面的代码接在宿主窗口初始化之后。传入 `window`、UTF-8 剧本 `source`、素材路径 `assets` 和该项目专用的用户路径 `profile`。把创建部分放在循环外。

```cpp
#include "Modules/VisualNovel/ReaderUI.hpp"

be::Renderer2D r(window, be::vn::readerCanvas);
r.setFont(assets / "Menu.ttf");
be::AudioPlayer audio;
be::vn::ReaderOptions options;
options.profile = profile; // empty for a guest session
options.manualSlots = 3;
be::vn::ReaderStyle style;
style.accent = {24, 90, 97};
style.sidePanelScenes = {"Closeup"};
style.mirrorOnRight = {"Guide"};
be::vn::ReaderUI ui(r, audio, be::vn::Story::parse(source), options, assets, style);
be::ui::MenuInput input;
ui.start();  // or ui.browse() to load from a title screen
```

```cpp
// For each event, after handling window close and application shortcuts
ui.input(input.translate(r, event));

// Once per frame, dt in seconds
ui.tick(dt);
r.begin();
ui.draw();
r.present();
auto request = ui.takeRequest();
```

收到 `Request::Title` 时回到宿主标题页。设置 `style.allowSettings = true` 后，收到 `Request::Settings` 时暂停调用阅读器，展示宿主设置。用 `configure({motion, textRate, autoRate, textSize, immersive, hints})` 应用设置，恢复原对象即可回到原句。文字速度 0 表示瞬间显示。可使用 `command` 绑定其他输入。游戏和窗口应比阅读器活得久。脚本与素材都使用可信的本地文件。

### 阅读与舞台

- 省略最后两个设置时沿用纸面对话框。启用 `immersive` 后，对白采用字幕排版，旁白省略姓名，日期与视角在变化时短暂显示。`ReaderStyle` 的 `subtitle`、`speaker` 和 `shade` 分别控制正文、姓名和渐变底色。`sidePanelScenes` 中的场景会收窄字幕并让渐变向右淡出。将 `hints` 设为 `false` 可隐藏普通句末标记，手动翻页与结局提示仍会保留。
- 沉浸模式的快捷栏由阅读器处理。鼠标移到底部唤出，移开或静止后收起。点击隐藏的快捷栏只会唤出它。方向键选中快捷栏后会保持显示，`Command::Back` 可返回原先的对白或分支选项。`toolbarVisible()` 可查询显示状态。

- `Reader::advance()` 先显示整句，之后允许前进或打开选择。只有到达结局再确认才返回结束。已读快进只允许进入时已经读完的页面，停在第一句新内容之前。自动播放等配音结束。选项、章节手动翻页点与结局都暂停。原有的 `Playback` 与 Tide 示例也支持不限制已读的快进。
- `log(first, count)` 按到达顺序给出已读完的对白、当时的日期和视角，以及实际选过的分支。传入 `rewind(visit)` 的是访问序号，允许同一页被反复访问。回退后删除本次路径的后续记录，保留跨周目的已读标记。
- 画面按背景、左中右三层立绘与界面合成。PNG 用资源名寻址。镜头变化在背景上插值，过场期间保留上一场景的纹理，切换完释放不用的资源。存档缩略图复用舞台合成，不额外存图。音频为 WAV，缺少声卡可以静默运行。
- 默认使用中文界面。为 `Menu.ttf` 做子集时要同时包含剧本、宿主文案和 `Engine/Modules/VisualNovel/Reader*.*pp` 中的文字。参考 [ReaderUI 独立测试](../Tests/ReaderUI.cpp)。
- 快捷键为 A 自动、S 已读快进、H 回看、Tab 隐藏、F5 存档、F9 读档、R 回到最近选择、F2 宿主设置。回看中可用滚轮、PageUp / PageDown、Home / End。选中某句并确认可回退。手柄 Y 回看、X 隐藏、LB / RB 存读档。

### 存档兼容

空 `profile` 使用内存。每款游戏使用独立目录。自动位是 `auto.sav`，手动位从 `slot1.sav` 开始。`<story>.read` 独立记录显示过的页面，用稳定 ID、说话人、正文、手动翻页提示和选项计算指纹。读档不会清空它。旧版线性剧本插入内容后，可在 `options.legacy` 中登记原故事 ID 和原版完整的有序页面 ID 表。只迁移匹配的旧路径前缀，且必须能在新版中不经过选择到达原句。预览和读取都保留原手动存档。建议在大改剧本前保留备份。

通常使用原来的 `bVN1` 路径格式。如果两个选项指向同一页，使用 `bVN2` 在出发页后加上 `@选项序号`，序号从零开始。这样回看能还原实际选择。旧档没有区分同目标选项的信息时不猜测具体文案。

## 写一个剧本

下面的例子可以单独存为 UTF-8 文件，复用随示例提供的资源。从安装目录运行 `./bEngineTide.exe --story "D:/Stories/letter.vn"` 即可预览。首次改用另一个故事时注意存档位仍属于同一个程序。

```text
story letter
[hello]
bg coast
right xia
music tide
许夏 | 你想先看信，还是先看海？
? 先看信 -> open
? 先看海 -> sea

[open]
right smile
许夏 | 那我念给你听。
-> last

[sea]
right -
| 我们在长椅上坐了很久。

[last]
bg dusk
right -
music -
sound bell
| 站台的灯亮了。
end
```

每个方括号标识一页，一页包含一句台词或旁白。标签、资源名、故事 ID 仅使用英文字母、数字、下划线和连字符。单独的 `-` 表示清除资源。空行和以 `#` 开头的整行注释会被忽略。

| 写法 | 含义 |
| --- | --- |
| `story tide` | 首行声明故事 ID，用于校验存档 |
| `[letter]` | 唯一且稳定的页面 ID |
| `许夏 \| 你好。` 或 `\| 海风吹过。` | 角色台词或旁白 |
| `bg coast` | 背景图 coast.png |
| `left xia`、`center xia`、`right xia` | 三个独立的立绘位置。可用 `right -` 让右侧角色退场 |
| `chapter 第一章`、`date 星期二`、`viewpoint 旅人` | 三个独立显示标签，支持 UTF-8、沿路径继承，用 `-` 可清空 |
| `camera 1.15 0.3 0.5` | 背景放大倍率 1 到 4，水平与垂直取景位置各 0 到 1。切背景时用 `camera 1 0.5 0.5` 复位 |
| `turn 翻回昨天` | 本页必须手动确认才能继续。只适用于有一个后继的普通页 |
| `music tide` | 循环播放 tide.wav，直到换曲或使用 `music -` |
| `voice line1`、`sound bell` | 当前页的配音与音效，文件名分别为 line1.wav、bell.wav |
| `? 拆信 -> open` | 添加一个选项，选择后进入 open 页 |
| `-> last` | 直接指定下一页 |
| `end` | 当前页为结局，防止顺序进入其他路线 |

省略跳转时默认按文件顺序继续，最后一页默认结束。选项、直接跳转与结局互斥。背景、立绘和音乐会沿实际路线继承，配音和音效只作用于本页。

基础存档使用 `bVN1` 格式，记录故事 ID 和访问过的页面 ID。读档会校验起点和每一步跳转，再重建舞台与回看记录。读档后从当前完整台词继续，配音从头播放，单次音效不会重播。修改台词通常可以沿用存档。删除已访问的页、改变已走过的连接或更换故事 ID 可能使旧存档失效。热重载失败时保留原进度，错误详情见 `Tide.log`。

## 在其他项目中复用

- [Story.hpp](../Engine/Modules/VisualNovel/Story.hpp) 和 [Playback.hpp](../Engine/Modules/VisualNovel/Playback.hpp) 属于 `bEngine::VisualNovel`。它们只需要 C++23。可以在 3D 项目中单独链接这个目标，用 `Story::parse` 读剧本，用 `current()` 和 `stage()` 驱动自己的画面。进入新页面时通知 `Playback::enter`，每帧调用 `tick`，收到推进请求后调用 `Story::advance`。分支由 `choose` 显式触发。
- [Dialogue.hpp](../Engine/Modules/VisualNovel/Dialogue.hpp) 提供 `advanceDialogue(story, playback)`。`Revealed` 表示仅补全文字，`Advanced` 表示已切换页面，`AwaitingChoice` 表示等待选择，只有 `Finished` 表示结局。普通翻页或选择成功后调用 `Playback::enter`，从存档恢复时传入第二个参数 `true`。
- [Renderer2D.hpp](../Engine/Renderer/Renderer2D.hpp) 提供 PNG 纹理、源矩形裁剪、旋转、镜像、颜色与透明度、图元、中文排版、等比缩放和坐标转换。它按提交顺序绘制，后提交的图层覆盖前面的图层。使用默认的 `be::Window` 创建独立的 SDL 渲染器。
- [AudioPlayer.hpp](../Engine/Audio/AudioPlayer.hpp) 提供音乐、配音、音效三个 WAV 通道，在无声卡时可静默运行。位于 `bEngine::Audio`，开启 `BENGINE_2D` 时会一并构建，也可以单独开启 `BENGINE_AUDIO`。
- [Game.cpp](../Samples/Tide/Game.cpp) 和 [View.cpp](../Samples/Tide/View.cpp) 展示了窗口交互、剧本重载、存读档和 UI。样例按 1280 × 720 设计，每页最多三行正文、五个选项。示例预加载剧本中的图片，大型项目需要按章节管理纹理。字形按需缓存。更换字体请使用可信的 TTF 文件。补充字库时可安装 fonttools 后运行 `python Samples/Tide/Font.py <NotoSansSC可变字体路径>`。素材说明见[资源清单](../Samples/Tide/Assets.md)。

`BENGINE_3D` 默认开启，`BENGINE_2D` 默认关闭。在父项目的 `add_subdirectory` 之前设置这两个选项即可选择模块。两者可以在同一构建中启用。SDL 2D 和 Vulkan 3D 目前各自管理窗口的渲染，尚未在同一帧里混合输出。

## 构建、打包与验证

需要 CMake 3.28+、Ninja、C 与 C++23 编译器。Windows 使用 MSVC x64 和 Windows SDK。初次配置下载并校验 SDL3、spdlog 和 stb。字体和音频已随仓库提供，无需 Python 即可构建。

```powershell
cmake --workflow --preset novel
cmake --install out/build/novel --prefix out/bEngine-Tide
.\out\bEngine-Tide\bEngineTide.exe --smoke-test out/day.png
.\out\build\novel\bin\bEngineTideTests.exe out/tide-qa
```

`ctest --preset novel` 使用虚拟显示和音频设备，不访问正式存档。最后一条命令可用本机渲染器输出对话、选项、立绘切换、历史、读档与非宽屏布局截图。测试会故意读取损坏的进度并尝试加载带无效跳转的剧本，检查能否安全保留当前状态。
