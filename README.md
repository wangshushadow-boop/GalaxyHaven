# GalaxyHaven

一款以星球探索、基地建造和多人角色扮演为目标的游戏。本仓库是 Unreal Engine 工程入口，负责游戏规则、内容、客户端、权威服务器和引擎接入。

**当前进度**　[银河星图](#银河星图)支持生成、导出和游戏内交互，单机与联机均可查看公共航线。右上角可切换到[背包与私人箱子](#背包与私人箱子)。UE 使用引擎自带的 Entry 空地图，尚无可登陆地表。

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

Windows 编译完成后，双击根目录的 [打开UE编辑器.bat](打开UE编辑器.bat) 进入工程，或双击 [运行游戏.bat](运行游戏.bat) 直接以单机模式进入星图（种子 2026，D3D11，1280 × 800 窗口）。两个脚本优先使用 `UE_ROOT`，未设置时依次查找 `../ThirdPart/UnrealEngine` 和 `../UnrealEngine`。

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
| 单机查看星图 | `python Scripts/workspace.py run standalone` | `./Scripts/run.sh standalone` |
| 联调服务端 | `python Scripts/workspace.py run server` | `./Scripts/run.sh server` |
| 联调客户端 | `python Scripts/workspace.py run client` | `./Scripts/run.sh client` |

Windows 可将 `python` 换成本机的 `py -3` 或 `python3.14`。Linux 的三个 Shell 脚本只转发参数给 [workspace.py](Scripts/workspace.py)，也可直接用 `python3 Scripts/workspace.py`。

- `setup` 仅在缺少 GameTools 时克隆并检出锁定提交，保留已有工作树的分支和改动。
- `build` 支持 `tools`、`editor`、`game`、`client`、`server` 和 `all`（默认）。所有 UE 目标均先构建规则库，再按 Development 配置编译。
- `run` 要求已编译 UnrealEditor 和 GalaxyHavenEditor。联调时在两个终端分别启动服务端和客户端，后者可加 `--address 127.0.0.1:7777`。联调使用编辑器的 `-server` 与 `-game` 模式，独立打包和部署尚未接入。

### 银河星图

#### 游戏内操作

构建编辑器目标后，在编辑器点击运行，或在游戏根目录执行 `python Scripts/workspace.py run standalone --seed 2026`。游戏默认显示星图，右上角切换背包，返回时保留选择和视角。

- 滚轮以指针位置为中心缩放，范围 65%～600%。按住左键拖动平移。
- 左键点选星球会高亮从主星出发的途经航线，右侧显示编号、名称、类型、直径、资源或设施、通行规则和路线。球体插画只用于导航。
- “定位选中星球”将星球移至画布中心，至少放大到 200%。“重置视图”恢复全图和 100% 缩放，保留当前选择。

[客户端画布](Source/GalaxyHavenClient/Private/Galaxy/SGHGalaxyCanvas.cpp)使用 Slate 局部坐标绘制和命中。背景星尘和球体纹理在收到星图时创建，拖动与缩放不重新生成。使用有渲染的 `-game` 实例，保持星图打开，在控制台运行 `Automation RunTests GalaxyHaven.Chart` 可检查投影和鼠标操作。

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

[UE 世界子系统](Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxySubsystem.cpp)在单机或服务端进入世界时生成公共星图。可用 `python Scripts/workspace.py run server --seed 3141` 或地图 URL 参数 `?GalaxySeed=3141` 指定种子。[GameState](Source/GalaxyHavenGameplay/Public/Galaxy/GHGalaxyGameState.h)向客户端同步公共星球和上游航线。客户端不重新抽样，日志中可搜索 `GalaxyHaven chart ready`。私人家园仅供离线预览，当前未接入归属存储、准入校验或实际跃迁。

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
