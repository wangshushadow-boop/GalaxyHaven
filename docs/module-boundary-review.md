# GalaxyHaven 模块边界与冗余审查

只读核对 GalaxyHaven 提交 `0d9826fb02a0b043653a3ebf79c6b4365893a729`，以及平级 GameTools 提交 `573f0ea96bc6f33747400b475e41fb3c6655888f`。未改游戏代码，未提交，未开 PR。

约定以 `AGENTS.md` 为准：只维护专用服务端与客户端联机版；Gameplay 承载双端共享规则；Client 与 Server 彼此独立并依赖 Gameplay；权威提交归 Server。上次设计审查见 `docs/design-review.md`。本文不重复展开该文的文档、登录、协议和 README 条目，只在文末用一张表标明它们在本提交上是否仍成立。

路径相对仓库根。GameTools 路径写成 `GameTools/...`。

---

## 结论

编译期方向清楚。Client 与 Server 只依赖 Gameplay；Gameplay 不引用两端，也不依赖 Slate、UMG、SQLite。本环境 `python3 Tests/check_layout.py` 39 项通过。GameTools 公开头没有 UE 或 GalaxyHaven 类型。库存转移、方材报价、合成、支撑求解、挖填笔刷和弹匣在游戏侧是接入，不是另写一套公式。

建造、地形和营地的裁决已经进到 Server：`FGHBuildAuthority`、`FGHTerrainAuthority`、`FGHJourneyService`。落地分配和角色保存也由 `FGHPlayerAuthority` 接手。本地落地、非专服默认重生和单机验收已经去掉。Server RPC 的 `_Implementation` 仍全部留在 Gameplay，Server 模块仍是 0 条。市场、星港、家园、合作的事务编排也还在 Gameplay。

仍确认的玩家可见缺陷：家园星训练场预览与提交不一致；施工拒绝原因会显示错；召唤按钮与专服检查不一致；家园申请没有等待，部分失败不回执；战斗舒适度换星后丢失；两项探深参数能改、不改变放置，却会让在途建造过期。家园数据块仍然没有长度上限。

已确认：**高 2，中 27，低 28**。高项里，H1 是结构，H2 是缺陷。中项里，B1–B6 是缺陷或存档风险，其余是边界、重复、职责混合或测试问题。

未编译 UE，未跑一服双端。结论来自静态源码。

### 自上一轮审查基线以来已经修好的项

- 客户端不再本地 `Land`。`ToggleLanding` 只绑定已由专服分配的角色。
- 非专服不再走默认重生；`PlayerCanRestart` 恒为假。公共星图只在专服生成。
- `GalaxyMapTest` 的单机到达和单机改地形段已改成联机客户端用例。
- 地形施工补上 64 笔回执。同号重放返回首次结果；冷却拒绝也会回执。
- 建造、方块、绞盘和蓝图放置的提交改由 Server 的 `FGHBuildAuthority` 执行。`CommitPlacement` 已不在 Gameplay。
- 家园申请回执带上操作者；开星后会复核会话、角色和产权。
- `docs/world.md`、`adventure.md`、`economy.md`、`first-journey.md`、`building.md` 的现状段已改到与正式存档一致。README 的区域修订、家园填土和 `ProjectVersion` 说明也已改过。

---

## 缺陷

### H2. 家园星训练场：预览放行，提交拒绝

**缺陷。**

| 位置 | 训练场检查适用于 |
| --- | --- |
| `Source/GalaxyHavenGameplay/Private/Planet/GHTerrainToolComponent.cpp` 143–150 `TraceBrush` | 只有 `Resource` |
| `Source/GalaxyHavenGameplay/Private/Planet/GHPlanetInstance.cpp` 119–130 `CommitBrush` | 除 `TestHome` 外的全部角色，包括 `Home` |
| `Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCatalog.cpp` 的 `CrossesProtected` | 只查台地，不查训练场 |

`Source/GalaxyHavenGameplay/Private/Planet/GHHomeLayout.cpp` 仍给非主星布局设置训练点。训练场设施只在资源星生成。`InTrainingGround` 只比较距离，不看星球角色。正式家园步道上仍有一个看不见的 5 米球：预览可以放行，提交以“地形变化会影响保护区”整笔拒绝。

**方向：** 预览与提交共用一个带星球角色的保护区函数。规模小。

