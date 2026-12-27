# FlorrBt

[构建与测试](https://github.com/1001230021/FlorrBase/actions?query=branch%3Afbt) · [通用核心](https://github.com/1001230021/FlorrBase/tree/main) · [架构说明](ARCHITECTURE.md) · [贡献指南](CONTRIBUTING.md)

FlorrBt（FBT）是一款多人在线动作游戏。玩家通过浏览器控制花朵，搭配花瓣，在开放地图中探索、战斗，或进入房间参与对局。

C++20 服务端负责世界模拟、碰撞、战斗、对局裁决和账号数据。Node.js 网关提供网页资源，并在浏览器 WebSocket 与游戏服务端 TCP 连接之间转发消息。

## 获取项目

```sh
git clone --branch fbt --single-branch https://github.com/1001230021/FlorrBase.git FlorrBt
cd FlorrBt
```

以下命令在仓库根目录执行。构建需要 CMake 3.24 或更高版本、支持 C++20 的编译器以及 Jansson。首次配置会下载 libcurl。网页网关需要 Node.js。以下示例使用本地 JSON 账号存储。

## 构建与启动

### Windows

安装 Visual Studio 的 C++ 桌面开发工具、Windows SDK 和 vcpkg。将 `VCPKG_ROOT` 指向 vcpkg 安装目录，在 Developer PowerShell 中执行以下命令。

```powershell
& "$env:VCPKG_ROOT/vcpkg.exe" install jansson:x64-windows-static
cmake --preset release -A x64 -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static -DFLORRBT_WITH_MYSQL=OFF
cmake --build --preset release --target FlorrBt_Server --parallel 3
if (!(Test-Path data/server.cfg)) { Copy-Item data/server.cfg.example data/server.cfg }
.\build\release\Release\FlorrBt_Server.exe
```

使用原生 Visual Studio 工程时，参阅 [Windows 构建说明](docs/WINDOWS_BUILD_OUTPUTS.md) 和 [依赖路径模板](FlorrBt.Dependencies.example.props)。

### Linux

以下示例适用于提供相应版本依赖的 Debian 或 Ubuntu 环境。

```sh
sudo apt-get update
sudo apt-get install build-essential cmake libjansson-dev libssl-dev nodejs
cmake --preset release -DFLORRBT_WITH_MYSQL=OFF
cmake --build --preset release --target FlorrBt_Server --parallel 3
test -f data/server.cfg || cp data/server.cfg.example data/server.cfg
./build/release/FlorrBt_Server
```

### 网页客户端

保持游戏服务端运行。在另一个终端进入仓库根目录，启动网关。

```sh
node tools/web_client_server.js
```

访问 [本地游戏页面](http://127.0.0.1:8080/)。登录并进入地图即可验证完整连接。

| 服务 | 默认地址 | 配置方式 |
| --- | --- | --- |
| 网页与 WebSocket 网关 | `127.0.0.1:8080` | 环境变量 `WEB_HOST`、`WEB_PORT` |
| 网关连接的游戏服务端 | `127.0.0.1:10012` | 环境变量 `GAME_HOST`、`GAME_PORT` |

修改 `data/server.cfg` 的 `set port` 后，同步更新网关的 `GAME_PORT` 并重启网关。

## 数据包

服务端从 `data/packs/` 加载原型、掉落表和模式。部署前在服务端工作目录运行 `FlorrBt_Server --check-packs`。服务端控制台使用 `packs list`、`packs tree`、`packs inspect mobs base:beetle`、`packs conflicts` 和 `packs export` 检查磁盘配置。离线可运行 `FlorrBt_Server --packs help`，详见[管理与调试命令](docs/DATA_PACKS.md#管理与调试命令)。目录结构、依赖版本、继承、平衡包配置和旧版迁移见[数据包指南](docs/DATA_PACKS.md)。

使用 `packs validate` 预检磁盘配置，使用 `packs fingerprint` 记录有效内容版本。`packs enable`、`packs disable` 和 `packs preset use` 在本地保存选择，重启后生效。详见[启用管理与配置预设](docs/DATA_PACKS.md#启用管理与配置预设)。

## 对局与模式包

死亡竞赛等待房支持 JSON 模式包。输入 `/modes` 查看可用模式，房主可选择模式并开局。

```text
/setting mode_pack garden:final_sprint
/start
```

[冲刺赛](data/packs/garden/modes/final_sprint.json)默认持续 60 秒，目标 10 分，最后 10 秒击杀双倍计分。达到目标或时间耗尽时，最高分获胜，并列判平。

服务端控制台支持 `modes check`、`modes reload` 和 `modes active`。配置格式、热重载与版本兼容性见[模式包指南](docs/MODE_PACK.md)。

## 部署与运维

- 部署游戏服务端时保留可执行文件、运行库和 `data/` 目录。启动前检查[配置模板](data/server.cfg.example)，升级前备份运行配置和账号数据。
- 网关与服务端应使用同一版本。对外部署时由反向代理提供 HTTPS 与 WebSocket 转发。限制游戏 TCP 端口的访问范围，避免公开账号存档和管理接口。
- 使用独立静态站点时运行 `node tools/generators/publish_web_data.mjs`，将生成的 `build/web/data/` 发布到站点的 `/data/`。不要公开整个服务端数据目录。
- 使用 MySQL 时安装匹配的开发库和运行库，启用 `FLORRBT_WITH_MYSQL` 后重新构建。配置示例见 [Windows 部署配置](deploy/windows/server.cfg.example) 与[注册邀请码说明](docs/registration-invitations-20261205.md)。
- 控制台命令 `version` 显示当前版本，`perf worlds` 显示各世界的运行指标。Windows 可通过 `set gui_console 0` 关闭图形控制台。

## 测试

完整测试使用 `ci` 预设。Windows 配置时需要提供与上述构建相同的 vcpkg 工具链和目标平台参数。

```sh
cmake --preset ci -DFLORRBT_WITH_MYSQL=OFF
cmake --build --preset ci --parallel 3
ctest --preset ci --output-on-failure
```

更多测试命令与开发约定见[贡献指南](CONTRIBUTING.md)、[架构约束](INVARIANTS.md)和[工具索引](tools/README.md)。
