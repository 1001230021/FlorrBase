# 静态内容、模拟随机流与世界录像

## 静态内容检查

生物和花瓣继续由 C++ 静态注册。新增生物时，在共享枚举和名称表登记身份，在相应原型注册函数绑定属性工厂和原生控制器。行为差异留在控制器内部。专用生物需要有效的基础视觉代理。保持协议和存档使用的 ID 稳定。客户端枚举由已有生成器更新。

```powershell
node tools/generate_shared_ids.js --check
build/mode/Release/FlorrBt_Server.exe --content-manifest
node tools/ci/check_content_manifest.mjs build/mode/Release/FlorrBt_Server.exe
```

花瓣注册与配置参见[花瓣内容注册](PETAL_CONTENT.md)。使用 `--check-petals` 单独校验定义，使用 `tools/demo/world.mjs orbit` 导出 Basic、Heavy 和 Light 的同场录像。

清单在独立进程冻结两个注册表后按 ID 输出 JSON。每一行包含 kind、id、name、visual、reserved。只有 Disc 和 Gambler 允许保留无实现的身份。视觉代理必须指向已实现的原生生物。检查器同时核对客户端名称与 ID、全部稀有度对应的花瓣图标文件。它不启动服务器、不生成角色，也不验证每种生物的视觉效果。清单是构建产物，游戏不读取该文件。新增预留类型需同步更新检查器和测试。

## 随机流归属

[World RNG](../src/Server/Game/world_rng.h) 在每个 CGameWorld 内部持有五台独立的 mt19937。运行中由世界所在的模拟线程消费。测试可在开始前指定种子。正式服不公开种子或状态。

| 流 | 当前消费者 | 失败处理 |
| --- | --- | --- |
| respawn | 通用出生区和检查点落点 | 出生失败时与检查点栈一起回退 |
| transfer | 门选择目的世界，目标世界选择出口和落点 | 即时失败还原源和目标的相应序列。已入队的迁移保留抽样结果 |
| zone | 区域生成、初始朝向、随机体型和生命、蜈蚣节数、Titan 专属花瓣候选洗牌 | 玩家出生失败时和 respawn 一起回退 |
| ai | 漫游、换目标、横移、蜂群、部分召唤和巢穴行为 | 按行为实际执行顺序推进 |
| combat | 连锁闪电、幻觉分裂、信息爆发、部分投射物朝向与闪避 | 按战斗实际执行顺序推进 |

等待房出生使用 respawn。Mob PvP 和白蚁丘的随机布置使用 zone。Open 自然生成器继续持有独立的 spawn_rng。经济事务、凭证和 EOU 保持原有边界。新增行为显式传入引擎，禁止在同一表达式中依赖多个函数实参的求值顺序。

### 原型查询与真实生成

[MobSpawnRng](../src/Server/Game/entities/mob.cpp) 读取当前世界的 zone。石头、泡泡和叶片通过 CMobPrototype::SetVariableStats 注册属性。图鉴等只读路径使用区间中点，再执行原有品质和质量缩放。真正创建时才抽样，两个同种子世界可以独立复现。分节原型的 ResolveSegmentCount 只返回常规数量。蜈蚣装配时只抽一次，常规 9 节，0.1% 为 49 节。水蛭固定 9 节。网络快照从已装配的根获取实际数量，避免每次发送时重新抽取。添加随机原型时应覆盖预览不消耗随机数、同种子复现和存档恢复。

全局及旧区域存档段继续保留。脱离世界的构造、房间号与跨世界候选、EOU、掉落和账号经济仍各自沿用原逻辑。Open 自然生成器独立保存状态。只指定世界种子无法重演整局。变更前的存档可恢复，但升级后随机序列的消费顺序已改变。

### 热重载

每个世界可选的 simulation_rng 从 v1 升至 v2。v1 要求 version、respawn、transfer、zone，v2 额外要求 ai、combat。加载先验证字段、词数、范围、非零状态和规范编码，再在 RebuildDerivedData 恢复。v1 沿用新建世界的 AI 和战斗流，缺整个对象时保留全部初始化状态。缺少版本要求的任一字段、额外字段、未知版本或损坏引擎会拒绝恢复。旧二进制无法读取 v2，回退前需保留升级前快照。

引擎文本编码依赖标准库，跨标准库续局尚未验证。五台引擎通常共约 33 KiB 文本。序列化只发生于存取档。

## 世界录像

使用服务端控制台，先通过 perf worlds 确认目标 ID。以下例子录制世界 0，运行一段时间后按需标记和停止。

```text
perf worlds
demo start 0
demo status
demo mark
demo stop
```

文件保存在服务端工作目录的 demos 下。录制结束后再用播放器打开。

### 客户端回放