### B1. `EPlacement::Blocked` 含义过载，施工被拒时显示错误原因

**缺陷。**

`Blocked` 仍来自权限或动作不允许（`Source/GalaxyHavenServer/Private/Building/GHBuildAuthority.cpp` 46–49）、视线被挡、星港保护区和火烧残骸。文字仍有三处：

- `Source/GalaxyHavenGameplay/Private/Building/GHBuildRequest.cpp` 21：“视线被挡住了”
- 同文件 45–47：放置等动作写成“当前动作无法施工，请先停止动作或下车”
- `Source/GalaxyHavenClient/Private/UI/Building/GHBuildText.cpp` 87：英文 “Clear the obstruction”

放置 HUD 仍按结果码重译：`Source/GalaxyHavenClient/Private/UI/Surface/GHFlightHints.cpp` 186。权限拒绝可以被显示成视线被挡。

**方向：** 拆开结果码，文字只由 Client 生成一次。规模中。

### B2. 召唤地点规则在 Client 另写了一份

**缺陷。** 专服仍会拒绝。

- Client：`Source/GalaxyHavenClient/Private/Journey/GHCampActions.cpp` 105–108，只查 `InRange`、保护区和 `CanSummon`，没有主星判断。
- 专服：`Source/GalaxyHavenServer/Private/Combat/GHCombatCommands.cpp` 19 调用 `AtTraining`，后者拒绝主星并查 `InReach`（距离加遮挡）。
- 提示：`GHCampShortcut.cpp` 59、`GHCampPanel.cpp` 259 仍只看 `InRange`。

**方向：** 选站、保护区和主星共用一个函数，遮挡用参数控制。规模小。

### B3. 家园申请没有等待状态，部分失败不回执

**缺陷。** 不会重复扣费。回执已带操作者，迟到的别人回执不会改当前提示。

- `Source/GalaxyHavenGameplay/Private/Home/GHHome.cpp` 145–153：发送后只写“家园申请已发送。”，没有等待标记。
- `Source/GalaxyHavenClient/Private/UI/Galaxy/SGHGalaxyHomes.cpp` 88–99：按钮不禁用，可再次提交。
- `Resolve` 在 182、198、238 行可以直接返回，不发 `ClientResult`。界面会停在“已发送”。
- 协作和交易在等待时会拒绝新请求：`GHCoopComponent.cpp` 102，`GHCommerce.cpp` 26。

**方向：** 家园补上单笔等待，任何结束路径都回执。规模中。

### B4. 战斗镜震有两个设置所有者，其中一个换星后丢失

**缺陷。** 由子系统生命周期推出，没有实机确认。

正式偏好 `Shake` 在 `UGHPlayerSettings`。第二份 `UGHImpactRouter::Comfort` 在 `Source/GalaxyHavenClient/Private/Combat/GHImpactRouter.cpp` 80–90，随世界销毁。`GHCameraEffects.cpp` 126 把两者相乘。换星会重建世界子系统。

**方向：** 舒适度并入正式选项。规模小。

### B5. `FreeDepthCm` 与 `SnapDepthCm` 不参与放置，但会作废在途建造

**缺陷。**

这两个字段仍只出现在定义、同步、交叉校验和开发日志。选位实际使用 `SnapEnterCm` / `SnapExitCm`。二者属于 `Placement` 领域。`PublishDomain`（`GHDebugTuning.cpp` 284–289）给整个领域换版本。`PlacementVersion` 读 `SnapEnter` 的版本（`GHBuildTuning.cpp` 21–25）。`GHBuildAuthority.cpp` 56 在版本不符时返回 `Stale`。

**方向：** 删除这两项，或让选位真正读取它们。规模小到中。

### B6. 家园数据块没有长度上限

**结构风险，实际大小未测。**

角色档上限 16 MB（`GHCharacterStore.cpp` 17），合作档 1 MB（`GHCoopStore.cpp` 12）。`GHHomeStore.cpp` 86–88、150–151 只查非空和 CRC。`GHHomeWorld.cpp` 39–46 生成时也不设上限。

**方向：** 共用带校验的数据块读写，并给家园定上限。规模小。

---

## 模块边界

### H1. Server RPC 仍全部在 Gameplay

