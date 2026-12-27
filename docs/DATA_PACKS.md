# 服务端数据包

## 部署和迁移

从服务端工作目录运行以下命令。显式路径指向包含多个命名空间的根目录。

```powershell
build/mode/Release/FlorrBt_Server.exe --check-packs data/packs
node tools/ci/check_packs.mjs build/mode/Release/FlorrBt_Server.exe data/packs
```

第一条检查清单、依赖、继承、具体原型、掉落和模式。第二条使用随仓库发布的包在临时目录运行回归。可追加一个不存在的目录作为最后一个参数，导出包含跨包继承、不同优先级和同级协作的示例。

- [base](../data/packs/base/pack.json) 提供 [花瓣](PETAL_CONTENT.md)、[生物与掉落](MOB_CONTENT.md) 和 [Builder](CONTENT_BUILDERS.md)。[garden](../data/packs/garden/pack.json) 提供[模式](MODE_PACK.md)。
- 仅当 `data/packs` 不存在时才读取旧目录 `data/content` 和 `data/modes`。升级前备份自定义数据，将旧内容文件移入 base，将模式按 ID 的前缀移入对应包的 modes 子目录，更新清单并运行整包检查。两个目录体系不会叠加。
- 原型及掉落随进程启动加载。更改它们或依赖关系后重启服务端，续局时保留对应版本。`modes check` 和 `modes reload` 重新检查清单和模式，只更新模式目录。修改模式规则仍需提高模式自己的 revision。已开局的规则保持冻结。
- `--check-petals 文件`、`--check-mobs 目录` 和 `--check-modes 目录` 继续支持独立旧格式。它们不解析跨文件继承。检查新包时使用 `--check-packs`。

## 管理与调试命令

控制台输入 `packs help` 查看用法，输入 `packs ` 后按 Tab 补全子命令。命令按请求读取工作目录下的 `data/packs`。输出中的 disk 指磁盘候选配置，可能与当前进程、冻结对局不同。所有查询均不发布原型，不重载模式。变更启用集合的命令只写本地选择文件。没有新目录的旧部署请先迁移。

| 服务端控制台 | 用途 |
|---|---|
| `packs list` 或 `packs` | 按实际加载顺序列出包、版本、优先级和声明的内容 |
| `packs inspect base` | 查看清单路径、直接依赖的最低版本和直接依赖它的包 |
| `packs tree` | 从没有上游使用者的顶层包向下展开依赖，重复子树标记为 shared |
| `packs tree garden` | 仅展开 garden 及其依赖。每行 r 后是已安装版本，requires>= 后是父包要求的最低版本 |
| `packs inspect mobs base:beetle` | 查看展开后的具体生物 JSON、覆盖顺序和最终字段来源 |
| `packs inspect petals base:missile` | 查看具体花瓣及其 Builder 参数 |
| `packs inspect mob_drops base:beetle` | 查看该生物的掉落表 |
| `packs inspect modes garden:score_race` | 查看磁盘上的最终模式定义。已加载模式和已开局会话分别使用 `modes list` 和 `modes active` |
| `packs conflicts` | 汇总最多 100 项同优先级写入冲突。无此类冲突时再执行整包校验 |
| `packs export` | 整包校验成功后写入独立的 `artifacts/pack-exports/<时间戳>/effective.json`，已有目录不会被覆盖 |

清单、依赖和排序检查失败时先按首条错误修复。清单有效而内容有误时仍可使用 list、tree 和按包名 inspect。条目查询要求种类和完整 ID，只显示具体 JSON 条目。遇到覆盖冲突时，先运行 conflicts，按目标字段路径和双方来源修改文件，再执行整包检查。其他错误如未知 ID、非法数值和循环继承会按校验顺序报告首项。

### 离线检查与导出

无需启动服务端或连接数据库。控制台输出最多 100 行，每行最多 512 字节。批量检查、大型目录或需要完整输出时优先使用离线命令。在线命令同步读取磁盘，应避免在高负载对局中频繁执行。

```powershell
$server = "build/mode/Release/FlorrBt_Server.exe"
& $server --packs tree garden
& $server --packs inspect mobs base:beetle
& $server --packs --root data/packs conflicts
$config = & $server --packs --root data/packs export
if ($LASTEXITCODE -eq 0) { $config | Set-Content -Encoding utf8 effective.json }
```

`--root` 只用于离线命令，路径直接指向包含各命名空间的目录。失败返回非零退出码，诊断写入标准错误。离线 export 成功时标准输出只包含 JSON。使用新文件名保存，避免覆盖本地数据。

