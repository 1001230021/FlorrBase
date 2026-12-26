# 静态内容、模拟随机流与轨道回放

## 静态内容检查

生物和花瓣继续由 C++ 静态注册。新增生物时，在共享枚举和名称表登记身份，在相应原型注册函数绑定属性工厂和原生控制器。行为差异留在控制器内部。专用生物需要有效的基础视觉代理。保持协议和存档使用的 ID 稳定。客户端枚举由已有生成器更新。

```powershell
node tools/generate_shared_ids.js --check
build/mode/Release/FlorrBt_Server.exe --content-manifest
node tools/ci/check_content_manifest.mjs build/mode/Release/FlorrBt_Server.exe
```

清单在独立进程冻结两个注册表后按 ID 输出 JSON。每一行包含 kind、id、name、visual、reserved。只有 Disc 和 Gambler 允许保留无实现的身份。视觉代理必须指向已实现的原生生物。检查器同时核对客户端名称与 ID、全部稀有度对应的花瓣图标文件。它不启动服务器、不生成角色，也不验证每种生物的视觉效果。清单是构建产物，游戏不读取该文件。新增预留类型需同步更新检查器和测试。

## 随机流归属

[World RNG](../src/Server/Game/world_rng.h) 在每个 CGameWorld 内部持有三台独立的 mt19937。运行中由世界所在的模拟线程消费。测试可在开始前指定种子。正式服不公开种子或状态。

| 流 | 当前消费者 | 失败处理 |
| --- | --- | --- |
| respawn | 通用出生区和检查点落点 | 出生失败时与检查点栈一起回退 |
| transfer | 门选择目的世界，目标世界选择出口和落点 | 即时失败还原源和目标的相应序列。已入队的迁移保留抽样结果 |
| zone | 血祭从区域生物池选择生物 | 按已执行的选择推进 |

Open 自然生成器仍持有自己的 spawn_rng。旧全局 RNG 和旧区域 RNG 的存档段依旧保留，经济事务、安全凭证及其他 AI 随机调用未迁移。新增玩法优先通过当前世界或明确传入的引擎抽取。避免为了方便在新函数中增加静态随机源。未来迁移 AI 前先区分生态、战斗和纯表现调用，并检查回滚边界。

### 热重载

每个世界的可选 simulation_rng 对象包含 version = 1 和三个引擎状态。加载先验证完整字段、词数、整型范围、非零状态与规范编码，再在 RebuildDerivedData 阶段恢复，防止构造过程消耗续局序列。缺失整个对象时保留世界初始化的流，不保证还原历史版本中从未记录过的随机序列。部分缺失、错误版本或损坏状态会拒绝恢复。

引擎文本编码依赖标准库实现。支持同工具链热重载，跨标准库迁移需另外验证。一个世界额外保存三个引擎，文本通常约 20 KiB。序列化和解析只发生于存取档，不进入 Tick。

## 录制与播放

第一版使用 [CombatDemoOrbitTape](../tests/test_expansion_petals_server.cpp) 驱动真实花朵槽位和 Basic 行为。场景中有一个静止的 Beetle，固定种子控制其纵向偏移。花朵改变攻击、防御姿态，目标阵营发生两次切换。每步 50 ms，持续 200 步。场景隔离了伤害、墙体、AI 和网络，当前只能复查这个受控场景，不能录制线上整局。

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
