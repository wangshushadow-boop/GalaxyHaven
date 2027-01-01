# GalaxyHaven 设计审查

审查范围：只读核对 `/agent/repos/GalaxyHaven`（`/workspace` 指向同一仓库）的约定、文档、模块边界、权威提交、星球同步、存档与协议。未改代码，未提交，未开 PR。

审查基准以 `AGENTS.md` 为准：只维护专用服务端与客户端联机版；`GameTools` 承载可复用纯 C++20 规则；`GalaxyHavenGameplay` 承载双端共享规则；`GalaxyHavenClient` 与 `GalaxyHavenServer` 彼此独立并依赖 Gameplay；Gameplay 不得反向依赖专属模块。

---

## 结论摘要

编译期模块方向基本符合约定。联机权威、星球描述核对、正式存档拒绝坏档、调试隔离，在源码里都能对上。

真正的设计问题集中在四处：

1. `docs/` 里多份“当前实现”说明仍停留在旧阶段，和 README、存档代码直接冲突。
2. 登录与票据在 Shipping/Test 被编译掉，打包目标无法按现有协议进服。
3. 非专服仍保留本地落地、默认重生和星图生成路径，和“不再维护单机”不一致。
4. README 把 `ProjectVersion` 写成联机协议版本，源码并不读取该字段；并发修订规则也已从“全局过期”改成按区域判断，README 未跟上。

严重级别计数（已确认）：**高 2，中 8，低 5**。另有若干未能在本环境验证的怀疑项。

---

## 审查方法与限制

已阅读：

- `/agent/repos/GalaxyHaven/README.md`
- `/agent/repos/GalaxyHaven/AGENTS.md`
- `/agent/repos/GalaxyHaven/docs/` 全部 8 个文件
- 四个 `*.Build.cs`、四个 `*.Target.cs`、`GalaxyHaven.uproject`
- 权威、落地、地形同步、角色存档、登录、施工与采集提交相关源码

已运行：`python3 Tests/check_layout.py`。39 项中 38 项通过；失败项是 `test_tools_headers`，原因是本机没有平级 `GameTools` 工作树，不是 Gameplay/Client/Server 互相 include。

未能验证：

- 本环境没有 Unreal Engine 5.9，也没有 `UE_ROOT`。未编译 Editor/Game/Client/Server，未做一服双端联调，未跑星球校验值或存档事务的运行时用例。
- 平级 `GameTools` 仓库不在本工作区，无法打开规则库源码核对“纯 C++20、无引擎类型”。
- 下文凡写“运行时是否触发”，都只根据静态代码路径判断。

---

## 设计做对的地方

- **模块编译方向清楚。** Client/Server 的 `Build.cs` 只依赖 Gameplay；Gameplay 不依赖两端专属模块，也不依赖 Slate/UMG。`.uproject` 用 `TargetAllowList` 把 Client 排除出 Server 目标、把 Server 排除出 Client 目标。Game/Editor 同时装两端，符合约定。
- **专服权威路径完整。** 登录、落地、施工、营地请求都要求 `NM_DedicatedServer`。客户端 `CanSendInput()` 只在 `NM_Client` 为真。建造和营地有操作号、回执缓存和同号重放。
- **星球生成按描述独立重建。** 专服下发 `FGHPlanetGeneration`（编号、直径、地表种子、模板、`ConfigCRC`、`GeneratorVersion`、候选序号）。客户端重建后回报几何/材料/地标/生态摘要，不一致则拒绝降落。
- **正式存档失败不会当成新角色。** `FGHCharacterStore::Read` 在版本、CRC、反序列化失败时返回 false；`FGHPlayerSlot::Load` 把失败转成拒绝登录。仅“查无此行”才走开局。坏档、缺配对库、调试开关打开正式库，都有拒绝路径。
- **公共采集先写档再改现场。** `UGHPlayerSession::CommitHarvest` 在非家园星球先 `SaveCandidate`，失败则不消耗树木或地形。
- **家园世界与角色可同事务提交。** 家园施工成功后 `CommitCharacter`；写失败会隔离该星，避免另一名玩家把未入账世界写回。

