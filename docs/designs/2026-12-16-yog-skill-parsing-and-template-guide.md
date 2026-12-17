# 依盖之书（YOG）技能数据解析与模板复用指南

- **文档状态**：实测拆包核验版（v1.0）
- **生成日期**：2026-12-16
- **目标读者**：`NoMoreDay` 技能系统设计、工具链开发与内容策划人员
- **数据源目录**：
  - 游戏安装目录：`D:\Steam\steamapps\common\book of yog 依盖之书`
  - 已导出配置与规则图：`C:\Users\yuminao\AppData\Local\Temp\opencode\yog_extract`

---

## 1. 文档定位与拆包全景

### 1.1 为什么只需要解析资源包就能获取核心设计

《依盖之书（Book of Yog）》基于 **Unity 2021.3.45f2 + IL2CPP + HybridCLR** 构建。其代码资产按“外壳（AOT）+ 热更（HybridCLR）”两层存放，但**技能设计、数值成长与绝大部分战斗行为编排都直接固化在未加密的 AssetBundle 资源中**：

| 层级 | 位置 | 加密状态 | 实际包含内容 | 对技能复用的价值 |
| :--- | :--- | :--- | :--- | :--- |
| **AOT 元数据** | `依盖之书_Data/il2cpp_data/Metadata/global-metadata.dat` | 未加密 | 引擎、第三方插件、热更框架 | 仅含引擎/框架符号，几乎无业务技能类型 |
| **热更 DLL** | `依盖之书_Data/StreamingAssets/Bundles/Assembly/`（38 个 `*.dll.bytes`） | **已加密**（16 字节对齐密文） | 规则引擎解释器、UI、系统胶水代码 | **不需要逆向**；本文聚焦于解析未加密资源层的完整技能设计与行为图 |
| **XML 配置表** | `yog_extract/tables/`（共 82 个文件） | 未加密（来自 `Bundles/1.0/`） | 技能数值、描述、等级梯度、装备词缀、套装、Buff、天赋 | **核心数值与索引字典** |
| **XML 规则图** | `yog_extract/graphs/`（9 份明文 XML `.bin`） | 未加密（UTF-8 BOM + `<rule>` XML） | 技能施法生命周期、被动轮询、事件触发、Buff 逻辑、弹道与选敌 | **核心行为与触发编排** |
| **MessagePack 图** | `yog_extract/graphs/example_14_6M.bin` | 未加密（导出的字节编码需还原） | 全量编译后的规则图汇总（含 3,926 个 Trigger、1,518 个 CommonAction） | 与 XML 规则图同构，适合程序批量结构化提取 |

> [!IMPORTANT]
> 本指南严格围绕用户已合法提取的明文资源（XML 配置表、XML 规则图、MessagePack 规则包）进行格式解析、关联还原与工程模板提取，不涉及任何热更 DLL 或反作弊系统的逆向操作。

---

### 1.2 拆包/解析中的两个关键避坑点

#### 避坑点 1：`tables/` 中存在“多语言精简版 vs 中文全量版”同名文件
在 `yog_extract/tables/` 中，同一张表常同时存在多个文件（以文件字节数作为后缀区分）。例如：
- `tpl_heroSkill.849634.txt`（中文全量表，含 `<name>寒冰屏障</name>`、`<cd>`、`<effectValue>`、`<attackFactor>` 等全字段）vs `tpl_heroSkill.85844.txt`（英文精简版，缺少 `cd`/`attackFactor` 等数值字段）。
- `tpl_sc_equipment.2643749.txt` vs `tpl_sc_equipment.73178.txt`
- `tpl_sc_equipment_affix.1877417.txt` vs `tpl_sc_equipment_affix.78530.txt`
- `tpl_passive_skill.345807.txt` vs `tpl_passive_skill.12197.txt`

**解析准则**：当同一表名存在多个导出文件时，**按字节体积取最大文件**，或检测 `<name>` / `<description>` 是否包含中文全量数值字段。

#### 避坑点 2：`example_14_6M.bin` 不是加密，是“被转成 surrogateescape 的 MessagePack”
直接用十六进制查看 `yog_extract/graphs/example_14_6M.bin`，开头为 `ed b2 87 ed b2 a4 6e 61 6d 65...`，看似乱码，实则是导出脚本把原始 `msgpack` 二进制流用 Python `errors="surrogateescape"` 解码后再按 UTF-8 写盘导致的编码偏移（UTF-8 编码了 `U+DC80..U+DCFF` 代理区）。

