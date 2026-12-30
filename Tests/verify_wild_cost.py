"""一服双端采集固定地形、路线下的野兽开销。默认跑全部九组，可用 --baseline 对比历史 JSON。"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import subprocess
import sys
import tempfile
import time

from journey_logs import read_log
from verify_journey import ROOT, workspace
from journey_session import wait_for_tests


COUNTS = (10, 20, 64)
MODES = ("Patrol", "Hunt", "Blocked")
# 同步寻路按实际扩展节点扣费，pending 只包含仍待分配额度的个体。
LOAD_VERSION = 4
TEST = "GalaxyHaven.Network.WildCost"
CLIENT_FPS = 60
CLIENT_RHI = "-d3d11" if sys.platform == "win32" else "-vulkan"
METRICS = ("advanceUs senseUs decisionUs pathUs candidates rays spacing sweeps requests pending "
           "stale budget expanded invalidated chasing blocked chaseRequests chaseBlocked").split()


def records(log, tag, keys, expected=1):
    """只接受完整记录。部分写出、重复字段或跨轮次日志均不能产生基线。"""
    lines = re.findall(r"\b" + re.escape(tag) + r" ([^\r\n]*)", log)
    if len(lines) != expected:
        raise ValueError(f"{tag} 需要 {expected} 条记录，实际 {len(lines)} 条")
    expected_keys = set(keys)
    rows = []
    for line in lines:
        row = {}
        for item in line.split():
            name, _, value = item.partition("=")
            if name in row or not value:
                raise ValueError(f"{tag} 字段重复或为空 {item}")
            if name in ("mode", "build", "platform", "route", "params", "species"):
                row[name] = value
            elif value.isdecimal():
                row[name] = int(value)
            else:
                raise ValueError(f"{tag} 字段应为非负整数 {item}")
        if row.keys() != expected_keys:
            raise ValueError(f"{tag} 字段不符 {row.keys() ^ expected_keys}")
        rows.append(row)
    return rows


def ai_config(server):
    """按专服建场时生效的值比较，覆盖运行时调参和物种策略。"""
    row, = records(server, "WildCostAI", ("catalog", "params", "species"))
    if not row["catalog"]:
        raise ValueError("无效的怪物目录版本")
    params, species = {}, {}
    for item in row["params"].split(","):
        key, _, raw = item.partition(":")
        value = float(raw)
        if not re.fullmatch(r"Wildlife\.\w+", key) or key in params or not math.isfinite(value):
            raise ValueError(f"野兽参数无效或重复 {item}")
        params[key] = value
    for item in row["species"].split(","):
        key, _, brain = item.partition(":")
        if not re.fullmatch(r"[1-9]\d*", key) or key in species or brain not in ("2", "3"):
            raise ValueError(f"野外物种或策略无效 {item}")
        species[key] = int(brain)
    return dict(catalog=row["catalog"], params=params, species=species)


def measure_load(rows, mode, count):
    """按实际模拟步判断场景是否成立。集中追击包含预警和收招，堵路只计追击未能迈步。"""
    samples = len(rows)
    near = count - 1  # 狩猎场景保留一只远景个体
    group_steps = streak = longest = blocked_steps = 0
    for row in rows:
        if row["chasing"] * 2 >= near:
            group_steps += 1
            streak += 1
            longest = max(longest, streak)
        else:
            streak = 0
        if row["chaseBlocked"]:
            blocked_steps += 1
    load = dict(chaseShare=sum(row["chasing"] for row in rows) / (count * samples),
                groupSteps=group_steps, longestGroupSteps=longest, blockedSteps=blocked_steps,
                blockedStepShare=blocked_steps / samples)
    # 负载有效性与性能达标分开。至少半数步有半数近场兽参战，连续区间至少占窗口四分之一。
    if mode == "Patrol":
        if any(row["chasing"] or row["chaseRequests"] or row["chaseBlocked"] for row in rows):
            raise ValueError(f"巡游混入追击 {load}")
    elif group_steps * 2 < samples or longest * 4 < samples:
        raise ValueError(f"{mode} 未形成持续的集中追击 {load}")
    if mode == "Blocked" and (blocked_steps * 4 < samples or not any(row["chaseRequests"] for row in rows)):
        raise ValueError(f"追击受阻不足四分之一采样步或未触发追击寻路 {load}")
    return load


def summarize(server, mode, count, samples):
    rows = records(server, "WildCostStep", ["step", *METRICS], samples)
    for i, row in enumerate(rows, 1):
        if (row["step"] != i or max(row["stale"] + row["budget"], row["chaseRequests"]) > row["requests"]
                or row["chaseBlocked"] > row["blocked"]
                or max(row["chasing"], row["pending"], row["blocked"], row["requests"]) > count):
            raise ValueError(f"野兽步号或计数异常，预期第 {i} 步，实际 {row}")
    result = {}
    for metric in METRICS:
        values = sorted(row[metric] for row in rows)
        # 按完整模拟步取最近秩分位数，包括未执行该阶段的零耗时步。
        result[metric] = dict(p50=values[(samples - 1) // 2], p95=values[(95 * samples - 1) // 100],
                              max=values[-1], total=sum(values))
    requests = result["requests"]["total"]
    # 已缓存路线失效与新查询返回过期分开统计。无查询时不存在过期率。
    return result, result["stale"]["total"] / requests if requests else None, measure_load(rows, mode, count)


def connections(server, clients, count, samples):
    rows = records(server, "WildCostNet", "player bytes relevantMin relevantMax samples flushes elapsedUs".split(), 2)
    net = {row["player"]: row for row in rows}
    if len(net) != 2:
        raise ValueError("专服未记录两条独立连接")
    # 网络刷新按服务端帧计数。慢帧可以补多个 AI 步，也可能有多帧才轮到一次 AI 步。
    windows = {(row["flushes"], row["elapsedUs"]) for row in rows}
    if len(windows) != 1 or not rows[0]["flushes"] or not rows[0]["elapsedUs"]:
        raise ValueError(f"网络刷新窗口为空或不一致 {windows}")
    result = {}
    for late, client in enumerate(clients):
        peer, = records(client, "NetworkWildCost OK", "player late first total far fullMs".split())
        sent = net.pop(peer["player"], None)
        if not sent or sent["samples"] != samples or sent["relevantMin"] != count or sent["relevantMax"] != count:
            raise ValueError(f"连接、相关野兽数量或连接采样窗口不符 {peer}")
        # 远景个体布置在落点和路线中心 60 米外，至少要超出本机 AI 调试视图的 35 米近场。
        if peer["late"] != late or peer["total"] != count or not 1 <= peer["first"] <= count or peer["far"] <= 3500:
            raise ValueError(f"客户端首帧、完整快照或远景不符 {peer}")
        result["late" if late else "initial"] = {
            **peer, **sent, "bytesPerSecond": sent["bytes"] * 1_000_000 / sent["elapsedUs"]}
    return result


def capture(folder, mode, count, seed, warmup, samples):
    server, *clients = [read_log(folder / f"{role}.log") for role in ("Server", "Client1", "Client2")]
    expected = dict(mode=mode, count=count, seed=seed, warmup=warmup, samples=samples)
    start, = records(server, "WildCostRun", [*expected, "build", "platform"])
    end, = records(server, "WildCost OK", expected)
    if "WildCost ERROR" in server or end != expected or any(start[k] != v for k, v in expected.items()):
        raise ValueError("采样失败或专服启动、结束参数与本轮不符")
    if not re.search(rf"GalaxyHaven GalaxySeed={seed}\b", server):
        raise ValueError("未确认专服星图种子")
    scene, = records(server, "WildCostScene", "route crc count near walls herd".split())
    if (scene["count"] != count or scene["near"] != (0 if mode == "Patrol" else count - 1)
            or scene["walls"] != (12 if mode == "Blocked" else 0)):
        raise ValueError(f"负载布置与预期不符 {scene}")
    config = dict(loadVersion=LOAD_VERSION, ai=ai_config(server), seed=seed, warmup=warmup, samples=samples,
                  build=start["build"], platform=start["platform"],
                  route=scene.pop("route"), routeCrc=scene.pop("crc"), clientFps=CLIENT_FPS, clientRhi=CLIENT_RHI)
    hardware = re.search(r"LogInit: OS: (.+)", server)
    if hardware:
        config["hardware"] = hardware[1].strip()
    for key, pattern in (("engine", r"LogInit: Engine Version: (.+)"),
                         ("planet", r"GalaxyHaven planet (id=\S+ version=\d+ seed=\d+ diameter=\d+ "
                                    r"template=\S+ config=[0-9a-f]{8} candidate=\d+ "
                                    r"material=[0-9a-f]{8} landmarks=[0-9a-f]{8} environment=[0-9a-f]{8} trees=\d+)\b"),
                         ("surface", r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)")):
        matches = [re.findall(pattern, log) for log in (server, *clients)]
        if len(matches[0]) != 1 or not all(m == matches[0] for m in matches):
            raise ValueError(f"三端 {key} 缺失或不一致 {matches}")
        config[key] = matches[0][0].strip()
    stats, stale_rate, load = summarize(server, mode, count, samples)
    case = dict(scene=dict(mode=mode, **scene), stats=stats, staleRate=stale_rate, load=load,
                connections=connections(server, clients, count, samples))
    return config, case


def compare(current, baseline):
    """仅按相同负载和连接角色计算差值。玩家编号只在当次会话内使用。"""
    if current["config"] != baseline["config"]:
        changed = [k for k, v in current["config"].items() if baseline["config"].get(k) != v]
        raise ValueError(f"运行条件与基线不一致 {changed}")
    deltas = {}
    for key, case in current["cases"].items():
        old = baseline["cases"].get(key)
        if not old or old["scene"] != case["scene"]:
            raise ValueError(f"缺少同条件的初始种群和场景 {key}")
        stats = {name: {k: v - old["stats"][name][k] for k, v in values.items()}
                 for name, values in case["stats"].items()}
        metrics = ("bytes", "bytesPerSecond", "flushes", "elapsedUs", "first", "far", "fullMs")
        net = {role: {k: values[k] - old["connections"][role][k] for k in metrics}
               for role, values in case["connections"].items()}
        stale = (case["staleRate"] - old["staleRate"]
                 if case["staleRate"] is not None and old["staleRate"] is not None else None)
        load = {k: v - old["load"][k] for k, v in case["load"].items()}
        deltas[key] = dict(stats=stats, connections=net, staleRate=stale, load=load)
    return deltas


def wait_marker(path, marker, processes, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if any(p.poll() is not None for p in processes):
            raise ValueError(f"联机进程提前退出 {path.parent}")
        data = read_log(path) if path.is_file() else ""
        if "WildCost ERROR" in data or "No automation tests matched" in data or "Test Completed. Result={Fail" in data:
            raise ValueError(f"采样或自动化失败 {path}")
        if re.search(marker, data):
            return
        time.sleep(.5)
    raise TimeoutError(f"等待采样标记超时 {marker} {path}")


def run_case(editor, folder, mode, count, args):
    folder.mkdir()
    print(folder, flush=True)
    processes = []
    players = workspace.player_tickets()

    def start(name, *flags):
        log = folder / f"{name}.log"
        command = [editor, workspace.PROJECT, *flags, "-GHTestHome", f"-GHWildCostCount={count}",
                   "-unattended", "-nosplash", "-nosound", "-NoLiveCoding", "-NoPause", f"-abslog={log}",
                   "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        process = subprocess.Popen(command, cwd=ROOT, env=workspace.player_env(name, players),
                                   creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, log

    try:
        server, log = start("Server", f"/Engine/Maps/Entry?GalaxySeed={args.seed}", "-server", "-nullrhi", "-GHPlanet=H1",
                            f"-port={args.port}", "-MULTIHOME=127.0.0.1", f"-GHWildCostMode={mode}",
                            f"-GHWildCostSeed={args.seed}", f"-GHWildCostWarmup={args.warmup}",
                            f"-GHWildCostSteps={args.steps}")
        address = workspace.wait_for_server(server, log)
        tests = []
        for name in ("Client1", "Client2"):
            late = name == "Client2"
            _, path = start(name, address, "-game", CLIENT_RHI,
                            "-windowed", "-RenderOffscreen", "-ResX=1000", "-ResY=720",
                            f"-GameUserSettingsIni={folder / name}.ini",
                            f"-ExecCmds=t.MaxFPS {CLIENT_FPS},Automation Now;RunTests ^{TEST}$",
                            *(["-GHWildCostLate"] if late else []))
            tests.append((path, TEST))
            if not late:
                wait_marker(path, rf"NetworkWildCost ready count={count}\b", processes, 140)
        # 客户端用例完成后进程继续在线，保留两条真实连接直到专服结束测量。
        if not wait_for_tests(tests, processes):
            raise ValueError(f"客户端自动化失败 {folder}")
        wait_marker(log, r"\bWildCost OK .* samples=\d+\r?\n", processes, 120 + .3 * (args.warmup + args.steps))
        return capture(folder, mode, count, args.seed, args.warmup, args.steps)
    finally:
        for proc in reversed(processes):
            if proc.poll() is None:
                proc.terminate()
            try:
                proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--counts", nargs="+", type=int, choices=COUNTS, default=COUNTS)
    parser.add_argument("--modes", nargs="+", choices=MODES, default=MODES)
    parser.add_argument("--seed", type=int, default=2026)
    parser.add_argument("--warmup", type=int, default=30, help="预热步数，0～3600")
    parser.add_argument("--steps", type=int, default=120, help="采样步数，1～3600")
    parser.add_argument("--port", type=int, default=8441)
    parser.add_argument("--output", type=Path, help="新结果文件，默认写入本轮日志目录的 results.json")
    parser.add_argument("--baseline", type=Path, help="对照已有结果文件，报告本轮减基线的差值")
    args = parser.parse_args()
    if not 0 < args.seed <= 2147483647 or not 0 <= args.warmup <= 3600 or not 1 <= args.steps <= 3600:
        parser.error("种子须为正 int32，预热为 0～3600 步，采样为 1～3600 步")
    if not 1 <= args.port <= 65535 or any(len(set(items)) != len(items) for items in (args.counts, args.modes)):
        parser.error("端口须为 1～65535，数量和场景不能重复")
    if args.output and args.output.exists():
        parser.error("请指定新的结果文件，避免覆盖既有基线")

    host = workspace.host_platform()
    unreal = json.loads(read_log(ROOT / "dependencies.yaml"))["unreal"]
    path = workspace.resolve(unreal, "UE_ROOT")
    if not os.environ.get("UE_ROOT") and not path.is_dir():
        path = ROOT.parent / "ThirdPart/UnrealEngine"
    editor = workspace.engine(path, unreal) / "Binaries" / host.name / host.editor
    if not editor.is_file():
        raise ValueError(f"请先编译编辑器 {editor}")
    baseline = json.loads(read_log(args.baseline)) if args.baseline else None
    if args.baseline and (not isinstance(baseline, dict) or not isinstance(baseline.get("config"), dict)
                          or not isinstance(baseline.get("cases"), dict)):
        raise ValueError("野兽基线缺少运行条件或场景")
    if args.baseline and baseline["config"].get("loadVersion") != LOAD_VERSION:
        raise ValueError(f"野兽采样口径已变更，请使用第 {LOAD_VERSION} 版重新采集基线")
    root = Path(tempfile.mkdtemp(prefix="WildCost-", dir=workspace.log_directory()))
    output = args.output or root / "results.json"
    machine = dict(node=platform.node(), processor=platform.processor(), arch=platform.machine(),
                   os=platform.platform(), threads=os.cpu_count())
    tuning = ROOT / "Config/DefaultTuning.ini"
    report = dict(cases={})
    for count in args.counts:
        for mode in args.modes:
            key = f"{mode}/{count}"
            config, case = run_case(editor, root / f"{mode}-{count}", mode, count, args)
            config.update(machine=machine, tuning=hashlib.sha256(tuning.read_bytes()).hexdigest())
            if report.setdefault("config", config) != config:
                raise ValueError(f"本轮地形、路线、构建或配置发生变化 {key}")
            report["cases"][key] = case
            print(key, "每步开销（微秒）", case["stats"]["advanceUs"], "过期率", case["staleRate"],
                  "实际负载", case["load"], flush=True)
            if baseline is not None:
                # 先核对本场条件，避免机器或构建不匹配时仍跑完整轮。
                delta = compare(dict(config=config, cases={key: case}), baseline)
                report.setdefault("delta", {}).update(delta)
                print(key, "相对基线每步差值（微秒）", delta[key]["stats"]["advanceUs"])
        if "Hunt" in args.modes and "Blocked" in args.modes:
            herds = {report["cases"][f"{mode}/{count}"]["scene"]["herd"] for mode in ("Hunt", "Blocked")}
            if len(herds) != 1:
                raise ValueError(f"索敌与堵路场景的初始种群不同，数量 {count}")
    output.parent.mkdir(parents=True, exist_ok=True)
    content = json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False)
    with output.open("x", encoding="utf-8") as file:
        file.write(content + "\n")
    print("野兽采样结果", output)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"采集失败 {error}")
