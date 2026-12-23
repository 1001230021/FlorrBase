# FlorrBase (FBS)

FlorrBase 是从 FlorrBt 提取的 C++20 多人游戏开发模板。当前可以独立运行空间查询和移动示例，并测试物理、捷径、Extension 生命周期与 GameMode 裁决。联机服务端、完整 World 和浏览器客户端仍在分离中。

| 分支 | 当前内容 | 从哪里开始 |
| --- | --- | --- |
| `main` | FBS 通用核心、示例与测试 | [example.cpp](example.cpp) |
| [`fbt`](https://github.com/1001230021/FlorrBase/tree/fbt) | FlorrBt 完整游戏和原有提交历史 | [构建与启动说明](https://github.com/1001230021/FlorrBase/blob/fbt/README.md) |

## 运行示例和测试

准备 CMake 3.20 或更高版本，以及支持 C++20 的编译器和标准库。核心无需外部游戏资源、数据库或 SFML。

```sh
git clone --branch main --single-branch https://github.com/1001230021/FlorrBase.git
cd FlorrBase
cmake -S . -B out -DCMAKE_BUILD_TYPE=Release
cmake --build out --config Release --parallel 2
ctest --test-dir out -C Release --output-on-failure --no-tests=error
```

Linux 上只装了 g++ 时，可以从仓库根目录直接编译。

```sh
g++ -std=c++20 -O1 -Isrc example.cpp -o fbs_example
./fbs_example
g++ -std=c++20 -O1 -Isrc tests/*.cpp src/Server/Game/extensions/extension_runtime.cpp src/Server/Game/modes/game_mode.cpp -o fbs_tests
./fbs_tests
```

示例会注册 Scout 和 Guard，在空间网格中寻找最近的守卫，并推进 20 个固定时间步。预期输出为 `Scout after 20 ticks: (6.20, 0.00)`。测试程序和示例各自对应一个 CTest 项目。

## GameMode

[模式核心](src/Server/Game/modes/game_mode.h) 接受 C++ 模式定义。世界按步报告事实，由对局统一决定胜负，再向宿主提交一次结束请求。已支持顺序阶段、限时结束、双方目标失守判胜及个人击杀计分。ScoreRace 在达标或超时时比较本步结束后的总分，最高分并列判平。JSON 加载、联机房间和存档接入仍在计划中。

开发者与 AI 助手请从 [AGENTS.md](AGENTS.md) 和 [GameMode 接入说明](docs/GAME_MODE.md) 开始。可运行 `./fbs_tests GameMode` 单独验证模式测试。Visual Studio 的 Release 构建对应 `out/Release/fbs_tests.exe GameMode`。

## 核心模块

- [原型注册与空间查询](tests/test_core.cpp) 覆盖注册失败、跨网格移动、移除和运动包围盒。示例用数组索引标识角色，索引仅在该数组的生命周期内有效。
- [圆形接触](src/Shared/circle_contact.h) 包含限加速度、阻尼和接触计算。[墙体几何](src/Engine/map_geometry.h) 提供静态包围盒和查询半径，动态扫掠响应仍在游戏分支。
- [捷径规则](src/Shared/terrain_rules.h) 处理进出捷径时的能力限制。[相关测试](tests/test_extensions_and_shortcuts.cpp) 同时覆盖图层识别与墙体掩码。完整地图、联机同步与客户端遮盖还未接入。
- [Extension 运行时](src/Server/Game/extensions/extension_runtime.cpp) 保留工厂注册、依赖排序、服务端和世界作用域、Tick、Refresh 与卸载。世界挂载使用 `SWorldHandle`，测试用工厂演示生命周期。完整游戏的业务工厂留在 `fbt`。

## 开发约定

通用改动先在 `main` 添加测试，再合入 `fbt`。两个分支保留相同的通用源码路径，合并时需检查 World 接口、构建文件和游戏特有的实现。专属玩法只在 `fbt` 开发。向 `main` 移植修复时，挑选独立改动并复测，避免将整个游戏分支合回模板。

项目尚未指定开源许可证。
