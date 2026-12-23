# 死亡竞赛模式包

## 试跑

从服务器工作目录启动，确保 `data/modes/` 可读。服务端控制台输入 `modes list` 查看目录。死亡竞赛等待房内输入下面的聊天命令。

```text
/modes
/setting mode_pack garden:score_race
/start
```

每页 5 条，输入 `/modes 2` 翻页。选包沿用等待房编辑权限和开局锁定。第一个示例为 60 秒、10 次击杀。要切换到不计分的限时局，下一局开始前选择 `garden:timed_ffa`，目标分会同时清零。

首版把包当作参数预设。选择时一次写入 `round_seconds` 和 `score_limit`，随后可以手调。已选房间保留原值，改包后重新选择才会应用新值。局内沿用 `fbt:timed_deathmatch` 与 v4 拓扑快照。续局无需读取原文件，快照没有来源包标识。包的修订号与内部计时规则的修订号相互独立。

## 增加一个 90 秒的玩法

复制 [score_race.json](../data/modes/score_race.json) 到同目录的 `sprint.json`。改为唯一的 `id`，例如 `garden:sprint`，将 `duration_ms` 设为 90000。需要纯计时就删除整个 `victory` 字段。控制台执行以下命令。

| 命令 | 用途 |
| --- | --- |
| `modes check` | 在目录副本中编译所有文件，检查字段、控制器、重复 ID 和修订号，不发布 |
| `modes reload` | 校验成功后整体替换，失败则保留上次目录 |
| `modes list` | 列出当前加载的 ID、修订号、时长和目标分 |
| `modes active` | 按房间查看运行中的内部规则、剩余模拟步、最高分和目标分 |

在等待房用 `/setting mode_pack garden:sprint` 验证新包。后续修改同一个 ID 的时长或目标分时，递增 revision。版本检查只针对当前进程已加载的同名包，删除后再添加或重启不会保留修订历史。

## 格式约束

[编辑器 Schema](mode_pack.schema.json) 可在编辑器中关联 `data/modes/*.json`。文件正文不允许额外字段，包括 `$schema`。请使用 UTF-8 无 BOM 和十进制整数，Jansson 拒绝重复键、浮点时长和数字字符串。生产校验以 `modes check` 为准。

- 目录只读顶层小写扩展名 `.json` 的常规文件。每个文件不超过 64 KiB，目录 1 至 256 个包。请把草稿放在目录外。缺少目录、空目录或初次加载失败时，服务器记录警告，手动房间仍可用。
- `format` 固定为 1。ID 长度不超过 128 字节，命名空间和名称以一个冒号分隔，各自仅接受小写字母、数字、下划线和连字符。`fbt:timed_deathmatch` 保留。revision 为 1 至 2147483647。
- 宿主仅接入 `world_controller.deathmatch` 和一个 `play` 阶段。时长为 1000 至 86400000 的整千毫秒，超时动作为 `finish_round`。可选 `victory.type` 为 `score_race`，目标 1 至 1000000。
- 部署者控制文件，玩家只能选择已注册 ID。没有按玩家输入拼接文件路径。加载与检查在启动或控制台命令时同步执行，大目录可能让当前帧变长，请在低负载时重载。
- 不要把任意条件、动作或多阶段写入首版包。扩展规则前先定义会话状态与续局契约，再扩展解析、Schema、宿主和回归用例。

## 维护入口

[目录加载器](../src/Server/Game/modes/mode_catalog.cpp) 使用 FBT 现有 Jansson，交给 FBS 的 CGameMode::Compile 检查模式语义。世界模块持有编译结果，等待房通过只读查询访问。解析和目录遍历不进入模拟 Tick。控制台查询活动局时会生成一次拓扑快照，避免按帧轮询。

运行 [ModePack 专项测试](../tests/runtime/test_mode_catalog.cpp) 时传入筛选词 `ModePack`，同时回归 `Deathmatch` 和 `GameMode`。测试包含非法输入、旧目录保留、修订替换、旧实例隔离、等待房权限、开局锁定和恢复后达标回房。
