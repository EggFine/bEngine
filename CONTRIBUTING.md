# 参与开发

欢迎提交问题和合并请求。提交前请先在本地完成构建和测试。

bEngine 采用双重许可：[GNU 通用公共许可证第 3 版](LICENSE)，以及由版权方出售的商业授权。

提交代码或素材，即表示你同意下面两点。不同意的话，请不要提交。

- 你有权提交这些内容。
- 你授予 bEngine 的版权方一项永久、全球范围、免费、不可撤销的许可：可以使用、修改和分发你的贡献，并以任何条款再许可，包括放进商业授权。你保留自己贡献的著作权。

## 构建与测试

不需要显卡的检查覆盖 2D 渲染、音频、视觉小说、角色运动和物品模块。

```sh
cmake --workflow --preset ci
```

改动 3D 渲染、着色器或资源导入时，还需要安装带 `slangc`、`spirv-val` 和验证层的 Vulkan SDK，再运行完整测试。

```sh
cmake --workflow --preset release
```

在有图形桌面和 Vulkan 设备的机器上，可以加上 `-DBENGINE_GPU_TESTS=ON` 运行 GPU 测试，详见 [README](README.zh-CN.md#构建和验证)。

## 代码约定

- 使用 C++23。MSVC 以 `/W4 /permissive-` 编译，GCC 和 Clang 以 `-Wall -Wextra -Wpedantic` 编译，新代码不应引入警告。新目标请调用 `bengine_target`。
- `Engine/Modules` 下的模块彼此独立。不需要渲染的模块不要依赖 Vulkan 或窗口层。
- 新功能和缺陷修复请在 `Tests` 中附上测试。测试不能依赖本机路径或仓库外的文件。
- 新的第三方依赖需要固定版本和 SHA-256，并在 [THIRD_PARTY.md](THIRD_PARTY.md) 中列出许可。安装规则应把许可文本复制到 `Licenses`。
- 不要提交下载的依赖、编译产物或生成的二进制文件。新增素材需要写明来源和许可。
- README 有英文版 [README.md](README.md) 和中文版 [README.zh-CN.md](README.zh-CN.md)，修改时两份一起更新。`Docs` 下的文档使用简体中文，代码注释使用英文。
