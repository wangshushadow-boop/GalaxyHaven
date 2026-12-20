"""逐例重启专用服和两个独立图形客户端，验证动作、营地、背包和建造。"""
import argparse
import csv
import math
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Scripts"))
import workspace

QUICK_CASES = ("Server", "JourneyIsolation", "Catalog", "TransactionReplay")
JOURNEY = ("AirCombo", "HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel", "ArcheryInput", "Firearms", "ArcheryParty", "WildArchery", "ArcheryQuiver", "Archery", "ArcheryInterrupt", "WeaponArt", "PoseMix", "ProductionPose", "CraftAndWear", "HarvestRace", "FightAndLoot", "QuestTradeSkill", "TransactionReplay", "Mill",
           "Actions", "Mount", "BeastAI", "Guard", "MultiHit", "JourneyIsolation", "Catalog", "CatalogReject")
PREVIOUS = ("PlayerSettings", "PoseFallback", "WorkPose", "ToolPose", "Traversal", "PackActions", "Terrain", "FieldPack", "Hotbar", "BlockBridge", "BlockRepair", "Wildlife")
SINGLE_BUILDER = {"BlueprintLibrary", "PlacementInput", "ContinuousPlacement", "DragWall"}
FREE_BUILD = {"SiteRebuild": 5, "SnapPlacement": 5, "FreePlacement": 7, "MultiLevel": 15, "PlacementReplay": 13}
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
BUILDING = {**FREE_BUILD, **SIEGE, **BLUEPRINT, "ContinuousPlacement": 2, "DragWall": 9, "Impact": 6, "Tow": 5, "Platform": 6, "Building": 6, "Collapse": 8, "Footing": 5, "LateJoin": 8, "Joint": 6,
            "PlacementInput": 6, "GridSupport": None, "JointBridge": None, "Wall": 5, "Blast": 5, "WinchAnchor": 5}
# 种子 2026 的旧协议现场，未发生柱脚战损时应保持原有摘要。
BUILDING_CRC = {"Platform": "4eb1348c", "Building": "8bea51cd", "Collapse": "a476f928", "Footing": "2b04572e",
                "LateJoin": "a476f928", "Wall": "7fb36a1a", "Blast": "81aa731b", "WinchAnchor": "422fa50c"}
BUILDING_SERVER = ("Server.HomeScene", "Chart.Structure", *("GameTools." + name for name in (
    "BlueprintRules", "BlueprintLoad", "BlockGeometry", "BlockGrid", "BlockIntegration", "BlockMaterial", "BlockReplica", "BlockScale", "BlockShell", "WallReplacement", "WallCatalog",
    "Building", "BuildingPages", "BuildingReplica", "BuildingPostJoint", "FreeBuilding", "Collapse", "Blast", "Impact",
    "GridReplica", "GridSupport", "Wall", "WallOpenings", "WallStroke", "WallSupport", "Winch")))
SERVER = ("Inventory.Layout", "Inventory.SurveyPack", "Server.Philox", "Server.TrainingFight", "Server.OrderLoss",
          "Server.ProductionPose", "Server.JourneyRoutes", "Journey.CatalogRules")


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


def catalog_size(fixture, *tables):
    """按正式表和当次附加的测试表计算启用行数，增加游戏内容后仍能核对目录完整性。"""
    count = 0
    for table in tables:
        source = ROOT / "GameData" / f"{table}.csv"
        extra = ROOT / "Tests" / "GameData" / fixture / source.name
        for path in (source, extra) if extra.exists() else (source,):
            with path.open(encoding="utf-8-sig", newline="") as stream:
                count += sum(row.get("Enabled", "On") == "On" for row in csv.DictReader(stream))
    return count


def drill_revisions(session, case):
    """每轮先拒绝一笔旧操作。两端要观察到相同的清场区间，每刀只推进一个版本。"""
    rounds = {"GridSupport": [(37, 3, 0)], "BlockRepair": [(7, 2, 2)],
              "JointBridge": [(8, 2, 2), (4, 3, 3)]}[case]
    server = (session / "Server.log").read_text(encoding="utf-8", errors="replace")
    peers = [(session / f"Client{i}.log").read_text(encoding="utf-8", errors="replace") for i in (1, 2)]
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
    recovered = 0
    for actor in actors:
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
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
            if retained != [("3", "220"), ("4", "119"), ("5", "73")]:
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
                shots = re.findall(r"GalaxyHaven shell floor=1 cell=6450 radius=80\.00 damage=50 hits=37 removed=37 scars=0 rev=7\b", data)
                if len(shots) != 1:
                    print("炮击权威命中数或重放次数异常", len(shots))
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


def verify_wildlife(session):
    """按编号依次匹配权威轨迹。客户端可以跳过服务端采样，但是不能自行生成位置。"""
    routes = {}
    surfaces = set()
    for actor in ("Server", "Client1", "Client2"):
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
        surface = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not surface:
            return False
        surfaces.add(surface[1])
        if actor == "Server":
            targets = re.findall(r"GalaxyHaven wildlife target=(\d+)", data)
            if len(targets) != 1 or not 10 <= int(targets[0]) <= 20:
                return False
            count = int(targets[0])
        elif f"NetworkWildlife OK count={count}" not in data:
            return False
        tracks = {}
        for number, xyz in re.findall(r"Wildlife pose id=(\d+) xyz=([0-9.,-]+)", data):
            tracks.setdefault(int(number), []).append(tuple(map(float, xyz.split(","))))
        if set(tracks) != set(range(1, count + 1)):
            print(actor, "野怪编号不完整", tracks.keys())
            return False
        if actor == "Server":
            routes = tracks
            # 本用例不改地形，不能靠重新选点或瞬移通过行走检查。坐标按毫米记录。
            for number, points in routes.items():
                if any(math.dist(points[0], route[0]) < 799.8 for i, route in routes.items() if i < number):
                    print("野怪出生间距不足", number)
                    return False
                steps = list(map(math.dist, points, points[1:]))
                if sum(steps) < 150 or max(steps) > 40:
                    print("野怪未游荡或发生位置跳变", number)
                    return False
            continue
        moving = 0
        for number, points in tracks.items():
            route = routes[number]
            index = 0
            for point in points:
                while index < len(route) and math.dist(point, route[index]) > 1.2:
                    index += 1
                if index == len(route):
                    print(actor, "野怪偏离服务端轨迹", number, point)
                    return False
            if sum(map(math.dist, points, points[1:])) > 150:
                moving += 1
        print(actor, "野怪总数", count, "行走超过 1.5 米", moving, flush=True)
        if moving < count * .8:
            return False
    return len(surfaces) == 1


def report_hit_traffic(path):
    """按连接统计可靠确认发送量与不可靠广播排队量，包含反击，不含传输开销。"""
    data = path.read_text(encoding="utf-8", errors="replace")
    for method, action in (("ClientImpact", "Sent"), ("MulticastImpact", "Queu?ing unreliable multicast")):
        sizes = [float(size) for size in re.findall(rf"{action} RPC: [^\n]*?::{method} \[([\d.]+) bytes\]", data)]
        if not sizes:
            print("未采集到命中 RPC", method)
            return False
        print(method, f"{len(sizes)} 次，合计 {sum(sizes):.1f} 字节，单次 {min(sizes):.1f}–{max(sizes):.1f} 字节")
    return True