---

## 已确认问题

### 高

#### H1. `docs/` 把过时方案写成当前实现

**意图：** `AGENTS.md` 写明当前功能以 README 和代码为准，`docs/` 提供方案与历史资料。读者应能据此判断现在有没有跨进程存档、家园和航班。

**实际：** 下列文档的开篇“当前实现/现状”与 README、存档代码矛盾。

| 文件 | 文档声称 | 当前代码/README |
| --- | --- | --- |
| `/agent/repos/GalaxyHaven/docs/world.md` | 本机专服可同时运行 H1、A1、A2；旅行费用、私人归属、多人争夺和跨进程存档属于后续设计 | README 与 `GHCharacterStore`、`GHHomeStore` 已实现正式角色档、H2/H3 租购、航班费用、F1 争夺。正式目录含 C、A1、A2、B1、H2、H3；H1 只在 `Config/TestHome.ini` |
| `/agent/repos/GalaxyHaven/docs/adventure.md` | 进度仅在本次会话内有效 | 角色档第 9 版保存委托、技能、已领记录 |
| `/agent/repos/GalaxyHaven/docs/first-journey.md` | 购星和跨进程存档尚未开放 | 同上 |
| `/agent/repos/GalaxyHaven/docs/economy.md` | 经济设计草案；当前在公共营地交易，个人存储用私人箱子 | 已有家园租购、农场、星际市场；文中 100 星币购星也与 `DefaultGame.ini` 的租金 200、买断 1000 不符 |
| `/agent/repos/GalaxyHaven/docs/building.md` | 建造场景和私人箱子不跨进程保存 | 这对自动化建造会话成立，但正式家园会把地形、建筑、箱子写入 `Homes.world`。文档未区分这两种会话 |

**为何是问题：** `AGENTS.md` 让开发者先读 README 和 `docs/`。这些开篇会让人按“无存档、无家园、无付费航班”改协议或验收，和现行联机规则冲突。`docs/controls.md`、`docs/module-boundaries.md` 大体跟上了现状，更说明问题出在未同步的旧文档，而不是整个 docs 目录都只是历史附录。

#### H2. Shipping/Test 构建无法完成现有登录

**意图：** 专用服务端校验身份后分配角色。README 还写了打包发布步骤。

**实际：**

- `/agent/repos/GalaxyHaven/Source/GalaxyHavenServer/Private/Players/GHOnlineSession.cpp` 的 `GH::Players::IdentifyPlayer`：非 Shipping/Test 才接受 64 字符票据、专服、回环地址和 `MULTIHOME=127.0.0.1`；`#else` 分支直接 `return INDEX_NONE`。
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Galaxy/GHPlayerConnection.cpp` 的 `AGHInventoryPlayerController::BeginPlay`：Shipping/Test 下客户端票据保持空串，仍调用 `ServerIdentify`。
- 同文件 `IdentifyPlayer` 的注释写明：尚未接入可信账号服务时，公开服拒绝登录。

**为何是问题：** 当前联机入口完全绑在开发期本机票上。一旦打出 Test/Shipping，所有登录都会失败。这不是“以后再做账号”的注释问题，而是现有协议在发布配置下没有可用身份通道。本环境无法打包验证，但编译分支本身是确定的。

---

### 中

#### M1. Gameplay 承担了大量本应属于 Server 的权威提交

**意图：** `AGENTS.md` 规定 `GalaxyHavenServer` 负责服务端专属校验、权威状态提交和存档接入；Gameplay 负责双端共享规则。

**实际：** 存档实现和部分裁决入口在 Server，例如：

- `/agent/repos/GalaxyHaven/Source/GalaxyHavenServer/Private/GalaxyHavenServerModule.cpp` 绑定 `FGHCharacterRecord::Read/Write`、`FGHBuildAuthority::Decide`、`FGHJourneyService::Decide`
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenServer/Private/Building/GHBuildAuthority.cpp`

但提交主体大量留在 Gameplay，并用运行时网模式守卫：

- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Building/GHBuildRequest.cpp` 的 `CommitPlacement`、`ServerBuild_Implementation`
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Planet/GHTerrainToolComponent.cpp` 的 `ServerEditTerrain_Implementation`
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Galaxy/GHPlanetLanding.cpp`
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Players/GHCharacterRecord.cpp` 的 `Persist` / `CommitCharacter`
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Journey/GHJourney.cpp` 的 `ServerAct_Implementation`

`/agent/repos/GalaxyHaven/docs/module-boundaries.md` 已把这种“Gameplay 组件可执行专服提交，写入前复核权限”写成现状。Client 目标仍会编译这些权威分支，只是运行时走客户端复制路径。

**为何是问题：** 模块边界从“Server 提交、Gameplay 共享规则”滑成“Gameplay 里用 `HasAuthority`/`NM_DedicatedServer` 自己提交”。漏一处网模式检查，客户端或 listen/standalone 就可能走到写入。Server 模块更像绑定层，职责和 `AGENTS.md` 不一致。`docs/module-boundaries.md` 记录了现状，但没有把它收回到约定边界。

#### M2. 非专服仍保留单机/本地权威路径

**意图：** 只开发专服 + 客户端；不保留单机兼容分支和回退。

**实际：**

- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Galaxy/GHInventoryGameMode.cpp`：`HandleStartingNewPlayer_Implementation` 在非 `NM_DedicatedServer` 时走 `Super`；`PlayerCanRestart_Implementation` 仅在非专服时允许默认重生。
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxySubsystem.cpp`：非 `NM_Client` 就会生成公共星图，listen/standalone 也会走权威生成。
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenClient/Private/Planet/GHPlanetScene.cpp`：`bNetworkPlayer = Controller.GetNetMode() == NM_Client`。非客户端关闭视图时会 `State->Planet().Close()`。
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenClient/Private/Planet/GHPlanetCamera.cpp` 与 `SGHPlanetView::ToggleLanding`：非网络玩家直接 `Scene->Land(*Player.Get())`，本地分配角色。
- `/agent/repos/GalaxyHaven/Source/GalaxyHavenClient/Private/Tests/GalaxyMapTest.cpp`：`GalaxyHaven.Chart.Arrival` 在 `NM_Standalone` 下断言“单机启动后直接控制地表角色”；`GalaxyHaven.Chart.Home` 在 standalone 下改地形、点 `EnterHome`/`LeaveHome`。
- `/agent/repos/GalaxyHaven/docs/module-boundaries.md` 第 6 节仍把“相机自行落地、旧模式用例”列为待移除余留入口。

**为何是问题：** 这些路径让编辑器直接 Play、listen server 或 standalone 自动化继续走另一套落地和场景生命周期。和专服“先核对再分配角色”不是同一条权威链，后续改联机规则时容易漏改或误测。

#### M3. 没有统一联机协议版本；README 指向了未被读取的 `ProjectVersion`

**意图：** 客户端与专服同步更新；旧协议直接拒绝。README 写：“联机版本见 `Config/DefaultGame.ini` 的 `ProjectVersion`。”

**实际：**

- `/agent/repos/GalaxyHaven/Config/DefaultGame.ini` 有 `ProjectVersion=1.0.0.37`。全仓库源码检索不到对 `ProjectVersion` 的读取。
- 实际握手只核物品目录：`ServerIdentify(..., ItemsVersion)` 比较 `GH::Pack::ItemCatalogVersion()`。
- 其他版本分散且互不替代：地表 `SurfaceVersion = 14`（`GHInitialTerrain.cpp`），星图 `GeneratorVersion = 2`（`GalaxyMap.h`），角色档 `SaveVersion = 9`，协作档 `Schema = 3`，家园世界 `WorldFormat = 2`，建筑分页 `WireFormat = 2`（`GHBuildingWire.cpp`），玩法参数快照由 GameState 复制后客户端 `Receive`。

**为何是问题：** 改 RPC、复制布局或移动预测时，没有一个总开关能拒绝旧客户端。物品表没变时，旧客户端仍可能通过 `ServerIdentify`，直到落地或规则同步才失败，或更糟：部分通道仍能工作。README 把运维人员指向一个无效字段。

#### M4. README 的并发修订规则落后于代码

**意图：** 过期请求应拒绝；文档应描述现行规则。

**实际：** README 两处仍写全局修订：

- “地形或建筑任一修订过期时拒绝请求，即使两人相距很远也需重新瞄准。”
- “挖填和建造共用全局地形、建筑修订……远处发生施工也可能使预览过期。”

代码已改为按作用区域判断：

- `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Planet/GHSiteHistory.cpp` 的 `UGHPlanetInstance::IsCurrentSite` / `FSiteHistory::Unchanged`
- 施工与地形请求调用该函数：`GHBuildAuthority.cpp`、`GHBuildRequest.cpp`、`GHTerrainToolComponent.cpp`

远处、不相交区域的修订变化可以不再让请求过期。

**为何是问题：** 这是玩法可见的并发语义。按 README 验收会误判“远处施工导致过期”为正确行为；按代码实现则允许并行。文档和权威规则不一致。

#### M5. README 对填土是否扣料自相矛盾

**意图：** 正式家园与测试/资源星的回填规则应只有一种说法。

**实际：**

- README 工具表：“测试阶段所有服均可零材料填土。”
- 同页后文：“正式家园回填先用泥土，再用石材……资源星和 H1 测试场景回填不扣料。”
- 代码与后一句一致：`FTerrainBrush::Tune` 仅在 `Role == Home` 时设 `bPaidFill`；`GHTerrainToolComponent.cpp` 用 `bFreeFill = bFill && !Brush.bPaidFill`。

**为何是问题：** 正式服行为已经按家园扣料实现，README 前半仍写“所有服免费”。会误导测试和数值预期。

#### M6. `docs/module-boundaries.md` 的 GameTools 锁定提交已过期

**意图：** 依赖锁是复现构建的唯一版本来源。

**实际：**

- `/agent/repos/GalaxyHaven/dependencies.yaml`：`gametools.revision = 573f0ea96bc6f33747400b475e41fb3c6655888f`
- `/agent/repos/GalaxyHaven/docs/module-boundaries.md` 两处仍写 GameTools `d21142c`

**为何是问题：** 按文档核对锁定版本会得出“锁和文档不一致”。本环境没有 GameTools 工作树，未能验证 `573f0ea` 是否已推送、公开头是否仍满足布局检查。

#### M7. 地形编辑缺少与建造/营地同级的重放回执

**意图：** `AGENTS.md` 要求保留重放去重。建造缓存最近 64 条回执；营地缓存最近 32 条。

**实际：** `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Planet/GHTerrainToolComponent.cpp` 的 `ServerEditTerrain_Implementation` 只接受 `Operation == LastOperation + 1`。同号重放直接 `return`，不回放首次结果，也不区分“同号同内容”和“同号改内容”。冷却未到时同样静默丢弃。

**为何是问题：** 可靠 RPC 通常不重复，但客户端若在回执丢失后重发同一操作号，服务端既不重做也不返回原结果，客户端只能看到超时。建造路径已经处理了这种情况，地形路径没有。这是同一权威模型里的缺口，不是风格问题。

#### M8. 正式存档入口把“未绑定读档”当成新角色

**意图：** 读档失败不能当新角色处理。正式入口按银河种子和稳定角色编号保存。

**实际：** `/agent/repos/GalaxyHaven/Source/GalaxyHavenGameplay/Private/Players/GHCharacterRecord.cpp`：

```cpp
if (!Current.IsEmpty() || !Online.IsExplicitlyNull() || !FGHCharacterRecord::Read.IsBound()) return {};
```

`Read` 未绑定则 `Load` 成功返回，随后按无存档角色进入。Server 模块只在 `IsRunningDedicatedServer() && -GHCharacters=` 时绑定存档。调试/自动化不带该参数时，这是故意的非正式会话。

**为何是问题：** 绑定失败和“这是新角色”共用空成功。若专服以正式意图启动但 `GHCharacters` 缺失、模块未起来或绑定被跳过，玩家会拿到开局物资，而不是看到读档失败。`Join` 只在 `Read` 已绑定且家园名单为空时拒绝。启动器默认会加 `-GHCharacters=local1+local2`，但绕过启动器时缺少硬失败。`AllowLiveSave` 能阻止调试开关写正式库，却不能阻止“根本没打开正式库却按新角色玩正式入口”。

---

### 低

#### L1. 地形施工在冷却中静默丢请求

`ServerEditTerrain_Implementation` 在 `Now < NextEditTime` 时直接返回，不给客户端失败回执。客户端若按“已提交”等待，只能靠超时。严重程度低于重放缺口，但是同一条请求通道上的反馈空洞。

#### L2. 建筑权威委托未绑定时，新操作号仍被消耗

`ServerBuild_Implementation` 在 `BuildAuthority` 未绑定且通过前置检查时，不改写默认 `EPlacement::Invalid`，但仍推进 `LastOperation` 并缓存回执。正常专服会在 Server 模块启动时绑定。若绑定失败，客户端会连续拿到 Invalid，且这些操作号不能重试为一次真正裁决。属于失败关闭，但诊断信息弱。

#### L3. `Config/DefaultEngine.ini` 含 AndroidFileServer 令牌

`SecurityToken=4642776049513FFC19EC3A896785F6D8`，且 `bAllowNetworkConnection=True`。`bIncludeInShipping=False`。这是开发期插件配置进了仓库，不是玩法设计核心，但属于不该入库的本地密钥形态。

#### L4. 登录协议把部署形态写死为本机回环

`IdentifyPlayer` 要求连接来自 `127.0.0.1`/`::1`，且进程带 `MULTIHOME=127.0.0.1`。启动器按此拉起。这与当前“本机一服双端”一致，但和 README 中的打包发布、以及任何非本机专服都不相容。与 H2 同类，只是开发构建里已经生效。

#### L5. Gameplay 在编辑器目标中依赖 `StateTreeEditorModule`

`GalaxyHavenGameplay.Build.cs` 在 `Target.bBuildEditor` 时加入编辑器模块，供训练兽/野怪状态树 Commandlet 使用。专服无界面运行不受影响。这是共享模块掺入编辑器能力，边界略松，尚未看到 Gameplay 反向依赖 Client/Server。

---

## 未能完全证实的怀疑

1. **GameTools 是否仍是纯 C++20。** 布局检查因缺少平级仓库失败。Gameplay 只通过私有依赖链接 `GameTools`，Client/Server 源码未直接 `#include <gametools/...>`。规则库自身是否混入引擎类型，这次看不到。
2. **listen/standalone 在真实编辑器里能否玩起来。** 静态路径显示可以本地 `Land` 和默认重生，但未启动 UE，不能确认默认 Pawn、登录 RPC 和场景关闭的实际组合结果。
3. **物品目录版本是否覆盖全部会改网络布局的配置。** `ItemCatalogVersion` 由物品规则计算；星球模板、技能表、建筑 `WireFormat` 不在这次登录握手内。是否已在运行中造成旧客户端半连接，需要三端实测。
4. **公共星球进程内地形与正式档的交错。** 公共采集先 `SaveCandidate` 再改现场，这一段代码是清楚的。专服崩溃发生在“档已写、树尚未删”或相反窗口时的恢复，需要故障注入，这次没跑。
5. **`FPiece` / `FPieceState` / `FGHPlacedPart` 三套构件表示。** 文档称现场、快照、发布记录分工明确。静态阅读未见第二套独立结算，但是否在同步边界漏字段，需要建造联机用例，这次没跑。

