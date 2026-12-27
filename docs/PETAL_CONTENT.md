# 花瓣内容注册

目录、依赖和原型继承见[数据包指南](DATA_PACKS.md)。

相关文档见[生物注册、成长与掉落](MOB_CONTENT.md)。两条注册路径共用受限 JSON 读取器。

## 运行与配置

[petals.json](../data/packs/base/petals.json) 在服务器启动时加载一次。修改后需要重启服务端。客户端、网络类型编号、存档结构和 Extension 入口保持原样。继续使用原始内容时无需修改 cfg。

```powershell
build/mode/Release/FlorrBt_Server.exe --check-petals
build/mode/Release/FlorrBt_Server.exe --check-petals data/packs/base/petals.json
node tools/ci/check_content_manifest.mjs build/mode/Release/FlorrBt_Server.exe
```

前两条命令只读取和编译定义，逐项列出 json 或 static 来源。显式路径相对于调用目录。最后一条检查实际注册后的 ID、名称与客户端资源。编辑器可关联 [JSON Schema](petal_content.schema.json)，重复 ID 及数值类型以服务端为准。

### 静态注册与文件注册

- 仍可直接调用 `RegisterPetalDefinition<Type, Behavior, Entity>()` 和 `RegisterModPetalDefinition`。未迁移的专用实体和复杂行为沿用原路径。不要给同一 ID 再登记第二个原型。
- 目前开放三个普通槽位和四个[自定义 Builder 槽位](CONTENT_BUILDERS.md)。文件中省略某个槽位时，该槽位使用原生默认行为。写入 `{"format":1,"petals":[]}` 可显式使用全静态默认值。旧部署缺文件时服务器记录警告并使用同一套静态默认值。离线校验要求文件存在。
- 文件使用 UTF-8，最多 64 KiB，拒绝符号链接、重复键、重复 ID、未知字段和错误类型。文件存在但解析失败时启动失败，不会跳过坏条目。先构建临时批次，整批校验成功才开始注册。全局原型表冻结后不重新加载。
- 选择行为只影响行为实现。客户端贴图、天赋、按类型触发的特例和物品身份仍取决于固定 ID。更改定义前请结束旧局，不要用不同定义恢复旧进度，当前快照未封存花瓣内容版本。

| 固定 ID 名称 | 静态行为 | 可选行为 |
| --- | --- | --- |
| `base:basic` | `basic` | `basic`、`light` |
| `base:light` | `light` | `basic`、`light` |
| `base:heavy` | `heavy` | `heavy` |

Heavy 的防御距离仍由 [orbit.cpp](../src/Server/Game/entities/petals/behaviors/orbit.cpp) 按身份判断，暂时不允许与其他槽位互换。Light 保留稀有度副本曲线。直接构造的 C++ 行为保持默认参数，例如 Jelly 借用的 Heavy 质量公式不受 JSON 覆盖影响。

### 覆盖示例

以下完整文件修改 Basic 的基础伤害与冷却、Heavy 的质量系数与转速。Light 走静态注册。

```json
{
  "format": 1,
  "petals": [
    {
      "id": "base:basic",
      "behavior": "basic",
      "stats": { "damage": 15, "reload": 2 }
    },
    {
      "id": "base:heavy",
      "behavior": "heavy",
      "params": { "mass_multiplier": 400, "rotation_speed": -0.25 }
    }
  ]
}
```

未指定字段继续读取当前 game_config，包括在注册之后执行的启动 cfg。显式数值优先于同字段的 cfg。伤害与生命是稀有度缩放及原有副本分摊前的值。所有数值均需为有限 JSON 数字。

| 字段 | 含义 | 范围 |
| --- | --- | --- |
| stats.damage | 基础伤害 | 0 至 1000000 |
| stats.health | 基础生命 | 0.001 至 1000000 |
| stats.reload | 冷却与预装填秒数 | 0.01 至 3600 |
| stats.radius | 碰撞倍率前的世界单位半径 | 0.01 至 1024 |
| stats.mass | Basic、Light 质量 | 0.001 至 1000000 |
| params.mass_multiplier | Heavy 等级平方的质量系数 | 0.001 至 1000000 |
| params.rotation_speed | Heavy 对花朵转速的加成 | -100 至 100 |

## 开发约定

1. 只需要 C++ 自定义逻辑时沿用静态模板。希望开放给内容作者时，在 [petal_content.cpp](../src/Server/Game/entities/petals/petal_content.cpp) 的原生行为表声明构造函数，在槽位表登记已有 EPetalType 和默认行为。新槽位同时移除原来的同 ID 静态调用，保留表中静态回退。
2. 原生构造函数接收借用的 JSON 行，空指针表示静态默认。校验可用字段，转换成行为对象持有的强类型值，不保留 JSON 指针。需要独立实体工厂时，可以保留静态模板，也可以绑定原生 Builder。
3. 两种来源均通过 `RegisterPetalPrototype<TEntity>` 绑定工厂、名称和固定 ID。原型由现有注册表独占，保留昂贵品质解析、副本归一化、碰撞半径修正、队伍及槽位初始化。Tick 不查字符串、不读文件。不要替换活跃原型，工厂捕获其地址。
4. 修改参数时同步更新 Schema、校验、本文档与 [测试](../tests/runtime/test_petal_content.cpp)。运行时测试使用仓库随附的基准定义。执行 `FlorrBt_RuntimeTests.exe PetalContent`，再使用 `node tools/demo/world.mjs orbit build/mode/Release/FlorrBt_RuntimeTests.exe artifacts/test-demos` 导出普通、攻击和防御演示。