从登录页左上角的播放按钮进入，或启动 node tools/web_client_server.js 后打开 [本机回放页](http://127.0.0.1:8080/?demo)。选择本地文件即可，无需登录和启动游戏服务器。浏览器只从网关读取客户端和地图资源，录像留在本机。回放页使用独立页面生命周期，退出返回登录页。播放器会检查地图简称和尺寸。地图名称相同、尺寸相同的不同修订仍可能错位。

[回放适配器](../web/src/world_replay.js) 将帧转换成临时渲染实体。实体类型沿用网络编号，花瓣已经含偏移量。代数保留十进制字符串。实体被移除、代数变化或跨帧跳转时清理动作缓存。回放复用 game.js 的 drawInspectionEntities、场景分层、地图和密道绘制，跳过登录、网络 ACK 和输入预测。位置和朝向在相邻帧间插值，转角取最短弧。实体换代、类型变化、删除和超过 512 世界单位的跳变不插值。跟随面板显示录到的原始 HP。v1 没有最大生命、装备列表、完整技能状态、掉落花瓣编号、分节关系或全部视觉代理，无法精确复现这些细节。地图和部分环境动画使用客户端当前资源与时钟。需要核对原始墙线时使用离线播放器。

浏览器测试用 node tools/test_world_replay.mjs，默认生成含花瓣与 ID 复用的内存样片。可将原生 sample 生成的 garden.fbtdemo 作为第一个参数。设置 FBT_REPLAY_LOCAL=1 时使用运行中的本机网关。测试依赖项目的 Playwright 浏览器环境。

### 离线诊断回放

直接打开 [离线播放器](../tools/demo/world.html) 选择 .fbtdemo。空格播放或暂停，方向键逐帧，拖动时间轴跳转，滚轮缩放，拖动画布平移，点击实体跟随，点击标记返回指定时刻。可用下列命令生成包含录像的独立 HTML 或运行测试样片。输出文件必须尚不存在。

```powershell
$tests = "build/mode/Release/FlorrBt_RuntimeTests.exe"
node tools/demo/world.mjs sample $tests artifacts/demo-sample
node tools/demo/world.mjs view artifacts/demo-sample/garden.fbtdemo artifacts/replay.html
node tools/ci/check_world_demo.mjs $tests
```

### 采样与边界

参考 [DDNet 的 Demo 实现](https://github.com/ddnet/ddnet/blob/master/src/engine/shared/demo.cpp) 的快照差量、关键帧定位与时间标记。FBT 使用自己的格式。每个世界模块一次录一个世界实例。每次完整 Tick 结束后、会话裁决和跨世界延迟迁移前，采样全部未标记删除的实体，包括视野外实体。跳过零步、恢复和空世界被动步。以模拟时间计时。销毁目标世界、替换世界列表或关闭模块会结束录制。热重载后应重新开始。

[录制器](../src/Server/DevTools/world_demo.cpp) 保存静态墙形、地图标识、实体显示状态、地形改动和伤害反馈。录制不读取账号、聊天、背包或随机引擎。录像包含所有位置，分享前注意隐藏区域和战术信息。暂不包含完整技能事件流、闪电路径、音频、输入流和跨世界会话。离线诊断页仍显示初始墙线，动态地形请用客户端查看。无法从录像恢复服务器或重新推演战斗。

### 文件格式 v2

客户端兼容 v1 和 v2。新录像头版本为 2，每帧在步长后增加 [场景, 伤害列表]。关键帧或地形版本改变时写入完整的累计格子改动和移墙矩形，其余帧场景为 null。倒退时先还原目标场景不再覆盖的格子，再应用目标累计改动。

每个实体行在 v1 末尾增加 [生命比例, 护盾比例, 标志, 运行值, 表现动作, 状态, 归属, 分节, 苍白环境, 主槽]。引用保留代数，禁止按 ID 推断新旧实体关系。伤害使用反馈批次内新增量，手动跳转清除旧反馈，连续播放追赶最多补最近 21 帧。录像独立于网络和热重载快照。

### 文件格式 v1

每行一个 JSON 数组，UTF-8，换行结尾。[解码器](../web/src/world_demo_codec.js) 校验完整文件后才能跳转。

- 首行为 [FBT 字符串, 1, 世界 ID, 实例代数字符串, 地图名, 宽, 高, 墙数组]。每面墙保存闭合标记和连续坐标对。
- 帧为 [1, 关键帧标记, 步长秒, ...实体行]。首帧及此后每隔 100 帧保存全量。其他帧省略未变实体，单元素 [id] 删除实体。
- 实体行为 [id, 代数字符串, 家族, 网络类型, 投射物类型, 品质, 队伍, x, y, 半径, 生命, 朝向, flags]。低两位分别表示有朝向和死亡。同 ID 新代数替换旧对象，镜头停止跟随旧对象。代数使用字符串避免 JavaScript 精度丢失。
- [2, 已录帧数] 标记上一帧，同帧去重，最多 256 个。[3, 总帧数] 为结束行。无帧文件、缺尾、非法删除、重复 ID 和错误关键帧拒绝播放。
- 录制期间每步扫描实体并编码变化行，后台线程只写字节。待写队列上限 8 MiB，正文 128 MiB，最多 500000 帧。超限时停止并尝试封尾。停止需等待写盘，慢盘可能延迟该操作。未录制时不遍历实体、不创建写线程。大地图和长录像应单独评估内存与耗时。

## 单槽位轨道回归

单槽位测试使用 [CombatDemoOrbitTape](../tests/test_expansion_petals_server.cpp) 驱动真实花朵槽位和 Basic 行为。场景中有一个静止的 Beetle，固定种子控制其纵向偏移。花朵改变攻击、防御姿态，目标阵营发生两次切换。每步 50 ms，持续 200 步。场景隔离了伤害、墙体、AI 和网络，用于隔离运动数值偏差。

示例以 Windows Release 为例。Linux 将路径换为实际的 FlorrBt_RuntimeTests 可执行文件。若 Windows 找不到依赖 DLL，请将当前构建输出中的 tmj 与 curl 动态库目录添加到当前终端 PATH。

```powershell
$tests = "build/mode/Release/FlorrBt_RuntimeTests.exe"
node tools/demo/orbit.mjs record $tests artifacts/orbit-baseline
node tools/demo/orbit.mjs record $tests artifacts/orbit-current
node tools/demo/orbit.mjs compare artifacts/orbit-baseline/orbit.json artifacts/orbit-current/orbit.json
node tools/demo/orbit.mjs view artifacts/orbit-current/orbit.json artifacts/preview.html
node tools/ci/check_orbit_demo.mjs $tests
```

record 请使用新目录，工具拒绝覆盖已有轨迹或 HTML。打开生成的 orbit.html 即可离线播放。支持拖动时间轴、按空格暂停、方向键逐帧、0.25 到 2 倍速，点击捕获点可跳到开始追踪的帧。画面使用简化的诊断标记，位置和速度均来自 C++ 采样。第 0 帧为完成第一步后的状态。轨迹文件包含每帧的 14 个字段，含输入姿态、目标状态、花瓣位置和速度、理想点、目标坐标和半径、锁定标志与剩余保持时间。

compare 按帧逐字段精确比较，出现偏差时退出码为 1，输出首个不同字段、期待值、实际值、差值及上一帧。相同可执行文件重复录制应完全一致。跨平台浮点差异需结合数值回归的容差分析。CI 额外注入两处变化，验证报告只定位第一处。新增场景应固定输入、种子、步长和取样阶段，增加独立格式号，避免混用不同语义的录制。

## 客户端录像库

打开 `?demo` 时默认使用浏览器当前站点的私有目录 `Demos`。空目录显示随客户端附带的团队占点示例。点击「导入录像」复制一份到默认目录，同名文件不会被覆盖。站点数据清除后，私有目录与偏好也会清除，请自行保留源文件。

在支持目录句柄的浏览器和安全上下文中，点击「选择文件夹」一次即可切换到电脑上的普通目录。客户端在 IndexedDB 保存句柄，后续打开时先检查只读权限，失效时点击「允许读取」。点击「默认目录」取消绑定。其他浏览器可临时选择目录或打开单文件。目录扫描不上传录像，服务端的 `demos` 和开发机的 `artifacts/test-demos` 均不会被自动列出。

左侧按修改时间排列，选中后才解析该录像。封面取首个标记帧，没有标记时取 40% 处，使用客户端地图与渲染器绘制。原始 `world-编号-时间戳.fbtdemo` 文件名可推算录制时间，重命名后显示修改时间。录像没有记分聊天轨道，团队比赛计分以服务端断言为准。

运行 `node tools/demo/world.mjs control build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos` 生成占点验收录像和独立 HTML。生成器保留已有同名文件，重复生成请换空目录。

## 生物演示与密集快照

`node tools/demo/world.mjs mobs build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos` 录制 Beetle、Bee、普通和 Super Hornet 的 9 秒演示。两个标记对应两种 Hornet 入场。生成器不会覆盖已有文件。生物配置见[注册指南](MOB_CONTENT.md)。

世界录像包含完整世界。在线玩家只接收符合可见权限、视野、类别和字节预算的实体。用 `node tools/ci/check_dense_snapshot.mjs build/mode/Release/FlorrBt_RuntimeTests.exe` 让网页实际解码服务器打包的数据。

| 服务端配置 | 默认值 | 含义 |
| --- | ---: | --- |
| network_snapshot_packet_budget | 32768 | 选择实体时的完整快照字节预算 |
| network_snapshot_entity_budget | 1152 | 总实体预算 |
| network_snapshot_mob_budget | 896 | 生物候选数 |
| network_snapshot_projectile_budget | 1024 | 弹体候选数 |
| network_snapshot_misc_budget | 384 | 其他候选数 |

各上限共同生效。玩家自身、队伍等保底对象和环境附加字段会占空间，复杂实体可容纳的数量更少。旧 cfg 显式设置的值优先。客户端仍使用原快照格式。增量包可以减少实际传输量，服务端仍按完整快照估算可见集合。高密度场景的带宽、历史快照内存和客户端绘制成本会上升。慢连接仍受积压保护，超预算时仍会裁剪。

## 自定义 Builder 演示

使用 `node tools/demo/world.mjs builders build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos` 导出 160 帧录像。四种专用花瓣与 Epic、Legendary 幼体在同一世界中生成。配置与测试见[自定义原型 Builder](CONTENT_BUILDERS.md)。
