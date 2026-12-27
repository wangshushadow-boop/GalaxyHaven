"""读取自动化日志，核验流量统计和调试会话。"""
from contextlib import contextmanager
from contextvars import ContextVar
import math
import re


_starts = ContextVar("journey_log_starts", default={})


@contextmanager
def log_window(starts):
    """业务核对仍按路径读取，每个角色只能看到本场开始之后的日志。"""
    token = _starts.set(starts)
    try:
        yield
    finally:
        _starts.reset(token)


def read_log(path):
    start = _starts.get().get(path, 0)
    with path.open(encoding="utf-8", errors="replace") as stream:
        if start:
            stream.seek(start)
        return stream.read()


def report_hit_traffic(path):
    """按连接统计可靠确认发送量与不可靠广播排队量，包含反击，不含传输开销。"""
    data = read_log(path)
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
        data = read_log(session / (actor + ".log"))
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


def report_page_bytes(path):
    """逐页对应专服发送的 ClientPage，统计 RPC 数据和头部，不含整包传输开销。"""
    log = read_log(path)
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
        data = read_log(session / f"{name}.log")
        for method, size in re.findall(r"Sent RPC: [^\n]*?GHDebugComponent[^\n]*?::(\w+) \[([\d.]+) bytes\]", data):
            calls.setdefault(method, []).append(float(size))
    print(case, "调试 RPC 数量和字节", {name: (len(items), round(sum(items), 1))
                                     for name, items in calls.items()}, flush=True)
    if case == "DebugDisabled":
        return not calls
    if case in ("DebugInspect", "DebugLocal"):
        return set(calls) == {"ServerHello", "ClientSnapshot"} and all(len(items) == 2 for items in calls.values())
    return True


def verify_debug(session, case, clients, ticket, second):
    log = session / "Server.log"
    if case == "TuningRestart":
        scenes = set()
        for name in ("Server", *clients):
            data = read_log(session / f"{name}.log")
            planet = re.search(r"GalaxyHaven planet id=\w+ version=\d+ seed=\d+ diameter=210 "
                               r"template=\S+ config=[0-9a-f]{8} candidate=\d+ "
                               r"material=[0-9a-f]{8} landmarks=[0-9a-f]{8} environment=[0-9a-f]{8} trees=\d+\b", data)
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
        return all("NetworkDebugDisabled OK" in read_log(session / f"{name}.log")
                   for name in clients) and "GHDebug grant" not in read_log(log)
    if not ticket:
        return True
    server_log = read_log(log)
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
        text = read_log(session / f"{client}.log")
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
