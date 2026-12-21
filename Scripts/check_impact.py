"""用独立空服和两个图形客户端验证 G6 强撞、弱撞及缺少有效接触的反例。"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

import workspace


CASES = ("Impact", "WeakHit", "MissHit")
# 独立核算木质墙格质量。WallMaterials.csv 中整墙 560 kg，4 m × 2.6 m，格宽和格高均为 20 cm。
WOOD_CELL_KG = 560 / (20 * 13)
# 自动化失败时控制器会重放部分 LogTemp 消息。只提取原始游戏日志，保留真正的重复记录。
GAME_LOG = re.compile(r"^(?:\[[^\]\r\n]*\])*LogTemp: Display: (.+)$", re.MULTILINE)
COMPLETED = re.compile(r"LogAutomationController: (?:Display|Error): Test Completed\. "
                       r"Result=\{(\w+)\} Name=\{(\w+)\} Path=\{([^}]+)\}")
MISSING_ERROR = "LogAutomationController: Error: NetworkImpact 没有收到权威接触记录"
STATE = re.compile(r"GalaxyHaven building state rev=(\d+) parts=(\d+) crc=([0-9a-f]{8})\b")
HIT = re.compile(r"GalaxyHaven impact source=3 target=2 impulse=(\d+\.\d+) threshold=(\d+\.\d+) queued=(\d+) rev=(\d+)\b")
SUCCESS = re.compile(r"NetworkImpact OK player=(\d+) rev=(\d+) groups=(\d+) source=(\d+) target=(\d+) "
                     r"broken=(\d+) impulse=(\d+\.\d+) threshold=(\d+\.\d+) queued=(\d+)\b")
MISSING = re.compile(r"NetworkImpact MissingAuthorityContact player=(\d+) rev=5 groups=1\b")


def check_logs(case, server, first, second):
    strong = case == "Impact"
    miss = case == "MissHit"
    revision = 6 if strong else 5
    test = "Impact" if strong else "WeakHit"
    expected = ("Fail" if miss else "Success", test, f"GalaxyHaven.Network.{test}")
    players = set()
    states = []
    authority = "\n".join(GAME_LOG.findall(server))
    hits = HIT.findall(authority)
    if len(hits) != authority.count("GalaxyHaven impact source=3 target=2 "):
        raise ValueError("服务端接触日志不完整")
    if miss:
        # 用与报告相同的高速释放改变轨迹。没有日志本身不能证明反例确实执行过。
        release = re.findall(r"GalaxyHaven release group=3 impulse=\S+ applied=(\d+\.\d+) limit=(\d+\.\d+)", authority)
        if hits or len(release) != 1 or any(abs(float(x) - WOOD_CELL_KG * 95 * 7500) > 1 for x in release[0]):
            raise ValueError("反例需要高速释放组 3 且没有符合条件的 3→2 接触")
    else:
        if not hits:
            raise ValueError("服务端缺少 3→2 有效接触")
        # 短墙包含 8 格，服务端日志保留一位小数。
        limit = WOOD_CELL_KG * 8 * (900 if strong else 100000)
        for impulse, threshold, queued, rev in hits:
            if (rev != "5" or abs(float(threshold) - limit) > .05 or float(impulse) <= 1000 or
                    (float(impulse) >= float(threshold)) != strong or int(queued) != int(strong)):
                raise ValueError(f"服务端撞击不符，版本 {rev} 冲量 {impulse} 阈值 {threshold} 入队 {queued}")
        peak = max(hits, key=lambda hit: float(hit[0]))
    if ("GalaxyHaven impact step targets=1 pending=0 rev=6" in authority) != strong:
        raise ValueError("服务端二次断裂结果不符")

    for name, data in (("Server", server), ("Client1", first), ("Client2", second)):
        for line in data.splitlines():
            if ": Error:" in line or "Fatal error:" in line:
                if miss and name != "Server" and (MISSING_ERROR in line or
                                                   "LogAutomationController: Error: Test Completed. Result={Fail}" in line):
                    continue
                raise ValueError(f"{name} 出错，{line}")
        original = authority if name == "Server" else "\n".join(GAME_LOG.findall(data))
        history = [(int(rev), int(parts), crc) for rev, parts, crc in STATE.findall(original) if rev != "0"]
        if [(r, n) for r, n, _ in history] != [(r, min(3, r)) for r in range(1, revision + 1)]:
            raise ValueError(f"{name} 版本或构件数异常，{history}")
        if name == "Server":
            states = history
            continue
        if states != history:
            raise ValueError(f"{name} 逐版本 CRC 不一致，{history}")
        if COMPLETED.findall(data) != [expected]:
            raise ValueError(f"{name} 未得到预期的自动化结果 {expected}")
        if miss:
            rejected = MISSING.findall(original)
            if len(rejected) != 1 or "NetworkImpact OK" in original or data.count(MISSING_ERROR) != 1:
                raise ValueError(f"{name} 未因缺少有效接触拒绝 WeakHit")
            players.add(rejected[0])
        else:
            results = SUCCESS.findall(original)
            if len(results) != 1 or MISSING.search(original):
                raise ValueError(f"{name} 缺失有效接触或重复报告")
            player, *result = results[0]
            if result != [str(revision), "2" if strong else "1", "3", "2", str(int(strong)), *peak[:3]]:
                raise ValueError(f"{name} 残件或撞击峰值与服务端不符，{result}")
            players.add(player)
    if len(players) != 2:
        raise ValueError("必须有两个不同玩家完成测试")
    return (f"{case} 通过，玩家 {sorted(players)}，3→2 接触 {len(hits)} 次，"
            f"峰值与阈值 {peak[:2] if hits else '无，两端均按预期拒绝 WeakHit'}，"
            f"三端 CRC {[crc for _, _, crc in states]}")


def server_options(case, port):
    args = ["/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-nullrhi", f"-port={port}", "-MULTIHOME=127.0.0.1"]
    if case != "Impact":
        options = ["ImpactSpeed=100000"]
        if case == "MissHit":
            options += ["BlastSpeed=7500", "MaxImpulseSpeed=7500"]
        section = "[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:"
        args.append("-ini:Game:" + ",".join(section + option for option in options))
    return args


def run_case(editor, case, port):
    logs = workspace.ROOT / "Saved/Logs"
    logs.mkdir(parents=True, exist_ok=True)
    session = Path(tempfile.mkdtemp(prefix=f"NetImpact-{case}-", dir=logs))
    print(case, "本次联调日志", session, flush=True)
    processes = []

    def launch(name, *args):
        path = session / f"{name}.log"
        command = [editor, workspace.PROJECT, *args, "-Multiprocess", "-unattended", "-nosplash", "-nosound", "-NoLiveCoding",
                   "-NoPause", "-GHTraceBuildSync", f"-abslog={path}",
                   "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        process = subprocess.Popen(command, cwd=workspace.ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
                                   creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append((process, path))
        return process, path

    try:
        address = workspace.wait_for_server(*launch("Server", *server_options(case, port)))
        # MissHit 有意复用 WeakHit，防止另写一个反例绕过实际客户端的成功判据。
        test = "Impact" if case == "Impact" else "WeakHit"
        rhi = ["-d3d11"] if sys.platform == "win32" else []
        for name in ("Client1", "Client2"):
            launch(name, address, "-game", *rhi, "-windowed", "-RenderOffscreen", "-ResX=1000", "-ResY=720",
                   f"-GameUserSettingsIni={session / (name + '.ini')}",
                   f"-ExecCmds=Automation RunTests GalaxyHaven.Network.{test}")
        deadline = time.monotonic() + 150
        while time.monotonic() < deadline:
            data = []
            for process, path in processes:
                if process.poll() is not None:
                    raise ValueError(f"{path.name} 提前退出，退出码 {process.returncode}")
                log = path.read_text(encoding="utf-8", errors="replace") if path.is_file() else ""
                if "Fatal error:" in log or "No automation tests matched" in log:
                    raise ValueError(f"{path.name} 无法运行自动化")
                data.append(log)
            if all("Automation Test Queue Empty" in log and COMPLETED.search(log) for log in data[1:]):
                print(check_logs(case, *data), flush=True)
                return
            time.sleep(.5)
        raise ValueError(f"{case} 等待双端自动化超时")
    finally:
        for process, _ in reversed(processes):
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=CASES, help="只运行指定场景，默认逐个运行全部场景")
    parser.add_argument("--port", type=int, default=7788, help="专用服务端首选端口")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("端口应在 1 到 65535 之间")
    host = workspace.host_platform()
    unreal = json.loads((workspace.ROOT / "dependencies.yaml").read_text(encoding="utf-8"))["unreal"]
    editor = workspace.engine(workspace.resolve(unreal, "UE_ROOT"), unreal) / "Binaries" / host.name / host.editor
    if not editor.is_file():
        raise ValueError("请先编译 UnrealEditor 和 GalaxyHavenEditor")
    for case in ([args.case] if args.case else CASES):
        run_case(editor, case, args.port)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(str(error))