---

## 分主题核对

### 模块边界

| 检查项 | 结果 |
| --- | --- |
| Gameplay `Build.cs` 依赖 Client/Server | 无 |
| Gameplay 源码 include Client/Server | 无 |
| Gameplay 依赖 Slate/UMG | 无 |
| Client 与 Server 互相依赖 | 无 |
| 仅 Gameplay 链接 GameTools | `Build.cs` 如此；Client/Server 未直接包含 gametools 头 |
| Gameplay 含权威提交 | 有，见 M1 |
| Gameplay 可无界面运行 | 依赖 Engine/GAS/Chaos/StateTree，无 Slate；未实际跑专服 |

### 权威、预测、重放、过期、并发

- 客户端提交意图，专服复核：建造 `FGHBuildAuthority::Decide`，营地 `FGHJourneyService::Decide`，地形 `ServerEditTerrain`。
- 移动与球形重力在 Gameplay 的 `UGHPlanetMovement`，客户端视图只提交轴向输入，符合“重力不依赖本地相机”。
- 建造：连续操作号、64 条回执、同号同内容重放、同号异内容拒绝、窗口外旧号过期。
- 营地：请求号递增、32 条回执、成功回执前 `CommitCharacter`。
- 过期：库存/日志/目录版本 + `IsCurrentSite` 区域历史。
- 地形重放弱于建造/营地，见 M7。

