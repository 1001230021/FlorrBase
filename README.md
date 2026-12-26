# FlorrBase

FlorrBase（FBS）是一个基于 C++20 的多人游戏模拟核心，提供空间查询、碰撞计算、扩展管理与对局规则。核心以静态库形式构建，可嵌入自有游戏服务端。

本分支包含公共库、命令行示例和测试。完整的游戏服务端、浏览器客户端与部署资源位于 [FlorrBt 分支](https://github.com/1001230021/FlorrBase/tree/fbt)。

## 功能

| 模块 | 功能 |
| --- | --- |
| 空间与运动 | 空间哈希、扫掠包围盒、圆形接触、阻尼与静态墙体几何查询 |
| 地形 | 捷径出入规则、图层识别与墙体掩码 |
| Extension | 工厂注册、依赖排序、服务端与世界作用域、扩展生命周期 |
| GameMode | 规则编译、顺序阶段、模拟步计时、目标判定、击杀积分与限时加分 |

## 构建与测试

需要 CMake 3.20 或更高版本，以及支持 C++20 的编译器和标准库。示例和测试无需数据库、网络服务或游戏资源。

```sh
git clone --branch main --single-branch https://github.com/1001230021/FlorrBase.git
cd FlorrBase
cmake -S . -B out -DCMAKE_BUILD_TYPE=Release
cmake --build out --config Release --parallel 2
ctest --test-dir out -C Release --output-on-failure --no-tests=error
```

运行 `out/fbs_example`。使用 Visual Studio 生成器时，运行 `out/Release/fbs_example.exe`。示例在空间网格中查找最近目标，并模拟 20 个时间步。

### Linux 直接编译

```sh
g++ -std=c++20 -O1 -Isrc example.cpp -o fbs_example
./fbs_example
g++ -std=c++20 -O1 -Isrc tests/*.cpp src/Server/Game/extensions/extension_runtime.cpp src/Server/Game/modes/game_mode.cpp -o fbs_tests
./fbs_tests
```

## 集成

将仓库放在宿主项目的 `vendor/FlorrBase` 目录中，在已定义可执行目标 `my_server` 的 CMake 文件中加入以下配置。

```cmake
add_subdirectory(vendor/FlorrBase EXCLUDE_FROM_ALL)
target_link_libraries(my_server PRIVATE fbs_core)
```

宿主负责世界生命周期、模拟步调度和对局结果的执行。多个房间可共享编译后的只读规则，每场对局独立维护进度。

## 参考资料

- [空间查询与移动示例](example.cpp)
- [对局规则与宿主接入](docs/GAME_MODE.md)
- [扩展与地形测试](tests/test_extensions_and_shortcuts.cpp)
- [对局测试](tests/test_game_mode.cpp)

## 许可

本仓库尚未指定项目许可证。
