# 花瓣运动、击退与追击

[录制、逐帧回放和比较轨道](REPLAY_AND_RANDOM.md#录制与播放)

## 运动与预测

[通用花瓣行为](../src/Server/Game/entities/petals/behaviors/targeting.cpp)按槽位计算理想点，再决定是否追踪敌人。[运动函数](../src/Shared/orbit_motion.h)使用世界单位和秒，返回**下一个固定模拟步的平均速度**。位置只由原 Motion 阶段推进。不要在行为回调中再写一次位置，也不要把平均速度当作步末瞬时速度重复衰减。

- 玩家基础转速默认 2.5 rad/s。普通非玩家花朵保持原配置。天赋、不同姿态、等级和特殊花瓣仍可调整转速或轨道。
- 弹簧每毫秒保留 0.992 的速度，驱动力按距离平方除以 900 缩放，倍率限制为 0.01 到 5。跟随配置按原基础增益 16 归一化。单步驱动位移最多为剩余距离，惯性仍能造成越过目标的回摆。
- 槽位预测共享同一步的目标和增益，独立积分无碰撞轨迹。临时目标不跨步存活，网络快照继续发送原有预测值和残差。Plank、治疗曲线、独立投射物、Moon、分裂 Coral 等专用路径保留各自规则。
- 例子采用 50 ms 固定步长，初始静止，目标在 x = 30。第 1、3、5、10 步的位置约为 14.471、37.253、43.598、29.951。改变模拟步长会改变非线性轨迹，不能只比较第一步。

## 吸附

候选由理想轨道点到目标边缘的距离筛出，半径为 `max(0, 27 × sqrt(轨道半径 / 40) + 额外吸附距离)`。额外距离取最终属性与基础属性之差，包括 Lentil。按实际花瓣到目标边缘的距离择近，同距以较小实体 ID 决定。查找使用世界空间索引，包括大实体列表。

捕获开始时开启 200 ms 窗口，持续合格不会每帧重置窗口。窗口过期且仍合格时重新开始。没有新候选时可在剩余时间内继续追踪原目标，逐步校验完整 Handle、阵营、平面、可碰撞状态与免疫。Glass 命中冷却按目标隔离，Pearl 和 Grapes 不参与普通吸附。

## Jelly 和 Heavy

Jelly 以主人为原点，重合时回退到花瓣方向。基础冲量按稀有度取值，再乘以 `500 / max(10, 目标半径)²`。单次冲量和生物累计速度的上限均为 6000 世界单位每秒。生物在积分时独立衰减，静止锁定清除冲量，投射物沿用自己的速度与投掷状态。Heavy 的近距离减速仍直接作用于主动速度。普通身体碰撞继续按质量解算。

## 近战追击

普通近战保持原发现范围。越出有效保持距离后，`melee_chase_memory_seconds` 默认 1.5 秒，范围 0 至 60。最大追击距离由 `melee_chase_range_scale` 控制，默认 1.25，范围 1 至 2。回到范围内清零，换目标也清零。设为 0 秒或 1 倍距离可关闭宽限。死亡、阵营变化、挖掘、平面变化和视线检查仍然有效。Titan、Honey、无限视野及独立索敌控制器不额外扩大追击范围。

## 续局与回归

热重载可选字段为花瓣的 `orbit_hold`、生物的 `external_impulse` 和近战控制器的 `chase_elapsed`。旧快照缺失时按零恢复。计时器必须在各自范围内，冲量必须为有限二维数值。恢复前同时检查活动和挂起控制器。旧二进制无法还原新增状态。

运行 FlorrBt_RuntimeTests，分别传入 `OrbitMotion`、`JellyImpulse`、`MeleeMemory`、`PetalPrediction` 和 `WingSlotPrediction`。修改轨迹时同时检查无碰撞残差、重载前后、目标失效和大体积目标。

参数参考 [florrio-world 的轨道观测](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/petals/orbit.cpp)和 [Jelly 观测](https://github.com/xcx0902/florrio-world/blob/a89e6d43c34d55172a472ac439376146afca3c15/server/world/combat/hit_effects.cpp)。距离限制、追击参数、驱动上限和冲量上限是 FBT 的平衡选择。录像拟合不能证明线上服务端的实现。

## 推进、制导与槽位反馈

- Bubble 和 Magic Bubble 的花朵推进进入现有 external_impulse，按 0.992^(1000 dt) 保留速度。普通行走不积累推进，Moon 仍使用自身动量。该通道与其他外力叠加，热重载沿用原字段。
- Hornet 导弹转身前摇清空主动速度，发射后的后坐力、外部冲量和技能冲刺独立处理。
- Magic Missile 按当前槽位理论径向发射。即使重载副本仍在花心，阴阳列的方向也有效。普通导弹维持原行为。
- 动态槽仅显示相对轨道的偏移。预测不超过 250 ms，长度为 min(0.24 W, W/15 × ln(1+d/12))，W 是槽宽，d 是预测偏移长度。保持原方向，不参与战斗计算。

## 魔法花瓣的操作时机

### Magic Missile

导弹沿槽位径向离膛，初速度 180 世界单位/秒，每秒增加 600 世界单位/秒，寿命 4 秒。转向上限 3.2 rad/s，低速时适合背射回转，高速时需要提前瞄准。飞过指针后会继续回转。没有有效指针或与指针重合时保持航向。附近敌人不参与制导，碰撞和伤害仍由服务端判定。青色贴图按底边中点到弹尖的轴线校准。

1.2.6 起客户端与服务端须同步升级。0xf8 固定 24 字节，前 16 字节保留原移动轴顺序（13 为纵向，14 为横向），字节 15 的 bit 3 标记指针有效。偏移 16、20 为世界 X、Y 的小端 float32，绝对值上限 2²⁴，无指针时写零。客户端按原输入节拍用当前相机反投影，移动与指针共享序号和目标 Tick。控制器重置或热重载时清除临时指针，下一输入帧重新建立。

发射后固定装填 2 秒，跳过花瓣装填时长和计时速率的双重加速，缺蓝时仍需等候。20 TPS 下装填需 40 Tick，新副本下一 Tick 可行动，持续发射间隔为 41 Tick（2.05 秒）。单发基础伤害 210，单发基础耗蓝 5.4，沿用原稀有度缩放。命中时读取持有者最大魔力，除以导弹同稀有度的基础魔力容量得到 r，伤害乘以 1 + 0.5 × clamp(r − 1, 0, 2)。当前剩余蓝量只影响供弹。无持有者按 1 倍处理。

飞行 0–0.15 秒为 1 倍，线性升至第 1 秒的 6 倍，保持到 3.65 秒，随后线性衰减至 4 秒的 1 倍。命中倍率与容量倍率相乘，复用已有速度和 fired_lifetime 续局。客户端只读 runtime_value 中的 0–1 充能量，最多保留 16 个世界坐标，尾迹长度不超过约 260 ms，跳转或换代时清空。零充能时只绘制弹体，随倍率增长，纯青色尾迹逐渐变宽、变实，头部覆盖弹体，衰退时恢复原貌。

在空目录中用 `node tools/demo/world.mjs missile build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos` 生成 16 秒的背射、指针改向与停火回放。生成器保留已有同名文件。

### Magic Eye

按住防御立即触发连锁闪电，冷却 1 秒，持续防御时自动重复。每次消耗当前魔力的一半，伤害按实际消耗和稀有度计算。松开防御不施法。热重载恢复剩余冷却，客户端只显示原有青色眼缘。

运行 `FlorrBt_RuntimeTests.exe Magic` 验证导弹背射、加速、装填、充能和魔眼连续施法、冷却恢复。
## 高阶治疗成长

默认治疗倍率从 Mythic 的 243 开始，每升一个有效等级乘 3。Ultra 为 729，Super 为 2187，Eternal 和 Unique 同为 6561，Primordial 为 19683。Leaf、Yucca、Rose 和 Dahlia 沿用服务端的药效配置。Monstera、Starfish 和 Totem 使用完整稀有度倍率。Fang 按实际伤害的 35% 吸血，各阶一致。

Cutter 接触伤害、Root 护甲、Cotton 吸收量和 Broccoli 自身耐久保留原成长曲线。Broccoli 仍按自身耐久的固定比例治疗花瓣。

运行 "FlorrBt_RuntimeTests.exe HealingGrowthDemo" 检查高阶数值和实际回血。用 "node tools/demo/world.mjs healing build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos" 在空目标目录生成录像和离线预览。

## 服务端导弹负载回归

在 Release 构建中运行 `FlorrBt_RuntimeTests.exe MissileTickCost`。测试在花园中使用九槽普通魔法导弹和一槽史诗魔法叶，逐 Tick 补充法力，沿圆形轨迹瞄准。每种场景运行 400 个 50 ms 的模拟步，分别放置 0 和 256 个始终活动的 Epic Rock。计时覆盖 WorldModule 的 Tick，不包含输入构造、测试统计、网络发送、录像或浏览器渲染。输出为微秒，cost 是中位数，p95 是第 95 百分位数，阶段均值的顺序见 CGameWorld::ETickPhase。计时用于同机对照，CI 仅断言模拟负载与采样数。

`node tools/demo/world.mjs missile-load build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos` 单独录制无岩石场景，输出 20 秒的录像与预览。录像与测速分开运行，录制时关闭阶段采样。

碰撞事件按后进先出顺序提交。前两个待处理句柄由向量直接去重，额外句柄才进入哈希表。弹出后先解除去重，再提交视图，允许提交过程中的新事件再次调度同一实体。修改这一逻辑后运行 `CombatViewsDeduplicateNestedContactsAndAllowRequeue`。
