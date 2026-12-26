# GameMode 裁决与宿主接入

第一阶段已在 FBS 实现并提供独立测试。入口为 [game_mode.h](../src/Server/Game/modes/game_mode.h)，实现见 [game_mode.cpp](../src/Server/Game/modes/game_mode.cpp)，可运行用法见 [test_game_mode.cpp](../tests/test_game_mode.cpp)。游戏分支 de81e71 已接入限时死亡竞赛和计时续局。个人计分目前只在 FBS 核心提供。

## 一个控制器，多个模式

接入数据包加载器后，作者可以写两个包，分别定义 60 秒和 180 秒的混战。它们都挂载已有的死亡竞赛控制器，地图沿用等待房的选择。房主选的是模式，世界控制器执行出生位置、装备限制和局部实体行为。比赛阶段、倒计时、胜负和结束条件由模式裁决。个人击杀计分由会话维护。队伍关系、复活资格和奖励策略尚未实现。后续数据包验收目标是只改包就能新增第二种时长，无需修改 C++、客户端枚举或控制器工厂。

[限时混战样例](examples/timed_ffa.json) 中的名称属于 FBT 适配层。FBS 核心不预装该控制器，也不硬编码这个模式。格式版本 format 与包修订 revision 独立。包以带命名空间的 id 标识，同一目录清单中重复 id 直接报错。示例不计算胜者，超时即回房。

## 权责与状态归属

下表包含宿主接入后的分工。第一阶段只实现 C++ 定义、会话与结束队列契约，使用测试宿主代替真实世界。

| 对象 | 职责 | 禁止事项 |
| --- | --- | --- |
| ModePack | 作者提供的静态数据，声明角色与控制器绑定、阶段和规则参数 | 不执行任意脚本、系统命令或网络请求 |
| GameMode | 加载时校验并编译的不可变定义，可供多局共享 | 不存放计时器、实体或玩家引用 |
| GameSession | 每局一份，持有定义版本、当前阶段、剩余模拟步数和结束请求状态 | 不拥有 World、Controller 或玩家，不以可复用的房间码标识实例 |
| World 模块 | 持有世界、房间拓扑与活跃局，按有代际的主世界句柄查局 | 不用裸指针跨帧绑定世界，不复制房间登记表 |
| World 与 IGameController | 仍由世界独占控制器，保留准备、激活、离场、替换和回收 | 不从模式层直接调用生命周期钩子 |
| Extension | 继续按原作用域和依赖顺序提供可选服务 | 不因模式切换重建全局服务，不新增隐式 Tick |

首版只支持一个 arena。等待房沿用已有控制器。以后增加多个世界角色时，每个角色绑定独立世界句柄，只有主世界能推进局时钟。等有第二个角色需求时再增加多世界配置。实体 AI 仍走 IController。

## 第一阶段的可执行契约

### 注册与开局

```cpp
// 在测试宿主函数内使用，包含 Server/Game/modes/game_mode.h
using namespace fbs::mode;
using namespace std::chrono_literals;
const std::string_view controllers[]{"fixture.arena"};
const SModePack packs[]{
    {"demo:duel", 1, "fixture.arena", {
        {"ready", 5000ms, ETimeout::NextPhase},
        {"play", 60000ms, ETimeout::FinishRound, EVictory::TwoObjectives}
    }}
};
CGameMode::Catalog catalog;
std::string error;
if (!CGameMode::Compile(packs, controllers, 50ms, catalog, error))
    throw std::invalid_argument(error); // 另需包含 <stdexcept>
CGameSession session(catalog.front(), SWorldHandle{7, 1});
```

1. 宿主提供允许绑定的控制器键。核心不创建控制器。Compile 只接受非空目录，包格式为 1，revision 为正，包 id 为 namespace:name。名称仅接受小写 ASCII 字母、数字、下划线和短横线。包 id 在目录内唯一，阶段 id 在包内唯一。校验失败返回 false 和字段诊断，保留原目录。成功时整体替换，运行中的局继续持有旧定义。
2. 阶段按数组顺序执行。非末阶段只允许 NextPhase，末阶段只允许 FinishRound。没有任意跳转字段，因此无法表达回边。正整数毫秒按固定模拟步长向上取整，编译时检查累计步数溢出。不要把分数毫秒截断后接入。每一步最多切换一次，新阶段从下一步开始消耗。
3. 每局新建一个不可复制的 CGameSession。空定义、零代际或保留的最大世界 ID 会抛出 std::invalid_argument。构造时只验证句柄形状，宿主仍需核对活跃世界实例和房间绑定。所有调用在模拟线程串行执行。

构造器第三个参数为已完成的模拟步数，第四个参数为 TScores。仅允许恢复尚未结束的单阶段 TimerOnly 或 ScoreRace。非空积分表要求已推进至少一步、每个角色非空且不超过 256 字节、积分为正且低于目标。宿主负责先校验定义版本、时长、步长与世界代际，不能通过回放历史 Tick 恢复进度。

### 模拟步与裁决

宿主把同一世界本步已提交的事实合成一个批次，在该步结束时调用一次 CompleteStep(source, step, facts)。局内步号从 1 连续递增。空批次同样推进。不能按事件逐个调用。错误世界、漏步、重放和未知事实分别通过 WrongWorld、WrongStep 或 InvalidFact 报告，均不消耗时间。宿主需处理错误并保留相应上下文。

