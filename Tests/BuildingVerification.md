# 建造系统联测

2026-12-28 · GameTools 与 GalaxyHaven · Win64

本轮在当前工作区做建造功能验收，不做 P8～P10 性能基线对照。建造主流程、L2 进程复用和 60 ms 延迟回归通过。联动场景 `HomeReopen` 失败。

测试时 GalaxyHaven 为 `4115e10` 加本地未提交改动，GameTools 为 `0c95f03`。UE 5.9 Development。专服 NullRHI，客户端 D3D11 离屏。种子 2026。Windows 上使用 `python3.14`。复测和补测启用 `GH_TEST_MULTIPROCESS=1`，避免客户端停在 UBT 平台检查。

## 1. 第一轮：建造主验收

| 检查 | 结果 |
|---|---|
| 布局检查 | 通过，20/20 |
| GameTools L0（Building / Destruction / Math / Voxel） | 通过，41/41 |
| GameTools 全量 / 安装消费 | 通过，93/93，5/5 |
| 数据表只读检查 | 通过，`tables=17 rows=251` |
| `BuildingServer` | 通过，26 项 Success |
| 建造联机 13 场 | 通过。`UnifiedRace` 首轮启动超时，复测通过 |
| `BlueprintLibrary`、`Mill`、`FacilityServer` | 通过 |
| `HomeReopen` | 失败，复测仍失败 |

### 建造联机

| 场景 | 结果 | 耗时 | 观察结果 |
|---|---|---|---|
| `PlacementInput` | 通过 | 35.2 s | 单件放置，修订 1 |
| `ContinuousPlacement` | 通过 | 26.9 s | 连续放置，修订 2 |
| `BatchPlacement` | 通过 | 28.2 s | 批量放置，修订 1 |
| `UnifiedGUI` | 通过 | 33.3 s | 建造栏操作，修订 1 |
| `UnifiedRace` | 复测通过 | 首轮 200.1 s 超时；复测 29.6 s | 只成交一次，重放、同号异参、过期和恢复通过 |
| `StockHouse` | 通过 | 38.4 s | 双人各加工并支付 5 根，共 10 件 |
| `StockHouseFull` | 通过 | 78.0 s | 首放 265 件，拆门楣后 265，补回后 266；窗框 14，进门、上楼、返回 |
| `StockHouseCraft` | 通过 | 71.3 s | 加工后整屋 265 件，窗框 14 |
| `StockGroup` | 通过 | 81.1 s | 144 件，嵌套组 2 |
| `StockGroup128` | 通过 | 29.5 s | 128 件分页边界 |
| `StockGroup129` | 通过 | 27.6 s | 129 件跨页 |
| `StockEdit` | 通过 | 32.8 s | 修订 3，截短与返料 |
| `StockFall` | 通过 | 29.3 s | 修订 4，6 件，3 组残件 |

L3 首轮 14 场调度共 729.3 秒。`UnifiedRace` 两端停在 `ValidatePlatforms`，等待窗口 190 秒后超时。保留该记录，随后在端口 18042 复测通过。首轮日志为 `Saved/Logs/P01-UnifiedRace-99ntujn9`，复测为 `Saved/Logs/P01-UnifiedRace-t8xijonu`。

### 联动场景

| 场景 | 结果 | 耗时 |
|---|---|---|
| `BlueprintLibrary` | 通过 | 25.0 s |
| `Mill` | 通过 | 30.9 s |
| `FacilityServer` | 通过 | 14.5 s |
| `HomeReopen` | 失败 | 24.5 s；复测 23.0 s 仍失败 |

## 2. 第二轮：复用与延迟

### L2 进程复用

6 个场景、4 次会话，118.6 秒，失败组为空。

| 调度 | 结果 | 耗时 |
|---|---|---|
| `BuildingServer` | 通过，26 项 Success | 19.6 s |
| `PlacementInput` + `BatchPlacement`（共用进程） | 通过 | 34.7 s |
| `StockGroup128` + `StockGroup129`（共用进程） | 通过，128 / 129 件 | 42.2 s |
| `StockEdit` | 通过，修订 3 | 22.0 s |

共用进程的后一场在专服重建世界、客户端重连后执行，业务核对仍通过。

### 60 ms 发包延迟

专服和每个客户端均记录 `PktLag set to 60`。4 场全部通过。

| 场景 | 结果 | 耗时 | 观察结果 |
|---|---|---|---|
| `StockHouse` | 通过 | 32.6 s | 修订 2，10 件，双方各付 5 根 |
| `StockEdit` | 通过 | 27.8 s | 修订 3 |
| `StockGroup` | 通过 | 31.5 s | 144 件，嵌套组 2 |
| `StockFall` | 通过 | 33.3 s | 修订 4，6 件，3 组残件 |

## 3. 失败项

`HomeReopen` 两次都停在同一断言：`Expected '追平期间开挖隧道' to be true.`，位置 `HomeSceneTest.cpp(906)`。

家园关闭前地形修订 11、建筑修订 3。重开后出现 `ServerReopen ready terrain=11`，网格 `c088b999`，双成员残件恢复。客户端设置降落区域后，测试立刻在 `(0,-80,0)` 沿前方挖隧道，`CommitBrush` 返回空。没有出现预期的 `ServerReopen final rev=3 terrain=12`。

同日无客户端的 `HomeScene` 仍能在重开后继续施工。失败集中在客户端开始降落、地形块需求刚切换的这一拍。当前家园按需加载，重开时只装 37 块。`RequireEdit` 在目标块未装上时返回失败，提交接口给出空结果。测试没有等待加载完成再重试。

同机更早一轮 `HomeReopen` 仍通过，日志为 `Saved/Logs/P01-HomeReopen-8f0f5m_a`，结果为 `ServerReopen final rev=3 terrain=12 samples=1162`。本次失败日志为 `Saved/Logs/P01-HomeReopen-ee7a5m0n` 和 `Saved/Logs/P01-HomeReopen-aq8kvqtd`。

## 4. 未覆盖

- P8 显示复用、P9 接头增量、P10 复杂组合的基线采集与跨轮对照
- 2,048 件单批上限的满载联机
- 其余建造场景的延迟回归
- `HomeReopen` 的 80 ms 延迟条件
- 手工操作验收

P8～P10 仍按 [建造基线](BuildingBaseline.md) 做统一验证。本轮只记录功能通过与失败。
