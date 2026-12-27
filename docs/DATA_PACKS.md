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