| 规则 | 本步的世界事实 | 裁决 |
| --- | --- | --- |
| TimerOnly（默认） | 任意已知事实 | 仅按超时动作推进 |
| TwoObjectives | A 方唯一目标失守 | B 方获胜 |
| TwoObjectives | B 方唯一目标失守 | A 方获胜 |
| TwoObjectives | 两方目标同一步失守 | 平局，无关顺序和重复次数 |
| TwoObjectives | 没有目标失守 | 按超时动作推进 |

最后一步先检查目标事实，再处理超时。未启用计分的终局超时产生 TimeExpired，不推定胜者或平局。准备阶段的事实不带入后续阶段。世界控制器只报告 ObjectiveALost 或 ObjectiveBLost，保留必要的实体清理。A、B 是局内阵营，映射真实队伍由适配器负责。首版没有任意条件组合、多人排名或多世界同步。

### 击杀积分与限时胜负

最后一个阶段可以指定 ScoreRace，目标分为 1 到 1000000。达到目标或时间耗尽都会结算。只在有击杀时更新积分，只在终局遍历积分表。计分使用宿主提供的稳定角色标识，显示名、角色实体地址和连接编号都不能作为积分键。

```cpp
SPhase play{"play", 60s, ETimeout::FinishRound, EVictory::ScoreRace, 10};
// 每步提交一次。下例中 alice 与 bob 互相击败。
const SElimination batch[]{{"alice", "bob"}, {"bob", "alice"}};
const auto result = session.CompleteStep(arena, step, {}, batch);
```

- SElimination 的两个字符串视图只借用到 CompleteStep 返回。宿主负责确认归属、世界代际和真正死亡。一次最多 4096 条。自杀和无归属击败不计分。
- 同一步同一受害者最多给一分。同源重复去重，来源冲突返回 InvalidFact，时间与积分保持原值。新步再次击败同一角色可以再得分。
- 先合计整步再决定胜负。唯一最高分产生 Winner，决定中的 winner 是获胜角色标识。最高分相同或全场无人得分产生 Draw。即使多人同一步达到目标也按最终总分比较。最后一步的击杀参与比较。
- 规则测试见 [GameModeScoreRaceTimeoutAndResume 等用例](../tests/test_game_mode.cpp)。宿主应在队列接受后公布一次结果，不公开内部角色标识。核心不负责聊天、奖励或文件读写。

### 击杀加分规则

单阶段 ScoreRace 支持一个可选的 `SPhase::bonus`。例如 `SEliminationBonus{10s, 1}` 在最后 10 秒把每次有效击杀从 1 分提高到 2 分。条件按本步开始时剩余步数乘以固定步长判断，包含等于阈值的步。窗口至少一个模拟步且不超过阶段时长，加分范围为 1 到 100。去重与冲突检查发生在加分前，整步计分完毕后统一裁决。恢复时宿主必须使用原始规则及步长。

### 提交与重试

CompleteStep 返回 Decided 后，Decision() 固定记录世界句柄、结果和模拟步号，后续推进返回 Closed。由宿主在安全边界调用 SubmitFinish(boundary, queue)。边界号从 1 递增，与局内模拟步号独立。队列同步执行 TryEnqueue，必须检查完整句柄和当前房间归属，只能复制请求，不得在回调中释放会话。

- Accepted 表示宿主已接手，后续迁移重试归宿主。重复调用不会再次入队。
- Retry 只用于暂时不可用。保留原裁决，下一更大的边界号才可重投。无需再执行模拟步。
- Invalidated 代表目标永久失效，宿主应记录原因并清理会话。不得向复用数字 ID 的新世界投递。

以上保证限于单个存活的会话。进程崩溃后的恢复与奖励去重仍需持久化方案。宿主必须保证一个世界实例同一时间只有一个活跃裁决者。未来若允许原地重开同一实例，需要额外的局标识。

## 第二阶段的 FBT 接入点

游戏分支提供 [实际接入与快照说明](https://github.com/1001230021/FlorrBase/blob/de81e71/docs/GAME_MODE.md)。等待房通过 `round_seconds` 开启计时。世界模块按完整模拟步推进对局并沿用房间结束队列。计分接入还需要确认击杀归属、保存规则版本和积分、校验恢复数据。

宿主仅在 ScoreRace 阶段提交击杀。热身阶段传入击杀会返回 InvalidFact，宿主应过滤这些事件。测试 GameModeScoreRaceWarmupAndDeliveryAreIsolated 演示了切换阶段、拒绝过期世界事件以及重试结算。

## 验收与回归

前六项和修订替换使用独立测试宿主。旧快照与旧房间属于第二阶段验收。

| 场景 | 预期 |
| --- | --- |
| 50 ms 测试步，60 秒一局 | 第 1199 步仍在运行，第 1200 步只产生一次结束请求 |
| 两个房间使用同一个包，错开 10 步开局 | 第一局结束时第二局还剩 10 步 |
| 51 ms 阶段，50 ms 测试步 | 第二步末切换，第三步才消耗下一阶段的时间 |
| 已确认结束后继续推进 | 无再次投递，无重复回房 |
| 旧世界销毁后复用同一数字 ID | 旧请求无法影响新世界 |
| 缺失控制器、非法阶段动作、无效时长 | 编译时返回包名和具体字段，原目录保持不变 |
| 旧房间与旧快照 | 原控制器键、版本、Tick 次序与恢复结果不变 |
| 同包新修订生效 | 旧局按旧定义完成，新局加载新定义 |

后续按实际玩法逐项添加事件、条件、动作和局内变量。第二个样例建议用占点赛验证区域事件、队伍计分和阶段组合，再决定哪些能力值得进入公共接口。