**结构。** 裁决已经部分迁到 Server，网络入口没有迁。

- Gameplay 带 `UFUNCTION(Server` 的头仍是 19 个，出现 43 次。
- `Source/GalaxyHavenServer` 仍没有 `UFUNCTION(Server`。
- `GalaxyHavenServerModule.cpp` 59–69 绑定落地、保存、建造提交、地形裁决和营地提交。
- `ServerBuild_Implementation`（`GHBuildRequest.cpp` 111–114）和 `ServerEditTerrain_Implementation`（`GHTerrainToolComponent.cpp` 218–221）现在先查专服，再转给 Server 委托。
- 市场、星港、家园、合作的 `ServerRequest` 和事务编排仍在 Gameplay，入口查 `NM_DedicatedServer`。
- 建造委托未绑定且操作号被 `History.Begin` 占用后，回执保持默认 `Invalid`（`GHBuildRequest.h` 231，`GHBuildRequest.cpp` 153–157）。地形委托未绑定会回“地形服务未就绪”。

**方向：** RPC 实现迁到 Server，或 Gameplay 入口只转发。规模大。风险高。

### M1. 建筑状态写入仍只看 `HasAuthority`

**结构。** 方块、绞盘和蓝图放置的裁决已在 `FGHBuildAuthority::Decide`（31–80），并检查专服。`UGHBuildingState` 的提交、伤害和拆除仍只查 `HasAuthority`，例如 `GHBuildingCommit.cpp` 40、`GHBuildingDamage.cpp` 16、`GHConstructionCommit.cpp` 11。当前生产调用都经过已查专服的 Server 裁决。这是纵深不足，不是已证实的绕过。

**方向：** 状态写入与提交入口使用同一专服判断。规模小到中。

### M3. 库存写入停在 Gameplay

**结构。** 移堆、整理、建箱、存取和丢弃的 Server RPC 仍在 Gameplay。Server 的库存命令仍只处理营地换装。`docs/module-boundaries.md` 第 1.2 节也写明简单格位操作仍由库存组件负责。

**方向：** 库存裁决迁到 Server。规模中。

### M4. 野兽与训练兽的权威状态分在两个模块

**结构。** `GHWildBeast.h` 42 仍把 `UGHWildlife` 设为友元。Server 直接写生命、阶段和回血。回血规则两边各有一半。`UGHWildBrain` 和训练兽 Brain 仍在 Gameplay。

**方向：** 野兽提供明确的恢复、治疗和重生方法。专服决策移到 Server。规模中到大。

### M5. 存档编排在 Gameplay，SQLite 在 Server

**结构。** `FGHPlayerSlot::Load`（`GHCharacterRecord.cpp` 216）在 `Read` 未绑定且当前星球为空时仍返回空错误，随后按新角色处理。`SaveCandidate` 258 行在 `Write` 未绑定且 `Read` 也未绑定时返回成功。正式保存路径已由 Server 的 `FGHPlayerAuthority::Save` 绑定，但失败策略仍写在 Gameplay。

**方向：** 正式入口在声明了角色名单时，未绑定必须拒绝。规模中。风险高。

### M6. 仅专服使用的选点、验收和野兽决策留在 Gameplay/Planet

**结构。** `RankSites`、`BuildSurfaceSites`、`SampleWalkablePath`、`SelectPlanet`、`CheckHomeCandidate` 的生产调用方仍在 Server 或仅权威端。

**方向：** 选点与行走采样移到 Server。规模中。

### M7. 编辑器代码进入 Runtime 的 Gameplay

**结构。** `GalaxyHavenGameplay.Build.cs` 12–13 仍在编辑器目标依赖 `StateTreeEditorModule`。Commandlet 仍在 Runtime 模块。

**方向：** 新建 Editor 模块。规模中。

### M8. `Debug/` 实际是正式参数库

**结构。** 正式规则仍经 `GH::Debug::Read` 取值。`FDef::Local()` 仍比较中文“本机”。本机参数仍放在双端共享表。

**方向：** 拆成正式参数库、业务校验和调试工具。规模大，可分步。

---

## 冗余

生产代码的精确克隆结论仍按此前全量扫描：去掉测试文件后，主阈值下没有跨文件克隆。下面是同一规则的不同写法。

### M9. 预览是否宽松由网络角色决定

