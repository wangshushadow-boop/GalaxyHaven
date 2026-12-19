# GalaxyHaven 地表 HUD 与通用快捷栏实施单

**临时任务 · 地表界面、绑定和数字键选物已实现**　见[验收记录](验收记录.md)和第 5 节。先读[项目约定](../../AGENTS.md)、[项目首页](../../README.md)和下文涉及的代码。以当前工作树为准，先看 `git status --short` 和相关文件的差异，保留已有武器、背包、蓝图及建造改动。

## 1. 先跑通这个场景

一服双端进入共享星球。甲按 1 拿起挖掘镐，再打开背包。下方第 1 格显示当前手持，甲从右侧背包把横梁拖向第 8 格。松手前显示下图，松手后横梁留在第 8 格，原背包条目仍在，甲仍拿着镐，背包保持打开。乙的快捷栏、两人的库存、场景建筑均无变化。换成铜矿再拖到第 8 格，应拒绝并保留横梁。关包按 8，甲直接预览横梁，按 1 换回镐。

![目标画面，横梁正拖向第 8 格，当前手持挖掘镐](Hotbar-Beam.png)

[原尺寸参考图](Hotbar-Beam.png)为 1670 × 941 的概念图。以构图、层级、物品和反馈为准。不要把整图贴入 HUD，也不用制作图中的山湖、角色和场景资产。

| 范围 | 本期约定 |
| --- | --- |
| 要交付 | 地表主界面、常驻十格栏、保留原布局的完整背包、背包拖入绑定与替换、当前物品与拖放反馈、自动化和联机截图 |
| 统一界面 | 工具、武器、构件混放。拿起不同物品时只更新当前项和上下文反馈。没有固定分类槽、模式标签、单独的建造快捷栏或“进入／退出建造模式”要求 |
| 数字键选物 | 关包后按 1 至 9、0 按槽位拿起手持物或直接预览构件。保留既有滚轮、左右键和收起键 |
| 保留现有玩法 | 不改积木消耗、物品加工、装备权限、蓝图、战斗、网络协议或存档。只在联机客户端实施，不改 GameTools、引擎、专服或历史资料 |

## 2. 哪些东西能拖进来

**只收手持即可使用的物品，以及选中后能直接预览放置的成品构件。** 需要先加工、合成或转化的物品一律拒绝。以最后一张图处理原料。当前游戏可以将木材、石材、铁矿、铜矿拖到地基上铺积木，这个旧入口继续可用，四种散料本期均不进快捷栏。此决定只影响快捷栏，不能删掉原有材料施工能力。

| 来源与条目 | 处理 |
| --- | --- |
| 玩家背包里的手持物 | 允许 `Dig` 挖掘镐、`Gun` 试射枪、`Fill` 填土铲、`Tunnel` 钻机、`Sword` 长剑、`Bow` 长弓。以背包实际拥有为准 |
| 可直接预览的构件 | 允许 `Foundation` 地基、`Wall` 墙壁、`Post` 立柱、`Beam` 横梁、`Roof` 屋顶。沿用背包中的构件入口，无需新增可交易的构件库存 |
| 建造页的额外构件 | 建议同样允许走 `PartFor` 且在当前建造目录中可直接选取的 `Deck`、`StairDeck`、`Stairs`、`Fence`、`Decor`。它们有目录入口，没有真实背包格。材料是否够用仍由原放置流程检查 |
| 原料及加工材料 | 拒绝 `Wood / Soil / Stone / Iron / Copper / Plank / Metal / Brick`。数量充足也不放行 |
| 其他 | 拒绝所有穿戴品、饰品、勘探背包、私人箱子入口、蓝图按钮、配方、拆除、开洞、补墙、墙格、爆破、绞盘、积木工具等命令，以及空格、未知条目、私人箱子内容和拆分中的物品 |

实现时把“类型允许”和“来源有效”分开检查。以 [GHBagSlots.h](../../Source/GalaxyHavenGameplay/Public/Inventory/GHBagSlots.h) 的 `IsHandItem` 和 [GHFieldPack.cpp](../../Source/GalaxyHavenClient/Private/Inventory/GHFieldPack.cpp) 的 `PartFor` 为基础，在客户端集中判断。普通格要求最新 `Layout` 中仍为有效背包格、条目相同、数量大于零。目录项单独确认来自可见目录。新条目默认拒绝，新增可用种类时同步补测试。