用以下 **3 行标准 Python 代码**即可 100% 无损还原为可解析的 MessagePack 对象：

```python
import msgpack

with open(r"C:\Users\yuminao\AppData\Local\Temp\opencode\yog_extract\graphs\example_14_6M.bin", "rb") as f:
    raw = f.read()

recovered = raw.decode("utf-8", errors="surrogatepass").encode("utf-8", errors="surrogateescape")
data = msgpack.unpackb(recovered, raw=False, strict_map_key=False)
```

实测反序列化后的顶层结构如下（15,922,936 字节）：
- `data["name"]`: `"example"`
- `data["triggers"]["triggers"]`: 列表，共 **3,926** 条触发规则
- `data["commons"]["actions"]`: 列表，共 **1,518** 个可复用公共模板函数
- `data["components"]["components"]`: 组件定义列表
- `data["playersParaValue"]`: 全局实体黑板变量初始声明字典（如 `lv`、`searchRange`、`backfire`、`lastHurtTime` 等）

---

## 2. 配置表体系与关联模型（82 张表梳理）

### 2.1 五大功能域核心表清单

| 功能域 | 核心表文件名（取全量版本） | 约略体积 | 主键 / 关键索引 | 核心字段与职责 |
| :--- | :--- | :--- | :--- | :--- |
| **主动技能与精通** | `tpl_heroSkill.849634.txt` | 850 KB | `id` | 技能名、描述、`isActive`、`cd`、`costType`/`cost`、`effect_id`、`effectValue`~`effectValue6`、`attackFactor`/`mpFactor` |
| | `tpl_sc_heroSkillType.156872.txt` | 157 KB | `skillId` | `type`、`skillType`、`activationType`、`maxlevel` |
| | `skillDamage.12154.txt` | 12 KB | `id` | `cd`、`isUltr`、`factorType`、`damageValue`（`360%\|390%\|...`）、`norDamage` |
| | `tpl_heroSkillLevel.7450.txt` | 7.5 KB | `level` | 技能升级消耗 `cost` |
| | `tpl_sc_skillMastery.19520.txt` | 19.5 KB | `masteryLevel` | 专精等级消耗、解锁等级、属性奖励 `attributeType` / `attributeValue` |
| | `tpl_sc_skillMasteryExtraSkill.1388.txt` | 1.4 KB | - | 专精额外技能解锁 |
| | `tpl_sc_heroSkillPool.42328.txt` / `tpl_HeroAwakenSkill.1103.txt` | 42 KB / 1.1 KB | - | 技能池与觉醒技能配置 |
| **被动与天赋** | `tpl_passive_skill.345807.txt` | 346 KB | `id` | 静态属性被动，多组 `attr_N` / `type_N` / `operator_N` / `value_N`（`\|` 分隔 5 级，如 `0.04\|0.045\|0.05\|0.055\|0.06`） |
| | `tpl_sc_talent.9345.txt` / `tpl_sc_jobTalent.70781.txt` / `tpl_sc_PlayerTalent.7347.txt` / `tpl_yigai_talent.711.txt` / `tpl_sc_heroTalentBook.1543.txt` / `tpl_sc_guildTalent.24498.txt` | 0.7~71 KB | - | 天赋树、职业天赋、主角天赋、依盖天赋与工会天赋 |
| **装备、词条与套装** | `tpl_sc_equipment.2643749.txt` | 2.64 MB | `id` | `type`（槽位）、`isArtifact`、`setID`（套装 ID）、`affixs_innate`/`affixs_basic` |
| | `tpl_sc_equipment_affix.1877417.txt` | 1.88 MB | `id` | 静态属性 `attr_1`/`formula`/`min_1`/`max_1`；**附带技能时填 `skillID` 与 `skillDes`**（如 `40201`、`38001`） |
| | `tpl_sc_equipmentSkill_upgrade.22423.txt` | 22.4 KB | `skillId` | 装备技能随品质/强化成长：`upgradeType`（如 `*`）与 `upgradeValue`（`1.15\|1.3\|1.5\|...`） |
| | `tpl_suitAttribute.1221.txt` | 1.2 KB | `id` + `requiredNum` | 套装件数阈值属性（如 `id=1001, requiredNum=2, attributeName=str/mag/vol, value=10`） |
| | `tpl_sc_equipment_insert.96196.txt` | 96 KB | `id` | 镶嵌技能石：`skills`（技能 ID，如 `57018`）、`skillDes` |
| | `tpl_sc_equipMagicSkill.18604.txt` + `tpl_sc_equipMagic*.txt` | 18.6 KB+ | `id` | 附魔点数阈值技能：`pointCount`（`30\|60\|90\|120\|150`）、`SkillId`、`skillValue0` |
| **Buff、主角技与玩法技** | `tpl_Buff.123157.txt` | 123 KB | `id` | Buff 展示名、描述模板、`effectValue`（如 `40\|1000`）、`countdown` |
| | `tpl_sc_leaderSkill.45192.txt` | 45 KB | `id` | 主角技能：`battleId`、`cooldown`、`damageFormula`（`({0}+{1})/4*0.08+148\|ap,mp`）、`upgradeEffect` |
| | `tpl_treasureSkill.3096.txt` / `tpl_endlessSkill.12671.txt` / `clickSkill.11026.txt` | 3~13 KB | `id` | 秘宝技能、无尽模式技能、点击释放技 |
| **怪物与 Boss** | `tpl_monster_affix.5567.txt` / `tpl_bossActivitySkill.5756.txt` / `tpl_deadEffectDebuff.676.txt` | 0.7~5.7 KB | `id` | 怪物词缀、Boss 活动技能、死亡效果 Debuff |