**结构。** `HasAuthority()` 仍出现在 `GHConstructionPreview.cpp` 40、94、344、391、415，`GHBlueprintDecision.cpp` 145、163、239、289，`GHModulePlacement.cpp` 399，`GHBuildPreview.cpp` 52、195，以及 `GHBlockRequest.cpp` 37。`GHBlueprintPlan.cpp` 162 仍看 `NM_Client`。`GHBlueprintDecision.cpp` 271 的 `IsLocalController` 分支已不在当前文件中。超距红框条件仍不只处理超距。

**方向：** 入口传入预览或裁定模式。规模小到中。

### M10. 结果码文案有多份

**重复，部分已分叉。** `GHInteraction.cpp` 的 `Failure`、`GHCampFeedback.cpp` 14 起的 `ResultName`、背包格位 `switch`，以及合作与星港的结算提示，措辞仍不一致。营地回执现在经 `Journal.Feedback()` 读取（`GHCampFeedback.cpp` 123–128），但两套文字没有合并。

**方向：** Client 保留一张默认表。规模中。

### M11. 资产结算与家园产权事务仍是多套编排

**重复，部分已收窄。** 家园在开星后会复核会话、角色和产权（`GHHome.cpp` 222–241）。星港虫洞仍是另一套：先存档，再复核，再改产权（`GHPort.cpp`）。合作结算仍单独编排。共享的仍是试算和写档函数，不是编排。

**方向：** 一个结算函数接收金额、材料和可选产权变更。规模中到大。

### M12. 碰撞盒对应哪个构件仍手写多遍

**重复，已分叉。** 下标错误有的返回 `Miss`，有的返回 `Stale`。`GHBlockRequest.cpp` 40–43 现在对非固定或非本盒构件返回 `Stale`。

**方向：** 一个解析函数返回构件和失败原因。规模小到中。

### M13. 单件与蓝图放置各写一套请求校验

**重复。** 姿态校验、请求填充和 `PitchCm` 检查仍分散。蓝图裁决已改由 Server 调用 `Preview`，预览函数本身仍在 Gameplay。

**方向：** 抽出姿态校验和请求填充。规模中。

### M14. 文本转数值和绑定键规则仍有多份

**重复，已分叉。** 各实现接受的数字格式仍不同。

**方向：** 一个严格解析，再加一个泛型绑定函数。规模中。

### M15. 业务目录的公共检查重复，名称规则已分叉

**重复。** `GHItemCatalog.cpp` 90 仍只检查名称非空和长度。

**方向：** 在 `Data/` 提供行头校验、版本归一化和错误格式。规模中。

### M16. 构件字段清单仍手工维护

**重复风险。** 目前没有核对出漏字段。新增字段仍可能漏进相等比较或校验值。

**方向：** 字段遍历加静态断言。规模中。

### M17. 碎岩与建筑残件仍各写一套刚体同步骨架

**相近骨架。** 脱离速度和同步频率仍不一致，代码没有说明原因。

**方向：** 抽共同辅助对象，并写明差异。规模中。

---

## 职责混合

### M18. `SGHPlanetView` 仍是跨目录的总控对象

**结构。** 声明仍在 `SGHPlanetView.h`。方法仍分散在视图、星球、建造和营地文件。测试友元仍在 99、135–148 行。

**方向：** 先拆营地页，再拆战斗输入。规模大，可分步。

### M19. 玩家控制器、场景和设施各自承担过多工作

**结构。** 控制器、`AGHHomeScene`、`UGHBuildingSync`、`AGHFieldStation` 和星图生成的职责混合仍在。Building 与 Planet 仍互相 include。落地交接已有独立的 Server 类型，但场景本身没有拆开。

**方向：** 先抽出角色资产服务。规模大，分步做。

### M20. 通用体素算法留在 Gameplay

**归属。** `GHHomeSupport.cpp` 的静载、脱落和切块仍不能直接换成现有 GameTools 接口。

**方向：** 参数化后移入 GameTools。规模中。

---

## 测试与脚本

### M21. 测试友元和测试专用玩法仍写在生产代码里

**结构。** 单机验收已不在这项里。