- `Draggable` 包含场景用原料，且漏掉手持物。`CanDrop` 表示能否丢下。两者都不能直接当快捷栏准入条件。
- 背包中置灰、悬停判定、松手复核共用同一规则。灰色只表达不能绑定，不要禁用条目本来的整理、穿戴、拆分、拖到场景等功能。

## 3. 界面交付标准

- **地表常态**　左上保留星球标识，顶部居中罗盘，右上保留背包和星图入口，左下生命和体力。生命、体力读当前角色并沿用 [GHCampPanel.cpp](../../Source/GalaxyHavenClient/Private/Journey/GHCampPanel.cpp) 的上限来源。未接管角色时不显示假数值。场景中心留给准星与当前工具预览。
- **底栏**　底部居中单排十格，依次标 `1 2 3 4 5 6 7 8 9 0`。参考图中整栏约占屏宽 63%、屏高 13%，离底边约 4%。小方格等大、深蓝半透明底、细青边，白色数字放左上角。空格保留数字，物品以缩略图为主。没有对应数量的工具和构件不显示虚构数量。
- **背包**　地表背包默认靠右，打开后底栏仍完整可见。使用现有六列网格，普通 30 格，勘探背包额外两格可滚动或自适应。保留分类、整理、角色与穿戴、手持栏、丢下、废弃确认和私人箱子入口。沿用原背包布局，角色预览和八个装备位始终显示，窗口在快捷栏上方等比缩放。保留标题拖动，窗口边界避开底栏。下沿文案用“仅限手持物品和可直接放置的建材”。
- **反馈**　当前手持或正在预览的构件为金黄，空手且无构件预览时不亮。能绑定的目标格与拖动源显示青色轮廓，跟随指针显示同一图标。拒绝时显示禁用标记和简短原因，不能只靠颜色。拖放结束后清掉临时轮廓，恢复真实选中态。
- **遮挡**　开包时隐藏施工准星与冗长操作教学。星图、营地、私人箱子、蓝图编辑器等不接收快捷栏投放。联机地表外不新增快栏。按实际 Slate 几何和 DPI 缩放，勿把参考图坐标写成命中区域。

## 4. 按顺序实施

### 4.1 先做客户端绑定和测试

以下为实现默认值，供接手者复现参考图。槽位内容允许用户替换，不限制哪格能放哪类物品。

| 键帽 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 首次示例 | 镐 | 试射枪 | 地基 | 墙壁 | 铲 | 立柱 | 钻机 | 空 | 空 | 空 |

1. 在 `GalaxyHavenClient` 新增小型十格绑定数据，按本地玩家、本次连接隔离。只存 `GH::Pack::EEntry` 引用或空值，不存背包下标、数量、副本或控件指针。注意枚举零值是 `Wood`，显式初始化为空。当前同类手持物唯一，暂不引入实例搬运。
2. 首个有效库存快照到达后仅初始化一次，缺少的条目留空。角色初始仍空手。关包、整理、刷新、切页和往返星图不重置。可由 [SGHGalaxyMap](../../Source/GalaxyHavenClient/Private/Galaxy/SGHGalaxyMap.cpp) 持有并传给地表视图，`VisitHome` 会重建 `SGHPlanetView`。禁止用静态全局数组。断开后无需持久化。
3. 按目标格覆盖绑定，同格同物为无变化。建议同一物品移到另一格时清掉原绑定，避免双重高亮。被覆盖的物品仍留在背包。绑定物暂时丢失时保留灰色占位，重新获得后恢复。目录项按目录可用性刷新。
4. 以 `HeldEntry()` 和实际生效的构件预览状态派生高亮。使用 [GHHandSlots.h](../../Source/GalaxyHavenGameplay/Public/Inventory/GHHandSlots.h) 现有映射。不要凭历史 `Part` 或最近拖入的格号点亮。只绑定，不调用换装、移物、丢弃、施工或其他 RPC，不改 `FGHBagLayout`、`Version`、`Revision` 或建筑版本。