### 星球生成同步

- 描述字段齐全：`PlanetId`、`DiameterM`、`TerrainSeed`、`TemplateId`、`ConfigCRC`、`GeneratorVersion`、`Candidate`。
- 客户端 `UGHPlanetInstance::Initialize` 在非权威端按描述重建；加载策略不一致则失败。
- 落地：`ServerSurfaceReady` 核对描述与材料/地标/生态 CRC；区域几何再对一次；通过后才 `CommitLanding` 并分配角色。
- 家园读档走存档中的生成描述，不重新抽候选。读失败返回空地形，不新建空星。

### 地形编辑、增量同步、快照、持久化

- 地形按连接分页，页大小 1024；修订与基线不符则需快照。这部分与 README 描述一致，未在运行时复测。
- 公共星球改动留在进程会话；README 写明重启后按种子重生公共地形。
- 正式家园把生成描述、地形改动和场景物件写入世界快照。
- 公共采集：先写角色档，再改现场。家园采集：施工后把世界和角色一起提交。

### 存档事务与调试隔离

- 角色档版本 9，旧版拒绝；CRC 不符拒绝；`Valid()` 失败拒绝。
- 无记录才开局。读失败返回错误文本，不 `Restore`。
- 主库与 `.expiry` 配对；缺库、空文件、标识不匹配拒绝打开。
- `AllowLiveSave` 拒绝除 `GHCharacters=`、`GHPlanet=C` 以外的 `GH*` 与 Automation 开关打开正式库。
- 启动器禁止正式角色与 `--debug-window` 混用。
- 残留风险见 M8：未绑定 `Read` 时按新角色放行。