- 名字带 `Test` 的友元 95 处，分布在 35 个头。`GHHomeScene.h` 107 行的 `FGHHouseSceneTest` 仍是死友元。
- 双狼围猎仍只在 `-GHPackHunt` 下启用（`GHWildlife.cpp` 75）。守卫控制器仍只由服务端测试生成。
- 目录夹具和测试开关仍写在部分生产函数内，都有自动化宏。
- 若干 `*Test.cpp` 仍不在 `Tests/` 目录。

**方向：** 先删死友元。围猎和守卫 AI 要先决定去留。规模中。

### M22. 联机脚本和测试骨架重复

**重复。** `Scripts/` 没有进入这次提交的 diff。五份启动清理、客户端测试各自取角色、服务端测试手写专服世界，这些仍然成立。`verify_debug_bridge.py` 81–85 在等待超时后仍可能留下后续进程。`verify_journey.py` 有改动，用例配置仍散在多处。

**方向：** 抽会话上下文和测试助手。规模中到大。

---

## 低

- L1. `GHCampEntries.cpp` 仍内嵌点击助手。
- L2. Client `CanBuild` 与玩法 `CanBuild` 仍同名。
- L3. Gameplay 公开头仍暴露存档委托。
- L4. 部分 RPC 头仍在 Gameplay Private。`GHInventoryGameMode.h` 已改到 Public。
- L5. 主模块仍只依赖 Gameplay，两端靠 Target 装配。
- L6. `GameTools/modules/crafting/README.md` 仍写 GalaxyHaven 配方上限。
- L7. 只有测试调用的生产函数仍编进正式模块。
- L8. `HomePieces` 与 `Buildings` 仍是同一批构件的两份数组（`GHBuildingState.h` 120、146）。
- L9. 有网格和无网格两套楼层展开仍在。
- L10. 蓝图缺少布局时的回退路径仍在。
- L11. 燃烧状态仍遍布正式路径。
- L12. 找构件、找树、判断碰撞已安装仍有多种写法。
- L13. 附近落点搜索仍写了两遍。
- L14. 碎岩记录与 Actor 仍按下标对应。
- L15. 开发测量代码仍穿插在规则文件里。
- L16. 闪避预测步仍从复制状态抄字段（`GHPlanetMovement.cpp` 136–147）。
- L17. 模板校验值仍手列字段。
- L18. 若干相同常数仍在多处写死。
- L19. 部分实现与声明仍不在同一目录。
- L20. 农场提交、奖励队列和材料上限选择仍有可合并步骤。
- L21. 三把枪的参数仍手写三遍。
- L22. 两个状态树生成命令仍重复建包和保存。
- L23. 星图、动作和目录的同步清单仍手工维护。
- L24. 测试家园编号 `"H1"` 仍有写死。
- L25. 家园请求仍没有等待，和其他面板协议不一致。
- L26. 仅客户端使用的调试检查仍留在 Gameplay。
- L27. 市场 SQL 条件和地区报价编号仍在 Server 内重复。
- L28. 脚本里的编辑器查找、日志解析和网页分类名仍各写多份。

---

## 设计审查条目在本提交上的状态

