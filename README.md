# GalaxyHaven

一款以星球探索、基地建造和多人角色扮演为目标的游戏。本仓库是 Unreal Engine 工程入口，负责游戏规则、内容、客户端、权威服务器和引擎接入。

**[操作快捷键速查](docs/controls.md)**

**当前进度**　[本机一服双端](#本机联机调试)默认进入 [C 中央主星](#共享星球)。公共大厅提供委托、技能、交易与免费航班。资源星开放野外探索。正式角色可在主星租购 H2、H3，邀请同伴，建设私人家园，也可驾驶飞船、建造虫洞并跨星托运。在公共服务站打开[银河协作](#银河协作与边境争夺)，可以组队救援、共建公会货站或争夺边境星。

**主星 NPC**　靠近公共服务站的接引官、委托官、技能导师、商人或星球管理员，在姓名亮起时按 **E** 交谈。星港管理员在登船区。接引官会根据你的委托进度给出提示。服务角色的位置、制服和服务类型在 [GHHubStaff](Config/DefaultGame.ini) 中配置。**J** 和 **M** 仍能直接打开原面板，专服按原有站点和个人权限办理业务。

**第一次远行**　找接引官或靠近服务站按 **J** 接取委托。走到星港登船区，按 **M** 选择 A1 初林，点击「免费乘航班」。到保护区外用钻机采一棵树，回星港乘航班返回 C。采满 5 份木材后交单，保留木材并得 10 星币，可学会疾步，按 **L** 使用。出售 2 份木材获得 4 星币。首航也可以选择 A2 或 B1，任务与余额不限制乘船。后续可按[首租路线](docs/first-journey.md)试算收支。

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
| [GameTools](https://github.com/wangshushadow-boop/GameTools) | 可独立测试的计算和规则，当前提供堆栈转移、批量库存结算、空间数学、球面几何、地形密度、建造吸附、结构支撑、体素批量编辑、连通片标记以及营地生产、装备、战斗、经济与任务的计算 |
| GalaxyHaven | 组合引擎与规则，管理世界、权限、玩法、资源和状态提交 |

## 构建与运行

双击根目录的 [运行游戏.bat](运行游戏.bat)。输入 **1** 或直接回车启动一个客户端，输入 **2** 后回车启动两个客户端。脚本依次增量编译本地 GameTools 和游戏模块，用已编译的 UE 启动仅监听本机的专用服务器，所有窗口自动连接并降落到中央主星。按 **Tab** 查看基础物品。关闭最后一个游戏窗口后，启动器会请求专服保存并退出。正式专服仅在各会话的角色、家园和停服时钟均保存成功后写入回执。启动器发现回执缺失、不完整或进程异常退出时会报错，超过 30 秒仍未退出会强制停服。下次用同一银河种子和角色编号启动即可继续。

**联机范围**　当前只支持本机开发联调。[专服](Source/GalaxyHavenServer/Private/Players/GHOnlineSession.cpp)只接受启动器分配的本机票据，换星和重登重定向也使用回环地址。正式角色指使用持久存档的角色。Shipping 和 Test 构建尚无可用登录通道。

**全物品测试**　显式添加 `--all-items`。服务端按 [Items.csv](GameData/Items/Items.csv) 对应的已导入目录给每个玩家发放可用物品，保留初始穿戴，额外放入矿卫重剑、勘探背包等装备。每种原料发放容量的一半，至少 1 份。每档方材按[库存上限](Source/GalaxyHavenGameplay/Public/Inventory/GHStock.h)发满，需先消耗对应方材才能继续加工。该选项仅适用于开发环境的 `run play` 和 `run multiplayer`。要测试正常开局，在项目根目录运行 `python Scripts/workspace.py run play --seed 2026`，需要两个客户端时追加 `--clients 2`。

启动脚本优先使用 `UE_ROOT`，未设置时依次查找 `../ThirdPart/UnrealEngine` 和 `../UnrealEngine`。

**首次构建请先核对 [GameTools 依赖](docs/module-boundaries.md#lock)。** [依赖锁](dependencies.yaml)指定了物品、制作、装备和工单交付使用的规则库版本。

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

- `setup` 仅在缺少 GameTools 时克隆并检出锁定提交，保留已有工作树的分支和改动。首次执行 `setup` 或用 `build` 构建 UE 目标时会下载 [FastNoiseLite 1.1.1](https://github.com/Auburn/FastNoiseLite/tree/v1.1.1/Cpp) 的 C++ 头文件（MIT），校验 SHA-256 后缓存在 `BuildArtifacts/FastNoiseLite/`，后续可离线复用。
- `build` 支持 `tools`、`editor`、`game`、`client`、`server` 和 `all`（默认）。先增量构建并验证规则库与游戏侧接口，再按 Development 配置编译所选 UE 目标。
- `run` 默认直接使用已编译的 UnrealEditor 和 GalaxyHavenEditor。双击启动使用 `--build-if-needed`，先更新规则库、检查安装清单，再由 UBT 检查游戏模块，跳过 CTest。
- 两个入口共用 `Intermediate/GameTools/<平台>/current/` 的编译缓存。切换源码目录、工具链或编译参数时原地重建。安装包在 `BuildArtifacts/GameTools/<平台>/` 原地更新，内容相同的 UE 输入保留时间戳。

### 满材料建造测试

开发时运行 `python Scripts/workspace.py run building --seed 2026`，启动本机专用服和一个游戏窗口。每种材质的每档方材各有 1,024 根，普通背包也会装满。测试拆除回收时，先为原料腾出容量。

**开发场景**　`run building` 默认指定 H1。也可用 `python Scripts/workspace.py run play --planet H1 --clients 2 --seed 2026` 验证建造、箱子与工单，需要全物品时追加 `--all-items`。

H1 定义在 [TestHome.ini](Config/TestHome.ini)，与正式家园共用 DefaultGame.ini 中的 Compact 加载半径。联调脚本会为测试家园的两端加载这份配置。分开启动时，专服使用 `run server --planet H1`，客户端使用 `run client --test-home`。直接运行 UE 时分别传入 `-GHPlanet=H1` 和 `-GHTestHome`。开发家园可通过 `python Scripts/workspace.py data --test-home` 单独导入，追加 `--check` 可只读核验。

服务端参数 `-GHFullBag` 仅在启用开发自动化的专服生效。运行 `python Tests/verify_journey.py UnifiedRace FieldPack Terrain` 可逐场启动一服双端。[脚本](Tests/verify_journey.py)为前两场加满材料参数，分别检查双人竞建与扣料、背包交互与库存隔离。最后一场用普通开局核对采集、免费填充和箱子存取。

### 独立调试窗口

正式角色默认关闭调试工具。运行 `run play --debug-window` 或 `run multiplayer --debug-window` 可启动独立的临时会话，首端自动打开调试窗口。调试会话与 `run building` 可按 **F10** 唤回窗口。加 `--training` 单独开启战斗训练。单独启动的客户端和服务端默认关闭调试工具，Shipping 和 Test 构建禁用调参。

~~~powershell
python Scripts/workspace.py run multiplayer --seed 2026 --debug-window
~~~

1. 在「参数」页按中文名或稳定键搜索。拖动滑块或切换开关自动生效，输入数字后按回车或移开焦点。全服参数由专服确认后同步。例如把准星吸附的进入距离设为 14 cm、退出距离设为 20 cm。进入距离设为 0 可关闭准星吸附，邻件对齐距离独立。关联范围无效时按提示修正或放弃无效修改。已开始的攻击、翻滚和工单保留原参数。
2. 首端点 **保存配置**，仅将可保存的项目设置写到 [Config/DefaultTuning.ini](Config/DefaultTuning.ini)，下次启动即生效。业务 CSV、网络模拟、帧率限制和命中回看只在本局调试。关闭面板保留本局修改，退出游戏丢弃未保存值。业务数值要长期生效，请改 [Business.csv](GameData/Tuning/Business.csv) 并重新导入。第二端可查看共享参数和调整自己的本机表现。
3. 在「指令」页核对玩家、生命代次和作用范围。撤销参数不会撤销发放物品、拆除或传送。在「监控」页查看速度、动作、网络校正与曲线，离开页面或关闭窗口会停止采样与绘制。可在「快捷键」页改键。工具打开且游戏获得焦点时，**F6 / F7** 微调收藏首项。

运行 `python Tests/verify_journey.py DebugSave --max-fps 60`，验证一服双端打开窗口、自动调参、保存和关闭调试后的重启。测试使用独立的临时配置。

以下选项仅适用于 `python Scripts/workspace.py run multiplayer`，启用后首端自动打开调试窗口。录制和回放请分两次启动，每次先结束上一局。

| 选项 | 用途 |
| --- | --- |
| `--debug-web` | 另外打开本机调参网页。松开滑块或确认输入后自动提交，保存默认值仍在首端 F10 窗口完成。网页只监听回环地址，关闭首端后退出服务。不要分享带会话凭据的页面地址 |
| `--debug-record` | 将已确认的调参结果写入 `Saved/DebugTools/Records/*.jsonl`。角色操作与一次性指令不录入 |
| `--debug-replay <记录路径>` | 新会话中按相对时间重放，检查构建、种子、基线、版本和结果，首处分歧停止 |
| `--debug-world <预设名>` | 以 World 组的种子或直径启动目录中标记为 `TestHome` 的测试家园。文件名省略 .json，不能同时指定星球、模板或直径 |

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

运行 `python Scripts/workspace.py run multiplayer --seed 2026`。脚本先启动仅监听本机的编辑器服务端（种子 2026），等它开始监听后，再打开两个独立窗口连接实际端口。地表校验通过后，两名玩家自动降落在同一颗星球上。按住 Shift 和 W 快跑，按空格跳跃，在另一个窗口观察动作。环视时按 **Esc** 释放光标以切换窗口。

每次启动的日志保存在 `Saved/Logs/NetDebug-*/`。在 `Server.log` 中查找两条 `Join succeeded` 和 `GalaxyHaven landing`。对照服务端与两个客户端的 `GalaxyHaven planet` 和 `GalaxyHaven home ready`，检查完整描述、材料、地标、生态和固定台地区天然摘要 `crc`。重开后的 `mesh` 含已提交改动。每个玩家实际降落区域的两次校验见专服 `GalaxyHaven landing region` 与 `GalaxyHaven building ready`。结束时关闭两个客户端和服务端日志窗口。需要分开启动时，可在不同终端运行 `run server` 和 `run client`，客户端可加 `--address 127.0.0.1:7777`。在 `run server` 的终端按 **Ctrl+C** 可请求正常关服，启动器会等待专服保存并确认退出。

自动化验收时，让两个图形客户端连接同一个空服，同时在两个客户端运行 `Automation RunTests GalaxyHaven.Network.Planet`。测试通过游戏输入驱动两名角色折返和跳跃，检查第三人称相机、本地与远端角色的速度、位移、起跳、落地、重力和直立方向。测试根据对端实际快跑时间延长往返采样，最多 16 段。给其中一个客户端加 `-GHDelayPlanetInput`，可在角色就绪后延迟 8 秒再开始输入，检查先启动的玩家是否仍能被完整观测。

第三人称操作使用种子 2026 的新空服，两个图形客户端同时执行 `Automation RunTests GalaxyHaven.Network.Traversal`。编号较小的玩家测试右键瞄准、侧移、Tab、蹲伏、滑铲和翻滚。两端检查单次翻滚、冷却末段轻按接一次、长按再滚两次以及松开后不再续滚，分别输出 `NetworkTraversal local OK` 与 `NetworkTraversal remote OK`。

运行 `python Tests/verify_journey.py Gait --quick --max-fps 60` 检查落地后首次前进、切换快跑和停步。站立前进时，客户端按角色所在球面的切向速度混合 Quinn 走跑动作，按移动距离推进左右脚相位。测试采样双脚前后间距、身体侧倾和肩线偏转，设置环境变量 `GH_POSE_FRAMES=1` 可保留步态截图。

运行 `python Tests/verify_journey.py Climb --quick --max-fps 60` 检查空中动作。两端观察同一名玩家长按起跳、二段跳、尝试第三跳并落地，检查光环位置、收身前空翻和展身。设置环境变量 `GH_POSE_FRAMES=1` 可保留起跳、前倾、翻转和展身截图。玩家随后竖起四米方材，朝柱子移动并自动攀爬，停在半空后蹬墙跳离，再次攀爬时向上跳爬并越过柱顶。

二段跳使用 A6 的 Quinn 骨骼，在客户端按起跳时间播放。光环沿当地切平面扩散，留在空中起跳点，不参与碰撞。修改[光环材质脚本](Scripts/create_air_step_material.py)后，使用下文地表材质的 UE PythonScript 命令替换脚本路径，生成 `Content/Characters/A6/M_AirStep.uasset`。

在种子 2026 的全新 H1 测试会话中，让两名玩家保持初始位置，在两个客户端同时运行 `Automation RunTests GalaxyHaven.Network.Terrain`。测试通过 Shift + 滚轮设置 2.5 米半径，按服务端修订交替挖掘和填土，检查六处碰撞，再按 I 打开背包，建造箱子并在附近按 E 存取新采集的材料。对照两份客户端日志中的 `NetworkTerrain both players collision OK`，采样点数量和含回填材料的 CRC 应一致。平地允许没有落石，复制数量须与专服记录一致。`NetworkInventory` 记录各自实际采集和转移的数量。与移动测试分开启动，避免测试场地和角色位置相互影响。

验证晚加入时，在首个客户端启动参数中加 `-TerrainFirst` 并执行同一测试，等服务端记录三次施工后再启动第二个客户端执行测试。第二个客户端应在降落前收到已修改的采样点，后续操作应同步到第一个客户端。

### 银河星图

#### 游戏内操作

联机降落后按 M 或点击右上角“星图”打开银河星图。星图右上角可切换背包，返回时保留选择和视角。

- 滚轮以指针位置为中心缩放，范围 65%～600%。按住左键拖动平移。
- 左键点选星球会高亮从主星出发的途经航线，右侧显示编号、名称、类型、直径、资源或设施、通行规则和路线。球体插画只用于导航。
- “定位选中星球”将星球移至画布中心，至少放大到 200%。“重置视图”恢复全图和 100% 缩放，保留当前选择。

[客户端画布](Source/GalaxyHavenClient/Private/UI/Galaxy/SGHGalaxyCanvas.cpp)使用 Slate 局部坐标绘制和命中。背景星尘和球体纹理在收到星图时创建，拖动与缩放不重新生成。在已连接专服并完成降落的图形客户端控制台运行 `Automation RunTests GalaxyHaven.Chart.Mouse` 可检查星图鼠标操作。运行 `python Tests/verify_journey.py Arrival` 可检查一服双端切换全景、星图再返回地表时，现场、角色和控制权保持不变。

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
| 公共资源星 | A1～D6 | 500 m | 400～600 m | 每臂六站，当前开放 A1、A2、B1 |
| 边境星 | F1 烽火边境 | 500 m | 400～600 m | 由 C 报名，仅开放轨道争夺 |
| 私人家园 | H 加正整数编号 | 200 m | 160～240 m | 独立追加，标记为需授权的直达航线 |

星表版本 2 的 `nodes` 包含稳定编号、类型、资源、直径和地表种子。`links` 为双向航线。导出坐标按星盘半径归一化，+Y 向上，间距至少 0.14。生成器以十万分之一星盘半径为单位取整。地表尺寸单独用米表示。每个星位最多尝试 32 次，失败时不返回残缺星图。家园按调用顺序追加，编号重复或无空间时保留原图。需要保留布局时应保存生成结果和版本，避免依赖跨平台浮点计算完全一致。

[UE 世界子系统](Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxySubsystem.cpp)在服务端进入世界时生成公共星图。可用 `python Scripts/workspace.py run server --seed 3141` 或地图 URL 参数 `?GalaxySeed=3141` 指定种子。[GameState](Source/GalaxyHavenGameplay/Public/Galaxy/GHGalaxyGameState.h)向客户端同步公共星球和上游航线。客户端不重新抽样，日志中可搜索 `GalaxyHaven chart ready`。

### 角色成长与货运

- **探索与讨伐**　首次远行后接「伐木达人」，交单后可花 18 星币学习飞跃。完成「林地清障」再完成「清理林地」，可花 25 星币学习突阵。在 C 的服务站按 **J** 学习。野外按 **Z** 切换已学位移技能，按 **L** 施放当前技能。技能下架时保留已学记录，其他技能仍可用。探索和讨伐熟练度的前两级每级分别降低 10% 基础体力消耗和冷却时间。
- **制造**　在任意公共服务站接「制板学徒」，用 2 木加工并领取 1 块板。交单后接「熟练木匠」，再领取 3 块板。前两级制造熟练度每级缩短新工单基准用时的 10%。交单后可用 3 板、2 金属制作远航背包，穿戴后扩容 6 格。
- **货运**　在 A1 把 8 木分四次加工成 4 块板，选「初林板材货运」交出 3 块，背包保留 1 块。经 C 前往 B1 交货得 24 星币。运单每人一次。直接卖 3 板得 15，买 3 板再交货净亏 3。终点关闭后，持未结算运单在 C 一次性退货。
- **储蓄**　首租目标在角色创建时锁定，默认 200 星币，确认租用时才扣款。悬停服务站钱包查看首笔收入、首个技能和首次达标的累计在线用时。运行 `python Tests/test_economy.py` 查看基于当前表的路线试算，时间假设与实际游玩统计分开。

### 飞行与星际交通

穿戴远航背包，在资源星或获准访问的家园保护区外站稳，按 **P** 开关反重力。满电可飞 8 秒，在地面每 2 秒补回 1 秒。电量随角色实例重置。正式角色在 C 星港打开 **M** 星图，用 120 星币买一艘含 20 油的飞船。空手站稳后按 **O** 起降，起飞点为星港或上述保护区外的区域。两种飞行都用 **WASD** 移动、空格上升、**C** 下降。反重力按角色胶囊的完整高度预留保护区边界。飞船每 10 秒预扣 1 油。按 **O** 降落或续航失败后，飞船沿重力方向减速下降，着陆期间锁定操控，专服确认站稳后退出驾驶。

降落在星港后，打开星图加油或在背包与单品货舱间装卸。1 星币补 1 油，油箱上限 100。选中目的地可对比同一票货的费用和交接前等待时间。背包材料、随身方材、拆除余料（合并向上取整）、未交付的货运委托和货舱合并计件。装卸不改变总载荷。私人箱子和市场余货留在原站。

| 方式 | 容量 | 等待与费用 |
| --- | --- | --- |
| 公共航班 | 每批 8 件 | 免费，零载荷无需等待。每批等 6 秒，每段最多 60 秒。经 C 中转显示两段总等待，需分段登船 |
| 货船 | 64 件 | 涉及 C 算一段，其他直飞算两段。等待 3 或 5 秒，每段消耗 2 油加每批 1 油 |
| 虫洞 | 16 件 | 固定两端双向通行，等 1 秒，每次维护费 2 星币 |

家园主人在本星星港选中一个公共星港，消耗 60 星币、4 金属、8 木板建造虫洞。专服确认目标星港可用后才扣款扣料。每座家园最多一条，访客按当前权限使用。选中当前家园可拆除，不返料。家园封存时自动清除。

### 星球产权与家园

更新后先运行 `python Scripts/workspace.py data` 生成正式星球地图。主星按 **M** 选择 H2 或 H3，预览地貌、期限、价格和权限。选定湿润河谷或干旱岩地，专服先实际开启目标地图，核验地形、落点和星港，再将初始世界、产权和扣款一起保存。家园申请一次只能提交一笔。30 秒未收到确认时，请先核对产权与余额，客户端不会自动重发。签约成功后从星港乘机。地貌在本次持有期间固定。

- **租购**　按专服时间计时，默认 200 星币租 7 天，续租从原到期时间顺延。直接购买或租期内买断均为 1,000 星币，租金不抵扣。续租与买断按提交时的旧租约截止时间复核，跨过截止时间则拒绝扣款。未开放转卖。
- **授权**　主人可邀请另一角色参观，或允许其建造、拆除和整地。只有主人能操作私人箱子和生产设施。撤权或到期时，失去资格的玩家返回主星。
- **回收**　到期或提前退租即封存，不退租金。专服在无人在线时也会处理到期。封存后即使服务器时钟回拨或重启，主人和访客都不能再进入，农场按原封存截止时间结算。等所有访客和航班完成交接，主人在主星星图核对箱内物资、工位、工单及退料清单后确认回收。确认后建筑和地形永久清空，星位重新开放。到主星服务站按 **J** 按原星位领取物资，切换工位领取成品或退料。家园公共工位与私人设施的未完成订单均退还原料。背包装不下时可稍后领取。

### 家园经营与星际市场

- **种养与加工**　在商店买谷种，回自己的家园建私人箱子，存入谷种、泥土和木板。到服务站按 **J** 打开「家园经营」。每个家园可用 2 份泥土开一块田，用 2 块木板建一个养殖栏。每份谷种 30 秒收 4 份谷物。用 2 份谷物喂鸡，45 秒后收 2 枚鸡蛋。农产物进私人箱子。存取时按按钮显示的数量整批转移。若同期生产导致物资或空间不足，本次存取取消。也可以取出 2 份谷物，在公共工位磨成 1 份面粉并领取。
- **雇工**　支付 10 星币雇用一名农工，自动播种、收获、喂鸡和收蛋。在家园公共工位点击开工后，农工会走到工位，抵达并通过复核时才扣料。请在工位附近等到开工。农工优先直走，受阻时尝试从两侧绕行。工位站位随交互距离调整，去程以 30 秒工作票为限。途中连续受阻会重新找路一次，仍走不通就取消，不会扣料。两名农工在同一工位前相遇时，后派出的工人会让路。只有成功开工的一方扣料，另一方可重新派工。开工后由原工单计时，成品仍由主人领取。缺料或仓满时暂停，从补料或腾出空间时起继续生产，不追补停工期的产量。工时和雇工费以服务站下发的报价为准。离星或下线后，农场按原家园仓储上限和专服时间最多补算 5 分钟，无需加载家园场景。租约到期时只结算截止前成熟的批次，未完成的批次退回投入。返还流水记录实际回收时间。回收物资按背包可用容量分次领取，未领部分保留在原星位的待领记录中。
- **区域收购**　在主星或资源星的服务站按 **J** 打开「星际市场」。各星独立收购谷物、鸡蛋和面粉，每种每小时 60 份，每售出 20 份单价下降 1 星币。每次卖 1 份，报价变动或整点过期后需刷新。
- **玩家交易**　从背包选择材料挂单，货物立即转入托管。买家可到发货站整单购买，也可从其他公共站购买并托运。卖家可在任意公共站收款。发货站支持撤单，满 24 小时未成交可领回原货。已到期的挂单即使回拨时钟也不会重新出售。每人最多 8 笔未结单，全服最多 64 笔在售。
- **自动物流**　每单最多 64 件，每人最多 8 单在途或待签收。每段 30 秒、2 星币，整单另按每 8 件收 1 星币，不足 8 件按一批计。倒计时结束后，市场自动向专服确认到站。专服记录到站后可在目的站签收，卖家可独立收款。背包装不下的余货留在指定站点的市场，仍占原订单名额。签收余货在目的站、退货在发货站分次领取，站点下架后由 C 代领。订单和角色资产在同一笔事务中提交。

### 银河协作与边境争夺

正式专服沿用双角色名单。在 C 主星或资源星的服务站按 **J**，选择「银河协作」。两个客户端可以各自查看进度。断线后用原角色返回服务站，倒计时在离线期间继续。同一次开机中重启专服，调整系统时间不影响剩余时长。整机重启或无法核实计时后，进行中的救援结束，候战取消，未能判定胜负的战局退回双方押金。临时占领和复原结束，已确定的奖励保留。

- **双人救援**　在 C 邀请队友，对方在 3 分钟内接受后开始 15 分钟救援。队长在资源星服务站定位，双方须在该星各取得一次野外击败贡献，可以合击同一只野兽，两人的贡献一起保存。回当地服务站，队长先手，两人轮流翻转一盏灯及左右相邻灯，五灯全亮即救援成功。每人可在任一公共服务站领取 30 星币。中途退队或到期会结束本次救援。
- **公会与联盟**　在 C 建会、邀请入会、任免仓管或移交会长。成员都可存货，只有会长和仓管可取货。每种材料上限 64 件，含在途预留。两位不同角色各出 2 块木板共建货站，可从资源星付费托运到主星公会仓。两位会长也可结盟、协助建站、共用货运航线。盟会仓库和账目独立。成员可按每页 8 笔翻看历史账目，发货和自动到仓分别记录。退会、解盟不取消已发货的运单，个人星球产权不变。
- **F1 边境争夺**　按 **M** 选中 F1「烽火边境」查看战况和占领者。F1 仅开放轨道战，不能登陆。在 C 服务站报名，双方须拥有飞船并同意各押 4 星币。候战 120 秒，可撤回或拒绝。应战后每回合 45 秒，双方秘密选择移动、射击或护盾。击毁对手或独占中区累计 3 点控制即可获胜，8 回合后依次比较控制和舰体。胜者领 8 星币并占领 F1 共 90 秒，随后战区复原 30 秒。开战后退出或单方超时判负，平局或双方超时各退押金。退款和奖励在此领取。仅 F1 归属和参战押金参与结算，真实飞船、货物、公共星与家园均不受损。

### 角色存档

从 `play`、`server` 或 `multiplayer` 走默认主星入口时，专服将角色存至 `Saved/Characters/<银河种子>.sqlite`。默认两个角色是 `local1,local2`，可在服务端启动时用 `--characters pilot,guest` 指定。角色顺序对应客户端槽位。重排后存档跟随角色编号。客户端只持有本次临时票，不能改存档键。同一种子同时只允许一个专服写入。

专服通过 SQLite 事务写入背包、装备、弹药、技能、钱包、任务快照、已领记录、待领掉落、待补发的击败奖励、工单及归属。普通加工工单离星或离线后暂停，重登按保存的剩余秒数恢复，交付预留从订单重建。农场按星位保存容量、批次、投入、到期时间和待复工状态。服务器时钟回拨时仍可存取，时钟追平后按最终库存复工。离线、换星和退租回收使用同一复工时间。建造、雇佣、生产和退料明细与角色资产在同一事务中写入，按角色、星位和版本查询 `FarmLedger`。公共星球下架时，未结公共工单的预留成品转到主星，可切换工位领取。公共采集先将背包和任务进度一起写入，成功后再消耗现场资源。交易在成功回执前提交，弹药等变更在当帧模拟结束后合并。空闲在线时每 15 秒保存累计用时。角色存档格式为第 9 版，旧版银河存档不兼容。读档时核对材料和弹匣下标、物品及穿戴格。背包缩容后将越界物品移入空格，无法无损放下、下标变化或存档损坏时拒绝加载并保留原档。

**银河存档须成对备份和恢复。** 停服后一起保留 `<银河种子>.sqlite` 和同目录的 `<银河种子>.sqlite.expiry`。专服按银河种子和本次建档标识核对两库。已启用的存档缺少任一库、文件为空或标识不匹配时拒绝加载。协作进度、个人收支、公会流水和协作恢复表只在首次建档时创建，缺表或缺字段时请恢复完整的双库备份。首次建库已写入标识但尚未完成时，可以按原标识继续初始化。旧档没有配对标识，需另选新种子开档，原文件保留。

租约、农场和市场按专服首次启用时的 UTC 校时，使用系统开机后的单调时钟推进。租期一到立即禁止访问，定时结算先记录到期事实，再向主库写入封存状态。两库同时拒写时保持冻结，恢复写入后重试。同次开机内即使专服异常退出，也能从主库中预存的计时原点补算。正常停服后跨系统重启，时间不早于停服时刻。若整机异常重启或启动标识丢失，且没有正常停服记录，无法核实剩余时长的旧租约保持冻结，主人可以主动退租或等到期后回收。未成交挂单下架，卖家可领回货物。永久产权和已成交运单不受影响。

协作存档采用第 3 版，旧版协作进度拒绝加载。主库保存系统启动标识和计时原点，到期库记录已确认的到期时间与待补写的救援贡献。两库均不可写时，专服暂停相关结算并重试。若此时进程异常退出，重启后按原计时补算。两库都未保存的击败贡献无法还原，仍在救援期内可再次击败野兽。

家园按星球记录改动，同星的玩家共用一份存档。只改背包、弹药和在线时长时按角色保存。家园无法读取时保留现场档案，角色可在主星登录。

同一进程内空服卸载不重置资源。专服重启后按种子重新生成公共地形、树木、矿物、怪物和站点，地面散落物与未结算的战斗现场不保留。H1、物品注入、训练、地貌覆盖和自动化使用独立测试环境。普通角色不会继承这些测试资产。

### 共享星球

C 位于银河中心，全星保护。A1、A2、B1 各有直达 C 的免费双向航班，资源星之间经 C 中转。按 **M** 可在任意位置浏览星图，登船需要本人处于星港 2.5 米内且无遮挡。专服按需开启目标 UE 世界，只有乘客换星。H1 仅在显式开发会话显示，正式航班无法前往。

换星沿用本机玩家凭据。背包、弹药、星币、技能、委托和待领掉落随玩家转移，箱子、设施、未决击败回执和暂停的加工计时留在原星球。工单交付预留跨星球生效。换星许可仅当次跳转有效，最多保留 60 秒。目标星站点就绪且双方核对天然地形后，专服才切换归属。同进程普通重登会撤销未提交的航班，提交前回到出发星，提交后回到目标星。重启后只恢复已提交地点。飞往私人星球时，登船时核验权限，抵达后在设施恢复完毕、扣费之前再次核验。

在星图比较木材产量、矿带、野外物种与本地收购。A1 初林和 A2 苔谷共用地貌，每株可采 5 份木材。苔谷只有荒原狼，营地每次收购 2 份石材，支付 2 星币。B1 铜丘有更丰富的天然铜矿和岩背狼，每株可采 3 份木材。公共商品在各星球都可交易。营地会列出异星收购价和地点，只能在收购星成交。

[构建和启动脚本](Scripts/workspace.py)通过 UE 导入正式数据表和缺失的星球宿主地图。导入前验证 CSV 与调参索引，已有地图不会跳过数据核对。打包前执行 `python Scripts/workspace.py data` 和只读校验 `python Scripts/workspace.py data --check`。本机验收运行 `python Tests/verify_journey.py --quick CharacterStore Freight Plaza HubProtection FieldProtection PlanetTravel FlightRecovery HomeTransfer QuestServer CatalogReject`。运行 `python Tests/verify_planets.py c800 c1000 c1200 c800-3141 c1000-3141 c1200-3141` 覆盖两组种子及三档主星和铜丘直径的往返。

**落地与探索**　玩家从本星台地的空闲安全点进入，战败后在本星复活。资源星台地中心周围 9 米保护落点、公共站和星港。离开保护区后可伐木、开采矿洞和进行 PvE，训练场可召唤讨伐目标。公共星球均禁止私人建造和放置箱子。

**野怪游荡**　资源星首位玩家落地后，[专用服](Source/GalaxyHavenServer/Private/Planet/GHWildPopulation.cpp)按当前星球种子锁定 **20～30 只**野怪的名额。荒原狼与岩背狼轮流分配，按天然栖息地在全球预留巢位。前 3～5 只优先分配到距台地中心 30～45 米的外围，第一只优先靠近地表通路。无合适位置时从全图补足。巢心相距至少 15 米。玩家接近后才复核实际地面和占用，初生实体相距至少 8 米，出生与复活避开台地、道路、洞口和河湖床。游荡与追击不得侵入公共航站保护区。多人接近同一巢位时共用同一只野怪。

F10 显示本机已接收数量、存活数和最近活兽距离。专服日志 `WildPopulation` 在分配巢位时记录已分配名额、当前实体数、倒地数、缺额和外围达成情况，`WildReject` 记录候选拒绝原因。加 `-GHTraceWildlife` 可查看出生、休眠、唤醒和移动轨迹。改数量上下限在下次建群生效。

**野外战斗**　靠近橙褐色野怪时，按 **X** 收起工具，锁定环视后轻点**左键**连击或长按蓄力。在 3.5 米内无遮挡的存活野怪中优先选择正面目标，夹角相符时取最近的一只，按下后锁定该目标，松开时再次检查距离和遮挡。没有可攻击的野怪时，仍可攻击营地的青绿色训练兽。荒原狼有 80 点生命，约 12 秒后刷新。岩背狼有 120 点生命，约 18 秒后刷新。野外击杀不计入营地狩猎委托，击杀者可在营地领取对应物种的个人掉落。

野怪在出生点附近游荡，发现 10 米内可见的玩家后以约 3.6 米/秒追击。进入 2.2 米后先预警 0.8 秒，再扑咬一次，随后休息 1.4 秒。荒原狼基础伤害为 12 点，岩背狼为 16 点，护甲减免 2 点。看到预警时可按 **Ctrl** 翻滚、拉开距离、躲到墙后，或在学会疾步后按 **L** 躲避。扑咬只会命中预警时锁定的玩家。

普通追击时，目标死亡、离线、距离超过 16 米、离巢超过 26 米或持续失去视线约 1.5 秒会结束追击。越过领地边界仍可贴身自卫。受到远射后，感知距离可临时扩大到 45 米。活体受困时按球面寻路，失去支撑时下落。倒地期满且附近有玩家时先尝试原巢，再检查 3 米和 8 米两圈邻点。临时占位保留巢心，地表失效或出现固定障碍时才重选领地。专用服每秒模拟 10 步，向所有客户端复制活动实体的位置、朝向、目标、行为、生命值和代次。客户端平滑显示移动并绘制血条和预警。

服务端通过 GameState 发布 26 颗公共导航节点和当前星球的[生成描述](Source/GalaxyHavenGameplay/Public/Planet/GHPlanetGeneration.h)。正式家园 H2、H3 和测试入口 H1 使用独立星位，A1 直接使用青森臂首站。描述包含星球编号、直径、地表种子、模板编号、配置摘要、地表生成器版本和候选序号。摘要只绑定星位、用途和地貌参数。加载半径随当前星图单独核对，调整加载范围不影响存档。当前地表版本为 14，星图版本为 2。调试覆盖只在发布新世界前生效。

三端读取同一份[星球模板表](GameData/World/PlanetTemplates.csv)，校验参与生成的字段并冻结参数。修改模板后按[数据导入流程](GameData/README.md#import)更新资产。专服从序号 0 依次[筛选候选](Source/GalaxyHavenGameplay/Private/Planet/GHHomeCandidate.cpp)，家园最多 8 次，资源星最多 12 次。先检查台地整地量，再生成水系、树群与资源星采集路线，最后用局部地表碰撞复核落点、[地基](Source/GalaxyHavenGameplay/Private/Building/GHHomeFootprint.cpp)、通路和岩壁。主星只校验公共广场、通路和站点，不生成矿洞。资源星和测试家园要求洞内试挖可触及至少 10 份铜矿和 10 份石材。专服直接复用首个合格候选的天然数据，撤下临时碰撞。构建时间计入 `select_ms`，专服的 `field_ms` 为 0。用尽候选则记录失败原因并停止生成。

客户端仅重建获选描述。专服在落地前分别比对完整描述、初始几何、矿带与材料探针、地标与路径、水系气候和交互树木。几何按 X、Y、Z 排序后的块键、空块或有表面标记、毫米精度顶点和三角形索引计算。材料探针只覆盖采样位置。任一项不一致都停止降落。校验通过后先同步地形与移除的树木，再同步建筑和复核安全落点。

#### 局部区块生成

[区块需求](Source/GalaxyHavenGameplay/Private/Planet/GHChunkStreaming.h)沿用游戏轴序。观察点从 UE 世界厘米转为星心局部米，球和包围盒查询直接传局部米。每块边长 24 米，单元向下取整归属一块，范围查询保留相切块。多个来源重叠时取最高优先级、最近距离并合并前方预测标记。按优先级截取到活跃、预加载、缓存三层，分别得到安装、准备和保留集合。缓存层不主动构网。

[候选检查](Source/GalaxyHavenGameplay/Private/Planet/GHHomeCandidate.cpp)用台地球形范围和通路包围盒收集必需块。候选、正式入场和施工刷新共用[按块生成](Source/GalaxyHavenGameplay/Private/Planet/GHHomeGeometry.cpp)。每块先用外扩一格的采样盒检查球壳、洞穴、平硐和施工记录。可能有表面时读取 27³ 个全局格点，外层只用于法线。确认无表面可撤下旧地形碰撞，不能据此判定角色可通行。生成失败时保留整批旧碰撞。

专服用本次笔刷和坍塌的最终格点预先构网，已有地形数据由整批任务共享。缺少受影响块时请求补齐并拒绝本笔施工。生成成功后再结算、写入改动并安装这批网格。客户端收到快照或增量时，只同步重建已经安装的受影响块，取消旧缓存和在途结果。远处改动留在会话数据中。

#### 首次降落与移动加载

[场景](Source/GalaxyHavenGameplay/Private/Planet/GHHomeStreaming.cpp)启动时先准备台地周围 48 米及恢复刚体和待复核地基需要的区块。专服按连接指定队友附近或台地的临时落地区域。双端从同一整厘米中心和 48 米半径算出有序块键。先核对天然几何，再同步地形和建筑，核对区域内最新几何与回填材料，最后由专服检查支撑、净空和占用。队友离开或落点不可用时换区域号回到台地，旧确认失效。

专服合并玩家需要的区块，客户端按本地角色加载。H1 的核心、活跃、预加载、缓存半径为 24、48、72、96 米，C、A1、A2 和 B1 为 48、96、144、192 米。每 0.15 秒更新常规需求，额外保护前方 0.3 秒的移动范围，预取前方 0.8 秒。实际[移动](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetMovement.cpp)前双端复查胶囊经过的完整范围，缺块时暂停并优先补齐。[复活与调试传送](Source/GalaxyHavenGameplay/Private/Planet/GHGroundTransfer.cpp)先请求目标地面，原角色保持原位。

每个场景同时只运行一个后台批次，最多 16 块。主线程每帧最多安装或释放 6 块，在块之间检查 2 毫秒预算。单次碰撞创建可能超时。移出缓存范围且没有临时需求的块可释放。空块单独记为已就绪，回收不改变地形修订或采集记录。关场直接丢弃该场景的任务接收端。

#### 施工与玩家建筑按需加载

[固定构件](Source/GalaxyHavenGameplay/Private/Building/GHBuildingState.cpp)和[树干](Source/GalaxyHavenGameplay/Private/Planet/GHHomeTrees.cpp)随已安装的必需区、核心区和活跃区启停。无地表网格的块也参与判断。长梁横跨多个块时只创建一份碰撞，最后一个覆盖块退出后才撤下。箱子和工坊通过[区域组件](Source/GalaxyHavenGameplay/Public/Planet/GHRegionPresence.h)订阅自身覆盖的区块，自行响应激活、停用与恢复。离场时关闭碰撞与外观，库存和工单留在原对象与玩家会话中。

施工前检查射线经过的区域和构件实际占地。组合蓝图展开后，每件中心都须在施工范围内。提示“施工区域正在加载”时，请等区块就绪后重新瞄准。专服在扣料前按笔刷与断裂的最终格点检查树根、地基及落石范围。替换地表碰撞后，按完整构件记录和接头求解支撑。已结算的地基复核可按编号重试，期间暂停冲突施工。

[物理接触区](Source/GalaxyHavenGameplay/Private/Planet/GHHomeContacts.cpp)随落石和残件移动，休眠时仍保留。首次释放和空服重开按组内各件覆盖范围准备碰撞。动态组、落石和建筑记录继续全量同步。

#### 分散探索与恢复

专服分别记录每个受控角色的需求。同一块按最高优先级加载一次，一人离开后，其他人和正在进行的操作仍可保留这块。客户端仅按本地角色、指定落点和现场交互加载。分块控制现场的生成与碰撞。地形和建筑分别按全星修订号同步，施工冲突按作用区域判断。

[野怪](Source/GalaxyHavenServer/Private/Planet/GHWildActivity.cpp)在巢心或休眠位置进入任一玩家的活跃圈时激活。两处均在所有玩家的预取圈外，且没有战斗、持续伤害或下落时，撤下实体。休眠保留位置、生命、代次、倒地和恢复计时。临时占位时等待，施工埋住原位置时重新找落脚点。唤醒不会重复开启击败奖励。

[AI 寻路](Source/GalaxyHavenServer/Private/AI/GHSurfacePath.cpp)只请求当前搜索需要的范围。脚下、视线、击退或搜索所需的碰撞尚未就绪时，保留目标并等待，缺块不计入失足或寻路受阻。AI 和施工申请的区块不会唤醒远处野怪。

并发施工按专服提交顺序处理。瞄准后若地形或建筑修订推进，专服检查[两份变更历史](Source/GalaxyHavenGameplay/Private/Planet/GHSiteHistory.cpp)。只要变更区域均与本次施工区域分离，就能继续复核。区域相交、范围不明、修订无效或超出历史窗口时须重新瞄准。已扣料的地基复核按原构件编号重试，待释放残件所需的接触区随待办一起保留。

在 [GHPlanetCatalog](Config/DefaultGame.ini) 的 `Planets` 中登记已有星位，选择模板、加载策略和可选的野外物种。未登记的节点只供导航。用 `python Scripts/workspace.py run multiplayer --planet B1 --seed 2026 --diameter 500` 直达铜丘。运行 `python Tests/verify_planets.py --restore` 检查 2026、3141 两组种子的三端地表、落点、群落、采集与重连，覆盖初林和铜丘的 400、500、600 米直径。

#### A1 初林资源星评估

在项目根目录启动一服双端，固定同一银河种子，分次修改直径比较 400、500、600 米的初林。

```powershell
python Scripts/workspace.py run multiplayer --planet A1 --seed 2026 --diameter 500
```

省略 `--diameter` 时，专服优先取目录的 `DefaultDiameterM`。未指定默认值时，按银河种子和星位在登记范围内取整米，最小值和最大值相同即可固定直径。`run play`、`run building` 和 `run server` 也接受这两项星球参数。直接启动专服可用 `-GHPlanet=A1 -GHPlanetDiameter=500`。C 允许 800～1200 米，H1 允许 180～240 米，A1、A2 和 B1 允许 400～600 米，均取整米。下局预设目标为 H1，独立于普通启动的 `DefaultId`。对比时一起记录候选序号，改直径可能改变首个合格候选。

**采集路线**　从台地出发，按左上指引转向河岸林或铜矿洞。星图列出两条路线的全长。可在设置的「营地与采集指引」中关闭地表提示。

- [河岸林](Source/GalaxyHavenGameplay/Private/Planet/GHResourcePlanner.cpp)在树木落位后沿气候网找路，避开河床、陡坡、树干和矿道。终点在河湖岸带，离台地至少 0.2 倍星球半径，路长最多 0.8 倍半径。相近路程优先选缓坡、厚土、湿润的林地。专服用角色胶囊和真实树干逐米复核通行，要求从终点能直接命中 4 米内至少一棵有支撑的树。指引显示 14 米内的余树数，初始至少两棵，随伐木和断根更新。
- 铜矿路线经过山口、洞口和洞底，沿途可在洞壁采矿。路线折线和林地树号计入初始地标校验。施工后指引仍按原路估算距离，玩家可自行开辟近路。

**评估记录**　当前以 1 米间距采样，按需生成边长 24 米的区块。工作区启动脚本默认给专服加 `-useperfthreads`。首次就绪耗时只覆盖当时需要的区块。旧版整球计时和当前联测脚本的统计限制见[星球验证记录](Tests/PlanetVerification.md#复跑)。

| 日志关键字 | 对比项 |
|---|---|
| `GalaxyHaven forest`、`GalaxyHaven route` | 专服按球网顶点分摊面积估算各生态带面积与每公顷树数。初林另记路线长度、附近树数、终点可直接命中的近树数及对应木材、洞内试挖量 |
| `GalaxyHaven planet perf select`、`field` | 专服候选筛选耗时，含被淘汰的候选。各端按获选描述创建天然数据的耗时另记，单位毫秒 |
| `GalaxyHaven planet perf scene` | 初次生成和空服重开分开记录。`living` 为全星存活树数，`trunks` 为当前驻留树干数。`scene_ms` 含异步排队、网格、校验和安装。`install_ms` 含地表组件与碰撞安装，`tree_ms` 为树干同步。当前与自启动以来峰值驻留内存按整个进程统计，单位 MiB |
| `GalaxyHaven planet perf update` | 按操作、修订、脏块、采样和移除树数记录专服提交或客户端应用耗时，单位毫秒 |
| `GalaxyHaven planet perf join` | 专服按连接记录控制器绑定至地形和建筑追平的毫秒数及上下行字节。`catchup_out_bytes` 为其中快照开始至追平的下行量，包含协议开销和同期其他复制 |

#### 土层、水系、气候与植被

H1 测试家园默认使用湿润地貌。用 `--planet H1 --planet-template Arid` 可切换干旱家园，客户端自动采用专服公布的模板。两种模板都保留台地、山口、薄岩壁和铜矿洞。

[土层与水系](Source/GalaxyHavenGameplay/Private/Planet/GHHomeClimate.cpp)共用 GameTools 球面三角网，家园使用 4 级，初林使用 6 级。每个候选按固定顺序生成，区块只读结果。台地、通路、薄壁和矿洞顶部留有保护带，范围覆盖土厚插值邻点、河湖和岸带。

1. 按模板初始土厚和真实最陡下降边搬运一轮表土。坡度超过 20% 才搬运，单次最多送出 2.5 米土厚，坡脚最多额外堆积 1.5 米。GameTools 按体积结算，之后把变化量量化到毫米。球面插值时地表与土厚一起升降。
2. 湿润家园和初林在保护区外选搬运后的最低点作为内流湖。逆序汇集各点产流量和分摊面积。达到模板成河阈值后，按相对水量和真实下游坡降计算河槽深度，交汇处取最大下切量。地表和土厚同时扣除实际下切量，表土耗尽后露出矿层或基岩。
3. 纬度和海拔影响气温。地形湿度指数使用累计汇水面积、本地面积和下切前的区域坡度，最多修正当地雨量项的三成，岸带再增湿。干旱模板仍搬运表土，湿度只取降雨，跳过排水和河湖生成。

[环境查询](Source/GalaxyHavenGameplay/Public/Planet/GHEnvironment.h)提供天然土厚、区域坡度、温湿度和河湖岸带权重。土层变化、坡度、湿度、流向、累计水量、汇水面积和河床形状参与双端摘要。挖填只改变会话密度和材料，区块重载、挖沟和筑坝都不会重排流域。

[客户端水面](Source/GalaxyHavenClient/Private/Planet/GHPlanetWater.cpp)在后台读取天然河段，按岸线裁出无碰撞网格，分帧安装。湖面到星心等距，交汇处共用水位，河面沿下游不升高。水位无法同时满足河床和岸顶约束时只显示湿河床，日志 `GalaxyHaven water` 的 `breaks` 记录中断段数。挖填后只复核受影响的水面片，隐藏被填埋或失去支承的三角形。单层水材质只负责显示，不参与游泳、浮力和施工判定。

[交互树](Source/GalaxyHavenGameplay/Private/Planet/GHHomeForest.cpp)避开预留区、河湖床、薄土和陡坡，检查根部土质与下方支撑。气温、湿度、土厚、区域坡度与根部实测坡度共同影响存活率。局部噪声形成连续林斑，岸带增湿只计一次。全星球按固定优先级筛选间距。家园最多 768 棵。初林偏好低海拔湿地，树木上限随面积增长，直径 400、500、600 米时分别为 910、1422、2048 棵。

树干参与角色、射线与建造碰撞。手持钻机对准树干，按一次左键采集一棵，湿润家园获得 4 份木材，干旱家园获得 3 份，初林获得 5 份。背包空间不足时保留树木。挖空树根或坍塌导致树木失去支撑时直接移除，不产出木材。已移除的编号随地形修订同步，本局重连和空服重开都不会复生。

[野怪生境](Source/GalaxyHavenServer/Private/AI/GHWildHabitat.cpp)先排除保护区、水床和落脚过陡的地面。专服按候选分摊面积、物种偏好与环境适宜度的乘积排列巢位。温和湿润、土厚坡缓的候选更容易入选。数量预算、休眠和激活时的碰撞复核独立于排名。

[林下装饰](Source/GalaxyHavenClient/Private/Planet/GHVegetation.cpp)由客户端根据实际地表、土厚、坡度、温湿度和周边存活树冠的遮阴摆放灌木、草、苔藓和碎石。草丛原型异步加载，按地表组件用 UE ISM 批量绘制，逐实例着色，从 33 米开始淡出，41 米剔除。程序化树冠和其他装饰继续按区域合并动态网格。砍树和挖填只重绘受影响的地块。`gh.GrassDensity` 取 0～1，默认 0.7，设为 0 关闭全部林下装饰。画质设置不改变交互树、碰撞和采集收益。

#### 地表操作

| 操作 | 效果 |
| --- | --- |
| WASD 或方向键 | 相对镜头在球面上移动，角色朝行进方向转身 |
| Shift / 空格 | 按住 Shift 快跑。按空格跳跃，空中松开再按可二段跳。脚下出现一圈金色光环，角色收身前空翻一周后展开。落地恢复跳跃次数 |
| 朝墙移动 | 贴近陡峭地形或固定构件时自动攀爬，持续前进可越过无遮挡的顶沿。松开方向停在墙上，往外移动松手下落 |
| 攀爬时按空格 | 朝墙移动时向上跳爬，松开方向或往外推时蹬墙跳离 |
| 移动鼠标 | 水平自由环视，俯仰限在向下 78° 至向上 70°，保持当地上方朝上 |
| 右键 | 近景持弓、枪械或试射枪时，默认按住进入过肩瞄准，可在设置中改为点击切换。持剑时按住防御。自由光标下手持地形工具或建造时，按住转动镜头，松开恢复光标。拖建中也能转镜 |
| 左键 | 使用手持物。环视时空手轻击三连，持剑连续短按接轻击、连续长按松开接重击，各四刀。持枪或长弓时可向光标处射击 |
| Ctrl | 站立着地时轻按翻滚一次，按住则每次冷却结束后继续翻滚，松开停止续滚。每次起步取当前移动方向，无方向输入时向镜头前方翻滚。建造时禁用翻滚 |
| C | 站立与蹲伏切换。冲刺达到速度后按 C 滑铲，结束保持蹲姿。蹲下时按空格尝试站起 |
| 滚轮 | 调整镜头距离。建造预览中按住 R 再滚动可调角度 |
| Shift + 滚轮 | 手持地形工具时，向上扩大半径、向下缩小，默认每档 0.5 米。填土铲和钻机分别记忆，钻机挖掘和开凿共用同一档 |
| V / Home | V 拉远到整星距离。Home 回到默认跟随距离与俯角，也可从全景返回角色 |
| Esc | 逐步取消当前操作。环视时先释放光标，点右上角「恢复环视」可继续环视。没有待取消的操作、面板或目标锁定时，按 Esc 打开游戏菜单，联机世界继续运行 |
| Tab 或 I | 打开或关闭随身背包，管理原料、装备和工具 |
| B | 开关建造面板，在「材料」查看方材库存，在「构件」选择零件和组合 |
| R / G / Alt | 方材和组合预览时，轻按 R 切换姿态，按住 G 移动鼠标调整抓取点，轻按 G 恢复自动抓取，Alt 复位朝向 |
| K / U / Q | 取出长剑 / 取出长弓 / 选择或切换战斗目标 |
| E / F | 在自己的箱子旁开箱 / 拾取附近可收纳的物品 |
| J / Z / L | 开关营地面板 / 切换位移技能 / 施放当前技能。近战普攻和蓄力共用左键 |
| H | 在已连接的营地旁展开个人机械独轮车，或在可站立处收起 |
| X | 收起手持装备。建造状态下仍保留绞盘解除操作 |
| M | 打开星图，选择当前星球返回角色，靠近星港后可乘免费航班 |

右上角“全景”进入独立观察模式，左键拖动转动星球，点击“继续行走”恢复之前的跟随机位。角色跟随时沿整条镜头臂做球形扫掠，遇到墙面或地形会收近镜头，解除遮挡后平滑拉远。8.5 米是近景交互距离。整星返回时，等镜头回到近景后再按右键瞄准。环视和光标模式保持同一肩侧视点，开关背包时不会横移。贴近人物时会隐藏自身模型，拉远后恢复。拉远观察不扩大施工权限。

[地表角色](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp)沿用 UE 的角色预测、服务端校正和模拟代理复制。[移动组件](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetMovement.cpp)在服务端和自主代理的每个移动步按位置更新重力，快跑、瞄准、翻滚和蹲伏意图随移动指令发送。服务端与本地预测都根据地面和速度计算滑铲。翻滚约 0.46 秒，滑铲约 0.62 秒，共享 0.9 秒起动间隔。翻滚进度 12% 至 82% 期间和疾步期间能躲避训练兽的反击，滑铲不免伤。其他玩家的角色接收 UE 复制的重力方向。

[地表视图](Source/GalaxyHavenClient/Private/UI/Surface/SGHPlanetView.cpp)协调角色移动、输入与模型更新。[相机控制器](Source/GalaxyHavenClient/Private/Camera/GHCamera.h)复用一台 UE 相机，在[地表跟随](Source/GalaxyHavenClient/Private/Camera/GHFollowCamera.cpp)和[星球全景](Source/GalaxyHavenClient/Private/Camera/GHOrbitCamera.cpp)之间切换，退出时恢复接管前的设置。[地表输入](Source/GalaxyHavenClient/Private/Planet/GHPlanetCamera.cpp)传入目标与后坐力。[地表取点](Source/GalaxyHavenClient/Private/Planet/GHSurfaceTarget.cpp)处理钻探和填土。[建造预览](Source/GalaxyHavenClient/Private/Building/GHBuildToolPreview.cpp)沿用跟随镜头，[拖建](Source/GalaxyHavenClient/Private/Planet/GHBuildViewInput.cpp)根据当前投影换算鼠标位移，单独转镜不会扩大拖建范围。

运行 `python Scripts/workspace.py build editor` 后，用 `python Tests/verify_journey.py --quick --max-fps 60 Traversal UnifiedGUI ArcheryInput PlacementInput Terrain PlayerSettings DebugLocal` 检查相机。覆盖球面朝向、方形视口全景、仰视拉远碰撞、远景回切瞄准、外部切镜、拖建转镜、取点及视野设置。

[角色外观](Source/GalaxyHavenClient/Private/Planet/GHExplorerSuit.cpp)使用 [A6 绿衣旅人](Content/Characters/A6)（Nilo AI，[署名和改动说明](ThirdPartyNotices.txt)）。网格按 Quinn Simple 的骨骼层级和参考姿势重新蒙皮，沿用 `SK_Mannequin`、`ABP_Unarmed` 和现有装备握点。腰包和短剑属于外观网格。构建编辑器或游戏时，`Scripts/workspace.py` 从本地 UE 的 `Templates/TemplateResources/High/Characters` 准备模板骨架和动画。生成的 `Content/Characters/Mannequins` 不提交 Git。新工作树先执行 `python Scripts/workspace.py build editor`。

### 玩家设置

在地表环视时先按 **Esc** 释放光标，退出其他操作后再按 **Esc** 打开游戏菜单，选择「设置」。左侧有游戏、操作、按键绑定、建造和界面五页。调整后立即应用，滑块松手时自动保存。点「恢复」只恢复当前一项，「恢复本页默认」仅清空本页的个人修改。界面语言覆盖菜单、设置和部分玩法界面。

- 按键支持主键、备用键、鼠标和组合键。点击键位开始录入，退格清空，Esc 取消。改绑或恢复单项默认键位发生冲突时，可以替换或取消。同一键在不同场景下的共享动作一起改绑。修饰键参与组合键时，单按翻滚、复位朝向和切换快跑在松键时生效，命中组合键则跳过单键动作。按住快跑仍从按下时生效。在地表环视时按 **Esc** 释放光标，点击右上角的“恢复环视”重新进入环视。
- 鼠标侧键可开关背包。按键录入期间滚轮用于改绑。施工时按住 **R** 优先调角，拖建和拖放期间保留原有手势，空闲时滚轮优先执行已绑定的操作。连续切换快捷组合后退出，会恢复首次进入时的镜头模式。
- 建材丢下数量框失去焦点后仍可用 **Esc** 取消。背包和建材仓分别显示各自的丢下失败提示，切页后仍能收到尚未读取的结果。
- **Alt** 复位朝向，保留抓取点。工具栏的「复位朝向与抓取点」同时重置两项。旋转方向和快捷键可在设置中更改。
- 个人覆盖值保存在 `Saved/Config/<平台>/PlayerSettings-Client1.ini`。本机联机启动器给第二个客户端传入 `-GHSecondPlayer`，使用 `PlayerSettings-Client2.ini`。未覆盖的调参项跟随项目默认配置和当前调试值。F10 开发调参和仓库默认值仍然独立管理。
- 开发时在 `Source/GalaxyHavenClient/Private/Settings/GHOptions.inl` 注册选项，界面和持久化共用注册表。第八列与第九列只允许一个默认值来源。独立偏好填数值和 `Invalid`，跟随调参的偏好填 `NullOpt` 和来源参数。消费处读取本地玩家子系统的 `Get` 或 `On`。动作在 `GHPlayerSettings.cpp` 的 `Actions()` 登记。
- 运行 `python Tests/verify_journey.py PlayerSettings` 验证一服双端并重新启动。自动化使用独立的临时配置，不触碰玩家存档。

### 角色动作与现场调参

每次接管角色更新控制代次，复活只更新生命代次。[角色操作授权](Source/GalaxyHavenGameplay/Public/Action/GHActorIntent.h)沿用 UE 的控制关系。角色组件只传控制与生命代次，控制器请求另带原角色。专服受理时将原意图和会话绑定保存为 `FGHActorAuthority`，排队、回调和提交时沿用。纯背包整理仍只检查库存。调试指令绑定选中的角色。

家园、星港、市场、农场和协作共用控制器校验。候船和建门离开网络分发后才开星，开星后重查槽位、产权和报价。续航只向原会话扣油，换绑后自动结束原航程。已提交的收益和回执留在原会话，个人提示只对发起时的角色、控制代次和生命有效。

营地每次打开时只创建当前角色的操作控件，关闭、换控或复活后移除整组控件。已排队的点击和星图确认仍须核对原操作者，即使报价相同也不能跨角色执行。施工和地形编辑在生成临时实体、查询材料预留后复核角色、会话、动作和家园权限。撤权或租期届满时撤销临时实体，不扣料、不发布场景变更。

移动输入、确认和校正都携带原移动步的控制与生命代次。客户端先校验代次，再交给 UE 确认预测步、修正位置和攀附方向。时间戳相同也不能跨代使用。疾步、翻滚和滑铲先补算上一招，若结算中换控或倒地则停止，不再消耗体力或启动位移。

**角色装配**　`AGHPlanetCharacter` 提供球面移动、动作、手持与穿戴、生命和体力。玩家出生使用 `AGHExplorerCharacter`，在构造时增加远程武器、坐骑、反重力、建造、绞盘和地形工具。专服和客户端由同一角色类创建相同的默认子对象。按实际组件判断操作是否可用，换控、复活和重绑只更新状态。

农工按工单挂接工作行为，与玩家使用同一个开工和收取入口。距离按执行者计算，库存和产出归雇主。主星服务人员随站点配置，按 E 和快捷键共用业务面板。训练兽和野兽保留各自的移动与行为，生命换代由兽类基类处理，伤害与人形角色共用 GameTools 的接触结算。

玩家和试验场守卫共用疾步、近战、格挡、命中与伤害结算。玩家从技能簿和任务熟练度取得参数，守卫在专服按需搭配装备与疾步。`MeleeEntry` 默认为剑，`DashSkill` 设为 0 即可仅使用近战。`WearEntries` 默认只穿护甲，空数组表示不穿戴。守卫使用玩家的穿戴规则一次试装整套配置，成功后才应用外观与防护，无需玩家背包或存档。守卫在星球切平面转向，按当前武器的实际攻击范围决定是否出手。守卫优先防御距离和视线允许、最早命中的扑咬。持剑时收招后复核本轮预警，空手时可在打断窗口用疾步闪避，施放成功才转身背离来敌。疾步共用 GameTools 施放检查和 GAS 提交，每个角色独立扣体力、计冷却。普通农工不自动获得战斗能力。

训练兽和野兽复核反击目标，追击、预警和编组许可随目标换控或复活失效。在途箭与持续伤害保留原来源。换星、断线或原地换绑时，先结清严格早于当前毫秒的毒伤与燃烧，再保存并解绑。同刻及后续跳点取消。守卫击杀不会把掉落转给旁人，满足条件的玩家仍可获得助攻进度。击败序号按世界去重后再抽取，已确认的补发资格和已抽出的物品随角色在帧末保存。存档成功后，换星或重启仍按原有资格补发，不计入后来接取的委托。

已生效的命中仍对旁观者可见。准星提示按角色和代次合并，只能消费一次。释放视角时清除旧闪烁，换控或复活后不重播上一轮的镜震、飘字与过远提示。

每次换控都清除旧按压、手持预测、闪避缓存和施工地形回执。换人另清施工冷却。弓枪收到本次接管或复活的专服冷却终点后恢复预测。倒地换人按新技能簿恢复能力，复活前禁止施放。

操作者接收控制代次和会话绑定编号。同一会话重新接管时，已提交的业务回执仍可送达和重放，等待与提示只对当前代次最后一次请求生效。换绑才作废旧会话的代工票、业务回执、市场与协作数据。旧请求即使资产版本一致也不能成交。

同一角色原地换绑时，专服释放搬运和绞盘，按新背包恢复穿戴、箭量与仍持有的武器，按技能簿增删能力。保留生命、共有技能和翻滚滑铲的剩余冷却，飞行中的驾驶员转入受控降落。更新此版本时需同步重建客户端和专服。

[姿态选择](Source/GalaxyHavenClient/Private/Animation/GHPoseResolver.cpp)先确定移动、骑乘或翻滚，再选择上身战斗、工具、手势和搬运。连招按真实起招实例衔接，举盾和双段从服务端启动快照取时间窗。伤害、地形和交易仍由专服提交。营地采木和采矿、制作、开工、建厂与领取成功后才发短手势。机器在还有人加工时持续运转，离开设施不打断已开的工单。晚加入只恢复公开运转状态。

设置 `UE_ROOT`，将本机已授权的工作动作包放在平级 `data/TheImmersiveTemplate`，近战包放在 `data/BasicMultiplayerMeleeComb`。新工作树先构建编辑器，再按需运行以下命令。脚本使用独立临时工程，输出到本地 `Content/Characters/Mannequins/Anims/Construction` 和 `Combat`，检查结果写到 `Saved/Logs/GHAnimationBake.json`。资源清单修改后用 `--write-map` 刷新客户端映射并重新构建。

~~~powershell
python Scripts/prepare_work_animations.py --check
python Scripts/prepare_work_animations.py
python Tests/test_animation_catalog.py
~~~

[动作清单](Scripts/animations.json)收录四段工作片、四段空手近战候选和四段方向受击。空手第三段原片是踢技，第三击使用程序拳。四段受击取自本地 BasicMultiplayerMeleeComb 中标记的 HitReact_Front、Back、Left、Right，仅叠加相对首帧的上身旋转。需要单独重建时可运行 `python Scripts/prepare_work_animations.py --only HitFront HitBack HitLeft HitRight`。缺少可选序列时逐个回退，翻滚和出拳有程序动作，拾放、搬运和操作保留基础姿态。图形端仍需 Quinn 和基础动画蓝图。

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

拾取地面物品或放置方材成功后，两端播放对应动作。预览方材和组合时，角色双手做搬运姿势，退出预览时收手。搬运不生成额外物品。翻滚只改变骨骼姿态，位移仍由角色移动组件处理。

在种子 2026 的新空服上用两个客户端同时执行 `Automation RunTests GalaxyHaven.Network.WorkPose`，检查扔出再拾取一份木材、预览并放置一件方材时的手部位置、库存恢复及两端结果。另开新会话运行 `GalaxyHaven.Network.ToolPose` 和 `GalaxyHaven.Network.Traversal` 检查工具动作和翻滚。

### 手持装备和使用动画

[装备组件](Source/GalaxyHavenGameplay/Private/Planet/GHEquipment.cpp)保存当前手持物、动作开始时间和命中目标。角色保留换装、地形和建造请求的可靠通道。操作端在提交有效预览时立即起手，服务端确认成功后复制动作给旁观者。被拒绝的请求可能在本人屏幕上挥空，其他玩家不会看到命中动作。短时间内重复点击可共用一次挥动，射击可从举枪姿势继续后坐。动作不改变施工间隔、库存或伤害结算时机。

[客户端骨骼动画](Source/GalaxyHavenClient/Private/Planet/GHToolPose.cpp)沿用行走和下蹲姿态，在上半身叠加双手铲土、钻进和试射。握点跟随右手，左手负责托举或配重。手臂按当前骨长求解，朝向以角色的当地水平面为准。翻滚、滑铲、收起或换装都会打断动作。

在种子 2026 的新空服上，用一个客户端执行 `Automation RunTests GalaxyHaven.Network.ToolPose`，检查铲土、钻进和试射时的手腕位移、臂长、钻头转动及收起中断。加 `-ToolFrames -UseFixedTimeStep -FPS=30` 可在 `Saved/Screenshots/WindowsEditor` 记录侧面演示帧。该测试只驱动动作，实际鼠标请求、远端试射和移动打断分别由双客户端的 `Terrain`、`FieldPack` 和 `Traversal` 验证。

### 联机地形改造

角色初始空手。按 **Tab**，在「工具」中选填土铲、钻机或试射枪。当前手持物和左键动作显示在右上角，其他玩家也能看见手持模型。每次只能手持一件物品。空手时左键不会施工。试射枪可破坏已建方材，按 **R** 切换单发与炮击。按 **X** 收起装备，选择建筑构件也会自动收起。拖泥土到地面会装备填土铲并回填一次。

手持地形工具时，俯视会抬高跟随镜头，留出人物前方的地面。环视时按屏幕中心实际命中处瞄准，向前推鼠标可把落点推远，接近水平时上下移动会放慢。按 **Esc** 释放光标后从原准星继续选点。自由光标下，左键单击施工，按住右键转动镜头。滚轮调镜头远近，**Shift + 滚轮** 单独调半径。镜头拉远后高亮在屏幕上会变小，实际施工半径保持不变。

白点是锁定的命中点，旁边显示地表材料、施工半径及角色到命中点的距离。高亮来自可见地表与球形或胶囊形笔刷的交集，金色代表挖掘或开凿，青色代表填充。目标超过角色 12 米、有遮挡或填土会覆盖角色等物体时显示红色，不能施工。对准天空时没有地表高亮。

| 工具 | 操作 |
| --- | --- |
| 填土铲 | 正式家园回填先扣泥土，再扣石材。资源星和 H1 不扣料。默认半径 1.5 米，可调 1～3 米。避开角色、建筑和落石。 |
| 钻机 | 对地面挖去球形区域，正对陡壁时沿瞄准方向开凿 5 米。两种方式共用当前半径，默认 1.5 米，可调 1～3 米。长按左键连续作业。对准方材时按地形半径的 40% 切削，切削半径限制在 20～100 cm。 |

**观察坍塌**　找一块平地，装备填土铲，对准隆起的顶部连续堆出一根岩柱。退到侧面，用钻机横向切穿柱腰。若边缘仍有连接，用钻机切掉剩余连接。上半段会向球心掉落，碰到斜坡后可能翻滚。普通短隧道周围的岩层可以分担重量，不一定会塌。

[施工请求](Source/GalaxyHavenGameplay/Private/Planet/GHTerrainToolComponent.cpp)保存瞄准时的工具、半径档位、射线、命中位置、目标及现场修订。建造和地形各自连续编号，专服各保留最近 64 笔回执。相同请求返回首次结果，同号异内容、跳号或过期号均拒绝。[地形裁决](Source/GalaxyHavenServer/Private/Planet/GHTerrainAuthority.cpp)在冷却期间拒绝的操作，冷却结束后重发原号仍返回原结果。挖填和建造共用[区域冲突检查](#分散探索与恢复)。两人同时瞄准同一块矿石，第一笔成功后，另一人须重新瞄准。

预览和专服提交均保护资源星与正式家园的落地台地。仅资源星额外保护训练场周围 5 米，专服还会检查坍塌后的实际影响范围。专服复核装备、工具参数、库存、遮挡和距离，填土另查所有玩家、落石和建筑。远景射线沿原方向从命中点前方最多 20 厘米处发出，地表命中偏移超过 2 厘米就拒绝施工。每名角色的施工冷却默认为 0.1 秒。专服先试算切口和断裂并准备落石，再结算采集。库存拒绝或落石生成失败时，丢弃本次试算。

[地形同步](Source/GalaxyHavenGameplay/Private/Planet/GHTerrainSync.cpp)按连接发送快照和增量，每页最多 1024 个采样点，包含坐标、最终密度和回填材料。中间页只确认收件，末页校验通过后统一替换碰撞。缺页或基线不符时重新获取快照。在途版本保持不变，期间施工按采样点合并到下一批。服务端日志可查 `GalaxyHaven terrain committed`，客户端可查 `GalaxyHaven terrain applied`。

晚加入的玩家先核对指定区域的天然几何、材料、地标和生态。每个连接独立固定本次地形和下一笔[建筑](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSync.cpp)数据，确认地形后才发送带有对应地形修订的建筑页。收件确认与碰撞就绪分开，避免等待已经在后续版本被移除的残件。客户端与专服需同步更新。[DefaultGame.ini](Config/DefaultGame.ini) 的 `ProjectVersion` 为 UE 项目版本。除引擎网络握手外，登录还核对物品目录版本，降落前再核对星球生成描述和现场摘要。

客户端核对指定区块内的地表、树干和固定构件，以及全局落石与残件组的碰撞，再回报区域号、两项修订和[现场摘要](Source/GalaxyHavenGameplay/Private/Planet/GHLandingCollision.cpp)。实时刚体姿态不参与摘要。[落地组件](Source/GalaxyHavenGameplay/Private/Galaxy/GHPlanetLanding.cpp)确认现场仍是这一版且地基复核已完成，[专服](Source/GalaxyHavenServer/Private/Players/GHPlayerAuthority.cpp)再核对角色归属和访问权，选择安全落点。天然地形核验前沿用航班期限，无票登录限时 60 秒。航费与目的地提交后重新计时 60 秒，专服仅在期限内收到首批快照的新分页回执或首次现场确认时续时 60 秒。同步停滞或安全落点持续被占用时断开连接，重登恢复已提交的地点，不重复收取航费。

[星球实例](Source/GalaxyHavenGameplay/Public/Planet/GHPlanetInstance.h)随 GameState 存在。角色移动、攻击、建造、AI 与镜头共用[星球坐标](Source/GalaxyHavenGameplay/Public/Planet/GHPlanetFrame.h)，地表采样用星心局部米，UE 碰撞用世界厘米。角色预测和重力复制仍由 CharacterMovement 执行，野怪寻路的切面投影复用 GameTools。实例关联本星球的地形、植被和建筑，专服管理野怪群。

最后一名玩家断开后，专服在下一帧确认空服并卸载[场景](Source/GalaxyHavenGameplay/Private/Planet/GHHomeScene.cpp)。[会话状态](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetInstance.cpp)保留采样改动、回填材料、树号、建筑断口、待复核地基、落石和残件的运动状态。野怪转入休眠，清理旧玩家目标及寻路任务，保留巢位和本次生命。再次进入时从这些记录重建现场。关闭星图不会卸载场景。专服重启时按种子恢复公共地形与资源，玩家进度单独读档。

[地表着色](Source/GalaxyHavenClient/Private/Planet/GHPlanetMesh.cpp)根据实体材料、当地径向坡度、土厚和湿度混合草皮、裸土、湿泥与岩壁，铜铁矿带保留独立颜色。地表和[远景外壳](Source/GalaxyHavenClient/Private/Planet/GHPlanetShell.cpp)共用以星心为原点的 `WorldAlignedTexture` 三向投影与场景方向光。动态网格保留 `NoTangents`，未使用法线贴图。粗面中心高差超过 0.5 米时补一个采样点，保留公共边。近景覆盖后再撤下对应粗面，回收时保留旧面到替换网格就绪。

[地形高亮](Source/GalaxyHavenClient/Private/Planet/GHBrushTarget.cpp)只写本地近景地表共享的动态材质实例，沿用服务端笔刷的半径和长度。边缘经过 1 米网格的密度插值，实际坑沿和后续坍塌可能与笔刷轮廓略有差异。在新空服运行单客户端 `GalaxyHaven.Network.BrushTarget` 检查解锁保留落点、滚轮缩放、半径边界、远景施工及采样结果。附加 `-HomeScreenshots` 可查看坡面与坑沿截图。

地表、水面、植被材质和草丛原型保存在 [Terrain](Content/GalaxyHaven/Terrain)。修改[生成脚本](Scripts/create_terrain_material.py)后，在 Windows 上用 `UnrealEditor-Cmd.exe` 打开项目，附加 `-EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities,GeometryScripting -AllowCommandletRendering -RenderOffscreen -d3d11 -run=pythonscript -script="<脚本绝对路径>"` 重新生成。

[天然采样](Source/GalaxyHavenGameplay/Private/Planet/GHInitialTerrain.cpp)在星球局部米制空间中计算。[地貌](Source/GalaxyHavenGameplay/Private/Planet/GHLandform.cpp)按基准球三维位置采样 FastNoiseLite。低频区域权重决定平原、盆地和山地，fBm 形成缓坡，Ridged 在山地生成连续脊线。气候粗网使用基础高度，按顶点顺序把毫米高程写入环境摘要。`capped_pct` 按顶点分摊面积统计搬运后、下切前达到模板高差上限或下限的面积占比。现场与远景按同一方向补细节，细节在河床和通路淡出。

[地标布局](Source/GalaxyHavenGameplay/Private/Planet/GHHomeLayout.cpp)用 GameTools 球面坡度估算台地整地量，让最陡下坡朝向台地外侧。台地核心按切平面整平，外围逐渐贴回天然地势。山脊沿球面短弧连接，山口取两侧较低处。地表、地标和洞顶塑形共用高差上限，天然高程与密度按毫米取整。

[矿洞](Source/GalaxyHavenGameplay/Private/Planet/GHHomeCaves.cpp)沿缓降地板弯曲，按局部半径抬高轴心，洞口与末端保留模板半径。后段尝试接入球形洞厅和一条短支洞。与台地、近路薄壁或必经地板冲突时舍弃对应扩展。每段按两端较大半径和 1.75 米插值带计算影响范围。区块筛选、密度采样和专服现场复核共用这些洞段，河湖和土层搬运避开洞顶投影。

[会话编辑](Source/GalaxyHavenGameplay/Private/Planet/GHHomeTerrain.cpp)优先读取稀疏改动。天然洞穴和施工共用 1.75 米插值带。只有在实体与空气之间转换的采样点才结算材料。[角色](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp)校验命中、距离、遮挡和填土安全范围。[网格生成](Source/GalaxyHavenGameplay/Private/Planet/GHHomeGeometry.cpp)以 1 米间距分块运行 Marching Cubes，在区块外多采样一层并转为 UE 厘米坐标。[客户端](Source/GalaxyHavenClient/Private/Planet/GHPlanetMesh.cpp)按温湿度、地表材料、坡度和光照着色。蓝绿色勾勒河床和湖盆。

[地表场景](Source/GalaxyHavenGameplay/Private/Planet/GHHomeScene.cpp)由各端的 `UGHPlanetInstance::Open()` 按需创建。后台构建初始网格，游戏线程安装碰撞。每次施工只重建受影响的 24 米区块及共享边界，包含计算法线所需的邻域。地表更新后强制角色复查脚下碰撞。

[岩层支撑](Source/GalaxyHavenGameplay/Private/Planet/GHHomeSupport.cpp)采用局部静力近似。在切口外围 8 米内按六个面的连接传递自重和弯矩。每轮同时断开超载截面，再分配剩余载荷，直到稳定。当前密度为 2600 kg/m³，重力加速度为 9.8 m/s²，等效强度为 4 MPa。

从切口和断面相邻的实体同时向外搜索，跨区块合并相连区域，保留其中体积最大的主体。其余部分按面连通拆成各轴最长 6 米的[岩块](Source/GalaxyHavenGameplay/Private/Planet/GHFallenRock.cpp)。专服同步形状和脱落时的地形修订。客户端在对应地面安装后才启用组合盒碰撞，运动使用 UE 刚体复制。钻机可再次分割落石，分割只改变刚体和地形修订，不重复产矿。

[地基复核](Source/GalaxyHavenGameplay/Private/Building/GHModuleGround.cpp)按最终变化点周围的八个网格单元筛选受影响的方材，在新地表上重查剩余实体的接触。失稳沿[建筑支撑图](Source/GalaxyHavenGameplay/Private/Building/GHBuildingPhysics.cpp)跨区块传播，既有断口保留。若本次结构提交失败，专服记录构件编号并定时重试，完成前暂停新的施工和落地。

#### 自由建造与拆除

1. **在营地备料**　按 **J**，选择方材材质、长度、数量，确认批量加工。普通开局的 5 份木材够加工 1 根 1 m 木方，4 m 需要 20 份。成品进入个人随身建材仓。全物品测试开局已发满方材，可直接选件。
2. **按 B 选零件**　「材料」显示随身建材仓。「构件」提供 20 × 20 cm 方材、预设组合和本机保存的设计。方材有 20、100、200、400 cm 四档长度。右键换材质，左键开始预览，也可以拖到快捷栏。自动选料只使用当前材质。
3. **找落点**　以进入施工时的角色位置为中心，[施工范围](Source/GalaxyHavenGameplay/Private/Building/GHConstructionComponent.cpp)默认半径 200 米。对准地面或已有方材的实面。轻按 **R** 换姿态，按住 **R** 横移鼠标或滚动滚轮，每档 15°，加 **Shift** 微调至每档 1°。沿杆每 20 cm 可拼接。自动居中时抓取点可以落在两格之间。按住 **G** 从实际抓取点拖动，靠近合法格心时吸附。局部交叠可以形成支撑，只碰棱角或悬空起步无法获得支撑。
4. **成批放置**　按线、面或体拖出范围，体模式可以指定层数。预览显示跳过的位置和本次用量。每个组合整组检查，普通占位冲突跳过该组，缺料在下一件或组前停止。组合拖建出现超载或现场未就绪时整笔拒绝。按住右键转镜，按 **Esc** 取消尚未提交的操作。
5. **做斜撑和补件**　两点方式先指定一端，再选另一端。系统按实际跨度计算长度，端面始终垂直于方材轴线。长跨度可拼接，确认前可改接缝或单段材质。手动平截每次调整 20 cm。切下的余料损耗，不进背包。
6. **组合与拆改**　框选保存组合，放置时只为新增成员扣料。新增或移位引发超载时需先补支撑。现场截短时选择保留端，原编号与保留部分损伤不变。拆除按剩余体积返还原料，小数累计，背包容量不足则保留原件。拆改和破坏可能导致失稳，完好连接的构件成组掉落，强撞可再次断裂。

建造预览与专服共享[施工计划](Source/GalaxyHavenGameplay/Private/Building/GHConstructionPreview.cpp)。现场构件和同步快照共用 [FPieceState](Source/GalaxyHavenGameplay/Public/Building/GHHomeBuilding.h) 的字段定义。快照独立保存发布时的数据和修订号，刚体和运动状态留在现场。[专服裁决](Source/GalaxyHavenServer/Private/Building/GHBuildAuthority.cpp)重新检测射线、库存和场景版本，复核通过后统一提交几何和用料。个人组合库只接收当前格式。旧设计需重新搭建。

#### 建造验证

P10 的[组合试算](Source/GalaxyHavenGameplay/Private/Building/GHConstructionPlan.cpp)按现场、已报价成员和本组的顺序读构件，复用[首次写入时复制](Source/GalaxyHavenGameplay/Private/Building/GHSupportIndex.cpp)的暂存机制。全新组只在邻域查重和补接头，移位保留旧连接复核。[空间索引](Source/GalaxyHavenGameplay/Private/Building/GHBuildingGrid.cpp)单独维护固定件和仍被引用的历史支点。[承载结算](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)仍沿支撑关系双向扩展，按原顺序逐组报价，专服一次提交。P10 已实现，待统一验证。

[单件几何](Source/GalaxyHavenGameplay/Private/Building/GHBuildGeometry.cpp)由 `FPartGeometry` 统一读取。完整件按规格生成一个局部盒，钻孔后按原顺序读取剩余盒。空间筛选保留钻孔前的范围，命中、碰撞、体积和接地按实际余料计算。[接面计算](Source/GalaxyHavenGameplay/Private/Building/GHStockContacts.cpp)保留原材面号和断口顺序，向承载结算提供未断接面的面积与中心。

已登记的个人蓝图保留[只读设计与布局索引](Source/GalaxyHavenGameplay/Private/Building/GHBlueprintLayout.cpp)。重复预览和拖建复用父组映射、相对位姿与内部接触候选。每组独立分配编号，接地、实际接头、库存与承载按当前现场复核。改动一组不会写回模板或其他实例。

[客户端固定构件显示](Source/GalaxyHavenClient/Private/Building/GHBuildingBatches.cpp)按受影响的批次更新。近景每 32 个槽位一批，复用标准方块网格，钻损件按剩余实体单独显示。远处未加载碰撞的固定件每 256 个槽位一批，按剩余盒绘制简模。脱落件跟随运动刚体，预览独立绘制。P8 的性能基线仍待统一验证。

开发自动化构建可用 `GH_VOXEL_COMPARE=1` 开启[单件钻孔对照](Source/GalaxyHavenGameplay/Private/Building/GHVoxelDrill.cpp)。能精确落在 5 cm 网格上的构件临时转成材料格，按同一刀盒切削，再回盒与原结果比较。正式施工、碰撞和同步仍使用原规格与有序余盒，保留 128 盒上限。默认关闭，实际收益待测。

[承载结算](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)在同一世界的游戏线程复用最近一次支撑图。P9 的[接头缓存](Source/GalaxyHavenGameplay/Private/Building/GHJointCache.h)按实际姿态、规格和钻损状态识别构件变化，局部断口只使对应构件对失效。每次仍按当前地锚、自重、倍率和有效接头求解。预览只判断首轮，施工保留每轮撤锚、断边和脱落组。开发自动化构建可用 `GH_NO_JOINT_CACHE=1` 单独关闭接头复用，或用 `GH_SUPPORT_COMPARE=1` 复算命中结果并对照支撑分支。P9 已实现，待统一验证。

建造回归使用两仓同名的 [building-p10 基线](Tests/BuildingBaseline.md)。通过 `--build-baseline` 记录实验开关、裁决、库存、结构变化与分段耗时，用 [building_baseline.py](Tests/building_baseline.py) 离线比较两轮结果。功能验收与已知限制见[建造联测记录](Tests/BuildingVerification.md)。

在项目根目录执行以下命令。使用当前 Editor 构建启动独立专用服和客户端。完整用例及断言见 [journey_building.py](Tests/journey_building.py)。

~~~powershell
python -B Scripts/workspace.py build editor
python -B Scripts/workspace.py data --check
python -B Tests/verify_journey.py BuildingServer FacilityServer Mill HomeReopen
python -B Tests/verify_journey.py PlayerSettings Hotbar FieldPack BlueprintLibrary PlacementInput ContinuousPlacement BatchPlacement
python -B Tests/verify_journey.py UnifiedGUI UnifiedRace StockHouse StockHouseFull StockHouseCraft StockGroup128 StockGroup129 StockGroup StockEdit StockFall
python -B Tests/verify_journey.py StockHouse StockEdit StockGroup StockFall --lag-ms 60 --build-traffic
~~~

StockHouse 检查普通开局两人各自在工作台加工并接力拖建。StockHouseFull 预置成品，检查复用 14 件窗框、两名角色实际进门、上楼和返回，再由第二人拆补门楣。StockHouseCraft 从普通初始库存采集加工同一座房屋，测试档位将单次采木量调到 400 份、刷新间隔调到 0.5 秒，游戏默认采集参数保持不变。StockEdit 检查截短、返料和回执。StockGroup128、StockGroup129、StockGroup 分别检查 128、129、144 件跨页整组放置，StockFall 检查失稳和撞击。UnifiedRace 检查同时抢建、回执重放及快照恢复。

### 公共营地与个人工单

靠近固定公共服务站按 **J**。站点位置由地形生成确定，所有玩家共用服务，背包、委托和学会的技能各自独立。服务操作需要在范围内且无遮挡，离开后不能远程交易。公共主星提供技能教学，资源星训练场提供讨伐。正式家园支持私人建造与加工，营地点位采集仅供 H1 联调。

1. **采集与制作**　H1 采金属得到 3 份，采木得到 1 份。点位耗尽后约 5 秒恢复，只有采集成功者入包。营地的锯木设施可随时使用，开工扣 2 木，约 3 秒后领 1 木板。缺料时不能开工，背包装不下成品或退料时暂时不能领取。腾出空间后可按原工单领取。用 1 木板和 1 金属制作勘探背包。基础背包有 33 格，穿上后可用 35 格，卸下时需腾出足够空间放回旧物品。营地穿脱与背包拖拽换装都只更新库存和格位版本，不消耗任务日志额度。
2. **自建锯木厂（家园）**　先用方材铺一块水平、连续、有支撑的台面。例如将七根 2 m 木方横向并排铺平。站在 6 米内能看见台面的位置，按 **J** 花 4 木材建厂。每台设施与公共营地各有独立工位，可同时加工。面板优先选择可用的私人设施，同类选最近的一台。点击「切换工位」可手动指定机器。指定的工位失效后需重新选择。未领完工单前不能主动拆改它的支撑。台面意外失稳后，选中原工位，到公共营地领回投入或领取已完成的成品。
3. **狩猎与交单**　先接单，再到资源星训练场，在互动范围内、与站点之间无遮挡时召唤训练兽，关闭营地面板并按 **X** 收起工具。环视模式下，按 **W** 靠近、对准后轻点**左键**普攻。15 米是训练兽的警戒和近战准入范围。独立普攻造成 20 点伤害，连击和蓄力见下表。训练兽有 120 点生命，击败约 8 秒后刷新。接取同一营地委托的玩家组成公开狩猎队。实际命中并在击败时仍在场的参与者各自获得进度和个人战利品。战利品每次为 1 至 3 份金属，背包满时保留原结果。交单获得 100 星币，每人一次。旁观者不会获得奖励。
4. **交易与技能**　卖 2 金属得 20 星币，卖 2 木得 4 星币。买 1 砖需 10 星币，买 1 金属需 15 星币。花 10 星币学习疾步，站立在地面时选中疾步按 **L**，基础消耗 25 体力、冷却 2 秒。专用服通过 GAS 判定和施加消耗，角色移动组件处理位移与碰撞。

[营地面板](Source/GalaxyHavenClient/Private/UI/Journey/GHCampPanel.cpp)和专服共用[方材加工报价](Source/GalaxyHavenGameplay/Private/Inventory/GHStock.cpp)，按原料和对应规格的剩余仓位计算最大根数。`--all-items` 开局建材仓已满，先消耗该规格方材才能继续加工。[专服提交前](Source/GalaxyHavenServer/Private/Action/GHPlayerTransactions.cpp)复核报价和库存版本，再按当前库存重算用料。

拾取、开箱和工坊使用[相同的交互查询](Source/GalaxyHavenGameplay/Public/Interaction/GHInteraction.h)。按键或点击时重新选择可用目标，专服复核距离、遮挡、权限和当前状态。拾取请求绑定原包裹及剩余数量，部分拾取后要重新选择。存取只操作确认时的私人箱，预留检查后再次确认可达性。建箱结果直接显示在发起操作的背包页。重复建造不扣料。若拾取或取箱后无法再领取工单成品或退料，界面会提前提示，拾取时优先选择其他可用包裹。

[营地服务](Source/GalaxyHavenServer/Private/Journey/GHJourneyService.cpp)对即时操作和代工完工统一复核会话，提交成功后才确认完成。[营地组件](Source/GalaxyHavenGameplay/Private/Journey/GHJourney.cpp)按连接缓存最近 32 次操作结果，重放原请求不会再次扣料。采集点、设施与训练兽状态公开，钱包、工单和个人奖励只发给本人。重复请求、对同一工单再次领取、超出回执窗口分别检查。家园和市场的操作见[家园经营与星际市场](#家园经营与星际市场)。

#### CSV 配置与 DataTable 导入

物品、武器、商店、配方、设施、技能、任务、掉落和星球模板的正式定义放在 [GameData](GameData/)。[方材配方、密度和承载](Source/GalaxyHavenGameplay/Private/Building/GHPartMaterials.cpp)由共享代码定义。用 Excel、WPS 或文本编辑器修改 UTF-8 CSV。首列 `Name` 为本表唯一行名，业务引用使用 `Id` 或表中指定的键。保留表头，数值列填十进制数，无引用的字段按示例填 `-`。表内调参键只允许对应字段已注册的 F10 参数。

最后一列 `Comment` 用于填写中文备注。保留此列表头，内容可以留空，手写 CSV 时空备注仍需保留行末逗号。备注含英文逗号时用英文双引号包住整段。备注会保存在 DataTable 资产中，修改后同样需要导入。备注不参与玩法计算、目录版本或网络同步。

| 目录 | 主表 | 关联方式 |
|---|---|---|
| [Items](GameData/Items/) | Items、Weapons、WeaponVisuals、RangedWeapons | 远程武器用 `ItemId` 对应物品编号。 物品的 `Attack` 和 `Visual` 对应攻击和外观的 `Key` |
| [Economy](GameData/Economy/) | Shops、Recipes | RecipeInputs 的 `OwnerId` 指向配方。`Station` 可填写个人设施编号 |
| [Building](GameData/Building/) | Facilities、FacilityCosts | FacilityCosts 的 OwnerId 指向设施 |
| [Combat](GameData/Combat/) | Skills、Effects | `CostId` 和 `CooldownId` 各自指向对应类型的效果 |
| [World](GameData/World/) | PlanetTemplates、Quests、Monsters、LootTables、LootEntries | `TemplateId` 标识星球模板。`MonsterId` 指向怪物，怪物和 LootEntries 通过 `TableId` 关联掉落表 |
| [Tuning](GameData/Tuning/) | Business | 用 `Key` 关联业务表里的 F10 键，`Value` 保存唯一的业务默认值 |

首次开发或修改 C++ 行结构后，先构建 GalaxyHavenEditor。日常改表从项目根目录执行以下命令。

```powershell
python Scripts/workspace.py data
python Scripts/workspace.py data --check
```

两条命令都会先检查调参键、业务引用和索引，静态检查失败会停止导入。导入器用 UE 原生 CSV 导入接口生成候选表，整批校验通过后仅写入有变化的资产。`--check` 只读核对 CSV 与已有资产，缺表、列名错误、重复行名、无效引用或资产过期都会导致命令失败。详见 `Saved/Logs/GHImportData.log`。将 CSV 与 [生成的 DataTable](Content/GalaxyHaven/DataTables/) 一同提交，避免手工编辑生成资产。新增同类条目无需编译 C++，导入后重启专服并让客户端重新连接。修改物品、攻击或外观表时，请让三端使用更新后的资产并重启。已打包游戏需要重新烘焙发布。

### 业务默认值与手感调参

| 想改的内容 | 默认值放在哪里 | 按 F10 的效果 |
|---|---|---|
| 单条业务记录的固定数值 | 对应业务 CSV 的数字列 | 该单元格固定，其他键的调参不影响它 |
| 可调的业务数值 | 业务列引用稳定键，数值只写在 [Tuning/Business.csv](GameData/Tuning/Business.csv) | 由服务端确认，重置回该键的表值，退出后恢复 |
| 移动、镜头、输入、动作窗口和建造手感 | [参数声明](Source/GalaxyHavenGameplay/Public/Debug/GHParams.inl) 和从中初始化的 UE 设置结构 | 依作用域即时应用或下次动作生效。首端可显式保存允许持久化的项目设置 |
| 世界启动选项、引擎和网络设置 | 引擎 INI 或启动参数 | 只开放明确登记的调试项，网络模拟等不持久化 |

例如要永久调整训练兽生命，保留 `Monsters.csv` 的 `Training.MaxHealth`，只改 `Business.csv` 对应行的 `Value`，再执行上面的导入命令并重启。要让单个新怪独立使用 180 点生命，在它的 `Health` 列填 `180`。同一字段引用相同键的多行会一起变化。调参后，已经生成的怪物、进行中的动作、已接受的任务和已开工的订单沿用各自锁定的数值。

[DefaultTuning.ini](Config/DefaultTuning.ini) 只接受允许持久化的项目设置。业务默认值统一在 Business 表配置，混用会拒绝整份 INI。[DefaultGame.ini](Config/DefaultGame.ini) 只需填写不同于注册默认值的场景启动配置。

普通联机也同步专服的玩法参数。客户端在进入家园前核对参数编号、名称和作用域，按服务端基线预测移动和费用。调参入口仍需单独授权，本机视野、输入和玩家偏好各自保留。运行 `python3.14 Tests/verify_journey.py --quick SharedRules` 可用三份不同的临时设置核对普通联机两端的移动速度、箱子费用和视野。

#### 扩展配置与验证

1. 新增物品、怪物时，可在可调列填独立数值或该列允许的业务键。`Comment` 可为空，备注中的键不算业务引用。
2. 商店、工单、随身制作与建厂的独立报价键在 [GHOfferTuning](Config/DefaultGame.ini) 声明用途和材料，按[配置示例](GameData/README.md#offer-tuning)填写默认值和业务引用。新增同类报价无需修改或重编 C++。其他业务键在 `GH*Params.inl` 声明稳定键、范围、单位、作用域和生效时机，把默认值位置写为 `GH_CSV`。在 `Business.csv` 填同名键和唯一数值，让业务表实际引用它。同步接入 UE 的字段校验和玩法逻辑。若增加可调列，还要更新行结构与 [BUSINESS_FIELDS](Tests/check_debug_catalog.py)。新增列不会自动获得联机写入权限。
3. 非业务参数只在注册项填写初值。无世界的构造函数通过 [GH::Defaults](Source/GalaxyHavenGameplay/Public/Settings/GHRuleDefaults.h) 取初值，游戏中的逻辑通过 `GH::Debug::Read(World, Id)` 或世界的参数快照取生效值。业务键需要运行时从表里读取。
4. 新增注册项、调整标签或改变引用点后，运行 `python Tests/check_debug_catalog.py --write` 并检查索引差异。日常检查运行 `python Tests/check_debug_catalog.py` 和 `python Tests/test_debug_catalog.py`。索引核对业务键、实际引用列、数值格式和范围，UE 导入器继续核对各列的允许键及跨字段约束。修改代码后先编译 Editor，修改表值后按上文导入，再运行 `python Scripts/workspace.py data --check`。
5. 运行 `python Tests/verify_journey.py --quick DebugServer DebugSave Terrain` 可验证默认值、F10 保存与重置、关闭调试重启和地形联机操作。保存测试读写隔离的项目配置。

**地形工具**　F10 中挖掘、填充、隧道的基准半径对应各工具的默认档。实际半径等于基准半径加上相对默认档的档数乘以步长，限制在 10～600 cm。比如隧道基准 200 cm，步长改成 60 cm 后，默认档仍为 200 cm，按住 Shift 向上滚一档为 260 cm。重置参数保留玩家当前档位。

**建筑输入**　回执超时与拖动阈值的初值来自 [GHBuildParams.inl](Source/GalaxyHavenGameplay/Public/Debug/GHBuildParams.inl)。鼠标移动超过阈值后才计算拖动选区，返回起点仍按单件确认。

下文变体使用 [Tests/GameData](Tests/GameData/) 下的独立样例。手工试用时跳过仅供自动化使用的技能 3093，将其余示例数据行追加到正式同名表，保留一份表头，再导入。运行自动化前恢复默认数据并重新导入，避免重复编号。

#### 增加营地商品和配方

以[批量锯木样例](Tests/GameData/JourneyCatalog/)为例，在 [Shops.csv](GameData/Economy/Shops.csv) 加入商品 1091，在 [Recipes.csv](GameData/Economy/Recipes.csv) 加入配方 2091，再在 [RecipeInputs.csv](GameData/Economy/RecipeInputs.csv) 加入 `OwnerId=2091` 的 3 木材投入。按 **J** 打开营地查看新按钮。

- 接取委托、学习或使用技能、交易、建厂及制作都显式提交所选目录编号。疾步快捷键指定技能 3001。专服复核编号、动作类型、目录版本和适用的报价。
- 商品、配方和设施各自使用表内唯一的正整数 ID，每表最多启用 128 项。`SortOrder` 决定显示顺序，同序按 ID 排列。`Enabled` 使用 `On` 或 `Off`。保留原六个 ID 和锯木厂 8001 的用途。
- `Buy` 与 `Sell` 在 `Camp` 交易。例中出售 2 金属得到 20 星币，再买 1 木板剩 13 星币。
- `Work` 配置产物、产量和毫秒时长。`Mill` 允许在公共营地或个人设施加工，填写设施编号可限定工位。例中扣 3 木材，2 秒后领 2 木板。`Craft` 在 `Portable` 即时制作一件可穿戴物品，`Product` 填物品编号或目录键，时长填 `-`。
- 数值可按现有配置使用对应的 F10 参数键。商品、配方和设施分别维护目录版本与调价版本。`Crafting.MillWood` 属于 `Facility` 调参域。专服把当前数值和报价版本一起下发，未开启调试的客户端也使用专服报价。开工时保存实际投入、产出与时长，后续调参只影响新单。

使用仓库默认配置运行 `python Tests/verify_journey.py --quick Server Catalog CatalogReject CatalogLateJoin JourneyIsolation`。专服用 `-GHJourneyCatalogTest` 追加示例。当前正式营地目录包含 13 项商品（含苔谷限定）、14 项配方和 6 种生产设施。可在[配置手册](GameData/README.md#building)中按设施编号查找建造费用和专用工单。

#### 增加生产设施

[砖坊样例](Tests/GameData/FacilityVariant/)在以下四张表追加数据，使用同一设施和配方编号贯穿各表。

| 文件 | 追加的数据行 |
|---|---|
| [Facilities.csv](GameData/Building/Facilities.csv) | `Brickworks,8091,20,On,Foundation,砖坊,Mill,在地基上建造砖坊` |
| [FacilityCosts.csv](GameData/Building/FacilityCosts.csv) | `Brickworks_Wood,8091,Wood,2,建造砖坊消耗两份木材` |
| [Recipes.csv](GameData/Economy/Recipes.csv) | `FireBrick,2097,20,On,Work,8091,烧制砖块,Brick,2,2000,仅在砖坊接单` |
| [RecipeInputs.csv](GameData/Economy/RecipeInputs.csv) | `FireBrick_Wood,2097,Wood,1,每单消耗一份木材` 和 `FireBrick_Metal,2097,Metal,1,每单消耗一份金属` 各一行 |


- **建厂生产**　在空台面附近按 **J**，花 2 木材建砖坊。`Facility` 复用锯木厂的台面、工作范围和单机位，每次立即放置一座。工单 2097 只能在砖坊开工，扣 1 木材和 1 金属，2 秒后领 2 砖块。建造与工单可用[已有材料](Source/GalaxyHavenGameplay/Public/Inventory/GHMaterials.h)，每种投入只列一次，每单支持一种产物。
- **取件和退款**　开工前按扣料后的库存检查成品容量。加工中失去台面，在营地退还全部投入。完工后失去台面，在营地领取成品。取件时按实际库存再检查容量，放不下则整单保留。晚加入者只看到公开的设施和保护状态，工单明细只发给本人。

使用默认配置运行 `python Tests/verify_journey.py FacilityServer FacilityVariant Mill CatalogLateJoin`。

#### 增加采集委托

按[采集样例](Tests/GameData/GatherQuest/Quests.csv)配置 `Gather`，将 `MonsterId` 设为 0，`Material` 填可采集的材料键。营地采木、采矿、地表挖掘和伐木按入包实得量记账。拾取、取箱、交易和制作都不增加进度。切换角色或同服重连保留进度，交单只发奖励，材料仍归玩家。

接单时检查剩余日志、库存和格位操作次数，按每次只采到一份预留，批量采集成功后释放多余次数。接单失败不占用委托栏。临近次数上限时，营地对已预留的目标材料按能入包且不影响工单交付的数量采集，点位只扣实得量。

专服开发参数 `-GHGatherQuest` 追加测试委托 5291，采集 5 份金属后交单获得 75 星币。默认关闭。运行 `python Tests/verify_journey.py --quick GatherQuest GatherOff` 分别验证启用后的结算和关闭后的采矿、出售与存箱。

#### 增加狩猎委托、怪物和掉落表

按[巡猎测试配置](Tests/GameData/QuestVariant/)分别向 Quests、Monsters、LootTables、LootEntries 加入对应行。按 **J** 接取「巡猎」，召唤巡猎兽。两名玩家若各命中两次普通攻击并在击败时仍有贡献资格，就能各领 2 份砖块并交单获得 137 星币。

- `Quests` 在行名后填写编号、开关、目标类型、名称、怪物编号、材料键、目标数量、星币奖励、起点、终点和前置任务编号。狩猎委托的材料键、起点及终点填 `-`。正式表使用 `Defeat`，野外 `FieldHunt` 仅在[专用测试配置](Tests/GameData/FieldHunt/Quests.csv)中启用。面板和专服共用[接单条件](Source/GalaxyHavenGameplay/Private/Quest/GHQuestPlans.cpp)。不同编号的委托可同时接取。点击对应委托行召唤目标或独立交单，每个编号本局只领奖一次。一次有效击败或采集可以推进所有符合条件的委托。怪物编号、目标次数和报酬沿用接单时的值。
- `Monsters` 用 `Site` 区分营地 `Camp` 和野外 `Field`，用 `Brain` 指定行为。营地同时只保留一只训练兽。接到不同目标的委托后，可在原目标未受伤、无人参战且没有在途箭矢时重新召唤。切换会更新遭遇编号，旧攻击不能命中新目标。两类怪物共用怪物表和掉落表。野外物种按开阔地、林地、岸带、高地填写 1～100 的整数偏好，营地四项均为 0。详见[配置说明](GameData/README.md)。
- `LootTables` 定义编号。`LootEntries` 每行指定表编号、顺序、材料、数量和整数权重。每张表至少一项权重大于零，按 `SortOrder` 分配票号。例如三行分别配置 1、2、3 份金属，权重设为 6、3、1 时对应概率为 60%、30%、10%。抽取或结算失败的击败事件按营地和野外分别排队，使用原资格与种子重试。已抽中的结果随同服会话恢复。专服只向本人同步待领结果。满包时队列保留原材料、数量和表版本。
- 保留默认委托 5001 和训练兽 6001，可用 `Off` 停用委托。三类编号必须为互不重复的正整数。启用的委托和怪物各不超过 128 条，掉落表最多 256 张，每张最多 64 项。加载时允许先写引用，再写定义。专服依次验证掉落表、怪物和委托并分别发布。委托加载失败不影响已载入的怪物和掉落。修改掉落权重或怪物强度不会影响在途接单。
- 默认定义使用原 F10 参数键，也可填常量。调参后，目标和奖励在下次接单时生效，生命在下次出生时生效，反击力在预警时确定，复活时间在倒地时确定，掉落权重在下次击败时生效。

保留仓库默认配置，运行 `python Tests/verify_journey.py --quick QuestServer QuestVariant FightAndLoot QuestTradeSkill`。前两项仅给专服加 `-GHQuestVariantTest` 并追加[巡猎测试配置](Tests/GameData/QuestVariant/)，请避免与手动添加的示例重复。弓箭贡献与领奖可单独运行 `python Tests/verify_journey.py --quick ArcheryParty --max-fps 60`。

#### 增加同类技能和效果

在 [Effects.csv](GameData/Combat/Effects.csv) 中加入 `Effect_4091,4091,StaminaCost,15,轻步消耗十五点体力` 和 `Effect_4092,4092,Cooldown,3000,轻步冷却三秒` 两行。在 [Skills.csv](GameData/Combat/Skills.csv) 加入以下技能。按 **J** 在营地学习轻步，可从面板施放，也可按 **Z** 选中后在地面按 **L** 施放。

```csv
Skill_3091,3091,On,Dash,轻步,7,4091,4092,200,1200,0,低消耗短距离位移
```

- 轻步的学习费用为 7 星币。学习费用与备注之间依次为体力消耗效果 ID、冷却效果 ID、动作时长（毫秒）、速度（厘米/秒）和前置任务编号（0 表示无前置）。本例基础消耗 15 体力，冷却 3 秒，以 1200 厘米/秒移动 200 毫秒。技能可共用效果定义，学习和冷却按技能 ID 分开计算。
- 保留 3001 这一行，可用 `Off` 停用。技能和效果的正整数 ID 不能重复。技能 ID 最大为 16777216，保证 GAS 冷却效果使用的浮点等级能精确表示编号。最多启用 128 项技能，效果最多 256 行。正式表只支持 `Dash` 行为、`StaminaCost` 和 `Cooldown` 两种效果。专服拒绝错误类型、引用或越界数值，日志会标明错误行和字段。
- 默认配置引用 F10 中的 `Journey.LearnPrice`、`Dash.Cost`、`Dash.CooldownMs`、`Dash.DurationMs` 和 `Dash.SpeedCmS`。每项也可直接填写常量。专服下发数值和版本，调参只影响后续操作，已提交的消耗和冷却在动作打断后保留。

使用仓库默认配置运行 `python Tests/verify_journey.py --quick SkillServer SkillVariant QuestTradeSkill MeleeCancel`。前两项仅给专服开启 `-GHSkillVariantTest`，从 [测试配置](Tests/GameData/SkillVariant/) 加载轻步、过载步与仅用于验证非位移授予的被动技能“矿石识别”（3093）。后者不改变采矿产量。专服测试检查授予失败不扣款和换角恢复，双端测试检查重复请求、余额与隔离。运行前请移除手动追加的同编号示例。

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

**连续翻滚**　翻滚与滑铲仍共享 0.9 秒起动间隔。冷却结束前可轻按一次预存翻滚，缓存时长沿用 `Melee.BufferMs`（默认 220 毫秒）。长按续滚时不反复写入缓存。开背包、切换模式或失焦会停止续滚。若 Ctrl 还用于自定义组合键，单按仍在松开时判定，可用未参与组合键的备用键长按。

**近战操作**　按 **K** 装备骑士长剑。每次松手出一刀，连续轻点左键接轻击，连续长按并松开接重击。两套剑招各四刀，轻重切换时从新招的第一刀开始。接重击须在上一刀出手后重新按下，并在接招窗口内出手。蓄力超过窗口会从第一刀开始。空手仍为轻击三连。空手按下时没有目标，本次只挥空。长剑按挥击范围检查接触，每刀对同一只怪物至多命中一次。提前轻点只保留最早的一次，满 200 毫秒改为长按，清掉待出手的轻点。提前松开重击可以排队，能续招时等上一刀开放续招，否则等上一击结束。翻滚优先于疾步，疾步优先于松键。疾步被拒或翻滚仍在冷却时保留原按压。换装、打开背包或失焦取消按压后须重新按下左键。K 只负责装备长剑。

**手感调试**　以 `--debug-window` 启动联机调试，按 F10，搜 `Melee.`。普攻伤害、时长、缓存、连段与闪避窗口、蓄力分档和攻击力按本次按下的快照结算。预览同时显示首击、中段、末击的伤害、可接招区间和蓄力曲线。`Movement.ChargeScale` 控制移速上限。`Melee.NoticeMs` 控制本机提示时长，`Audio.SwingVolume`、`Audio.ContactVolume` 和 `Audio.GuardVolume` 分别控制挥击、命中和格挡音量。

**A7 接触与受击**　左键松开先起招或缓存，破风和挥动可以预演。[专服接触判定](Source/GalaxyHavenGameplay/Private/Combat/GHMeleeContact.cpp)在出手时锁定沿地表的朝向。拳击只检查按下时选定的目标，长剑在接触窗口内扫过训练兽和野怪。普通轻击的基础窗口为起手后 [90,145) 毫秒，最后一击为 [115,170)，轻蓄、重击、满蓄分别为 [135,210)、[170,250)、[200,300)。[剑击](Source/GalaxyHavenGameplay/Private/Action/GHActionRules.cpp)另计武器偏移，各段剑路还会调整窗口结束时间、距离和半角。默认正面同高时，拳击到兽中心最远约 1.7 米，骑士长剑轻击第一刀约 2.3 米，均包含一次兽体半径。背身、超距和被墙挡住时不会造成伤害。挥空仍可接下一段。

[命中反馈](Source/GalaxyHavenClient/Private/Combat/GHImpactRouter.cpp)以专服的实际扣血和防御结果为准。甲命中时有短暂上身停留、碰撞声、接触闪光和伤害数字。乙看见动作和受击，镜头保持独立。弓箭沿用原有弹道与弹药，命中只提示一次。普通近战可让野怪短暂硬直、沿地表后退，轻击的最后一击、重击和满蓄在保护期外可打断野怪预警。训练兽或野怪命中玩家时，按命中瞬间攻击者相对玩家的前、后、左、右播放上身受击动作，保留腿部步态。格挡和弹反保留防御反馈，倒地优先。

**调节打击感**　在地表按 **F9** 或在「设置 → 游戏 → 战斗镜震与闪光」选择正常、减弱或关闭。减弱时两种效果均保留 30%。此选项按本机玩家保存，换星和重启后保留，单独设置的镜头震动强度保持不变。控制台 `gh.FeedbackVolume 0` 静音近战反馈，设为 1 恢复。F10 搜 `Melee.` 改武器触及距离、角度、接触窗、硬直和击退，按下时锁定一招的数值。调 `Feedback.` 或 `Audio.` 只改本机。监控页橙色时间条是本招接触窗。`Feedback.InspectShot` 设为 1 回看最新一次，2 到 32 查看更早记录，0 关闭。[参数表](Source/GalaxyHavenGameplay/Public/Debug/GHHitFeedbackParams.inl)列出每项范围与初始值。

**A7 复测**　在项目根目录运行 `python Tests/verify_journey.py ContactServer HitFeedback HitControl HitDebug HitRace --max-fps 60`。可加 `--lag-ms 30 --variance-ms 10`，两侧发包单独加延迟。新终端设置 `GH_POSE_FRAMES=1` 可留测试关键帧，`GH_HIT_AUDIO=1` 让 HitFeedback 等战斗用例第一端启用声音。同时启用截帧和声音时，HitFeedback 使用引擎离线混音，并将第一端游戏音轨保存为 `Client1-Hit.wav`。`GH_HIT_LOSS=1` 让这些用例三端各模拟 2% 发包丢失。单独设置 `GH_HIT_TRAFFIC=1` 运行 HitFeedback 可按路由统计命中 RPC 数量和字节。性能采样单独设置 `GH_HIT_SOAK=1` 运行 HitFeedback，关闭截帧。测试入口按帧汇总触及判定和表现函数的微秒开销，不能代替整帧或 GPU 性能分析。交互联机可运行 `python Scripts/workspace.py run multiplayer --seed 2026 --debug-window`。

**联机复测**　运行 `python Tests/verify_journey.py Server TrainingServer Actions MeleeInput MeleeCancel DebugServer --max-fps 60`。将帧率上限改为 30 或 120，追加 `--lag-ms 30 --variance-ms 10` 可检查网络抖动。设置 `GH_POSE_FRAMES=1` 可保留满蓄及取消按压前的画面。脚本从 `LogGHMelee` 对比操作端和专服的按压编号、时长与档位，专服决定最终结算。

专用服执行[训练兽状态树](Content/GalaxyHaven/AI/ST_TrainingBeast.uasset)。训练兽发现玩家后进入警戒，受击后向参与者预警约 0.9 秒，再出招并恢复。反击时复核距离、遮挡和闪避，预警后加入的玩家从下一轮开始受威胁。倒地打断当前行为，8 秒后刷新并更换代次。客户端显示动作、感叹号和剩余生命。

**命中结算**　普攻和重击在松键或预输入获准时起招，在有效接触窗判定命中。拳、剑、箭、枪共用[兽体结算](Source/GalaxyHavenGameplay/Private/Combat/GHBeast.cpp)，练习双段直接提交各段的防御计算结果。实际扣血或吸盾才登记参战。先完成伤害、贡献与本击吸血，再通知击败。角色复活和兽刷新更换生命代次。

**持剑反击**　按住右键持续防御，挥刀中按住则等本刀收招后举剑。默认举剑后的前 100 毫秒可正面招架，[两次举剑](Source/GalaxyHavenGameplay/Private/Action/GHActionAuthority.cpp)间隔不足 600 毫秒时后一次没有招架窗口。成功招架后 3 秒内松开右键出剑，下一刀威力提高 50%，同刀扫到的所有目标共用这次加成。再次招架刷新时限，切换或收起手持武器、倒地或失去控制时清除。真正出招才消费，挥空也消耗，取消按压和排队不消耗。F10 调整 `Combat.Guard.RiposteMs`、`Combat.Guard.RiposteBp`，下次举剑生效。加成设为 0 时不再授予新机会。

#### 开发服战斗练习

用 `python Tests/verify_journey.py Server TrainingServer Guard MultiHit` 运行。练习指令只在支持开发自动化的专用服加 `-GHCombatTraining` 时开放，脚本自动传入。现有按键不变。客户端只发起动作，服务端从控制器和营地取双方，重查生命代次、动作资格、装备、距离和遮挡。回执只确认启动，重发不重新出招。

| 练习 | 默认行为 |
| --- | --- |
| Guard | 举盾 600 毫秒，前 100 毫秒可招架。正面按星球局部切平面计算，半角 60° 含边界。护甲先把反击从 12 降到 10，格挡消耗 10 体力并减伤一半。体力不足时清空剩余体力并破防。初始韧性 6，命中或破防削韧 6，失衡取消举盾。倒地优先于失衡 |
| MultiHit | 总长 300 毫秒，两个有效段为 `[100,160)` 和 `[240,280)` 毫秒。每段对同一目标最多扣 20 点，180 毫秒起可闪避打断。首轮仅对营地训练兽使用固定接触点和可见性复核，双目标在专用服夹具中验证，尚未接入武器轨迹扫掠 |

开发服可用本地 Game 配置节 `[/Script/GalaxyHavenGameplay.GHTrainingRules]` 覆盖[练习护甲、举盾和双段参数](Source/GalaxyHavenGameplay/Public/Combat/GHTrainingRules.h)。反击威力由 [Monsters.csv](GameData/World/Monsters.csv) 的 `Power` 决定，训练兽默认引用 `Combat.CounterPower`，在预警时锁定。时间用整数毫秒，减免用基点，10000 为全免。动作获准时保存窗口快照，公开动作帧带时长与可打断起点。观察两端的 `Actions().LastCounter()` 可核对反击轮次、动作序号、结果、实际扣血、失衡和倒地。体力只同步给本人，扣费后沿用疾步的 GAS 恢复计时。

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

### 按模块分级验证

从游戏根目录运行。先用 `--plan` 预览所选组件和会话分组。省略 `--level` 默认 L2。首次使用进程复用或修改 UE 代码后，先执行 `python Scripts/workspace.py build editor`。

```sh
python Tests/verify_journey.py --suite building --level 2 --plan
python Tests/verify_journey.py --suite building --level 0
python Tests/verify_journey.py --suite combat --level 1
python Tests/verify_journey.py --suite inventory --level 2
python Tests/verify_journey.py --suite inventory --level 3
python Tests/verify_journey.py --suite work --level 3
python Tests/verify_journey.py --suite building --level 3
python Tests/verify_journey.py --suite extensions
python Tests/verify_journey.py --quick UnifiedRace StockFall BridgeWorkshop
```

[模块边界与组合验收](docs/module-boundaries.md#p6-日常回归)可先用 `python Tests/check_layout.py` 和 `python Tests/test_extension_examples.py` 离线检查。覆盖技能、背包、星球、采集委托的 `extensions` 套件沿用各自的测试数据。建造与库存 L3 均包含 `BridgeWorkshop`，它在同一台专服上完成晚加入、失厂退料、换装和原账号重连。建造 L3 另含 `HomeReopen`，验证家园卸载、重开与追平。建造 L3 共 16 个场景，[性能基线](Tests/BuildingBaseline.md)仍只采集原有 14 个。

| 级别 | 本次范围 |
| --- | --- |
| L0 | 在 GameTools 目录用 `build.cmake` 增量构建、验证所选组件，不启动 UE，不更新正式安装包 |
| L1 | 只运行所选模块的专服规则场景 |
| L2 | 专服规则和核心联机场景。允许相邻且已登记的场景共用进程，`--no-reuse` 可逐场重启 |
| L3 | 模块登记的完整 UE 清单，逐场独立启动。需要验证规则库时另跑 L0 |

L0 至 L2 可加 `--changed-since building-p10`，覆盖暂存、未暂存和未跟踪的源码。L0 只读 GameTools 的本地标签，L1 和 L2 需要两仓同名本地标签。无匹配会明确报告未执行。L3 始终完整执行。基线、流量和延迟采集均使用独立进程。

新模块在 [journey_plan.py](Tests/journey_plan.py) 的 `SUITES` 登记规则库组件、专服、核心和扩展场景，沿用已有启动配置与业务断言。只有启动条件、客户端数量相同且无需保留存档的联机场景才可登记到 `_BATCHES`。进程同步和日志分段见 [journey_session.py](Tests/journey_session.py)，建造采集及对照见 [建造基线](Tests/BuildingBaseline.md) 第 15 节。

### 营地与动作联机验证

在游戏根目录编译 editor 后，使用 `python Tests/verify_journey.py` 逐项运行默认场景。专服规则场景只启动服务端，联机场景通常另启两个离屏客户端。Linux 使用 `python3`，图形用例需要可用的图形环境。可在命令后指定选项名，如 `Server CraftAndWear Mill`。日志在 `Saved/Logs/P01-<名称>-*/`。运行前把 `UE_ROOT` 指向引擎根目录，避免和其他正在运行的 UE 构建争用工具链。

**日常快速回归**　直接运行 `python Tests/verify_journey.py --quick`，依次检查 `Server`、`JourneyIsolation`、`Catalog` 和 `TransactionReplay`。指定场景时只跑所列场景，例如 `python Tests/verify_journey.py --quick Catalog CatalogReject`。快速模式在 UE 自动化就绪后立即查找执行进程，保留每场独立启动、原有断言和超时。正式验收沿用原命令和完整场景清单。

只改游戏 C++ 时，在原工作树执行 `python Scripts/workspace.py build editor`。脚本仍会安装和校验 GameTools，内容相同的聚合库和头文件保留原修改时间，减少 UE 重编译。仅改测试脚本且已有可用的 Editor 产物时可直接运行回归。

| 选项 | 核对内容 |
| --- | --- |
| CharacterStore | 三次专服启动、换票换槽、交单前后中断、异星工单和重登 |
| Freight | 四次加工、A1 装货、在 C 拒交、B1 结算和重放 |
| HubProtection | 主星保护、公共加工隔离、熟练度解锁和装备提升 |
| Server | 背包布局、装备、Philox 官方向量、GAS 战斗和锯木厂失去支撑 |
| CraftAndWear、Mill | 满包待领、购买纤维、制作两款背包、剩一格时卸装与满包换装回滚、整理重试、建厂占地、工位自动选择与失效复核、加工中拆除拒绝 |
| HarvestRace、TransactionReplay | 两人争抢、资源代次、重复回执、改参和过期报价 |
| FightAndLoot、QuestTradeSkill | 围观无奖励、共同击败、个人掉落、交单与疾步 |
| FieldHuntServer、FieldHunt | 追加野外委托，核对野兽击败者掉落与符合条件的参战者任务进度 |
| RewardReconnect | 在隔离存档中关闭真实连接，核对离场毒伤、任务与掉落落库、原槽重登及击败去重 |
| WorkOrder | 工位互斥、工人销毁、手动与代工对照、派工回执重放及换控提示 |
| WorkTravel | 两名雇主共派工五次。途中换控、封路和同台竞争各取消一次，胜方和重试方分别开工、返程，两端各核对一次扣料和一份待领成品 |
| FacilityServer、WildServer | 多工位按距离选择、指定工位失效、短距离调参与工位更新、球面绕障与返程、野兽原有寻路与碰撞 |
| ContactServer | 专服几何边界、跨帧、重复、遮挡、换代和争抢最后一击 |
| ItemVariant、RiposteKill | 换剑取消、同帧松防再举、迟到松键和重放。反击场把训练兽生命设为 52，先命中两刀，再用强化剑击实扣 12、吸血 2，双端核对一次击败与个人掉落 |
| PoisonArchery | 本局把毒伤设为每跳 20。射手只放一箭，双端核对野兽生命从 80 降到 40、20、0，只有射手获得掉落 |
| FireArchery | 专服只授权测试地基 1。双端核对一箭三跳、支撑毁坏与两个构件成组脱落，第三端随后加入并检查结构 |
| HitFeedback | 两人轮流通过地表键鼠输入测试拳剑范围、移动、挥空、实扣和观察端反馈 |
| HitControl | 轻击保留野怪预警，重击打断与后退，双端核对伤害和恢复 |
| HitDebug | 专服调参权限、按住时热改、下一击生效与本机表现隔离 |
| HitRace | 第一人命中后第二人加入，核对生命与历史事件，再注入重复、迟到和错代结果。还会采样四个方向的受击动画，需先完成下方的素材准备 |
| AirCombo | 未连接营地、无目标时，双端检查空手三连、持剑轻重各四连的顺序及原片采样 |
| MeleeInput | 一服双端经 Slate 轻点三连、提前轻点入队、第三击收招转满蓄，按住 Shift 侧移，核对双方段数、实际速度、移速恢复和训练兽生命 |
| MeleeCancel | 按住左键开背包、换工具、失焦、持续满蓄超过 4 秒、疾步被拒及同帧松键翻滚，检查无误伤、无延迟攻击 |
| Actions | 未学疾步预测回退、空手左键蓄力限速、禁止采集、翻滚打断、轻点缓存连击、满蓄重放、旁观者动作与掉落 |
| Mount、Traversal、Climb | 两端骑乘模型、移动速度、安全下车、瞄准、跳蹲、滑铲翻滚、二段跳、自动攀爬、悬停、蹬墙跳离和跳爬越顶 |
| BeastAI | 双端警戒与预警、反击和恢复、旁观者安全、击败与刷新、旧代次请求 |
| Wildlife | 一服双端，第二位玩家晚加入，核对野怪数量、编号、球面贴地、模型跟随和服务端移动轨迹 |
| WildServer | 专用服检查遮挡、脱战返回、扑咬只结算一次、越界松键和按压期间换目标 |
| WildCombat | 一服双端检查主动追击、攻击预警、旁观者安全、空手连击、重放、三端剩余生命、击杀与刷新后的旧请求 |
| TrainingServer | 开启练习后复测举盾边界、调参快照、双目标去重、失控、打断和生命换代 |
| Guard、MultiHit | 专用服与双端的动作序号、格挡报告、个人体力可见性、两段扣血和同号回执重放 |
| PackActions、Terrain、FieldPack | 背包、地形和手持工具回归 |

`WorkTravel` 专服日志 `ServerWorkTravel OK` 汇总五次行程。`probes` 统计去程和返程探测的候选路线数，`replans` 统计受阻重查次数。`dispatch_us` 是服务端派工请求的累计处理时间，`travel_us` 是工人移动组件从出发到离场的逐帧决策与回调累计耗时，单位均为微秒。两项不含帧间等待、独立的 UE 物理模拟及后续生产计时。

**新工作树运行 HitRace**　四段受击动画由本机烘焙，Git 和 `build all --locked` 均不提供这些片段。缺片时游戏可显示程序受击，`HitRace` 仍会严格核对原片采样和脚步姿态。构建 Editor 后，在游戏仓库的平级 `data/BasicMultiplayerMeleeComb` 准备已授权的源工程，再从游戏根目录执行以下命令。第二条命令应显示四个方向的目标均为 `True`。

```powershell
python Scripts/prepare_work_animations.py --only HitFront HitBack HitLeft HitRight
python Scripts/prepare_work_animations.py --check --only HitFront HitBack HitLeft HitRight
python Tests/test_animation_catalog.py
python Tests/verify_journey.py HitRace
```

用 `python Tests/verify_journey.py WildServer Wildlife WildCombat` 复测野怪，用 `python Tests/verify_journey.py WildCombat --lag-ms 50 --variance-ms 10` 复测延迟下的交战。开发自动化中，`Wildlife` 暂停索敌以便单独检查游荡，`WildCombat` 等两端落地后在附近放出一只主动索敌的野怪，其他野怪继续游荡。正常联机时所有野怪都能主动索敌。

[联机回归入口](Tests/verify_journey.py)负责进程启动与清理。用例完成后，[双端验收](Tests/journey_peers.py)核对角色和回执，[目录检查](Tests/journey_catalog.py)核对版本与成交记录，[建造检查](Tests/journey_building.py)核对建造版本、几何校验值、双端角色与用料。[日志工具](Tests/journey_logs.py)负责读取记录、统计流量和检查调试会话。运行 `python -B Tests/test_journey_results.py` 可在不启动 UE 的情况下复测日志判据。

动作、骑乘、训练兽和移动用例还会比较三端的地表校验值，核对两个客户端分工。用 `python Tests/verify_journey.py Actions --lag-ms 50` 模拟每端发包延迟 50 毫秒。脚本会检查三个进程的日志以确认 UE 已启用延迟模拟。用 `python Tests/verify_journey.py Actions --max-fps 60 --lag-ms 30 --variance-ms 10` 将客户端帧率上限设为 60，同时给双端和专用服增加 30 毫秒发包延迟及上下 10 毫秒浮动。省略两个延迟参数可复测稳定网络。

手动验证普通营地用例时，开发专用服传 `-GHJourneyTest` 给每人额外 40 泥土以便拆分满包。不要和 `-GHFullBag` 混用。`CraftAndWear` 还要给专服和两个客户端都传 `-GHItemVariantTest`，两个客户端各执行 `Automation RunTests GalaxyHaven.Network.CraftAndWear`。特殊场景的服务端参数和自动化名称以[验证脚本](Tests/verify_journey.py)为准，例如 `Mill` 还需 `-GHPlatformStock`。

### 增加同类武器和穿戴装备

[物品配置](GameData/Items/)中的四张表与 [DefaultGame.ini](Config/DefaultGame.ini) 的物品规则共用一个目录版本，导入后重启三端。手持请求只带物品编号、版本和请求序号，专服重新检查版本、持有状态和动作资格。换装和远端同步都按实际物品编号查表确定手持动作，同类武器保留各自的型号。

| 文件 | 行名后的字段 | 使用位置 |
| --- | --- | --- |
| `Items.csv` | 编号、显示名、槽位、手持行为、攻击键、外观键、是否初始发放 | 背包、快捷栏、穿戴、换装、材料名称 |
| `Weapons.csv` | 攻击键、距离（厘米）、半角（度）、接触窗口偏移（毫秒）、吸血比例（基点） | 距离、半角和偏移可绑定 F10 参数键或填数值。吸血填 0 至 10000 的整数 |
| `WeaponVisuals.csv` | 外观键、手持行为、模型名、贴图前缀、握持比例 | 客户端从 `/Game/MRPGT/StaticMeshes/Weapons` 和 `/Game/MRPGT/Textures` 加载。比例只影响外观和剑光 |
| `RangedWeapons.csv` | 物品编号、伤害、射击间隔、弹量、装填、射程、蓄力、制箭参数等 | 双端按物品编号读取弓和枪械参数 |

例如，在 [Items.csv](GameData/Items/Items.csv) 内追加以下两行即可使用预设的练习剑和头盔。无引用的字段填 `-`。

```csv
Item_128,128,练习长剑,Hand,Sword,PracticeSword,PracticeSword,true,练习近战攻击
Item_129,129,练习头盔,Helmet,-,-,-,true,练习同槽换装
```

落地后打开背包双击练习长剑，按 **K** 切回骑士长剑。两把剑共用挥砍动作。练习剑的触及距离为 150 厘米，半角为 40°，接触窗口向后偏移 20 毫秒。练习剑的 `DrainBp` 为 2000，每个目标按实际扣血的 20% 分别向下取整恢复生命，吸盾和过量伤害不计。正式三把剑默认不吸血。按下时记录实际装备与攻击参数，换装会取消旧按压和未结算的攻击。已经开始的攻击不会改用新武器的距离。穿戴变体沿用对应部位的角色外观，背包中用名称和图标颜色区分。

- 保留[物品目录](Source/GalaxyHavenGameplay/Private/Inventory/GHItemCatalog.cpp)要求的固定编号和槽位。新增变体从 128–191 中选未占用的编号。手持变体用 `Hand` 配 `Sword` 或 [`Firearm`](GameData/README.md#firearms)。穿戴件可选 `Helmet`、`Armor`、`Gloves`、`Guards`、`Pendant`、`Pack`、`Shield`、`Boots`。普通材料使用 `Bag`。按[物品定义](GameData/README.md#items)配置堆叠与扩容。
- 八种材料时初始背包最多发放 16 件变体，每新增一种材料预留一格。巡林短剑和三把枪共占 4 个名额。`bStarter=false` 只关闭初始发放。
- 目录加载拒绝重复编号、未知攻击和外观、槽位与行为不匹配、超出容量的初始发放。模型和贴图需要在客户端已有对应资源。新增普通材料或改变背包扩容格数只改配置。专服恢复库存前核对两端物品目录版本。
- 仓库默认不发放上述两件物品。`python Tests/verify_journey.py --quick ItemServer ItemVariant` 通过 `-GHItemVariantTest` 在三端加载[独立样例](Tests/GameData/ItemVariant/)，包含完整的物品、报价和关联世界表。样例与正式表可使用相同的编号、物品键和扩容数。样例中的侦察步枪 `177` 复用步枪表现，独立配置射击参数和弹匣。正式目录由 `Server` 单独校验。`AllItems` 按目录中最大的扩容值核对穿戴和卸下后的容量、实例和分类页位置。`CraftAndWear` 使用普通开局库存，从营地取得材料，验证同号商品与配方、两款背包互换以及缩容拒绝后整理重试。`ItemServer` 验证目录、纤维的跨表引用、装备制作、两款背包互换与满包回滚、近战快照，`ItemVariant` 验证一服双端换装、迟到输入、实际出手窗口、吸血与招架反击。`ItemVariant` 和 `RiposteKill` 延长招架窗以适应联机波动，`ContactServer` 和 `ItemServer` 仍按默认 100 毫秒检查边界。

### 长剑和弓箭

默认开局时，背包「全部」页第二行最后两格分别放着骑士长剑和长弓。地表按 **Tab** 或 **I**，在「全部」或「装备」页双击武器、右键选「装备」，或拖到手持栏。单击只选中物品。装备不消耗物品。**X** 收起，收起后才能丢下。翻滚、骑乘等状态沿用动作限制。

| 装备 | 在地表操作 |
| --- | --- |
| 骑士长剑 **K** | 短按左键使用 Sword_Regular_Combo，长按后松开使用 Sword_Heavy_Combo。每次一刀，各四刀，空挥也能接招。按住右键防御 |
| 脉冲步枪、科幻手枪、长管手枪 | 背包「装备」页双击装备，可拖到快捷栏。左键单发，右键瞄准，消耗子弹后按 **R** 换弹。弹匣容量分别为 24、12、8 发，共用新背包的 999 发备弹。空匣时有备弹会自动换弹，完成时按实际装入量扣除。原试射枪保留试射与炮击功能 |
| 长弓 **U** | 轻点左键点射，按住拉弓，松开射击。近景按住右键举弓过肩瞄准，松开左键后可保持瞄准。手持栏显示余箭和蓄力进度，**X** 收弓取消 |

**枪械与弹匣**　余弹按角色和物品编号分别记录，共用动作的枪械各有独立弹匣。换枪再切回时保留原来的余量，枪支转手时弹匣状态不随物品转移。满匣时隐藏换弹提示。自动换弹被打断后，空匣有备弹时可按左键或 **R** 重新装填。专服在确认角色代次和射线区域后才扣弹；扣弹后若本次射击已经失效，退回这一发并拒绝开火。每件武器独立绑定伤害、射击间隔、装填和命中参数。用 F10 试调 `Rifle.RangeCm` 只影响脉冲步枪。初始发放和各枪型参数见[枪械配置](GameData/README.md#firearms)。

**枪械动作**　在本机已准备好平级 GHAnimBrowser 的 Quinn 骨架、Lyra 动作和索引后，设置 `UE_ROOT` 并运行 `python Scripts/prepare_firearms.py`。脚本按枪型烘焙持枪、瞄准、开火和换弹，写入浏览器并同步至游戏本地的 `Content/Characters/Mannequins/Anims/Firearms`。此目录与其他本地角色动画一样不进 Git。运行 `python Tests/verify_journey.py Firearms` 可用专服和两个客户端验证背包换枪、命中、换弹及恢复试射枪。

**步射与补箭**　站立、移动或蹲伏时均可开弓。每人初始 30 支箭，专服确认发射后扣 1 支，射空也消耗。松弦前按 **Esc** 退出环视、换装、翻滚、失焦或按 **F** 拾取可用物品时取消拉弓，不扣箭。专服接受首次松弦后锁定落点，忽略同次拉弓的重复松弦或取消请求。发射前仍会复核射界。拉弓期间不播放迟到的采集手势。下车后手持长弓、未拉弓时按 **R**，每次用 1 份木材补最多 10 支，补到 30 支为止。箭数仅本人可见。队友能看到搭箭、空弦和补箭后的变化。手持栏显示剩余拉弓时间、射击冷却和制箭结果。准星金色代表当前瞄准目标，白色斜角表示专服已确认箭伤。

**骑射**　按 **J** 连接营地，关闭面板后在营地旁按 **H** 上车。可带弓上车，也可上车后按 **U**。默认相对车头左右各 75°、相对当地水平面上下各 55°。转弯越界、上下车都会取消正在进行的拉弓，重新对准后再按左键。座位必须在 [DefaultGame.ini](Config/DefaultGame.ini) 声明 `bHandsFree=True` 和 `SeatWeapon=Bow`，未配置的座位不能骑射。

**直接射击与瞄准**　长弓和枪械无需按右键。环视时按左键向屏幕中央偏上的准星射击。按 **Esc** 释放光标后，可直接点选场景开枪，或按住左键拖动准星、松手放箭。拉弓时切换光标模式或在快捷栏、营地按钮、右上角导航栏上松手会取消射击。近景按住右键可推近镜头。射击仍受角色与目标之间的遮挡限制，肩侧镜头能看到目标、出箭点却被墙挡住时，箭会停在墙上。

**箭种**　`Bow.ArrowEffect` 默认为 0，发射普通箭。改为 1 时，毒箭直击扣血且兽仍存活才施毒。每名射手独立叠至 2 层，默认持续 3 秒，第 1 和第 2 秒每层扣 3 点。再次命中延长时限，下一跳时间不变。换武器保留毒，射手失控或倒地、怪物回满或换代后失效。毒跳可击败目标，沿用原奖励规则，不续参战时间。

改为 2 时发射火箭。仅在启用开发自动化的专服上用 `-GHFireFloor=<地基编号>` 授权一组独立测试构件。该场景的在控玩家可以点燃该地基上的固定木构件。未授权、跨地基支撑、石材或工单占用的直接目标均不点燃。默认每秒一次，共三次，每次威力 9，按材质减伤。多人点燃同件只刷新，修复或替换会灭火。断撑后由建筑系统处理脱落和工单复核。

**命中与调参**　[箭矢](Source/GalaxyHavenGameplay/Private/Combat/GHArrow.cpp)沿直线飞行，专服逐段检查遮挡和兽体，只处理首个接触目标。区块短暂未就绪时从上个安全点补查，超过全程飞行时间 2 秒仍未落定时回收箭矢，不结算伤害或箭种效果。在调试窗口「参数」页搜索 [`Bow.`](Source/GalaxyHavenGameplay/Public/Debug/GHArcheryParams.inl)，按下列生效时机分组应用。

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

地表按 **Tab** 或 **I** 打开[随身背包](Source/GalaxyHavenClient/Private/UI/Inventory/SGHFieldPack.cpp)。背包上方常驻角色预览和八个穿戴位，下方的 33 个基础物品格按每行 6 格排列。地表背包默认靠右，在快捷栏上方等比缩放。拖动标题栏可移动背包、箱子界面或星球详情。星图和地表共用同一份背包。穿戴件同步外观。穿上护甲可减免训练兽的 2 点反击伤害。扩容格数取自穿戴物品的 `ExtraSlots`，勘探背包默认增加 2 格。换小背包或卸下时会先安置原装备并搬回失效格内的物品，空间不足则整笔拒绝。营地和背包共用穿脱条件，拉弓时均无法穿脱，切换手持物仍可取消拉弓。营地显示随身材料，配方按实际库存标出所需、已有和缺少的数量。

地表底部的[十格快捷栏](Source/GalaxyHavenClient/Private/UI/Inventory/GHHotbar.cpp)共用工具、武器、方材和组合绑定。把工具或武器从背包拖入，或右键选「绑定快捷栏」。方材和组合从 B 面板拖入。整理背包不会开始施工。

使用自由光标时，点击底部快捷格切换物品，点击快捷栏下方的宽箭头收起或展开十个格子。收起后数字键和左侧状态条仍可用，快捷格绑定和本局的显示选择都会保留。背包关闭时也可按 **1–9、0** 使用对应格，**0** 为第十格。工具和武器直接拿在手上，构件直接进入放置预览。换回手持物会收起预览。再次按当前格保留已调好的朝向，空槽、变暗的物品和键盘自动重复均不切换。普通背包打开时，数字键只切换所选物品，背包保持打开，不会施工。正在拖动物品时忽略数字键。

| 默认格号 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 物品 | 空 | 试射枪 | 木方 | 石方 | 铲 | 空 | 钻机 | 空 | 空 | 空 |

快捷栏绑定和选取不消耗材料。已失效的组合需要重新选取。

- 在「全部」页左键拖到空格移动，拖到其他物品上交换位置，拖到相同材料上合堆。整理会合并材料并按类型排列。分类页内的整堆换位只改变该页的显示顺序，合堆、拆分和穿戴仍会更新实际库存。
- 按住 **Shift** 取半堆或 **Ctrl** 取一份，拖到目标格，或者单击取出后再点目标格。滚轮微调数量，右键或 **Esc** 取消。拆出的部分不会触发场景放置。
- 单击选择，双击使用，右键打开[操作菜单](Source/GalaxyHavenClient/Private/UI/Inventory/GHBagPopup.cpp)。在地表把武器或工具拖到角色旁的手持栏即可装备，关包后使用，按 **X** 收起。穿戴件可拖到对应部位。
- 普通拖放在松开左键时结束。若背包漏收松键或失去鼠标捕获，本次拖放自动取消，物品留在原位。用 **Shift** 或 **Ctrl** 单击拆出的材料仍可跟随光标，直到放下或取消。
- 在右键菜单选「丢下」会在附近生成包裹，靠近后按 **F** 捡回。其他玩家也可拾取，背包不能重复拥有同一件工具或穿戴件。已穿戴或手持的物品要先卸下。「废弃」仅接受材料，确认后永久删除所选数量。
- 在自有家园或 H1 测试场景，打开地表背包「全部」或「工具」页，右键「私人箱子」，选「建造箱子」，消耗 2 份木材，在身旁空地建造一个空箱。站在自己箱子 3 米以内且无遮挡时按 **E** 存取。服务端检查归属、距离和库存版本。
- 运行 `python Tests/verify_journey.py Hotbar` 验证两名玩家独立设置快捷格。
- 在普通空服的两端执行 `Automation RunTests GalaxyHaven.Network.PackActions`，验证移动窗口、拆分、合并、穿戴、丢下、拾取、取消和确认废弃、右键菜单与双击使用。

下表列出普通服的初始上限和部分来源。营地可买到全部八种原料，具体数量和价格见[商品表](GameData/Economy/Shops.csv)。

| 材料 | 来源 | 背包和私人箱子各自上限 | 单次转移上限 |
| --- | --- | ---: | ---: |
| 木材 | 初始背包 5 份、营地木料点、伐木或拆料工坊 | 1000 | 3 |
| 泥土 | 天然地表下约 2 米内 | 2048 | 64 |
| 石材 | 较深的普通岩层 | 2048 | 64 |
| 铁矿 | 银蓝色矿脉 | 2048 | 64 |
| 铜矿 | 橙褐色矿脉 | 2048 | 64 |
| 木板 | 锯木工单 | 2048 | 64 |
| 金属 | 营地金属点、商店或个人战利品 | 2048 | 64 |
| 砖块 | 砖窑、营地商店或个人战利品 | 2048 | 64 |
| 谷种、谷物、鸡蛋、面粉 | 商店、家园农田、养殖栏和公共工位 | 2048 | 64 |

[材料目录](GameData/README.md#materials)统一库存、交易、配方和掉落。天然实体按开洞前地表计算埋深，依次检查表土、主洞一侧的任务铜矿、[天然矿脉](Source/GalaxyHavenGameplay/Private/Planet/GHOreVeins.h)和基岩。任务铜矿沿变径洞壁延伸。天然矿带沿三维噪声等值面分布，随埋深适度加宽，第二个噪声场将矿带分成富铁段、富铜段和石材间隔。

瞄准时显示命中表面附近的材料，实际收益按整次挖掘或隧道内被移除的实体采样点统计，每点一份。插值带和坍塌掉落的岩块不额外产出。

正式家园重新挖掘时，每份[回填材料](#联机地形改造)最多返还一份。普通服挖掘和开凿仍受背包容量约束，建造消耗方材，制作箱子使用原料。只有所属玩家收到[库存快照](Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryComponent.cpp)。正式角色的背包随[角色存档](#角色存档)恢复。H1 建造测试中的私人箱子、建筑与地形改动只保留在本次专服进程中。

`Automation RunTests GalaxyHaven.Chart.Materials` 验证矿脉种子、重复挖掘、混合回填与材料守恒。服务端的 `GalaxyHaven.Server.HomeScene` 另检查满背包、缺料和重复扣料。

#### 木材转移示例

`build tools` 会先验证 GameTools，再用安装好的静态库编译并运行 [GalaxyHaven 的库存测试](Tests/wood_transfer_test.cpp)。测试直接调用[游戏提交逻辑](Source/GalaxyHavenGameplay/Private/Inventory/WoodTransfer.h)，覆盖部分转移、拒绝、重复请求和数量守恒。

在 GalaxyHaven 根目录执行对应命令。输入 `s` 存入、`t` 取出、`q` 退出，每条命令按回车确认。终端只验证库存逻辑，不启动 UE 或网络。

```powershell
# Windows
& ./Intermediate/GameTools/Win64/current/GameTests/Release/wood_transfer_test.exe --play
```

```bash
# Linux
./Intermediate/GameTools/Linux/current/GameTests/wood_transfer_test --play
```

命令行示例在箱内预放 8 份木材，检查剩余容量小于单次转移量时的行为。

| 操作 | 背包 | 私人箱子 | 预期反馈 |
| --- | ---: | ---: | --- |
| 初始 | 5 | 8 | 可存入 2 份 |
| 存入 | 3 | 10 | 箱子已满，可存入 0 份 |
| 取出 | 6 | 7 | 可再次存入 3 份 |

### 维护构建脚本

[workspace.py](Scripts/workspace.py) 顶部的 `Win64` 和 `Linux` 各自维护工具链版本、编译参数和引擎入口。两个平台共用 `build_tools` 和 `build_target`。每个平台复用一个 `current/` 缓存目录，工具链变化时原地重建。`build tools` 先运行库测试，再安装到 `BuildArtifacts/`，核对安装清单后运行游戏侧测试。`run play --build-if-needed` 保留安装和清单检查，跳过两组 CTest。

[GameTools.Build.cs](Source/ThirdParty/GameTools/GameTools.Build.cs) 负责选择目标平台的头文件和静态库。构建脚本沿用 GameTools 默认启用的全部模块，UE 只链接一个聚合静态库。编译含服务端的目标时，`build` 会校验并按需解压 Random123 v1.14.0 到 BuildArtifacts，缓存 ZIP 在离线重建时仍会校验。仅 Client 和 tools 不下载该库。编辑器自动化测试 `GalaxyHaven.GameTools.InventoryTransfer` 与 `GalaxyHaven.GameTools.Space` 分别检查背包规则和包围盒转换。

`build tools` 会从正式与测试源码收集引用，核对本次安装清单和磁盘文件。若发现缺失，按日志核对锁定提交、实际提交与安装目录。即使旧文件仍在磁盘，也必须由本次安装提供。CTest 的 `GalaxyHaven.GameTools.InstalledAPI` 还会链接并调用球面、地形、背包、建造、工单、战斗、支撑和体素接口。

| Gameplay 接入点 | GameTools 计算 | 游戏负责 |
|---|---|---|
| [天然地形](Source/GalaxyHavenGameplay/Private/Planet/GHInitialTerrain.cpp)与[施工](Source/GalaxyHavenGameplay/Private/Planet/GHHomeTerrain.cpp) | 球面网格、坡度与最陡邻点、局部基准、路径距离与范围、球壳相交、衰减、球壳密度、挖填 | 描述校验、模板、种子、多尺度地貌、地标选址和洞穴布置、矿层、会话改动和联机结算 |
| [气候和水系](Source/GalaxyHavenGameplay/Private/Planet/GHHomeClimate.cpp) | 球面三角形面积分摊、单出口汇流与各点累计水量 | 选择湖泊与保护带，将雨量换算为升，根据流量刻河床并校验生成结果 |
| [局部区块](Source/GalaxyHavenGameplay/Private/Planet/GHChunkStreaming.cpp) | 闭盒与球查询、格点分块、采样范围与改动反查、多观察者合并、优先级和窗口保留 | 坐标换算、范围和帧预算、同分坐标顺序、[调度](Source/GalaxyHavenGameplay/Private/Planet/GHChunkQueue.cpp)、构网与装卸 |
| [随身背包](Source/GalaxyHavenGameplay/Private/Inventory/GHBagSlots.cpp) | 拆分选量、拆合堆、交换、按目标数量调整格位、整理和缩容搬迁 | 物品与穿戴位映射、实例编号、容量和版本 |
| [方材选配](Source/GalaxyHavenGameplay/Private/Building/GHStockSelection.cpp) | 优先选够长的最短整根，需拼接时依次减少损耗和接缝，整组预占 | 材质与规格表、构件几何、[加工报价与扣料](Source/GalaxyHavenGameplay/Private/Inventory/GHStock.cpp) |
| [方材实体](Source/GalaxyHavenGameplay/Private/Building/GHStockSolid.cpp)与[接触](Source/GalaxyHavenGameplay/Private/Building/GHStockContacts.cpp) | 有向盒分离轴判定、交集边界、截面裁剪、相向凸面求交、点投影和共边检测 | 厘米坐标与位姿、容差、原材面号与格点、钻孔余块、穿插截面选择、接头分组和断口历史 |
| [方材与蓝图拖建](Source/GalaxyHavenGameplay/Private/Building/GHDragPlane.h) | 射线投影、锁轴、阵列格数、件数上限和逐格偏移 | 准备局部射线、按步幅取整，方材逐件检查、蓝图整组检查 |
| [构件受击](Source/GalaxyHavenGameplay/Private/Building/GHBlockMaterial.cpp) | 单次命中扣减防护并计算剩余耐久 | 材质、耐久上限、减伤值、命中判断和损毁提交 |
| [支撑与分载](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp) | 有向支撑图索引、最优路径、整数分载及连锁失效 | 选取影响域、识别接面与地锚、计算自重和容量、映射现场槽位并提交 |
| [组合层级](Source/GalaxyHavenGameplay/Private/Building/GHAssemblyGroups.cpp)与[编辑](Source/GalaxyHavenGameplay/Private/Building/GHAssemblyEdit.cpp) | 父子关系与路径预算、现场路径展开和重建、成组与拆组、提取、嵌入和替换时的编号映射 | 实例编号、基准件和位姿、支点重映射、碰撞复核、现场损伤、蓝图编解码与专服提交 |
| [技能授予](Source/GalaxyHavenGameplay/Private/Abilities/GHAbilities.cpp) | 校验技能编号集合，列出应撤销与补授的编号 | 角色换主时清除旧能力与冷却，使用 GAS 按技能簿授予 |
| [训练兽](Source/GalaxyHavenGameplay/Private/Combat/GHTrainingBeast.cpp)与[野外贡献](Source/GalaxyHavenServer/Private/Rewards/GHFieldHunt.cpp) | 核对生命代次、时限和距离 | 训练兽远程贡献到期即失效，野外包含截止时刻。专服复核控制权、视线、任务和奖励归属 |
| [方材加工](Source/GalaxyHavenGameplay/Private/Inventory/GHStock.cpp) | 按原料、产量和剩余仓位计算最大批数及整批消耗 | 材质、规格、库存预留和实际提交。面板在选择或版本变化时重新报价 |
| [生产工单](Source/GalaxyHavenGameplay/Private/Production/GHProductionPlans.cpp) | 按开工时的用量决定完工领成品或中途失厂退原料 | 设施支撑复核、计时和库存提交，整单成功入包后确认领取 |
| [交互目标](Source/GalaxyHavenGameplay/Private/Interaction/GHInteraction.cpp) | 优先选择可执行的操作，再比较距离 | UE 碰撞与视线、目标权限、玩法约束、反馈和提交 |
| [任务进度](Source/GalaxyHavenGameplay/Private/Quest/GHQuestPlans.cpp) | 接单、进度、达标、交单与按确认操作号去重 | 委托目录、接单资格、领取历史、奖励和日志提交 |

GameTools 的锁定提交见[依赖锁](dependencies.yaml)中的 `gametools.revision`。首次运行 `python Scripts/workspace.py setup` 时，若平级目录没有 GameTools，脚本会克隆仓库并检出锁定提交。已有工作树会保留原来的提交和改动。

验证[锁定依赖](docs/module-boundaries.md#lock)时，可将 `GAMETOOLS_ROOT` 指向一个新目录，再运行 `python Scripts/workspace.py setup`、`python Scripts/workspace.py build tools --locked` 和 `python Scripts/workspace.py build all --locked`。锁定模式要求 GameTools 的提交号与依赖文件一致且工作树干净。

### 空间数据转换

[GameToolsSpace.h](Source/GalaxyHavenGameplay/Private/GameToolsSpace.h) 将同一空间中的 UE 向量、四元数和包围盒传给 GameTools，保持原轴序和单位。调用方负责让查询目标与索引处于同一坐标空间。[空间测试](Source/GalaxyHavenGameplay/Private/Tests/GameToolsSpaceTest.cpp) 检查空盒、原点退化盒、点到盒距离和索引范围的往返转换。

[星球坐标适配](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetSpace.h)在星心局部空间以米为单位，`ToPointM` 将 UE 的 `(X, Y, Z)` 映射为 `(Y, Z, −X)`，`FromPointM` 做逆变换。调用方先完成原点平移和厘米到米的换算。

## 代码边界

```mermaid
flowchart TD
    C["GalaxyHavenClient · 输入与预览"] --> G["GalaxyHavenGameplay · 共享规则"]
    S["GalaxyHavenServer · 权限与裁决"] --> G
    G --> U["Unreal · 场景、物理与复制"]
    G --> T["GameTools · 纯 C++ 计算"]
    S --> P["SQLite 角色存档"]
```

| 路径 | 职责 |
| --- | --- |
| [Source/GalaxyHaven](Source/GalaxyHaven) | 主模块与游戏入口 |
| [Source/GalaxyHavenGameplay](Source/GalaxyHavenGameplay) | 双端共享的游戏逻辑和 GameTools 接入 |
| [Source/GalaxyHavenClient](Source/GalaxyHavenClient) | 客户端输入、界面、表现和本地预览 |
| [Source/GalaxyHavenServer](Source/GalaxyHavenServer) | 服务端专属校验、权威状态提交、存档与恢复 |
| [Config](Config) · [Content](Content) · [Plugins](Plugins) | 引擎配置、游戏资源与项目插件 |
| [Scripts](Scripts) · [Tests](Tests) · [docs](docs) | 工作区脚本、工程检查和设计资料 |

专用 Client 与 Server 构建分别排除对端专属模块。Game 和 Editor 目标包含两端模块以便联调，运行时仍须检查权限。以[联机建造工坊](docs/building.md)为例，客户端可以预览，服务端复核权限和占地，最后一起提交建筑与库存变化。

## 版本管理

- 本地开发默认使用现有 GameTools 工作树。版本偏离或存在本地修改时，脚本会提示并继续。
- 可用 `GAMETOOLS_ROOT` 和 `UE_ROOT` 覆盖路径。切换库源码目录、SDK 参数或 `CXXFLAGS` 等构建环境变量时，脚本会在该平台的 `current/` 目录重建缓存。Linux 仍由 UE SDK 配置指定标准库与编译参数。
- 更新依赖锁后，发布前使用 `./Scripts/build.sh all --locked`，要求 GameTools 提交号匹配且工作树干净。UE 仅校验主次版本。
- 升级规则库时先推送 GameTools，再更新本仓库的 `gametools.revision`。依赖文件采用 YAML 1.2 兼容的 JSON 格式，保留双引号和花括号即可由 Python 标准库读取。
