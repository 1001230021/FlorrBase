# 自定义原型 Builder

目录、依赖和原型继承见[数据包指南](DATA_PACKS.md)。

当一个内容需要专用实体、装配多节身体或安装生成回调时，可以将原型构建函数绑定到固定的内容 ID。JSON 只指定原生 Builder 和参数。程序启动时完成构建，实体生成和每步模拟继续使用原生工厂与控制器。

## 配置

将以下条目放入 [petals.json](../data/packs/base/petals.json) 的 petals 数组或 [mobs.json](../data/packs/base/mobs.json) 的 mobs 数组。每个 ID 至多出现一次。Builder 条目只允许 id、builder 和可选对象 params。缺少条目时按原生默认值创建该原型，未迁移内容仍使用原注册模板。

| 文件 | id | builder | 原生类型 | params |
| --- | --- | --- | --- | --- |
| petals | base:missile | missile | CMissilePetal | health_scale、damage_scale |
| petals | base:carrot | carrot | CMissilePetal | health_scale、damage_scale |
| petals | base:dahlia | dahlia | CDahliaPetal | health_scale、medicine_scale |
| petals | base:yggdrasil | yggdrasil | CYggdrasilPetal | health_scale |
| mobs | base:firefly_larva | larva_head | CFireflyLarvaHeadMob | spacing、max_turn_radians |
| mobs | base:firefly_larva_body | larva_body | CFireflyLarvaBodyMob | 无 |

花瓣倍率范围 0.01 至 10，默认 1。倍率应用在原生稀有度计算之后、既有副本归一化之前。Carrot 与 Missile 保留各自的命中与预装填逻辑。Dahlia 的治疗倍率只调整 medicine。Yggdrasil 的复活比例和引导时长仍由原生行为决定。魔法导弹保留独立静态注册。

```json
{
  "id": "base:dahlia",
  "builder": "dahlia",
  "params": { "medicine_scale": 1.25 }
}
```

幼体头部的 spacing 是以半径为单位的节间距系数，范围 0.25 至 1.5。max_turn_radians 是单节最大转角，范围 0.01 至 3.14159265 弧度。省略时使用原有游戏配置。Epic 及以下为四节，Legendary 到 Ultra 为五节，Super 及以上为六节，均含头。头部负责控制和共享生命，体节继续使用幼体视觉代理且不单独发放击败奖励。身体单独绑定可保证旧快照仍能按原 ID 恢复。

```json
{
  "id": "base:firefly_larva",
  "builder": "larva_head",
  "params": { "spacing": 0.9, "max_turn_radians": 0.45 }
}
```

## 新增 Builder

1. 只需要静态 C++ 注册时，沿用 RegisterPetalDefinition、RegisterMobPrototype 或相应的 Mod 模板。为已有类型开放配置时，将原静态调用中的组装逻辑移到原生构造函数，删除该 ID 原有的单独注册调用。
2. 在 [花瓣目录](../src/Server/Game/entities/petals/petal_content.cpp) 或 [生物目录](../src/Server/Game/entities/mob_content.cpp) 的 builders 表登记内容键、固定枚举、Builder 名称、构造函数和发布函数。普通槽位与 Builder 表的重复键和编号由编译期检查拦截。表的顺序不决定协议 ID。
3. 构造函数接收借用的 json_t 指针。空指针表示走默认构造。先用 content_json 的 Fields、Number 等读取强类型值，非法参数抛出 content_json::Error。只返回原型，不能在构建时注册全局对象、生成实体或捕获 JSON 指针。
4. [Batch](../src/Server/Game/entities/content_builder.h) 在各自目录内暂存全部原型，校验成功后才发布。发布函数将原型移动到现有注册模板。花瓣选择匹配的实体类，生物可安装专属控制器、布局工厂、视觉代理和创建后回调。保持注册表冻结及原型地址稳定。
5. 同步修改 [花瓣 Schema](petal_content.schema.json)、[生物 Schema](mobs.schema.json)、随附示例与[回归用例](../tests/runtime/test_native_builders.cpp)。无需引入运行时脚本。修改内容后重启，续局使用与原局一致的定义，快照没有封存 JSON。

以下绑定展示如何复用原生行为及专用工厂。需要自定义原型时可将 BuildSpecial 换成签名为 `CPetalPrototype(json_t*)` 的函数。

```cpp
{"base:carrot", EPetalType::Carrot, "carrot",
 BuildSpecial<CCarrotBehavior>, RegisterPetalPrototype<CMissilePetal>}
```

## 验证

```powershell
build/mode/Release/FlorrBt_Server.exe --check-petals
build/mode/Release/FlorrBt_Server.exe --check-mobs
build/mode/Release/FlorrBt_RuntimeTests.exe NativeBuilder
node tools/ci/check_content_manifest.mjs build/mode/Release/FlorrBt_Server.exe
node tools/demo/world.mjs builders build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos
```

录像的两个标记对应开始攻击和第二只幼体入场。生成器不会覆盖同名文件。