导出 format 1 包含 source、load_order、petals、mobs、mob_drops、modes 和 static_defaults。继承与覆盖已展开，模板和继承元数据已移除。static_defaults 按显示名列出已开放但本次回退至原生默认值的花瓣和生物槽位。未配置的 C++ 内部默认参数、纯代码注册表、派生掉落、账号和服务器 cfg 不在导出范围。文件用于排查与版本对比，不可直接用作启动包或续局快照。导出上限 32 MiB。

## 启用管理与配置预设

控制台输入下表中的命令，离线时将开头的 `packs` 替换为 `FlorrBt_Server --packs`。使用自定义目录时写作 `FlorrBt_Server --packs --root <目录> validate`。

| 命令 | 作用 |
|---|---|
| `packs list` | 按加载顺序列出启用包，末尾列出带 disabled 标记的停用包 |
| `packs enable <包名>` | 启用已安装的包。先启用它所依赖的包 |
| `packs disable <包名>` | 停用包并保留文件。先停用直接依赖它的包 |
| `packs preset save <名称>` | 保存当前磁盘选择，不覆盖已有名称 |
| `packs preset list` | 列出预设与成员，matches 表示与当前磁盘选择一致 |
| `packs preset use <名称>` | 校验整个预设，通过后一次切换所有成员 |
| `packs preset delete <名称>` | 删除命名预设，不删除内容文件，不改变已选成员 |
| `packs validate [预设名]` | 预检所选清单、依赖、继承、覆盖、具体原型、Builder、掉落概率及模式规则，输出指纹 |
| `packs diff` | 在线比较本进程启动时的原生内容及最近一次成功发布的模式与磁盘候选 |
| `packs diff <预设名>` | 比较指定预设与当前磁盘候选，支持离线使用。箭头从预设指向当前选择 |
| `packs fingerprint [预设名]` | 输出磁盘选择或预设的有效内容指纹 |
| `packs fingerprint --loaded` | 在控制台输出本次加载基准的指纹，可与磁盘候选直接比较 |

### 切换示例

假设已经安装 base、garden 和可选的 balance，三者都已启用。

```text
packs preset save balanced
packs disable balance
packs preset save vanilla
packs diff balanced
packs validate balanced
packs preset use balanced
packs fingerprint
```

未创建本地选择文件时，默认启用全部已安装的包。首次成功保存选择或预设后，[本地选择文件](pack_selection.schema.json) `data/packs/.selection.json` 记录明确的启用集合。新增目录需要显式 enable。允许空集合，此时走静态默认注册且没有数据包模式。即使包被停用，根目录中仍应使用合法的目录名称。只校验已选择包的清单和内容。停用不会删除数据。旧部署无 packs 目录时仍走旧路径。

预设只保存包名集合，最多 12 组，每组最多 64 个包。名称规则与命名空间相同。修改 JSON 后所有引用该包的预设都会看到新内容。如需复现旧数值，请同时保存导出文件和对应 Git 版本。选择文件、写锁和临时文件已加入 .gitignore。不要将本地选择文件复制到公共发布包。

编辑时先取得目录写锁，重新读取磁盘配置并预检候选，最后原子替换选择文件。失败时保留原配置。若进程异常退出留下 `.selection.lock` 或 `.selection.json.tmp`，请先确认没有正在写入的进程，再备份并移走残留项。不要在写入过程中手工编辑文件。切换启用集合后需要重启进程。当前进程保持原有注册和会话，启用集合不一致时拒绝单独重载模式。

### 差异和指纹范围

diff 按具体原型 ID 和字段路径报告变化，数组按索引比较，最多展示 200 处。控制台仍有 100 行显示上限。在线基准来自冻结的原生注册输入和成功发布的模式目录，不包含正在运行的房间各自冻结的旧规则。离线进程没有已加载基准，需指定预设。预检只检查数据包可编译性，不模拟账号、地图加载或完整对局。未使用模板的行为语义仍由实例化时校验。

`fbt1-blake2b512` 使用项目随附的 BLAKE2b 对有效导出的 Jansson 排序紧凑 JSON 计算 64 字节摘要。包含加载顺序、包版本与优先级、具体原型、掉落、模式和静态回退槽位名。对象键排列和缩进不影响结果。预设名称、停用内容、服务器 cfg、纯 C++ 实现和地图不参与计算。它用于版本对照，不提供签名验证，不写入网络协议、录像或快照。

## 清单

每个一级子目录必须含 [pack.json](pack.schema.json)。下例放在 `data/packs/traits/pack.json`。

```json
{"format":1,"namespace":"traits","revision":2,"dependencies":{},"content":["mobs"]}
```

命名空间必须与目录同名，名称和原型本地名均为 1 至 48 个小写英文字母、数字、下划线或连字符。revision 是正整数。dependencies 的键是直接依赖，值是最低可用版本。先按名称深度优先遍历依赖，再按 priority 稳定升序排列，缺失、版本不足和循环会中止加载。最多 64 个包。不要在包根目录混放备份文件。

