# FBT 与 florrio-world 的模拟架构对比

本文以 FBT 的 `04d47d0` 加本轮运动与计分改动、[florrio-world 的 a89e6d4](https://github.com/xcx0902/florrio-world/tree/a89e6d43c34d55172a472ac439376146afca3c15) 为对照。结论依据代码结构和 FBT 回归测试。没有运行两个项目的同负载性能对照，参考项目的实现也不能证明线上服务器的内部设计。

## 两条开发路径

| 开发任务 | FBT | 参考项目 | 建议 |
| --- | --- | --- | --- |
| 修改普通花瓣的手感 | C++ 行为、配置、槽位预测 | 行为目录、轨道计算和录像证据 | 共享运动函数和数据记录，保留稀有度、模组和特殊路径 |
| 增加同类生物 | 原型、属性工厂、控制器、客户端映射 | 生成身份表，行为表配置索敌、移动、技能 | 建立全量身份清单与可覆盖的参数层 |
| 引入独特技能 | 行为子类和明确生命周期 | 在已有能力类型和处理阶段扩充逻辑 | 保留 C++ 定义复杂行为的入口 |
| 搭建新房间玩法 | WorldController、GameSession、ModePack | WorldRouter 调度实例，WorldInstance 内有地图专用规则 | 继续分离比赛规则、场景和实体 |
| 复现移动异常 | 热重载保存状态，测试构建场景 | 移动命令回放和规范化状态摘要 | 在隔离测试宿主增加逐步输入和差异报告 |
| 扩展吞吐 | 固定阶段、空间索引、空世界休眠 | 世界任务调度和部分几何计算分块 | 先量化热点，纯读候选计算优先 |

## 1. 从改动一个花瓣看内容组织

FBT 通过[行为注册](../src/Server/Game/entities/petals/petal_behavior.cpp)连接原型与 C++ 行为，槽位负责生成、重装和回调。普通轨道有机会复用统一运动函数。以 Glass 为例，命中冷却仍由 Glass 自己维护，捕获和短暂保持都要遵守同一个资格判断。Jelly 写入外部冲量，Heavy 影响主动运动。相关边界见[运动说明](COMBAT_MOTION.md)。

参考项目的 [catalog_registry.hpp](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/catalog_registry.hpp) 将内容 ID、稳定名称和客户端 ID 关联起来。[行为加载器](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/behavior_catalog.cpp#L467)要求行为记录覆盖登记的身份，解析后按种类索引。新增全新技能仍需实现底层能力。能力枚举见 [behavior_types.hpp](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/behavior_types.hpp)。

FBT 已从运行时注册结果导出[只读清单](REPLAY_AND_RANDOM.md)，核对身份、代理、工厂绑定和图标文件。生物的行为逻辑和参数继续用 C++ 静态组合。增加新状态、时序或特殊碰撞可直接修改局部控制器，无需同步扩展行为枚举、配置语法和数据迁移。保留现有 ModePack 的比赛规则配置。

## 2. 一个模拟步中谁可以写状态

[FBT Tick](../src/Server/Game/gameworld_tick.cpp)由世界组织意图、力、移动、约束、环境、动作、接触和提交。槽位花瓣由所有者驱动，独立投射物进入世界调度。调整手感时要同时看槽位运动、无碰撞预测和实际位置残差，不能多积分一次。

参考项目的 [WorldInstance](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/world_instance.cpp#L234)按玩法系统推进，输入和击退后依次处理状态、花瓣、生物、投射物、接触、生命值和死亡。[PetalPass](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/petals/action.hpp#L36)在本步共享候选与待处理效果，碰撞和生命值处理有专门的阶段。一个系统内部的读写路径容易追踪，但许多操作仍可访问同一个 WorldInstance 的状态。

可借鉴的做法是明确每次批处理的输入、临时缓冲和提交边界。例如先采集已确认死亡事实，再由 [世界模块](../src/Server/Module/world_module_modes.cpp)交给 GameSession。观察历史可以被淘汰，计分事实必须保存到本步消费完毕。当前每步独立上限为 4096，超限取消对局并记录错误。一般伤害事件不能直接判胜。

### 文件边界与增量编译

在本次样本中，参考项目的 `world_instance.hpp` 有 913 行，`server/world` 下 32 个 .cpp 出现 `WorldInstance::`。FBT 的 `gameworld.h` 有 471 行，`src/Server/Game` 下 11 个 .cpp 出现 `CGameWorld::`。这是按文件文本统计的依赖线索，不能直接推算编译时间。两个项目都需要警惕将实现拆入多个文件后，仍然给所有实现开放同一份可变状态。

FBT 的 [expansion_petals.cpp](../src/Server/Game/entities/petals/expansion_petals.cpp) 已有 1430 行。优先把同一玩法的参数、命中处理和验证靠近，例如 Jelly 的冲量计算可以变成只接收数值的函数，命中回调继续检查归属和冷却。避免为每个花瓣新增通用基类。对比同一构建目录中只改一个能力实现和改公共头的重新编译单元数、耗时，再决定进一步拆分。

## 3. 身份、生命周期和跨世界

双方都用代际防止旧引用指向复用槽位。参考项目将 [Body 存储](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/sim/entity_store.hpp)与各类状态表分开，并通过 [LifeAuthority](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/sim/authority.hpp)检查连接和该次生命的控制权限。多张表带来同步清理成本。FBT 的实体由世界拥有，[跨世界迁移](../src/Server/Game/world_transition.cpp)会重建身份映射，失败时回滚。

建议增加迟到输入、旧角色控制权、跨世界后延迟效果的组合测试。性能优化先尝试在单一热点收集位置、半径、阵营、完整 Handle 的只读副本，测量复制开销。保留现有的世界所有权与代际模型。

## 4. 复现与性能验证

参考项目的 [RngStreams](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/core/rng.hpp)区分生态、战斗、效果和经济随机序列。具体调用仍需审计，按类别命名不能保证每个调用都隔离。[回放入口](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/sim/replay.cpp)覆盖移动控制权，[摘要](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/sim/state_digest.hpp)限定在相同可执行文件。它不能保证完整战斗在不同平台上逐位相同。

FBT 建议先用手工固定场景回放玩家输入，记录每步的目标 Handle、位置、速度、冲量、保持时间、伤害及分数。首次偏离时输出字段差异。验收包括相同输入重复运行、半途恢复后继续、目标销毁后 ID 复用、普通事件挤满观察队列。首批迁移范围和续局限制见[随机流归属](REPLAY_AND_RANDOM.md#随机流归属)。

[生物调度](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/mobs/ai.cpp#L128)在足够多槽位且启用调度器时分块计算几何可见性，使用前复查代际和位置。FBT 可以先单线程批量计算同类候选，记录各阶段 P50、P95、P99 耗时、候选数、临时分配与误判数。用同一输入比较逐步结果，在证实确有收益后再考虑工作线程。跨世界迁移、奖励、死亡、快照和网络发布保留现有提交顺序。

## 5. 建议实施顺序

1. 已接入静态内容清单与 CI 一致性检查。
2. 已接入固定输入的运动和吸附回放，下一步可增加仇恨场景。
3. 复活、传送和区域选择已按世界隔离随机流。迁移其余 AI 随机调用时继续使用静态 C++ 控制器。
4. 扩展 ModePack 的事件、条件和动作。用一个团队计分模式检验分权，补齐重载、旧档和同一步平局测试。
5. 以实际剖析结果决定是否引入临时数据表及并行只读任务。

以上是开发建议。当前模式包支持的语法和续局范围见[模式包指南](MODE_PACK.md)。
