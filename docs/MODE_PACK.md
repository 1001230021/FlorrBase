# 死亡竞赛模式包

目录、依赖和原型继承见[数据包指南](DATA_PACKS.md)。

模式覆盖包需要直接依赖目标模式所属包，每层提高模式 revision。phases 数组整项替换。详见[覆盖与回滚](DATA_PACKS.md#独立平衡包)。

使用 `packs inspect modes garden:score_race` 检查磁盘配置。用 `modes list` 核对当前加载版本，用 `modes active` 核对已开局会话。详见[数据包调试命令](DATA_PACKS.md#管理与调试命令)。

启用集合改变后请先重启再重载模式。在线 `packs diff` 使用最后一次成功发布的模式内容，校验失败或被拒绝的重载不会更新基准。

## 试跑

从服务器工作目录启动，确保 `data/packs/garden/modes/` 可读。服务端控制台输入 `modes list` 查看目录。死亡竞赛等待房内输入下面的聊天命令。

```text
/modes
/setting mode_pack garden:score_race
/start
```

每页 5 条，输入 `/modes 2` 翻页。选包沿用等待房编辑权限和开局锁定。第一个示例为 60 秒、10 次击杀。要切换到不计分的限时局，下一局开始前选择 `garden:timed_ffa`，目标分会同时清零。

选择时等待房固定一份只读模式定义，同时写入 `round_seconds` 和 `score_limit`。重载不改变已选房间。手动提交这两个字段中的任一个，即使数值相同，也会解除模式绑定，转为自定义规则。失败的变更保留原选择。再次选择才能应用新修订。

## 团队占点赛

房主在死亡竞赛等待房按顺序执行以下命令。地图决定客户端画出的圆圈，服务端以[规则包](../data/packs/garden/modes/control.json)为准。不要把该示例与其他地图混用。

```text
/setting map data/maps/control.tmj
/setting mode_pack garden:control
/start
```

准备 10 秒，可以移动和战斗，不计分。随后争夺 120 秒。每秒末按存活玩家中心检测西、中、东三个圆，每个独占区域给本队加 1 分。空点和两队同时在场的点不计分。同队多人不叠加。每步结算全部区域后才判胜，先到 60 或超时高分获胜，同分平局。死亡后普通手动复活锁定，5 秒后原地自动复活。系统聊天报告队伍、阶段、剩余时间和比分。

### 格式 2

- 两队，`teams.count` 为 2。复活延迟 1000 到 60000 毫秒，需能被模拟步长整除，步长还必须整除一秒。1 至 8 个不相交也不相切的圆，使用世界坐标。地图 `control_points` 对象层使用对应圆的外接矩形，CI 核对示例坐标。
- 2 至 8 个顺序阶段，阶段为整秒，总时长最多一天。非末阶段超时执行 `next_phase`，末阶段为 `team_score` 并执行 `finish_round`。每阶段最多 16 条规则，不允许循环、脚本或动态变量名。
- `variables.round` 和 `variables.player` 各最多 16 个整数，名称最多 32 字符。值限制在正负一百万之间，累加到边界后饱和。个人变量归击杀者，复活或切阶段保留。
- 每步先处理阶段首步的 `phase_start`，再按被击杀者去重处理敌方击杀 `player_defeated`。整秒末触发 `second`，随后按声明顺序对各独占区触发 `zone_held`。条件读取前序动作执行后的值。
- 每条规则包含 `when`、`if`、`then`。条件为空对象时无门槛。可组合 `zone`、步开始时的 `remaining_ms_lte`、`round_gte` 与 `player_gte`。后两者使用 `variable` 和 `value`。区名只可用于占点事件，个人条件和个人动作只可用于击杀。
- 动作 `set_round`、`add_round`、`set_player`、`add_player` 需要已声明的变量与整数值。`add_team_score` 仅在末阶段的占点或击杀事件生效，每次 1 到 100 分。未知字段、无效引用与不匹配的动作在装载时拒绝。

## 格式 1 的事件、条件和动作

在死亡竞赛等待房输入 `/setting mode_pack garden:final_sprint`，然后 `/start`。随包的[冲刺赛](../data/packs/garden/modes/final_sprint.json)时长 60 秒，目标 10 分，最后 10 秒每次有效击杀得 2 分。以下字段位于 `phases[0]`。

```json
{
  "rules": [{
    "when": "player_defeated",
    "if": { "remaining_ms_lte": 10000 },
    "then": { "action": "add_score", "target": "attacker", "value": 1 }
  }]
}
```

当前只实现这一种可选规则，要求 `victory.type` 为 `score_race`。value 是基础 1 分以外的额外分数，范围 1 至 100。窗口以本步开始时剩余的模拟时间判断，最小为一个固定步长，最大为阶段时长。事件先按受害者去重，所有得分同时参与本步裁决。修改窗口或加分也要递增 revision。JSON 在加载时转成强类型规则，无击杀的模拟步不执行加分条件。

## 增加一个 90 秒的玩法

复制 [score_race.json](../data/packs/garden/modes/score_race.json) 到同目录的 `sprint.json`。改为唯一的 `id`，例如 `garden:sprint`，将 `duration_ms` 设为 90000。需要纯计时就删除整个 `victory` 字段。控制台执行以下命令。

| 命令 | 用途 |
| --- | --- |
| `modes check` | 在目录副本中编译所有文件，检查字段、控制器、重复 ID 和修订号，不发布 |
| `modes reload` | 校验成功后整体替换，失败则保留上次目录 |
| `modes list` | 列出当前加载的 ID、修订号、时长和目标分 |
| `modes active` | 按房间查看运行中的内部规则、剩余模拟步、最高分和目标分 |

在等待房用 `/setting mode_pack garden:sprint` 验证新包。后续修改同一个 ID 的时长或目标分时，递增 revision。版本检查只针对当前进程已加载的同名包，删除后再添加或重启不会保留修订历史。

## 离线与 CI 校验

`FlorrBt_Server --check-modes` 校验默认目录。可传入目录，例如 `FlorrBt_Server --check-modes ./my-packs`，显式路径按命令所在目录解析。成功返回 0，校验失败返回 1，参数错误返回 2。程序不会启动房间、监听网络或初始化账号存储。离线校验使用服务器编译默认步长（当前 50 ms），不加载部署配置或运行中的版本。若部署覆盖了 server_fixed_dt，传入同样的整数毫秒数，例如 `FlorrBt_Server --check-modes ./my-packs 20`。计分窗口至少为一个模拟步，CI 和部署必须使用相同步长。上线前再执行 `modes check` 核对当前目录与服务端已有修订是否兼容。

CTest 的 `mode_pack_files` 使用服务器可执行文件校验随包数据。只构建了运行时测试时，请先构建 FlorrBt_Server 再执行本项。发布前 CI 还会在独立目录运行 `node tools/ci/check_mode_packs.mjs <服务端路径> <模式目录>`，验证打包产物、文件大小边界、重复键、非法类型和退出码。

## 格式约束

[编辑器 Schema](mode_pack.schema.json) 可在编辑器中关联 `data/packs/garden/modes/*.json`。文件正文不允许额外字段，包括 `$schema`。请使用 UTF-8 无 BOM 和十进制整数，Jansson 拒绝重复键、浮点时长和数字字符串。生产校验以 `modes check` 为准。

- 目录只读顶层小写扩展名 `.json` 的常规文件。每个文件不超过 64 KiB，目录 1 至 256 个包。请把草稿放在目录外。缺少目录、空目录或初次加载失败时，服务器记录警告，手动房间仍可用。
- `format` 为 1 或 2。ID 长度不超过 128 字节，命名空间和名称以一个冒号分隔，各自仅接受小写字母、数字、下划线和连字符。`fbt:timed_deathmatch` 保留。revision 为 1 至 2147483647。
- 格式 1 仅接入 `world_controller.deathmatch` 和一个 `play` 阶段。时长为 1000 至 86400000 的整千毫秒，超时动作为 `finish_round`。可选 `victory.type` 为 `score_race`，目标 1 至 1000000。
- 部署者控制文件，玩家只能选择已注册 ID。没有按玩家输入拼接文件路径。加载与检查在启动或控制台命令时同步执行，大目录可能让当前帧变长，请在低负载时重载。
- 不要把任意条件、动作或多阶段写入首版包。扩展规则前先定义会话状态与续局契约，再扩展解析、Schema、宿主和回归用例。

## 热重载与快照

- 等待房选包后写入控制器快照 v2，封存规范化的 `mode_pack` 和 `mode_step_ms`。未选包时保留控制器 v1。开局共享已编译定义。
- `world_topology` v6 新增格式 2 的冻结定义、局内变量、分队名册、个人变量和剩余复活步数。队分使用 A、B 键。阶段由累计步数确定，恢复不重放事件。目录缺失可续局，非法队号、变量、分数或与等待房不一致的定义拒绝恢复。读取兼容旧版，回退旧程序请保留旧快照。
- v5 起记录包 ID、修订、`pack_format`、时长、步长、进度和计分状态。选用冲刺规则时同时记录 bonus_window_ms 和 bonus_points，恢复时与等待房规则比对。手动房间没有 pack_format，沿用内部模式 ID 和修订。包修订号不决定是否计分。
- 恢复时在替换世界前验证规则、等待房参数和活动局标识。重启时不要求原文件仍在目录，禁止用新目录覆盖已冻结规则。v1 至 v4 拓扑继续按原参数恢复，不猜测来源。回滚旧服务端需配套旧快照。

## 维护入口

目录加载、等待房解码和活动局恢复共用 `CModeCatalog::Compile`。规则的语义由 `SModePack` 及其阶段定义，不能通过手动挑选字段判断修订相等。拓扑 v3 至 v5 仍保留紧凑字段，由 `SModeProgress::Pack()` 转回同一个类型，再与等待房冻结定义做全量比较。手动房间保留原有修订和格式标记。

新增语义时先更新定义和编译约束，再补齐 JSON 编解码、拓扑映射、Schema 和不依赖磁盘的续局测试。校验时覆盖旧快照和同修订不同内容。若宿主无法无损表达新规则，应在装载阶段拒绝。

[目录加载器](../src/Server/Game/modes/mode_catalog.cpp) 使用 FBT 现有 Jansson，交给 FBS 的 CGameMode::Compile 检查模式语义。世界模块持有编译结果，等待房通过只读查询访问。解析和目录遍历不进入模拟 Tick。控制台查询活动局时会生成一次拓扑快照，避免按帧轮询。

运行 [ModePack 专项测试](../tests/runtime/test_mode_catalog.cpp) 时传入筛选词 `ModePack`，同时回归 `Deathmatch` 和 `GameMode`。测试包含非法输入、旧目录保留、修订替换、旧实例隔离、等待房权限、开局锁定和恢复后达标回房。