---

### 2.2 表与规则图的关联全链路

```mermaid
flowchart LR
    T1["tpl_heroSkill / tpl_sc_leaderSkill - id, cd, effectValue, damageFormula"] -->|"id 映射 key"| D1["XML 规则图 define-robot-skill-action key=id"]
    T2["tpl_sc_equipment - setID, affixs"] --> T3["tpl_sc_equipment_affix - skillID != 0"]
    T3 -->|"skillID 映射 key"| D1
    T4["tpl_sc_equipment_insert - skills"] -->|"skills 映射 key"| D1
    T5["tpl_sc_equipMagicSkill - SkillId"] -->|"SkillId 映射 key"| D1
    T6["tpl_passive_skill - attr_N, value_N"] -->|"纯数值直读"| STAT["属性汇总计算"]
    T7["tpl_Buff - id, effectValue"] -->|"名称/ID 对应"| B1["define-effect-buf-action key=..."]

    D1 --> S1["skill class=animation-cast-skill 主动施法生命周期"]
    D1 --> S2["skill class=passive-skill 周期轮询或设置黑板开关"]
    D1 --> S3["skill class=reactive-skill 设置响应开关"]
    D1 --> S4["skill class=aura-skill 光环范围效果"]

    S2 -->|"写入 robot.某标志 = true"| BB["实体黑板变量 definePare / playersParaValue"]
    BB -->|"被条件表达式读取"| TR["trigger key=事件号 7受击/53施法/55装备/9帧循环"]
    S1 -->|"use-action key"| CM["common-action 公共伤害/弹道/Chain/Nova模板"]
    TR -->|"use-action / add-effect-buf-action"| CM
    TR --> B1
```

---

## 3. `<rule>` 规则引擎 DSL 完整解析字典

`yog_extract/graphs/` 下的 9 份 XML 规则文件分工明确：
- `definePare.bin`（165 KB）：全量角色/全局黑板参数初始化（`playersParaValue` 来源）。
- `mechanism.bin`（3.5 MB）：通用 BUFF/DEBUFF 定义（`define-effect-buf-action`）、异常状态、防御与公共战斗原语（`Purify`/`Disperse`/`stunFunction`/`knockBackFunction` 等 143 个 `common-action`）。
- `reboundRule.bin`（16 KB）：反击、格挡、折射、生命流失等防御/反弹核心函数。
- `leaderSkill.bin`（212 KB）：主角初始职业技能（斩击、冲刺、回旋斩、姿态、冰旋风、冰霜波动剑等）。
- `newEquipment.bin`（842 KB）：700 级新装备、头盔/副手/衣服/腰带/耳环/圣物/附魔触发规则。
- `normalAttack-example.bin`（85 KB）：普通攻击模板。
- `rouglike.bin`（881 KB）：肉鸽/幸存者模式的弹幕、链闪、天雷、环绕雷球、火柱、居合斩等大量标准技能原型。
- `BossSkill.bin`（2.1 MB）：Boss 技能行为。
- `example_7_5M.bin`（7.8 MB）：英雄技能、套装、被动与综合规则全集。