def report_hit_samples(session):
    """按帧合并同一进程内的查询和表现开销。只统计有调用的帧，另报实际帧率。"""
    for actor in ("Client1", "Client2", "Server"):
        data = (session / (actor + ".log")).read_text(encoding="utf-8", errors="replace")
        if actor != "Server":
            result = re.search(r"NetworkHitSoak OK [^\r\n]+", data)
            if not result:
                return False
            print(actor, result[0])
        frames = {}
        stages = {}
        for frame, stage, us in re.findall(r"GHHitSample frame=(\d+) stage=(\w+) us=([.\d]+)", data):
            frames[frame] = frames.get(frame, 0.) + float(us)
            stages[stage] = stages.get(stage, 0) + 1
        if not frames:
            return False
        samples = sorted(frames.values())
        p50, p95 = (samples[math.ceil(len(samples) * q) - 1] for q in (.5, .95))
        print(actor, stages, f"frames={len(samples)} p50={p50:.2f}us p95={p95:.2f}us peak={samples[-1]:.2f}us")
    return True


def verify_peers(session, case):
    """确认两端承担不同角色，避免两端只走同一条分支也能通过。"""
    if case == "BlockRepair":
        ends = drill_revisions(session, case)
        if not ends:
            return False
        rebuilt = ends[0] + 2
    if case == "Mill":
        authority = (session / "Server.log").read_text(encoding="utf-8", errors="replace")
        denials = re.findall(r"Drill blocked reason=MillInUse id=(\d+) rev=(\d+)\b", authority)
        protected = []
        for peer in ("Client1", "Client2"):
            data = (session / f"{peer}.log").read_text(encoding="utf-8", errors="replace")
            protected.extend(re.findall(r"NetworkMill drill protected=1 floor=(\d+) rev=(\d+)\b", data))
        if len(denials) != 1 or denials != protected:
            print("工单保护未唯一命中同一地基版本", denials, protected)
            return False
    if case == "PoseFallback":
        for index, peer in enumerate(("Client1", "Client2")):
            data = (session / (peer + ".log")).read_text(encoding="utf-8", errors="replace")
            if f"NetworkPoseFallback OK empty={index}" not in data:
                return False
    if case in ("MeleeInput", "MeleeCancel"):
        authority = (session / "Server.log").read_text(encoding="utf-8", errors="replace")
        released = re.findall(r"Melee server id=(\d+) ms=(\d+) stage=(\d+)", authority)
        if case == "MeleeCancel":
            cancelled = re.findall(r"Melee cancel id=\d+ ms=(\d+)", authority)
            if released or not any(int(ms) >= 3500 for ms in cancelled):
                print("取消场景出招或未保持满蓄至主动取消", released, cancelled)
                return False
        else:
            predicted = []
            for peer in ("Client1", "Client2"):
                data = (session / (peer + ".log")).read_text(encoding="utf-8", errors="replace")
                predicted.extend(re.findall(r"Melee client id=(\d+) ms=(\d+) stage=(\d+)", data))
            print("近战编号、按住毫秒、档位", predicted, released)
            if ([n for n, _, _ in predicted] != [n for n, _, _ in released] or
                    [tier for _, _, tier in released] != ["0", "0", "0", "3"]):
                return False
    if case in ("PoseMix", "WeaponArt"):
        ids = []
        for peer in ("Client1", "Client2"):
            data = (session / (peer + ".log")).read_text(encoding="utf-8", errors="replace")
            ids.append(re.findall(r"PoseMix combo=(\d) origin=(\d+) seq=\d+ clip=\w+", data))
        expected = ["1", "2", "3", "4"] if case == "WeaponArt" else ["1", "2", "3"]
        if ids[0] != ids[1] or [n for n, _ in ids[0]] != expected:
            print("预测和观察端的出招来源不一致", ids)
            return False
    if case in BUILDING:
        return verify_building(session, case)
    if case == "Wildlife":
        return verify_wildlife(session)
    if case == "HomeReopen":
        server = (session / "Server.log").read_text(encoding="utf-8", errors="replace")
        expected = re.search(r"ServerReopen ready (rev=11 terrain=2 samples=[1-9]\d* surface=\w+)", server)
        if not expected:
            return False
        peers = []
        for actor in ("Client1", "Client2"):
            data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
            found = re.search(r"NetworkHomeReopen OK player=(\d+) peer=(\d+) " + re.escape(expected[1]), data)
            if not found:
                return False
            peers.append(found.groups())
        return peers[0] == peers[1][::-1] and peers[0][0] != peers[0][1]
    roles = {
        "AllItems": (r"NetworkAllItems OK capacity=(\d+)", ["35", "35"]),
        "FacilityVariant": (r"NetworkFacilityVariant OK first=(\d) facility=8091 recipe=2097 brick=(\d+)\b", [("0", "0"), ("1", "2")]),
        "QuestVariant": (r"NetworkQuestVariant OK first=(\d) hits=2 quest=5091 monster=6091 table=7091 brick=2 balance=137\b", ["0", "1"]),
        "SkillVariant": (r"NetworkSkillVariant OK driver=(\d) balance=(\d+) skill=3091", [("0", "0"), ("1", "11")]),
        "ItemVariant": (r"NetworkItemVariant OK driver=(\d) entry=128 window=110-165", ["0", "1"]),
        "JourneyIsolation": (r"NetworkJourneyIsolation OK driver=(\d) hp=60 order=(\d)", [("0", "0"), ("1", "1")]),
        "Catalog": (r"NetworkCatalog OK driver=(\d) balance=(\d+) planks=(\d+)", [("0", "0", "0"), ("1", "13", "3")]),
        "CatalogReject": (r"NetworkCatalogReject OK driver=(\d) rejected=11", ["0", "1"]),
        "BlockBridge": (r"NetworkBlockBridge OK .* deck=3 groups=1 stone=\d+ shots=(\d+)\b", ["2", "2"]),
        # 两个桥墩在修复前各受一发，修复后木墩两发、石墩五发才会断开。
        "BlockRepair": (r"NetworkBlockRepair OK .* deck=3 groups=1 stone=\d+ shots=(\d+)\b", ["3", "6"]),
        "WorkPose": (r"WorkPose (local|remote) OK", ["local", "remote"]),
        "PlayerSettings": (r"NetworkPlayerSettings OK fov=(\d+)", ["106", "83"]),
        "Hotbar": (r"NetworkHotbar OK slot8=(Beam|Roof)", ["Beam", "Roof"]),
        "WeaponArt": (r"NetworkWeaponArt OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "5")]),
        "PoseMix": (r"NetworkPoseMix OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
        "PoseFallback": (r"NetworkPoseFallback (OK)", ["OK", "OK"]),
        "WildCombat": (r"NetworkWildCombat OK attacker=(\d) hits=(\d+) hp=\d+ generation=2",
                       [("0", "0"), ("1", "4")]),
        "Actions": (r"NetworkActions OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
        "HitFeedback": (r"NetworkHitFeedback OK first=(\d) own=2 remote=2 miss=2 hp=40", ["0", "1"]),
        "HitRace": (r"NetworkHitRace OK first=(\d)", ["0", "1"]),
        "HitControl": (r"NetworkHitControl OK attacker=(\d) hits=2 interrupted=1", ["0", "1"]),
        "AirCombo": (r"NetworkAirCombo OK sword=(\d) unarmed=123 light=1234 heavy=1234 clips=ff", ["0", "1"]),
        "MeleeInput": (r"NetworkMeleeInput OK driver=(\d) combo=123 hp=0", ["0", "1"]),
        "MeleeCancel": (r"NetworkMeleeCancel OK driver=(\d) shots=0", ["0", "1"]),
        "Firearms": (r"NetworkFirearms OK driver=(\d) guns=3 hp=48", ["0", "1"]),
        "ArcheryInput": (r"NetworkArcheryInput OK driver=(\d) shots=1 hp=80", ["0", "1"]),
        "ArcheryParty": (r"NetworkArcheryParty OK first=(\d) shots=3 loot=1", ["0", "1"]),
        "WildArchery": (r"NetworkWildArchery OK driver=(\d) shots=2 hp=0", ["0", "1"]),
        "ArcheryQuiver": (r"NetworkArcheryQuiver OK driver=(\d) shots=1", ["0", "1"]),
        "Archery": (r"NetworkArchery OK driver=(\d) shots=2 hp=40", ["0", "1"]),
        "ArcheryInterrupt": (r"NetworkArcheryInterrupt OK driver=(\d) shots=0", ["0", "1"]),
        "Mount": (r"NetworkMount OK driver=(\d)", ["0", "1"]),
        "BeastAI": (r"NetworkBeastAI OK first=(\d) hits=(\d+)", [("0", "0"), ("1", "6")]),
        "Guard": (r"NetworkGuard OK first=(\d) serial=\d+ applied=5 hp=95", ["0", "1"]),
        "MultiHit": (r"NetworkMultiHit OK first=(\d) serial=\d+ applied=40 hp=80", ["0", "1"]),
        "Traversal": (r"NetworkTraversal (local|remote) OK", ["local", "remote"]),
    }
    if case not in roles:
        return True
    pattern, expected = roles[case]
    actual, scenes = [], []
    serial = None
    final_build = None
    repair_trace = None
    for actor in ("Server", "Client1", "Client2"):
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene:
            print(actor, "缺少地表校验值")
            return False
        scenes.append(scene[1])
        if case == "QuestVariant":
            if actor == "Server":
                quests = catalog_size(case, "World/Quests")
                monsters = catalog_size(case, "World/Monsters")
                tables = catalog_size(case, "World/LootTables")
                published = re.search(rf"Quest catalog version=([1-9]\d*) quests={quests} monsters={monsters} tables={tables}\b", data)
                if not published:
                    print("专服委托、怪物或掉落表条数不符")
                    return False
                serial = published[1]
                grants = re.findall(r"Quest defeat player=(\d+) encounter=(\d+) monster=6091 table=7091 "
                                    r"version=(\d+) quest=5091 progress=1 pending=1\b", data)
                if (len(grants) != 2 or grants[0][0] == grants[1][0] or grants[0][1:] != grants[1][1:]
                        or data.count("Quest defeat player=") != 2):
                    print("同场贡献者或个人掉落次数不符", grants)
                    return False
                # 每人接单、交单各一次，战利品依次经历满包、入包、重复领取拒绝。
                events = re.findall(r"Journey id=\d+ action=(9|12|13) owner=(\S+) result=(\d+) replay=0\b", data)
                owners = {owner for _, owner, _ in events}
                if len(owners) != 2:
                    return False
                for owner in owners:
                    awards = [(op, result) for op, who, result in events if who == owner and (op == "13" or result == "0")]
                    if awards != [("9", "0"), ("13", "4"), ("13", "0"), ("13", "7"), ("12", "0")]:
                        print("专服委托或领取次数不符", owner, awards)
                        return False
            elif not re.search(rf"NetworkQuestVariant OK .* version={serial}\b", data):
                print(actor, "委托版本与专服不一致")
                return False
        if case == "SkillVariant":
            if actor == "Server":
                skills = catalog_size(case, "Combat/Skills")
                published = re.search(rf"Skill catalog version=([1-9]\d*) entries={skills}\b", data)
                if not published:
                    print("专服技能条数不符")
                    return False
                serial = published[1]
                # 18 学习、19 施放。回执可以重放，成功提交只有两次学习、一次轻步。
                accepted = re.findall(
                    rf"Journey id=\d+ action=(18|19) owner=\S+ result=0 replay=(\d) .*? definition=(\d+) catalog={serial}\b", data)
                if accepted != [("18", "0", "3091"), ("18", "1", "3091"), ("18", "0", "3092"),
                                ("19", "0", "3091"), ("19", "1", "3091")]:
                    print("技能学习、施放或回执重放不符", accepted)
                    return False
            elif not re.search(rf"NetworkSkillVariant OK .* version={serial}\b", data):
                print(actor, "技能版本与专服不一致")
                return False
        if case == "ItemVariant":
            if actor == "Server":
                published = re.search(r"Item catalog version=([1-9]\d*)", data)
                if not published:
                    print("物品目录未发布")
                    return False
                serial = published[1]
                equipped = re.findall(rf"Equipment authority entry=(128|40) version={serial} accepted=1\b", data)
                if equipped != ["128", "40", "128"]:
                    print("同类武器换装顺序或版本不符", equipped)
                    return False
            elif not re.search(rf"NetworkItemVariant OK .* version={serial}\b", data):
                print(actor, "物品版本与专服不一致")
                return False
        if case in ("Catalog", "CatalogReject", "FacilityVariant"):
            if actor == "Server":
                fixture = case if case == "FacilityVariant" else "JourneyCatalog"
                entries = catalog_size(fixture, "Economy/Shops", "Economy/Recipes", "Building/Facilities")
                if case == "Catalog":
                    entries += 64
                published = re.search(rf"Journey catalog version=([1-9]\d*) entries={entries}\b", data)
                if not published:
                    print("专服未发布测试目录")
                    return False
                serial = published[1]
                if case == "FacilityVariant":
                    decisions = re.findall(rf"Journey id=\d+ action=(\d+) owner=\S+ result=(\d+) replay=0 "
                                           rf".* definition=(2097|8091) catalog={serial}\b", data)
                    if decisions != [("28", "1", "2097"), ("8", "0", "8091"), ("28", "0", "2097")]:
                        print("错站拒绝、设施建造或开工裁决不符", decisions)
                        return False
                    if len(re.findall(r"Journey ready owner=\S+ order=1 revision=\d+ definition=2097\b", data)) != 1:
                        print("砖坊完工次数错误")
                        return False
                if case == "Catalog" and not all(re.search(
                        rf"Journey id=\d+ .* result=0 replay=0 .* definition={item} catalog={serial}\b", data)
                        for item in (1091, 2091)):
                    print("专服缺少新增条目提交记录")
                    return False
            elif not re.search(rf"Network{case} OK .* version={serial}\b", data):
                print(actor, "两端目录版本不一致")
                return False
            elif case == "Catalog" and not re.search(r"Catalog pagination pagesTurned=[1-9]\d*", data):
                print(actor, "未通过分页访问末页商品")
                return False
        if case == "JourneyIsolation" and actor == "Server":
            ready = re.search(r"Journey ready owner=(\S+) order=1 revision=(\d+) ", data)
            if not ready:
                return False
            # 同一按压先正常松键，再重放。两次都应携带完工前的个人日志版本。
            events = re.findall(rf"Journey id=(\d+) action=\d+ owner={re.escape(ready[1])} result=0 replay=(\d) "
                                rf"revision={ready[2]} .* reqJournal={int(ready[2])-1} life=\d+ charge=([1-9]\d*) ",
                                data[ready.end():])
            if len(events) != 2 or events[0][1] != "0" or events[1] != (events[0][0], "1", events[0][2]):
                print("工单与松键交错顺序不符", events)
                return False
        if case in ("BlockBridge", "BlockRepair"):
            states = re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+) pose=(\w+)", data)
            if not states or (final_build and states[-1] != final_build):
                print(actor, "积木桥终态不同步", states[-1:], final_build)
                return False
            final_build = states[-1]
            if case == "BlockRepair":
                trace = [row for row in states if int(row[0])]
                if actor == "Server":
                    repair_trace = trace
                    if [int(row[0]) for row in trace] != list(range(1, rebuilt + 1)):
                        print("积木桥权威版本缺失")
                        return False
                elif trace != repair_trace or not re.search(rf"NetworkBlockRebuild OK player=\d+ rev={rebuilt}\b", data):
                    print(actor, "未完成抢建、旧射击重放或逐版同步")
                    return False
        if case == "WildCombat" and actor == "Server":
            bites = re.findall(r"Wild bite id=1 generation=1 hp=(\d+)", data)
            if not bites or int(bites[-1]) >= 100:
                print("未记录到野怪对玩家的伤害")
                return False
            hits = re.findall(r"Wild hit id=1 generation=1 applied=20 hp=(\d+) down=(\d)", data)
            if hits != [("60", "0"), ("40", "0"), ("20", "0"), ("0", "1")]:
                print("野怪受击序列错误", hits)
                return False
        if case == "WildCombat" and actor != "Server":
            if not re.search(rf"NetworkWildCombat OK attacker=\d hits=\d+ hp={bites[-1]} generation=2", data):
                print(actor, "目标玩家剩余生命与服务端不符", bites[-1])
                return False
        if case in ("Guard", "MultiHit"):
            if actor == "Server":
                if case == "Guard":
                    rows = re.findall(r"Training counter volley=1 serial=(\d+) outcome=Blocked applied=5 hp=95 down=0", data)
                    if len(rows) != 1:
                        return False
                    serial = rows[0]
                else:
                    hits = re.findall(r"Training multi life=\d+ serial=(\d+) encounter=\d+ segment=(\d+) applied=20 hp=(\d+) down=0", data)
                    if len(hits) != 2:
                        return False
                    serial = hits[0][0]
                    if hits != [(serial, "0", "100"), (serial, "1", "80")]:
                        return False
            elif not re.search(rf"Network{case} OK first=\d serial={serial} ", data):
                print(actor, "客户端记录与服务端动作序号不符", serial)
                return False
        if actor != "Server":
            matches = re.findall(pattern, data)
            if not matches:
                print(actor, "缺少联机角色记录")
                return False
            actual.append(matches[-1])
    print(case, actual, scenes[0] if len(set(scenes)) == 1 else scenes, flush=True)
    return sorted(actual) == expected and len(set(scenes)) == 1


def report_page_bytes(path):
    """逐页对应专服发送的 ClientPage，统计 RPC 数据和头部，不含整包传输开销。"""
    log = path.read_text(encoding="utf-8", errors="replace")
    pages = re.findall(r"GalaxyHaven building page player=\S+ seq=\d+ base=(-?\d+) rev=(\d+)", log)
    sizes = re.findall(r"Sent RPC: .*?::ClientPage \[([\d.]+) bytes\]", log)
    if not pages or len(sizes) != len(pages):
        print("建筑页与 RPC 计数不匹配", len(pages), len(sizes))
        return False
    for label, snapshot in (("增量", False), ("快照", True)):
        group = [float(size) for (base, rev), size in zip(pages, sizes) if rev != "0" and (base == "-1") == snapshot]
        if group:
            print(f"建筑{label} {len(group)} 页，RPC 共 {sum(group):.1f} 字节，单页 {min(group):.1f}–{max(group):.1f} 字节")
    return True


def debug_traffic(session, case):
    """同一次会话的调试组件 RPC。不含正常玩法、传输层和 IP 开销。"""
    calls = {}
    for name in ("Server", "Client1", "Client2"):
        data = (session / f"{name}.log").read_text(encoding="utf-8", errors="replace")
        for method, size in re.findall(r"Sent RPC: [^\n]*?GHDebugComponent[^\n]*?::(\w+) \[([\d.]+) bytes\]", data):
            calls.setdefault(method, []).append(float(size))
    print(case, "调试 RPC 数量和字节", {name: (len(items), round(sum(items), 1))
                                     for name, items in calls.items()}, flush=True)
    if case == "DebugDisabled":
        return not calls
    if case in ("DebugInspect", "DebugLocal"):
        return set(calls) == {"ServerHello", "ClientSnapshot"} and all(len(items) == 2 for items in calls.values())
    return True


DEBUG_CASES = ("DebugSave", "HitDebug", "DebugAnimation", "DebugAnimationJoin", "DebugDisabled", "DebugWorld", "DebugCatalog", "DebugRace", "DebugServer", "DebugLocal", "DebugAuthority", "DebugPlacement", "DebugLateJoin",
               "DebugCombat", "DebugMovement", "DebugSprint", "DebugInspect", "DebugPreset", "DebugDomains", "DebugCommands", "DebugReplay", "CatalogLateJoin")


def run_case(editor, case, port, lag_ms=0, variance_ms=0, max_fps=0, build_traffic=False, quick=False):
    args = (port, lag_ms, variance_ms, max_fps, build_traffic, quick)
    if case in ("Catalog", "CatalogLateJoin"):
        # 容量覆盖最大单笔用料 4。晚加入后通过交易占用空间，验证第二单的领取边界。
        tuning = secrets.token_hex(16).upper()
        path = ROOT / "Saved/Automation" / tuning / "DefaultTuning.ini"
        path.parent.mkdir(parents=True)
        # 刻意保留两个旧业务键，验证它们不能覆盖 CSV，同文件中的合法设置依旧生效。
        path.write_bytes(b"[Tuning]\nEconomy.BuyMetalPrice=19\nCrafting.OrderPlanks=3\nInventory.WoodLimit=4\n"
                         if case == "Catalog" else b"[Tuning]\nInventory.MaterialLimit=4\n")
        return run_session(editor, case, *args, tuning=tuning)
    if case == "SharedRules":
        # 三个进程各用独立设置，关闭 F10。两个客户端的移动、建造费均故意与专服不同。
        tuning = {}
        for name, walk, cost, fov in (("Server", 615, 3, 91), ("Client1", 510, 1, 97), ("Client2", 555, 2, 101)):
            tuning[name] = secrets.token_hex(16).upper()
            path = ROOT / "Saved/Automation" / tuning[name] / "DefaultTuning.ini"
            path.parent.mkdir(parents=True)
            path.write_text(f"[Tuning]\nMovement.WalkSpeedCmS={walk}\nInventory.ChestCost={cost}\n"
                            f"Camera.BaseFovDeg={fov}\n", encoding="utf-8")
        return run_session(editor, case, *args, tuning=tuning)
    if case == "PlayerSettings":
        profile = secrets.token_hex(16).upper()
        if not run_session(editor, case, *args, settings=profile):
            return False
        return run_session(editor, case, *args, settings=profile, reload_settings=True)
    if case == "DebugSave":
        # 两次启动使用相同的隔离配置，保留文件供排错。真实仓库不接受测试数据。
        tuning = secrets.token_hex(16).upper()
        path = ROOT / "Saved/Automation" / tuning / "DefaultTuning.ini"
        path.parent.mkdir(parents=True)
        path.write_bytes(b"[Tuning]\nBuilding.DecorTurnDeg=60\n")
        if not run_session(editor, case, *args, tuning=tuning):
            return False
        expected = ["[Tuning]", "Building.DecorTurnDeg=60", "Building.FoundationTurnDeg=45",
                    "Building.RepeatSeconds=0.35", "Building.SnapEnterCm=18", "Building.SnapExitCm=22",
                    "Camera.BaseFovDeg=103", "World.DiameterM=210"]
        if path.read_text(encoding="utf-8").splitlines() != expected:
            print("写入配置不符", path, path.read_text(encoding="utf-8"))
            return False
        print("已验证配置，关闭调试工具重启一服双端", path, flush=True)
        return run_session(editor, "TuningRestart", *args, tuning=tuning)
    if case not in BLUEPRINT and case != "BlueprintLibrary":
        return run_session(editor, case, *args)
    # 每轮独立的测试档位。重开用例在全部进程退出后沿用两名玩家各自的目录。
    profiles = {name: secrets.token_hex(16).upper() for name in ("Client1", "Client2")}
    base = ROOT / "Saved/Building/Blueprints"
    if any((base / slot).exists() for slot in profiles.values()):
        raise RuntimeError("蓝图测试档位已存在")
    saved = []
    try:
        if case == "BlueprintReload" and not run_session(editor, "BlueprintCapture", *args, profiles, saved):
            return False
        if case == "BlueprintMill" and not run_session(editor, "BlueprintMillReady", *args, profiles, saved):
            return False
        return run_session(editor, case, *args, profiles, saved)
    finally:
        # 只移除本轮自动化在新档位生成的文件。
        for slot in profiles.values():
            folder = base / slot
            if folder.is_dir():
                for path in folder.glob("*.json"):
                    path.unlink()
                if not any(folder.iterdir()):
                    folder.rmdir()


def run_session(editor, case, port, lag_ms, variance_ms, max_fps, build_traffic, quick=False,
                profiles=None, saved=None, tuning=None, settings=None, reload_settings=False):
    if case == "DebugWorld":
        from verify_debug_bridge import verify_world
        return verify_world(editor, port)
    if case == "DebugCatalog":
        from verify_debug_bridge import verify_catalog
        return verify_catalog(editor, port)
    if case == "DebugReplay":
        from verify_debug_bridge import verify
        return verify(editor, port)
    session = Path(tempfile.mkdtemp(dir=workspace.log_directory(), prefix=f"P01-{case}-"))
    print(session, flush=True)
    # UE 5.9 要求 Now 独立成句。放在 RunTests 后面会跳过该条测试命令。
    automation = "Automation Now;RunTests" if quick else "Automation RunTests"
    processes = []
    ticket = secrets.token_hex(32) if case in DEBUG_CASES and case != "DebugDisabled" else None
    second = secrets.token_hex(32) if case == "DebugRace" else None
    server_tests = {"DebugServer": ("Data.Tables", "Data.BusinessDefaults", "Debug.Contract", "Server.DebugAuthority", "Debug.Movement", "Debug.CombatRules", "Debug.JourneyRules", "Debug.Structure", "Debug.World", "Server.TrainingFight"), "Server": SERVER, "TrainingServer": ("Server.TrainingFight",),
                    "ContactServer": ("Server.MeleeContact",),
                    "ItemServer": ("Inventory.ItemCatalog", "Server.MeleeContact"),
                    "SkillServer": ("Skills.Catalog", "Server.JourneyRoutes", "Server.TrainingFight"),
                    "FacilityServer": ("Data.Tables", "GameTools.WallCatalog", "GameTools.WallReplacement",
                                       "GameTools.Blast", "GameTools.BlockMaterial", "GameTools.BlueprintRules", "Journey.CatalogRules",
                                       "Server.OrderLoss", "Server.JourneyRoutes", "Debug.JourneyRules", "Server.ProductionPose"),
                    "QuestServer": ("Quests.Catalog", "Server.QuestRewards", "Debug.JourneyRules",
                                    "Server.TrainingFight", "Server.Philox", "Server.JourneyRoutes", "Journey.CatalogRules"),
                    "WildServer": ("Server.WildFight",),
                    "BuildingServer": BUILDING_SERVER}.get(case)

    def start(name, *flags):
        path = session / f"{name}.log"
        args = [editor, workspace.PROJECT, *flags, "-unattended", "-nosplash", "-nosound", "-NoLiveCoding",
                "-NoPause", f"-abslog={path}",
                "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        # 在同时编译其他目标的开发机上，独立客户端不必争用 UBT 的平台探测锁。
        if os.environ.get("GH_TEST_MULTIPROCESS") == "1":
            args.append("-Multiprocess")
        if case in STRUCTURE_LOSSES:
            args.append(f"-GHLossSession={session}")
        if case in ("ItemServer", "ItemVariant"):
            args.append("-GHItemVariantTest")
        if settings and name.startswith("Client"):
            args.append("-GHSettingsTest=" + settings)
            if name == "Client2":
                args.append("-GHSecondPlayer")
            if reload_settings:
                args.append("-GHReloadSettings")
        if tuning and (case != "Catalog" or name == "Server"):
            args.append("-GHTestTuning=" + (tuning[name] if isinstance(tuning, dict) else tuning))
        if profiles and name in profiles:
            args.append("-GHBlueprintProfile=" + profiles[name])
            if name == "Client1":
                args.append("-GHBlueprintWriter")
                if case == "BlueprintReload":
                    args.extend(["-GHPreviousBlueprint=" + saved[0], "-GHPreviousSite=" + saved[1],
                                 "-GHPreviousDigest=" + saved[2]])
        if case in ("Archery", "ArcheryInterrupt", "ArcheryParty", "ArcheryInput", "WildArchery", "ArcheryQuiver"):
            args.append("-LogCmds=LogGHArchery Verbose")
        if case in ("MeleeInput", "MeleeCancel", "Actions", "TrainingServer", "ContactServer", "HitControl", "HitFeedback", "HitDebug", "HitRace"):
            if case == "HitFeedback" and name == "Server" and os.environ.get("GH_HIT_TRAFFIC") == "1":
                args.append("-LogCmds=LogGHMelee Verbose,LogNetTraffic Log")
            elif case != "HitFeedback" or os.environ.get("GH_HIT_SOAK") != "1":
                args.append("-LogCmds=LogGHMelee Verbose")
        if case == "HitRace" and name == "Client2":
            args.append("-GHHitLateJoin")
        if case in ("Catalog", "CatalogReject", "SkillVariant", "FacilityVariant") and name == "Client2":
            args.append("-GHJourneyObserver")
        if case == "PoseFallback" and name == "Client2":
            args.append("-GHNoPoseClips")
        if case == "DebugInspect" and os.environ.get("GH_POSE_BUDGET") == "1":
            args.append("-GHPoseBudget")
        if name.startswith("Client") and (case == "Hotbar" or (
                case in ("AirCombo", "HitFeedback", "HitControl", "MeleeInput", "MeleeCancel", "PoseMix", "WorkPose", "WeaponArt", "Archery", "ArcheryInput", "Firearms", "ArcheryParty", "WildArchery", "PackActions") and os.environ.get("GH_POSE_FRAMES") == "1")):
            args.append(f"-GHPoseFrames={session / name}")
            if case == "HitFeedback":
                args.append("-GHDebugTools")
        if name.startswith("Client") and os.environ.get("GH_PROFILE_POSE") == "1":
            args.append("-GHProfilePose")
        if case in ("DebugDisabled", "DebugInspect", "DebugLocal", "DebugPlacement"):
            args.append("-LogCmds=LogNetTraffic Log")
        if case in BUILDING or case in ("BuildingServer", "BlockBridge", "BlockRepair"):
            args.append("-GHTraceBuildSync")
        if case in ("BuildingServer", "BlueprintPlace", "BlueprintCollapse"):
            args.append("-GHBlueprintLoad")
        # 仅在明确请求的战斗实测中启用声音和实际包丢失，其他场景沿用原有启动方式。
        if case == "HitFeedback" and os.environ.get("GH_HIT_SOAK") == "1":
            args.append("-GHHitSoak")
        if case in ("HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel"):
            if os.environ.get("GH_HIT_AUDIO") == "1" and name == "Client1":
                args.remove("-nosound")
                if case == "HitFeedback" and os.environ.get("GH_POSE_FRAMES") == "1":
                    args.extend(["-NonRealtimeAudio", f"-GHHitMix={session / 'Client1-Hit.wav'}"])
            if os.environ.get("GH_HIT_LOSS") == "1":
                args.append("-PktLoss=2")
        if lag_ms and not server_tests:
            args.append(f"-PktLag={lag_ms}")
            if variance_ms:
                args.append(f"-PktLagVariance={variance_ms}")
        env = None
        if ticket or case in ("QuestServer", "FacilityServer"):
            extra, env = workspace.debug_launch(name, ticket if name != "Client2" else second)
            args.extend(extra)
            if name == "Server":
                args.append("-GHWildPeace")
                if case != "DebugSave":
                    args.append("-GHCombatTraining")
                if second:
                    env["GH_DEBUG_TICKET_2"] = second
                    args.append("-GHDebugRace")
        process = subprocess.Popen(args, cwd=ROOT, env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, path

    try:
        flags = []
        if case in STRUCTURE_LOSSES:
            flags.extend([f"-GHLosses={STRUCTURE_LOSSES[case]}", f"-ExecCmds={automation} ^GalaxyHaven.Server.StructureLoss$"])
        if build_traffic and case in BUILDING:
            flags.append("-LogCmds=LogNetTraffic Log")
        if case in ("LateJoin", "Joint", "JointBridge", "PlacementReplay"):
            flags.append("-GHBuildPageSize=1")
        if case == "BlueprintRoots":
            flags.append("-GHFailFootingOnce")
            # 先单独测地形撤锚。BlueprintRootImpact 另用正常阈值测下一步残件砸落。
            flags.append("-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:FoundationImpactSpeed=10000")
        if case == "BlueprintImpact":
            flags.append("-GHBlueprintImpact")
        if case == "BuildingServer":
            flags.append("-GHProfilePlacement")
        if case == "SnapPlacement":
            # 只改专用服参数，客户端必须收到与本地默认值不同的档宽和上限。
            flags.append("-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:BuildSettings=(LiftStepCm=18,MaxLiftSteps=4)")
        if case in ("SkillServer", "SkillVariant"):
            flags.append("-GHSkillVariantTest")
        if case in ("QuestServer", "QuestVariant"):
            flags.append("-GHQuestVariantTest")
        if case in ("Catalog", "CatalogReject", "CatalogLateJoin"):
            flags.append("-GHJourneyCatalogTest")
        if case == "Catalog":
            flags.append("-GHExpandedCatalog")
        if case == "FacilityVariant":
            flags.extend(["-GHFacilityVariantTest", "-GHJourneyTest", "-GHWildPeace"])
        if case == "WallVariant":
            flags.append("-GHWallVariantTest")
        if case in JOURNEY or case in ("CatalogLateJoin", "SkillVariant", "QuestVariant"):
            flags.append("-GHJourneyTest")
        if case == "ArcheryInterrupt":
            flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.Archery$")
        if case == "ArcheryParty":
            flags.append("-GHArcheryParty")
        if case == "ArcheryQuiver":
            flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.ArcheryQuiver$")
        if case == "WildArchery":
            flags.append("-GHWildArchery")
        elif case in ("WildCombat", "HitControl"):
            flags.append("-GHWildCombatTest")
        elif case in ("AirCombo", "HitFeedback", "HitDebug", "HitRace", "MeleeInput", "MeleeCancel", "Actions", "PoseMix", "ArcheryInput", "Firearms", "ArcheryParty", "ArcheryQuiver", "Archery", "ArcheryInterrupt", "WeaponArt"):
            flags.append("-GHArcheryRange")
        elif case in JOURNEY or case in ("SkillVariant", "QuestVariant", "WorkPose", "ToolPose", "PoseFallback", "Wildlife",
                                         "PlayerSettings", "Hotbar", "PlacementInput", "DragWall"):
            # 伤害断言、纯游荡轨迹和持续操作界面的用例需要隔离随机袭击。
            flags.append("-GHWildPeace")
        if case == "Wildlife":
            flags.append("-GHTraceWildlife")
        if case in ("TrainingServer", "SkillServer", "Guard", "MultiHit", "HitDebug"):
            flags.append("-GHCombatTraining")
        if case in ("BlueprintMill", "BlueprintMillReady"):
            flags.extend(["-GHJourneyTest", "-GHBuildPageSize=1", "-GHWildPeace", "-GHBlueprintMill"])
        elif case == "BlueprintRace":
            flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1", "-GHWildPeace"])
        elif case in SIEGE or case in BLUEPRINT:
            flags.extend(["-GHFullBag", "-GHBuildPageSize=1", "-GHWildPeace"])
        if case == "BlockRepair":
            flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1"])
        if case == "HomeReopen":
            flags.extend(["-GHKeepReopenedHome", "-GHBuildPageSize=2",
                          f"-ExecCmds={automation} ^GalaxyHaven.Server.HomeScene$"])
        if case in ("FieldPack", "Hotbar", "PlayerSettings"):
            flags.append("-GHFullBag")
        if case == "AllItems":
            flags.extend(["-GHAllItems", "-GHWildPeace"])
        if server_tests:
            flags.append(f"-ExecCmds={automation} " + "+".join("^GalaxyHaven." + t + "$" for t in server_tests))
        server, log = start("Server", "/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-nullrhi",
                            f"-port={port}", "-MULTIHOME=127.0.0.1", *flags)
        address = workspace.wait_for_server(server, log)
        if case == "HomeReopen":
            deadline = time.monotonic() + 130
            while time.monotonic() < deadline and server.poll() is None:
                data = log.read_text(encoding="utf-8", errors="replace")
                if "ServerReopen ready" in data and re.search(
                        r"Result=\{Success\}.*Path=\{GalaxyHaven.Server.HomeScene\}", data):
                    break
                time.sleep(.5)
            else:
                print("重开家园现场未准备好")
                return False
        if server_tests:
            tests = [(log, "GalaxyHaven." + t) for t in server_tests]
        else:
            test = "GalaxyHaven.Network." + case
            server_case = {"ArcheryInterrupt": "Archery", "ArcheryQuiver": "ArcheryQuiver"}.get(case)
            tests = [(log, "GalaxyHaven.Server." + server_case)] if server_case else []
            if case in STRUCTURE_LOSSES:
                tests.append((log, "GalaxyHaven.Server.StructureLoss"))
            clients = ("Client1",) if case in SINGLE_BUILDER else ("Client1", "Client2")
            limit = f"t.MaxFPS {max_fps}," if max_fps else ""
            for client in clients:
                display = ["-ResX=1000", "-ResY=720"]
                if case in ("Traversal", "Terrain", "ArcheryInput"):
                    # 窗口移动、界面缩放都不应改变屏幕准星和鼠标射线的对应关系。
                    display = (["-ResX=1280", "-ResY=720"] if client == "Client1" else
                               ["-ResX=1600", "-ResY=900"]) + ["-WinX=143", "-WinY=81"]
                if case == "Hotbar" and os.environ.get("GH_HOTBAR_WIDE") == "1":
                    display = (["-ResX=1280", "-ResY=720"] if client == "Client1" else
                               ["-ResX=1920", "-ResY=1080", "-GHDebugTools"])
                _, path = start(client, address, "-game", "-d3d11" if sys.platform == "win32" else "-vulkan",
                                "-windowed", "-RenderOffscreen", *display,
                                f"-GameUserSettingsIni={session / client}.ini", f"-ExecCmds={limit}{automation} ^{test}$")
                tests.append((path, test))
                if case in ("LateJoin", "PlacementReplay", "BlueprintRecovery", "Wildlife", "DebugLateJoin", "DebugAnimationJoin",
                            "HitRace", "CatalogLateJoin", "FacilityVariant") and client == "Client1":
                    deadline = time.monotonic() + 130
                    while time.monotonic() < deadline:
                        progress = path.read_text(encoding="utf-8", errors="replace") if path.exists() else ""
                        if f"Network{case} ready" in progress:
                            break
                        if "No automation tests matched" in progress or "Test Completed. Result={Fail" in progress:
                            print(client, case, "准备晚加入现场失败")
                            return False
                        if any(p.poll() is not None for p in processes):
                            return False
                        time.sleep(.5)
                    else:
                        print("等待晚加入现场超时")
                        return False
        deadline = time.monotonic() + 190
        while tests and time.monotonic() < deadline:
            for path, name in tests.copy():
                data = path.read_text(encoding="utf-8", errors="replace") if path.exists() else ""
                match = re.search(r"Test Completed\. Result=\{(\w+)\}.*Path=\{" + re.escape(name) + r"\}", data)
                if match:
                    print(path.name, name, match[1], flush=True)
                    if match[1] != "Success":
                        return False
                    tests.remove((path, name))
                elif "No automation tests matched" in data:
                    return False
            if tests and any(p.poll() is not None for p in processes):
                return False
            time.sleep(.5)
        if tests:
            print("超时", tests)
            return False
        if os.environ.get("GH_HIT_LOSS") == "1" and case in ("HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel"):
            for name in ("Server", *clients):
                if "PktLoss set to 2" not in (session / f"{name}.log").read_text(encoding="utf-8", errors="replace"):
                    print(name, "未确认 2% 丢包已生效")
                    return False
            print("三端均已确认 2% 丢包", flush=True)
        if lag_ms and not server_tests:
            for name in ("Server", *clients):
                path = session / f"{name}.log"
                log_text = path.read_text(encoding="utf-8", errors="replace")
                if variance_ms and f"PktLagVariance set to {variance_ms}" not in log_text:
                    print(path.name, "未确认发包抖动已启用")
                    return False
                if f"PktLag set to {lag_ms}" not in log_text:
                    print(path.name, "未确认延迟模拟已启用")
                    return False
            print(f"专用服和客户端均已启用发包延迟 {lag_ms} 毫秒", flush=True)
        if case == "ProductionPose":
            pairs = []
            for client in clients:
                detail = (session / f"{client}.log").read_text(encoding="utf-8", errors="replace")
                found = re.search(r"NetworkProductionPose OK first=(\d) won=(\d)", detail)
                if not found:
                    return False
                pairs.append(found.groups())
            return all(sorted(group) == ["0", "1"] for group in zip(*pairs))
        if case == "TransactionReplay":
            # 每端首次连接后，必须是 32 次成功且不改变资产的重新打开，不能拿无效请求填满窗口。
            authority = log.read_text(encoding="utf-8", errors="replace")
            records = re.findall(r"Journey id=(\d+) action=0 owner=(\S+) result=0 replay=0 "
                                 r"revision=(\d+) inventory=(\d+) layout=(\d+) order=1 ", authority)
            owners = {row[1] for row in records}
            if len(owners) != 2:
                print("重复打开缺少玩家", owners)
                return False
            for owner in owners:
                repeated = [row for row in records if row[1] == owner]
                ids = [int(row[0]) for row in repeated]
                if ids != list(range(ids[0], ids[0] + 32)) or len({row[2:] for row in repeated}) != 1:
                    print("重复打开回执或版本不符", owner, ids)
                    return False
        if case in ("HarvestRace", "FightAndLoot", "QuestTradeSkill"):
            totals = []
            for client in ("Client1", "Client2"):
                text = (session / (client + ".log")).read_text(encoding="utf-8", errors="replace")
                result = re.search("Network" + case + r" OK first=(\d) won=(\d) hits=(\d+)", text)
                if not result:
                    return False
                totals.append((int(result[1]), int(result[2 if case == "HarvestRace" else 3])))
            if sorted(first for first, _ in totals) != [0, 1]:
                return False
            return sorted(value for _, value in totals) == {
                "HarvestRace": [0, 1], "FightAndLoot": [0, 6], "QuestTradeSkill": [3, 3]
            }[case]
        if case == "BuildingServer":
            return "GalaxyHaven support mismatch" not in log.read_text(encoding="utf-8", errors="replace")
        if build_traffic and case in BUILDING and not report_page_bytes(session / "Server.log"):
            return False
        if case == "SharedRules":
            return all(f"NetworkSharedRules OK walk=615 cost=3 fov={fov}" in
                       (session / f"{client}.log").read_text(encoding="utf-8", errors="replace")
                       for client, fov in (("Client1", 97), ("Client2", 101)))
        if case == "TuningRestart":
            scenes = set()
            for name in ("Server", *clients):
                data = (session / f"{name}.log").read_text(encoding="utf-8", errors="replace")
                planet = re.search(r"GalaxyHaven planet id=\w+ version=\d+ seed=\d+ diameter=210\b", data)
                surface = re.search(r"GalaxyHaven home ready: radius=105m chunks=\d+ crc=\w+ mesh=\w+", data)
                if not planet or not surface or "GHDebug grant" in data:
                    return False
                if name != "Server" and "NetworkTuningRestart OK" not in data:
                    return False
                scenes.add((planet[0], surface[0]))
            return len(scenes) == 1
        if case == "DebugServer":
            return True
        if case in ("DebugDisabled", "DebugInspect", "DebugLocal", "DebugPlacement") and not debug_traffic(session, case):
            return False
        if case == "DebugDisabled":
            return all("NetworkDebugDisabled OK" in (session / f"{name}.log").read_text(encoding="utf-8", errors="replace")
                       for name in clients) and "GHDebug grant" not in log.read_text(encoding="utf-8", errors="replace")
        if ticket:
            server_log = log.read_text(encoding="utf-8", errors="replace")
            if case == "CatalogLateJoin":
                pickups = re.findall(r"Journey id=\d+ action=4 owner=\S+ result=(\d+) replay=0\b", server_log)
                if "目录加载失败" in server_log or pickups != ["0", "4", "0"]:
                    print("目录或满包重领验证失败", pickups)
                    return False
            tickets = [ticket, second] if second else [ticket]
            if server_log.count("GHDebug grant session=") != len(tickets) or any(t in server_log for t in tickets):
                return False
            decisions = []
            starts = []
            for index, client in enumerate(clients):
                text = (session / f"{client}.log").read_text(encoding="utf-8", errors="replace")
                if any(t in text for t in tickets) or f"Network{case} OK writer={int(not index or bool(second))}" not in text:
                    return False
                if case == "DebugAnimationJoin":
                    match = re.search(r"NetworkDebugAnimationJoin OK writer=\d start=([\d.]+)", text)
                    if not match:
                        return False
                    starts.append(match[1])
                if second:
                    result = re.search(r"NetworkDebugRace OK writer=1 result=(Applied|Stale) revision=1 value=(13|14)\b", text)
                    if not result:
                        return False
                    decisions.append(result.groups())
            if case == "DebugAnimationJoin":
                return len(set(starts)) == 1
            if second:
                return (sorted(status for status, _ in decisions) == ["Applied", "Stale"]
                        and len({value for _, value in decisions}) == 1
                        and server_log.count("result=Applied") == server_log.count("result=Stale") == 1)
            return True
        if case in ("BlueprintCapture", "BlueprintReload"):
            first = (session / "Client1.log").read_text(encoding="utf-8", errors="replace")
            second_log = (session / "Client2.log").read_text(encoding="utf-8", errors="replace")
            record = re.search(r"NetworkBlueprint private handle=(\w{32}) site=(\w{32}) digest=(\d+)", first)
            if not record or any(item in second_log for item in record.groups()[:2]):
                print("蓝图档位记录缺失或私人句柄泄露")
                return False
            if case == "BlueprintCapture":
                saved.extend(record.groups())
            elif record[1] == saved[0] or record[2] == saved[1] or record[3] != saved[2]:
                print("跨进程设计摘要不一致或复用了旧句柄")
                return False
        if case == "HitFeedback" and os.environ.get("GH_HIT_TRAFFIC") == "1" and not report_hit_traffic(log):
            return False
        if case == "HitFeedback" and os.environ.get("GH_HIT_SOAK") == "1" and not report_hit_samples(session):
            return False
        return verify_peers(session, case)
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=30)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("cases", nargs="*")
    parser.add_argument("--quick", action="store_true",
                        help="自动化就绪后立即查找执行进程，未指定用例时只跑 " + " ".join(QUICK_CASES))
    parser.add_argument("--port", type=int, default=8441)
    parser.add_argument("--lag-ms", type=int, default=0, help="专服与每个客户端分别增加的发包延迟（毫秒）")
    parser.add_argument("--variance-ms", type=int, default=0, help="发包延迟的上下浮动量（毫秒）")
    parser.add_argument("--max-fps", type=int, default=0, help="客户端帧率上限，零表示沿用引擎设置")
    parser.add_argument("--build-traffic", action="store_true", help="从专服日志统计建筑增量与快照 RPC 的字节数")
    args = parser.parse_args()
    if not 0 <= args.variance_ms <= args.lag_ms or args.max_fps < 0:
        parser.error("帧率与延迟不能为负数，浮动量需介于零和发包延迟之间")
    root = Path(os.environ.get("UE_ROOT", ROOT.parent / "UnrealEngine"))
    host = workspace.host_platform()
    binary = root / "Engine/Binaries" / host.name / host.editor
    scenarios = ("Server", "ContactServer", "TrainingServer", "WildServer", "WildCombat", *JOURNEY, *PREVIOUS)
    failed = []
    cases = args.cases or (QUICK_CASES if args.quick else scenarios)
    if args.quick:
        print("快速回归", *cases, flush=True)
    for case in cases:
        if case not in (*scenarios, *DEBUG_CASES, *BUILDING, "ItemServer", "ItemVariant", "AllItems", "SkillServer", "SkillVariant",
                        "QuestServer", "QuestVariant", "FacilityServer", "FacilityVariant",
                        "BuildingServer", "HomeReopen", "BlueprintLibrary", "DebugBlueprint", "SharedRules"):
            parser.error(f"未知测试 {case}")
        # 蓝图参数与单件建造共用同一组授权、版本和双端回归。
        if not run_case(binary, "DebugPlacement" if case == "DebugBlueprint" else case, args.port,
                        args.lag_ms, args.variance_ms, args.max_fps, args.build_traffic, args.quick):
            failed.append(case)
    print("失败用例", failed)
    sys.exit(bool(failed))