### 4.2 接入 Slate

| 入口 | 工作 |
| --- | --- |
| [GHFlightHUD.cpp](../../Source/GalaxyHavenClient/Private/Planet/GHFlightHUD.cpp) 的 `BuildHUD` | 加入单独的快捷栏控件。避开现有 `bBagOpen` 隐藏的底部容器和背包遮罩。在背包可见时仍保留底栏的几何与可见性，拖动图标置于最上层且不拦截命中 |
| [GHFieldPack.cpp](../../Source/GalaxyHavenClient/Private/Inventory/GHFieldPack.cpp) 的 `BuildWindow / FillGrid / MakeTile / Art` | 仅调整地表分支。复用图集和 [SItemArt](../../Source/GalaxyHavenClient/Private/Inventory/SGHItemArt.h)，共享图标解析，保证画刷与纹理生命周期覆盖控件。保留测试标签。星图背包传入的 `View` 可为空 |
| [SGHMovableWindow.h](../../Source/GalaxyHavenClient/Private/Galaxy/SGHMovableWindow.h) | 地表背包优先使用已有 `.Right(true)`，为底栏预留高度。不要把所有可移动窗口一起改到右侧 |

先验证一屏可见、十格命中、图标和高亮，再接拖放。不要每帧重建背包、重新导入图集或全量查找 Slate 控件。快捷栏样式或内容在绑定、快照、手持状态、拖动目标变化时更新。

### 4.3 在现有拖动链路分流

从 [GHBagInput.cpp](../../Source/GalaxyHavenClient/Private/Inventory/GHBagInput.cpp) 的 `Begin / MovePointer / Finish`，追到 [GHBagPlacement.cpp](../../Source/GalaxyHavenClient/Private/Planet/GHBagPlacement.cpp) 的 `PressEntry / AimEntry / DropEntry / CancelEntry`，以及 [SGHPlanetView.cpp](../../Source/GalaxyHavenClient/Private/Planet/SGHPlanetView.cpp) 的鼠标事件与 `Tick`。

**最容易误建的路径**　当前地表由 `SGHPlanetView` 捕获鼠标。整堆材料或构件一离开背包，`bPulling` 就可能为真，背包随即隐藏，`Tick` 开始算场景预览。只给快捷格加 `OnDrop` 或只在 `Finish` 里判断会漏掉这条路径。

1. **起拖**　保留现有点击与拖动阈值。记录条目、来源格或目录标识、开始时的布局版本。真实背包格与目录按钮都要经过统一的地表投放判定。手持物即使不支持拖到场景，也能拖向底栏。
2. **移动**　使用屏幕指针与实际槽位 `GetCachedGeometry().IsUnderLocation` 判定。进入底栏区域时优先于场景，已进入 `bPulling` 也要重判。恢复背包和指针，清理旧场景预览、笔刷与搬运姿态，抑制 `AimEntry`。保留拖动源。普通跨越空白再进底栏必须有效。离开底栏后按当前位置恢复背包内拖动或原有场景预览。
3. **松手**　先按本次松手位置重算，覆盖无中间移动事件的快速拖放。命中底栏后先消费事件，再校验版本、源、目标和资格。有效才更新绑定。非法物品、底栏间隙、锁定或失效目标都只取消本次投放，不得落到后方场景或触发装备、丢弃。底栏外沿用原路径，场景施工仍在松手时重新求交。
4. **清理**　成功、拒绝、右键、Esc、失焦、丢失捕获、源版本变化和离开地表均清理拖动图标、临时目标、`PressedEntry`、`bPulling` 和捕获。尤其检查 `SFieldPack::Tick` 因版本变化重置源时父视图仍有待放置条目的情况。保持原来拆堆、取消和窗口关闭语义。

## 5. 数字键选物与输入边界

`SGHPlanetView::OnKeyDown` 在背包、拖动、营地和蓝图输入处理后，将主键盘的 1 至 9、0 对应到第 1 至 10 格。通过 `UseHotbar` 读取本机绑定，按当前背包快照、角色动作和装备条件复核。空槽、暂时失效的绑定、自动重复和已选中的物品保持原状。

