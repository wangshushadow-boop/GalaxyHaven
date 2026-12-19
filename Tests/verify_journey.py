"""逐例重启专用服和两个独立图形客户端，验证动作、营地、背包和建造。"""
import argparse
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

JOURNEY = ("WeaponArt", "PoseMix", "ProductionPose", "CraftAndWear", "HarvestRace", "FightAndLoot", "QuestTradeSkill", "TransactionReplay", "Mill",
           "Actions", "Mount", "BeastAI", "Guard", "MultiHit")
PREVIOUS = ("PoseFallback", "WorkPose", "ToolPose", "Traversal", "PackActions", "Terrain", "FieldPack", "BlockBridge", "BlockRepair", "Wildlife")
SINGLE_BUILDER = {"PlacementInput", "ContinuousPlacement", "DragWall"}
FREE_BUILD = {"SnapPlacement": 5, "FreePlacement": 7, "MultiLevel": 15, "PlacementReplay": 13}
SIEGE = {"WallReplace": 6, "BlockSiege": 8}
BUILDING = {**FREE_BUILD, **SIEGE, "ContinuousPlacement": 2, "DragWall": 9, "Impact": 6, "Tow": 5, "Platform": 6, "Building": 6, "Collapse": 8, "Footing": 5, "LateJoin": 8, "Joint": 6,
            "PlacementInput": 6, "JointBridge": 17, "Wall": 5, "Blast": 5, "WinchAnchor": 5}
# 种子 2026 的旧协议现场，未发生柱脚战损时应保持原有摘要。
BUILDING_CRC = {"Platform": "4eb1348c", "Building": "8bea51cd", "Collapse": "a476f928", "Footing": "2b04572e",
                "LateJoin": "a476f928", "Wall": "7fb36a1a", "Blast": "6c084e41", "WinchAnchor": "422fa50c"}
BUILDING_SERVER = ("Server.HomeScene", "Chart.Structure", *("GameTools." + name for name in (
    "BlockGeometry", "BlockGrid", "BlockIntegration", "BlockMaterial", "BlockReplica", "BlockScale", "BlockShell", "WallReplacement",
    "Building", "BuildingPages", "BuildingReplica", "BuildingPostJoint", "FreeBuilding", "Collapse", "Blast", "Impact",
    "GridReplica", "GridSupport", "Wall", "WallOpenings", "WallStroke", "WallSupport", "Winch")))
SERVER = ("Inventory.Layout", "Inventory.SurveyPack", "Server.Philox", "Server.TrainingFight", "Server.OrderLoss", "Server.ProductionPose")


def verify_building(session, case):
    """逐版本核对构件数与 CRC。晚加入端只对照加入及恢复时的快照版本。"""
    actors = ["Server", "Client1"]
    if case not in SINGLE_BUILDER:
        actors.append("Client2")
    traces = {}
    tuning = set()
    scenes = set()
    winners = []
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
        if case == "Blast" and actor != "Server":
            # 重放会再次检查同一版本，单独核对三次真正改变墙面的操作。
            retained = re.findall(r"NetworkBlast rev=(\d+) radius=\S+ solid=(\d+) nextBoxes=\d+ unchanged=0", data)
            if retained != [("3", "220"), ("4", "126"), ("5", "85")]:
                print(actor, "默认爆破留存格数异常", retained)
                return False
        if case in SIEGE:
            if actor != "Server":
                ready = re.search(rf"Network{case} OK player=(\d+) revision={SIEGE[case]}\b", data)
                if not ready or ready[1] in builders:
                    print(actor, "缺少独立玩家的改建或炮击终态")
                    return False
                builders.add(ready[1])
                if case == "WallReplace":
                    winner = re.search(r"NetworkWallReplace OK .* won=([01])\b", data)
                    if not winner:
                        return False
                    winners.append(winner[1])
                elif not re.search(r"NetworkBlockSiege OK .* walk=3\b", data):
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
        if case == "JointBridge" and actor != "Server":
            if not all(marker in data for marker in ("revision=8 group=2 members=1 static=3",
                                                     "revision=13 group=3 members=2 static=1",
                                                     "revision=17 posts=5,6 beam=7")):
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
    if len(tuning) != 1 or (case == "SnapPlacement" and "lift=18 max=4" not in next(iter(tuning))):
        print("建造参数不一致或服务端配置未生效", tuning)
        return False
    expected = traces["Server"]
    if len(scenes) != 1 or [row[0] for row in expected] != list(range(1, BUILDING[case] + 1)):
        print("地表或服务端版本异常", scenes, expected)
        return False
    if case in BUILDING_CRC and expected[-1][2] != BUILDING_CRC[case]:
        print(case, "与战损接入前的建筑状态不符", expected)
        return False
    for actor in actors[1:]:
        rows = expected
        if actor == "Client2" and case == "LateJoin":
            rows = [row for row in expected if row[0] in (5, 7, 8)]
        if actor == "Client2" and case == "PlacementReplay":
            rows = [row for row in expected if row[0] >= 9]
        if traces[actor] != rows:
            print(actor, "建筑状态不一致", traces)
            return False
    print(case, scenes.pop(), expected, flush=True)
    if winners:
        print("接头竞争结果", winners, flush=True)
    if case in ("Joint", "SnapPlacement", "WallReplace") and sorted(winners) != ["0", "1"]:
        return False
    return case not in ("Joint", "PlacementReplay") or recovered == 1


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


