# FlorrBase 开发指引

本目录是 FBS 的 main 工作区，提供独立的 C++20 核心。完整游戏在同仓库 fbt 分支。先检查当前目录的 git status -sb 和 git worktree list，保留开发者已有修改。通用代码与回归测试在 main 开发，游戏专属控制器、网络和内容留在 fbt。移植前阅读目标分支的 AGENTS.md、ARCHITECTURE.md 和 INVARIANTS.md。不要整分支反向合并游戏代码。

## GameMode

先读 [设计与接入说明](docs/GAME_MODE.md)、[公共接口](src/Server/Game/modes/game_mode.h) 和 [测试宿主](tests/test_game_mode.cpp)。示例 JSON 只描述计划中的格式，当前入口为 C++ 的 SModePack。

- 世界报告局部事实，CGameSession 按共享的只读 CGameMode 定义统一裁决。宿主负责查验代际、入队和执行。接入模式的控制器不得自行宣布胜者、发奖或结束比赛。
- 每局单独持有进度。计分使用稳定角色标识，整步合计后再判断达标、超时和并列，宿主只在结束队列接受后公布结果。每个完整模拟步只交一次事实全集。禁止在单个实体死亡回调中提前裁决。保持步内顺序无关，禁止从墙钟时间或渲染帧推导局时钟。
- 继续使用带代际的 SWorldHandle。保持 Extension 工厂、服务、作用域、Tick 与卸载契约。不要把对局做成全局 Extension。
- 修改 World 所有权、生命周期、Tick、网络或快照契约前，说明兼容影响和验证方案，先获得确认。第一阶段没有改变 FBT 运行时。

## 验证与交接

按 [README](README.md) 从干净目录构建、运行完整 CTest。新增 .cpp 时同步更新 CMake 和 README 中的 g++ 命令。修改裁决规则时覆盖最后一步、事实乱序、重复与冲突、错误输入不推进、旧世界失效和结算重试。更新文档时明确已实现的行为、尚未接入的部分及测试结果。