手持物复用 `UseEntry` 和原有装备同步。构件复用 `SelectPart` 和 `SelectAction`，空手、持工具或已有预览时都可直接选取。切换清理旧瞄准、按压和连放状态。预览期间左键确认才提交，仍由专服裁决。保留建造页、积木、改建和绞盘的原入口。拆除、开洞、补墙、墙格和爆破从背包选择，不占用固定数字键。

## 6. 验收与交付

| 检查 | 预期结果 |
| --- | --- |
| 准入与边界 | 表驱动覆盖六个手持项、五个基础构件、目录项与全部拒绝类。测首尾格、越界、空源、同物重复、替换、移位、失效后恢复。拒绝时十格与原库存完全不变 |
| 真正的鼠标拖放 | 通过 Slate 标签找控件并用其屏幕中心投放。测慢拖经过可施工地面、快速拖、经过场景再回栏、在格间松手、取消和拖动中刷新。合法拖放只改预期绑定，非法拖放无副作用。额外验证直接拖到场景仍只施工一次 |
| 键盘选取 | 两端按 8 分别预览自己绑定的横梁和屋顶，9 选楼板，0 取弓。检查从手持切换到预览、从预览切回手持、空槽和同格重复按下、背包与拖动期间按键、预览后左键只提交一次 |
| 相邻功能 | 验证普通背包、勘探背包扩展格、筛选、整理、拆堆、穿戴、手持、私人箱子、废弃确认、蓝图和星图往返。绑定跟随物品，不能跟着格子换物 |
| 联机隔离 | 同一专服下甲乙配不同第 8 格。甲绑定前后对照双方格子、背包布局与库存版本、手持物、建筑版本及地形。乙看不到甲的配置，未产生施工或换装请求。再经原有入口正常装备和施工，确认远端仍同步 |
| 视觉与开销 | 以 1280×720、1920×1080 和非默认 HUD 缩放检查底栏与窗口不重叠，数字、拖动图标与落点一致。保存关包、横梁悬停第 8 格、放入后、拒绝原料四张图。记录连续拖动时 Slate 更新开销或说明测量限制 |

[GHHotbarTest.cpp](../../Source/GalaxyHavenClient/Private/Tests/GHHotbarTest.cpp) 包含绑定规则测试和一服双端的 `GalaxyHaven.Network.Hotbar`。[GalaxyMapTest.cpp](../../Source/GalaxyHavenClient/Private/Tests/GalaxyMapTest.cpp) 覆盖实际放置与施工工具。[verify_journey.py](../../Tests/verify_journey.py) 为快捷栏测试专服开启 `-GHFullBag` 以提供铜矿，使用 `-GHWildPeace` 排除野兽攻击对手持同步的干扰。默认使用 1000×720 离屏窗口。

在 GalaxyHaven 根目录用 PowerShell 执行。本机使用 `python3.14`，其他环境可替换为项目支持的 Python。引擎放在当前工作区的 `ThirdPart` 下时，先设置本进程的 `UE_ROOT`。

```powershell
$env:UE_ROOT = (Resolve-Path ..\ThirdPart\UnrealEngine).Path
python3.14 Tests/check_layout.py
python3.14 Scripts/workspace.py build tools
python3.14 Scripts/workspace.py build editor
python3.14 Scripts/workspace.py build client
python3.14 Tests/verify_journey.py PackActions FieldPack WorkPose ToolPose WeaponArt
python3.14 Tests/verify_journey.py PlacementInput ContinuousPlacement DragWall BlueprintLibrary
```

下面第一条在注册新用例后执行。第二条用于有渲染的一服双端手动核对与截图。普通服没有初始铜矿时可用已有木材验证同类拒绝。

```powershell
python3.14 Tests/verify_journey.py Hotbar
python3.14 Scripts/workspace.py run multiplayer --seed 2026
```

交接时列出改动文件、实测命令与结果、截图和未验证项。明确区分已完成的界面与绑定、现有建造规则、尚未接入的输入操作。此目录仅供实施参考，图片不进入游戏资源包。
