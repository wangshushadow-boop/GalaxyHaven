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
           "Actions", "Mount", "BeastAI")
PREVIOUS = ("Traversal", "PackActions", "Terrain", "FieldPack", "BlockBridge", "BlockRepair")
SERVER = ("Inventory.Layout", "Inventory.SurveyPack", "Server.Philox", "Server.TrainingFight", "Server.OrderLoss")


def verify_peers(session, case):
    """确认两端承担不同角色，避免两端只走同一条分支也能通过。"""
    roles = {
        "Actions": (r"NetworkActions OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
        "Mount": (r"NetworkMount OK driver=(\d)", ["0", "1"]),
        "BeastAI": (r"NetworkBeastAI OK first=(\d) hits=(\d+)", [("0", "0"), ("1", "6")]),
        "Traversal": (r"NetworkTraversal (local|remote) OK", ["local", "remote"]),
    }
    if case not in roles:
        return True
    pattern, expected = roles[case]
    actual, scenes = [], []
    for actor in ("Server", "Client1", "Client2"):
        data = (session / f"{actor}.log").read_text(encoding="utf-8", errors="replace")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene:
            print(actor, "缺少地表校验值")
            return False
        scenes.append(scene[1])
        if actor != "Server":
            matches = re.findall(pattern, data)
            if not matches:
                print(actor, "缺少联机角色记录")
                return False
            actual.append(matches[-1])
    print(case, actual, scenes[0] if len(set(scenes)) == 1 else scenes, flush=True)
    return sorted(actual) == expected and len(set(scenes)) == 1


def run_case(editor, case, port, lag_ms=0):
    session = Path(tempfile.mkdtemp(dir=ROOT / "Saved/Logs", prefix=f"P01-{case}-"))
    print(session, flush=True)
    processes = []

    def start(name, *flags):
        path = session / f"{name}.log"
        args = [editor, workspace.PROJECT, *flags, "-unattended", "-nosplash", "-nosound", "-NoLiveCoding",
                "-NoPause", f"-abslog={path}",
                "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        if lag_ms and case != "Server":
            args.append(f"-PktLag={lag_ms}")
        process = subprocess.Popen(args, cwd=ROOT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, path

    try:
        flags = []
        if case in JOURNEY:
            flags.append("-GHJourneyTest")
        if case == "BlockRepair":
            flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1"])
        if case == "FieldPack":
            flags.append("-GHFullBag")
        if case == "Server":
            flags.append("-ExecCmds=Automation RunTests " + "+".join("GalaxyHaven." + t for t in SERVER))
        server, log = start("Server", "/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-nullrhi",
                            f"-port={port}", "-MULTIHOME=127.0.0.1", *flags)
        address = workspace.wait_for_server(server, log)
        if case == "Server":
            tests = [(log, "GalaxyHaven." + t) for t in SERVER]
        else:
            test = "GalaxyHaven.Network." + case
            tests = []
            for client in ("Client1", "Client2"):
                _, path = start(client, address, "-game", "-d3d11" if sys.platform == "win32" else "-vulkan",
                                "-windowed", "-RenderOffscreen", "-ResX=1000", "-ResY=720",
                                f"-GameUserSettingsIni={session / client}.ini", "-ExecCmds=Automation RunTests " + test)
                tests.append((path, test))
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
        if lag_ms and case != "Server":
            for name in ("Server", "Client1", "Client2"):
                path = session / f"{name}.log"
                if f"PktLag set to {lag_ms}" not in path.read_text(encoding="utf-8", errors="replace"):
                    print(path.name, "未确认延迟模拟已启用")
                    return False
            print(f"三端已启用发包延迟 {lag_ms} 毫秒", flush=True)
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
    args = parser.parse_args()
    if args.lag_ms < 0:
        parser.error("延迟不能为负数")
    root = Path(os.environ.get("UE_ROOT", ROOT.parent / "UnrealEngine"))
    host = workspace.host_platform()
    binary = root / "Engine/Binaries" / host.name / host.editor
    scenarios = ("Server", *JOURNEY, *PREVIOUS)
    failed = []
    for case in args.cases or scenarios:
        if case not in scenarios:
            parser.error(f"未知测试 {case}")
        if not run_case(binary, case, args.port, args.lag_ms):
            failed.append(case)
    print("失败用例", failed)
    sys.exit(bool(failed))