def verify_peers(session, case):
    """确认两端承担不同角色，避免两端只走同一条分支也能通过。"""
    if case == "PoseFallback":
        for index, peer in enumerate(("Client1", "Client2")):
            data = (session / (peer + ".log")).read_text(encoding="utf-8", errors="replace")
            if f"NetworkPoseFallback OK empty={index}" not in data:
                return False
    if case in ("PoseMix", "WeaponArt"):
        ids = []
        for peer in ("Client1", "Client2"):
            data = (session / (peer + ".log")).read_text(encoding="utf-8", errors="replace")
            ids.append(re.findall(r"PoseMix combo=(\d) origin=(\d+) seq=\d+ clip=\w+", data))
        if ids[0] != ids[1] or [n for n, _ in ids[0]] != ["1", "2", "3"]:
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
        "BlockBridge": (r"NetworkBlockBridge OK .* deck=3 groups=1 stone=\d+ shots=(\d+)\b", ["2", "2"]),
        # 两个桥墩在修复前各受一发，修复后木墩两发、石墩五发才会断开。
        "BlockRepair": (r"NetworkBlockRepair OK .* deck=3 groups=1 stone=\d+ shots=(\d+)\b", ["3", "6"]),
        "WorkPose": (r"WorkPose (local|remote) OK", ["local", "remote"]),
        "WeaponArt": (r"NetworkWeaponArt OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
        "PoseMix": (r"NetworkPoseMix OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
        "PoseFallback": (r"NetworkPoseFallback (OK)", ["OK", "OK"]),
        "WildCombat": (r"NetworkWildCombat OK attacker=(\d) hits=(\d+) hp=\d+ generation=2",
                       [("0", "0"), ("1", "4")]),
        "Actions": (r"NetworkActions OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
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
    for actor in ("Server", "Client1", "Client2"):
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene:
            print(actor, "缺少地表校验值")
            return False
        scenes.append(scene[1])
        if case in ("BlockBridge", "BlockRepair"):
            states = re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+) pose=(\w+)", data)
            if not states or (final_build and states[-1] != final_build):
                print(actor, "积木桥终态不同步", states[-1:], final_build)
                return False
            final_build = states[-1]
            if case == "BlockRepair" and actor != "Server" and not re.search(r"NetworkBlockRebuild OK player=\d+ rev=10\b", data):
                print(actor, "未完成抢建或旧射击重放")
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


DEBUG_CASES = ("DebugAnimation", "DebugAnimationJoin", "DebugDisabled", "DebugWorld", "DebugCatalog", "DebugRace", "DebugServer", "DebugLocal", "DebugAuthority", "DebugPlacement", "DebugLateJoin",
               "DebugCombat", "DebugMovement", "DebugSprint", "DebugInspect", "DebugPreset", "DebugDomains", "DebugCommands", "DebugReplay")


def run_case(editor, case, port, lag_ms=0, variance_ms=0, max_fps=0, build_traffic=False):
    if case == "DebugWorld":
        from verify_debug_bridge import verify_world
        return verify_world(editor, port)
    if case == "DebugCatalog":
        from verify_debug_bridge import verify_catalog
        return verify_catalog(editor, port)
    if case == "DebugReplay":
        from verify_debug_bridge import verify
        return verify(editor, port)
    session = Path(tempfile.mkdtemp(dir=ROOT / "Saved/Logs", prefix=f"P01-{case}-"))
    print(session, flush=True)
    processes = []
    ticket = secrets.token_hex(32) if case in DEBUG_CASES and case != "DebugDisabled" else None
    second = secrets.token_hex(32) if case == "DebugRace" else None
    server_tests = {"DebugServer": ("Debug.Contract", "Server.DebugAuthority", "Debug.Movement", "Debug.CombatRules", "Debug.JourneyRules", "Debug.Structure", "Debug.World", "Server.TrainingFight"), "Server": SERVER, "TrainingServer": ("Server.TrainingFight",),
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
        if case == "PoseFallback" and name == "Client2":
            args.append("-GHNoPoseClips")
        if case == "DebugInspect" and os.environ.get("GH_POSE_BUDGET") == "1":
            args.append("-GHPoseBudget")
        if name.startswith("Client") and case in ("PoseMix", "WorkPose", "WeaponArt", "PackActions") and os.environ.get("GH_POSE_FRAMES") == "1":
            args.append(f"-GHPoseFrames={session / name}")
        if name.startswith("Client") and os.environ.get("GH_PROFILE_POSE") == "1":
            args.append("-GHProfilePose")
        if case in ("DebugDisabled", "DebugInspect", "DebugLocal", "DebugPlacement"):
            args.append("-LogCmds=LogNetTraffic Log")
        if case in BUILDING or case in ("BuildingServer", "BlockBridge", "BlockRepair"):
            args.append("-GHTraceBuildSync")
        if lag_ms and not server_tests:
            args.append(f"-PktLag={lag_ms}")
            if variance_ms:
                args.append(f"-PktLagVariance={variance_ms}")
        env = None
        if ticket:
            extra, env = workspace.debug_launch(name, ticket if name != "Client2" else second)
            args.extend(extra)
            if name == "Server":
                args.append("-GHWildPeace")
                if second:
                    env["GH_DEBUG_TICKET_2"] = second
                    args.append("-GHDebugRace")
        process = subprocess.Popen(args, cwd=ROOT, env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, path

    try:
        flags = []
        if build_traffic and case in BUILDING:
            flags.append("-LogCmds=LogNetTraffic Log")
        if case in ("LateJoin", "Joint", "JointBridge", "PlacementReplay"):
            flags.append("-GHBuildPageSize=1")
        if case == "BuildingServer":
            flags.append("-GHProfilePlacement")
        if case == "SnapPlacement":
            # 只改专用服参数，客户端必须收到与本地默认值不同的档宽和上限。
            flags.append("-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:BuildSettings=(LiftStepCm=18,MaxLiftSteps=4)")
        if case in JOURNEY:
            flags.append("-GHJourneyTest")
        if case == "WildCombat":
            flags.append("-GHWildCombatTest")
        elif case in JOURNEY or case in ("WorkPose", "ToolPose", "PoseFallback", "Wildlife"):
            # 营地伤害断言和纯游荡轨迹需要隔离随机袭击。
            flags.append("-GHWildPeace")
        if case == "Wildlife":
            flags.append("-GHTraceWildlife")
        if case in ("TrainingServer", "Guard", "MultiHit"):
            flags.append("-GHCombatTraining")
        if case in SIEGE:
            flags.extend(["-GHFullBag", "-GHBuildPageSize=1", "-GHWildPeace"])
        if case == "BlockRepair":
            flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1"])
        if case == "HomeReopen":
            flags.extend(["-GHKeepReopenedHome", "-GHBuildPageSize=2",
                          "-ExecCmds=Automation RunTests ^GalaxyHaven.Server.HomeScene$"])
        if case == "FieldPack":
            flags.append("-GHFullBag")
        if server_tests:
            flags.append("-ExecCmds=Automation RunTests " + "+".join("^GalaxyHaven." + t + "$" for t in server_tests))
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
            tests = []
            clients = ("Client1",) if case in SINGLE_BUILDER else ("Client1", "Client2")
            limit = f"t.MaxFPS {max_fps}," if max_fps else ""
            for client in clients:
                _, path = start(client, address, "-game", "-d3d11" if sys.platform == "win32" else "-vulkan",
                                "-windowed", "-RenderOffscreen", "-ResX=1000", "-ResY=720",
                                f"-GameUserSettingsIni={session / client}.ini", f"-ExecCmds={limit}Automation RunTests ^{test}$")
                tests.append((path, test))
                if case in ("LateJoin", "PlacementReplay", "Wildlife", "DebugLateJoin", "DebugAnimationJoin") and client == "Client1":
                    deadline = time.monotonic() + 130
                    while time.monotonic() < deadline:
                        if path.exists() and f"Network{case} ready" in path.read_text(encoding="utf-8", errors="replace"):
                            break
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
        if case == "DebugServer":
            return True
        if case in ("DebugDisabled", "DebugInspect", "DebugLocal", "DebugPlacement") and not debug_traffic(session, case):
            return False
        if case == "DebugDisabled":
            return all("NetworkDebugDisabled OK" in (session / f"{name}.log").read_text(encoding="utf-8", errors="replace")
                       for name in clients) and "GHDebug grant" not in log.read_text(encoding="utf-8", errors="replace")
        if ticket:
            server_log = log.read_text(encoding="utf-8", errors="replace")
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
        return verify_peers(session, case)
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=30)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("cases", nargs="*")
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
    scenarios = ("Server", "TrainingServer", "WildServer", "WildCombat", *JOURNEY, *PREVIOUS)
    failed = []
    for case in args.cases or scenarios:
        if case not in (*scenarios, *DEBUG_CASES, *BUILDING, "BuildingServer", "HomeReopen"):
            parser.error(f"未知测试 {case}")
        if not run_case(binary, case, args.port, args.lag_ms, args.variance_ms, args.max_fps, args.build_traffic):
            failed.append(case)
    print("失败用例", failed)
    sys.exit(bool(failed))
