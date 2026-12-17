# GalaxyHaven

一款以星球探索、基地建造和多人角色扮演为目标的游戏。本仓库是 Unreal Engine 工程入口，负责游戏规则、内容、客户端、权威服务器和引擎接入。

**当前进度**　[银河星图](#银河星图)支持生成、导出和游戏内交互，单机与联机均可查看公共航线。单机可进入[私人星球](#私人星球)观察三维地形，降落后以第三人称行走、跳跃、改造地形和[自由建造](#自由建造)。岩层和建筑在失去支撑或过载时会坍塌。星图右上角可切换到[背包与私人箱子](#背包与私人箱子)。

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
| [GameTools](https://github.com/wangshushadow-boop/GameTools) | 可独立测试的计算和规则，当前提供背包转移与空间数学 |
| GalaxyHaven | 组合引擎与规则，管理世界、权限、玩法、资源和状态提交 |

## 构建与运行

Windows 编译完成后，双击根目录的 [打开UE编辑器.bat](打开UE编辑器.bat) 进入工程，或双击 [运行游戏.bat](运行游戏.bat) 以单机模式直接降落私人家园（种子 2026，D3D11，窗口模式）。正常退出时 UE 会保存窗口大小，下次启动沿用。界面和文字随视口尺寸调整。两个脚本优先使用 `UE_ROOT`，未设置时依次查找 `../ThirdPart/UnrealEngine` 和 `../UnrealEngine`。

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
| 单机进入家园 | `python Scripts/workspace.py run standalone` | `./Scripts/run.sh standalone` |
| 本机一服双端 | `python Scripts/workspace.py run multiplayer --seed 2026` | `./Scripts/run.sh multiplayer --seed 2026` |
| 联调服务端 | `python Scripts/workspace.py run server` | `./Scripts/run.sh server` |
| 联调客户端 | `python Scripts/workspace.py run client` | `./Scripts/run.sh client` |

Windows 可将 `python` 换成本机的 `py -3` 或 `python3.14`。Linux 的三个 Shell 脚本只转发参数给 [workspace.py](Scripts/workspace.py)，也可直接用 `python3 Scripts/workspace.py`。

- `setup` 仅在缺少 GameTools 时克隆并检出锁定提交，保留已有工作树的分支和改动。首次 `setup` 或构建 UE 目标会下载 [FastNoiseLite 1.1.1](https://github.com/Auburn/FastNoiseLite/tree/v1.1.1/Cpp) 的 C++ 头文件（MIT），校验 SHA-256 后缓存在 `BuildArtifacts/FastNoiseLite/`，后续可离线复用。
- `build` 支持 `tools`、`editor`、`game`、`client`、`server` 和 `all`（默认）。所有 UE 目标均先构建规则库，再按 Development 配置编译。
- `run` 要求已编译 UnrealEditor 和 GalaxyHavenEditor。联调使用编辑器的 `-server` 与 `-game` 模式，独立打包和部署尚未接入。

### 本机联机调试

Windows 双击 [启动联机调试.bat](启动联机调试.bat)。脚本先启动仅监听本机的编辑器服务端（种子 2026），等它开始监听后，再打开两个窗口连接实际端口。两个客户端使用独立的窗口设置，默认进入同一张公共星图。可在一个窗口存入木材，检查另一个窗口的背包与私人箱子仍为 5 和 8。私人星球仍限单机。

每次启动的日志保存在 `Saved/Logs/NetDebug-*/`。在 `Server.log` 中查找两条 `Join succeeded`，在 `Client1.log` 和 `Client2.log` 中核对 `GalaxyHaven chart ready` 的种子和星球数。结束时关闭两个客户端和服务端日志窗口。需要分开启动时，可在不同终端运行 `run server` 和 `run client`，客户端可加 `--address 127.0.0.1:7777`。

### 银河星图

#### 游戏内操作

构建编辑器目标后，在编辑器点击运行，或在游戏根目录执行 `python Scripts/workspace.py run standalone --seed 2026`。单机默认进入第三人称，点击右上角“星图”打开银河星图。联机默认进入公共星图。星图右上角可切换背包，返回时保留选择和视角。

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

[UE 世界子系统](Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxySubsystem.cpp)在单机或服务端进入世界时生成公共星图。可用 `python Scripts/workspace.py run server --seed 3141` 或地图 URL 参数 `?GalaxySeed=3141` 指定种子。[GameState](Source/GalaxyHavenGameplay/Public/Galaxy/GHGalaxyGameState.h)向客户端同步公共星球和上游航线。客户端不重新抽样，日志中可搜索 `GalaxyHaven chart ready`。

### 私人星球

双击 `运行游戏.bat` 或在编辑器以单机模式运行。单机启动自动进入 **H1 私人家园** 并降落。点击右上角“全景”进入轨道视角，左键拖动环绕，滚轮调整距离。“近看岩洞”对准洞口，“重置视角”复位。点击“星图”离开家园，选中“我的家园”后点击右侧“进入私人星球”可再次进入轨道视角。

从星图进入家园时，点击右上角 **降落地表** 或按 **Home**。降落后默认鼠标环视，屏幕中心为瞄准点。

| 操作 | 效果 |
| --- | --- |
| WASD 或方向键 | 相对镜头在球面上移动，角色朝行进方向转身 |
| Shift / 空格 | 按住 Shift 快跑，按空格跳跃 |
| 移动鼠标 | 自由环视，水平与俯仰均可连续旋转 |
| 滚轮 | 平滑拉近拉远，远处焦点逐渐转向球心 |
| V / Home | 在同一场景内切到整星距离，或回到跟随角色的默认距离与俯角 |
| Esc 或鼠标右键 | 在环视和光标模式间切换。光标模式下可点工具栏、拖动转向、在指针处施工。再按一次或点右上角“恢复环视”即可继续，保留当前朝向和缩放 |
| M | 离开家园并返回星图，结束本次访问 |

右上角“全景”仍可进入独立观察模式，点击“继续行走”回到同一角色。跟随相机允许穿过地表和建筑。环视时相机偏向肩侧，避免遮挡准星。贴近人物时会隐藏自身模型，拉远后恢复。拉远观察不扩大施工权限。

[地表角色](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp)使用 UE 角色移动组件与球形重力。[客户端](Source/GalaxyHavenClient/Private/Planet/SGHPlanetView.cpp)沿球面传递镜头朝向，按对数距离阻尼缩放，按星球半径调整焦点过渡。交互参考 gamekit 的 Nautilus，不依赖该仓库运行。

[角色外观](Source/GalaxyHavenClient/Private/Planet/GHExplorerSuit.cpp)使用 UE 第三人称模板的 Quinn 和 ABP_Unarmed。构建编辑器或游戏时，`Scripts/workspace.py` 从本地 UE 的 `Templates/TemplateResources/High/Characters` 准备角色资源。生成的 `Content/Characters/Mannequins` 不提交 Git。新工作树先执行 `python Scripts/workspace.py build editor`。

H1 复用星表中的家园位置和地表种子，单机基准直径固定 200 米，山脊和低地在半径 100 米的基准面上起伏。离线导出的随机直径规则保持不变。用 `python Scripts/workspace.py run standalone --seed 3141` 可观察另一组地貌。联机仍只同步 25 颗公共星球，尚未接入家园归属和访问权限。

降落后，按 Esc 释放光标，在底部选择工具，瞄准角色 12 米内可见的地形，**单击鼠标左键**施工一次。光标模式下拖动只转动镜头。

| 工具 | 操作 |
| --- | --- |
| 挖掘 | 默认选中，在命中处挖去半径 2.5 米的球形区域。 |
| 填充 | 在命中处填入同样大小的土石。若可能覆盖角色、建筑或落石，请调整位置。 |
| 开凿隧道 | 从命中处沿瞄准方向开凿，半径 2.5 米，两端为半球，中心线长 5 米。走近洞口，继续点击洞底即可延伸。 |

**观察坍塌**　找一块平地，选“填充”，对准隆起的顶部连续堆出一根岩柱。退到侧面，用“开凿隧道”横向切穿柱腰。若边缘仍有连接，用“挖掘”切掉剩余连接。上半段会向球心掉落，碰到斜坡后可能翻滚。普通短隧道周围的岩层可以分担重量，不一定会塌。

单机中返回星图再进家园，保留建筑、地形修改、岩块姿态和速度，离开期间暂停岩块模拟。退出游戏或重载世界后恢复初始家园。暂不支持联机编辑、磁盘存档、水体模拟或对脱落刚体再次开凿。

[地形规则](Source/GalaxyHavenGameplay/Private/Planet/GHHomeTerrain.cpp)在星球局部米制空间生成三维密度场和两条天然岩洞，稀疏记录修改过的采样点。[角色](Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp)校验命中、距离、遮挡和填土安全范围。[客户端](Source/GalaxyHavenClient/Private/Planet/GHPlanetMesh.cpp)以 1 米间距分块运行 Marching Cubes，转为 UE 厘米坐标，以高度、坡度和光照计算顶点色。蓝色表示低地。首次进入时在后台生成网格，施工后只更新受影响的 24 米区块及边界的网格和碰撞。

[岩层支撑](Source/GalaxyHavenGameplay/Private/Planet/GHHomeSupport.cpp)使用局部静力近似。挖去实体采样后，在切口外围 8 米内按六个面的连接关系传递自重与弯矩，检查切口附近的承重截面。当前游戏参数为密度 2600 kg/m³、重力加速度 9.8 m/s²、等效强度 4 MPa。模型只近似局部断裂，不求解连续材料的完整应力场。

失去连接的判断会越过局部窗口，沿实体查找到深层基岩的路径。为避免把行星主体误判为碎块，200 米家园中搜索到 125000 个相连实体采样时也视为主体。[岩块](Source/GalaxyHavenGameplay/Private/Planet/GHFallenRock.cpp)按相连形状拆分，每块各轴最长 6 米，用组合盒近似碰撞。在 UE Chaos 中按质量和朝向球心的重力模拟掉落、碰撞与翻滚。

#### 自由建造

降落后按 **B** 或点击底部“建造”切换工具栏。瞄准 12 米内的目标，绿色线框表示可放置，红色线框和提示说明当前限制。单击左键放置，拖动转向，再按 **B** 返回地形工具。

| 构件 | 放置方法 |
| --- | --- |
| 地基 | 瞄准地面，按 **R** 每次旋转 15°。地基为 4 米见方，沿当地球面切平面铺设。基座根据中心、四角和四边的地面高度自动调整深度。瞄准已有地基的边可向外拼接，地板保持齐平。 |
| 立柱 | 瞄准地基的角，按 **R** 切换到下一个角。 |
| 墙壁 | 瞄准地基的边，按 **R** 切换边。四角预留立柱位置，可空出一边作为入口。 |
| 横梁 | 选择有墙壁或端点有立柱的边，按 **R** 切换边。 |
| 屋顶 | 覆盖整块地基。先搭好能分担屋顶重量的支撑，例如两根对角立柱。 |
| 拆除 | 瞄准要移除的构件，确认红框后单击左键。也能清理倒塌后的残件。 |

[Gameplay 放置规则](Source/GalaxyHavenGameplay/Private/Building/GHHomeBuilding.cpp)检查吸附位置、地面、占用和承重。提交时由单机权威角色重新检测瞄准射线，沿用 12 米限制。预览不提交修改。[客户端](Source/GalaxyHavenClient/Private/Building/GHBuildingView.cpp)绘制预览、创建模型与碰撞。当前自由建造不扣材料，拆除不返还资源。

#### 建筑承重和坍塌

**试拆立柱**　搭一块地基、四根立柱和一块平屋顶。拆掉一根时其余三根仍可分担重量。继续拆到只剩一根时，屋顶连接会因悬挑弯矩过大而断开。也可以在地形模式从侧面开凿，挖空基座下的岩土。坍塌后，同一局游戏中返回星图再进入会保留残件姿态与速度。

[承重计算](Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)按一块地基上的构件建立支撑关系。屋顶向梁和立柱传力，梁连接同侧墙体和端柱，墙柱再把载荷传到地基。多处支撑均分自重，单支点悬挑另检查弯矩。失稳后重复计算，直到剩余结构稳定。地形更新时检查受影响地基的九个接触点，校验接触区承载力和重心投影。相邻地基独立承重。

[刚体模拟](Source/GalaxyHavenGameplay/Private/Building/GHBuildingPhysics.cpp)只对脱落构件启用 Chaos，施加指向球心的重力。岩块或建筑残件的强烈撞击也可能破坏接头。质量、承重和冲击阈值是玩法参数。这里只近似静载和接头破坏，未模拟材料变形、构件内部碎裂、角色活载及跨地基传力。

单机首次自动降落后，在控制台运行 `Automation RunTests GalaxyHaven.Chart` 可验证默认视角、键盘焦点、星图、地形、岩层坍塌、建造与重进家园。用 `Automation RunTests GalaxyHaven.Chart.Structure` 检查承重规则，`Automation RunTests GalaxyHaven.Chart.Building` 检查放置、拆柱、建筑坍塌与基座下落。启动时添加 `-HomeScreenshots` 可在 `Saved/Screenshots/` 查看测试截图。

### 背包与私人箱子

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

UE 的默认游戏模式给每个玩家控制器附加独立的[背包组件](Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryComponent.cpp)。在编辑器中启动游戏，或用两个终端运行服务端和客户端。[客户端面板](Source/GalaxyHavenClient/Private/Inventory/GHInventoryPanel.cpp)显示可转数量，服务端按当前库存和版本重新计算，每次最多转移 3 份。只有所属玩家收到库存快照。

| 操作 | 背包 | 私人箱子 | 预期反馈 |
| --- | ---: | ---: | --- |
| 初始 | 5 | 8 | 可存入 2 份 |
| 存入 | 3 | 10 | 箱子已满，存入按钮禁用 |
| 取出 | 6 | 7 | 可再次存入 3 份 |

联调时另开一个客户端，确认其库存仍为 5 和 8。每人仅有两个固定木材槽，库存随控制器创建和销毁。当前不含共享箱子、世界交互或跨会话存档。

### 维护构建脚本

[workspace.py](Scripts/workspace.py) 顶部的 `Win64` 和 `Linux` 各自维护工具链版本、编译参数和引擎入口。两个平台共用 `build_tools` 和 `build_target`。缓存按平台与工具链分开，只有测试通过才安装到 `BuildArtifacts/`。

[GameTools.Build.cs](Source/ThirdParty/GameTools/GameTools.Build.cs) 负责选择目标平台的头文件和静态库。构建脚本显式启用 Inventory 与 Math，UE 仍只链接一个聚合静态库。编辑器自动化测试 `GalaxyHaven.GameTools.InventoryTransfer` 与 `GalaxyHaven.GameTools.Space` 分别检查背包规则和坐标转换。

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