### 3.1 顶层结构

每个 XML 文件根节点均为 `<rule _wid="...">`，固定包含三个子节点：
1. `<triggers>`：事件监听入口列表（9 份 XML 共 **3,938** 个 `<trigger>`）。
2. `<commons>`：带形式参数 `<func-arg>` 的可复用动作子流程库（如 `attacHurt`、`fireBallBounce`、`roguelightingFork`）。
3. `<components>`：可挂载组件定义区。

---

### 3.2 `trigger key` 事件总线全表（实测统计）

| `key` | XML 中出现次数 | 事件语义 | 典型触发内容 |
| :---: | :---: | :--- | :--- |
| **`1`** | 3,516 | **静态定义/加载期注册** | 挂载 `<define-robot-skill-action>`、`<define-effect-buf-action>`、全局变量声明 |
| **`2`** | 220 | **实体初始化/变量注册** | `<add-para-value-action>` 批量声明 `robot.*` 黑板变量（`lv`、`寒冰屏障`、`缴械` 等） |
| **`7`** | 90 | **伤害/命中/受击结算事件** | 战斗中最常用的反应触发点：含 `source.*`（攻击者）、`target.*`（受击者）、`damage`、`damage.type`、`damage.kind` |
| **`53`** | 39 | **主动技能/普攻/冲刺释放时** | 按 `name == 7008`（技能 ID）分流，附加暴击、生成弹道或派生攻击 |
| **`55`** | 13 | **装备受击/特定装备槽位触发** | `副手触发`、`衣服触发`、`圣物触发`，常结合 `CheckTimeInterval` 做内置冷却 |
| **`9`** | 9 | **周期/帧事件（含套装与耳环）** | 套装每帧检测、部分英雄周期效果、耳环阵线触发 |
| **`15`** | 9 | **物体弹射 / 战斗胜利 / 学习技能** | 投射物弹射处理、战后结算、学技能监听 |
| **`4`** | 8 | **击杀事件** | 击杀触发（`冰旋风击杀触发`、`肉鸽击杀触发`、经验掉落） |
| **`5`** | 6 | **关卡/环境事件** | 陷阱、刷怪、游戏结束 |
| **`46`** | 5 | **肉鸽/套装每帧循环** | 幸存者每帧触发、魔弹套装触发 |
| **`44`** | 5 | **状态条件轮询** | `判断静止`、`血量判断`、`守护阵线召唤` |
| **`59`** | 1 | **Boss 战触发** | `附魔BOSS战触发` |
| **`52 / 54 / 3 / 57`** | 各 1 | **生命周期杂项** | `52` 角色升级、`54` 角色出生特效、`3` 玩家离开、`57` 伤害数字显示 |

---

### 3.3 五种 `<skill class="...">` 抽象类型

| `class` | 数量 | 核心属性 | 子节点结构与用途 |
| :--- | :---: | :--- | :--- |
| **`passive-skill`** | 2,754 | `always` | `<action>`（获得技能时执行）、`<remove-action>`（移除技能时撤销）、可选 `<frame-action>`（配合 `<time-filter-action>` 周期执行） |
| **`animation-cast-skill`** | 546 | `animation`, `cd-time`, `first-cd-time`, `can-walk`, `ignore-animation`, `no-taunting`, `extra-animation`, `run-abstract-ai-skill` | `<action class="order-ai-action">` / `<start-action>` / `<frame-action>` / `<end-action>` 构成完整施法状态机 |
| **`reactive-skill`** | 209 | `always` | `<action>` + `<remove-action>`，主要用于开启/关闭某项响应开关或注册局部响应 |
| **`aura-skill`** | 36 | `key`, `range`, `scope` | 声明式光环技能（如 `<skill class="aura-skill" key="30" scope="2" />`），底层由引擎光环系统按范围与阵营 `scope` 自动广播对应 Buff |
| **`ai-skill`** | 1 | `always`, `cd-time` | AI 专用技能壳 |