### 数据格式与文档

- 旧存档、旧协作档、旧家园世界格式、旧建筑分页格式，代码路径是拒绝而不是迁移。符合“只维护当前版本”。
- 文档问题见 H1、M3、M4、M5、M6。
- `docs/building-structure.md` 标明是后续优化，和现状区分清楚。
- `docs/module-boundaries.md` 与代码最接近，但仍含过期 GameTools 短哈希和未完成的单机余留清单。

---

## 建议的处理顺序

1. 先改 `docs/world.md`、`adventure.md`、`economy.md`、`first-journey.md`、`building.md` 的现状段，避免继续按旧设计施工。
2. 给联机加一个真正被握手读取的协议版本，并改掉 README 对 `ProjectVersion` 的说明。
3. 决定发布构建的身份方案；在此之前，不要把 Shipping/Test 当成可玩目标。
4. 删除或明确拒绝非 `NM_DedicatedServer` 的本地落地、默认重生和 standalone 验收。
5. 把 README 的全局修订、免费填土两处改到与 `IsCurrentSite`、`bPaidFill` 一致。
6. 给地形请求补上与建造同级的回执重放；正式入口在存档委托未绑定且声明了角色名单时拒绝登录。

以上建议只针对已确认问题，不包含未跑通的运行时结论。
