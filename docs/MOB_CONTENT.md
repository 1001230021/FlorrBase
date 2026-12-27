# 生物注册、成长与掉落

目录、依赖和原型继承见[数据包指南](DATA_PACKS.md)。

启动时读取 [mobs.json](../data/packs/base/mobs.json) 和 [mob_drops.json](../data/packs/base/mob_drops.json)。两份文件独立生效，按生物覆盖。未列出的生物保留 C++ 默认定义。清单中声明的文件必须存在。需要整类使用静态定义时从清单移除该项。文件存在但有错时启动失败。需要重启进程才能换表，续局时请保留原内容版本。

编辑器可以关联 [生物 Schema](mobs.schema.json) 和 [掉落 Schema](mob_drops.schema.json)。文件为 UTF-8，每份最多 64 KiB。重复 JSON 键、重复生物、未知字段、不兼容控制器、数值越界及非法引用都会被拒绝。离线命令要求两份文件都存在，检查时以原生校验器为准。

```powershell
build/mode/Release/FlorrBt_Server.exe --check-mobs data/packs/base
build/mode/Release/FlorrBt_RuntimeTests.exe MobContent
node tools/demo/world.mjs mobs build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos
```

## 特殊实体

`base:firefly_larva` 和 `base:firefly_larva_body` 在同一个 mobs 数组内通过[原生 Builder](CONTENT_BUILDERS.md)注册。分节布局和身体奖励由 C++ 管理。两者不开放 mob_drops.json 覆盖，掉落表仍只接受下列三种普通生物。

## 槽位和控制器

| 已有 ID | 实体 | 默认 controller | 默认 growth.profile |
| --- | --- | --- | --- |
| base:beetle | CBasicMob | melee | soldier_mass |
| base:bee | CBeeMob | neutral_melee | standard |
| base:hornet | CHornetMob | hornet | hornet |

Beetle、Bee 可互换 melee 与 neutral_melee。Hornet 只能挂原生远程控制器，special_from 默认 Super，达到门槛后使用 CSpecialHornetController。Expensive 保留原始技能资格，数值按实际稀有度计算。控制器创建、状态机和快照工厂仍由 C++ 管理。

## 示例

以下完整的 mobs.json 只改 Bee 的基础伤害、Rare 生命和 Super 伤害。其余稀有度沿用默认成长。未列出的两种生物通过同一组原型工厂静态注册。

```json
{
  "format": 1,
  "mobs": [
    {
      "id": "base:bee",
      "controller": "neutral_melee",
      "stats": { "damage": 16 },
      "growth": {
        "profile": "standard",
        "multipliers": {
          "Rare": { "health": 1.25 },
          "Super": { "damage": 1.5 }
        }
      }
    }
  ]
}
```

- stats 支持 health、damage、armor、radius、mass、velocity、acceleration。基础数值和 C++ 原型一样在注册时取值，注册之后的启动 cfg 不会重建原型。基础半径使用世界单位。
- standard 使用 ScaleMobStats。Beetle 默认 soldier_mass，质量为同稀有度 SoldierAnt 的质量乘 mass_factor，默认 10。此时禁止设置基础 mass。改用 standard 后可以指定 mass。
- hornet 使用 ScaleHornetStats，视野由导弹速度、寿命和视野系数共同决定。
- multipliers 按精确稀有度给 health、damage、radius、mass、horizon 施加乘数，不插值，不累乘到下一等级。未填项为 1。原生公式先执行，再应用这些乘数，最后保留原型统一质量修正。未配置时直接走原生公式。

## 掉落表

以下 mob_drops.json 完整替换 Bee 的所有掉落。只有 Rare Bee 掉落物品，其他等级没有掉落。需要增加一条记录时请在现有表上修改。

```json
{
  "format": 1,
  "drops": {
    "base:bee": {
      "Rare": {
        "Stinger": { "Rare": 0.2, "Unusual": 0.5 },
        "Pollen": { "Common": 0.6 }
      }
    }
  }
}
```

同一生物等级下，同一种花瓣的稀有度互斥，概率和不超过 1。不同花瓣独立抽取。概率使用 0 到 1 的小数，不能为零。花瓣名使用内容清单中的规范名称。空生物对象清空该生物的表，省略生物则保留全部静态掉落。每种生物最多 1024 条记录。

静态表仍通过 RegisterDropRates 生成，包含派生和扩展掉落。文件中提供的是最终表，覆盖时清除该生物的全部等级，再经 RegisterDropRate 排序登记。请显式保留需要的 Super 和 Eternal 行。图鉴和奖励读取同一张表，图鉴沿用原协议的万分比精度。

## 开发约定

[原型装配](../src/Server/Game/entities/mob_content.cpp) 将 JSON 编译成强类型参数及工厂。共用[受限 JSON 读取器](../src/Server/Game/entities/content_json.h)和原有 RegisterMobPrototype。每个固定编号只能有一个注册来源，迁移新生物时先移走原静态调用，在 natives 表指定原生默认构造、可选行为与发布函数。未迁移的复杂实体继续直接调用原静态模板。不要在 Tick 里解析 JSON、按名称选择控制器或重建掉落表。

[普通生物测试](../tests/runtime/test_mob_content.cpp)与[特殊实体测试](../tests/runtime/test_native_builders.cpp) 以随仓库发布的配置核对静态默认、全等级属性、控制器、掉落顺序和概率。平衡改动需要同步评估默认表与基准测试。新增类型 ID、运行时替换原型或保存规则版本仍需单独设计。