---

### 3.4 核心动作、条件与空间原语字典

| 分类 | XML 标签 / `class` | 出现频次 | 核心语义与关键字段 |
| :--- | :--- | :---: | :--- |
| **控制流** | `<action class="multi-action">` | 12,194 | 顺序执行容器（类似代码块 `{ ... }`） |
| | `<condition-action>` + `<true>` + `<false>` | 7,701 | 条件分支；支持多个 `<condition>` 串联判断 |
| | `<time-filter-action interval="1000" first-delay="false">` | 598 | 节流器/周期器，单位毫秒（如 `1000` = 每 1 秒执行一次） |
| | `<for-action>` / `<roll-action>` / `<timer-action>` | 317 / 197 / 284 | 循环次数、随机概率分支、延时器 |
| | `<order-ai-action repeat="1">` / `<wait-time-ai-action>` | 92 / 242 | 施法动作序列与等待时间节点 |
| **黑板与公式** | `<exp-action exp="..."/>` | 17,464 | 赋值/副作用语句（如 `robot.寒冰屏障 = true`、`source.计数 = source.计数 + 1`） |
| | `<condition class="exp-condition" exp="..."/>` | 8,624 | 布尔表达式（如 `source.冻伤 == true && damage.type <> 5`） |
| | `<para-action>` + `<para-value name="..." type="..." value="..."/>` | 3,686 | 声明局部变量并求值；支持调用内建函数如 `{target->CheckTimeInterval,@useUpBallRecover,2000}`（内置冷却检查） |
| | `<add-para-value-action key="current" override="true">` | 567 | 给实体挂黑板字段 |
| | `<formula-action para="..." formula="..."/>` | 1,059 | 公式求值写回参数（如 `min({source.vol}*10*0.3, {source.主角护盾}+{damage}*0.01)`） |
| **Buff 与状态** | `<define-effect-buf-action key="..." max="1" buff-remove-type="1" type="50">` | 680 | 定义 Buff 生命周期：`<start-action>`（挂属性/特效）与 `<end-action>`（还原属性/清特效） |
| | `<add-effect-buf-action>` / `<remove-player-buf-action>` | 1,568 / 264 | 施加/移除指定 Buff |
| | `<stun-player-action>` | 79 | 眩晕控制 |
| **选敌与空间** | `<select-player-action>` / `<select-target-action>` | 1,791 / 885 | 按距离 `dis`、人数 `count`、排序 `sort`、阵营 `select-same-team` / `team-type`、过滤条件 `exp` 检索目标 |
| | `<shoot-point-selector-action>` | - | 多点/扇形/环形发射点生成 |
| | `<selector class="entity-position">` / `<selector class="assign-position">` | 1,589 / 483 | 取实体坐标（支持 `from-eye`、`height`）或指定坐标 |
| | `<condition class="region-condition">` + `<region class="circle-region">` | 196 / 200 | 空间区域（圆形等）内判定 |
| **弹道与结算** | `<create-move-action>` + `<move class="position-move-data">` | 760 / 683 | 投射物/弹道实体生成与移动（`<from-pos>` → `<to-pos>`），挂载 `<create-action>` 与 `<arrive-action>` |
| | `<player-drift-action>` / `<player-bound-action>` | 135 / 132 | 击退/位移与碰撞边界处理 |
| | `<damage-player-action>` / `<hurt-other-action>` | 121 / 79 | 底层直接扣血/伤害触发 |
| **复用与演出** | `<common-action key="..." name="...">` + `<use-action key="..."><arg-value .../></use-action>` | 289 / 3,276 | 定义和调用可复用技能模板子函数 |
| | `<create-effect-action>` (`<particle-effect>`) / `<delete-effect-action>` | 1,691 / 240 | 粒子特效挂载与销毁 |

---

### 3.5 `<commons>` 可直接照搬的公共技能模板目录

`rouglike.bin`、`mechanism.bin`、`reboundRule.bin` 等文件已经把大量 ARPG 经典技能机制封装成了标准 `<common-action>`，初期极适合直接作为原型参照：

