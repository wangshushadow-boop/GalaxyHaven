"""逐例重启专用服和两个独立图形客户端，验证动作、营地、背包和建造。"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Scripts"))
import workspace

JOURNEY = ("CraftAndWear", "HarvestRace", "FightAndLoot", "QuestTradeSkill", "TransactionReplay", "Mill",
           "Actions", "Mount", "BeastAI", "Guard", "MultiHit")
PREVIOUS = ("Traversal", "PackActions", "Terrain", "FieldPack", "BlockBridge", "BlockRepair")
BUILDING = {"Platform": 6, "Building": 6, "Collapse": 8, "Footing": 5, "LateJoin": 8, "Joint": 6,
            "PlacementInput": 6, "JointBridge": 17, "Wall": 5, "Blast": 5, "WinchAnchor": 5}
# 种子 2026 的旧协议现场，未发生柱脚战损时应保持原有摘要。
BUILDING_CRC = {"Platform": "4eb1348c", "Building": "8bea51cd", "Collapse": "a476f928", "Footing": "2b04572e",
                "LateJoin": "a476f928", "Wall": "7fb36a1a", "Blast": "6c084e41", "WinchAnchor": "422fa50c"}
BUILDING_SERVER = ("Server.HomeScene", "Chart.Structure", *("GameTools." + name for name in (
    "BlockGeometry", "BlockGrid", "BlockIntegration", "BlockMaterial", "BlockReplica", "BlockScale",
    "Building", "BuildingPages", "BuildingReplica", "BuildingPostJoint", "Collapse", "Blast", "Impact",
    "GridReplica", "GridSupport", "Wall", "WallOpenings", "WallStroke", "WallSupport", "Winch")))
SERVER = ("Inventory.Layout", "Inventory.SurveyPack", "Server.Philox", "Server.TrainingFight", "Server.OrderLoss")


def verify_building(session, case):
    """逐版本核对构件数与 CRC。晚加入端只对照加入及恢复时的快照版本。"""
    actors = ["Server", "Client1"]
    if case != "PlacementInput":
        actors.append("Client2")
    traces = {}
    scenes = set()
    winners = []
    recovered = 0
    for actor in actors:
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene or "GalaxyHaven support mismatch" in data:
            print(actor, "地表摘要缺失或支撑分组不一致")
            return False
        scenes.add(scene[1])
        rows = re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+)", data)
        traces[actor] = [(int(r), int(n), crc) for r, n, crc in rows if int(r) > 0]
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
        if traces[actor] != rows:
            print(actor, "建筑状态不一致", traces)
            return False
    print(case, scenes.pop(), expected, flush=True)
    if winners:
        print("接头竞争结果", winners, flush=True)
    return case != "Joint" or (sorted(winners) == ["0", "1"] and recovered == 1)


def verify_peers(session, case):
    """确认两端承担不同角色，避免两端只走同一条分支也能通过。"""
    if case in BUILDING:
        return verify_building(session, case)
    roles = {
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
    for actor in ("Server", "Client1", "Client2"):
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene:
            print(actor, "缺少地表校验值")
            return False
        scenes.append(scene[1])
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


def run_case(editor, case, port, lag_ms=0, variance_ms=0, max_fps=0):
    session = Path(tempfile.mkdtemp(dir=ROOT / "Saved/Logs", prefix=f"P01-{case}-"))
    print(session, flush=True)
    processes = []
    server_tests = {"Server": SERVER, "TrainingServer": ("Server.TrainingFight",),
                    "BuildingServer": BUILDING_SERVER}.get(case)

    def start(name, *flags):
        path = session / f"{name}.log"
        args = [editor, workspace.PROJECT, *flags, "-unattended", "-nosplash", "-nosound", "-NoLiveCoding",
                "-NoPause", f"-abslog={path}",
                "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        if case in BUILDING or case == "BuildingServer":
            args.append("-GHTraceBuildSync")
        if lag_ms and not server_tests:
            args.append(f"-PktLag={lag_ms}")
            if variance_ms:
                args.append(f"-PktLagVariance={variance_ms}")
        process = subprocess.Popen(args, cwd=ROOT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, path

    try:
        flags = []
        if case in ("LateJoin", "Joint", "JointBridge"):
            flags.append("-GHBuildPageSize=1")
        if case in JOURNEY:
            flags.append("-GHJourneyTest")
        if case in ("TrainingServer", "Guard", "MultiHit"):
            flags.append("-GHCombatTraining")
        if case == "BlockRepair":
            flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1"])
        if case == "FieldPack":
            flags.append("-GHFullBag")
        if server_tests:
            flags.append("-ExecCmds=Automation RunTests " + "+".join("^GalaxyHaven." + t + "$" for t in server_tests))
        server, log = start("Server", "/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-nullrhi",
                            f"-port={port}", "-MULTIHOME=127.0.0.1", *flags)
        address = workspace.wait_for_server(server, log)
        if server_tests:
            tests = [(log, "GalaxyHaven." + t) for t in server_tests]
        else:
            test = "GalaxyHaven.Network." + case
            tests = []
            clients = ("Client1",) if case == "PlacementInput" else ("Client1", "Client2")
            limit = f"t.MaxFPS {max_fps}," if max_fps else ""
            for client in clients:
                _, path = start(client, address, "-game", "-d3d11" if sys.platform == "win32" else "-vulkan",
                                "-windowed", "-RenderOffscreen", "-ResX=1000", "-ResY=720",
                                f"-GameUserSettingsIni={session / client}.ini", f"-ExecCmds={limit}Automation RunTests ^{test}$")
                tests.append((path, test))
                if case == "LateJoin" and client == "Client1":
                    deadline = time.monotonic() + 130
                    while time.monotonic() < deadline:
                        if path.exists() and "NetworkLateJoin ready" in path.read_text(encoding="utf-8", errors="replace"):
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
    args = parser.parse_args()
    if not 0 <= args.variance_ms <= args.lag_ms or args.max_fps < 0:
        parser.error("帧率与延迟不能为负数，浮动量需介于零和发包延迟之间")
    root = Path(os.environ.get("UE_ROOT", ROOT.parent / "UnrealEngine"))
    host = workspace.host_platform()
    binary = root / "Engine/Binaries" / host.name / host.editor
    scenarios = ("Server", "TrainingServer", *JOURNEY, *PREVIOUS)
    failed = []
    for case in args.cases or scenarios:
        if case not in (*scenarios, *BUILDING, "BuildingServer"):
            parser.error(f"未知测试 {case}")
        if not run_case(binary, case, args.port, args.lag_ms, args.variance_ms, args.max_fps):
            failed.append(case)
    print("失败用例", failed)
    sys.exit(bool(failed))
