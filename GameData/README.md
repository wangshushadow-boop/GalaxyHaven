# GalaxyHaven 游戏配置手册

这里的 19 张 UTF-8 CSV 是正式玩法配置的编辑入口。每张 CSV 对应一个同名的 [UE DataTable 资产](../Content/GalaxyHaven/DataTables/)。修改 CSV 后执行批量导入，游戏启动时读取生成的资产。直接在 UE 里改资产，下次导入可能会覆盖手工修改。

[导入与生效](#import) · [填写规则](#rules) · [物品和武器](#items) · [交易和生产](#economy) · [建筑和设施](#building) · [技能和效果](#combat) · [委托和掉落](#world) · [F10 调参](#tuning) · [常见问题](#errors)

## 想改什么，先打开哪张表

| 修改目标 | 先改这里 | 还需查看 |
|---|---|---|
| 调整 F10 业务键的长期默认值 | [Business.csv](Tuning/Business.csv) | 用业务字段中的完整键名查找 `Key`，只改 `Value`。参看[调参规则](#tuning) |
| 初始装备、物品名称、穿戴位置 | [Items.csv](Items/Items.csv) | 剑的攻击和外观分别通过 `Attack`、`Visual` 关联 |
| 三把枪的名称和初始发放 | [Items.csv](Items/Items.csv) 中的 `142–144` | [枪械参数](#firearms)说明弹匣、伤害和射程的来源 |
| 长弓和三把枪的伤害、射击间隔与射程 | [RangedWeapons.csv](Items/RangedWeapons.csv) | 对照武器行中的键，在 [Business.csv](Tuning/Business.csv) 改值 |
| 剑的攻击距离、角度、命中时机 | [Weapons.csv](Items/Weapons.csv) | [WeaponVisuals.csv](Items/WeaponVisuals.csv) 控制手持模型、贴图和缩放 |
| 营地商品、每次交易的数量和单价 | [Shops.csv](Economy/Shops.csv) | 交易用材料英文名，见[材料对照表](#materials) |
| 每次生产什么、要等多久 | [Recipes.csv](Economy/Recipes.csv) | [RecipeInputs.csv](Economy/RecipeInputs.csv) 决定每单扣哪些材料 |
| 新建生产设施、修改建厂费用 | [Facilities.csv](Building/Facilities.csv) | [FacilityCosts.csv](Building/FacilityCosts.csv) 管建厂费用，配方的 `Station` 决定在哪生产 |
| 墙体加固方案、表面材质和报价 | [Walls.csv](Building/Walls.csv) | `Surface` 决定墙面外观，[WallCosts.csv](Building/WallCosts.csv) 列出每面墙的耗材 |
| 墙体重量、承载、耐久、抗爆 | [WallMaterials.csv](Building/WallMaterials.csv) | 按 `Surface` 共用物理参数。基础木墙和木门框使用 `Wood` |
| 技能学习价格、位移速度和时长 | [Skills.csv](Combat/Skills.csv) | [Effects.csv](Combat/Effects.csv) 控制施放消耗和冷却 |
| 委托目标、击败次数、交单奖励 | [Quests.csv](World/Quests.csv) | [Monsters.csv](World/Monsters.csv) 控制目标的生命、反击和刷新 |
| 野外物种、生命、伤害和复活时间 | [Monsters.csv](World/Monsters.csv) | `Behavior=Wild`，用 `TableId` 指定掉落组 |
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

下面是一轮成功导入的输出示例。行数和写入数量会随内容变化。

```text
DataTables OK tables=18 rows=232 saved=1 check=0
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
- 开发环境中，重启正在运行的服务端，再让客户端重新连接。修改 `Items` 下任意一张表或 `WallMaterials.csv` 后，服务端和所有客户端都要使用更新后的资产并重启。开局会核对墙材物理参数版本，版本不一致时会提示并拒绝进入家园。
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

其他列应填有效值，按样例用 `-` 表示不适用的字段。避免单元格首尾空格、额外的说明行和 `#` 注释行。数值列只填数字，单位看字段定义，例如 4 秒填 `4000` 毫秒。支持 F10 的字段也可以填写允许的参数键。

### 编号的唯一范围

| 一起检查的表 | 分配规则 |
|---|---|
| 商品、配方、设施 | 三表共用正整数编号，合计最多启用 128 行。保留默认商品 `1001–1004`、配方 `2001–2002` 和锯木厂 `8001` 的原用途 |
| 技能、效果 | 两表共用正整数编号。技能最多启用 128 行，效果最多 256 行。保留默认疾步 `3001` |
| 委托、怪物、掉落表 | 三表共用正整数编号。委托最多启用 128 行，怪物最多 128 行，掉落组最多 256 行。保留默认委托 `5001` 和训练兽 `6001` |
| 墙体 | 编号为正整数，表内唯一，最多启用 128 行。默认石墙 `9001` 必须启用 |
| 物品 | 沿用已有固定编号和槽位。同类装备变体使用 `128–191` 中未占用的编号，`142–144` 专供三种枪械 |

各表目前使用的千位分段便于辨认。选新编号时也要避开 [Tests/GameData](../Tests/GameData/) 中的样例编号。自动化场景可能将样例追加到正式数据中，普通游戏只加载正式配置。

有启用开关的目录只统计启用条目，停用行也要通过编号、字段和引用检查。营地按操作类型筛选后每页显示 16 项。翻页只改变界面显示，服务端仍整批同步已发布的目录。调整上限前请核对 [目录限制](../Source/GalaxyHavenGameplay/Private/Data/GHCatalogLimits.h)，并用 `Catalog` 双端场景检查复制、翻页与实际交易。

<a id="materials"></a>
### 材料对照表

商店的 `Item`、加工配方的 `Product`、用料和掉落明细的 `Material` 按下表填写英文名，大小写要一致。数字物品 ID、中文显示名和 `Item_0` 这样的行名都不能替代材料名。

| 木材 | 泥土 | 石材 | 铁矿 | 铜矿 | 木板 | 金属 | 砖块 |
|---|---|---|---|---|---|---|---|
| `Wood` | `Soil` | `Stone` | `IronOre` | `CopperOre` | `Plank` | `Metal` | `Brick` |

`IronOre` 和 `CopperOre` 是矿石，冶炼产物为 `Metal`。新增材料种类需要同时扩展[材料定义](../Source/GalaxyHavenGameplay/Public/Inventory/GHMaterials.h)和对应的库存处理。

<a id="items"></a>
## 3. Items　物品、装备和武器

### [Items.csv](Items/Items.csv)　物品身份、装备位置和初始发放

**测试时注意**　双击 [运行游戏.bat](../运行游戏.bat) 默认启用 `--all-items`，会补发矿卫重剑、勘探背包等可用物品。验证 `bStarter` 时请在项目根目录运行 `python Scripts/workspace.py run play --seed 2026`，使用正常开局。

每行定义一种物品。先在这里找物品的 `Id` 和 `Label`，再根据需要调整以下字段。

| 字段 | 含义 |
|---|---|
| `Slot` | `Bag` 为材料，`Hand` 为手持物。穿戴槽有 `Helmet` 头盔、`Armor` 护甲、`Gloves` 手套、`Guards` 护腿、`Pendant` 饰品、`Pack` 背包、`Shield` 护盾、`Boots` 靴子 |
| `Hand` | 手持行为。现有工具和武器用 `Pickaxe`、`Shovel`、`Drill`、`BlockGun`、`Sword`、`Bow`、`Firearm`。非手持物填 `-` |
| `Attack` | 剑的攻击参数键，指向 Weapons 的 `Key`。其他类型填 `-` |
| `Visual` | 剑和弓的外观键，指向 WeaponVisuals 的 `Key`，且两边的 `Hand` 必须相符。其他类型填 `-` |
| `bStarter` | 小写 `true` 表示初始化装备时发放，`false` 表示不自动发放。材料和勘探背包填 `false` |

自行增加手持变体时，使用 `Hand` 槽和 `Sword` 行为。新增穿戴件可复用已有穿戴槽，扩容背包槽 `Pack` 有专门的制作和回收规则。初始背包最多发放 6 件变体，巡林短剑 `140` 和下列三把枪已占用 4 个名额。矿卫重剑 `141` 默认关闭初始发放，若要让玩家在开局时拿到它，可把该行的 `bStarter` 改为 `true`。

<a id="firearms"></a>
### [RangedWeapons.csv](Items/RangedWeapons.csv)　长弓和枪械的战斗参数

枪械行保留 `Slot=Hand` 和 `Hand=Firearm`，`Attack` 与 `Visual` 均填 `-`。只改名称或初始发放时，编辑 `Label` 或 `bStarter` 后重新导入即可。枪型与编号固定，复制一行换新编号还需要在代码中接入新枪型。

| 编号 | 枪型 | 每匣发数 | 单发伤害 | 换弹耗时 |
|---|---|---:|---:|---:|
| `142` | 脉冲步枪 | 24 | 18 | 2.2 秒 |
| `143` | 科幻手枪 | 12 | 22 | 2 秒 |
| `144` | 长管手枪 | 8 | 32 | 2 秒 |

`ItemId` 对应 Items 中的长弓 `41` 和三把枪 `142–144`，每件恰好一行。这张表的参数列只接受本武器对应的稳定键，不适用的列保留 `-`。改数值时到 Business 表查同名 `Key`，改 `Value` 后重新导入。比如只想提高步枪伤害，把 `Rifle.Damage` 从 18 改成 22，手枪和弓的数值保持不变。

| 字段 | 含义 |
|---|---|
| `Damage`、`IntervalMs`、`Capacity` | 单发基础伤害、两次射击的最短间隔（毫秒）、弹匣或箭袋容量。间隔越小射速越快 |
| `RangeCm`、`RadiusCm`、`HeightCm`、`BackToleranceDeg` | 射程、兽体命中半径、发射点高度（厘米）及步射后向容差（度） |
| `ReloadMs` | 枪械换弹时间（毫秒） |
| `Bonus`、`DrawMs`、`HoldMs`、`SpeedCmS` | 长弓蓄力加成、蓄满时间、持弓时限（毫秒）和箭速（厘米每秒） |
| `Bundle`、`Wood` | 一次制箭的支数和耗木量 |

在 F10 搜索 `Bow`、`Rifle`、`Pistol` 或 `LongPistol` 试调。已开始的射击和换弹保持原定时长。枪械命中准星时长用本机的 `Firearms.HitMs`，弓箭用 `Bow.HitMs`。

弹匣余量按角色和枪型分别记录。切换武器后再切回会保留余量，枪支转手时弹匣状态不随物品转移。备弹不限，消耗子弹后按 **R** 换弹。`BlockGun` 是用于积木试射与炮击的独立工具。

### [Weapons.csv](Items/Weapons.csv)　剑的近战判定

每行以唯一的 `Key` 标识一套判定参数。多把剑可引用同一套参数，修改前先查找哪些物品引用了这个键。

| 字段 | 含义 | 当前范围 |
|---|---|---|
| `ReachCm` | 攻击可触及的距离，单位为厘米 | 30–280 |
| `HalfAngleDeg` | 攻击方向两侧各覆盖的角度，单位为度 | 5–85 |
| `OffsetMs` | 接触判定窗口的时间偏移，负值提前，正值延后 | −80 至 150 毫秒，还要满足各段攻击的时间窗口约束 |

例如巡林短剑的 `Attack=RangerBlade`。找到 `Key=RangerBlade` 一行，`155,65,-10` 表示触及 1.55 米、左右各 65 度、接触判定提前 10 毫秒。此表控制命中范围和时机，基础伤害由战斗规则处理。

### [WeaponVisuals.csv](Items/WeaponVisuals.csv)　手持模型与贴图

- `Key` 是唯一外观键，`Hand` 填 `Sword` 或 `Bow`。`Attack` 和 `Visual` 分别查两张表，可以使用不同的键。
- `Mesh` 填 `/Game/MRPGT/StaticMeshes/Weapons/` 下的模型名。`Texture` 填 `/Game/MRPGT/Textures/` 下的贴图名前缀，客户端会拼接 `_BaseColor` 和 `_Normal`。
- `Scale` 为模型缩放比例，允许 0.25–2。巡林短剑使用 `0.85`，对应原模型的 85%。若要同时缩短命中距离，还需调整 Weapons 的 `ReachCm`。

**只改一把剑时**，如果攻击或外观键被多把剑共用，先复制对应参数行，更换 `Name` 和 `Key`，再把目标物品的 `Attack` 或 `Visual` 指向新键。这样其他武器仍使用原参数。

<a id="economy"></a>
## 4. Economy　营地交易和生产配方

### [Shops.csv](Economy/Shops.csv)　每次交易的物品与价格

一行对应一个交易选项。`Kind` 以玩家为视角，`Buy` 表示支付星币买入，`Sell` 表示交出材料换取星币。`Station` 填 `Camp`，`Item` 填[材料英文名](#materials)。

- `Quantity` 是一次交易的份数，范围 1–2048。`UnitPrice` 是每份单价，范围 1–100000 星币。一次交易的总价等于数量乘以单价。
- 例如 `BuySoil` 的数量为 2、单价为 2，点击一次花 4 星币买到 2 份泥土。若只想降低价格，改 `UnitPrice`，保留 `Quantity`。
- 同一种材料可以买卖各一行，分别设置编号、显示名、数量和价格。注意比较买入和卖出的每份价格。

### [Recipes.csv](Economy/Recipes.csv)　工位、产物、数量和耗时

每行描述一份配方。根据 `Kind` 选择制作方式。

| 字段 | `Work` 加工工单 | `Craft` 随身制作 |
|---|---|---|
| `Station` | `Mill` 为通用锯木工位，填写设施编号可限定专用工位 | `Portable` |
| `Product` | 一种材料英文名，如 `Brick` | 当前支持 `SurveyPack` 勘探背包 |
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
## 5. Building　生产设施和墙体加固

### [Facilities.csv](Building/Facilities.csv)　可以建造哪些生产设施

每行定义一种可建造的设施。`Station=Foundation` 表示建在地基上，`Behavior=Mill` 表示复用现有生产设施的放置、交互和工单规则。在空地基附近按 **J** 建厂。每名玩家同时只能拥有一座生产设施，专用工单要求玩家自己的设施编号与配方的 `Station` 一致。新增设施时，同时填写建造费用，并为专用配方设置对应的设施编号。

| 设施 | 建造费用 | 专用工单及产出 |
|---|---|---|
| 锯木厂 `8001` | 木材数量由 `Crafting.MillWood` 控制 | `2006` 用 4 木材批量制成 3 木板，正好够一面榫接木板墙 |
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

### [Walls.csv](Building/Walls.csv)　可选择的墙体加固方案

每行定义一种加固方案。按 **B**，选择「墙壁」和「改石墙」，点击「换料」切换方案，瞄准完整的普通木墙。预览提示中会显示方案名、重量、承载、每格耐久、抗爆减伤和所需库存。确认改建后显示对应表面。已加固的墙不能直接再次加固。

- `Label` 是方案名称，`Behavior` 固定填 `StoneWall`。各方案沿用同一套加固墙承重、碰撞和耐久规则。
- `Surface` 决定建成后的材质，使用下表中的英文值。改建时服务器从方案中选择材质，随构件同步。开洞、分片、脱落和蓝图采集保留原有表面。积木栏按 **C** 切换的积木材质是另一套配置。
- 修改 `Surface` 会同时改变外观和物理参数。只改强度时，调整 WallMaterials 中对应的材质。只改用料时，调整同编号的 WallCosts。新建方案可复制一行，分配新 `Name`、`Id` 和 `Label`，再添加对应的材料行。

| 方案 | `Surface` | 建成后的外观 | 加固一面的用料 |
|---|---|---|---|
| 石墙 `9001` | `Stone` | 灰色大石块、深色灰缝 | 石材用量取自 Business 表的 `Building.StoneWallCost`，可用 F10 临时调整 |
| 红砖墙 `9002` | `RedBrick` | 红砖错缝、浅色砂浆 | 2 砖块 |
| 包铁砖墙 `9003` | `IronBrick` | 红砖、交叉铁带和铆钉 | 2 砖块、1 金属 |
| 榫接木板墙 `9004` | `Timber` | 横铺木板和木纹 | 3 木板 |
| 夯土墙 `9005` | `Earth` | 暖褐色分层夯土 | 4 泥土、1 木材 |
| 木骨灰泥墙 `9006` | `TimberFrame` | 浅灰泥、深色木框和斜撑 | 2 木板、2 泥土 |
| 青板岩墙 `9007` | `Slate` | 青灰色薄岩板叠砌 | 3 石材、1 泥土 |
| 包铜木墙 `9008` | `Copper` | 竖向铜板和斑驳铜绿 | 1 木板、2 铜矿 |
| 铆接钢板墙 `9009` | `Steel` | 冷色钢板、板缝和角铆钉 | 2 金属、1 铁矿 |
| 釉面拼花墙 `9010` | `Mosaic` | 青白菱形砖和金色点缀 | 2 砖块、1 铜矿 |
| 石笼墙 `9011` | `Gabion` | 菱形网包裹碎石 | 2 石材、1 金属 |

例如要建包铜木墙，在营地补购 1 木板和 2 铜矿，或从选矿棚的 `2010` 工单获得铜矿。选中 `9008` 后系统按该方案的用料扣除库存，并显示 `Copper` 表面。若只将这一行的 `Surface` 改为 `Steel`，以后改建的墙会采用钢板的外观和物理参数，费用仍由 `OwnerId=9008` 决定。

在现有样式之间切换只需改表并导入。新增纹理样式需要同步维护[表面编号](../Source/GalaxyHavenGameplay/Public/Building/GHWallSurface.h)和[墙面材质生成脚本](../Scripts/create_wall_material.py)，重新编译 Editor 并生成材质。编号会写入蓝图，旧编号不能挪用。旧版蓝图中的石墙沿用 `Stone`。

### [WallMaterials.csv](Building/WallMaterials.csv)　墙材的重量、承载和抗爆

每种材质必须有且仅有一行。以 `Surface` 为索引，多条加固方案可以共用一行。保留 `Wood` 给初始木墙和门框，不能将它填入加固方案。新增表面编号时也要补齐这张表。以下是游戏初始平衡值，便于比较建造负担和防护效果。

| 墙材 | Surface | 整墙 kg | 承载 kN | 每格耐久 | 每击减伤 | 击穿次数 |
|---|---|---:|---:|---:|---:|---:|
| 基础木墙 | `Wood` | 560 | 36 | 100 | 0 | 1 |
| 石墙 | `Stone` | 840 | 54 | 200 | 25 | 3 |
| 红砖墙 | `RedBrick` | 750 | 46 | 150 | 15 | 2 |
| 包铁砖墙 | `IronBrick` | 980 | 64 | 270 | 30 | 4 |
| 榫接木板墙 | `Timber` | 480 | 33 | 85 | 5 | 1 |
| 夯土墙 | `Earth` | 930 | 42 | 130 | 10 | 2 |
| 木骨灰泥墙 | `TimberFrame` | 620 | 40 | 120 | 10 | 2 |
| 青板岩墙 | `Slate` | 890 | 56 | 220 | 20 | 3 |
| 包铜木墙 | `Copper` | 690 | 45 | 170 | 20 | 3 |
| 铆接钢板墙 | `Steel` | 1180 | 78 | 360 | 40 | 6 |
| 釉面拼花墙 | `Mosaic` | 790 | 47 | 160 | 15 | 2 |
| 石笼墙 | `Gabion` | 1100 | 60 | 280 | 35 | 5 |

这四个数值字段都填整数。

- **MassKg** 取 1–100000。标准整墙为 17 × 13 共 221 格，实际质量等于整墙质量乘以实心格数再除以 221。开洞、加长、分片和脱落都按留下的格子计重。未击穿的格子保留全部质量。石墙开掉 77 格门洞后约重 547 公斤。
- **CapacityKN** 取 1–10000。静态支撑计算把自重和上层传来的荷载一起核算，每公斤折合 0.0098 千牛。墙顶接头、墙脚支撑和地基承载仍需满足原有条件。加大重量会给下层结构增加负担。
- **MaxHP** 取 1–65535，表示每个实心格的满耐久。**BlastReduction** 取 0–99，每次命中固定抵消这么多点爆破伤害。标准爆破威力是 100，同一个格子每次扣 `100 − BlastReduction` 点。击穿次数等于 `MaxHP ÷ (100 − BlastReduction)` 向上取整。

例如钢板墙每次损失 60 点，第五击还剩 60 点，第六击才穿。若想让钢板墙经受四次命中后在第五击穿透，保持减伤 40，把 `Steel` 的 `MaxHP` 调为 300，按上面的导入步骤生成资产，并重启使用同一批资产的服务端和客户端。不要修改 `Comment` 来调数值。

**实战操作**　从建造页选择「爆破」，重复瞄准同一位置。服务端按球体与墙格盒的交集计算命中。受损区域变暗，耐久降至零才移除碰撞并重新计算支撑。选择「补墙」刷过受损位置可以恢复耐久，并按原规则补回缺口。刷子外的伤痕保留，墙片分裂时各自继承。蓝图记录表面和形状，新建的墙格从满耐久开始。

这些参数用于建造页的墙体和爆破。三维积木的试射和炮击也按固定值减伤，积木仍使用自己的体素质量、承载和 F10 耐久调参。柱、梁、屋顶继续按构件结算。

### [WallCosts.csv](Building/WallCosts.csv)　加固一面墙的费用

`OwnerId` 指向 **墙体方案 Id**。每种材料一行，`Quantity` 为正整数且不能超过该材料的库存容量。红砖墙 `9002` 消耗 2 砖块，包铁砖墙 `9003` 消耗 2 砖块和 1 金属。

默认石墙 `9001` 必须保留 `Stone` 和 `Building.StoneWallCost` 这对配置。需要另一套材料组合时，新增独立墙体编号和对应的费用行。

蓝图保留墙体方案编号。新建和原址补建按本次新增件查询服务端发布的当前报价，旧件不重复扣费。比如一面钢板墙 `9009` 加一面石笼墙 `9011`，合计消耗 3 金属、1 铁矿和 2 石材。任一种材料不足或报价过期时，整批不施工、不扣料。旧图中的石墙沿用 `9001`，其他旧墙需要按表面唯一匹配启用的方案。已停用、材质不符或无法确定方案时，请确认配置并重新采集蓝图。

<a id="combat"></a>
## 6. Combat　技能和效果

### [Skills.csv](Combat/Skills.csv)　玩家能学什么技能、如何移动

当前 `Behavior` 支持 `Dash` 位移。按 **J** 在营地学习技能，默认疾步 `3001` 绑定 **L**，同类技能可从面板施放。新增一行可以配置不同的位移距离、时长和代价。新增治疗、召唤等其他行为需要先在游戏代码中实现。

| 字段 | 填写内容 | 奔袭 `3003` 的例子 |
|---|---|---|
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
## 7. World　委托、怪物和战利品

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

- `Behavior` 当前支持 `Defeat`，即击败指定怪物。`MonsterId` 只能指向 Monsters 中的 `Training` 目标。
- `Target` 是完成所需的击败次数，范围 1–100。`Reward` 是交单时发放的星币，范围 1–1000000。玩家接单时会保存目标和报酬。
- 「矿道守卫」要求击败 1 只铁背兽，交单获得 160 星币。改成击败 2 只就把 `Target` 改为 `2`。若要调整击败时得到的矿石，去改 LootEntries。

### [Monsters.csv](World/Monsters.csv)　训练兽与野外生物的战斗数值和刷新

| 字段 | 含义 | 铁背兽 `6003` 的例子 |
|---|---|---|
| `Behavior` | 营地召唤填 `Training`，野外游荡填 `Wild` | `Training` |
| `Health` | 生命上限，1–100000 | `180` |
| `Power` | 训练反击力 0–10000，野外撕咬伤害 0–1000 | `16` |
| `RespawnMs` | 倒地后再次刷新的等待时间，100–300000 毫秒 | `12000`，即 12 秒 |
| `TableId` | 引用 LootTables 中的掉落组 | `7003` |

保留训练兽 `6001` 和至少一种 `Wild`。添加野外变体时可复制岩背狼，改行名、编号、显示名、战斗数值和掉落组。服务端生成种群时从野外定义中选取物种。增加定义不会直接提高每个区域的数量上限。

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
| `Material` | 掉落的材料英文名 |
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

同一列可以出现固定数值和已注册的调参键。例如疾步的速度填 `Dash.SpeedCmS`，运行时使用对应 F10 参数。奔袭的速度填 `1900`，调整该参数不会改变奔袭。新增独立条目时可直接填数字。每个注册的业务键都需要至少一处有效引用，若把最后一处引用改成数字，调参索引检查会报错。写在 `Label` 或 `Comment` 里的键不计入引用。

以下是现有表中的常用绑定。每个字段只接受该字段允许的键，大小写要与原表一致。

| 要调整的内容 | 对应字段 | 调参键示例 |
|---|---|---|
| 长弓和枪械 | RangedWeapons 的伤害、间隔和容量等 | `Bow.Power`、`Rifle.IntervalMs`、`Pistol.Capacity` |
| 骑士长剑判定 | Weapons 的距离、半角、偏移 | `Melee.SwordReachCm`、`Melee.SwordHalfAngleDeg`、`Melee.SwordOffsetMs` |
| 营地买入金属和砖块 | Shops 的 `UnitPrice` | `Economy.BuyMetalPrice`、`Economy.BuyBrickPrice` |
| 锯木原料、产量和工时 | RecipeInputs 的木材用量，Recipes 的产量和时长 | `Crafting.OrderWood`、`Crafting.OrderPlanks`、`Crafting.OrderDurationMs` |
| 建厂和改墙 | FacilityCosts 和 WallCosts 的 `Quantity` | `Crafting.MillWood`、`Building.StoneWallCost` |
| 疾步学习和施放 | Skills 的学习价格，Effects 的消耗和冷却 | `Journey.LearnPrice`、`Dash.Cost`、`Dash.CooldownMs` |
| 委托和训练兽 | Quests 的目标和奖励，Monsters 的生命值 | `Quest.QuestTarget`、`Quest.QuestReward`、`Training.MaxHealth` |
| 野兽 | Monsters 的生命、撕咬伤害和复活时间 | `Wildlife.MaxHealth`、`Wildlife.BitePower`、`Wildlife.RespawnMs` |
| 训练兽金属掉落 | LootEntries 的 `Weight` | `Loot.LootOne`、`Loot.LootTwo`、`Loot.LootThree` |

### 数量能否放进背包

检查一笔交易、一次采集、制箭、造箱、一座设施、一面墙、一份掉落或一个工单的各项数量。木材使用 `Inventory.WoodLimit`，其余材料使用 `Inventory.MaterialLimit`。同一材料既是原料又是产品时，分别检查投入与产出。整笔数量可以等于上限。比如木材上限为 10 时，单次锯木用料改为 11 会被拒绝。

导入时检查表内初值和项目中保存的容量。F10 调数量和调容量都会复核整批候选值，降低上限还要保证现有库存、工单退款和成品可容纳。保存项目设置时会按 CSV 默认用量再次检查，避免重启清除临时调价后出现无法执行的配方。

### [Business.csv](Tuning/Business.csv)　可调业务参数的唯一数值来源

`Name` 是表内唯一行名，`Key` 对应上表稳定键，`Value` 是默认数值，`Comment` 可留空。原业务行保留键名。每个键只登记一行，按登记的整数或小数格式填写，单位不写入 `Value`。导入时校验漏项、重名、越界、错误类型和跨表约束。

例如要把训练兽的生命上限从 120 改为 150，保留 Monsters 表里的 `Training.MaxHealth`，只改 Business 表中该键的 `Value` 并重新导入。要先试手感，按 F10 搜索稳定键调到 150，下一次出生时生效。按重置或重启后恢复到导入值。多行引用同一键时会一起调整。

**看懂 F10 的数值**　每行显示本局值、基线来源、作用范围和生效时机。业务键的基线是已导入的表值。项目设置、本机选项和服务端同步值可按来源区分。本局覆盖不改变 CSV。若角色有单独设置，请同时看个人值。练习专用的护甲参数只在开启练习时生效，普通战斗和野兽攻击仍按常规护甲结算。

F10 的「保存配置」只保存允许持久化的项目设置。旧 [DefaultTuning.ini](../Config/DefaultTuning.ini) 里的业务键会被跳过，其他合法设置继续生效。移动、镜头等手感参数直接使用 [UE 项目设置与参数声明](../README.md#业务默认值与手感调参)，不需要补入 Business。

新增业务键时按[扩展配置与验证](../README.md#扩展配置与验证)登记 `GH_CSV`、填写默认值并接入对应业务字段。新增可调列还需同步 [BUSINESS_FIELDS](../Tests/check_debug_catalog.py)。在项目根目录执行 `python3.14 Tests/check_debug_catalog.py` 可检查注册表、默认值和实际引用。导入时 UE 会再检查各列允许的键及跨表约束。

<a id="errors"></a>
## 9. 常见问题

| 遇到的情况 | 优先检查 |
|---|---|
| 找不到 Editor 或脚本 | 确认当前目录有 `Scripts/workspace.py`，`UE_ROOT` 下有 `Engine`，本机已编译 GalaxyHavenEditor |
| 导入提示未知列、列数错误或缺列 | 检查首列 `Name`、末列 `Comment`、英文逗号和引号。空备注也要保留最后一个单元格 |
| 出现重复行名或重复编号 | 区分表内 `Name` 和跨表 `Id`。复制行时同时检查这两个字段，确认没有重复追加示例 |
| `OwnerId` 无效或缺少材料 | 确认指向正确的配方、设施或墙体。每个主表条目都应有自己的用料明细 |
| 工单提示 `Station` 无效 | 先确认 `Work` 或 `Craft`，再检查工位写法。指定编号时，关联设施要存在，启用中的工单还要求设施启用 |
| 不能导入某个数值 | 检查单位、整数范围和参数键。毫秒数不要附加 `ms`，材料使用区分大小写的英文名 |
| 出现未注册的业务表 | 检查是否把备份 CSV 也放在了 `GameData` 中。导入器会递归扫描所有 CSV，备份请放到目录外 |
| 导入成功但游戏中没有变化 | 确认改的是正式表，检查 `Enabled`、关联编号、F10 绑定和进程重启情况。旧订单和已接委托会保留创建时的部分数值 |

若导入失败，先查 `Saved/Logs/GHImportData.log` 中最早出现的表名、行号、编号和字段。整批 CSV 校验失败时不会写入任何资产。若在保存资产阶段失败，修复文件占用或写入权限后重新执行导入。更多工程说明见[项目 README](../README.md#csv-配置与-datatable-导入)。
