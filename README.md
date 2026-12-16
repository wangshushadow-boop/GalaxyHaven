# GalaxyHaven

一款以星球探索、基地建造和多人角色扮演为目标的游戏。本仓库是 Unreal Engine 工程入口，负责游戏规则、内容、客户端、权威服务器和引擎接入。

**当前进度**　项目骨架已建立。可独立构建 GameTools 并运行规则测试。UE 工程使用引擎自带的 Entry 空地图，尚无可玩星球。编辑器、客户端与专用服务器仍需在 UE 5.9 源码环境中实机验证。

## 工作区

三个 Git 仓库平级管理。各自保存提交历史，游戏仓库通过 [dependencies.yaml](dependencies.yaml) 指定依赖位置和版本。

```text
Workspace/
├── UnrealEngine/    UE 5.9 源码与编译工具
├── GameTools/       独立 C++17 规则库
└── GalaxyHaven/     当前游戏工程与构建脚本
```

| 仓库 | 分工 |
| --- | --- |
| [UnrealEngine](https://github.com/UnrealEngine/UnrealEngine) | 引擎、编辑器、渲染、物理、角色移动与网络复制 |
| [GameTools](https://github.com/wangshushadow-boop/GameTools) | 可独立测试的计算和规则，当前实现同类物品转移数量计算 |
| GalaxyHaven | 组合引擎与规则，管理世界、权限、玩法、资源和状态提交 |

## 快速开始

脚本当前面向 **Linux x86_64**，需要 Git、Python 3.9+、CMake 3.20+ 和 C++17 编译器。以下命令可在没有 UE 的环境中执行。

```bash
git clone https://github.com/wangshushadow-boop/GalaxyHaven.git
cd GalaxyHaven
./Scripts/setup.sh
./Scripts/build.sh tools
python3 Tests/check_layout.py
```

首次执行 `setup.sh` 时，如果不存在平级 GameTools 目录，脚本会克隆仓库并检出锁定提交，初始为分离 HEAD。要修改该库时，请先在该仓库切换到开发分支。已有工作树会保留当前分支和改动。UE 由开发者单独安装。

构建脚本会编译并测试 GameTools，把头文件和静态库安装至 `BuildArtifacts/GameTools/Linux/`，供 [UE 外部模块](Source/ThirdParty/GameTools/GameTools.Build.cs) 链接。构建产物留在本地。

## 构建与运行 UE

准备 UE 5.9 源码版，按引擎说明完成依赖安装并编译 UnrealEditor。项目按 UE 5.9 构建规则配置。若源码目录不在默认位置，用 `UE_ROOT` 指向包含 `Engine/` 的仓库根目录。

```bash
./Scripts/build.sh editor
./Scripts/run.sh editor
```

| 构建命令 | 目标 |
| --- | --- |
| `./Scripts/build.sh tools` | 只构建、测试并安装 GameTools |
| `./Scripts/build.sh editor` | GalaxyHavenEditor |
| `./Scripts/build.sh game` | GalaxyHaven |
| `./Scripts/build.sh client` | GalaxyHavenClient |
| `./Scripts/build.sh server` | GalaxyHavenServer |
| `./Scripts/build.sh` | 依次构建规则库与全部四个 UE Development 目标 |

以下命令在两个终端中运行，使用已编译的编辑器进行本地联调。

```bash
# 终端一
./Scripts/run.sh server

# 终端二
./Scripts/run.sh client --address 127.0.0.1:7777
```

联调使用 UnrealEditor 的 `-server` 和 `-game` 模式。独立 Client 和 Server 的内容烘焙、打包与部署后续接入。编辑器内的自动化测试 `GalaxyHaven.GameTools.InventoryTransfer` 用于验证游戏模块对静态库的实际调用。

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
- 可用 `GAMETOOLS_ROOT` 和 `UE_ROOT` 覆盖路径。更换库源码目录后如 CMake 缓存仍指向旧位置，可清理本项目的 `Intermediate/GameTools/` 后重建。
- 发布前使用 `./Scripts/build.sh all --locked`，要求 GameTools 提交号匹配且工作树干净。UE 仅校验主次版本。
- 升级规则库时先推送 GameTools，再更新本仓库的 `gametools.revision`。依赖文件采用 YAML 1.2 兼容的 JSON 格式，保留双引号和花括号即可由 Python 标准库读取。
