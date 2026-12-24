# FlorrBase (FBS)

FlorrBase 是从 FlorrBt 提取的 C++20 多人游戏开发模板。当前可以独立运行空间查询和移动示例，并测试物理、捷径、Extension 生命周期与 GameMode 裁决。联机服务端、完整 World 和浏览器客户端仍在分离中。

| 分支 | 当前内容 | 从哪里开始 |
| --- | --- | --- |
| `main` | FBS 通用核心、示例与测试 | [example.cpp](example.cpp) |
| [`fbt`](https://github.com/1001230021/FlorrBase/tree/fbt) | FlorrBt 完整游戏和原有提交历史 | [构建与启动说明](https://github.com/1001230021/FlorrBase/blob/fbt/README.md) |

## 注意事项

- **许可证**：项目尚未指定开源许可证，复用前请先确认授权。
- **CMake 版本**：`ctest --no-tests=error` 需要 CMake 3.26 或更高版本；若使用 3.20–3.25，请去掉该参数。
- **手动编译命令**硬编码了源文件列表，仅适用于当前提交；新增测试依赖后可能链接失败，建议优先使用 CMake 构建。
- **测试过滤**：`./fbs_tests GameMode` 按参数过滤测试，对应 Visual Studio Release 构建为 `out/Release/fbs_tests.exe GameMode`。
- **Windows 路径**：`out/Release/` 仅适用于多配置生成器（如 Visual Studio）；使用 Ninja 等单配置生成器时产物位于 `out/`。
- **示例输出**中的 `(6.20, 0.00)` 为浮点近似值，不同标准库实现下格式可能有差异，测试应使用容差比较。
- **分支合并**：通用改动先在 `main` 添加测试，再合入 `fbt`；专属玩法只在 `fbt` 开发。
- 开发者与 AI 助手请从 [AGENTS.md](AGENTS.md) 和 [GameMode 接入说明](docs/GAME_MODE.md) 开始。

## 编译方式

准备 CMake 3.20 或更高版本，以及支持 C++20 的编译器和标准库。核心无需外部游戏资源、数据库或 SFML。

```sh
git clone --branch main --single-branch https://github.com/1001230021/FlorrBase.git
cd FlorrBase
cmake -S . -B out -DCMAKE_BUILD_TYPE=Release
cmake --build out --config Release --parallel 2
ctest --test-dir out -C Release --output-on-failure --no-tests=error