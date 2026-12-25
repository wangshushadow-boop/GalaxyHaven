"""核对建造快照、施工版本序列和蓝图跨进程恢复。"""
import re

from journey_catalog import catalog_size
from journey_logs import read_log

SINGLE_BUILDER = {"ModuleFit", "BlueprintLibrary", "PlacementInput", "ContinuousPlacement", "DragWall", "BatchPlacement"}
FREE_BUILD = {"SiteRebuild": 5, "SnapPlacement": 5, "FreePlacement": 7, "MultiLevel": 15, "ThreeStorey": 3, "OpenHeight": 34, "CoBuildHouse": 13, "SpiralSteps": 2, "ThreeStoreyHouse": 77, "PlacementReplay": 13}
# 仅为同步和重建场景准备单次结构损失。专服按版本、构件、残件组依次执行。
STRUCTURE_LOSSES = {
    "Collapse": "4-3-0+5-4-4", "LateJoin": "4-3-0+5-4-4", "Tow": "4-2-2",
    "SiteRebuild": "2-2-0+3-1-0", "MultiLevel": "13-8-8", "PlacementReplay": "12-8-8",
    "BlueprintCapture": "8-8-0", "BlueprintRecovery": "1-2-0+3-3-0",
    "BlueprintRebuild": "2-3-0+4-4-0+5-2-0+6-1-0", "BlueprintMill": "2-1-1", "BlueprintMillReady": "2-1-1",
}
SIEGE = {"WallReplace": 6, "WallVariant": 8, "BlockSiege": 8}
# 每条记录按公开版本、根编号、新增数、保留数、石材数、原址修订号核对。
BLUEPRINT_COMMITS = {
    "BlueprintCapture": [(10, 1, 1, 7, 0, 2)],
    "BlueprintReload": [(1, 1, 8, 0, 0, 1)],
    "BlueprintPlace": [(1, 1, 13, 0, 2, 1)],
    "BlueprintRace": [(1, 1, 13, 0, 2, 1)],
    "BlueprintRebuild": [(1, 1, 3, 0, 1, 1), (4, 1, 1, 2, 1, 2), (8, 5, 3, 0, 1, 3)],
    "BlueprintRecovery": [(1, 1, 2, 0, 1, 1), (3, 1, 1, 1, 1, 2), (5, 1, 1, 1, 1, 3)],
    "BlueprintCollapse": [(1, 1, 4, 0, 0, 1)],
    "BlueprintImpact": [(1, 1, 2, 0, 0, 1)],
    "BlueprintRoots": [(1, 1, 6, 0, 0, 1)],
    "BlueprintRootImpact": [(1, 1, 6, 0, 0, 1)],
    "BlueprintMill": [(1, 1, 1, 0, 0, 1), (4, 2, 1, 0, 0, 2)],
    "BlueprintMillReady": [(1, 1, 1, 0, 0, 1), (4, 2, 1, 0, 0, 2)],
}
BLUEPRINT = {"BlueprintCapture": 10, "BlueprintReload": 1, "BlueprintPlace": 1, "BlueprintRace": 1,
             "BlueprintRebuild": 8, "BlueprintRecovery": 5, "BlueprintCollapse": 5,
             "BlueprintImpact": 2, "BlueprintRoots": 2, "BlueprintRootImpact": None, "BlueprintMill": 4, "BlueprintMillReady": 4}
BUILDING = {**FREE_BUILD, **SIEGE, **BLUEPRINT, "ModuleFit": 6, "AssemblyRecovery": 4, "AssemblyRefit": 3, "MultiSupport": 7, "BatchPlacement": 1, "ContinuousPlacement": 2, "DragWall": 9, "Impact": 6, "Tow": 5, "Platform": 6, "Building": 6, "Collapse": 8, "Footing": 5, "LateJoin": 8, "Joint": 6,
            "PlacementInput": 6, "GridSupport": None, "JointBridge": None, "Wall": 5, "Blast": 5, "WinchAnchor": 5}
