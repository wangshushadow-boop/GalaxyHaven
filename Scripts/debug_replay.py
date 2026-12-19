"""在新联调会话中按原回执的相对时间重放参数，首处分歧即停止。"""
import json
import math
from pathlib import Path
import time

from debug_tools import unique


def _number(value):
    return type(value) in (int, float) and math.isfinite(value)


def _load(path):
    records = []
    with Path(path).open(encoding="utf-8-sig") as source:
        for line, text in enumerate(source, 1):
            try:
                row = json.loads(text, object_pairs_hook=unique)
                if not isinstance(row, dict) or "command" in row or row["status"] not in ("Applied", "Unchanged"):
                    raise ValueError("只允许已确认的参数调整")
                if not _number(row["time"]) or row["time"] < (records[-1]["time"] if records else 0):
                    raise ValueError("时间无效或记录跨越了会话")
                if not isinstance(row["build"], str) or not _number(row["seed"]):
                    raise ValueError("缺少构建或种子")
                revision = row["revision"]
                if not _number(revision) or revision != int(revision) or not 0 <= revision <= 2147483647:
                    raise ValueError("版本无效")
                values, baseline = row["values"], row["baseline"]
                if (not isinstance(values, dict) or not isinstance(baseline, dict) or
                        values.keys() != baseline.keys() or not 1 <= len(values) <= 64 or
                        any(not _number(v) for v in (*values.values(), *baseline.values()))):
                    raise ValueError("参数或基线无效")
                records.append(row)
            except (KeyError, OverflowError, ValueError) as error:
                raise ValueError(f"回放文件第 {line} 行无效，{error}") from error
    if not records:
        raise ValueError("回放文件没有记录")
    return records


def _running(client):
    if client.poll() is not None:
        raise ValueError("回放客户端已退出")


def _ready(bridge, client):
    deadline = time.monotonic() + 150
    while time.monotonic() < deadline:
        _running(client)
        try:
            state = bridge.state()
            if state.get("session") and state.get("parameters"):
                return state
        except FileNotFoundError:
            pass
        time.sleep(.1)
    raise ValueError("等待客户端 state.json 超时")


def _compare(at, field, expected, actual, *, decimal=False):
    if decimal and _number(actual) and math.isclose(expected, actual, rel_tol=1e-10, abs_tol=1e-8):
        return
    if actual != expected:
        raise ValueError(f"回放分歧 {at}，{field} 预期 {expected!r}，实际 {actual!r}")


def _parameters(state):
    return {p["key"]: p for p in state["parameters"]}


def replay(bridge, replay_path, client):
    """仅使用 Bridge.state 和 Bridge.apply，当前游戏仍负责权限、校验与提交。"""
    records = _load(replay_path)
    initial = _ready(bridge, client)
    catalog = _parameters(initial)
    session = initial["session"]
    batches = []
    revisions = {}
    # 在首次写入前核对完整录制，避免直到中途才发现换服、改名或基线不同。
    for index, row in enumerate(records, 1):
        at = f"第 {index} 笔 {row['time']:.3f}s"
        for field in ("build", "seed"):
            _compare(at, field, row[field], initial.get(field))
        group = None
        base = int(row["revision"]) - int(row["status"] == "Applied")
        for key, value in row["baseline"].items():
            if key not in catalog:
                raise ValueError(f"回放分歧 {at}，未注册参数 {key}")
            item = catalog[key]
            domain = item["domain"]
            signature = (domain, item["policy"], item["local"])
            if group is None:
                group = signature
            _compare(at, f"{key} 领域、策略和作用域", group, signature)
            if not item["local"] and not initial.get("writer"):
                raise ValueError(f"回放分歧 {at}，{key} 需要调参写权限")
            _compare(at, f"{key} 基线", value, item["baseline"], decimal=not item["integer"])
            _compare(at, f"{key} 基版", base, revisions.get(domain, item["revision"]))
        revisions[group[0]] = row["revision"]
        batches.append((at, base, row))

    started = time.monotonic()
    for at, base, row in batches:
        deadline = started + row["time"]
        while True:
            _running(client)
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            time.sleep(min(.1, remaining))
        state = bridge.state()
        _compare(at, "会话", session, state["session"])
        current = _parameters(state)
        changes = {}
        for key, expected in row["values"].items():
            item = current[key]
            _compare(at, f"{key} 基版", base, item["revision"])
            _compare(at, f"{key} 基线", row["baseline"][key], item["baseline"], decimal=not item["integer"])
            changes[key] = None if expected == row["baseline"][key] else expected
        reply = bridge.apply({"base": base, "values": changes})
        _compare(at, "status", row["status"], reply["status"])
        _compare(at, "revision", row["revision"], reply["revision"])
        state = bridge.state()
        _compare(at, "会话", session, state["session"])
        actual = _parameters(state)
        for key, expected in row["values"].items():
            item = actual[key]
            _compare(at, f"{key} 版本", row["revision"], item["revision"])
            _compare(at, f"{key} 生效值", expected, item["value"], decimal=not item["integer"])
    print(f"已回放 {len(records)} 笔调参，基线、版本、判定与生效值一致", flush=True)
    return len(records)
