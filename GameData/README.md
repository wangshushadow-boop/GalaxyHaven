# GalaxyHaven 游戏配置手册

这里的 17 张 UTF-8 CSV 是正式玩法配置的编辑入口。每张 CSV 对应一个同名的 [UE DataTable 资产](../Content/GalaxyHaven/DataTables/)。修改 CSV 后执行批量导入，游戏启动时读取生成的资产。直接在 UE 里改资产，下次导入可能会覆盖手工修改。

[导入与生效](#import) · [填写规则](#rules) · [物品和武器](#items) · [交易和生产](#economy) · [建筑和设施](#building) · [技能和效果](#combat) · [委托和掉落](#world) · [F10 调参](#tuning) · [常见问题](#errors)

## 想改什么，先打开哪张表

| 修改目标 | 先改这里 | 还需查看 |
|---|---|---|
| 调整 F10 业务键的长期默认值 | [Business.csv](Tuning/Business.csv) | 用业务字段中的完整键名查找 `Key`，只改 `Value`。参看[调参规则](#tuning) |
| 初始装备、物品名称、穿戴位置 | [Items.csv](Items/Items.csv) | 剑的攻击和外观分别通过 `Attack`、`Visual` 关联 |
| 新增同类枪械 | [Items.csv](Items/Items.csv) 中的 `Firearm` 行 | 按[枪械配置](#firearms)关联物品规则和远程参数 |
| 长弓和枪械的伤害、射击间隔与射程 | [RangedWeapons.csv](Items/RangedWeapons.csv) | 数值在本表修改，调参键在 [Business.csv](Tuning/Business.csv) 改值 |
| 剑的攻击距离、角度、命中时机和吸血比例 | [Weapons.csv](Items/Weapons.csv) | [WeaponVisuals.csv](Items/WeaponVisuals.csv) 控制手持模型、贴图和缩放 |
| 营地商品、每次交易的数量和单价 | [Shops.csv](Economy/Shops.csv) | 交易用物品编号或[材料键](#materials) |
| 每次生产什么、要等多久 | [Recipes.csv](Economy/Recipes.csv) | [RecipeInputs.csv](Economy/RecipeInputs.csv) 决定每单扣哪些材料 |
| 新建生产设施、修改建厂费用 | [Facilities.csv](Building/Facilities.csv) | [FacilityCosts.csv](Building/FacilityCosts.csv) 管建厂费用，配方的 `Station` 决定在哪生产 |
| 方材用料、重量和承载 | [方材配方与物性](#stock) | 营地按材质和长度批量加工，施工从随身建材仓扣除成品 |
| 技能学习价格、位移速度和时长 | [Skills.csv](Combat/Skills.csv) | [Effects.csv](Combat/Effects.csv) 控制施放消耗和冷却 |
| H1、A1、A2、B1 地貌、水系、气候、树木和选图条件 | [PlanetTemplates.csv](World/PlanetTemplates.csv) | 专服与客户端使用同一份模板，单位见字段说明 |
| 委托目标、达标数量、交单奖励 | [Quests.csv](World/Quests.csv) | [Monsters.csv](World/Monsters.csv) 控制目标的生命、反击和刷新 |
| 野外物种、栖息偏好、生命、伤害和复活时间 | [Monsters.csv](World/Monsters.csv) | `Site=Field`，用 `TableId` 指定掉落组 |
| 击败怪物后掉什么、掉多少、概率多大 | [LootEntries.csv](World/LootEntries.csv) | [LootTables.csv](World/LootTables.csv) 定义掉落组，怪物通过 `TableId` 选择一组 |

<a id="import"></a>
## 1. 从修改 CSV 到游戏生效

### 第一步　编辑并保存

1. 在本目录找到对应文件，用 Excel、WPS 或文本编辑器打开。新增同类内容时，复制一行相近的数据，再修改行名、编号和业务值。
2. 保留英文表头、原有列和最后一列 `Comment`。保存为 **CSV UTF-8，使用英文逗号分隔**。有多张关联表时，先把需要改的表全部保存，再统一导入。
3. 例如把奔袭的冷却从 4.5 秒改成 3 秒，在 [Effects.csv](Combat/Effects.csv) 找到 `Id=4006`，把 `Value` 从 `4500` 改为 `3000`。`Skills.csv` 中的 `CooldownId` 继续填 `4006`，它指向效果编号。

### 第二步　在项目根目录导入

本机已有可用的 GalaxyHavenEditor。打开 PowerShell，执行下面三行。第一行进入包含 `Scripts` 和 `GameData` 的项目根目录，第二行指定本机 UE 源码根目录，在当前 PowerShell 窗口生效。

```powershell
Set-Location -LiteralPath 'D:\work\game\GalaxyHaven'
$env:UE_ROOT = 'D:\work\game\ThirdPart\UnrealEngine'
python3.14 Scripts/workspace.py data
```

其他电脑按实际位置修改前两行路径。`UE_ROOT` 应指向包含 `Engine` 子目录的文件夹。首次配置工程或修改 C++ 行结构后，先在同一窗口执行 `python3.14 Scripts/workspace.py build editor`，完成后再运行导入命令。**仅修改现有列的值或增删同类数据行，无需重编译，也无需构建独立 Server。**

`data` 和 `data --check` 都先运行调参检查，核对注册键、默认值、实际引用和索引。失败时不会启动 Editor。若提示索引过期，先确认表或代码改动正确，执行 `python3.14 Tests/check_debug_catalog.py --write`，检查 `Tests/debug_parameter_catalog.json` 差异后再试。

静态检查通过后，脚本通过 UE 的 `GHImportData` 命令批量读取正式 CSV，先检查表头、类型、编号、引用和业务规则，全部通过后仅保存有变化的资产。无需在内容浏览器中逐张选择行结构。以物品表为例，`GameData/Items/Items.csv` 对应 `Content/GalaxyHaven/DataTables/Items/Items.uasset`。

### 第三步　看懂结果

成功导入后会看到类似下例的汇总。表数、行数和写入数量随内容变化。

```text
DataTables OK tables=17 rows=251 saved=1 check=0
```

| 输出 | 含义 |
|---|---|
| `tables` | 本轮读取的正式表数量 |
| `rows` | 所有正式表的数据行总数，不含表头 |
| `saved` | 实际写入的资产数量。若内容已一致，`saved=0` 也表示成功 |
| `check` | `0` 表示执行导入，`1` 表示只读检查 |

如需确认 CSV 和已有资产是否一致，可在项目根目录执行以下可选命令。它不会生成或更新资产，发现资产缺失或内容过期时会报错。

```powershell
python3.14 Scripts/workspace.py data --check
```

### 第四步　查看和使用

- 在 UE 内容浏览器打开 `/Game/GalaxyHaven/DataTables`，进入同名子目录，双击表查看行数据和中文备注。已打开的旧表若仍显示旧内容，关闭后重新加载。
- 开发环境中，重启正在运行的服务端，再让客户端重新连接。修改 `Items` 下任意一张表后，服务端和所有客户端都要使用更新后的资产并重启。
- 已打包版本需要重新烘焙并发布对应资产。提交配置时，把 CSV 和本次更新的 `.uasset` 一并提交。运行日志位于项目根目录的 `Saved/Logs/GHImportData.log`。

<a id="rules"></a>
## 2. 填写规则和编号

| 字段 | 用途与写法 |
|---|---|
| `Name` | 第一列，UE 的表内行名。同表唯一，避免仅靠大小写区分。推荐沿用 `Skill_3003`、`SmeltIron_Wood` 这类写法 |
| `Id` | 业务编号。与其他表关联时按编号查找，调整 CSV 行顺序无需改编号。已被引用的编号要保持稳定 |
| `Label` | 游戏中显示的名称，可填中文，最多 32 个字符。改名通常只需改这一列 |
| `Enabled` | 有此列的表使用 `On` 或 `Off`。停用行依然需要通过字段和引用校验 |
| `SortOrder` | 商品、配方和设施用非负整数，按从小到大排序，同序按 `Id` 排列。掉落明细要求同组内唯一的正整数 |
| `Comment` | 最后一列，可填写中文备注或留空。会随资产保存，但不参与玩法计算、目录版本或网络同步。只改备注也需要导入 |

手写 CSV 时，空备注仍要保留最后一个逗号。备注包含英文逗号时，用英文双引号包住整段。以下两行是同一条掉落表定义的两种写法，实际只保留其中一行。

```csv
Loot_7003,7003,
Loot_7003,7003,"铁背兽,矿物掉落"
```

除公共商品的 `PlanetId` 可留空外，其他业务列应填有效值，按样例用 `-` 表示不适用的字段。避免单元格首尾空格、额外的说明行和 `#` 注释行。数值列只填数字，单位看字段定义，例如 4 秒填 `4000` 毫秒。支持 F10 的字段也可以填写允许的参数键。

### 编号的唯一范围

| 一起检查的表 | 分配规则 |
|---|---|
| 商品、配方、设施 | 每表独立使用正整数编号，各自最多启用 128 行。编号可以跨表重复。保留默认商品 `1001–1004`、配方 `2001–2002` 和锯木厂 `8001` 的原用途 |
| 技能、效果 | 两表共用正整数编号。技能最多启用 128 行，效果最多 256 行。保留默认疾步 `3001` |
| 委托、怪物、掉落表 | 三表共用正整数编号。委托最多启用 128 行，怪物最多 128 行，掉落组最多 256 行。保留默认委托 `5001` 和训练兽 `6001` |
| 物品 | 沿用已有固定编号和槽位。新增普通材料、装备使用 `128–191` 中未占用的编号 |

物品回归使用[独立目录](../Tests/GameData/ItemVariant/)，与正式物品不共享编号空间或材料名额。其他采用追加方式的联测场景仍需避开对应[样例](../Tests/GameData/)的编号。

有启用开关的目录只统计启用条目，停用行也要通过编号、字段和引用检查。营地按操作类型筛选后每页显示 16 项。翻页只改变界面显示，服务端仍整批同步已发布的目录。调整上限前请核对 [目录限制](../Source/GalaxyHavenGameplay/Private/Data/GHCatalogLimits.h)，并用 `Catalog` 双端场景检查复制、翻页与实际交易。

<a id="materials"></a>
### 材料对照表

商店的 `Item`、加工配方的 `Product`、用料和掉落明细的 `Material` 填写物品编号或下表中大小写一致的材料键。`0` 是合法的木材编号。目录在加载时解析到同一物品，中文显示名和 `Item_0` 这样的行名不能用作引用。

| 木材 | 泥土 | 石材 | 铁矿 | 铜矿 | 木板 | 金属 | 砖块 |
|---|---|---|---|---|---|---|---|
| `Wood` | `Soil` | `Stone` | `IronOre` | `CopperOre` | `Plank` | `Metal` | `Brick` |

`IronOre` 和 `CopperOre` 是矿石，冶炼产物为 `Metal`。家园使用谷种 `Seed`、谷物 `Grain`、鸡蛋 `Egg` 和面粉 `Flour`。新增普通材料只需配置物品行和规则，再在需要的业务表中引用它。地形采集和方材配比仍由各自的玩法定义。

<a id="items"></a>
## 3. Items　物品、装备和武器

### [Items.csv](Items/Items.csv)　物品身份、装备位置和初始发放

**测试时注意**　双击 [运行游戏.bat](../运行游戏.bat) 使用普通开局。仅在显式测试全部物品时运行 `python Scripts/workspace.py run play --seed 2026 --all-items`。首航验收请保留普通开局的钻机、基础武器和 5 份木材。

每行定义一种物品。先在这里找物品的 `Id` 和 `Label`，再根据需要调整以下字段。

| 字段 | 含义 |
|---|---|
| `Slot` | `Bag` 为材料，`Hand` 为手持物。穿戴槽有 `Helmet` 头盔、`Armor` 护甲、`Gloves` 手套、`Guards` 护腿、`Pendant` 饰品、`Pack` 背包、`Shield` 护盾、`Boots` 靴子 |
| `Hand` | 手持行为。现有工具和武器用 `Shovel`、`Drill`、`BlockGun`、`Sword`、`Bow`、`Firearm`。非手持物填 `-` |
| `Attack` | 剑的攻击参数键，指向 Weapons 的 `Key`。其他类型填 `-` |
| `Visual` | 剑和弓的外观键，指向 WeaponVisuals 的 `Key`，且两边的 `Hand` 必须相符。其他类型填 `-` |
| `bStarter` | 小写 `true` 表示初始化装备时发放，`false` 表示不自动发放。材料和扩容背包填 `false` |

自行增加手持变体时，使用 `Hand` 槽，行为选 `Sword` 或 [`Firearm`](#firearms)。新增穿戴件复用已有穿戴槽。初始发放的变体数加上材料种类数不能超过 24。当前十二种材料可配 12 件初始变体。普通开局保留骑士长剑与长弓，巡林短剑、矿卫重剑与三种枪械变体默认不发放。

### 物品规则、堆叠与扩容

[DefaultGame.ini](../Config/DefaultGame.ini) 的 `[/Script/GalaxyHavenGameplay.GHItemRules]` 按 `Id` 补充物品表。每项只填一次，`Key` 用字母开头，后续允许字母、数字、下划线，最多 64 个 ASCII 字符。大小写不同的同名键也视作重复。

| 新增物品 | 物品行与规则 | 业务表如何引用 |
|---|---|---|
| 普通材料 | `Slot=Bag`、`bStackable=True`、`ExtraSlots=0`，总计最多 16 种 | 商店、掉落、用料或加工产物可填同一个 `Id` 或 `Key` |
| 背包 | `Slot=Pack`、`bStackable=False`、`ExtraSlots=0–16`，零表示不扩容 | `Craft` 配方填物品编号，换装按新背包的总增量重新计算 |
| 枪械 | `Slot=Hand`、`Hand=Firearm`，不可堆叠，不扩容 | 按编号关联[远程参数](#firearms)，用 `GunStyle` 选择表现 |
| 其他可穿戴物品 | 复用对应槽位，默认不可堆叠，不扩容，按需配置 `Key` | 随身制作可直接引用编号 |

测试配置中的[物品行](../Tests/GameData/ItemVariant/Items.csv)与[规则](../Tests/GameData/ItemVariant/Rules.csv)演示了纤维 `131` 和远行背包 `130`。[商品 2073](../Tests/GameData/ItemVariant/Shops.csv)卖出两份纤维。[配方 2073](../Tests/GameData/ItemVariant/Recipes.csv)消耗[两份纤维和一份金属](../Tests/GameData/ItemVariant/RecipeInputs.csv)，制作的背包复用扩容外观，穿戴后增加四格。测试条目仅在 `-GHItemVariantTest` 下加载。正式配置使用已导入的数据表和上述 INI，修改后重启两端。

<a id="firearms"></a>
### [RangedWeapons.csv](Items/RangedWeapons.csv)　长弓和枪械的战斗参数

新增复用已有动作和外观的枪械时，三处配置使用同一物品编号。以[测试目录](../Tests/GameData/ItemVariant/)的侦察步枪为例。

1. 在 [Items.csv](Items/Items.csv) 选未占用的编号，如 `177`。设 `Slot=Hand`、`Hand=Firearm`，`Attack` 与 `Visual` 均填 `-`。用 `Label` 命名，用 `bStarter` 控制初始发放。
2. 在 [DefaultGame.ini](../Config/DefaultGame.ini) 的 `[/Script/GalaxyHavenGameplay.GHItemRules]` 下添加 `+Rules=(Id=177,Key="Scout",GunStyle=Rifle,bHeavyHit=False)`。`Key` 是唯一且稳定的物品键，`GunStyle` 可选 `Rifle`、`Pistol`、`LongPistol`，`bHeavyHit` 单独控制重击。测试目录用 [Rules.csv](../Tests/GameData/ItemVariant/Rules.csv) 提供同一规则。
3. 在 [RangedWeapons.csv](Items/RangedWeapons.csv) 添加 `ItemId=177` 的一行。[Scout 样例](../Tests/GameData/ItemVariant/RangedWeapons.csv)每匣 17 发、单发伤害 13、射击间隔 160 毫秒、换弹 1850 毫秒。导入数据表后重启三端。

正式目录默认发放以下枪械。

| 编号 | 枪型 | 每匣发数 | 单发伤害 | 换弹耗时 |
|---|---|---:|---:|---:|
| `142` | 脉冲步枪 | 24 | 18 | 2.2 秒 |
| `143` | 科幻手枪 | 12 | 22 | 2 秒 |
| `144` | 长管手枪 | 8 | 32 | 2 秒 |

长弓 `41` 和每件 `Hand=Firearm` 的物品各有且仅有一行，不适用的列填 `-`。长弓沿用表中各列的专用键，如 `Damage` 对应 `Bow.Power`。枪械逐列检查 F10 是否已注册 `物品键.列名`。已注册时必须精确绑定该键，例如脉冲步枪的 `Damage` 必须填 `Rifle.Damage`，在 [Business.csv](Tuning/Business.csv) 修改对应的 `Value`。未注册 `Scout.Damage` 时，侦察步枪的 `Damage` 直接填 `13`，不能借用 `Rifle.Damage`。

| 字段 | 含义 |
|---|---|
| `Damage`、`IntervalMs`、`Capacity` | 单发基础伤害、两次射击的最短间隔（毫秒）、弹匣或箭袋容量。间隔越小射速越快 |
| `RangeCm`、`RadiusCm`、`HeightCm`、`BackToleranceDeg` | 射程、兽体命中半径、发射点高度（厘米）及步射后向容差（度） |
| `ReloadMs` | 枪械换弹时间（毫秒） |
| `Bonus`、`DrawMs`、`HoldMs`、`SpeedCmS` | 长弓蓄力加成、蓄满时间、持弓时限（毫秒）和箭速（厘米每秒） |
| `Bundle`、`Wood` | 一次制箭的支数和耗木量 |
| `ArrowEffect` | 长弓专用，0 为普通箭，1 为毒箭，2 为火箭。枪械的该列及下列效果参数均填 `-` |
| `PoisonPower`、`PoisonDurationMs`、`PoisonIntervalMs`、`PoisonMaxStacks` | 每层伤害、持续毫秒数、间隔毫秒数、每名射手独立的层数上限。默认值依次为 3、3000、1000、2 |
| `FirePower`、`FireDurationMs`、`FireIntervalMs` | 材质减伤前的威力、持续毫秒数、间隔毫秒数。默认值依次为 9、4000、1000 |

长弓在拉弦时锁定箭种和参数。两组持续时间都必须大于间隔，首次伤害延后一周期，到期时不再结算。刷新只延长时限并按原规则叠层，保留原威力、间隔和下一跳。点燃还需要[专服授权的测试地基](../README.md#长剑和弓箭)。

在 F10 搜索 `Bow`、`Rifle`、`Pistol` 或 `LongPistol` 试调。已开始的射击和换弹保持原定时长。枪械命中准星时长用本机的 `Firearms.HitMs`，弓箭用 `Bow.HitMs`。

弹匣余量按角色和物品编号分别记录，共用 `GunStyle` 的枪械也各有独立弹匣。切换武器后再切回会保留余量，枪支转手时弹匣状态不随物品转移。所有枪械共用[新背包的 999 发备弹](../Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryComponent.cpp)，切枪和重生不补发。按 **R** 换弹，空匣且有备弹时自动换弹，[装填完成](../Source/GalaxyHavenGameplay/Private/Combat/GHFirearm.cpp)时按实际装入量扣除。`BlockGun` 是独立的试射与炮击工具。

### [Weapons.csv](Items/Weapons.csv)　剑的近战判定与吸血

每行以唯一的 `Key` 标识一套基础判定参数。多把剑可引用同一套参数，修改前先查找哪些物品引用了这个键。[各段剑路](../Source/GalaxyHavenGameplay/Private/Combat/GHMeleeContact.cpp)还会调整触及距离、半角和接触窗口时长。

| 字段 | 含义 | 当前范围 |
|---|---|---|
| `ReachCm` | 攻击可触及的距离，单位为厘米 | 30–280 |
| `HalfAngleDeg` | 攻击方向两侧各覆盖的角度，单位为度 | 5–85 |
| `OffsetMs` | 接触判定窗口的时间偏移，负值提前，正值延后 | −80 至 150 毫秒，还要满足各段攻击的时间窗口约束 |
| `DrainBp` | 每个命中目标按实扣生命计算的吸血比例，单位为基点 | 0–10000 的整数，0 关闭，10000 为 100%。只填数值 |

例如巡林短剑的 `Attack=RangerBlade`。找到 `Key=RangerBlade` 一行，`155,65,-10,0` 表示触及 1.55 米、左右各 65 度、接触判定提前 10 毫秒、关闭吸血。基础伤害由战斗规则处理。

正式物品表中的剑默认都不吸血。仅[测试物品 128](../Tests/GameData/ItemVariant/Items.csv) 引用 `PracticeSword`，`DrainBp=2000` 表示按实际扣血的 20% 恢复生命。每个目标单独向下取整，一刀命中两只各扣 4 点时均为 0。致命一击只按目标实际失去的生命计算，吸盾和过量伤害不计。恢复量不超过自身缺失生命。更改比例会更新物品目录版本，须重新导入并重启专服和客户端。

### [WeaponVisuals.csv](Items/WeaponVisuals.csv)　手持模型与贴图

- `Key` 是唯一外观键，`Hand` 填 `Sword` 或 `Bow`。`Attack` 和 `Visual` 分别查两张表，可以使用不同的键。
- `Mesh` 填 `/Game/MRPGT/StaticMeshes/Weapons/` 下的模型名。`Texture` 填 `/Game/MRPGT/Textures/` 下的贴图名前缀，客户端会拼接 `_BaseColor` 和 `_Normal`。
- `Scale` 为模型缩放比例，允许 0.25–2。巡林短剑使用 `0.85`，对应原模型的 85%。若要同时缩短命中距离，还需调整 Weapons 的 `ReachCm`。

**只改一把剑时**，如果攻击或外观键被多把剑共用，先复制对应参数行，更换 `Name` 和 `Key`，再把目标物品的 `Attack` 或 `Visual` 指向新键。这样其他武器仍使用原参数。

<a id="economy"></a>
## 4. Economy　营地交易和生产配方

### 家园经营

[DefaultGame.ini](../Config/DefaultGame.ini) 中 `GHOfferTuning` 的 `FieldSeconds` 和 `PenSeconds` 决定新一批谷物和鸡蛋的生产秒数（1–300）。`FarmHirePrice` 为一次雇工的星币费用。修改工时不改变在产批次的完成时间。谷种采购使用商品 1013，磨粉使用配方 2014。谷物、鸡蛋和面粉由 `RegionalDemand` 配置起始收购价（3–10000 星币）。星位必须是已配置的主星或资源星，商品必须是库存材料。同一星位的同一种材料只允许一条报价，名称和编号也不能重复指定。普通商店不再额外收购这三种商品。导表会拒绝无效报价。运行时若区域配置无效，仅停用区域收购，玩家订单结算和其他调参照常生效。

### [Shops.csv](Economy/Shops.csv)　每次交易的物品与价格

一行对应一个交易选项。`Kind` 以玩家为视角，`Buy` 表示支付星币买入，`Sell` 表示交出材料换取星币。`Station` 填 `Camp`，`Item` 填[材料键](#materials)或物品编号。

- `PlanetId` 留空表示公共商品。填写一个已登记的星位编号时区分大小写，商品编号仍须全表唯一。例如 `SellStone` 只在 A2 收购 2 份石材，每份 1 星币。客户端筛选和专服结算都使用当前世界的星位。
- `Quantity` 是一次交易的份数，范围 1–2048。`UnitPrice` 是每份单价，范围 1–100000 星币。一次交易的总价等于数量乘以单价。
- 例如 `BuySoil` 的数量为 2、单价为 2，点击一次花 4 星币买到 2 份泥土。若只想降低价格，改 `UnitPrice`，保留 `Quantity`。
- 同一种材料可以买卖各一行，分别设置编号、显示名、数量和价格。注意比较买入和卖出的每份价格。

### [Recipes.csv](Economy/Recipes.csv)　工位、产物、数量和耗时

`RequiredQuest` 填 0 表示无需前置委托，填已启用的委托编号表示交单后解锁。每行描述一份配方。根据 `Kind` 选择制作方式。

| 字段 | `Work` 加工工单 | `Craft` 随身制作 |
|---|---|---|
| `Station` | `Mill` 为通用锯木工位，填写设施编号可限定专用工位 | `Portable` |
| `Product` | 材料编号或键，如 `33` 或 `Brick` | 可穿戴物品编号或键，如 `34` 或 `SurveyPack` |
| `Quantity` | 完工可领取的份数，1–2048 | 固定为 `1` |
| `DurationMs` | 每单耗时 10–600000 毫秒 | 即时完成，填 `-` |

专用工位的编号来自 [Facilities.csv](Building/Facilities.csv)。例如两条冶炼配方都填 `Station=8003`，因此都在熔炉生产。启用的配方不能指向停用的设施。开工时会保存本单投入、产出和耗时，后续调参只影响新工单。

### [RecipeInputs.csv](Economy/RecipeInputs.csv)　一次制作消耗的原料

`OwnerId` 指向 **配方 Id**，`Material` 填一种原料，`Quantity` 填每单消耗的份数，范围 1–2048。一份配方至少需要一行投入。消耗多种原料就写多行，同一配方中的同种材料只列一次。

**示例　调整砖窑的单次投入和产量**

假设每炉要消耗 3 份泥土和 1 份木材，6 秒产出 4 份砖。找到下列已有行并替换相应值，保留原表头和其他数据。示例中的行名和编号已存在，不要重复追加。

`Recipes.csv` 中修改工单时长和产量。

```csv
FireRedBrick,2003,30,On,Work,8002,烧制红砖,Brick,4,6000,每炉生产四份砖块
```

`RecipeInputs.csv` 中修改原料数量。

```csv
FireRedBrick_Soil,2003,Soil,3,每炉消耗三份泥土
FireRedBrick_Wood,2003,Wood,1,每炉消耗一份木材
```

这里的 `2003` 是配方编号，`8002` 是砖窑编号。只想改变每炉的成本时，不需要改建造砖窑的材料。

<a id="building"></a>
## 5. Building　方材与生产设施

私人建筑、方材加工和个人工坊在 P1 仅开放给显式开发测试家园 H1。公共服务站支持通用锯木工单，正式玩家可在公共星球体验采集、交易与随身制作。

### [Facilities.csv](Building/Facilities.csv)　可以建造哪些生产设施

每行定义一种生产设施。`Station=Foundation` 是设施表中的安装位置标记，`Behavior=Mill` 表示使用通用生产工单。先将七根 2 m 方材横放在地上，紧贴并排拼出 2 m × 1.4 m 的平台，在附近按 **J** 建厂。平台须有接地支撑，顶面齐平、连续覆盖 1.4 m × 1.1 m 的安装范围，且上方空间没有遮挡。工单加工和待领取期间，覆盖安装范围的所有方材均受保护。

每名玩家同时只能拥有一座生产设施。专用工单要求玩家自己的设施编号与配方的 `Station` 一致。新增设施时，同时填写建造费用，并为专用配方设置对应的设施编号。

| 设施 | 建造费用 | 专用工单及产出 |
|---|---|---|
| 锯木厂 `8001` | 木材数量由 `Crafting.MillWood` 控制 | `2006` 用 4 木材批量制成 3 木板，木板可再加工成方材 |
| 砖窑 `8002` | 3 木材、1 金属 | `2003` 烧制 2 砖块，`2007` 整窑烧制 4 砖块 |
| 熔炉 `8003` | 4 木材、2 砖块 | `2004` 冶炼铁矿或 `2005` 冶炼铜矿，每次产出 1 金属 |
| 筛石场 `8004` | 3 木材、1 金属 | `2008` 用 4 泥土筛出 2 石材 |
| 选矿棚 `8005` | 2 木板、2 石材、1 金属 | `2009` 用 3 石材和 1 泥土选出 2 铁矿，`2010` 用 3 石材和 1 木材选出 2 铜矿 |
| 拆料工坊 `8006` | 2 木材、2 砖块、1 金属 | `2011` 把 1 木板拆成 1 木材，`2012` 把 2 砖块粉碎成 3 泥土。只消耗背包里的材料 |

### [FacilityCosts.csv](Building/FacilityCosts.csv)　建造一座设施的费用

`OwnerId` 指向 **设施 Id**。`Material` 和 `Quantity` 分别是建厂消耗的材料和份数，每种材料一行，份数为 1–2048。每座设施至少要有一行用料。

以砖窑为例，可以沿着编号区分三笔数量。

| 想调整的内容 | 找哪一行 | 当前配置 |
|---|---|---|
| 建一座砖窑的费用 | FacilityCosts 中 `OwnerId=8002` | 3 木材和 1 金属 |
| 烧一炉砖的费用 | RecipeInputs 中 `OwnerId=2003` | 2 泥土和 1 木材 |
| 烧一炉砖的时间和产量 | Recipes 中 `Id=2003`、`Station=8002` | 4 秒产出 2 砖块 |

<a id="stock"></a>
### 方材工作台与随身建材仓

在营地按 **J**，选择材质、标准长度和数量，批量加工到随身建材仓。[可加工上限](../Source/GalaxyHavenGameplay/Private/Inventory/GHStock.cpp)取决于背包原料和该材质、该长度的剩余仓位。`--all-items` 开局每种规格都已满仓，先用 **B** 消耗对应方材，或用普通开局测试加工。相同方材横放、竖放、斜放都按同一份材料清单结算。

截面统一为 20 cm × 20 cm。长度 20 cm、1 m、2 m、4 m 分别消耗 1、5、10、20 组下表所列原料，批量加工再乘以根数。原料或仓位不足时整批取消。比如加工三根 2 m 玻璃方材，需要 30 石材和 30 铜矿。

| 成品材质 | 每 20 cm 原料 |
|---|---|
| 木材、石材、铁矿、铜矿、木板、金属、砖块 | 1 份同名原料 |
| 玻璃 | 1 石材和 1 铜矿 |
| 合金 | 1 金属和 1 铁矿 |

`Recipes.csv` 的工单负责取得木板、砖块、金属等背包原料。方材的[原料比例、密度和承载](../Source/GalaxyHavenGameplay/Private/Building/GHPartMaterials.cpp)与[四档规格](../Source/GalaxyHavenGameplay/Private/Building/GHPartShape.cpp)由共享代码定义，修改后需重新编译客户端和专服。

施工每段扣一根成品，余料直接损耗。主动拆除按剩余实体体积返还同配方的原料，小数部分累计。例子中，一根 4 m 木方安装时截至 2.7 m，拆除后返还 13 份木材，另有半份计入余额。钻损会减少返料。使用个人组合时，按实际新增成员选料，单个组合整组扣费。工单、加工和放置均由专服核对库存。

<a id="combat"></a>
## 6. Combat　技能和效果

### [Skills.csv](Combat/Skills.csv)　玩家能学什么技能、如何移动

当前 `Behavior` 支持 `Dash` 位移。靠近中央主星的服务站按 **J** 学习技能，默认疾步 `3001` 绑定 **L**，同类技能可从面板施放。新增一行可以配置不同的位移距离、时长和代价。新增治疗、召唤等其他行为需要先在游戏代码中实现。

| 字段 | 填写内容 | 奔袭 `3003` 的例子 |
|---|---|---|
| `RequiredQuest` | 前置委托编号，0 表示无前置 | `0` |
| `LearnPrice` | 学习一次消耗的星币，0–100000 | `20` 星币 |
| `CostId` | 指向 `StaminaCost` 类型的效果 | `4005` |
| `CooldownId` | 指向 `Cooldown` 类型的效果 | `4006` |
| `DurationMs` | 位移动作持续时间，1–5000 毫秒 | `350` 毫秒 |
| `Speed` | 位移速度，1–10000 厘米/秒 | `1900` 厘米/秒 |

在无阻挡且全程保持设定速度时，可用 `Speed × DurationMs ÷ 1000` 估算位移厘米数。奔袭约为 665 厘米，即 6.65 米，实际距离受碰撞和动作打断影响。

### [Effects.csv](Combat/Effects.csv)　每次施放的消耗和冷却

`Kind` 决定 `Value` 的含义。两个字段配套填写，效果编号不能与技能编号重复。

| `Kind` | `Value` 的含义 | 奔袭引用的效果 |
|---|---|---|
| `StaminaCost` | 消耗的体力点数，整数 0–10000 | `4005` 消耗 40 点体力 |
| `Cooldown` | 冷却时间，整数 1–60000 毫秒 | `4006` 冷却 4500 毫秒 |

多个技能可以引用同一效果。修改共享效果会同时影响所有引用者。只想单独调整某个技能时，复制效果行、分配新 `Name` 和 `Id`，然后修改该技能的 `CostId` 或 `CooldownId`。

<a id="world"></a>
## 7. World　星球、委托、怪物和战利品

### [PlanetTemplates.csv](World/PlanetTemplates.csv)　家园与资源星

[登陆目录](../Config/DefaultGame.ini)引用的模板须各有一行，`TemplateId` 区分大小写。专服默认登陆公共主星 `C`，使用 `Hub` 模板。开发时通过 [TestHome.ini](../Config/TestHome.ini) 显式启用 H1，使用 `--planet H1 --planet-template Arid` 选择干旱家园。初林 A1 和苔谷 A2 共用 `Forest`，铜丘 B1 使用 `CopperHill`。列入 `ResourceForests` 的模板必须有径流和成河阈值，河岸采集路线依赖这两项。模板随新世界生效。修改数值后重新导入，专服与客户端需使用相同版本的资产。表中不保存本局地表种子和星球直径，这两项来自服务端发布的生成描述。

| 字段 | 用途 | 允许范围（整数，长度用米） |
|---|---|---|
| `ReliefM` | 地表相对基准球的最大起伏 | 8–18 |
| `RegionScaleM` | 大尺度地貌噪声的空间尺度 | 24–180 |
| `RidgeHeightM` | 山脊抬升高度 | 7 至 `ReliefM` |
| `RidgeHalfWidthM` | 山脊中心线到影响边缘的距离 | 9–14 |
| `CaveRadiusM` | 主洞基准半径。洞口和末端使用此值，中间随轴线渐变 | 3–5 |
| `CaveDepthM` | 主洞末端轴心距开洞前地表的深度。地板再向下一个基准半径 | 12–24 |
| `SoilDepthM` | 搬运前的初始土厚。实际天然土厚随坡面搬运和河湖下切变化 | 1–5 米 |
| `PlateauRadiusM` | 落地台地的平坦半径，中心预留 6×6 米建造空地 | 6–10 |
| `PassOffsetM` | 山口沿山脊偏离直达路线的距离，候选再浮动 ±2 米 | 16–24 |
| `WallThicknessM` | 山脊两侧短洞之间最薄处的目标厚度 | 3–4 |
| `MinCopper`、`MinStone` | 洞内默认挖掘可触及的铜矿、石材最低份数 | 各 1–100 |
| `CopperMaxGrade` | 天然矿带中矿化值不高于此值的采样点产铜。单位为万分位，独立于任务铜矿和试挖下限 | −10000～1199，常规模板 −1400，铜丘 −900 |
| `CandidateLimit` | 专服从序号 0 起最多尝试的候选数 | 1–16 |
| `BaseTemperatureC` | 赤道基准球面气温，随纬度和海拔修正 | −10～45 摄氏度 |
| `RainfallMm` | 区域变化前的年雨量 | Home、Forest 500～3000，Arid 0～300 毫米 |
| `RunoffPercent` | 本地降雨形成径流的百分比 | Home、Forest 1～100，Arid 固定 0 |
| `RiverThresholdM3` | 开始切削河床的年汇水量 | Home、Forest 1～50000 立方米，Arid 固定 0 |
| `TreeCoverPercent` | 单个候选的最高入选概率，还会根据生境和间距筛选 | 1～100% |
| `TreeSpacingM` | 任意两棵树根的最小三维直线距离 | 3～15 米 |
| `TreeWood` | 钻机成功伐一棵树获得的木材 | 1～50 份 |

数值合法只表示模板可以导入。专服还会按候选检查双人落点、方材地基、步行净空、薄壁和可采矿量。洞壁必须有可直接辨认的铜矿。矿量从实际洞底上方 1.4 米向两侧瞄准，按默认工具的岩壁切削规则试算，重叠位置只计算一次。初林还要求能走到有树木可采的河湖岸带。成河阈值、树木覆盖率和间距共同影响林带是否形成。候选耗尽时新星球不会发布。查看专服日志中的 `H1 拒绝候选` 或 `A1 拒绝候选` 定位种子、候选序号和原因。

### 委托、怪物和战利品的关联

从「矿道守卫」出发，可以按下列顺序找到关联配置。

```text
Quests       Id=5003  矿道守卫    MonsterId=6003
                                  ↓
Monsters     Id=6003  铁背兽      TableId=7003
                                  ↓
LootTables   Id=7003  铁背兽掉落组
                                  ↓
LootEntries  TableId=7003 的三行   铁矿、铜矿、金属
```

### [Quests.csv](World/Quests.csv)　接什么委托、怎样完成、交单给多少星币

- `Prerequisite` 是须先交单的任务编号，0 表示独立。禁止循环依赖。熟练度由已交单记录统计。
- `Craft` 用材料键指定目标。领取成品时按实际份数推进，开工、退料和读档都不计数。
- `Freight` 在 `Origin` 指定的服务站扣除 `Target` 份 `Material`，在 `Destination` 支付 `Reward` 星币总价。非货运委托两地均填 `-`。停运时先停用新单，已接运单继续按原快照结算。终点关闭后在 C 退货。
- 游戏目录导入与调参时会校验各星购入、转售、加工和拆解的组合价格。首租目标在 `Config/DefaultGame.ini` 的 `FirstRentGoal` 设置，只影响新角色。

- 「第一次远行」`5010` 仅在 C 的公共服务站接交。接单后带钻机前往资源星野外伐木，累计 5 份可交单领 10 星币，保留材料。A1 和 A2 每株 5 份，B1 每株 3 份。初始库存、买入和制作均不推进委托。
- 讨伐委托可在公共服务站接交。召唤需前往资源星保护区外的训练场，靠近标牌按 **J** 选择目标。
- 营地击败委托用 `Behavior=Defeat`，`MonsterId` 指向 `Site=Camp` 的目标。`FieldHunt` 指向 `Site=Field` 的野兽，目前只有开发服的 [`-GHFieldHunt` 测试配置](../Source/GalaxyHavenGameplay/Private/Data/GHProgressionRows.cpp)提供贡献规则。直接在正式表启用会被校验拒绝。
- 击败类委托的 `Material` 填 `-`。采集委托填 `Behavior=Gather`、`MonsterId=0`，`Material` 填可采集的材料键 `Wood`、`Metal`、`Soil`、`Stone`、`IronOre` 或 `CopperOre`。
- 开发服加 `-GHGatherQuest` 加载[备齐金属](../Tests/GameData/GatherQuest/Quests.csv)，停用时去掉参数或把该行的 `Enabled` 改成 `Off`。只累计接单后本人采集并入包的目标数量。交易、开箱和领取掉落不计入，交单保留材料。
- `Target` 是完成所需的击败次数、采集、生产或运输份数，范围 1–100。`Reward` 是交单时发放的星币，范围 1–1000000。玩家接单时会保存目标和报酬。多个编号可以并行接取，同目标共享一次有效击败或采集进度，各自交单领奖。
- 「矿道守卫」要求击败 1 只铁背兽，交单获得 160 星币。改成击败 2 只就把 `Target` 改为 `2`。若要调整击败时得到的矿石，去改 LootEntries。

### [Monsters.csv](World/Monsters.csv)　怪物的战斗数值、刷新与栖息偏好

在 [登陆目录](../Config/DefaultGame.ini) 的资源星行设置 `WildMonsterIds`。省略或留空列表时使用全部 `Site=Field` 物种。A2 选用 `(6101)`，B1 选用 `(6102)`。重复、未知或营地物种编号会使目录校验失败。建群、选巢和复活沿用本星列表，掉落仍按物种的 `TableId` 查询。中央主星按用途禁止生成野怪。

| 字段 | 含义 | 铁背兽 `6003` 的例子 |
|---|---|---|
| `Site` | 营地召唤填 `Camp`，野外游荡填 `Field` | `Camp` |
| `Brain` | 营地用 `Counter`，野外用 `Hunter` 或 `CautiousHunter` | `Counter` |
| `Health` | 生命上限，1–100000 | `180` |
| `Power` | 训练反击力 0–10000，野外撕咬伤害 0–1000 | `16` |
| `RespawnMs` | 倒地后再次刷新的等待时间，100–300000 毫秒 | `12000`，即 12 秒 |
| `TableId` | 引用 LootTables 中的掉落组 | `7003` |
| `OpenWeight`、`GroveWeight`、`BankWeight`、`HighlandWeight` | 依次对应开阔地、林地、岸带、高地。营地全部填 0，野外每列填 1–100 的整数 | `0,0,0,0` |

保留训练兽 `6001` 和至少一种 `Field` 野兽。添加野外变体时可复制岩背狼，改行名、编号、显示名、战斗数值、掉落组和栖息偏好。服务端先确定总数并轮流分配物种，再按各物种的权重选出生点。四列权重只调整同一物种的选点顺序，不能指定各区域数量，也不接入 F10。

选点先排除保留区和河湖床，再依次判断岸带、天然高程至少 5 米的高地、距初始树根 8 米以内的林地，其余归入开阔地。每个点只用第一个匹配类别的权重。砍树不会改变林地分类。荒原狼填 `3,4,4,1`，偏好林地和岸带。岩背狼填 `2,2,1,5`，偏好高地。实际分布还受地形、占用和间距限制。

- 荒原狼 `6101` 默认生命 80，伤害 12，倒地 12 秒后刷新。F10 可调，分别在下次出生、下次预警、下次倒地时锁定。组 `7101` 掉落 1 份木材或石材。
- 岩背狼 `6102` 直接填 `120,16,18000`，调整荒原狼的键不影响它。组 `7102` 掉落 2 份铁矿或铜矿。

击杀野兽的玩家可在营地领取个人掉落，其他玩家不会收到同一份奖励。野外击杀不推进营地委托。若两种怪物使用相同的 `TableId`，调整该组明细会同时改变两者的掉落。

**按建造需求选择委托**。按 **J** 接取对应的委托后召唤目标。下表列出每次击败的候选掉落，一次只抽取一种。星币在完成目标并交单后发放。

| 委托与目标 | 击败次数 | 交单星币 | 掉落组及候选材料 |
|---|---:|---:|---|
| 守住木料堆 `5004` · 啃木獾 `6004` | 2 | 85 | `7004` 木材、木板 |
| 清理筛石场 `5005` · 砂脊蜥 `6005` | 2 | 135 | `7005` 泥土、石材、砖块 |
| 铜脉除虫 `5006` · 斑铜甲虫 `6006` | 2 | 190 | `7006` 铜矿、金属 |
| 窑口巡防 `5007` · 窑火蜥 `6007` | 1 | 125 | `7007` 砖块、木材 |
| 打通采石道 `5008` · 岩甲犀 `6008` | 1 | 205 | `7008` 石材、铁矿 |
| 保卫熔炉 `5009` · 熔铁巨兽 `6009` | 1 | 260 | `7009` 铁矿、金属 |

### [LootTables.csv](World/LootTables.csv)　建立可供怪物引用的掉落组

此表只有 `Name`、`Id` 和 `Comment`。一行代表一个掉落组。新增掉落组时，给它分配新编号，再在 LootEntries 中添加至少一条对应明细，最后把怪物的 `TableId` 指向它。若要复用原有掉落组，直接引用已有编号即可。

### [LootEntries.csv](World/LootEntries.csv)　定义候选物品、数量和掉落概率

每行是一次抽取可能选中的一种结果。服务端按权重从同一组中抽取一行。

| 字段 | 规则 |
|---|---|
| `TableId` | 指向 LootTables 的 `Id`。一组最多 64 行 |
| `SortOrder` | 同组内唯一的正整数，用于稳定分配抽样顺序。概率由 `Weight` 决定 |
| `Material` | 掉落的材料编号或键 |
| `Amount` | 抽中这一行时发放的份数，必须为正整数，且不能超过对应材料容量和当前持有上限 |
| `Weight` | 非负整数权重，范围 0–100000，也可用受支持的 F10 键。权重为 0 时不会被抽中，同组总权重必须大于 0 |

**单行概率 = 该行权重 ÷ 同组所有行权重之和。** 铁背兽的掉落组 `7003` 目前总权重为 10。

| 抽中结果 | `Amount` | `Weight` | 概率 |
|---|---:|---:|---:|
| 铁矿 `IronOre` | 2 | 5 | 50% |
| 铜矿 `CopperOre` | 2 | 3 | 30% |
| 金属 `Metal` | 1 | 2 | 20% |

想让金属每次掉 2 份，只改金属行的 `Amount`。想让金属的概率提高到 40%，可把三行权重按表中顺序调整为 `4`、`2`、`4`。若只把金属权重从 2 改为 4，总权重会变为 12，实际概率约为 33.3%。

<a id="tuning"></a>
## 8. 固定值和 F10 调参

同一列可以出现固定数值和已注册的调参键。例如疾步的速度填 `Dash.SpeedCmS`，运行时使用对应 F10 参数。奔袭的速度填 `1900`，调整该参数不会改变奔袭。新增独立条目时可直接填数字，远程武器按[对应列的规则](#firearms)绑定。每个注册的业务键都需要至少一处有效引用，若把最后一处引用改成数字，调参索引检查会报错。写在 `Label` 或 `Comment` 里的键不计入引用。

<a id="offer-tuning"></a>
### 给新材料配置独立报价

固定价格可直接填数字。需要单独调价时，以下三处使用同一稳定键。以已配置的纤维材料为例。

1. 在 [DefaultGame.ini](../Config/DefaultGame.ini) 的 `[/Script/GalaxyHavenGameplay.GHOfferTuning]` 段添加 `+Bindings=(Key="Economy.BuyFiberPrice",Field=BuyPrice,Material="Fiber",Label="纤维买价")`。
2. 在 [Business.csv](Tuning/Business.csv) 添加 `BuyFiberPrice,Economy.BuyFiberPrice,1,每份纤维的购买价格`。在 [Shops.csv](Economy/Shops.csv) 的纤维购买行将 `UnitPrice` 填成 `Economy.BuyFiberPrice`。
3. 运行 `python Tests/check_debug_catalog.py --write` 更新索引，再运行 `python Scripts/workspace.py data` 导入。向专服和客户端分发相同配置和资产后重启。新增同类键无需重编 C++。本局按 F10 调价，重置时恢复表值。

`Key` 用英文字母开头，可包含英文字母、数字、点和下划线，最长 100 个字符。键名不可重复。首次加载时按键名排序分配编号，联机同步同时核对用途和材料。

| `Field` | 业务列 | 范围 |
|---|---|---|
| `BuyPrice`、`SellPrice` | Shops.UnitPrice | 1–100000 星币 |
| `BuyQuantity`、`SellQuantity` | Shops.Quantity | 1–2048 份 |
| `WorkOutput`、`WorkDuration` | Recipes.Quantity、Recipes.DurationMs | 1–2048 份、10–600000 毫秒 |
| `WorkInput`、`CraftInput`、`FacilityInput` | RecipeInputs.Quantity、FacilityCosts.Quantity | 1–2048 份 |

交易按买卖方向分别绑定数量和单价。加工产量与工时绑定产物，工单、随身制作、建厂的投入各自绑定所耗材料。物品编号和材料键可互换，误用另一种材料的键会使该目录校验失败。

以下是现有表中的常用绑定。每个字段只接受该字段允许的键，大小写要与原表一致。

| 要调整的内容 | 对应字段 | 调参键示例 |
|---|---|---|
| 长弓和枪械 | RangedWeapons 的伤害、间隔和容量等 | `Bow.Power`、`Rifle.IntervalMs`、`Pistol.Capacity` |
| 骑士长剑判定 | Weapons 的距离、半角、偏移 | `Melee.SwordReachCm`、`Melee.SwordHalfAngleDeg`、`Melee.SwordOffsetMs` |
| 营地买入金属和砖块 | Shops 的 `UnitPrice` | `Economy.BuyMetalPrice`、`Economy.BuyBrickPrice` |
| 锯木原料、产量和工时 | RecipeInputs 的木材用量，Recipes 的产量和时长 | `Crafting.OrderWood`、`Crafting.OrderPlanks`、`Crafting.OrderDurationMs` |
| 建厂 | FacilityCosts 的 `Quantity` | `Crafting.MillWood`（归入 `Facility` 调参域，独立于配方） |
| 疾步学习和施放 | Skills 的学习价格，Effects 的消耗和冷却 | `Journey.LearnPrice`、`Dash.Cost`、`Dash.CooldownMs` |
| 委托和训练兽 | Quests 的目标和奖励，Monsters 的生命值 | `Quest.QuestTarget`、`Quest.QuestReward`、`Training.MaxHealth` |
| 野兽 | Monsters 的生命、撕咬伤害和复活时间 | `Wildlife.MaxHealth`、`Wildlife.BitePower`、`Wildlife.RespawnMs` |
| 训练兽金属掉落 | LootEntries 的 `Weight` | `Loot.LootOne`、`Loot.LootTwo`、`Loot.LootThree` |

### 数量能否放进背包

检查一笔交易、一次采集、制箭、造箱、一座设施、一份掉落或一个工单的各项数量。木材使用 `Inventory.WoodLimit`，其余材料使用 `Inventory.MaterialLimit`。同一材料既是原料又是产品时，分别检查投入与产出。整笔数量可以等于上限。木材默认上限为 1000 份，其他材料默认上限为 2048 份。调低上限时请留意最长方材每根需要 20 份对应原料。

导入时检查表内初值和项目中保存的容量。F10 调数量和调容量都会复核整批候选值，降低上限还要保证现有库存、工单退款和成品可容纳。保存项目设置时会按 CSV 默认用量再次检查，避免重启清除临时调价后出现无法执行的配方。

### [Business.csv](Tuning/Business.csv)　可调业务参数的唯一数值来源

`Name` 是表内唯一行名，`Key` 对应上表稳定键，`Value` 是默认数值，`Comment` 可留空。原业务行保留键名。每个键只登记一行，按登记的整数或小数格式填写，单位不写入 `Value`。导入时校验漏项、重名、越界、错误类型和跨表约束。

例如要把训练兽的生命上限从 120 改为 150，保留 Monsters 表里的 `Training.MaxHealth`，只改 Business 表中该键的 `Value` 并重新导入。要先试手感，按 F10 搜索稳定键调到 150，下一次出生时生效。按重置或重启后恢复到导入值。多行引用同一键时会一起调整。

**看懂 F10 的数值**　每行显示本局值、基线来源、作用范围和生效时机。业务键的基线是已导入的表值。项目设置、本机选项和服务端同步值可按来源区分。本局覆盖不改变 CSV。若角色有单独设置，请同时看个人值。练习专用的护甲参数只在开启练习时生效，普通战斗和野兽攻击仍按常规护甲结算。

F10 的「保存配置」只保存允许持久化的项目设置。[DefaultTuning.ini](../Config/DefaultTuning.ini) 混入业务键时整份拒绝，业务默认值只从 Business 表导入。移动、镜头等手感参数直接使用 [UE 项目设置与参数声明](../README.md#业务默认值与手感调参)，不需要补入 Business。

新增其他业务键时按[扩展配置与验证](../README.md#扩展配置与验证)登记 `GH_CSV`、填写默认值并接入对应业务字段。新增可调列还需同步 [BUSINESS_FIELDS](../Tests/check_debug_catalog.py)。在项目根目录执行 `python3.14 Tests/check_debug_catalog.py` 可检查注册表、默认值和实际引用。导入时 UE 会再检查各列允许的键及跨表约束。

<a id="errors"></a>
## 9. 常见问题

| 遇到的情况 | 优先检查 |
|---|---|
| 找不到 Editor 或脚本 | 确认当前目录有 `Scripts/workspace.py`，`UE_ROOT` 下有 `Engine`，本机已编译 GalaxyHavenEditor |
| 导入提示未知列、列数错误或缺列 | 检查首列 `Name`、末列 `Comment`、英文逗号和引号。空备注也要保留最后一个单元格 |
| 出现重复行名或重复编号 | 区分表内 `Name` 和跨表 `Id`。复制行时同时检查这两个字段，确认没有重复追加示例 |
| `OwnerId` 无效或缺少材料 | 确认指向正确的配方或设施。每个主表条目都应有自己的用料明细 |
| 工单提示 `Station` 无效 | 先确认 `Work` 或 `Craft`，再检查工位写法。指定编号时，关联设施要存在，启用中的工单还要求设施启用 |
| 不能导入某个数值 | 检查单位、整数范围和参数键。毫秒数不要附加 `ms`，材料使用区分大小写的英文名 |
| 出现未注册的业务表 | 检查是否把备份 CSV 也放在了 `GameData` 中。导入器会递归扫描所有 CSV，备份请放到目录外 |
| 导入成功但游戏中没有变化 | 确认改的是正式表，检查 `Enabled`、关联编号、F10 绑定和进程重启情况。旧订单和已接委托会保留创建时的部分数值 |

若导入失败，先查 `Saved/Logs/GHImportData.log` 中最早出现的表名、行号、编号和字段。整批 CSV 校验失败时不会写入任何资产。若在保存资产阶段失败，修复文件占用或写入权限后重新执行导入。更多工程说明见[项目 README](../README.md#csv-配置与-datatable-导入)。