# 种子 2026。36×21 墙域，横切留上下各 80 格，双发爆破留 85 + 1 格，绞盘沿第 16 列切断。
# Platform 为四块完整地基和一面槽 2 的墙。第六版墙号 5，原墙 20×13，居中挖去 8×11 门洞。
BUILDING_CRC = {"Platform": "99ca4857", "Building": "8bea51cd", "Collapse": "a476f928", "Footing": "2b04572e",
                "LateJoin": "a476f928", "Wall": "36a935e9", "Blast": "e257e6a6", "WinchAnchor": "d7de43bf"}
BUILDING_SERVER = ("Server.HomeScene", "Server.HouseScene", "Chart.Structure", *("GameTools." + name for name in (
    "Construction", "AssemblyGroups", "AssemblySockets", "AssemblyEdit", "AssemblyRefit", "ModuleGround", "SupportGraph", "PartFit", "CurvedTower", "AssemblyBounds", "MaterialSwap", "ThreeStoreyHouse", "MultiStorey", "StairClearance", "WallGrid20", "DrillSeams", "BlockSections",
    "BlueprintRules", "BlueprintLoad", "BlockGeometry", "BlockGrid", "BlockIntegration", "BlockMaterial", "BlockReplica", "BlockScale", "BlockShell", "WallReplacement", "WallCatalog",
    "Building", "BuildingPages", "BuildingReplica", "BuildingPostJoint", "FreeBuilding", "Collapse", "Blast", "Impact",
    "GridReplica", "GridSupport", "Wall", "WallOpenings", "WallStroke", "WallSupport", "Winch")))


def root_impacts(data):
    """只用真实超阈值撞击与队列结算推导后续版本，不从最后一条公开状态倒推。"""
    impacts = re.findall(r"GalaxyHaven impact source=(\d+) target=(\d+) impulse=([\d.]+) threshold=([\d.]+) "
                         r"queued=1 rev=(\d+)", data)
    batches = re.findall(r"GalaxyHaven impact step targets=(\d+) pending=(\d+) rev=(\d+)", data)
    groups = [int(g) for g in re.findall(r"GalaxyHaven debris active group=(\d+) boxes=", data)]
    detached = {1}
    revision = 2
    for size, pending, published in batches:
        targets = set()
        for source, target, impulse, threshold, base in impacts:
            if int(base) != revision:
                continue
            if (int(source) not in detached or int(target) not in (2, 3, 4) or int(target) in detached or
                    float(impulse) < float(threshold) or float(threshold) <= 0):
                return None
            # 同一刚体可有多个接触点，同一步只应形成一个目标。
            targets.add(int(target))
        if not targets or int(size) != len(targets) or int(pending) or int(published) != revision + 1:
            return None
        detached.update(targets)
        revision += 1
    if (any(not 2 <= int(hit[4]) < revision for hit in impacts) or sorted(groups) != sorted(detached) or
            data.count("GalaxyHaven support rev=2 floors=1 changes=3 groups=1") != 1):
        return None
    return revision, 4 - len(detached)


def drill_revisions(session, case):
    """每轮先拒绝一笔旧操作。两端要观察到相同的清场区间，每刀只推进一个版本。"""
    rounds = {"GridSupport": [(37, 3, 0)], "BlockRepair": [(7, 2, 2)],
              "JointBridge": [(8, 2, 2), (4, 3, 3)]}[case]
    server = read_log(session / "Server.log")
    peers = [read_log(session / f"Client{i}.log") for i in (1, 2)]
    cleared = [re.findall(r"NetworkDrill cleared player=(\d+) target=(\d+) group=(\d+) "
                          r"start=(\d+) end=(\d+) cuts=(\d+)", data) for data in peers]
    if any(len(rows) != len(rounds) for rows in cleared):
        print("缺少双端清场记录", cleared)
        return None
    ends = [0]
    for (gap, target, group), a, b in zip(rounds, *cleared):
        start = ends[-1] + gap
        end = int(a[4])
        action = "Clear" if group else "Dismantle"
        denial = rf"NetworkDrill rejected player=\d+ action={action} target={target} group={group} rev={start}\b"
        invalid = rf"building decision .* target={target} .* expected={start} terrain=\d+ result=10 id=0 rev={start} replay=0\b"
        if (a[0] == b[0] or a[1:] != b[1:] or end <= start or
                tuple(map(int, a[1:])) != (target, group, start, end, end - start) or
                len(re.findall(invalid, server)) != 1 or
                sum(len(re.findall(denial, data)) for data in peers) != 1):
            print("旧操作拒绝或清场版本错误", a, b)
            return None
        ends.append(end)
    # 积木桥的一小片可能一刀清空，柱子和连廊则必须实际覆盖中途保留余料的路径。
    if case != "BlockRepair" and all(int(row[5]) == 1 for row in cleared[0]):
        print(case, "未发生多次钻切")
        return None
    return ends[1:]


