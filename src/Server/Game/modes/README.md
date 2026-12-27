# GameMode 与世界控制器开发规范

模式清单、依赖和部署见[数据包指南](../../../../docs/DATA_PACKS.md)。模式热重载只更新候选模式目录，实体原型和掉落在进程启动时确定。

目录、等待房恢复和活动局使用同一编译入口。新增规则请阅读[模式包维护入口](../../../../docs/MODE_PACK.md#维护入口)。计分局使用 GameplayEventStream 的 PendingDefeats，普通历史游标只用于观察。

通用模式核心在本目录的 [game_mode.h](game_mode.h)。阅读[裁决契约](../../../../docs/GAME_MODE.md)后再接入模式。下方控制器目录表相对于 [controllers](../controllers/) 目录。[Open 规则说明](OPEN.md)也迁入此处，源码仍在 [gamecontrollers](../gamecontrollers/)。

- 世界控制器管理局部实体、出生、地形和规则执行。绑定模式后只能报告事实，不能自行判胜、发奖或调用 FinishRoomGame。未迁移的旧玩法保留现有路径，禁止两个裁决者并行。
- CGameSession 按完整模拟步裁决。世界模块拥有会话和房间登记，核对代际后将终局交给既有回房队列。Extension 的工厂、作用域与 Tick 顺序保持原样。
- 新模式先在 FBS 验证通用语义，再在 FBT 增加宿主绑定、等待房参数与端到端测试。不要在实体 AI 工厂中注册房间规则。

### 第一个适配实例

从 [死斗参数](../controllers/deathmatch/deathmatch_controller.cpp)、[宿主绑定](../../Module/world_module_modes.cpp)、[房间模块](../../Module/world_module.cpp) 和[运行时测试](../../../../tests/runtime/test_timed_deathmatch.cpp) 阅读限时死斗。测试筛选词为 `TimedDeathmatch`。时长 0 不创建会话。编写新模式时保留既有控制器键，单独为模式定义 id 和修订。[模式包](../../../../docs/MODE_PACK.md)通过等待房应用。续局支持单阶段计时、个人积分和格式 2 团队赛。

### 团队规则接入

`PrepareTeamStep` 在原世界模拟前将会话分队写入实体。世界模拟后 `CompleteModeStep` 只提交在场玩家的位置分类、死亡和击杀事实。区域索引从 0 开始，-1 表示不占点，-2 表示死亡。会话负责阶段、队分、变量与复活计时，宿主执行复活和聊天广播。新规则需同步修改编译器、目录解析和序列化、Schema、快照校验和模式包文档。运行 `GameModeTeamControlPhasesVariablesAndDraw` 与 `ModePackTeamControlDemo` 验证时序与无目录续局。

## Controller 开发规范

新增或修改**世界玩法**时，把实现和专属辅助代码放在 `src/Server/Game/controllers/<name>/`。`<name>` 使用稳定键 `world_controller.<name>` 的后缀，不使用展示名或地图名。客户端对应目录见 [客户端说明](../../../../web/src/controllers/README.md)。

## 代码放在哪里

| 目录 | 内容 |
| --- | --- |
| `waiting/` | 等待房、房间配置及开局流程；主文件 `waiting_controller.h/.cpp` |
| `mutable_terrain/` | 可变地形玩法 |
| `pvp/` | PvP，现有类名 `CAntHelPvpController` 保留 |
| `ant_kingdom/` | EOU 玩法、团队、槽位代理；专属实体在 `entities/` |
| `deathmatch/` | 死斗玩法 |
| `sandbox/` | 沙盒权限与临时进度 |
| `mob_pvp/` | 生物乱斗及其配置解析 |
| `termite_mound/` | 白蚁巢子世界 |
| `shared/` | 至少两个玩法共用的规则，如 `CMatchRules` |
| `world_controller_factory.h/.cpp` | 世界玩法的稳定键、目录、别名与创建入口 |
| `../gamecontrollers/` | **Open 例外**：`opencontroller`、`open_*`、仅供 Open 刷怪使用的 `spawn_rules` |

本目录原有的 `melee_controller`、`player_controller`、`ghost_controller` 等是**实体 AI/输入控制器**，实现 [IController](../controller.h)，不是房间玩法。它们继续由 [controller_factory.h](../controller_factory.h) 注册。不要把世界玩法注册到这套 AI 工厂。

新玩法按下面的结构建目录；不要继续把附属玩法文件平铺到 `gamecontrollers/` 或 `Game/`：

```text
controllers/<name>/
  <name>_controller.h       # IGameController 实现和接口
  <name>_controller.cpp     # 生命周期与规则
  <name>_config.h/.cpp      # 有复杂配置时再拆
  entities/                # 仅该玩法使用的实体（按需）
```

文件和目录用 `snake_case`，新类用 `C<Name>Controller`，成员用 `m_` 前缀。既有类名、快照键、协议 ID、地图路径不因移动目录而改名。模式专属代码留在自己的目录；公共实体、协议、地形和扩展分别留在 `entities/`、`Shared/`、`systems/`、`extensions/`，通过接口调用。

## 最小格式与注册

世界玩法实现 [IGameController](../gamecontroller.h)。必需入口只有 `OnTick` 和 `SnapshotKey`，其余按需要覆盖：

```cpp
#pragma once
#include "../../gamecontroller.h"

class CExampleController final : public IGameController
{
  public:
    explicit CExampleController(const CControllerParams& params = {})
        : m_round_seconds(params.GetFloat("round_seconds", 120.f)) {}
    std::string_view SnapshotKey() const override { return "world_controller.example"; }
    void OnTick(CGameWorld& world, float dt) override;
  private:
    float m_round_seconds;
};
```

接入步骤：

1. 在 `world_controller_factory.h` 的 `world_controller_keys` 加稳定键，在 `.cpp` 的 `CreateWorldController` 加创建分支。
2. 需要出现在等待房时，加入 `map_declarations::kCreatableControllers`；需要命令简称时，更新 `ControllerKeyForName`。等待房自身不作为可创建玩法。
3. 新地图默认玩法/扩展在 `map_declarations::kMaps` 声明；可选地图目录由服务端扫描 `data/maps/`，无需把每张图都加入 `kMaps`。
4. 通过 `ParamSchema()` 声明参数；CMake 递归收集 `.cpp`，Visual Studio 还需更新 `FlorrBt.Server.vcxproj` 和 `.filters`。更新工具/测试里的源码路径。
5. 添加有意义的运行时回归，覆盖入场、离场、玩法切换、快照恢复以及该玩法特有规则。

## 常用接口与时机

| 接口 | 用途与约束 |
| --- | --- |
| `PrepareActivation(CWorldPreparation&, error)` | 申请 `RequireTerrain` / `RequireDigBoard`；准备阶段不修改活跃实体、不发包 |
| `OnActivate` / `OnDeactivate` | 激活资源绑定、退出清理；由世界统一调度 |
| `OnTick(world, dt)` | 在实体阶段之前执行规则，计时使用传入的秒数 `dt` |
| `OnTickCompleted(world)` | 世界 Tick 解锁后的工作，如需要在帧边界提交的操作 |
| `SelectPlayerSpawn` / `OnPlayerEntityReady` | 返回可选出生点、初始化队伍或配装；空出生点交回通用流程 |
| `ValidatePlayerTransition` | 只读预检；可拒绝迁移。Arrival/Departure committed 回调只通知，不能否决、重入迁移或销毁事务参与者 |
| `WritePlayerScene` | Welcome 暂存后通过受限 `IPlayerSceneWriter` 写地图增量，不自行提前广播 |
| `OnMobDefeated` / `OnEntityRemoved` | 击败结算与移除清理；两者含义不同，普通离场不算击败 |
| `SnapshotVersion` / `CaptureSnapshot` / `RestoreSnapshot` / `ResolveReferences` | 版本化保存状态；世界恢复完成后解析实体和世界引用 |

参数用 [CControllerParams](../controller_params.h) 的 `Contains`、`GetInt/GetFloat/GetBool/Get` 读取。`SControllerParamInfo` 声明键、类型、描述、校验、范围/步长和控件类型；`config_default` 是已注册配置项名。构造器同时检查参数组合，非法参数抛 `std::invalid_argument`，由工厂统一拒绝。需要暴露全局默认配置时，在 `Shared/game_config.h` 注册。

权限和边界按需覆盖 `RoomAccessPolicy`、`SelectableRoomMaps`、`AllowsMapPortals`、`RetainsWaitingRoom`、`RoomRestartParams`、`LocksPetalLoadout`、`CanEquipPetalType/CanUnequipPetalType`。临时模式用 `UsesIsolatedProgress` 及已有进度作用域，不能修改登录身份来切换临时背包。

## 有用的方法

| 来源 | 方法 |
| --- | --- |
| `CGameWorld` | `InsertEntity(unique_ptr)`、`ResolveEntity(handle)`、`ForEachEntityInEdgeRange`、`FindClosestEntityByEdge` |
| `CGameWorld` | `GetMap()`、`Terrain()`、`NearestUnblockedPosition`、`SetController`（检查提交结果） |
| `CGameWorld` | `GameplayEvents().ReadAfter()` 读取已提交玩法事实；`Interactions()` 注册/执行交互，详见 [systems 规范](../systems/README.md) |
| `CGameContext::PlayerUpdates()` | `QueueOwnerStateUpdate`、`QueueInventoryUpdate` |
| `CGameContext::Worlds()` | `DeferWorldTransfer`、`FinishRoomGame`、`RequestCloseMountedWorld` |
| `CGameContext::WorldEffects()` / `Scenes()` | 带来源世界的地图/特效广播，以及规则、状态变化通知 |

实体由 World 所有，延迟引用保存完整 `SEntityHandle` / 世界身份，不把裸指针写入存档。范围查询后仍需检查 `SharesPlane`、阵营、存活和可见性。跨世界迁移走现有事务接口。

复用刷怪/奖励时组合 `COpenWorldRules`；复用对战角色与配装规则时组合 `CMatchRules`；天气、聊天等通用扩展放 `extensions/`。不要复制 Open 整套逻辑或在全局网络入口堆放模式分支。

长期角色位置走 `CCharacterService`，不要在 controller 私有字段中保存唯一的正式角色进度。正式奖励优先使用服务端 `GrantReward` 序列与提交确认；NPC 交互 Provider 自己负责业务事务和请求去重，`GameplayEvents` 的内存历史不替代持久回执。

目录检查：`node tools/test_controller_layout.mjs`。构建与验证请使用当前 CMake/MSBuild 配置，并运行对应玩法的 `FlorrBt_RuntimeTests` 筛选用例。

## 死亡竞赛的计分接入

等待房通过 round_seconds 和 score_limit 组合限时与积分规则。控制器校验参数，世界模块按完整模拟步消费 SPlayerDefeated。积分和胜者属于 GameSession。禁止在控制器重复计分或直接判胜。接入示例、快照版本和测试命令见[裁决契约](../../../../docs/GAME_MODE.md#开启计分)。