| 原型分类 | `common-action key` | 来源文件 | 形参接口 | 对应机制原型 |
| :--- | :--- | :--- | :--- | :--- |
| **伤害与防御** | `attacHurt` | `example` / `mechanism` | `source, target, damage` | 标准直接伤害管线入口 |
| | `reboundDamage` | `reboundRule.bin` | `reboundSource, reboundTarget, reboundDamage, blockRate, blockPower, blockValue` | 荆棘/伤害反弹 |
| | `counterAttack` | `reboundRule.bin` | `counterRate, source, target` | 受击概率反击 |
| | `blockFunction` | `reboundRule.bin` | `blockRate, blockPower, blockValue, preDamage` | 格挡减伤结算 |
| | `Purify` / `Disperse` | `mechanism.bin` | `source, target` | 净化/驱散异常状态 |
| | `stunFunction` / `knockBackFunction` | `mechanism.bin` | `source, target, duration` | 硬控与击退 |
| **投射物与弹射** | `fireBallBounce` | `mechanism.bin` | `range, num, factor, count, source, target, damage` | 抛物线/陨石落点范围爆炸 |
| | `reflectArrow` | `reboundRule.bin` | `source, target, trajectoryEffect, speed` | 折射弹道 |
| | `rougeRangedAttack` | `rouglike.bin` | `source, target, damage, penetrateNum, reboundWallNum, reboundEnemyNum` | 穿透 + 撞墙反弹 + 敌间弹射投射物 |
| | `survivorArrowStrike` | `rouglike.bin` | `source, arrowCount, damageFactor` | 多重散射箭矢 |
| | `survivorChakramMissile` | `rouglike.bin` | `source, angle, countNum` | 扇形环刃飞盘 |
| **链式与天降** | `roguelightingFork` | `rouglike.bin` | `source, target, damage, linkNum, linkRange, damageReduce` | 衰减式连锁闪电 |
| | `roguegodThunder` | `rouglike.bin` | `range, num, factor, count, source, target` | 随机/锁定多道天雷轰炸 |
| | `survivorBingYu` | `rouglike.bin` | `source, range, count, skillId, killCount` | 区域持续冰雨 |
| | `survivorFirePillar` | `rouglike.bin` | `source, target, damage` | 地面火柱爆发 |
| **环绕与光束** | `survivorBallLightning` | `rouglike.bin` | `source, target, damage` | 环绕自身的雷球哨兵 |
| | `survivorrollBlade` / `rougeRoundAttack` | `rouglike.bin` | `source, target, damage` | 旋刃环绕/近身旋转剑 |
| | `survivorLaser` | `rouglike.bin` | `source` | 持续引导激光束 |

---

## 4. YOG 技能的 6 种核心实现模式（实测全链路案例）

### 模式 A：纯数值表被动与套装（无规则图开销）
直接由配置表声明属性槽位与等级梯度，运行时只做面板叠加：
- **被动示例**（`tpl_passive_skill.345807.txt`）：
  - `id=201001`（活力）：`attr_1="adHp"`、`value_1="0.04|0.045|0.05|0.055|0.06"`（最大生命 +4%~6%）；`attr_2="adSa"`（最大护盾）。
- **套装示例**（`tpl_suitAttribute.1221.txt`）：
  - `id=1001`（守护套装）：`requiredNum="2"` 时分三行提供 `str +10`、`mag +10`、`vol +10`。

### 模式 B：主动施法状态机（`animation-cast-skill`）
以 `example_7_5M.bin` 中技能 `7071` 为例：
- `<skill class="animation-cast-skill" animation="5" cd-time="15000 * {robot.coolDown}" can-walk="false">`
- 内部通过 `<action class="order-ai-action" repeat="1">` 串联 `<select-target-action count="1" dis="12" sort="1">`（12 码内按优先级选 1 名敌人）→ `<use-action key="smokeBomb">` 执行投掷/爆炸。
- 主角技能则走 `<trigger key="53">` 监听施法事件，先匹配 `exp="name == 7008"`（技能 ID），再在动作中挂载额外暴击率、投射物或位移效果。