def verify_building(session, case):
    """逐版本核对构件数与 CRC。晚加入端只对照加入及恢复时的快照版本。"""
    actors = ["Server", "Client1"]
    if case not in SINGLE_BUILDER:
        actors.append("Client2")
    traces = {}
    tuning = set()
    scenes = set()
    winners = []
    bridge_replays = []
    targets = set()
    collapse_groups = 0
    final_revision = BUILDING[case]
    if case in ("GridSupport", "JointBridge"):
        ends = drill_revisions(session, case)
        if not ends:
            return False
        final_revision = ends[-1] + (7 if case == "GridSupport" else 3)
    fixed_roots = 0
    wall_version = None
    builders = set()
    assembly_roles = {}
    submissions = []
    recovered = 0
    for actor in actors:
        data = read_log(session / f"{actor}.log")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene or "GalaxyHaven support mismatch" in data:
            print(actor, "地表摘要缺失或支撑分组不一致")
            return False
        scenes.add(scene[1])
        settings = re.search(r"GalaxyHaven placement tuning (.+)", data)
        if not settings:
            print(actor, "缺少建造参数同步记录")
            return False
        tuning.add(settings[1].strip())
        rows = re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+) pose=(\w+)", data)
        traces[actor] = [(int(r), int(n), crc, pose) for r, n, crc, pose in rows if int(r) > 0]
        if case in BLUEPRINT and actor == "Server":
            commits = re.findall(r"blueprint committed root=(\d+) added=(\d+) kept=(\d+) stone=(\d+) "
                                 r"rev=(\d+) inventory=[1-9]\d* siteRev=(\d+)", data)
            bill = [(int(r), int(root), int(added), int(kept), int(stone), int(site))
                    for root, added, kept, stone, r, site in commits]
            if bill != BLUEPRINT_COMMITS[case]:
                print("专服蓝图账单不符", bill, BLUEPRINT_COMMITS[case])
                return False
        if actor == "Server" and case in ("BlueprintPlace", "BlueprintCollapse"):
            count = 13 if case == "BlueprintPlace" else 4
            if not re.search(rf"GalaxyHaven D4 floor=1 nodes={count} edges=\d+ status=0 overload=\d+", data):
                print("缺少 D4 承重分析")
                return False
            if case == "BlueprintCollapse":
                checks = re.findall(r"GalaxyHaven D5 floor=1 status=0 .*? predicted=\[(.*?)\] actual=\[(.*?)\] equal=(\d)", data)
                # 同一批成员可以组成一个刚体或多个刚体，按“组号/成员号”核对两端的独立预测。
                if not checks or checks[-1][1] not in ("3/3,3/4", "3/3,4/4"):
                    print("缺少 D5 连锁对照或实际脱落组不符", checks)
                    return False
                if any((predicted == actual) != (equal == "1") for predicted, actual, equal in checks):
                    print("D5 对照结果与组成员不一致", checks)
                    return False
                collapse_groups = len({item.split("/")[0] for item in checks[-1][1].split(",")})
                print("D5 预测组与实际组", checks, flush=True)
        if case in ("BlueprintRoots", "BlueprintRootImpact"):
            if actor == "Server":
                if case == "BlueprintRoots" and (data.count("footing retry roots=") != 1 or
                        data.count("footing recovered rev=2") != 1):
                    print("撤锚生成残件失败后未按原编号重算并唯一发布")
                    return False
                result = root_impacts(data)
                if not result or (case == "BlueprintRoots" and result != (2, 3)) or (
                        case == "BlueprintRootImpact" and result[0] < 3):
                    print("地基失支、后续撞击和实际脱落组不符", result)
                    return False
                final_revision, fixed_roots = result
            else:
                dig = re.search(r"NetworkBlueprintRoots harvest=(\d+) before=(\d+)", data)
                outcome = re.search(r"NetworkBlueprintRoots fixed=(\d+) harvested=(\d+) after=(\d+)", data)
                if not outcome or int(outcome[1]) != fixed_roots:
                    return False
                if actor == "Client1" and (not dig or outcome[2] != dig[1] or int(outcome[3]) != int(dig[2]) + int(dig[1])):
                    return False
                if actor == "Client2" and (dig or int(outcome[2])):
                    return False
        if actor == "Server" and case == "BlueprintImpact":
            injected = re.findall(r"NetworkBlueprintImpact concurrent=2 impulse=([\d.]+)", data)
            applied = re.findall(r"GalaxyHaven release group=2 impulse=([\d.]+) applied=([\d.]+)", data)
            if (len(injected) != 1 or len(applied) != 1 or applied[0][0] != injected[0] or float(applied[0][1]) <= 0
                    or data.count("impact step targets=1 pending=0 rev=2") != 1 or "winch overload id=2" in data):
                print("同一步绞盘与撞击未唯一结算", injected, applied)
                return False
        if case in ("BlueprintMill", "BlueprintMillReady"):
            ready = int(case == "BlueprintMillReady")
            if actor == "Server" and (data.count("NetworkBlueprintMill protected=1 queued=1") != 1 or
                                      data.count("Drill blocked reason=MillInUse id=1 rev=1") != 1):
                return False
            if actor == "Client1" and f"NetworkBlueprintMill drill protected=1 ready={ready}" not in data:
                return False
            if actor == "Client1" and f"NetworkBlueprintMill collected ready={ready} wood={0 if ready else 2} plank={ready}" not in data:
                return False
        if case in BLUEPRINT and actor != "Server":
            ready = re.search(rf"Network{case} OK player=(\d+) revision={final_revision} "
                              r"writer=([01]) won=([01]) sites=(\d+) spent=(\d+) walk=(\d+)\b", data)
            if not ready or ready[1] in builders or ready[2] != str(int(actor == "Client1")):
                print(actor, "蓝图测试未完成或角色重复")
                return False
            builders.add(ready[1])
            owner = int(ready[3] if case == "BlueprintRace" else ready[2])
            cost = sum(row[4] for row in BLUEPRINT_COMMITS[case])
            if int(ready[4]) != owner or int(ready[5]) != owner * cost or int(ready[6]) != (12 if case == "BlueprintPlace" else 0):
                print(actor, "原址、材料变化或楼梯通行不符", ready.groups())
                return False
            if case == "BlueprintRace":
                winners.append(ready[3])
                target = re.search(r"NetworkBlueprintRace target=(.+) turns=(\d+)", data)
                if not target:
                    return False
                targets.add(target.groups())
            if case == "BlueprintCollapse" and f"NetworkBlueprintCollapse groups={collapse_groups} members=2" not in data:
                return False
            if case == "BlueprintRecovery":
                recovered += data.count("NetworkBlueprintRecovery recovered=5 ignored=4")
        if case == "Blast" and actor != "Server":
            # 重放会再次检查同一版本，单独核对三次真正改变墙面的操作。
            retained = re.findall(r"NetworkBlast rev=(\d+) radius=\S+ solid=(\d+) nextBoxes=\d+ unchanged=0", data)
            if retained != [("3", "259"), ("4", "142"), ("5", "85")]:
                print(actor, "默认爆破留存格数异常", retained)
                return False
        if case in SIEGE:
            if actor != "Server":
                ready = re.search(rf"Network{case} OK player=(\d+) revision={SIEGE[case]}\b", data)
                if not ready or ready[1] in builders:
                    print(actor, "缺少独立玩家的改建或炮击终态")
                    return False
                builders.add(ready[1])
                if case in ("WallReplace", "WallVariant"):
                    winner = re.search(rf"Network{case} OK .* won=([01])\b", data)
                    if not winner:
                        return False
                    winners.append(winner[1])
                    if case == "WallVariant" and not re.search(
                            rf"NetworkWallVariant OK .* wall=9091 catalog={wall_version} brick=\d+\b", data):
                        print(actor, "墙体变体或报价版本与专服不一致")
                        return False
                elif not re.search(r"NetworkBlockSiege OK .* walk=3\b", data):
                    return False
            elif case == "WallVariant":
                walls = catalog_size(case, "Building/Walls")
                published = re.search(rf"Wall catalog version=([1-9]\d*) entries={walls}\b", data)
                if not published:
                    return False
                wall_version = published[1]
                if len(re.findall(rf"wall replaced old=2 new=4 door=0 rev=4 wall=9091 catalog={wall_version}\b", data)) != 1:
                    print("专服未按变体报价唯一提交墙体")
                    return False
            elif case == "BlockSiege":
                shots = re.findall(r"GalaxyHaven shell floor=1 cell=1010 radius=80\.00 damage=50 hits=37 removed=37 scars=0 rev=7\b", data)
                if len(shots) != 1:
                    print("炮击权威命中数或重放次数异常", len(shots))
                    return False
        if case in ("ThreeStorey", "ThreeStoreyHouse"):
            if actor == "Server":
                if case == "ThreeStoreyHouse":
                    if "ServerHouseScene OK active=191 walls=37 decks=18 roofs=9 stairs=2 rollback=2 rev=77" not in data:
                        return False
                else:
                    submitted = re.findall(r"construction mode=6 level=(\d+) added=6 kept=0 retired=0 rev=(\d+)", data)
                    if submitted != [("0", "2"), ("1", "3")]:
                        print("梯间施工的层号、数量或版本错误", submitted)
                        return False
            else:
                pieces, count = (191, 21) if case == "ThreeStoreyHouse" else (13, 18)
                trip = re.search(rf"Network{case} trip player=(\d+) levels=1,2,3,2,1 remote=3 pieces={pieces}\b", data)
                steps = re.findall(rf"Network{case} walk player=(\d+) step=(\d+) position=", data)
                if (not trip or trip[1] in builders or steps != [(trip[1], str(i)) for i in range(count)] or
                        not re.search(rf"Network{case} OK player={trip[1]} revision={final_revision}\b", data)):
                    print(actor, "缺少独立玩家的三层往返证据", steps)
                    return False
                builders.add(trip[1])
        if case == "MultiSupport" and actor != "Server":
            outcome = re.search(r"NetworkMultiSupport OK player=(\d+) builder=(\d) revision=7 parts=5 "
                                r"contacts=3 cuts=2,1 remaining=4 wood=(\d+)\b", data)
            if not outcome or outcome[1] in assembly_roles:
                return False
            wheel = re.findall(r"NetworkMultiSupport wheel player=(\d+) indices=0,1,2,0,2 selected=3\b", data)
            if wheel != ([outcome[1]] if outcome[2] == "1" else []):
                return False
            assembly_roles[outcome[1]] = outcome.groups()[1:]
        if case == "AssemblyRefit" and actor != "Server":
            outcome = re.search(r"NetworkAssemblyRefit OK player=(\d+) builder=(\d) revision=3 active=2 retired=1 "
                                r"wood=(\d+) stone=(\d+) layers=2\b", data)
            if not outcome or outcome[1] in assembly_roles:
                return False
            assembly_roles[outcome[1]] = outcome.groups()[1:]
        if case == "AssemblyRecovery":
            if actor == "Server":
                commits = re.findall(r"blueprint committed root=2 added=(\d+) kept=(\d+) stone=(\d+) "
                                     r"rev=(\d+) inventory=[1-9]\d* siteRev=(\d+)", data)
                if commits != [("128", "0", "128", "2", "1"), ("1", "128", "1", "3", "2")]:
                    return False
            else:
                outcome = re.search(r"NetworkAssemblyRecovery OK player=(\d+) builder=(\d) revision=4 parts=130 "
                                    r"upload=7139 pages=2 siteRev=(\d+) recoveries=(\d+)", data)
                if not outcome or outcome[1] in assembly_roles:
                    return False
                assembly_roles[outcome[1]] = outcome.groups()[1:]
                window = re.findall(r"NetworkAssemblyWindow OK player=(\d+) members=1024 depth=320 "
                                    r"bytes=58900 pages=15 cancellations=1\b", data)
                automatic = re.findall(r"NetworkAssemblyAdvance OK player=(\d+) confirms=1 batches=2 revision=3\b", data)
                if window != ([outcome[1]] if outcome[2] == "1" else []) or automatic != window:
                    return False
        if case == "CoBuildHouse" and actor != "Server":
            trip = re.search(r"NetworkCoBuildHouse trip player=(\d+) levels=1,2,3,2,1 remote=3 pieces=22\b", data)
            if not trip or trip[1] in builders:
                return False
            builders.add(trip[1])
            steps = re.findall(r"NetworkCoBuildHouse walk player=(\d+) step=(\d+) position=", data)
            if steps != [(trip[1], str(i)) for i in range(18)]:
                return False
            checks = re.findall(rf"NetworkCoBuildHouse checked player={trip[1]} rev=(\d+) lower=solid top=(\w+)", data)
            if checks != [("12", "open"), ("13", "patched")]:
                return False
            submissions.append([int(i) for i in re.findall(rf"NetworkCoBuildHouse built player={trip[1]} step=(\d+)", data)])
        if case == "ModuleFit" and actor != "Server":
            if "NetworkModuleFit OK count=5 rev=6 ground=bag attached=hotbar" not in data:
                return False
        if case == "SpiralSteps" and actor != "Server":
            trip = re.search(r"NetworkSpiralSteps trip player=(\d+) levels=1,2,1 remote=2 pieces=37\b", data)
            steps = re.findall(r"NetworkSpiralSteps walk player=(\d+) step=(\d+) position=", data)
            if not trip or trip[1] in builders or steps != [(trip[1], str(i)) for i in range(10)]:
                return False
            builders.add(trip[1])
        if case == "OpenHeight" and actor != "Server":
            trip = re.search(r"NetworkOpenHeight trip player=(\d+) levels=1\.\.8\.\.1 remote=8 pieces=69\b", data)
            steps = re.findall(r"NetworkOpenHeight walk player=(\d+) step=(\d+) position=", data)
            if (not trip or trip[1] in builders or steps != [(trip[1], str(i)) for i in range(58)] or
                    not re.search(rf"NetworkOpenHeight OK player={trip[1]} revision={final_revision}\b", data)):
                print(actor, "缺少独立玩家的八层往返证据", steps)
                return False
            builders.add(trip[1])
        if case == "BatchPlacement" and actor != "Server":
            if "NetworkBatchPlacement OK added=2 rev=1 cancelled=3" not in data:
                return False
        if case in FREE_BUILD and actor != "Server":
            if not re.search(rf"Network{case} OK player=\d+ revision={FREE_BUILD[case]}\b", data):
                print(actor, "缺少自由建造终态", case)
                return False
            if case == "SnapPlacement":
                race = re.search(r"NetworkSnapPlacement race player=\d+ op=\d+ base=1 won=(\d) revision=2", data)
                if not race:
                    return False
                winners.append(race[1])
            if case == "PlacementReplay":
                recovered += data.count("NetworkPlacementReplay recovered=12 ignored=12")
        if case == "GridSupport" and actor != "Server":
            if not re.search(rf"NetworkGridSupport OK player=\d+ rev={final_revision} same=33 braced=7\+41 detached=25 group=5\b", data):
                print(actor, "缺少移柱后的墙体编辑记录")
                return False
        if case == "JointBridge" and actor != "Server":
            bridge_replays.extend(int(r) for r in re.findall(r"NetworkJointBridge OK .* replay=(\d+)\b", data))
            if not all(marker in data for marker in ("revision=8 group=2 members=1 static=3",
                                                     f"revision={ends[0]+4} group=3 members=2 static=1",
                                                     f"revision={final_revision} posts=5,6 beam=7")):
                print(actor, "缺少连廊移交或重建记录")
                return False
        if case == "Joint":
            if actor == "Server":
                hits = re.findall(r"joint upper=2 lower=1 index=(\d) damage=(\d+,\d+) group=(\d+) rev=(\d+)", data)
                if hits != [("0", "50,0", "0", "3"), ("0", "100,0", "0", "4"),
                            ("1", "100,50", "0", "5"), ("1", "100,100", "2", "6")]:
                    print("接头提交顺序错误", hits)
                    return False
            else:
                won = re.search(r"NetworkJoint race player=\d+ op=\d+ base=2 won=(\d) revision=3", data)
                if not won or "revision=6 floor=1 group=2 members=1 damage=100,100" not in data:
                    print(actor, "缺少竞争裁决或脱落成员")
                    return False
                winners.append(won[1])
                recovered += data.count("NetworkJoint recovered=4 ignored=4 damage=100,0")
    if case == "MultiSupport" and sorted(assembly_roles.values()) != [("0", "0"), ("1", "5")]:
        return False
    if case == "AssemblyRefit" and sorted(assembly_roles.values()) != [("0", "0", "0"), ("1", "2", "1")]:
        return False
    if case == "AssemblyRecovery" and sorted(assembly_roles.values()) != [("0", "0", "0"), ("1", "3", "1")]:
        return False
    if case == "CoBuildHouse" and sorted(submissions) != [[2, 13], list(range(3, 12))]:
        return False
    if case == "JointBridge" and sorted(bridge_replays) != [5, ends[0] + 1]:
        print("两端重放版本与各自首次射击不匹配", bridge_replays)
        return False
    if len(tuning) != 1 or (case == "SnapPlacement" and "lift=18 max=4" not in next(iter(tuning))):
        print("建造参数不一致或服务端配置未生效", tuning)
        return False
    expected = traces["Server"]
    if len(scenes) != 1 or [row[0] for row in expected] != list(range(1, final_revision + 1)):
        print("地表或服务端版本异常", scenes, expected)
        return False
    if case in BUILDING_CRC and expected[-1][2] != BUILDING_CRC[case]:
        print(case, "与建筑回归基准不符", expected)
        return False
    for actor in actors[1:]:
        rows = expected
        if case == "ThreeStoreyHouse":
            rows = expected[-1:]  # 建成后才上线，客户端必须一次性装好最终快照。
        if actor == "Client2" and case == "LateJoin":
            rows = [row for row in expected if row[0] in (5, 7, 8)]
        if actor == "Client2" and case == "PlacementReplay":
            rows = [row for row in expected if row[0] >= 9]
        if actor == "Client2" and case == "BlueprintRecovery":
            rows = [row for row in expected if row[0] in (3, 5)]
        if traces[actor] != rows:
            print(actor, "建筑状态不一致", traces)
            return False
    print(case, scenes.pop(), expected, flush=True)
    if case == "BlueprintRace" and len(targets) != 1:
        print("蓝图抢建落点不一致", targets)
        return False
    if winners:
        print("同版竞争结果", winners, flush=True)
    if case in ("Joint", "SnapPlacement", "WallReplace", "WallVariant", "BlueprintRace") and sorted(winners) != ["0", "1"]:
        return False
    return case not in ("Joint", "PlacementReplay", "BlueprintRecovery") or recovered == 1


def verify_blueprint(session, case, saved):
    first = read_log(session / "Client1.log")
    second_log = read_log(session / "Client2.log")
    record = re.search(r"NetworkBlueprint private handle=(\w{32}) site=(\w{32}) digest=(\d+)", first)
    if not record or any(item in second_log for item in record.groups()[:2]):
        print("蓝图档位记录缺失或私人句柄泄露")
        return False
    if case == "BlueprintCapture":
        saved.extend(record.groups())
    elif record[1] == saved[0] or record[2] == saved[1] or record[3] != saved[2]:
        print("跨进程设计摘要不一致或复用了旧句柄")
        return False
    return True