| 条目 | 状态 | 证据 |
| --- | --- | --- |
| H1 文档把过时方案写成现状 | 已修复 | `docs/world.md` 7–13、`docs/adventure.md` 7、`docs/economy.md` 7–11、`docs/first-journey.md` 7、`docs/building.md` 20–23 已写正式存档、家园和航班 |
| H2 Shipping/Test 无法登录 | 仍开放 | `GHOnlineSession.cpp` 18–35，Shipping/Test 分支直接返回 `INDEX_NONE` |
| M1 Gameplay 承担权威提交 | 部分修复 | 建造、地形、营地裁决已在 Server；RPC 实现和市场、家园、库存提交仍在 Gameplay |
| M2 非专服本地权威路径 | 已修复 | `GHInventoryGameMode.cpp` 39–51；`GHPlanetCamera.cpp` 113–117；`GHGalaxySubsystem.cpp` 14；`GalaxyMapTest.cpp` 1103 |
| M3 没有统一协议版本 | 部分修复 | README 477 已把 `ProjectVersion` 写成 UE 项目版本；登录仍只核物品目录版本，没有总协议号 |
| M4 README 并发修订落后 | 已修复 | README 294、300 已写按作用区域判断 |
| M5 README 填土扣料矛盾 | 已修复 | README 466 已写正式家园扣料、资源星和 H1 不扣料 |
| M6 GameTools 锁定提交过期 | 部分修复 | `docs/module-boundaries.md` 214 已改为以 `dependencies.yaml` 为准；273 行仍写 `minimum_clears`，390 行仍保留历史短哈希 `d21142c` |
| M7 地形缺少重放回执 | 已修复 | `GHTerrainToolComponent.cpp` 203–230；`GHEditHistory.h` 11 保留 64 笔 |
| M8 未绑定读档当成新角色 | 仍开放 | `GHCharacterRecord.cpp` 216 |
| L1 地形冷却静默丢请求 | 已修复 | `GHTerrainAuthority.cpp` 44 返回“地形工具冷却中，请稍后再试”，并由回执历史保存 |
| L2 建造委托未绑定仍消耗操作号 | 仍开放 | `GHBuildRequest.cpp` 138–157；未绑定不改写默认 `Invalid`，但 `History.Begin` 已占号 |
| L3 `DefaultEngine.ini` 含 Android 令牌 | 仍开放 | `Config/DefaultEngine.ini` 10 |
| L4 登录写死本机回环 | 仍开放 | `GHOnlineSession.cpp` 21–25 |
| L5 Gameplay 依赖编辑器模块 | 仍开放 | `GalaxyHavenGameplay.Build.cs` 12–13 |

---

## 更正

| 原说法 | 本提交上的结论 |
| --- | --- |
| 本地 `Land` 仍可能成功 | **已不成立。** 客户端不再调用本地落地。 |
| 单机测试会在联机客户端上直接显示通过 | **已不成立。** `GalaxyMapTest` 相关用例改为要求 `NM_Client`。 |
| 方块、绞盘、蓝图裁决留在 Gameplay 且只看 `HasAuthority` | **已过时。** 提交改由 `FGHBuildAuthority` 执行。预览函数仍按网络角色放宽。 |
| 建造 RPC 自己不查专服 | **已过时。** `ServerBuild_Implementation` 114 行先查专服。 |
| 家园申请没有操作者，开星后几乎不复核 | **已过时。** 回执带操作者，开星后复核会话和产权。等待和失败回执仍缺。 |
| 地形请求没有回执重放 | **已不成立。** |
| 库存、拉弓、训练兽在非专服上可能成功 | **仍然不成立。** 有效背包仍依赖专服登录。 |
| `SnapPoint` 与 GameTools 无关 | **仍然错误。** 它经锚点算法接入 GameTools。 |
| 生产精确克隆为 0 | **仍作为此前全量扫描的结论保留。** 本轮没有重跑克隆检测。 |

---

## 覆盖

上一轮已全文阅读 Gameplay、Client、Server 生产代码，以及脚本和根目录测试。本轮读取了进入本提交的全部 129 个文件差异，并重新打开了全部高项、中项、B1–B6，以及 diff 碰到的低项文件。设计审查表中的每一项都按本提交重核。

未编译 UE，未跑一服双端，未重跑克隆检测。

---

## 限度

- 没有运行时结论。H2、B1–B4 由控制流推出。
- 克隆检测没有在本提交上重跑。这次 diff 以搬移和收口为主，没有看到新的整段复制。
- 子目录 include 环没有在本轮重算。
- 首次租购的余额覆盖、Windows 停服是否跳过存档，仍是怀疑。

---

## 建议顺序

1. 先修 H2、B1、B2、B3、B4、B5，并给家园数据块加上限。规模小到中。
2. 合并结算编排，并统一预览模式和命中盒解析。规模中。
3. 统一结果码文案、数值解析和目录公共检查。规模中。
4. 收回测试友元，抽出脚本会话和测试助手。规模中。
5. 把仍留在 Gameplay 的 RPC 和库存、市场、家园事务迁到 Server，并收紧存档失败策略。规模大，风险高。
6. 再拆总控类、参数库和场景。规模大。
7. 低项随相关改动处理。

---

## 需要决定的事项

1. 双狼围猎和守卫 AI 是上线，还是连同测试一起移除。
2. `FreeDepthCm` 与 `SnapDepthCm` 是删除，还是补回选位规则。
3. 家园数据块的长度上限取多少。
4. 剩余 Server RPC 是整体迁到 Server，还是先让 Gameplay 入口只转发。