### 模式 C：周期轮询被动/装备技（`passive-skill` + `time-filter-action`）
以 `newEquipment.bin` 中的 **疾行之盔（700201）** 为例：
```xml
<trigger key="1" name="疾行之盔 头盔1 700201" group="700级装备|头盔">
  <define-robot-skill-action key="700201">
    <skill class="passive-skill" always="true">
      <action class="multi-action"/>
      <remove-action class="multi-action"/>
      <frame-action class="multi-action">
        <time-filter-action interval="1000" first-delay="false">
          <condition-action>
            <condition class="exp-condition" exp="robot.低血状态 == true"/>
            <true class="multi-action">
              <select-player-action select-same-team="true" .../>
            </true>
          </condition-action>
        </time-filter-action>
      </frame-action>
    </skill>
  </define-robot-skill-action>
</trigger>
```
特点：装备穿戴后激活技能 `700201`，每秒轮询一次（`interval="1000"`）检查自身低血状态，然后对同队队友施加效果。

### 模式 D：开关桥接响应技（Flag-Bridge 模式）
这是 YOG 在装备词缀、被动、触发技能中**最核心但也最需要改造**的架构模式：
1. **声明阶段（`key="2"`）**：在 `definePare.bin` / `example_7_5M.bin` 中为所有角色预分配大量布尔/计数黑板变量（如 `寒冰屏障`、`副手6`、`圣职驱魔`、`圣职驱魔计数`）。
2. **赋权阶段（`key="1"`）**：`define-robot-skill-action` 定义的 `passive-skill` 或 `reactive-skill` 本身几乎不干活，只在 `<action>` 中执行 `robot.某标志 = true`，在 `<remove-action>` 中执行 `robot.某标志 = false`（例如 `6011 寒冰屏障`、`凛冬魔女`）。
3. **消费阶段（`key="7"` / `key="55"` / `key="9"`）**：独立的全局 `<trigger>` 在每次受击/命中时执行全量 `if (target.副手6 == true && ...)` 检查。
   - **实测案例 1（`newEquipment.bin` 副手触发 `key="55"`）**：
     - 条件：`target.副手6 == true && damage.type <> 5 && damage > 0`
     - 内置冷却：`{target->CheckTimeInterval,@useUpBallRecover,2000}`（2 秒 ICD）
     - 动作：`<use-action key="useUpBall">`
   - **实测案例 2（`newEquipment.bin` 腰带触发 `key="7"`）**：
     - 条件：`source.圣职驱魔 == true && damage.type <> 5 && (damage.kind == 2 || damage.kind == 1)`
     - 计数：`source.圣职驱魔计数 = source.圣职驱魔计数 + 1`，当 `> 9` 时调用 `Disperse`（驱散）。

### 模式 E：声明式光环技能（`aura-skill`）
以 `example_7_5M.bin` 中 **闪避光环（102s4）** 为例：
- `<skill class="aura-skill" key="30" scope="2" always="false"/>`
- 光环本身不写帧循环和空间查询 XML，只提供光环 ID（`key="30"`）和作用阵营（`scope="2"`），由底层光环引擎统一扫描半径并挂载对应 Buff。

### 模式 F：可撤销 Buff 定义（`define-effect-buf-action`）
以 `mechanism.bin` 中的 `伤害提升`、`暴击几率提升` 为例：
- `max="1"`、`buff-remove-type="1"`、`type="50"`。
- `<start-action>`：声明局部参数 `Down = {level}`，修改 `current.allDRate = current.allDRate + Down`，并用 `<create-effect-action key="暴击几率提升{current.Id}">` 绑定粒子特效 `effect/Eff_devil01`。
- `<end-action>`：必须显式逆向减回属性并调用 `<delete-effect-action>` 移除特效，否则会出现属性泄漏。

---

## 5. 初期“照搬 YOG 技能模板”提取与筛选 SOP

### 5.1 技能闭包一键提取脚本（Python）

初期需要参考某一个 YOG 技能或装备效果时，直接按 `skillId` 或关键词运行下方反查脚本，即可一次性输出其**配置表记录 + 技能定义 XML + 关联黑板变量 + 消费该变量的触发器 + 调用的公共模板**：