content 可声明 petals、mobs、mob_drops、modes 和 overrides。前三者对应包内同名 JSON 文件，modes 对应子目录内的模式 JSON，overrides 对应覆盖文件。只读取声明项。声明的文件必须存在。模式使用完整 ID，前缀必须匹配包名。具体原型及掉落只允许写入本包，省略前缀时自动补齐。没有隐式覆盖顺序。掉落条目里的花瓣名和稀有度继续使用既有枚举名。

## 继承示例

在 `traits/mobs.json` 写入模板。

```json
{"format":1,"mobs":[{"id":"soldier","abstract":true,"controller":"melee","growth":{"profile":"soldier_mass","mass_factor":5}}]}
```

在 base 清单设置 `"dependencies":{"traits":2}`，将原 Beetle 条目替换为以下内容。

```json
{"id":"beetle","extends":"traits:soldier","growth":{"mass_factor":10}}
```

展开后 Beetle 保留 melee 控制器和 soldier_mass 曲线，质量系数取 10。花瓣和生物各自拥有独立的原型表。每类最多 256 行，继承链最多 16 层，允许前向引用。只能单继承同类本包原型或直接依赖里的原型。对象递归合并，数组和标量整体替换。id、abstract 和 extends 只对本行生效。循环、未知父项、重复 ID 会被拒绝。

abstract 模板不发布。完整字段及 Builder 参数由现有编译器对展开后的具体条目检查，未实例化模板不做行为语义检查。原有花瓣和生物 Schema 描述展开后的数据。新增可发布 ID 仍需在 C++ 表登记。可以继续直接注册 C++ 原型，或省略 JSON 中对应槽位以使用静态默认值。解析和合并不进入 Tick，不更改网络编号、存档或 Extension。

## 独立平衡包

建立 `data/packs/balance/pack.json`。原包文件保持原样，停用时将整个 balance 目录移出 packs。

```json
{
  "format": 1,
  "namespace": "balance",
  "revision": 1,
  "priority": 10,
  "dependencies": {"base": 1},
  "content": ["overrides"]
}
```

在同目录放置 [overrides.json](overrides.schema.json)。

```json
{
  "format": 1,
  "mobs": {"base:beetle": {"growth": {"mass_factor": 7}}},
  "petals": {"base:missile": {"params": {"damage_scale": 1.1}}},
  "mob_drops": {"base:beetle": {"Common": {"PrivetBerry": {"Unusual": 0.25}}}}
}
```

- priority 可省略，默认 0。允许 0 至 1000000 的整数，包的优先级必须大于或等于所有直接依赖。优先级只决定同一目标上各层的先后，数值大的层后写入。
- 目标必须使用完整 ID，归属直接依赖且已在 JSON 中定义。最多 1024 个不同的原生内容覆盖目标。纯静态槽位沿用 C++ 注册，需要开放覆盖时先在所属包给它声明合法条目。覆盖不会申请新编号。
- 原型先解析父项及父项的覆盖，再合并子项，最后应用针对子项的覆盖。修改模板会传播到未重写该字段的后代。直接修改子项始终比从父项继承更具体。
- 对象按字段合并，数组作为整体。没有删除操作，null 仍须通过类型检查。目标的 id、extends、abstract、format 受保护。最终值沿用已有控制器、Builder、掉率及模式校验。
- 同级包可以分别改 stats.radius 和 stats.damage。两个包同时写 stats.damage 会失败，即使数值相同。整体替换 stats 与改写其子字段也会冲突。错误包含目标路径和两个来源，例如 `conflict mobs/base:beetle/stats/damage between a/overrides.json@10 and b/overrides.json@10`。通过拆分字段或明确提高其中一个包的优先级解决。
- 模式放在 modes 键下，以完整模式 ID 为键。每个覆盖层必须提供高于前一层的模式 revision，因此同一模式的覆盖层应使用不同优先级。phases 必须提供完整数组。模式热重载仍拒绝版本倒退。撤掉模式覆盖后若原版修订号更低，需要重启或发布更高修订的恢复版本。局内冻结定义不变。

## 查询来源

```powershell
build/mode/Release/FlorrBt_Server.exe --trace-packs data/packs
build/mode/Release/FlorrBt_Server.exe --trace-packs data/packs | Select-String 'base:beetle'
```

输出包括加载顺序、包版本、覆盖链和最终字段来源。例如 `mobs/base:beetle/growth/mass_factor <- balance/overrides.json@10` 表示该值由优先级 10 的 balance 写入。数组追踪至整项，继承字段指回原始声明。已开放的原生槽位无 JSON 条目时显示 static。命令读取磁盘文件，应在内容稳定时执行。正常启动不创建字段追踪索引，Tick 不读取包目录。
