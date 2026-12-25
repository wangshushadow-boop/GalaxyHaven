# GalaxyHaven

一款以星球探索、基地建造和多人角色扮演为目标的游戏。本仓库是 Unreal Engine 工程入口，负责游戏规则、内容、客户端、权威服务器和引擎接入。

**[操作快捷键速查](docs/controls.md)**

**当前进度**　[本机一服双端](#本机联机调试)默认进入 [H1 共享星球](#共享星球)。两个客户端可以互相看到行走、快跑、跳跃、蹲下、滑铲和翻滚。按 Tab 或 I 打开[背包](#背包与私人箱子)，按 M 打开[银河星图](#银河星图)。两名玩家可在同一颗星球上[挖掘、填充和开凿隧道](#联机地形改造)。在[背包的「建造」分类](#自由建造与拆除)中拖出构件，或点选后在绿色预览处放置。可以一起搭地基、立柱、墙、梁和屋顶，也能跨块铺墙、框选增删、开门洞和爆破建筑。落下的残件能撞断其他受力接头。按 **T** 连接绞盘，拖走残墙后同伴就能在原处重建。

落地后按 **J** 连接[公共营地](#公共营地与个人工单)，采集、做装备、参加狩猎委托或和商店交易。空手或持[骑士长剑](#长剑和弓箭)环视时，轻点**左键**出一击，长按松开出重击。空手可轻击三连，持剑可分别打出轻击四连和重击四连。连招无需连接营地或选中目标。学会疾步后按 **L** 使用。在营地旁空手或持弓按 **H** 骑上机械独轮车，在安全地面再次按 **H** 下车。

## 工作区

三个 Git 仓库平级管理。各自保存提交历史，游戏仓库通过 [dependencies.yaml](dependencies.yaml) 指定依赖位置和版本。

```text
Workspace/
├── UnrealEngine/    UE 5.9 源码与编译工具
├── GameTools/       独立 C++20 规则库
└── GalaxyHaven/     当前游戏工程与构建脚本
```

| 仓库 | 分工 |
| --- | --- |
| [UnrealEngine](https://github.com/UnrealEngine/UnrealEngine) | 引擎、编辑器、渲染、物理、角色移动与网络复制 |
| [GameTools](https://github.com/wangshushadow-boop/GameTools) | 可独立测试的计算和规则，当前提供堆栈转移、批量库存结算、空间数学、建造吸附、结构支撑、体素批量编辑、连通片标记以及营地生产、装备、战斗、经济与任务的计算 |
| GalaxyHaven | 组合引擎与规则，管理世界、权限、玩法、资源和状态提交 |

## 构建与运行

双击根目录的 [运行游戏.bat](运行游戏.bat)。输入 **1** 或直接回车启动一个客户端，输入 **2** 后回车启动两个客户端。脚本检查并增量编译游戏模块，用已编译的 UE 启动仅监听本机的专用服务器，所有窗口自动连接并降落到同一颗共享星球。按 **Tab** 查看全物品测试背包。关闭最后一个游戏窗口后本次专服随之结束，当前版本不保存本局进度。

**全物品测试**　启动脚本默认加 `--all-items`。服务端按 [Items.csv](GameData/Items/Items.csv) 对应的已导入目录给每个玩家发放可用物品，保留初始穿戴，额外放入矿卫重剑、勘探背包等装备。旧挖掘镐已合入钻机。每种材料发放容量的一半，至少 1 份，后续消耗、采集和交易遵循原规则。该选项仅适用于开发环境的 `run play` 和 `run multiplayer`。要测试正常开局，在项目根目录运行 `python Scripts/workspace.py run play --seed 2026`，需要两个客户端时追加 `--clients 2`。

启动脚本优先使用 `UE_ROOT`，未设置时依次查找 `../ThirdPart/UnrealEngine` 和 `../UnrealEngine`。

在游戏仓库根目录操作。需要 Git、Python 3.9+、CMake 和 CTest。两个平台均使用 C++20，在当前系统原生构建。运行 `build tools` 可独立验证规则库，无需编译编辑器。

| 环境 | Windows x64 | Linux x86_64 |
| --- | --- | --- |
| 编译工具 | VS 2022 17.14、MSVC v143 14.44、Windows SDK 10.0.22621.0+ | UE v26 原生 SDK、Clang 20.1.8、libc++、Make |
| CMake | 建议 3.31+ | 3.20+ |
| 安装产物 | `BuildArtifacts/GameTools/Win64/lib/GameTools.lib` | `BuildArtifacts/GameTools/Linux/lib/libGameTools.a` |

### 准备环境

- 引擎默认位于 `../UnrealEngine`。其他位置用 `UE_ROOT` 指向含 `Engine/` 的根目录，例如 PowerShell 中的 `$env:UE_ROOT = (Resolve-Path ..\ThirdPart\UnrealEngine).Path`。
- Windows 在引擎根目录依次运行 `.\Setup.bat`、`.\GenerateProjectFiles.bat`。编译编辑器使用 `.\Engine\Build\BatchFiles\Build.bat UnrealEditor Win64 Development -WaitMutex`。
- Linux 在引擎根目录运行 `./Setup.sh` 准备依赖。若单独安装了 SDK，设置 `LINUX_MULTIARCH_ROOT` 指向包含 `x86_64-unknown-linux-gnu/` 的 `v26_clang-20.1.8-rockylinux8` 目录。GameTools 自身的独立构建可以使用系统编译器。供 UE 链接的库由本仓库使用指定 SDK 重新编译。

### 常用命令

| 操作 | Windows PowerShell | Linux Bash |
| --- | --- | --- |
| 检查或获取依赖 | `python Scripts/workspace.py setup` | `./Scripts/setup.sh` |
| 检查工程布局和构建脚本 | `python Tests/check_layout.py` | `python3 Tests/check_layout.py` |
| 编译、测试并安装规则库 | `python Scripts/workspace.py build tools` | `./Scripts/build.sh tools` |
| 构建游戏编辑器目标 | `python Scripts/workspace.py build editor` | `./Scripts/build.sh editor` |
| 启动编辑器 | `python Scripts/workspace.py run editor` | `./Scripts/run.sh editor` |
| 运行游戏（将 `1` 改为 `2` 可开双端） | `python Scripts/workspace.py run play --clients 1 --seed 2026` | `./Scripts/run.sh play --clients 1 --seed 2026` |
| 本机一服双端 | `python Scripts/workspace.py run multiplayer --seed 2026` | `./Scripts/run.sh multiplayer --seed 2026` |
| 联调服务端 | `python Scripts/workspace.py run server` | `./Scripts/run.sh server` |
| 联调客户端 | `python Scripts/workspace.py run client` | `./Scripts/run.sh client` |

Windows 可将 `python` 换成本机的 `py -3` 或 `python3.14`。Linux 的三个 Shell 脚本只转发参数给 [workspace.py](Scripts/workspace.py)，也可直接用 `python3 Scripts/workspace.py`。

- `setup` 仅在缺少 GameTools 时克隆并检出锁定提交，保留已有工作树的分支和改动。首次 `setup` 或构建 UE 目标会下载 [FastNoiseLite 1.1.1](https://github.com/Auburn/FastNoiseLite/tree/v1.1.1/Cpp) 的 C++ 头文件（MIT），校验 SHA-256 后缓存在 `BuildArtifacts/FastNoiseLite/`，后续可离线复用。
- `build` 支持 `tools`、`editor`、`game`、`client`、`server` 和 `all`（默认）。所有 UE 目标均先构建规则库，再按 Development 配置编译。
- `run` 要求已编译 UnrealEditor 和 GalaxyHavenEditor。使用编辑器的 `-server` 与 `-game` 模式。

### 满材料建造测试

开发时运行 `python Scripts/workspace.py run building --seed 2026`。脚本启动一个仅监听本机的开发专用服和一个游戏窗口。按 **Tab** 查看背包，木材 10 份，泥土、石材、铁矿、铜矿各 2048 份。私人箱子需自行建造。关闭游戏窗口后本次测试服随之结束，重新启动会重置场景和背包。

落地后按 **Tab**，把「地基」拖到平地，绿色预览处松开左键。再开背包，把木材、石材、铁矿或铜矿拖到地基顶面铺一块积木。也可以在背包中选择「建造」，单击「地基」后在绿色预览处再点左键放置，用 **G** 切换积木，**C** 换材质。积木按实际用量扣料。在工具页单击挖掘镐或钻机后可直接施工，收获超过 2048 份后仍入库。填充使用泥土，不消耗库存。[完整建造按键](#自由建造与拆除)

服务端参数 `-GHFullBag` 仅在启用开发自动化的专用服生效。使用新空服，两端同时执行 `Automation RunTests GalaxyHaven.Network.FullBag` 可核对初始材料和搭桥扣料。另开空服，两端同时运行 `GalaxyHaven.Network.Terrain` 可核对采集、免费填充和箱子存取。两端连接另一满材料空服并运行 `GalaxyHaven.Network.FieldPack`，可验证拖放与取消、拖土换铲、持枪试射、远端手持模型、材质同步及个人库存隔离。

### 独立调试窗口

本机开发时运行 `run play`、`run building` 或 `run multiplayer`，在游戏窗口按 **F10** 打开或唤回「运行时调试」。窗口默认隐藏。加 `--debug-window` 让首端启动时自动打开窗口，加 `--training` 单独开启战斗训练。单独启动的客户端和服务端默认关闭调试工具，Shipping 和 Test 构建禁用调参。

~~~powershell
python Scripts/workspace.py run multiplayer --seed 2026 --debug-window
~~~

1. 在「参数」页按中文名或稳定键搜索。拖动滑块或切换开关自动生效，输入数字后按回车或移开焦点。全服参数由专服确认后同步。例如用地基旋转步长 45°、吸附进入 14 cm 和退出 20 cm 试建。关联范围无效时按提示修正或放弃无效修改。已开始的攻击、翻滚和工单保留原参数。
2. 首端点 **保存配置**，仅将可保存的项目设置写到 [Config/DefaultTuning.ini](Config/DefaultTuning.ini)，下次启动即生效。业务 CSV、网络模拟、帧率限制和命中回看只在本局调试。关闭面板保留本局修改，退出游戏丢弃未保存值。业务数值要长期生效，请改 [Business.csv](GameData/Tuning/Business.csv) 并重新导入。第二端可查看共享参数和调整自己的本机表现。
3. 在「指令」页核对玩家、生命代次和作用范围。撤销参数不会撤销发放物品、拆除或传送。在「监控」页查看速度、动作、网络校正与曲线，离开页面或关闭窗口会停止采样与绘制。可在「快捷键」页改键。工具打开且游戏获得焦点时，**F6 / F7** 微调收藏首项。

运行 `python Tests/verify_journey.py DebugSave --max-fps 60`，验证一服双端打开窗口、自动调参、保存和关闭调试后的重启。测试使用独立的临时配置。

可在上述命令后添加以下选项。录制和回放请分两次启动，每次先结束上一局。

| 选项 | 用途 |
| --- | --- |
| `--debug-web` | 另外打开本机调参网页。松开滑块或确认输入后自动提交，保存默认值仍在首端 F10 窗口完成。网页只监听回环地址，关闭首端后退出服务。不要分享带会话凭据的页面地址 |
| `--debug-record` | 将已确认的调参结果写入 `Saved/DebugTools/Records/*.jsonl`。角色操作与一次性指令不录入 |
| `--debug-replay <记录路径>` | 新会话中按相对时间重放，检查构建、种子、基线、版本和结果，首处分歧停止 |
| `--debug-world <预设名>` | 使用预设中 World 组的地表种子和直径启动新服，文件名省略 .json。当前世界保持不变 |

控制台也可执行 `gh.Debug.Set Camera.BaseFovDeg=100`、`gh.Debug.Set Camera.BaseFovDeg=reset` 或 `gh.Debug.Set Building.SnapEnterCm=14 Building.SnapExitCm=20`。所有入口经过同一校验。存量承载重算会造成坍塌或同材质存在受损积木时，专服拒绝该批。质量、碰撞形状和固定网格不支持原地迁移。[参数清单](Tests/debug_parameter_catalog.json) 列出稳定键、生效时机、引用位置和对应回归入口。

~~~powershell
python Tests/check_debug_catalog.py
python Tests/check_debug_isolation.py
python Tests/test_debug_replay.py
python Tests/verify_debug_web.py
python Tests/verify_journey.py DebugServer DebugLocal DebugPreset DebugDisabled DebugAuthority DebugRace DebugLateJoin
python Tests/verify_journey.py DebugPlacement DebugCombat DebugMovement DebugDomains DebugCommands DebugWorld DebugReplay DebugCatalog
python Tests/verify_journey.py DebugSprint Actions --max-fps 60 --lag-ms 30 --variance-ms 10
python Tests/verify_journey.py DebugDisabled DebugInspect --max-fps 60
~~~

### 本机联机调试

运行 `python Scripts/workspace.py run multiplayer --seed 2026`。脚本先启动仅监听本机的编辑器服务端（种子 2026），等它开始监听后，再打开两个独立窗口连接实际端口。地表校验通过后，两名玩家自动降落在同一颗星球上。按住 Shift 和 W 快跑，按空格跳跃，在另一个窗口观察动作。按 P 释放鼠标以切换窗口。

每次启动的日志保存在 `Saved/Logs/NetDebug-*/`。在 `Server.log` 中查找两条 `Join succeeded` 和 `GalaxyHaven landing`。对照服务端与两个客户端的 `GalaxyHaven planet` 和 `GalaxyHaven home ready`，检查星球编号、生成器版本、地表种子、直径、区块数和 CRC 一致。结束时关闭两个客户端和服务端日志窗口。需要分开启动时，可在不同终端运行 `run server` 和 `run client`，客户端可加 `--address 127.0.0.1:7777`。

自动化验收时，让两个图形客户端连接同一个空服，同时在两个客户端运行 `Automation RunTests GalaxyHaven.Network.Planet`。测试通过游戏输入驱动两名角色折返和跳跃，检查第三人称相机、本地与远端角色的速度、位移、起跳、落地、重力和直立方向。测试根据对端实际快跑时间延长往返采样，最多 16 段。给其中一个客户端加 `-GHDelayPlanetInput`，可在角色就绪后延迟 8 秒再开始输入，检查先启动的玩家是否仍能被完整观测。

第三人称操作使用种子 2026 的新空服，两个图形客户端同时执行 `Automation RunTests GalaxyHaven.Network.Traversal`。编号较小的玩家测试右键瞄准、侧移、Tab、蹲伏、滑铲、翻滚与冷却，另一端观察姿态和速度。两端分别输出 `NetworkTraversal local OK` 与 `NetworkTraversal remote OK`。

在种子 2026 的全新会话中，让两名玩家保持初始位置，在两个客户端同时运行 `Automation RunTests GalaxyHaven.Network.Terrain`。测试通过 Shift + 滚轮分别将三种工具设为 2.5 米半径，再用鼠标施工，检查隧道通行空间、两端六处地形碰撞和复制岩块，再按 I 打开背包，建造箱子并在附近按 E 存取新采集的材料。对照两份客户端日志中的 `NetworkTerrain both players collision OK`，采样点数量与包含回填材料的 CRC 应一致。`NetworkInventory` 记录各自实际采集和转移的数量。与移动测试分开启动，避免测试场地和角色位置相互影响。

验证晚加入时，在首个客户端启动参数中加 `-TerrainFirst` 并执行同一测试，等服务端记录三次施工后再启动第二个客户端执行测试。第二个客户端应在降落前收到已修改的采样点，后续操作应同步到第一个客户端。

### 银河星图

#### 游戏内操作

联机降落后按 M 或点击右上角“星图”打开银河星图。星图右上角可切换背包，返回时保留选择和视角。

- 滚轮以指针位置为中心缩放，范围 65%～600%。按住左键拖动平移。
- 左键点选星球会高亮从主星出发的途经航线，右侧显示编号、名称、类型、直径、资源或设施、通行规则和路线。球体插画只用于导航。
- “定位选中星球”将星球移至画布中心，至少放大到 200%。“重置视图”恢复全图和 100% 缩放，保留当前选择。

[客户端画布](Source/GalaxyHavenClient/Private/Galaxy/SGHGalaxyCanvas.cpp)使用 Slate 局部坐标绘制和命中。背景星尘和球体纹理在收到星图时创建，拖动与缩放不重新生成。使用有渲染的 `-game` 实例，在控制台运行 `Automation RunTests GalaxyHaven.Chart.Mouse` 可检查星图鼠标操作。

#### 离线导出

在游戏根目录执行下列命令。每次会先构建并测试本地 GameTools 与游戏生成器，无需启动编辑器。Linux 将 `python` 换为 `python3`。

```sh
python Scripts/workspace.py galaxy
python Scripts/workspace.py galaxy --seed 2026 --homes 1
```

第二条命令生成 `Saved/Galaxy/galaxy-2026-1.json` 和同名 SVG，直接用浏览器打开 SVG 即可。文件名末尾为预览家园数（0～4），默认 0。相同参数再次导出会覆盖对应预览。种子为 0～4294967295 的十进制整数，默认 2026，0 也是固定种子。

[生成器](Source/GalaxyHavenGameplay/Private/Galaxy/GalaxyMap.cpp)按固定顺序放置以下目的地。GameTools 只按给定半径计算对数螺线上的点。随机取样、重试和全部游戏配置由 GalaxyHaven 管理。

| 星球 | 编号 | 基准直径 | 生成直径 | 航线 |
|---|---|---:|---:|---|
| 中央主星 | C | 1,000 m | 800～1,200 m | 固定原点，连接四臂首站 |
| 公共资源星 | A1～D6 | 500 m | 400～600 m | 每臂六站，首站免费往返，初林 A1 为首航目的地 |
| 私人家园 | H 加正整数编号 | 200 m | 160～240 m | 独立追加，标记为需授权的直达航线 |

星表版本 1 的 `nodes` 包含稳定编号、类型、资源、直径和地表种子。`links` 为双向航线。导出坐标按星盘半径归一化，+Y 向上，间距至少 0.14。生成器以十万分之一星盘半径为单位取整。地表尺寸单独用米表示。每个星位最多尝试 32 次，失败时不返回残缺星图。家园按调用顺序追加，编号重复或无空间时保留原图。需要保留布局时应保存生成结果和版本，避免依赖跨平台浮点计算完全一致。

[UE 世界子系统](Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxySubsystem.cpp)在服务端进入世界时生成公共星图。可用 `python Scripts/workspace.py run server --seed 3141` 或地图 URL 参数 `?GalaxySeed=3141` 指定种子。[GameState](Source/GalaxyHavenGameplay/Public/Galaxy/GHGalaxyGameState.h)向客户端同步公共星球和上游航线。客户端不重新抽样，日志中可搜索 `GalaxyHaven chart ready`。

### 共享星球

H1 的基准直径为 200 米，山脊和低地在半径 100 米的基准面上起伏。当前会话的所有玩家共享这颗星球，尚未接入私人归属和访问权限。离线导出的随机直径规则保持不变。

**野怪游荡**　首位玩家落地后，[专用服](Source/GalaxyHavenServer/Private/Planet/GHWildlife.cpp)随机生成 **10～20 只橙褐色野怪**。其中两只优先在首位玩家前方约 12～22 米处找空地，其余在全球随机分布。无需打开营地。玩家晚加入时会看到同一批野怪，关闭并重建服务端场景后重新抽取。

**野外战斗**　靠近橙褐色野怪时，按 **X** 收起工具，锁定环视后轻点**左键**连击或长按蓄力。在 3.5 米内无遮挡的存活野怪中优先选择正面目标，夹角相符时取最近的一只，按下后锁定该目标，松开时再次检查距离和遮挡。没有可攻击的野怪时，仍可攻击营地的青绿色训练兽。荒原狼有 80 点生命，约 12 秒后刷新。岩背狼有 120 点生命，约 18 秒后刷新。野外击杀不计入营地狩猎委托，击杀者可在营地领取对应物种的个人掉落。

野怪在出生点附近游荡，发现 10 米内可见的玩家后以约 3.6 米/秒追击。进入 2.2 米后先预警 0.8 秒，再扑咬一次，随后休息 1.4 秒。荒原狼基础伤害为 12 点，岩背狼为 16 点，护甲减免 2 点。看到预警时可按 **Ctrl** 翻滚、拉开距离、躲到墙后，或在学会疾步后按 **L** 躲避。扑咬只会命中预警时锁定的玩家。

目标死亡、离线、距离超过 16 米、离出生点超过 26 米，或追击中持续丢失视线或受阻约 1.5 秒，野怪就会脱战，回到出生区域后恢复生命、继续游荡。移动时按球面探地并尝试绕开障碍，尚无全局寻路。回程被困超过 12 秒或脚下失去支撑时，在原领地重选安全点。若区域被占满，每秒重试一次。专用服每秒模拟 10 步，向所有客户端复制位置、朝向、目标、行为、生命值和代次。客户端平滑显示移动并绘制血条和预警。

服务端在 25 颗公共导航节点之外，通过 GameState 下发 H1 的编号、星图位置、直径、地表种子和生成器版本。球心由当前生成器约定。三端各自在 Gameplay 生成地形和碰撞，网络不传输完整网格。客户端提交按区块、毫米精度顶点和三角形索引计算的 CRC。服务端等本地碰撞就绪并核对版本、种子与 CRC，再选择安全落点并生成、分配角色。校验失败时停止降落并提示错误。

| 操作 | 效果 |
| --- | --- |
| WASD 或方向键 | 相对镜头在球面上移动，角色朝行进方向转身 |
| Shift / 空格 | 按住 Shift 快跑，按空格跳跃 |
| 移动鼠标 | 水平自由环视，俯仰限在向下 78° 至向上 70°，保持当地上方朝上 |
| 按住右键 / 左键 | 近景持弓、枪械或试射枪时，默认按住右键进入过肩瞄准，侧移或倒退时面向准星方向，松开恢复。可在设置中改为点击切换。建造中自由光标按住右键可转镜，拖动施工时右键只取消这一笔，保留所选工具。左键使用手持物。空手轻击三连。持剑连续短按接轻击，连续长按松开接重击，各四刀。无目标也能接招 |
| Ctrl | 站立着地时沿移动方向翻滚，无方向输入时向镜头前方翻滚。建造时禁用翻滚，可用 Ctrl + 滚轮缩放镜头，按住 Alt 开启对齐吸附 |
| C | 站立与蹲伏切换。冲刺达到速度后按 C 滑铲，结束保持蹲姿。蹲下时按空格尝试站起。积木栏内 C 保留为切换材质 |
| 滚轮 | 平滑拉近拉远，远处焦点逐渐转向球心。建造时滚轮改为旋转、换位或切换墙体工具，Ctrl + 滚轮可缩放镜头 |
| Shift + 滚轮 | 选中地基时调高度。手持地形工具时，向上扩大半径、向下缩小，默认每档 0.5 米。三种工具在本次地表会话内分别记忆 |
| V / Home | 在同一场景内切到整星距离，或回到跟随角色的默认距离与俯角 |
| Esc | 打开游戏菜单，选择「设置」调整个人偏好。背包、营地、拖动和锁定目标时优先退出当前操作。联机世界继续运行 |
| P | 切换环视和光标模式。可以点右上角“恢复环视”。自由光标下手持地形工具时，按住右键临时转动镜头，松开回到光标操作。持枪或长弓时可直接向光标处射击，右键恢复环视并进入近景瞄准 |
| Tab 或 I | 打开或关闭背包。在「建造」分类点选构件或拖到场景，按 Esc 也可关闭背包 |
| E / F | 在自己的箱子旁开箱 / 拾取附近可收纳的物品 |
| J / L | 连接营地或开关面板 / 疾步。近战普攻和蓄力共用左键 |
| H | 在已连接的营地旁展开个人机械独轮车，或在可站立处收起 |
| X | 收起手持装备。建造状态下仍保留绞盘解除操作 |
| M | 打开星图，联机角色仍留在地表。选择“共享星球”并点击“进入共享星球”返回同一角色 |

右上角“全景”仍可进入独立观察模式，点击“继续行走”回到同一角色。近景跟随时从肩部向镜头做球形扫掠，遇到墙面或地形会收近镜头，解除遮挡后平滑拉远。环视和光标模式保持同一肩侧视点，开关背包时不会横移。贴近人物时会隐藏自身模型，拉远后恢复。拉远观察不扩大施工权限。

[地表角色](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp)沿用 UE 的角色预测、服务端校正和模拟代理复制。[移动组件](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetMovement.cpp)在服务端和自主代理的每个移动步按位置更新重力，快跑、瞄准、翻滚和蹲伏意图随移动指令发送。服务端与本地预测都根据地面和速度计算滑铲。翻滚约 0.46 秒，滑铲约 0.62 秒，共享 0.9 秒起动间隔。翻滚进度 12% 至 82% 期间和疾步期间能躲避训练兽的反击，滑铲不免伤。其他玩家的角色接收 UE 复制的重力方向。[地表视图](Source/GalaxyHavenClient/Private/Planet/SGHPlanetView.cpp)协调角色移动、输入与模型更新。[相机](Source/GalaxyHavenClient/Private/Planet/GHPlanetCamera.cpp)负责降落和跟随，[地表取点](Source/GalaxyHavenClient/Private/Planet/GHSurfaceTarget.cpp)为钻探、填土和[建造预览](Source/GalaxyHavenClient/Private/Building/GHBuildToolPreview.cpp)提供目标。

[角色外观](Source/GalaxyHavenClient/Private/Planet/GHExplorerSuit.cpp)使用 UE 第三人称模板的 Quinn 和 ABP_Unarmed。构建编辑器或游戏时，`Scripts/workspace.py` 从本地 UE 的 `Templates/TemplateResources/High/Characters` 准备角色资源。生成的 `Content/Characters/Mannequins` 不提交 Git。新工作树先执行 `python Scripts/workspace.py build editor`。

### 玩家设置

在地表按 **Esc → 设置**。左侧有游戏、操作、按键绑定、建造和界面五页。调整后立即应用，滑块松手时自动保存。点「恢复」只恢复当前一项，「恢复本页默认」仅清空本页的个人修改。界面语言覆盖菜单和设置页，已有玩法文案仍保留中文。

- 按键支持主键、备用键、鼠标和组合键。点击键位开始录入，退格清空，Esc 取消。冲突时可以替换或取消。同一键在不同场景下的共享动作一起改绑。设置了 Ctrl 组合键后，单按 Ctrl 在松开时翻滚，触发组合键时不会翻滚。默认 **P** 在自由指针和环视间切换。
- 新档默认吸附，按住 **Alt** 暂时关闭。已有个人设置继续生效，也可改成按住开启、一直开启或一直关闭。地基和墙的个人旋转步长须为专服步长的整数倍，否则实际操作回退到专服步长。积木单格续建可自动匹配命中邻格的材质，库存不足时仍尝试手选材质。
- 个人覆盖值保存在 `Saved/Config/<平台>/PlayerSettings-Client1.ini`。本机联机启动器给第二个客户端传入 `-GHSecondPlayer`，使用 `PlayerSettings-Client2.ini`。未覆盖的调参项跟随项目默认配置和当前调试值。F10 开发调参和仓库默认值仍然独立管理。
- 开发时在 `Source/GalaxyHavenClient/Private/Settings/GHOptions.inl` 注册选项，界面和持久化共用注册表。第八列与第九列只允许一个默认值来源。独立偏好填数值和 `Count`，跟随调参的偏好填 `NullOpt` 和来源参数。消费处读取本地玩家子系统的 `Get` 或 `On`。动作在 `GHPlayerSettings.cpp` 的 `Actions()` 登记。
- 运行 `python Tests/verify_journey.py PlayerSettings` 验证一服双端并重新启动。自动化使用独立的临时配置，不触碰玩家存档。

### 角色动作与现场调参

[姿态选择](Source/GalaxyHavenClient/Private/Animation/GHPoseResolver.cpp)先确定移动、骑乘或翻滚，再选择上身战斗、工具、手势和搬运。连招按真实起招实例衔接，举盾和双段从服务端启动快照取时间窗。伤害、地形和交易仍由专服提交。营地采木和采矿、制作、开工、建厂与领取成功后才发短手势。机器在还有人加工时持续运转，离开设施不打断已开的工单。晚加入只恢复公开运转状态。

设置 `UE_ROOT`，将本机已授权的工作动作包放在平级 `data/TheImmersiveTemplate`，近战包放在 `data/BasicMultiplayerMeleeComb`。新工作树先构建编辑器，再按需运行以下命令。脚本使用独立临时工程，输出到本地 `Content/Characters/Mannequins/Anims/Construction` 和 `Combat`，检查结果写到 `Saved/Logs/GHAnimationBake.json`。资源清单修改后用 `--write-map` 刷新客户端映射并重新构建。

~~~powershell
python Scripts/prepare_work_animations.py --check
python Scripts/prepare_work_animations.py
python Tests/test_animation_catalog.py
~~~

[动作清单](Scripts/animations.json)收录五段工作片、四段空手近战候选和四段方向受击。空手第三段原片是踢技，第三击使用程序拳。四段受击取自本地 BasicMultiplayerMeleeComb 中标记的 HitReact_Front、Back、Left、Right，仅叠加相对首帧的上身旋转。需要单独重建时可运行 `python Scripts/prepare_work_animations.py --only HitFront HitBack HitLeft HitRight`。缺少可选序列时逐个回退，挥镐、翻滚和出拳有程序动作，拾放、搬运和操作保留基础姿态。图形端仍需 Quinn 和基础动画蓝图。

用 `python Scripts/workspace.py run multiplayer --seed 2026 --debug-window` 启动。F10 的「参数」页搜 `Animation.`，在「监控」页看当前动作、窗口、片段、手部误差和预测纠偏。调整权重立即影响本机，时长和相位曲线从下一次相应动作取值。可用 `gh.Debug.Set Animation.PickupMs=720 Animation.PlaceMs=500 Animation.CarrySpeed=8` 比较拾放节奏。`Animation.LegFadeStart` 必须小于 `Animation.LegFadeEnd`。攻击时间窗、采集产量和工单时长仍由有权限的首端按原领域提交。调试开关不影响无工具启动的正常动作。

~~~powershell
python Tests/verify_journey.py WorkPose ToolPose PoseMix PoseFallback ProductionPose DebugAnimation DebugAnimationJoin
python Tests/verify_journey.py PoseMix ProductionPose DebugAnimation --max-fps 60 --lag-ms 50 --variance-ms 10
~~~

`PoseMix` 对照两端的起招来源和实际分层，`PoseFallback` 让第二端禁用可选动画。后面三项分别验证并发开工和回执、两端独立调参与旧工单快照、真正晚加入后的运转恢复。开发环境可单独在测试终端设置以下环境变量，用完后关闭该终端。常规启动不记录逐帧数据。

| 环境变量 | 使用方式 |
| --- | --- |
| `GH_PROFILE_POSE=1` | 在各客户端日志中按 `GHPose cost_us=` 汇总每次姿态回调的微秒数。日志写入时间不计入回调 |
| `GH_POSE_FRAMES=1` | 运行 `WorkPose PoseMix`，在对应的 `Saved/Logs/P01-*` 目录保存两端拾放和连招画面 |
| `GH_POSE_BUDGET=1` | 单独运行 `python Tests/verify_journey.py DebugInspect --max-fps 60`。甲开启监控、乙关闭监控，分别预热 10 秒、采样 60 秒。在真实网格副本上测量姿态选择、三段连击及施工，记录 `PoseBudget` 的中位数和 P95。引擎启用计数时，检查预热后的游戏线程 `Malloc` 和 `Realloc` 次数。关闭监控时非零会失败。下发给角色的操作和伤害保持原样 |
| `GH_TEST_MULTIPROCESS=1` | 在同时编译其他目标的开发机上让联调进程使用 UE 多进程模式，减少启动平台探测与构建锁冲突 |

挖掘镐沿用原来的挥击节拍。拾取地面物品或放置构件、积木成功后，两端播放对应动作。选择建造构件、放置类积木工具或从背包拖出建材时，角色双手做搬运姿势，退出预览时收手。搬运不生成额外物品。翻滚只改变骨骼姿态，位移仍由角色移动组件处理。

在种子 2026 的新空服上用两个客户端同时执行 `Automation RunTests GalaxyHaven.Network.WorkPose`，检查扔出再拾取一份木材、预览并放置一块地基时的手部位置、库存恢复及两端结果。另开新会话运行 `GalaxyHaven.Network.ToolPose` 和 `GalaxyHaven.Network.Traversal` 检查挥镐和翻滚。

### 手持装备和使用动画

[装备组件](Source/GalaxyHavenGameplay/Private/Planet/GHEquipment.cpp)保存当前手持物、动作开始时间和命中目标。角色保留换装、地形和建造请求的可靠通道。操作端在提交有效预览时立即起手，服务端确认成功后复制动作给旁观者。被拒绝的请求可能在本人屏幕上挥空，其他玩家不会看到命中动作。短时间内重复点击可共用一次挥动，射击可从举枪姿势继续后坐。动作不改变施工间隔、库存或伤害结算时机。

[客户端骨骼动画](Source/GalaxyHavenClient/Private/Planet/GHToolPose.cpp)沿用行走和下蹲姿态，在上半身叠加挥镐、双手铲土、钻进和试射。握点跟随右手，左手负责托举或配重。手臂按当前骨长求解，朝向以角色的当地水平面为准。翻滚、滑铲、收起或换装都会打断动作。

在种子 2026 的新空服上，用一个客户端执行 `Automation RunTests GalaxyHaven.Network.ToolPose`，检查四种动作的手腕位移、臂长、钻头转动及收起中断。加 `-ToolFrames -UseFixedTimeStep -FPS=30` 可在 `Saved/Screenshots/WindowsEditor` 记录侧面演示帧。该测试只驱动动作，实际鼠标请求、远端试射和移动打断分别由双客户端的 `Terrain`、`FieldPack` 和 `Traversal` 验证。

### 联机地形改造

角色初始空手。按 **Tab**，在「工具」中选挖掘镐、填土铲、钻机或试射枪。当前手持物和左键动作显示在右上角，其他玩家也能看见手持模型。初始背包有四种基础工具和两件武器，每次只手持一件。空手时左键不会施工。试射枪只对静态积木生效。按 **X** 收起装备，选择建筑构件也会自动收起。拖泥土到地面会装备填土铲并回填一次。

挖掘、填土、开凿和建造共用施工镜头。俯视时镜头抬高，留出人物前方的地面。锁定环视时，向前推鼠标可把落点推远，接近水平时上下移动会放慢，方便微调。始终按屏幕中心实际命中处瞄准，按 **P** 释放光标后从原准星继续选点。自由光标下，左键单击施工，按住右键转动镜头。手持地形工具时滚轮调镜头远近，**Shift + 滚轮** 单独调半径。镜头拉远后高亮在屏幕上会变小，实际施工半径保持不变。

白点是锁定的命中点，旁边显示地表材料、施工半径及角色到命中点的距离。高亮来自可见地表与球形或胶囊形笔刷的交集，金色代表挖掘或开凿，青色代表填充。目标超过角色 12 米、有遮挡或填土会覆盖角色等物体时显示红色，不能施工。对准天空时没有地表高亮。

| 工具 | 操作 |
| --- | --- |
| 挖掘镐 | 在命中处挖去球形区域，默认半径 1.5 米，可调 1～3 米。 |
| 填土铲 | 测试阶段所有服均可零材料填土，默认半径 1.5 米，可调 1～3 米。若可能覆盖角色、建筑或落石，请调整位置。 |
| 钻机 | 从命中处沿瞄准方向开凿，默认半径 2 米，可调 1～2.5 米，两端为半球，中心线长 5 米。走近洞口，继续点击洞底即可延伸。 |

**观察坍塌**　找一块平地，装备填土铲，对准隆起的顶部连续堆出一根岩柱。退到侧面，用钻机横向切穿柱腰。若边缘仍有连接，用挖掘镐切掉剩余连接。上半段会向球心掉落，碰到斜坡后可能翻滚。普通短隧道周围的岩层可以分担重量，不一定会塌。

客户端提交工具、半径档位、瞄准射线、预期命中位置和库存版本。远景先从相机找第一个可见表面，再把射线起点移到命中点前方最多 20 厘米，保留原方向。服务端先核对角色装备和半径范围，再重新射线检测，校验施工距离、角色视线及填土区域的所有玩家、落石和建筑。命中位置偏移超过 2 厘米时拒绝施工，避免前一名玩家挖走地表后误伤后方洞壁。每名角色的请求处理间隔为 0.1 秒。

[增量同步](Source/GalaxyHavenGameplay/Private/Planet/GHTerrainSync.cpp)通过玩家控制器的可靠通道下发变化采样点的坐标、最终密度和回填材料。每批最多 1024 点，客户端重建碰撞并确认后再发下一批。等待期间重复改动同一点会合并。后加入的玩家先生成并校验初始地表，补齐本局稀疏修改后再降落。服务端日志可查 `GalaxyHaven terrain committed`，客户端可查 `GalaxyHaven terrain applied`。

修改保留在当前服务端世界中，切换星图或客户端重连不清空地形。重启服务端后恢复初始星球。暂不支持磁盘存档、水体模拟或对脱落刚体再次开凿。

[地形高亮](Source/GalaxyHavenClient/Private/Planet/GHBrushTarget.cpp)只写本地地表材质参数，沿用服务端笔刷的半径和长度。边缘经过 1 米网格的密度插值，实际坑沿和后续坍塌可能与笔刷轮廓略有差异。材质已随项目保存。修改[材质脚本](Scripts/create_terrain_material.py)后，用 UE 的 `-run=pythonscript`、`-script=<脚本绝对路径>`、`-AllowCommandletRendering` 和 `-RenderOffscreen` 重新生成。在新空服运行单客户端 `GalaxyHaven.Network.BrushTarget` 检查解锁保留落点、滚轮缩放、半径边界、远景施工及采样结果。附加 `-HomeScreenshots` 可查看坡面与坑沿截图。

[地形规则](Source/GalaxyHavenGameplay/Private/Planet/GHHomeTerrain.cpp)在星球局部米制空间生成三维密度场和两条天然岩洞，稀疏记录修改过的采样点。[角色](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp)校验命中、距离、遮挡和填土安全范围。[Gameplay 网格生成](Source/GalaxyHavenGameplay/Private/Planet/GHHomeGeometry.cpp)以 1 米间距分块运行 Marching Cubes，转为 UE 厘米坐标。[客户端](Source/GalaxyHavenClient/Private/Planet/GHPlanetMesh.cpp)按高度、坡度和光照给地表与岩块着色，蓝色表示低地。

[地表场景](Source/GalaxyHavenGameplay/Private/Planet/GHHomeScene.cpp)由各端的 `AGHGalaxyGameState::OpenHome()` 按需创建。场景在后台构建初始网格，在游戏线程安装地表碰撞。联机切换星图时保留场景和角色。施工时各端只重建受影响的 24 米区块及边界。承重和断裂由服务端计算，脱落区域的密度变化随地形一起同步。

[岩层支撑](Source/GalaxyHavenGameplay/Private/Planet/GHHomeSupport.cpp)使用局部静力近似。挖去实体采样后，在切口外围 8 米内按六个面的连接关系传递自重与弯矩，检查切口附近的承重截面。当前游戏参数为密度 2600 kg/m³、重力加速度 9.8 m/s²、等效强度 4 MPa。模型只近似局部断裂，不求解连续材料的完整应力场。

失去连接的判断会越过局部窗口，沿实体查找到深层基岩的路径。为避免把行星主体误判为碎块，200 米家园中搜索到 125000 个相连实体采样时也视为主体。[岩块](Source/GalaxyHavenGameplay/Private/Planet/GHFallenRock.cpp)按相连形状拆分，每块各轴最长 6 米，用组合盒近似碰撞。在 UE Chaos 中按质量和朝向球心的重力模拟掉落、碰撞与翻滚。服务端下发脱落岩块的组成采样点，客户端据此重建形状，运动状态使用 UE 刚体复制。

#### 自由建造与拆除

在**背包 → 建造 → 蓝图**中可以框选现场成员、保留门窗、设置拼接基准，或选用预设。可单独保存没有地基的杆架、窗框和平台。大设计一次确认，按可达范围和当前支撑分批施工，右键可暂停后续批次。现场的每个成员仍可单独受损或拆换。详见[蓝图操作](docs/controls.md#蓝图与原址重建)。个人设计默认保存在 `Saved/Building/Blueprints/Local`，同机多窗口用 `-GHBlueprintProfile=<32位GUID>` 分档。登记后的原址可锁定位置补缺，断线后保留本机设计并清除本局私有原址。

调试局在 `Placement` 域可调整 `Building.BlueprintMaxParts`、`Building.BlueprintMaxRoots` 和石墙报价。`Building.BlueprintRounds` 为分载及连锁对照轮数，默认 0 关闭，输出 D4/D5 日志，正式承重仍由游戏处理。`BuildInput` 域的 `Building.BlueprintRefresh` 只影响本机预览。

降落后按快捷栏里构件对应的数字键即可预览。默认按 **3** 选地基，瞄准绿色位置后再点左键放置。也可按 **Tab** 或 **I** 打开背包，选择「建造」分类，单击构件进入预览。背包内可用数字键选择快捷栏物品，背包保持打开，选中构件不会立即施工。

将建筑构件拖出，背包会收起并显示场景预览。拖动时滚轮旋转或换位，首块地基可用 **Shift + 滚轮** 调高。松开左键只放置一次并保留光标，**右键** 或 **Esc** 取消并返回背包。无效位置会提示原因。木材、石材、铁矿和铜矿可拖到地基顶面或已有积木外侧，泥土可拖到地表填充。拆除、爆破等工具可以点选，也可以拖到快捷栏。

从环视打开时，点选后会回到中央准星。有光标时可以点「换件」，也可直接切换快捷格。滚轮双向旋转或换位，**R** 向前切换。建造中用 **Ctrl + 滚轮** 缩放。远景也可瞄准角色 12 米内无遮挡的地表或构件，无需按 Home。绿色线框可放置，红色线框或提示说明限制。

**单击和拖建**　左键按下锁定起点，松开确认。地基、楼板和屋顶可拖出矩形，墙、立柱和梁可沿单轴重复。右键短按取消本笔，拖动右键可转镜。按住左键不会定时施工。换物或开包取消未提交的选区，已经发出的请求仍会接收专服回执。

**同材多形**　从背包的木材、石材、铁矿或铜矿格选择单格积木、板、墙、杆、坡面、弧面、踏步或其他形状。木板、金属与砖块也可用于拼装。石材和铜矿可组合成玻璃件，金属和铁矿可组合成合金件。两种配料在确认时一起扣除。饰面不改变强度。每个快捷格独立记忆当时的形状、规格、材料和饰面。对着现场件按中键可直接取样。

下表列出初次进入时的键位。将构件从背包拖到其他快捷格后，按新格号选取。拆除、开洞、补墙、墙格和爆破从背包选取。

| 默认入口 | 构件或工具 | 放置方法 |
| --- | --- | --- |
| 3 | 地基 | 首块在地面上默认每次旋转 15°。缓坡上用 **Shift + 滚轮** 调整首块高度，每档 20 厘米，最多额外抬高 1 米。瞄准已有地基边缘或旁边一圈空地，沿原有 4 米网格同向等高拼接。地表九点采样决定深度。首块地基向下探测 2.4 米，拼接块最多向下探测 4 米，顶面被山坡覆盖、下方无支撑或空间被占用时不可放置。开启吸附后瞄准已拆地基的旧址可按原位置和朝向补建，按当前接地支点重新验算承重。按住 **Alt** 可临时自由放置 |
| 4 | 墙壁 | 整墙宽 4 米，外侧与地基或楼板边缘齐平。滚轮或 R 默认沿四边每次转 90°。瞄准地基边缘外的裸地时也可吸附到边缘 |
| 6 | 立柱 | 瞄准角或边中点，滚轮或 R 在同组换位。Shift + 滚轮原地转 90°，双孔跟随柱的局部方向 |
| 建造页 | 横梁 | 选择有墙或立柱支撑的边。Shift + 滚轮原地翻面 |
| 建造页 | 屋顶 | 覆盖当前层，滚轮或 R 转 90°。先搭好能分担重量的支撑，例如两根对角立柱 |
| 建造页 | 整楼板、楼梯口板、楼梯 | 楼板与同层屋顶共用顶面，按 90° 选方向。楼梯只装在开口板上 |
| 建造页 | 防御墙、摆件 | 默认每档 15°。开启吸附可把防御墙接到前一段末端转弯，或让摆件在地基和楼板上靠墙、对齐。按住 Alt 临时自由放置 |
| Y | 敲击接头 | 瞄准立柱、跨缝板或拼装件，滚轮循环选择接点，左键敲击所选接头。已断的接头仍可查看 |
| 8 | 拆除与清理 | 切换到钻机，瞄准实际要移除的部位逐次切削，残件按命中的成员分别处理 |
| 建造页 | 开洞 | 默认门洞。滚轮、R 或点击形状按钮切换门洞、方窗、圆窗、拱门、自由切割。橙色框标出实际切除范围，预设左键单击，自由切割可拖动 |
| 建造页 | 补墙 | 在同一墙面内向缺口拖动，只补回缺失且接到原墙的格子。红框时无法提交 |
| 建造页 | 墙格 | 按 **R** 或点击模式按钮循环选择连铺、框填、框擦。单击改一格，拖动预览，松开整笔提交 |
| 建造页 | 爆破 | 瞄准静态建筑，查看以命中点为中心的球形范围。左键引爆一次。爆破可能让上方构件掉下并砸断其他支撑 |
| T | 绞盘 | 左键依次选两个挂点。**R** 收绳或暂停，**X** 取消首点或解除整根绳 |
| G | 三维积木 | 进入或退出积木栏。**C** 依次切换木材、石材、铁矿和铜矿，**R** 循环六种施工工具，也可直接点击工具按钮 |

**搭一座三层住宅**

1. 在背包的「建造」分类选地基。在高点定朝向，按住左键从起格拖到对角，松手确认。地表凸起时先用 **Shift + 滚轮** 抬高首块，或整平再建。相邻地基共用标高，逐块向下探地，原点地基移除后邻块位置不变。
2. 在首层用「加固柱架」布置四角柱和外圈内侧支点。**R** 或滚轮改变边中柱的优先方向，给入口和楼梯留出空间。选区边缘会避开准备围墙的外侧，单格按选定方向补柱。「四角柱」只放四角柱，「柱梁」同时加梁。承载不足时查看具体受力层和支点。
3. 用「外沿围墙」只围选区外沿，用「开洞」留门窗。拖动墙壁可沿单轴施工，「对墙」同时计算相对两面墙的载荷。需要分笔时按外边拉线，避免在分区内部多围一道墙。
4. 选「梯间」安装开口板和两跑折返梯，按入口、出口箭头确定朝向。已有整板可以原位换成梯口，受阻或损伤无法保留时整笔取消。换板会重新分配构件编号，已登记的本人原址同步更新重挂关系。选择整楼板后拖动补齐其余位置，已有梯口会保留。再上楼搭下一层，或在同一格继续同向叠梯。第三层用屋顶封顶。
5. 到达上一层后直接瞄准承载面继续拼接。「剖视」淡化遮挡件，碰撞、射程和遮挡检查仍然有效。鼠标中键取样，右键、换件或开包取消未确认的拖选。

**直接拼装**　从背包或数字格取出任一材料拼装件，瞄准地面即可起步。首件贴合允许坡度内的地表，附近的件按边缘对齐。瞄准已有实体的顶面、侧面或底面继续拼，系统自动连接所有吻合的有效支撑面。比如将大板搭在四根同高的杆上，四根杆可一起分担载荷。失去一端后重新核算其余连接和承载，失去全部支撑的部分会掉落。旧式地基仍可用于规则楼层和积木施工。

**从小组合到大结构**　框选现场构件，打开「编辑选区」里的「组合编辑」。可以多选成组、把几个组再组合，或另存子组后插到其他设计里。比如只保存两根柱子上的桥面，重用时瞄准对应的第一根柱子，第二个接点会按实际间距自动匹配。缺柱、间距不符或有歧义时先调整现场。全由外接拼装件组成的设计可沿宽或深拖成一排，每一份单独成组。保存的是独立副本，改名或删除原蓝图不影响其他设计。

**改造现场**　从现场采集后，可以在草稿里移动、旋转、解散或替换子组。点「应用到现场…」核对预览和用料，再确认施工。未改动的件保留原编号，同一笔中拆下的完好同规格拼装件可直接复用。变化涉及选区外依赖、损坏的拼装件或需更换传统建筑构件时会拒绝整笔改造。编辑中现场已变化需重新采集。

**尺寸与限制**　每跨 400 厘米，模数 20 厘米，墙高 260 厘米。柱高 300 厘米，梁高 40 厘米，楼板厚 20 厘米，层高 320 厘米。墙顶在没有梁柱的完好位置自动封边。梯段每跑 8 级，每级升高 20 厘米。没有固定楼层上限。每层需要真实的支点和承载余量。相邻地基之间只有明确连接的支点可以分载。常规拖建范围最多 8×8 格。大蓝图默认每批最多新增 128 件，受实际射程、视线、材料和接点约束。预览显示剩余总用料，分批扣费。绿色为本批新增，蓝色为附近待建件，红色提示冲突或改造将拆下的件。组合可以继续嵌套，禁止引用自身或形成循环。当前蓝图格式为 V7，旧设计不会自动迁移，现有文件保留。

**改建与拆除预览**　在背包的「建造」分类选「墙壁」，点「改石墙」或「改门框」，瞄准完整木墙后单击。再点同一按钮返回放置。石墙默认消耗一份石材，整墙质量由 560 千克增至 840 千克，承载上限由 36 千牛增至 54 千牛。木门框不耗料，留出 8×11 格门洞，墙顶有梁需要承托时拒绝改建。改建保留原楼层、朝向和槽位，分配新构件编号。两人同时改同一面墙时只向成功的一方扣料。钻切会重新计算剩余材料、接头与支撑。专服以确认时的支撑状态为准。

**旋转步长**　在本机开发局用 F10 打开「选位吸附」，也可由有权限的客户端执行 `gh.Debug.Set Building.FoundationTurnDeg=45 Building.WallTurnDeg=90`。地基、防御墙和摆件分别用 `FoundationTurnDeg`、`FenceTurnDeg`、`DecorTurnDeg`，可设 15° 到 180° 的 15° 倍数。墙壁换边、立柱原地旋转及楼板和屋顶转向分别用 `WallTurnDeg`、`PostTurnDeg`、`PlateTurnDeg`，可选 90° 或 180°。所有键加 `Building.` 前缀。专服同步后下次旋转生效，已放置构件保持原状。

**改建与炮击调参**　在调参局的「选位吸附」分组修改下表参数，或执行 `gh.Debug.Set Building.StoneWallCost=2 Building.ShellRadiusCm=60 Building.ShellDamage=22 Building.ShellInterval=0.75`。整批通过校验后由专服同步，重新选位后使用新值。

| 稳定键 | 默认值 | 范围 |
| --- | --- | --- |
| `Building.StoneWallCost` | 1 份石材 | 1–100 |
| `Building.ShellRadiusCm` | 80 厘米 | 0–200 |
| `Building.ShellDamage` | 50 点 | 1–1000 |
| `Building.ShellInterval` | 0.5 秒 | 0.02–10 |

**建造参数**　服务端从 [DefaultGame.ini](Config/DefaultGame.ini) 的 `GHGalaxyGameState.BuildSettings` 读取下表参数，创建星图时校验并同步给客户端。直接编辑 INI 后重启专服并重新连接。调参局可在独立窗口中热改，旧预览需重新选位。共享选位通过 `GH::Building::Tuning(World)` 读取本局数值。构件尺寸和接头网格见 [GHBuildGeometry.h](Source/GalaxyHavenGameplay/Private/Building/GHBuildGeometry.h)，质量和承重常量见 [GHBuildingSupport.cpp](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)。

| 配置字段 | 默认值 | 作用 |
| --- | --- | --- |
| `LiftStepCm`、`MaxLiftSteps` | 20、5 | 地基调高步长与档数上限 |
| `FreeDepthCm`、`SnapDepthCm`、`MinGroundDot` | 240、400、0.85 | 独立与拼接探深、独立落点法线与径向的最小点积 |
| `ContactSkinCm`、`DecorInsetCm` | 0.5、2 | 贴面查询收缩量、摆件靠墙允许嵌入量 |
| `SnapEnterCm`、`SnapExitCm` | 10、15 | 摆件进入与脱离轴对齐的距离，脱离距离至少等于进入距离 |

客户端可以在本机调试面板中调整回执超时（默认 5 秒）和拖动阈值（默认 4 像素）。施工范围、射程和碰撞由专服复核。

**搭一座积木桥**　先放一块地基。按 G 选木材，在地基顶面各放一格做桥墩，两墩之间空一格。切到「拉线」，从一根柱的顶面拖到另一根的顶面，松开铺三格桥面。共消耗初始背包的五份木材。按 Tab 装备试射枪，从侧面打木墩。第一发留下损伤，第二发清掉该格。另一根墩仍在时桥面保持静止。两根都被打断后，桥面会作为一组残件落下。在背包选择「建造」，点「拆除」后单击残件清理。

**编辑范围与消耗**　每格边长 20 厘米，每个地基范围水平 20×20 格，竖向每 16 格为一段，只储存有数据的段。跨段继续检查连通和实际承重面。单放瞄准地基顶面或现有积木外侧。拉线沿单轴，框填、框擦取两端格围成的长方体，每笔最多 512 格。放置与换料按实际新增的目标材料每格一份，修复按受损格原材一份。同材质重放不会消除伤痕。拆除、击穿和换下的旧料不返还。旧墙工具与积木分开操作。

**试射和承重**　试射最短间隔 0.2 秒，射程按角色 12 米交互距离复核。木格 20 耐久，单发扣 10。石格 30 耐久，单发扣 6。铁矿和铜矿块暂时沿用石格的重量、承载和耐久参数，铺设和修复分别消耗对应的矿石。只有服务端保存受损值，命中未击穿时不改建筑版本。合并盒按实际命中点、地基姿态和表面法线反查格号。外露面按材质合并，换料不重建碰撞。铺设、换料会预检重量和接地支撑，超载拒绝。拆除和击穿可触发坍塌。试射仅针对静态积木，旧爆破与绞盘仍用于原有构件。

**积木炮击**　装备试射枪后按 **R** 切到炮击，查看高亮格和基础伤害，左键开火。再按 **R** 或重新装备回到单格试射。以命中格中心为球心，只影响同一地基网格内的静态积木。按材质减伤后保留未击穿格的伤痕，失去支撑的积木整组脱落。单格试射和炮击共用射击冷却。专服按接收顺序结算射击与修复，旧版本请求需重新选位。玩家挡住缺口时不能补建，等人走开再填。建筑爆破仍从背包「建造」页选取。

**积木测试**　在无界面编辑器专用服执行 `Automation RunTests GalaxyHaven.GameTools.Block`。一服双端使用种子 2026，每轮新空服，三端加 `-GHTraceBuildSync`。两名玩家分别执行 `Automation RunTests GalaxyHaven.Network.BlockBridge`，核对同格重复命中、两端库存和三格残件。第二轮服务端增加 `-GHBlockTestStone -GHBuildPageSize=1`，两端执行 `Automation RunTests GalaxyHaven.Network.BlockRepair`。该测试开关只在开发自动化构建中给每人补两份石材，供换料、修复、满血拒绝和快照恢复使用。两端出现 `NetworkBlockRepair OK` 后还会验证旧清理请求被拒，用钻机清走桥面、用相同版本抢建左墩并重放旧射击意图。确认两端均输出 `NetworkBlockRebuild OK`，最终版本为清场完成版本加 2，只有先到的施工请求扣一份木材。

**两人同建**　两名玩家同时瞄准同一角位时，先通过服务端复核的一方放置成功，另一方会收到现场变化的提示。此时重新瞄准即可。角色挡住预定位置、视线受阻、缺少支撑或试放会导致失稳时均拒绝。客户端只绘制预览，权威确认后两端才出现可踩踏的碰撞。

[共享放置规则](Source/GalaxyHavenGameplay/Private/Building/GHHomeBuilding.cpp)在选定楼层的局部平面使用 GameTools Building 选位并检查槽位，再用 Destruction 判断锚点连通性。[静载计算](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)复核自重、单支点弯矩与地基接触区。相邻地基独立承重。构件 ID 在会话中递增，地基以自己的 ID 标识承重范围，普通接头按上下构件的 ID 标识，柱脚再区分 A、B 两个端点。

**连接战损**　跨缝板的 A、B 分别对应近柱和远柱，拼装件接点超过两处时显示当前序号和总数。滚轮可双向切换，断开的接点保留原编号。左键单击会断开选中的整条连接。其余支撑能否托住构件由实际载荷决定。

**柱脚战损**　打开背包，按 Y 瞄准固定立柱。金色标记指向选中侧，红色表示已断。每侧初始耐久 100，每次命中扣 50。只剩一侧时仍按一个柱底支点承重。可以在同一块地基的相邻两角各立一柱并搭一根梁。击断其中一柱的两侧接头后，另一柱可继续托住轻梁。再击断另一柱，梁和最后一柱一起脱落。屋顶的重量和弯矩仍单独检查，单根柱未必托得住屋顶。

专用服复查瞄准射线、交互距离、地形与建筑版本、立柱与承载件（地基或楼板）的 ID 及端点。每次有效损伤都要更新耐久显示，因此都会发布一个建筑版本。两人从同一版本出手仅首笔生效。原操作号和原参数返回缓存回执，同号改参会被拒绝。两侧损伤随增量和快照同步，重建只使用新编号。旧的整对断边仍然能一次断开整组柱脚。客户端和服务端需要使用同一版协议。

[建造请求](Source/GalaxyHavenGameplay/Private/Building/GHBuildRequest.cpp)沿用玩家角色的可靠通道。角色保留最近 64 次操作的原始回执，更旧的操作号不能再次提交。[服务端](Source/GalaxyHavenServer/Private/Building/GHBuildAuthority.cpp)重新检查角色、地形与建筑版本、射线、目标 ID、位置和槽位。成功才更新建筑版本。[共享场景](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSync.cpp)按复制记录建立静态碰撞，[客户端](Source/GalaxyHavenClient/Private/Building/GHBuildingView.cpp)为每个静态构件或独立墙片挂接一份模型。

[选区展开](Source/GalaxyHavenGameplay/Private/Building/GHConstructionLayout.cpp)将操作转换为按格定位的候选件。[换板和承载计划](Source/GalaxyHavenGameplay/Private/Building/GHConstructionPlan.cpp)负责重挂依附件、保存损伤并调用与蓝图共用的[整批校验](Source/GalaxyHavenGameplay/Private/Building/GHBuildValidation.cpp)。[射线预览](Source/GalaxyHavenGameplay/Private/Building/GHConstructionPreview.cpp)在两端重建同一选区。专服只接收施工意图，[场景提交](Source/GalaxyHavenGameplay/Private/Planet/GHHomeScene.cpp)准备完所有碰撞和材料后才发布单个版本。

执行 `python Tests/verify_journey.py BuildingServer BatchPlacement ThreeStorey ThreeStoreyHouse --quick` 可检查共享规则、鼠标选区、同格叠梯和整栋通行。整栋用例由专服分笔建好 3×3 三层住宅，再让两位玩家接收完整快照，分别从一楼走到三楼并返回。

**拆除与坍塌**　用钻机切断承重柱会触发重新验算。两根对角柱支撑屋顶时，一侧失效可能使另一侧弯矩超限并导致屋顶脱落。挖空偏载地基一侧也可能引发坍塌。残件按实际成员继续切削。补建前须让出空间，新件取得新 ID，保留件的伤痕和断边继续生效。

[结构求解](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)按地基分别计算。服务端可用 `BreakJoint(上件 ID, 下件 ID)` 断开已有接头。地形碰撞更新后，[服务端](Source/GalaxyHavenGameplay/Private/Building/GHBuildingPhysics.cpp)批量复查受影响地基的九个接触点。每次操作统一递增一次建筑版本。失去固定点的部分保留完好的内部连接，每个脱落组对应[一个复制刚体](Source/GalaxyHavenGameplay/Private/Building/GHBuildingDebris.cpp)，组号为最小成员 ID。首次下发组内构件和相对姿态，之后由 UE 同步运动。整组静态碰撞撤下后才激活动态组合盒，客户端按成员挂接模型。

**开洞和补墙**　点选「开洞」，瞄准一面完整墙。门洞为 8×11 格，拱门最宽 8 格、最高 12 格，均从地面起算。方窗为 8×5 格，圆窗为 8×8 格内的对称轮廓。窗户跟随准星，靠边时整体向内移动。预设只对原墙范围生效，待切区域缺格时应先补齐。点选「补墙」后沿缺口拖动修补，较宽缺口可多补几笔。自由切割与修补的两端都要在同一墙面内。玩家或残件挡住要补回的任何一格都会拒绝整次修补。横向切断整面墙时，上半段会掉落，用钻机可清理。整墙槽位在最后一片静态墙移除后才释放。

**从地基起墙**　点选「墙格」，瞄准地基顶面距边缘 40 厘米以内的位置，单击起一格或沿边横拖。也可从已有墙面向外拖，沿途格子逐面相连。框填和框擦取对角两格围成的矩形，包含边界。预览只标出实际变化格。填入的部分必须接到地基或原墙并通过静载检查。若有一格被角色、残件或其他物体占用，整笔拒绝。可以先立一根墙柱，横向连铺顶排，再在另一端补柱，观察框擦左柱中段后顶排是否仍有支撑。

[射线检查](Source/GalaxyHavenGameplay/Private/Building/GHBuildPreview.cpp)锁定一面墙。预设开洞由双端按形状和同一瞄准点重算。自由切割、补墙按距拖动线段 55 厘米以内的格心选格，「补墙」只修原墙。「墙格」可以在原来的 20×13 格基础上向左、向右和向上各延伸 8 格，可编辑范围为 36×21 格、厚一格。每格长宽高均为 20 厘米。底行中间 20 格可以直接承重，原墙顶部中间两格完好且同片时可接梁。

[墙体编辑](Source/GalaxyHavenGameplay/Private/Building/GHWall.cpp)调用 GameTools Voxel 批量编辑并按六面邻接划分片段。[分片与接头](Source/GalaxyHavenGameplay/Private/Building/GHWallEdit.cpp)保留原墙编号，每个独立片段分别受力。质量按格数相对原墙 260 格计算。已断的梁接头在墙片脱落或清理后仍保持断开。切掉的材料直接消失，脱落片随服务器刚体移动。静态和动态碰撞都由实心矩形拼合，客户端只绘制外露面。

切墙、补洞、连铺、框填和框擦都逐格复核实际变化的格心。任一格心距角色超过 12 米，或相机、角色任一视线受阻，整笔拒绝。切补还要检查扫掠中心线。地形分批同步期间暂停选择新绞盘挂点，已挂绳仍可收放和解除。

**晚加入与缺失更新恢复**　[玩家控制器](Source/GalaxyHavenGameplay/Private/Galaxy/GHInventoryGameMode.cpp)在地形首次追平后启动[建筑同步](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSync.cpp)。服务端按当前版本冻结快照，每页最多 64 条，每名玩家同时只有一页待确认。收到完整快照后，[客户端](Source/GalaxyHavenGameplay/Private/Building/GHBuildingReplica.cpp)按稳定 ID 合并记录，核对地基、残件、槽位及断边引用，保留已删编号。墙片的原墙编号和材料表随版本同步，快照同时校验连通性和同槽片段有无重叠。姿态和形状没变的静态件复用已有碰撞和模型。

同一世界的 GameState 管理一个会话。快照与增量都不能复活已删 ID、改换构件类型、地基、姿态或槽位。整墙第一次编辑可用自身编号作为原墙编号。只允许空服卸载家园，有在线玩家时保留当前场景。重开时保留地形改动、建筑版本和残件组，恢复刚体姿态、线速度、角速度及休眠状态。新玩家先核对初始地形 CRC，再追平编辑。重建世界才开始新会话，目前没有跨进程存档。

服务端保留最近 32 笔建筑增量。快照传输期间仍可施工，传完后从快照版本逐笔追平。落后超过窗口或客户端发现增量基线不符时，只为该玩家重发最新快照。重复和过期更新直接忽略。页面确认与落地确认分开。未收齐快照或等待残件碰撞时暂停本地建造预览，只有地形、建筑版本追平且相应碰撞就绪才分配角色。

中间页只确认收件，末页还要回报已应用版本。即使后续没有施工，未应用的末笔也会触发恢复。连续两次拒绝快照后停止给该玩家发页，暂停建造并提示重新连接。确认协议已变更，客户端和服务端需配套更新。

**墙格同步**　每个 8×8 块用 64 位表示该片段内的实心格。快照和新片只发非空块，增量只发变化块的最终值，清空时也要发送零值。片段编号、原墙编号、组号和删除标记与格表一起校验。丢块或校验不符时保留上一版本并请求快照。残件从已确认的建筑记录取形状，等待静态碰撞撤下后激活。

**爆破与撞击**　在背包选择「建造」，单击「爆破」。服务器重新检查视线、距离、真实命中与版本。默认半径 110 厘米，与爆破球相交的实心墙格分别扣除 100 点基础伤害减去材质的抗爆值。重复命中同一位置时，基础木墙一击、石墙三击、铆接钢板墙六击穿透。受损格变暗，仍保留碰撞和质量。「补墙」可修复刷子范围内的伤痕。击穿后按剩余实心格重算质量和支撑，柱、梁和屋顶仍按整件移除，地基保留。球可以覆盖多面墙，全部成功后才增加一次建筑版本，没有命中可破坏材料时版本不变。详见[墙体参数和配置方法](GameData/README.md#building)。

脱落组受径向推力和星球重力作用。服务器收到残件或落石的物理碰撞后，将同一目标的多次接触合并，保留最大单次法向冲量。达到阈值才进入队列，在下一次物理模拟前统一断开受击构件的下方支撑，地基受击则撤销接地点。每次仅处理配置数量的目标，剩余目标按先后顺序保留。期间已拆除、掉落或换过碰撞盒的旧目标不会错误伤及新件。

**绞盘与残件牵引**　打开背包，按 T 选择绞盘，先点脚边的地基，再点另一侧墙体或残件。黄色虚线显示第二个挂点的预览。看到青色绳索后按 R 收绳，可以拉断墙脚接头并拖走墙体，让同伴在原处建新墙。再按 R 会锁住当前绳长，绳子仍会拉住远离的残件。要完全放开请按 X。切换工具会保留绞盘，回到 T 可以继续操作。

每人一根绳。两点必须命中不同的构件，不能同属一个残件组。选点时角色到目标不超过 12 米，连接时两点相距不超过 18 米。服务端重做射线，从[命中构件的局部坐标和实心墙格](Source/GalaxyHavenGameplay/Private/Building/GHWinch.cpp)定位挂点。墙体分片后跟随原格的归属，两个挂点合为同一刚体、挂点被切除、组被清理或操作者离开都会解除。原址补格或建新墙不会接回旧绳。

[服务端物理步](Source/GalaxyHavenGameplay/Private/Building/GHWinchPhysics.cpp)在绳长超过限长时向两端施加拉力，按挂点的分离速度计算阻尼。收绳最短到 30 厘米。固定端按拉力乘 0.4 秒折算接头载荷，与撞击共用断边阈值、每步预算和支撑重算。超出预算的拉力下一步重新计算。断边时不附加撞击冲量。绳索及预览无碰撞。绑定和收放只更新角色的绞盘序号，实际断边才改变建筑版本。

在 [DefaultGame.ini](Config/DefaultGame.ini) 的 `[/Script/GalaxyHavenGameplay.GHGalaxyGameState]` 段调整服务端配置。预览半径随星图下发。

| 参数 | 默认值 | 含义 |
| --- | ---: | --- |
| `BlastRadiusCm` | 110 | 爆破半径，厘米 |
| `BlastSpeed` | 40 | 新脱落组沿爆心到质心方向的速度增量，厘米/秒 |
| `ImpactSpeed`、`RockImpactSpeed` | 900、350 | 建筑残件、落石撞击普通构件的速度阈值，乘以受击件质量得到冲量阈值，千克·厘米/秒 |
| `FoundationImpactSpeed` | 650 | 地基单独使用的速度阈值，乘以地基质量得到撤销接地的冲量阈值 |
| `MaxImpulseSpeed` | 900 | 单次结算给新组增加的速度上限，厘米/秒 |
| `ImpactTargetsPerStep` | 8 | 每次物理更新前最多处理的不同目标数，最少 1 个 |
| `WinchSpeed` | 220 | 收绳速度，厘米/秒 |
| `WinchMaxForce` | 1600000 | 拉力上限，千克·厘米/秒²。轻片还受相对加速度上限约束 |

**当前范围**　手动铺设和切补限同一层的同一条墙边。爆破可以同时影响多个构件，不编辑地形、角色和动态残件。补洞不会召回掉落的墙片。

#### 自由建造、柱脚与连廊联机回归

在本地相邻的 GameTools 工作树构建，所需新增接口为 Building 的 socket 以及 Destruction 的 damage 和 stability。当前锁定的 GameTools 已提供这些接口，可按下文的锁定构建步骤联调。详见 [H0/H1 记录](../GameTools/PLAN-building-siege.md#game)。

先按首页设置 UE_ROOT 和编译目标。然后在游戏仓库运行以下命令。脚本按例重启种子 2026 的空服，记录放在 Saved/Logs，使用真实离屏图形客户端。

```powershell
python Tests/verify_journey.py BuildingServer PlacementInput
python Tests/verify_journey.py BuildingServer BatchPlacement ThreeStorey
python Tests/verify_journey.py SiteRebuild SnapPlacement ThreeStorey PlacementReplay --lag-ms 60
python Tests/verify_journey.py WallReplace BlockSiege DebugPlacement FieldPack
python Tests/verify_journey.py Wall Blast BlockBridge BlockRepair
python Tests/verify_journey.py Joint JointBridge Platform Building Collapse Footing LateJoin
python Tests/verify_journey.py Joint JointBridge --lag-ms 60
python Tests/verify_journey.py Wall Blast WinchAnchor
python Tests/verify_journey.py ContinuousPlacement DragWall
python Tests/verify_journey.py SnapPlacement FreePlacement MultiLevel PlacementReplay
python Tests/verify_journey.py SnapPlacement FreePlacement MultiLevel PlacementReplay --lag-ms 60
python Tests/verify_journey.py PlacementReplay --build-traffic
python Tests/verify_journey.py Impact Tow HomeReopen BlockBridge BlockRepair
```

- BuildingServer 在无界面专用服上检查家园场景、静载、柱脚、分页、积木、墙片、爆破、撞击和绞盘。PlacementInput 单独用一端检查快捷键、标记、切换和断后拒绝。
- [自由建造](Source/GalaxyHavenClient/Private/Tests/FreeBuildNetworkTest.cpp) 四个双端场景分别验证抢位与柱脚方向、对齐与阻挡、折返梯通行及跨层断边、晚加入与漏包恢复。SnapPlacement 单独覆盖服务端参数下发。脚本逐版本核对原 CRC 和独立姿态摘要，晚加入端从首份完整快照开始。BuildingServer 会输出共享规则的取样计时。
- 追加 `--build-traffic` 时，脚本从专服日志逐页对应 `ClientPage`，分别汇总两端增量和快照的 RPC 字节，排除版本 0 的空快照。统计含 RPC 头和参数，未计底层封包与重传。该开关会增加日志量，默认关闭。
- [Joint](Source/GalaxyHavenClient/Private/Tests/JointNetworkTest.cpp) 让两端在同一版本争抢 A，比较胜负和重发回执。甲跳过版本 4 的断边增量，通过分页快照恢复并忽略重发。乙直接应用增量。版本 6 时地基 1 留下，柱 2 独立转组。
- [JointBridge](Source/GalaxyHavenClient/Private/Tests/JointBridgeNetworkTest.cpp) 由两端轮流建造和敲击。版本 8 仅失去柱 2。钻机清场后再命中四次，柱 3 和梁 4 成组脱落。第二次清场后原址重建三件，旧命中不能伤到新柱 5、6。两轮清场均须检查旧 Clear 被拒和每刀的版本增量。
- 双端用例自动核对三端初始地表和各版本的构件数、CRC。延迟复验会确认专用服和两个客户端都启用了 60 毫秒发包延迟。晚加入端对照版本 5、7、8。旧建造、爆破和墙片用例还会核对接入战损前的最终 CRC。

**单次结构损失**　同步与重建测试使用 [专服自动化夹具](Source/GalaxyHavenServer/Private/Tests/GHStructureLossTest.cpp)。请用 `python Tests/verify_journey.py` 启动 `Collapse`、`LateJoin`、`SiteRebuild`、`MultiLevel`、`PlacementReplay`、`Tow` 和蓝图回归。脚本为同机进程创建独立目录。客户端选中目标后写入就绪标记，专服只执行启动时已指定的版本、构件和残件组，客户端等待真实同步结果。手动调试时三端加相同的 `-GHLossSession=<本轮空目录绝对路径>`，专服另加 `-ExecCmds="Automation RunTests GalaxyHaven.Server.StructureLoss"` 和脚本 `STRUCTURE_LOSSES` 中对应的 `-GHLosses=<步骤>`。玩家拆除用 `GridSupport`、`BlockRepair`、`JointBridge` 和 `Mill` 验证。

#### 建造验收

每轮使用种子 2026 和新空服。联调用例分开运行，避免共用建筑状态。

- 一服双端使用种子 2026，在新空服上两端同时运行 [`GalaxyHaven.Network.Platform`](Source/GalaxyHavenClient/Private/Tests/PlatformNetworkTest.cpp)。验证瞄准邻格空地和地基边缘可拼出 8×8 米平台，未知预设被拒绝，门洞 77 格与逐格碰撞一致。两端应记录 `NetworkPlatform OK`，版本 6。
- 在一个服务端和两个独立图形客户端上联调，两端同时运行 `Automation RunTests GalaxyHaven.Network.Building`。检查双方同角抢占、重复请求、过期预览、角色占位、悬空和单柱过载。两端都应记录 `NetworkBuilding both players standing OK`，最终为同一块地基、两柱、一墙、一梁、一顶，版本为 6。服务端日志用 `GalaxyHaven building decision` 核对操作号、构件 ID 与重发标记。
- 两端分别运行 [`GalaxyHaven.Network.Collapse` 和 `GalaxyHaven.Network.Footing`](Source/GalaxyHavenClient/Private/Tests/CollapseNetworkTest.cpp)，每轮只运行其中一个。前者核对柱子损失、屋顶掉落、清理和原址重建，并对最后一笔建造做重复及过期请求检查，最终两端记录 `NetworkCollapse rebuilt OK`，版本 8。后者用真实挖掘请求移除一侧支点，两端记录 `NetworkFooting OK`，版本 5，单个刚体有三个成员，邻接地基保持静态。服务端可查 `GalaxyHaven footing`、`support rev`、`debris active` 和 `dismantle`。
- 两端同时运行 [`GalaxyHaven.Network.Wall`](Source/GalaxyHavenClient/Private/Tests/WallNetworkTest.cpp)。检查错误目标、过期版本和非法射线均未改变原墙。甲切出 53 格门洞，乙占位时补墙被拒绝，穿过去后再补成功，回走受阻。甲横切 85 格后，墙脚和动态上段各有 68 格。两端都应记录 `NetworkWall OK`，版本 5，残件组 3。三端加 `-GHTraceBuildSync` 可逐版本核对 CRC。
- 另开一服一端，在图形客户端运行 `Automation RunTests GalaxyHaven.Network.PlacementInput`，检查打开背包并切换到「建造」分类、背包内数字键选中快捷栏但不关包或施工、鼠标选件和换件、从空手直接按数字键预览地基、切换构件、旋转、预览、点击建造与拆除，以及 G 进入积木栏、C 切换材料、R 轮换工具和鼠标返回构件栏。另用空服运行 `GalaxyHaven.Network.ContinuousPlacement`，检查按下锁定、原处长按零连发、松开提交一笔和重新点选第二个落点。再用空服运行 `GalaxyHaven.Network.DragWall`，快速拖动开洞并补回，再点建、连铺、框填和框擦，检查 `NetworkWallDrag OK` 和版本 8。随后从背包选择爆破，核对球心、半径和无碰撞预览，再单击引爆并检查 `NetworkBlastInput OK` 和版本 9。
- 在无玩家的独立编辑器服务端使用 `-server -nullrhi -ExecCmds="Automation RunTests GalaxyHaven.Server.HomeScene+GalaxyHaven.GameTools.Building+GalaxyHaven.GameTools.Collapse+GalaxyHaven.GameTools.Wall+GalaxyHaven.GameTools.Grid"`。`Wall`、`WallStroke`、`WallSupport` 检查扫掠、接头、质量与分片。`GridSupport` 对照跨块拖建、逐格点建和加固后的脱落结果。`GridReplica` 检查变化块、清空、转组及损坏包回滚。`HomeScene` 验证从地基起笔和框填 15 格中仅一格被挡时整笔拒绝。`BuildingPages`、`BuildingReplica` 检查 2,049 条记录跨页、版本缺口、旧包与无效引用。`GalaxyHaven.Chart.Structure` 覆盖静载。

#### 爆破与撞击验收

每轮启用种子 2026 的新空服，三端加 `-GHTraceBuildSync`，两个客户端同时执行对应的 `Automation RunTests` 命令，等双方测试完成再关服。下述格数使用默认爆破配置。

构建 Editor 后用 `python Scripts/check_impact.py` 依次启动强撞、弱撞和无有效接触三轮一服双端。可用 `--port 7788` 指定端口，或用 `--case WeakHit` 单跑一轮。脚本核对服务端接触、两端收到的目标与峰值、入队结果和逐版本 CRC。反例 `MissHit` 额外把释放速度和速度上限改为 7500，只有两端均以 `MissingAuthorityContact` 拒绝通过、服务端没有合格的 3→2 接触且三端状态一致，脚本才判定反例有效。离线判据测试运行 `python Tests/check_impact_runner.py`。

1. [`GalaxyHaven.Network.Blast`](Source/GalaxyHavenClient/Private/Tests/BlastNetworkTest.cpp) 先在墙上开一格孔，两次爆破分别覆盖同一墙的多个碰撞盒。核对剩余 220、126、85 格，版本为 3、4、5。伪造爆心、同号重发和旧版本新请求均无额外提交。两端检查每个格子的碰撞和模型面积。
2. [`GalaxyHaven.Network.Impact`](Source/GalaxyHavenClient/Private/Tests/ImpactNetworkTest.cpp) 在两条相邻的地基边上搭建挑出的墙和短墙。爆破后 95 格残件组 3 砸向 8 格短墙 2。服务端记录 `impact source=3 target=2` 和 `queued=1`，下一次物理更新前断开短墙与地基 1 的接头。两端应记录 `NetworkImpact OK`、版本 6、两个活动组，三端逐版本 CRC 相同。
3. `GalaxyHaven.Network.WeakHit` 使用同一场景，仅给新服务端追加 `-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:ImpactSpeed=100000`。确认日志包含同一对构件的真实接触，冲量低于阈值且 `queued=0`。两端都停在版本 5，短墙仍固定，只有一个活动组。
4. 无界面服务端执行 `Automation RunTests GalaxyHaven.GameTools.Blast+GalaxyHaven.GameTools.Impact`，检查墙角跨墙、失效回滚、冲量阈值、队列按目标去重、超限跨步处理和过期碰撞丢弃。

#### 绞盘验收

三个联机用例各开一服双端，种子 2026，三端加 `-GHTraceBuildSync`。两个图形客户端同时运行同名的 `Automation RunTests`。按玩家 ID 区分角色，较小者为甲。核对服务端和两个客户端的建筑版本与 CRC。

1. [`GalaxyHaven.Network.Tow`](Source/GalaxyHavenClient/Private/Tests/WinchTowNetworkTest.cpp) 由甲建地基和墙，乙收绳。服务端只记录一次 `winch overload id=2`，版本 3 生成组 2。乙拖走墙后甲在版本 4 重建墙 3。乙暂停、解除、重挂动态组并收绳，甲确认选中后由专服夹具清理旧组。两端应输出 `NetworkTow OK`，版本 5，绞盘序号 10。另开新空服，两个客户端都加 `-GHTowSwap` 可互换分工，检查另一侧的选点和视线。
2. [`GalaxyHaven.Network.WinchAnchor`](Source/GalaxyHavenClient/Private/Tests/WinchAnchorNetworkTest.cpp) 检查伪造位置、重复绑定、分片迁移、擦除、补回、重新绑定及过期解除。两端应输出 `NetworkWinchAnchor OK`，版本 5，绞盘序号 7。
3. `GalaxyHaven.Network.WinchLogout` 等甲端打印 `NetworkWinchLogout observed`、乙端打印 `NetworkWinchLogout bound` 且乙端测试成功后，直接关闭乙客户端。核对服务端 `winch release` 和甲端 `NetworkWinchLogout OK`，版本保持 2，场景中不再显示绳和挂点。

无界面服务端执行 `Automation RunTests GalaxyHaven.GameTools.Winch` 检查局部坐标、墙格归属和拉力边界。一服一端的 `Network.DragWall` 还会在爆破后按 T 绑定，检查切换工具后绳仍可见，按 X 解除后输出 `NetworkWinchInput OK`。客户端加 `-HomeScreenshots` 可查看 `Saved/Screenshots/WindowsEditor/NetworkWinchBound.png`。

#### 跨块建造与晚加入穿门

先用一个空服和两个独立图形客户端同时执行 [`Automation RunTests GalaxyHaven.Network.GridSupport`](Source/GalaxyHavenClient/Private/Tests/GridSupportNetworkTest.cpp)。甲建地基，乙从边缘立起第一列。两人先拖出倒 L 形墙，再从墙脚逐格重建。检查边中柱顶部只挡住连铺的中间一格时整笔被拒，旧拆除请求被拒后用钻机分次移除柱子，再重试连铺。加右支撑再切左柱，两片均保留。补回左柱、移除右支撑后切同一格，上段应整体掉落。

另开一服双端检查晚加入者能否穿门。

1. 使用新空服、种子 2026，服务端加 `-GHBuildPageSize=1`，三端加 `-GHTraceBuildSync`。先只连接甲，在甲端执行 `Automation RunTests GalaxyHaven.Network.GridBuild`。
2. 甲在原墙上连铺 13 格、框填 33 格、擦除 22 格，切出 53 格门洞。等甲输出 `NetworkGridBuild ready` 后再启动乙，执行相同测试。
3. 乙应从版本 6 的两页快照恢复 192 格，在洞内框填被拒，穿过后补回成功，回走受阻。两端都输出 `NetworkGridBuild OK` 后退出。检查版本 7 为 245 格，版本 6 和 7 各自的三端 CRC 一致。

#### 晚加入验收

使用编辑器专用服务端和两个独立图形客户端。每轮使用种子 2026 和新空服。优先执行 `python Tests/verify_journey.py LateJoin`。手动复测按上文配置单次结构损失，专服使用 `-GHLosses=4-3-0+5-4-4`，再按顺序运行 [`GalaxyHaven.Network.LateJoin`](Source/GalaxyHavenClient/Private/Tests/LateJoinNetworkTest.cpp)。

1. 启动服务端和客户端甲，甲执行 `Automation RunTests GalaxyHaven.Network.LateJoin`。如需检查分页，在服务端启动参数中加入 `-GHBuildPageSize=2`。三端均可加 `-GHTraceBuildSync` 输出建筑状态摘要。
2. 等甲日志出现 `NetworkLateJoin ready` 后再连接客户端乙，并在乙执行同一测试。此时应已拆掉柱 3。乙从版本 5 加入，静态地基 1、柱 2 和接头 2→1 保留，屋顶 4 成为动态组 4。
3. 乙确认选中残件后，专服夹具清场。测试在乙端故意跳过版本 6 的应用，甲补柱使版本升至 7。乙应记录一次 `building resync`，收到版本 7 的完整快照并忽略重放的旧版本 6，原组件身份不变。故障注入仅用于开发自动化。
4. 乙补顶时再跳过最后一笔版本 8，之后无人施工。乙应主动恢复版本 8 并忽略重放。两端均应记录 `NetworkLateJoin OK`，静态 ID 为 1、2、5、6，四条接头，无活动残件。甲恢复 0 次，乙恢复 2 次。对照三端 `GalaxyHaven building state` 中版本 5、7、8 的 CRC，按版本分别一致。

另外两轮各用独立空服，三端启用 `-GHTraceBuildSync`。

- 先让甲正常落地，乙加 `-GHRejectBuildSnapshots` 执行同一 LateJoin 用例。乙拒绝两次初始快照，日志应出现 `NetworkLateJoin reject OK`，保持版本 -1，无角色且有重连提示。服务端会输出一条预期错误 `building snapshot rejected rev=0`，甲不受影响。
- 服务端加 `-GHKeepReopenedHome -GHBuildPageSize=2 -ExecCmds="Automation RunTests GalaxyHaven.Server.HomeScene"`，等 `ServerReopen ready` 和测试成功后再连接两端，均执行 `Automation RunTests GalaxyHaven.Network.HomeReopen`。两端核对已挖地形、建筑版本 11、同一组地基和五格墙的碰撞与模型、两人落地。此开关仅用于保留自动化测试现场，常规家园测试会恢复原状态。

### 公共营地与个人工单

首次在共享星球落地后按 **J**。专用服在首位连接者身旁的天然地表设置公共营地，同一世界的其他玩家连接同一处。营地操作需在 7.5 米内且无遮挡，随身装配与换装可离开营地。个人进度仅在当前会话生效。

1. **采集与制作**　采金属得到 3 份，采木得到 1 份。点位耗尽后约 5 秒恢复，只有采集成功者入包。未建厂时可试用营地的锯木设施，开工扣 2 木，约 3 秒后领 1 木板。满包时产物保留，整理后再领。用 1 木板和 1 金属制作勘探背包。基础背包有 33 格，穿上后可用 35 格，卸下时需腾出足够空间放回旧物品。
2. **自建锯木厂**　通过原有建造操作放置一块空地基。站在 6 米内能看见台面的位置，花 4 木材建厂，每人限一座，每块地基限一座。后续开工和领取在该机器旁进行。有未完成或未领取的工单时无法主动拆地基。地基意外失去支撑后，在营地领回原料或已完成的成品。
3. **狩猎与交单**　先接单，再召唤训练兽，关闭营地面板并按 **X** 收起工具。环视模式下，按 **W** 靠近、对准后轻点**左键**普攻。15 米是训练兽的警戒和近战准入范围。独立普攻造成 20 点伤害，连击和蓄力见下表。训练兽有 120 点生命，击败约 8 秒后刷新。接取同一营地委托的玩家组成公开狩猎队。实际命中并在击败时仍在场的参与者各自获得进度和个人战利品。战利品每次为 1 至 3 份金属，背包满时保留原结果。交单获得 100 星币，每人一次。旁观者不会获得奖励。
4. **交易与技能**　卖 2 金属得 20 星币，卖 2 木得 4 星币。买 1 砖需 10 星币，买 1 金属需 15 星币。花 10 星币学习疾步，站立在地面时按 **L**，每次消耗 25 体力、冷却 2 秒。专用服通过 GAS 判定和施加消耗，角色移动组件处理位移与碰撞。

[服务端裁决](Source/GalaxyHavenServer/Private/Journey/GHJourneyService.cpp)按玩家缓存最近 32 次操作结果，重放原请求不会再次扣料。采集点、设施与训练兽状态公开，钱包、工单和个人奖励只发给本人。重复请求、对同一工单再次领取、超出回执窗口分别检查。当前不含跨进程存档、旅途切服、购星、玩家市场或离线生产。

#### CSV 配置与 DataTable 导入

物品、武器、商店、配方、设施、墙体、技能、任务和掉落的正式定义统一放在 [GameData](GameData/)。用 Excel、WPS 或文本编辑器修改 UTF-8 CSV。首列 `Name` 为本表唯一行名，业务引用使用 `Id` 或表中指定的键。保留表头，数值列填十进制数，无引用的字段按示例填 `-`。表内调参键只允许对应字段已注册的 F10 参数。

最后一列 `Comment` 用于填写中文备注。保留此列表头，内容可以留空，手写 CSV 时空备注仍需保留行末逗号。备注含英文逗号时用英文双引号包住整段。备注会保存在 DataTable 资产中，修改后同样需要导入。备注不参与玩法计算、目录版本或网络同步。

| 目录 | 主表 | 关联方式 |
|---|---|---|
| [Items](GameData/Items/) | Items、Weapons、WeaponVisuals、RangedWeapons | 远程武器用 `ItemId` 对应物品编号。 物品的 `Attack` 和 `Visual` 对应攻击和外观的 `Key` |
| [Economy](GameData/Economy/) | Shops、Recipes | RecipeInputs 的 `OwnerId` 指向配方。`Station` 可填写个人设施编号 |
| [Building](GameData/Building/) | Facilities、Walls、WallMaterials | FacilityCosts、WallCosts 的 `OwnerId` 分别指向设施、墙体。Walls 用 `Surface` 关联物理参数 |
| [Combat](GameData/Combat/) | Skills、Effects | `CostId` 和 `CooldownId` 各自指向对应类型的效果 |
| [World](GameData/World/) | Quests、Monsters、LootTables | `MonsterId` 指向怪物，怪物和 LootEntries 通过 `TableId` 关联掉落表 |
| [Tuning](GameData/Tuning/) | Business | 用 `Key` 关联业务表里的 F10 键，`Value` 保存唯一的业务默认值 |

首次开发或修改 C++ 行结构后，先构建 GalaxyHavenEditor。日常改表从项目根目录执行以下命令。

```powershell
python Scripts/workspace.py data
python Scripts/workspace.py data --check
```

两条命令都会先检查调参键、业务引用和索引，静态检查失败会停止导入。导入器用 UE 原生 CSV 导入接口生成候选表，整批校验通过后仅写入有变化的资产。`--check` 只读核对 CSV 与已有资产，缺表、列名错误、重复行名、无效引用或资产过期都会导致命令失败。详见 `Saved/Logs/GHImportData.log`。将 CSV 与 [生成的 DataTable](Content/GalaxyHaven/DataTables/) 一同提交，避免手工编辑生成资产。新增同类条目无需编译 C++，导入后重启专服并让客户端重新连接。修改物品、攻击、外观或墙材物理参数表时，请让三端使用更新后的资产并重启。开局时墙材参数版本不一致会阻止进入家园。已打包游戏需要重新烘焙发布。

### 业务默认值与手感调参

| 想改的内容 | 默认值放在哪里 | 按 F10 的效果 |
|---|---|---|
| 单条业务记录的固定数值 | 对应业务 CSV 的数字列 | 该单元格固定，其他键的调参不影响它 |
| 可调的业务数值 | 业务列引用稳定键，数值只写在 [Tuning/Business.csv](GameData/Tuning/Business.csv) | 由服务端确认，重置回该键的表值，退出后恢复 |
| 移动、镜头、输入、动作窗口和建造手感 | [参数声明](Source/GalaxyHavenGameplay/Public/Debug/GHParams.inl) 和从中初始化的 UE 设置结构 | 依作用域即时应用或下次动作生效。首端可显式保存允许持久化的项目设置 |
| 世界启动选项、引擎和网络设置 | 引擎 INI 或启动参数 | 只开放明确登记的调试项，网络模拟等不持久化 |

例如要永久调整训练兽生命，保留 `Monsters.csv` 的 `Training.MaxHealth`，只改 `Business.csv` 对应行的 `Value`，再执行上面的导入命令并重启。要让单个新怪独立使用 180 点生命，在它的 `Health` 列填 `180`。同一字段引用相同键的多行会一起变化。调参后，已经生成的怪物、进行中的动作、已接受的任务和已开工的订单沿用各自锁定的数值。

既有工程升级时，请检查 [DefaultTuning.ini](Config/DefaultTuning.ini)。旧业务键会记录提示并跳过，同一文件中的合法设置仍会读取。要保留旧的业务数值，请人工确认后将它们迁入 Business 表，避免旧版调参文件静默改变平衡。[DefaultGame.ini](Config/DefaultGame.ini) 中仅在确有需要时填写不同于注册默认值的场景启动配置。

普通联机也同步专服的玩法参数。客户端在进入家园前核对参数编号、名称和作用域，按服务端基线预测移动和费用。调参入口仍需单独授权，本机视野、输入和玩家偏好各自保留。运行 `python3.14 Tests/verify_journey.py --quick SharedRules` 可用三份不同的临时设置核对普通联机两端的移动速度、箱子费用和视野。

#### 扩展配置与验证

1. 新增物品、怪物时，可在可调列填独立数值或该列允许的业务键。`Comment` 可为空，备注中的键不算业务引用。
2. 新增 F10 业务键时，在 `GH*Params.inl` 声明稳定键、范围、单位、作用域和生效时机，把默认值位置写为 `GH_CSV`。在 `Business.csv` 填同名键和唯一数值，让业务表实际引用它。同步接入 UE 的字段校验和玩法逻辑。若增加可调列，还要更新行结构与 [BUSINESS_FIELDS](Tests/check_debug_catalog.py)。新增列不会自动获得联机写入权限。
3. 非业务参数只在注册项填写初值。无世界的构造函数通过 [GH::Defaults](Source/GalaxyHavenGameplay/Public/Settings/GHRuleDefaults.h) 取初值，游戏中的逻辑通过 `GH::Debug::Read(World, Id)` 或世界的参数快照取生效值。业务键需要运行时从表里读取。
4. 新增注册项、调整标签或改变引用点后，运行 `python Tests/check_debug_catalog.py --write` 并检查索引差异。日常检查运行 `python Tests/check_debug_catalog.py` 和 `python Tests/test_debug_catalog.py`。索引核对业务键、实际引用列、数值格式和范围，UE 导入器继续核对各列的允许键及跨字段约束。修改代码后先编译 Editor，修改表值后按上文导入，再运行 `python Scripts/workspace.py data --check`。
5. 运行 `python Tests/verify_journey.py --quick DebugServer DebugSave Terrain` 可验证默认值、F10 保存与重置、关闭调试重启和地形联机操作。保存测试读写隔离的项目配置。

**地形工具**　F10 中挖掘、填充、隧道的基准半径对应各工具的默认档。实际半径等于基准半径加上相对默认档的档数乘以步长，限制在 10～600 cm。比如隧道基准 200 cm，步长改成 60 cm 后，默认档仍为 200 cm，按住 Shift 向上滚一档为 260 cm。重置参数保留玩家当前档位。

**建筑输入**　回执超时与拖动阈值的初值来自 [GHBuildParams.inl](Source/GalaxyHavenGameplay/Public/Debug/GHBuildParams.inl)。鼠标移动超过阈值后才计算拖动选区，返回起点仍按单件确认。

下文变体使用 [Tests/GameData](Tests/GameData/) 下的独立样例。手工试用时把各文件的数据行追加到正式同名表，保留一份表头，再导入。运行自动化前恢复默认数据并重新导入，避免重复编号。

#### 增加营地商品和配方

以[批量锯木样例](Tests/GameData/JourneyCatalog/)为例，在 [Shops.csv](GameData/Economy/Shops.csv) 加入商品 1091，在 [Recipes.csv](GameData/Economy/Recipes.csv) 加入配方 2091，再在 [RecipeInputs.csv](GameData/Economy/RecipeInputs.csv) 加入 `OwnerId=2091` 的 3 木材投入。按 **J** 打开营地查看新按钮。

- 商品、配方和设施共用唯一正整数 ID，`SortOrder` 决定显示顺序，同序按 ID 排列。`Enabled` 使用 `On` 或 `Off`。保留原六个 ID 和锯木厂 8001 的用途。
- `Buy` 与 `Sell` 在 `Camp` 交易。例中出售 2 金属得到 20 星币，再买 1 木板剩 13 星币。
- `Work` 配置产物、产量和毫秒时长。`Mill` 允许在公共营地或个人设施加工，填写设施编号可限定工位。例中扣 3 木材，2 秒后领 2 木板。`Craft` 在 `Portable` 即时制作勘探背包，时长填 `-`。
- 数值可按现有配置使用对应的 F10 参数键。专服把当前数值和报价版本一起下发，未开启调试的客户端也使用专服报价。开工时保存实际投入、产出与时长，后续调参只影响新单。

使用仓库默认配置运行 `python Tests/verify_journey.py --quick Server Catalog CatalogReject CatalogLateJoin JourneyIsolation`。专服用 `-GHJourneyCatalogTest` 追加示例。当前正式营地目录包含 11 项商品、12 项配方和 6 种生产设施。可在[配置手册](GameData/README.md#building)中按设施编号查找建造费用和专用工单。

#### 增加墙体用料和生产设施

[砖石墙样例](Tests/GameData/WallVariant/)在 Walls 定义加固方式，在 WallCosts 以两行列出用料。保留默认 9001 的石材调参键。[砖坊样例](Tests/GameData/FacilityVariant/)在以下四张表追加数据，使用同一设施和配方编号贯穿各表。

| 文件 | 追加的数据行 |
|---|---|
| [Facilities.csv](GameData/Building/Facilities.csv) | `Brickworks,8091,20,On,Foundation,砖坊,Mill,在地基上建造砖坊` |
| [FacilityCosts.csv](GameData/Building/FacilityCosts.csv) | `Brickworks_Wood,8091,Wood,2,建造砖坊消耗两份木材` |
| [Recipes.csv](GameData/Economy/Recipes.csv) | `FireBrick,2097,20,On,Work,8091,烧制砖块,Brick,2,2000,仅在砖坊接单` |
| [RecipeInputs.csv](GameData/Economy/RecipeInputs.csv) | `FireBrick_Wood,2097,Wood,1,每单消耗一份木材` 和 `FireBrick_Metal,2097,Metal,1,每单消耗一份金属` 各一行 |

- **改建墙体**　在背包的「建造」分类选「墙壁」和「改石墙」，点「换料」切换 11 种方案。预览显示质量、承载、每格耐久、抗爆减伤和费用。服务端核对编号、版本和库存，同一面墙只扣成功者的料。蓝图保留墙体方案和材质，按本次新增墙体逐项汇总[实际用料](GameData/README.md#building)。报价过期后请重新预览。
- **建厂生产**　在空地基附近按 **J**，花 2 木材建砖坊。`Facility` 复用锯木厂的地基、工作范围和单机位，每次立即放置一座。工单 2097 只能在砖坊开工，扣 1 木材和 1 金属，2 秒后领 2 砖块。建造与工单可用[已有材料](Source/GalaxyHavenGameplay/Public/Inventory/GHMaterials.h)，每种投入只列一次，每单支持一种产物。
- **取件和退款**　开工前按扣料后的库存检查成品容量。加工中失去地基，在营地退还全部投入。完工后失去地基，在营地领取成品。取件时按实际库存再检查容量，放不下则整单保留。晚加入者只看到公开的设施和保护状态，工单明细只发给本人。

使用默认配置运行 `python Tests/verify_journey.py --quick FacilityServer WallReplace WallVariant FacilityVariant Mill BlueprintMill CatalogLateJoin`。`BlueprintMill` 同时运行开工中和已完工两条拆厂、补建路径。

#### 增加狩猎委托、怪物和掉落表

按[巡猎测试配置](Tests/GameData/QuestVariant/)分别向 Quests、Monsters、LootTables、LootEntries 加入对应行。按 **J** 接取「巡猎」，召唤巡猎兽。两名玩家若各命中两次普通攻击并在击败时仍有贡献资格，就能各领 2 份砖块并交单获得 137 星币。

- `Quests` 在行名后填写编号、开关、目标类型、名称、怪物编号、击败次数和星币奖励。当前支持 `Defeat`。同一玩家一次跟踪一份委托，交单后可接下一份，同一编号本局只领奖一次。已接单的怪物编号、目标次数和报酬沿用接单时的值。
- `Monsters` 在行名后填写编号、行为、名称、生命上限、反击力、复活毫秒数和掉落表编号。委托目标使用 `Training` 行为。营地同时只保留一只训练兽。接到不同目标的委托后，可在原目标未受伤、无人参战且没有在途箭矢时重新召唤。切换会更新遭遇编号，旧攻击不能命中新目标。野外游荡怪物使用 `Wild` 行为，与训练兽共用怪物表和掉落表。
- `LootTables` 定义编号。`LootEntries` 每行指定表编号、顺序、材料、数量和整数权重。每张表至少一项权重大于零，按 `SortOrder` 分配票号。例如三行分别配置 1、2、3 份金属，权重设为 6、3、1 时对应概率为 60%、30%、10%。专服抽样后只向本人同步待领结果。满包时队列保留原材料、数量和表版本。
- 保留默认委托 5001 和训练兽 6001，可用 `Off` 停用委托。三类编号必须为互不重复的正整数。启用的委托和怪物各不超过 128 条，掉落表最多 256 张，每张最多 64 项。加载时允许先写引用，再写定义。错误配置会在日志标出失败位置，整批校验成功后才发布。
- 默认定义使用原 F10 参数键，也可填常量。调参后，目标和奖励在下次接单时生效，生命在下次出生时生效，反击力在预警时确定，复活时间在倒地时确定，掉落权重在下次击败时生效。

保留仓库默认配置，运行 `python Tests/verify_journey.py --quick QuestServer QuestVariant FightAndLoot QuestTradeSkill`。前两项仅给专服加 `-GHQuestVariantTest` 并追加[巡猎测试配置](Tests/GameData/QuestVariant/)，请避免与手动添加的示例重复。弓箭贡献与领奖可单独运行 `python Tests/verify_journey.py --quick ArcheryParty --max-fps 60`。

#### 增加同类技能和效果

在 [Effects.csv](GameData/Combat/Effects.csv) 中加入 `Effect_4091,4091,StaminaCost,15,轻步消耗十五点体力` 和 `Effect_4092,4092,Cooldown,3000,轻步冷却三秒` 两行。在 [Skills.csv](GameData/Combat/Skills.csv) 加入以下技能。按 **J** 在营地学习轻步，站在地面时可从面板施放。**L** 仍绑定默认疾步（3001）。

```csv
Skill_3091,3091,On,Dash,轻步,7,4091,4092,200,1200,低消耗短距离位移
```

- 轻步的学习费用为 7 星币。学习费用与备注之间的四项依次为体力消耗效果 ID、冷却效果 ID、动作时长（毫秒）和速度（厘米/秒）。本例每次消耗 15 体力，冷却 3 秒，以 1200 厘米/秒移动 200 毫秒。技能可共用效果定义，学习和冷却按技能 ID 分开计算。
- 保留 3001 这一行，可用 `Off` 停用。技能和效果的正整数 ID 不能重复。技能 ID 最大为 16777216，保证 GAS 冷却效果使用的浮点等级能精确表示编号。最多启用 128 项技能，效果最多 256 行。当前只支持 `Dash` 行为、`StaminaCost` 和 `Cooldown` 两种效果。专服拒绝错误类型、引用或越界数值，日志会标明错误行和字段。
- 默认配置引用 F10 中的 `Journey.LearnPrice`、`Dash.Cost`、`Dash.CooldownMs`、`Dash.DurationMs` 和 `Dash.SpeedCmS`。每项也可直接填写常量。专服下发数值和版本，调参只影响后续操作，已提交的消耗和冷却在动作打断后保留。

使用仓库默认配置运行 `python Tests/verify_journey.py --quick SkillServer SkillVariant QuestTradeSkill MeleeCancel`。前两项仅给专服开启 `-GHSkillVariantTest`，从 [测试配置](Tests/GameData/SkillVariant/) 加载轻步和体力不足时无法施放的过载步。运行前请移除手动追加的同编号示例。

### 动作与训练兽

动作规则参考 gamekit 的 Action 模块，由 GameTools 的 `GameTools::Action` 提供纯 C++20 接口。GalaxyHaven 中 P0 统一动作准入与打断，P1 管理时间窗口、输入缓存、客户端预测与服务端校正，P2 接入连击、蓄力、骑乘和训练兽 AI。技能消耗与冷却继续由 GAS 管理。

[角色动作组件](Source/GalaxyHavenGameplay/Private/Action/GHActions.cpp)管理状态复制与每帧调度。[客户端预测](Source/GalaxyHavenGameplay/Private/Action/GHActionPrediction.cpp)与[服务端执行](Source/GalaxyHavenGameplay/Private/Action/GHActionAuthority.cpp)共用[动作规则](Source/GalaxyHavenGameplay/Private/Action/GHActionRules.cpp)，调用 GameTools 的动作组、标签、优先级和取消窗口。全身动作会限制工具、交互和换装。攻击、蓄力、重击、疾步先在本地显示姿态，回执和公开动作帧按序号校正。伤害、战利品、体力、冷却和疾步位移由专用服确认。翻滚、滑铲和骑乘移动沿用角色移动组件。死亡或失去控制权时清理动作和骑乘。

| 玩法 | 服务端规则 |
| --- | --- |
| 轻击 | 每段持续 450 毫秒，在起手后 300 至不足 580 毫秒内接下一段。空手三段的基础伤害为 20、25、35，持剑四段为 20、25、25、35。打完后从第一段重新开始 |
| 左键近战 | 专用服按配对的按下与松开请求计时。少于 200 毫秒接普攻，200 至 599 毫秒轻蓄 35 至 44 点，600 至 1199 毫秒重击 45 至 59 点，达到 1200 毫秒后保持满蓄 60 点，持有超过 3500 毫秒仍可松手出招。松开时复查按压编号、玩家和目标身份、双方代次及距离，接触时再判遮挡 |
| 蓄力表现 | 按下开始计时。持剑长按会先摆出本刀的预备姿势，松开后挥出。蓄力时移速上限为正常行走的一半。打开背包或营地、失焦、获准闪避都会取消按压 |
| 打断与缓存 | 翻滚、滑铲、疾步可立即打断蓄力，普攻 180 毫秒后、重击 360 毫秒后可打断。客户端缓存闪避输入，专服可缓存一次提前松开的轻击或重击，从可出招时刻起 220 毫秒到期。执行前重新检查动作和目标，等待时间不增加蓄力 |
| 机械独轮车 | 在营地 7.5 米内、未绑定绞盘时，空手或按座位许可持弓上车，速度上限 10.5 米/秒。上下车都检查脚下支撑和碰撞。骑乘时可在允许的扇区内[射箭](#长剑和弓箭)，禁止近战、起跳、蹲伏、翻滚、使用工具和采集 |

**近战操作**　按 **K** 装备骑士长剑。每次松手出一刀，连续轻点左键接轻击，连续长按并松开接重击。两套剑招各四刀，轻重切换时从新招的第一刀开始。接重击时，在上一刀松手后 780 毫秒内再次按下即可保留连段，蓄力可以跨过该时限。空手仍为轻击三连。空手按下时没有目标，本次只挥空。长剑按挥击范围检查接触，每刀对同一只怪物至多命中一次。提前轻点只保留最早的一次，满 200 毫秒改为长按，清掉待出手的轻点。提前松开重击可以排队，能续招时等上一刀开放续招，否则等上一击结束。翻滚优先于疾步，疾步优先于松键。疾步被拒或翻滚仍在冷却时保留原按压。换装、打开背包或失焦取消按压后须重新按下左键。K 只负责装备长剑。

**手感调试**　以 `--debug-window` 启动联机调试，按 F10，搜 `Melee.`。普攻伤害、时长、缓存、连段与闪避窗口、蓄力分档和攻击力按本次按下的快照结算。预览同时显示首击、中段、末击的伤害、可接招区间和蓄力曲线。`Movement.ChargeScale` 控制移速上限。`Melee.WarnMs`、`Melee.FlashMs`、`Melee.NoticeMs`、`Melee.HeavyPitch`、`Melee.FullPitch` 和 `Audio.MeleeVolume` 分别控制本机倒计时、闪光、提示时长、两档音高和音量。

**A7 接触与受击**　左键松开先起招或缓存，破风和挥动可以预演。[专服接触判定](Source/GalaxyHavenGameplay/Private/Combat/GHMeleeContact.cpp)在出手时锁定沿地表的朝向。拳击只检查按下时选定的目标，长剑在接触窗口内扫过范围内的训练兽和野怪。普通轻击在起手后 [90,145) 毫秒判定，最后一击为 [115,170)，轻蓄、重击、满蓄分别为 [135,210)、[170,250)、[200,300)。移动可以进入或退出接触范围。默认正面同高时，拳和剑到兽中心的最远水平距离分别约 1.7 米和 2.3 米，包含一次兽体半径。背身、超距和被墙挡住时不会造成伤害。挥空仍可接下一段。

[命中反馈](Source/GalaxyHavenClient/Private/Combat/GHImpactRouter.cpp)以专服的实际扣血和防御结果为准。甲命中时有短暂上身停留、碰撞声、接触闪光和伤害数字。乙看见动作和受击，镜头保持独立。弓箭沿用原有弹道与弹药，命中只提示一次。普通近战可让野怪短暂硬直、沿地表后退，轻击的最后一击、重击和满蓄在保护期外可打断野怪预警。训练兽或野怪命中玩家时，按命中瞬间攻击者相对玩家的前、后、左、右播放上身受击动作，保留腿部步态。格挡和弹反保留防御反馈，倒地优先。

**调节打击感**　在地表按 **F9** 循环切换正常、减弱、关闭镜震与闪光。控制台 `gh.FeedbackVolume 0` 静音近战反馈，设为 1 恢复。F10 搜 `Melee.` 改武器触及距离、角度、接触窗、硬直和击退，按下时锁定一招的数值。调 `Feedback.` 或 `Audio.` 只改本机。监控页橙色时间条是本招接触窗。`Feedback.InspectShot` 设为 1 回看最新一次，2 到 32 查看更早记录，0 关闭。[参数表](Source/GalaxyHavenGameplay/Public/Debug/GHHitFeedbackParams.inl)列出每项范围与初始值。

**A7 复测**　在项目根目录运行 `python Tests/verify_journey.py ContactServer HitFeedback HitControl HitDebug HitRace --max-fps 60`。可加 `--lag-ms 30 --variance-ms 10`，两侧发包单独加延迟。新终端设置 `GH_POSE_FRAMES=1` 可留测试关键帧，`GH_HIT_AUDIO=1` 让 HitFeedback 等战斗用例第一端启用声音。同时启用截帧和声音时，HitFeedback 使用引擎离线混音，并将第一端游戏音轨保存为 `Client1-Hit.wav`。`GH_HIT_LOSS=1` 让这些用例三端各模拟 2% 发包丢失。单独设置 `GH_HIT_TRAFFIC=1` 运行 HitFeedback 可按路由统计命中 RPC 数量和字节。性能采样单独设置 `GH_HIT_SOAK=1` 运行 HitFeedback，关闭截帧。测试入口按帧汇总触及判定和表现函数的微秒开销，不能代替整帧或 GPU 性能分析。交互联机可运行 `python Scripts/workspace.py run multiplayer --seed 2026 --debug-window`。

**联机复测**　运行 `python Tests/verify_journey.py Server TrainingServer Actions MeleeInput MeleeCancel DebugServer --max-fps 60`。将帧率上限改为 30 或 120，追加 `--lag-ms 30 --variance-ms 10` 可检查网络抖动。设置 `GH_POSE_FRAMES=1` 可保留满蓄及取消按压前的画面。脚本从 `LogGHMelee` 对比操作端和专服的按压编号、时长与档位，专服决定最终结算。

专用服执行[训练兽状态树](Content/GalaxyHaven/AI/ST_TrainingBeast.uasset)。训练兽发现玩家后进入警戒，受击后向参与者预警约 0.9 秒，再出招并恢复。反击时复核距离、遮挡和闪避，预警后加入的玩家从下一轮开始受威胁。倒地打断当前行为，8 秒后刷新并更换代次。客户端显示动作、感叹号和剩余生命。

普攻和重击在原来的松键或预输入获准时机结算。服务端先用 GameTools 的 `resolve_strike` 验证整击，再提交动作。训练兽反击调用 `resolve_contact`，保留翻滚 12% 至 82% 的闭区间和疾步免伤。只有实际扣血或吸盾才添加参战资格，玩家原地复活和训练兽刷新都会更换生命代次。

#### 开发服战斗练习

用 `python Tests/verify_journey.py Server TrainingServer Guard MultiHit` 运行。练习指令只在支持开发自动化的专用服加 `-GHCombatTraining` 时开放，脚本自动传入。现有按键不变。客户端只发起动作，服务端从控制器和营地取双方，重查生命代次、动作资格、装备、距离和遮挡。回执只确认启动，重发不重新出招。

| 练习 | 默认行为 |
| --- | --- |
| Guard | 举盾 600 毫秒，前 100 毫秒可招架。正面按星球局部切平面计算，半角 60° 含边界。护甲先把反击从 12 降到 10，格挡消耗 10 体力并减伤一半。体力不足时清空剩余体力并破防。初始韧性 6，命中或破防削韧 6，失衡取消举盾。倒地优先于失衡 |
| MultiHit | 总长 300 毫秒，两个有效段为 `[100,160)` 和 `[240,280)` 毫秒。每段对同一目标最多扣 20 点，180 毫秒起可闪避打断。首轮仅对营地训练兽使用固定接触点和可见性复核，双目标在专用服夹具中验证，尚未接入武器轨迹扫掠 |

调参入口为 [UGHTrainingRules](Source/GalaxyHavenGameplay/Public/Combat/GHTrainingRules.h)。开发服可用本地 Game 配置节 `[/Script/GalaxyHavenGameplay.GHTrainingRules]` 覆盖反击威力、护甲、举盾和双段参数。时间用整数毫秒，减免用基点，10000 为全免。动作获准时保存窗口快照，公开动作帧带时长与可打断起点。观察两端的 `Actions().LastCounter()` 可核对反击轮次、动作序号、结果、实际扣血、失衡和倒地。体力只同步给本人，扣费后沿用疾步的 GAS 恢复计时。

例如可在本地练习服的 Game 配置中试用下面这组值。它将格挡成本调到 8、每段攻击调到 25，其他时序沿用默认值。自动化验收使用默认参数，运行前移除本地覆盖。

```ini
[/Script/GalaxyHavenGameplay.GHTrainingRules]
Guard=(StaminaCost=8)
MultiHit=(Power=25)
```

修改[生成规则](Source/GalaxyHavenGameplay/Private/Combat/GHBuildTrainingTreeCommandlet.cpp)后，先构建 Editor，再在游戏根目录运行以下 PowerShell 命令重建资产。它会覆盖同名状态树，日常运行直接加载已有资产。

```powershell
& "$env:UE_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" "$PWD/GalaxyHaven.uproject" -run=GHBuildTrainingTree -unattended -nullrhi -nosound -nop4 -NoLiveCoding
```

### 营地与动作联机验证

在游戏根目录编译 editor 后，使用 `python Tests/verify_journey.py` 逐项启动独立专用服和离屏双客户端。Linux 使用 `python3`，图形用例需要可用的图形环境。可在命令后指定选项名，如 `Server CraftAndWear Mill`。日志在 `Saved/Logs/P01-<名称>-*/`。运行前把 `UE_ROOT` 指向引擎根目录，避免和其他正在运行的 UE 构建争用工具链。

**日常快速回归**　直接运行 `python Tests/verify_journey.py --quick`，依次检查 `Server`、`JourneyIsolation`、`Catalog` 和 `TransactionReplay`。指定场景时只跑所列场景，例如 `python Tests/verify_journey.py --quick Catalog CatalogReject`。快速模式在 UE 自动化就绪后立即查找执行进程，保留每场独立启动、原有断言和超时。正式验收沿用原命令和完整场景清单。

只改游戏 C++ 时，在原工作树执行 `python Scripts/workspace.py build editor`。脚本仍会安装和校验 GameTools，内容相同的聚合库和头文件保留原修改时间，减少 UE 重编译。仅改测试脚本且已有可用的 Editor 产物时可直接运行回归。

| 选项 | 核对内容 |
| --- | --- |
| Server | 背包布局、装备、Philox 官方向量、GAS 战斗和锯木厂失去支撑 |
| CraftAndWear、Mill | 满包待领、穿脱容量、建厂占地、加工中拆除拒绝 |
| HarvestRace、TransactionReplay | 两人争抢、资源代次、重复回执、改参和过期报价 |
| FightAndLoot、QuestTradeSkill | 围观无奖励、共同击败、个人掉落、交单与疾步 |
| ContactServer | 专服几何边界、跨帧、重复、遮挡、换代和争抢最后一击 |
| HitFeedback | 两人轮流通过地表键鼠输入测试拳剑范围、移动、挥空、实扣和观察端反馈 |
| HitControl | 轻击保留野怪预警，重击打断与后退，双端核对伤害和恢复 |
| HitDebug | 专服调参权限、按住时热改、下一击生效与本机表现隔离 |
| HitRace | 第一人命中后第二人加入，核对生命与历史事件，再注入重复、迟到和错代结果。还会采样四个方向的受击动画，需先完成下方的素材准备 |
| AirCombo | 未连接营地、无目标时，双端检查空手三连、持剑轻重各四连的顺序及原片采样 |
| MeleeInput | 一服双端经 Slate 轻点三连、提前轻点入队、第三击收招转满蓄，按住 Shift 侧移，核对双方段数、实际速度、移速恢复和训练兽生命 |
| MeleeCancel | 按住左键开背包、换工具、失焦、超时、疾步被拒及同帧松键翻滚，检查无误伤、无延迟攻击 |
| Actions | 未学疾步预测回退、空手左键蓄力限速、禁止采集、翻滚打断、轻点缓存连击、满蓄重放、旁观者动作与掉落 |
| Mount、Traversal | 两端骑乘模型、移动速度、安全下车、瞄准、跳蹲和滑铲翻滚 |
| BeastAI | 双端警戒与预警、反击和恢复、旁观者安全、击败与刷新、旧代次请求 |
| Wildlife | 一服双端，第二位玩家晚加入，核对野怪数量、编号、球面贴地、模型跟随和服务端移动轨迹 |
| WildServer | 专用服检查遮挡、脱战返回、扑咬只结算一次、越界松键和按压期间换目标 |
| WildCombat | 一服双端检查主动追击、攻击预警、旁观者安全、空手连击、重放、三端剩余生命、击杀与刷新后的旧请求 |
| TrainingServer | 开启练习后复测举盾边界、调参快照、双目标去重、失控、打断和生命换代 |
| Guard、MultiHit | 专用服与双端的动作序号、格挡报告、个人体力可见性、两段扣血和同号回执重放 |
| PackActions、Terrain、FieldPack、BlockBridge、BlockRepair | 原有背包、地形、建造与破坏回归 |

**新工作树运行 HitRace**　四段受击动画由本机烘焙，Git 和 `build all --locked` 均不提供这些片段。缺片时游戏可显示程序受击，`HitRace` 仍会严格核对原片采样和脚步姿态。构建 Editor 后，在游戏仓库的平级 `data/BasicMultiplayerMeleeComb` 准备已授权的源工程，再从游戏根目录执行以下命令。第二条命令应显示四个方向的目标均为 `True`。

```powershell
python Scripts/prepare_work_animations.py --only HitFront HitBack HitLeft HitRight
python Scripts/prepare_work_animations.py --check --only HitFront HitBack HitLeft HitRight
python Tests/test_animation_catalog.py
python Tests/verify_journey.py HitRace
```

用 `python Tests/verify_journey.py WildServer Wildlife WildCombat` 复测野怪，用 `python Tests/verify_journey.py WildCombat --lag-ms 50 --variance-ms 10` 复测延迟下的交战。开发自动化中，`Wildlife` 暂停索敌以便单独检查游荡，`WildCombat` 等两端落地后在附近放出一只主动索敌的野怪，其他野怪继续游荡。正常联机时所有野怪都能主动索敌。

[联机回归入口](Tests/verify_journey.py)负责进程启动与清理。用例完成后，[双端验收](Tests/journey_peers.py)核对角色和回执，[目录检查](Tests/journey_catalog.py)核对版本与成交记录，[建造检查](Tests/journey_building.py)核对版本序列和蓝图恢复。[日志工具](Tests/journey_logs.py)负责读取记录、统计流量和检查调试会话。运行 `python -B Tests/test_journey_results.py` 可在不启动 UE 的情况下复测日志判据。

动作、骑乘、训练兽和移动用例还会比较三端的地表校验值，核对两个客户端分工。用 `python Tests/verify_journey.py Actions --lag-ms 50` 模拟每端发包延迟 50 毫秒。脚本会检查三个进程的日志以确认 UE 已启用延迟模拟。用 `python Tests/verify_journey.py Actions --max-fps 60 --lag-ms 30 --variance-ms 10` 将客户端帧率上限设为 60，同时给双端和专用服增加 30 毫秒发包延迟及上下 10 毫秒浮动。省略两个延迟参数可复测稳定网络。

手动验证营地、动作、骑乘和训练兽用例时，开发专用服传 `-GHJourneyTest` 给每人额外 40 泥土以便拆分满包。两个客户端执行 `Automation RunTests GalaxyHaven.Network.<选项名>`。不要和 `-GHFullBag` 混用。

### 增加同类武器和穿戴装备

[物品配置](GameData/Items/)中的三张表分别定义物品、攻击和手持外观，导入后重启三端。目录版本包含三张表。手持请求只带物品编号、版本和请求序号，专服重新检查版本、持有状态和动作资格。

| 文件 | 行名后的字段 | 使用位置 |
| --- | --- | --- |
| `Items.csv` | 编号、显示名、槽位、手持行为、攻击键、外观键、是否初始发放 | 背包、快捷栏、穿戴、换装、材料名称 |
| `Weapons.csv` | 攻击键、距离（厘米）、半角（度）、接触窗口偏移（毫秒） | 专服判定和本地预测。可使用原剑对应的 F10 参数键，或填写数值 |
| `WeaponVisuals.csv` | 外观键、手持行为、模型名、贴图前缀、握持比例 | 客户端从 `/Game/MRPGT/StaticMeshes/Weapons` 和 `/Game/MRPGT/Textures` 加载。比例只影响外观和剑光 |

例如，在 [Items.csv](GameData/Items/Items.csv) 内追加以下两行即可使用预设的练习剑和头盔。无引用的字段填 `-`。

```csv
Item_128,128,练习长剑,Hand,Sword,PracticeSword,PracticeSword,true,练习近战攻击
Item_129,129,练习头盔,Helmet,-,-,-,true,练习同槽换装
```

落地后打开背包点选练习长剑，按 **K** 切回骑士长剑。两把剑共用挥砍动作。练习剑的触及距离为 150 厘米，半角为 40°，接触窗口向后偏移 20 毫秒。按下时记录实际装备与攻击参数，换装会取消旧按压和未结算的攻击。已经开始的攻击不会改用新武器的距离。穿戴变体沿用对应部位的角色外观，背包中用名称和图标颜色区分。

- 保留原 23 个物品编号。新增变体从 128–191 中选未占用的编号，跳过枪械专用的 142–144。可选 `Hand` 配 `Sword`，或选 `Helmet`、`Armor`、`Gloves`、`Guards`、`Pendant`、`Shield`、`Boots`。背包扩容仍由勘探背包处理。
- 初始背包最多发放 6 件变体。巡林短剑和三把枪共占 4 个名额，另外 2 个可用于上述样例。`bStarter=false` 只关闭初始发放。
- 目录加载拒绝重复编号、未知攻击和外观、槽位与行为不匹配、超出容量的初始发放。模型和贴图需要在客户端已有对应资源。新增动作类型、新材料索引和新扩容规则仍需要代码。
- 仓库默认不发放上述两件物品。`python Tests/verify_journey.py --quick ItemServer ItemVariant` 会通过 `-GHItemVariantTest` 追加 [独立测试条目](Tests/GameData/ItemVariant/Items.csv)。运行时请保留默认物品表，避免重复编号。`ItemServer` 验证目录、装备槽与近战快照，`ItemVariant` 验证一服双端换装、迟到输入和实际出手窗口。

### 长剑和弓箭

进入新会话后，每人的背包第二行最后两格分别放着骑士长剑和长弓。地表按 **Tab** 或 **I**，在「全部」「工具」或「装备」里单击、右键，或拖到手持栏。选中后进入准星视角，可以直接切换武器。装备不消耗物品。**X** 收起，收起后才能丢下。翻滚、骑乘等状态沿用动作限制。

| 装备 | 在地表操作 |
| --- | --- |
| 骑士长剑 **K** | 短按左键使用 Sword_Regular_Combo，长按后松开使用 Sword_Heavy_Combo。每次一刀，各四刀，空挥也能接招。按住右键防御 |
| 脉冲步枪、科幻手枪、长管手枪 | 背包「装备」页单击装备，可拖到快捷栏。左键单发，右键瞄准，消耗子弹后按 **R** 换弹。分别装填 24、12、8 发，备弹不限。原试射枪保留积木试射与炮击功能 |
| 长弓 **U** | 轻点左键点射，按住拉弓，松开射击。近景按住右键举弓过肩瞄准，松开左键后可保持瞄准。手持栏显示余箭和蓄力进度，**X** 收弓取消 |

**枪械与弹匣**　余弹按角色和枪型独立记录。换枪再切回时保留原来的余量，枪支转手时弹匣状态不随物品转移。每件武器独立绑定伤害、射击间隔、装填和命中参数。用 F10 试调 `Rifle.RangeCm` 只影响步枪。初始发放和各枪型参数见[枪械配置](GameData/README.md#firearms)。

**枪械动作**　在本机已准备好平级 GHAnimBrowser 的 Quinn 骨架、Lyra 动作和索引后，设置 `UE_ROOT` 并运行 `python Scripts/prepare_firearms.py`。脚本按枪型烘焙持枪、瞄准、开火和换弹，写入浏览器并同步至游戏本地的 `Content/Characters/Mannequins/Anims/Firearms`。此目录与其他本地角色动画一样不进 Git。运行 `python Tests/verify_journey.py Firearms` 可用专服和两个客户端验证背包换枪、命中、换弹及恢复试射枪。

**步射与补箭**　站立、移动或蹲伏时均可开弓。每人初始 30 支箭，专服确认发射后扣 1 支，射空也消耗。按 **P** 退出环视、换装、翻滚、失焦或按 **F** 拾取可用物品时取消拉弓，不扣箭。拉弓期间不播放迟到的采集手势。下车后手持长弓、未拉弓时按 **R**，每次用 1 份木材补最多 10 支，补到 30 支为止。箭数仅本人可见。队友能看到搭箭、空弦和补箭后的变化。手持栏显示剩余拉弓时间、射击冷却和制箭结果。准星金色代表当前瞄准目标，白色斜角表示专服已确认箭伤。

**骑射**　按 **J** 连接营地，关闭面板后在营地旁按 **H** 上车。可带弓上车，也可上车后按 **U**。默认相对车头左右各 75°、相对当地水平面上下各 55°。转弯越界、上下车都会取消正在进行的拉弓，重新对准后再按左键。座位必须在 [DefaultGame.ini](Config/DefaultGame.ini) 声明 `bHandsFree=True` 和 `SeatWeapon=Bow`，未配置的座位不能骑射。

**直接射击与瞄准**　长弓和枪械无需按右键。环视时按左键向屏幕中央偏上的准星射击。按 **P** 释放光标后，可直接点选场景开枪，或按住左键拖动准星、松手放箭。拉弓时切换光标模式或在快捷栏、营地按钮、右上角导航栏上松手会取消射击。近景按住右键可推近镜头。射击仍受角色与目标之间的遮挡限制，肩侧镜头能看到目标、出箭点却被墙挡住时，箭会停在墙上。

**命中与调参**　[箭矢](Source/GalaxyHavenGameplay/Private/Combat/GHArrow.cpp)沿直线飞行，专服逐段检查遮挡和兽体，只伤害首个命中的训练兽或野怪。在调试窗口「参数」页搜索 [`Bow.`](Source/GalaxyHavenGameplay/Public/Debug/GHArcheryParams.inl)，按下列生效时机分组应用。

| 范围 | 参数与默认值 |
| --- | --- |
| 专服，下一次按下左键 | 点射 20 点，800 ms 拉满时额外增加 20 点，满蓄后可保持 7 秒。松弦后间隔 600 ms 才能再次开弓。箭速 35 米/秒、射程 45 米、兽体命中半径 52 cm、出箭点抬高 40 cm |
| 专服，实时 | `Bow.Seat` 开关、`Bow.Yaw` 与 `Bow.Pitch` 半角。关闭许可或缩小扇区可能中断当前骑射 |
| 专服，入场或制箭 | `Bow.Quiver` 控制入场箭数与补充上限，`Bow.Wood` 和 `Bow.Bundle` 分别控制一次制箭的木材成本和产量。调整上限不会立即补满 |
| 专服，射击规则 | `Bow.AimHz` 控制方向更新频率，`Bow.CheckMs` 控制拉弓复核周期，`Bow.StayMs` 控制停箭时长。步射后向容差 `Bow.BackTolerance` 实时生效 |
| 本机表现 | 瞄准跟随速度、握弓前移与抬高、拉弦距离和松弦回落时长。用 `Bow.Raise`、`Bow.Snap`、`Bow.Open`、`Bow.Turn`、`Bow.Reach` 微调举弓、回弹、开肩、胸椎转角和伸展。用 `Bow.HitMs` 调整命中准星时长，用 `Bow.Volume` 调整拉弓、松弦和命中音量 |

**野怪远射**　普通索敌仍按原有距离。中箭或中枪后默认维持 4 秒追击，最远感知 45 米，追击受领地限制。野怪回巢后继续巡逻，距最后一次受伤至少 12 秒才开始回血，游荡时每秒恢复生命上限的 5%（默认 4 点，向下取整，至少 1 点）。恢复期间再次受伤会重新计时。纯近战仍在回巢时回满。对应参数见 [Wildlife.ProvokedRangeCm、ProvokedMs、HealDelayMs](Source/GalaxyHavenGameplay/Public/Debug/GHWildArcheryParams.inl)。

**营地协同**　可在调试面板用 `Training.SpawnDistanceCm` 设置下次召唤距离，默认 450 厘米，最远 4500 厘米，实际落点仍要通过地表与视线检查。训练兽只向有有效贡献的射手发起远程反击。默认在 48 米内感知射手，在 46 米内且无遮挡时预警并反击。遮挡会取消本轮威胁。射手每次命中保留 15 秒贡献，击败时按同一生命代次、存活和 50 米奖励范围结算，补刀者也须满足条件。近战仍按原有互动范围判定。参数见 [Training.AggroCm、CounterCm、RewardCm、ContributionMs](Source/GalaxyHavenGameplay/Public/Debug/GHTrainingArcheryParams.inl)。

运行 `python Tests/verify_journey.py ArcheryInput WildArchery ArcheryParty ArcheryQuiver --max-fps 60` 检查转向骑射、移动野怪、双射手反击和领奖、拾取取消、最后一箭、补箭与座位失效。测试通过 Slate 发送键鼠事件，瞄准读取实际相机。专服只安排初始弹药、目标位置和座位失效等测试条件。

在项目根目录执行 `python Scripts/prepare_weapons.py`，从本机 `../data/MooresRPGTemplate/Content` 安装 `SM_Knightly_Sword_A`、`SM_Bow_C`、`SM_Arrow_A` 和依赖。使用 `--check` 核对。第三方包位于本地 `Content/MRPGT/`，不随 Git 分发，请使用有权使用的副本，发布前另行核对许可。未安装时使用简化模型。自有背光材质随项目提供，可用 UE 的 PythonScript 命令配合 `-AllowCommandletRendering` 运行 [生成脚本](Scripts/create_weapon_material.py) 重建。

剑招使用 `Content/BrowserDownloads` 下的两段 Quaternius Universal Animation Library 2 动作，握剑位置与动作浏览器一致。轻击剑光为青蓝色，重击为金色。命中后沿剑尖运动方向出现亮痕与火花。按 **F9** 调整强度，F10 调试页可通过 `Feedback.TrailMs` 和 `Feedback.BurstMs` 调节剑光与击中特效的持续时间。

运行 `python Tests/verify_journey.py PackActions WeaponArt AirCombo HitRace HitFeedback` 检查双端背包切换、收起、武器挂点、箭的飞行、四段剑击与受击反馈。WeaponArt 要求本机已准备模型，设置环境变量 `GH_POSE_FRAMES=1` 可保存实拍。

运行 `python Tests/verify_journey.py Archery ArcheryInterrupt --max-fps 60` 验证走动中换装、蹲射、骑射、打断、扣箭与补箭。追加 `--lag-ms 50 --variance-ms 10` 复测发包延迟。使用调试模式启动后，按 F10 打开监控，查看请求号、发射次数、权重和握点误差。自动化在 `Saved/Logs/P01-Archery*/` 下记录 `LogGHArchery` 的请求号与服务端时间。射击间隔边界最多提前一个方向采样周期接收按压，蓄力和实际发射仍须等到冷却结束。

### 背包与私人箱子

地表按 **Tab** 或 **I** 打开[随身背包](Source/GalaxyHavenClient/Private/Inventory/GHFieldPack.cpp)。背包上方常驻角色预览和八个穿戴位，下方的 33 个基础物品格按每行 6 格排列。地表背包默认靠右，在快捷栏上方等比缩放。拖动标题栏可移动背包、箱子界面或星球详情。星图和地表共用同一份背包。穿戴件同步外观。穿上护甲可减免训练兽的 2 点反击伤害。勘探背包替换普通背包后增加 2 格，穿戴位地址保持不变。

地表底部的[十格快捷栏](Source/GalaxyHavenClient/Private/Inventory/GHHotbar.cpp)可混放已拥有的手持物、成品构件和建造工具。把木材、石材、铁矿或铜矿从背包拖到快捷格，就能按对应数字预览该材质的积木。绑定和选取不消耗材料。背包「建造」分类里的楼梯等构件也可拖入。拖到已有物品的格子会替换绑定，同一物品换格会清空原绑定。绑定只记录在当前客户端，整理、切页和往返星图时保留，断线后不保存。金色表示当前手持物或正在预览的构件。物品暂时离开背包后图标变暗，重新获得后恢复。

按 **P** 释放鼠标后，可直接点击底部快捷格切换。背包关闭时也可按 **1–9、0** 使用对应格，**0** 为第十格。工具和武器直接拿在手上，构件直接进入放置预览。换回手持物会收起预览。再次按当前格保留已调好的朝向，空槽、变暗的物品和键盘自动重复均不切换。普通背包打开时，数字键只切换所选物品，背包保持打开，不会施工。正在拖动物品时忽略数字键。

| 默认格号 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 物品 | 镐 | 试射枪 | 地基 | 墙壁 | 铲 | 立柱 | 钻机 | 拆除 | 空 | 空 |

拆除、开洞、补洞、墙格、爆破、绞盘和积木工具均可绑定。散料、加工材料、穿戴品和拆分中的物品无法绑定。拖到快捷栏不会换装、消耗物品或施工。

- 左键拖到空格移动，拖到其他物品上交换位置，拖到相同材料上合堆。整理会合并材料并按类型排列。分类只筛选当前视图。
- 按住 **Shift** 取半堆或 **Ctrl** 取一份，拖到目标格，或者单击取出后再点目标格。滚轮微调数量，右键或 **Esc** 取消。拆出的部分不会触发场景放置。
- 右键使用物品，或把物品拖到角色身上。材料和构件可直接拖出背包施工。工具可拖到手持栏，穿戴件可拖到对应部位。按 **X** 收起工具。
- 将物品拖到「丢下」会在附近生成包裹，靠近后按 **F** 捡回。其他玩家也可拾取，背包不能重复拥有同一件工具或穿戴件。已穿戴或手持的物品要先卸下。建造配方不能丢下。「废弃」仅接受材料，确认后永久删除所选数量。
- 在地表背包的建造页点「私人箱子」，消耗 2 份木材，在身旁空地建造一个空箱。每个玩家有一个箱子，站在自己箱子 3 米以内且无遮挡时按 **E** 存取。服务端检查归属、距离和库存版本。
- 运行 `python Tests/verify_journey.py SiteRebuild`，两端检查斜向地基四边的墙底端点，交替选中墙、地基触发单次结构损失，在 18 米镜头距离按住 Alt 原址补建并核对复制和碰撞。
- 运行 `python Tests/verify_journey.py Hotbar` 验证一服双端的快捷栏拖放、拆除改绑、绑定隔离、鼠标和数字键换装、右键保留选择和构件预览，截图随日志写入 `Saved/Logs/P01-Hotbar-*`。设置环境变量 `GH_HOTBAR_WIDE=1` 可改测 1280×720 和 1920×1080，后者使用 125% 界面缩放。
- 在普通空服的两端执行 `Automation RunTests GalaxyHaven.Network.PackActions`，验证移动窗口、拆分、合并、穿戴、丢下、拾取、取消和确认废弃、右键使用。

下表列出普通服的规则。

| 材料 | 来源 | 背包和私人箱子各自上限 | 单次转移上限 |
| --- | --- | ---: | ---: |
| 木材 | 初始背包 5 份，营地木料点或玩家丢下的包裹 | 10 | 3 |
| 泥土 | 天然地表下约 2 米内 | 2048 | 64 |
| 石材 | 较深的普通岩层 | 2048 | 64 |
| 铁矿 | 银蓝色矿脉 | 2048 | 64 |
| 铜矿 | 橙褐色矿脉 | 2048 | 64 |
| 木板 | 锯木工单 | 2048 | 64 |
| 金属 | 营地金属点、商店或个人战利品 | 2048 | 64 |
| 砖块 | 营地商店 | 2048 | 64 |

[材料定义](Source/GalaxyHavenGameplay/Public/Inventory/GHMaterials.h)由游戏维护。矿脉通过地表种子和已有的 FastNoiseLite 生成。瞄准时显示命中表面附近的材料，实际收益按整次挖掘或隧道内被移除的实体采样点统计，每点一份。插值带和坍塌掉落的岩块不额外产出。

测试阶段，普通服和满材料服的地形填充都使用泥土，背包没有泥土或石材也能施工。填充不扣料，不改变库存版本。重新挖掘回填部分可采集泥土。普通服挖掘和开凿仍受背包容量约束，积木和箱子仍按原规则消耗材料。只有所属玩家收到[库存快照](Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryComponent.cpp)。背包和私人箱子随控制器销毁，断线重连会重新初始化，当前没有跨会话存档。

`Automation RunTests GalaxyHaven.Chart.Materials` 验证矿脉种子、重复挖掘、混合回填与材料守恒。服务端的 `GalaxyHaven.Server.HomeScene` 另检查满背包、缺料和重复扣料。

#### 木材转移示例

`build tools` 会先验证 GameTools，再用安装好的静态库编译并运行 [GalaxyHaven 的库存测试](Tests/wood_transfer_test.cpp)。测试直接调用[游戏提交逻辑](Source/GalaxyHavenGameplay/Private/Inventory/WoodTransfer.h)，覆盖部分转移、拒绝、重复请求和数量守恒。

在 GalaxyHaven 根目录执行对应命令。输入 `s` 存入、`t` 取出、`q` 退出，每条命令按回车确认。终端只验证库存逻辑，不启动 UE 或网络。

```powershell
# Windows
& (Get-Item Intermediate/GameTools/Win64/*/*/GameTests/Release/wood_transfer_test.exe | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName --play
```

```bash
# Linux
"$(ls -t ./Intermediate/GameTools/Linux/*/*/GameTests/wood_transfer_test | head -n 1)" --play
```

命令行示例在箱内预放 8 份木材，检查剩余容量小于单次转移量时的行为。

| 操作 | 背包 | 私人箱子 | 预期反馈 |
| --- | ---: | ---: | --- |
| 初始 | 5 | 8 | 可存入 2 份 |
| 存入 | 3 | 10 | 箱子已满，存入按钮禁用 |
| 取出 | 6 | 7 | 可再次存入 3 份 |

### 维护构建脚本

[workspace.py](Scripts/workspace.py) 顶部的 `Win64` 和 `Linux` 各自维护工具链版本、编译参数和引擎入口。两个平台共用 `build_tools` 和 `build_target`。缓存按平台与工具链分开，只有测试通过才安装到 `BuildArtifacts/`。

[GameTools.Build.cs](Source/ThirdParty/GameTools/GameTools.Build.cs) 负责选择目标平台的头文件和静态库。构建脚本显式启用全部 15 项规则，UE 只链接一个聚合静态库。开发时使用配套的 GameTools 工作树，正式发布前按下面的版本流程更新依赖锁。含服务端的目标首次编译时校验并解压 Random123 v1.14.0 到 BuildArtifacts，缓存 ZIP 在离线重建时仍会校验。仅 Client 和 tools 不下载该库。编辑器自动化测试 `GalaxyHaven.GameTools.InventoryTransfer` 与 `GalaxyHaven.GameTools.Space` 分别检查背包规则和坐标转换。

`build tools` 会从正式与测试源码收集引用，核对本次安装清单和磁盘文件。若发现缺失，按日志核对锁定提交、实际提交与安装目录。即使旧文件仍在磁盘，也必须由本次安装提供。CTest 的 `GalaxyHaven.GameTools.InstalledAPI` 还会链接并调用战斗、建造、支撑和体素接口。

[依赖锁](dependencies.yaml) 固定到 [GameTools `315b353`](https://github.com/wangshushadow-boop/GameTools/commit/315b353ab36e82fdea3e41ace8c578675c2c1067)，可从远端分支 [`codex/framework-rules`](https://github.com/wangshushadow-boop/GameTools/tree/codex/framework-rules) 取得。首次运行 `python Scripts/workspace.py setup` 时，若平级目录没有 GameTools，脚本会克隆仓库并检出锁定提交。已有工作树会保留原来的提交和改动。

要在保留已有工作树的同时复现锁定构建，请将 `GAMETOOLS_ROOT` 指向一个新目录，再运行 `python Scripts/workspace.py setup`、`python Scripts/workspace.py build tools --locked` 和 `python Scripts/workspace.py build all --locked`。锁定模式要求 GameTools 的提交号与依赖文件一致且工作树干净。

### 空间数据转换

[GameToolsSpace.h](Source/GalaxyHavenGameplay/Private/GameToolsSpace.h) 集中处理同一原点下 UE 与 GameTools 的双向转换。GameTools 采用右手系，+X 向右、+Y 向上、−Z 向前，使用米、秒、弧度。不同原点间的偏移由业务层先处理。

| 输入类型 | UE 转 GameTools | 约定 |
| --- | --- | --- |
| 位置 | `(Y, Z, -X) / 100` | 厘米换算为米 |
| 方向 | `(Y, Z, -X)` | 保留长度 |
| 四元数 | `(-Y, -Z, X, W)` | 换手性时对变换后的旋转轴取反 |

[空间测试](Source/GalaxyHavenGameplay/Private/Tests/GameToolsSpaceTest.cpp) 同时检查往返转换、已知方向和绕任意轴旋转，防止正反转换中的同类错误相互抵消。

## 代码边界

```mermaid
flowchart TD
    C["GalaxyHavenClient · 输入与预览"] --> G["GalaxyHavenGameplay · 共享规则"]
    S["GalaxyHavenServer · 权限与裁决"] --> G
    G --> U["Unreal · 场景、物理与复制"]
    G --> T["GameTools · 纯 C++ 计算"]
    S --> P["游戏存档 · 持久化"]
```

| 路径 | 职责 |
| --- | --- |
| [Source/GalaxyHaven](Source/GalaxyHaven) | 主模块与游戏入口 |
| [Source/GalaxyHavenGameplay](Source/GalaxyHavenGameplay) | 双端共享的游戏逻辑和 GameTools 接入 |
| [Source/GalaxyHavenClient](Source/GalaxyHavenClient) | 客户端输入、界面、表现和本地预览 |
| [Source/GalaxyHavenServer](Source/GalaxyHavenServer) | 服务端专属校验、状态提交和存档接入 |
| [Config](Config) · [Content](Content) · [Plugins](Plugins) | 引擎配置、游戏资源与项目插件 |
| [Scripts](Scripts) · [Tests](Tests) · [docs](docs) | 工作区脚本、工程检查和设计资料 |

专用 Client 与 Server 构建分别排除对端专属模块。Game 和 Editor 目标包含两端模块以便联调，运行时仍须检查权限。以[联机建造工坊](docs/building.md)为例，客户端可以预览，服务端复核权限和占地，最后一起提交建筑与库存变化。

## 版本管理

- 本地开发默认使用现有 GameTools 工作树。版本偏离或存在本地修改时，脚本会提示并继续。
- 可用 `GAMETOOLS_ROOT` 和 `UE_ROOT` 覆盖路径。切换库源码目录、SDK 参数或 `CXXFLAGS` 等构建环境变量时，脚本会使用独立缓存。Linux 仍由 UE SDK 配置指定标准库与编译参数。
- 发布前使用 `./Scripts/build.sh all --locked`，要求 GameTools 提交号匹配且工作树干净。UE 仅校验主次版本。
- 升级规则库时先推送 GameTools，再更新本仓库的 `gametools.revision`。依赖文件采用 YAML 1.2 兼容的 JSON 格式，保留双引号和花括号即可由 Python 标准库读取。