```python
import os
import xml.etree.ElementTree as ET

BASE = r"C:\Users\yuminao\AppData\Local\Temp\opencode\yog_extract"
GRAPHS = ["definePare.bin", "reboundRule.bin", "normalAttack-example.bin",
          "leaderSkill.bin", "newEquipment.bin", "rouglike.bin",
          "BossSkill.bin", "mechanism.bin", "example_7_5M.bin"]
TABLES = ["tpl_heroSkill.849634.txt", "tpl_passive_skill.345807.txt",
          "tpl_sc_equipment_affix.1877417.txt", "tpl_sc_leaderSkill.45192.txt",
          "tpl_Buff.123157.txt", "tpl_sc_equipmentSkill_upgrade.22423.txt"]

def inspect_yog_skill(keyword_or_id: str):
    print(f"=== 1. 配置表命中 ({keyword_or_id}) ===")
    for tbl in TABLES:
        root = ET.parse(os.path.join(BASE, "tables", tbl)).getroot()
        for row in root:
            row_text = " ".join((c.text or "") for c in row)
            if keyword_or_id in row_text:
                print(f"[{tbl}]", {c.tag: c.text for c in row if c.text})

    print(f"\n=== 2. 规则图技能定义与关联触发 ({keyword_or_id}) ===")
    use_keys = set()
    for fn in GRAPHS:
        root = ET.parse(os.path.join(BASE, "graphs", fn)).getroot()
        for t in root.findall("./triggers/trigger"):
            xml_str = ET.tostring(t, encoding="unicode")
            if keyword_or_id in xml_str:
                print(f"[{fn}] trigger key={t.attrib.get('key')} name={t.attrib.get('name')}")
                print(xml_str[:1200], "\n")
                for ua in t.iter("use-action"):
                    use_keys.add(ua.attrib.get("key", ""))

    if use_keys:
        print(f"=== 3. 引用的公共模板 ({sorted(use_keys)}) ===")
        for fn in GRAPHS:
            root = ET.parse(os.path.join(BASE, "graphs", fn)).getroot()
            for ca in root.findall("./commons/common-action"):
                if ca.attrib.get("key") in use_keys:
                    print(f"[{fn}] common key={ca.attrib.get('key')} name={ca.attrib.get('name')}")
                    print(ET.tostring(ca, encoding="unicode")[:1200], "\n")

if __name__ == "__main__":
    inspect_yog_skill("700201")
```

### 5.2 模板移植“红绿灯”筛选规范

在将 YOG 模板引入 `NoMoreDay` 时，严格按以下三级边界筛选：

| 等级 | YOG 技能形态 | 处理策略 | 说明 |
| :---: | :--- | :--- | :--- |
| **绿灯（直接照搬结构与数值梯度）** | 纯数值被动（`tpl_passive_skill`）、套装阈值（`tpl_suitAttribute`）、装备升级梯度（`tpl_sc_equipmentSkill_upgrade`） | **直接导入为结构化 JSON** | 将 `attr_N` 映射为 `NoMoreDay::StatType` + `Tag` 掩码，走 `UMR` |
| **绿灯（参数化复用原型）** | `<commons>` 中的标准投递原型（`survivorArrowStrike`、`roguelightingFork`、`roguegodThunder`、`survivorBallLightning`、`fireBallBounce`、`rougeRangedAttack` 等） | **提取行为类型与标量参数** | 映射到 `NoMoreDay` 现有的 7 大 `DeliverySystem`（Projectile / AreaField / Beam / Boomerang / OrbitingSentinel / PersistentField / Mobility） |
| **黄灯（剥离外壳后移植）** | `time-filter-action` 周期被动、`aura-skill`、`CheckTimeInterval` 受击/命中/击杀触发、`define-effect-buf-action` | **只取逻辑规则，改用原生机制组件** | 把 XML 节点改写为 `TriggerRule` + `MechanismInstance` + `BuffTemplate`，移除手动增减还原代码 |
| **红灯（禁止照搬）** | `key="2"` 全量黑板变量表、Flag-Bridge 全局开关、`{source.attack}` 运行时字符串公式、`define-effect-buf-action` 手写逆向还原 | **严禁直接照搬** | 运行时字符串解析与全量黑板会严重破坏 `NoMoreDay` 的 POD / EnTT 缓存友好性与性能预算，且极易引发属性泄漏 |
