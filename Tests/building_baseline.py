"""保存通过联机验收的建造结果，离线比较两轮行为及分段开销。"""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import re
from statistics import median

from journey_building import BUILDING, GROUPS, SINGLE_BUILDER
from journey_logs import read_log

SWITCHES = ("GH_NO_BLUEPRINT_CACHE", "GH_NO_SUPPORT_CACHE", "GH_VOXEL_COMPARE", "GH_SUPPORT_COMPARE",
            "GH_NO_JOINT_CACHE")
JOINTS = ("joint_cold", "joint_geometry", "joint_cuts", "joint_hits", "joint_broken", "joint_direct",
          "joint_checks", "joint_differences")
OPERATIONS = {f"{size}/{op}" for size in (100, 1000, 10000) for op in ("trim", "post", "collapse")}
MATRIX = {f"{scene}/{op}" for scene in ("unrelated", "history", "connected") for op in OPERATIONS}
FLOOR_HISTORY = {"floor_history/" + op for op in OPERATIONS}
DRILLS = {"drill/1", "drill/8", "drill/16", "drill/through"}


def _fields(line, names):
    fields = dict(re.findall(r"(\w+)=(\S+)", line))
    return {key: float(fields[key]) if key.endswith("_ms") else int(fields[key]) for key in names.split()}


def _matrix(log):
    behavior, performance = {}, {}
    for scene, op, line in re.findall(r"StockPerf baseline scene=(\w+) op=(\w+) (.*)", log):
        values = _fields(line, "initial final removed copied changed domain groups warmup n "
                               "first_ms median_ms p95_ms max_ms peak_visible_bytes "
                               "p95_copy_ms p95_contacts_ms p95_structure_ms scanned pairs old_pairs edges rounds fracture "
                               "floor_visits floor_removed first_graph_ms first_solve_ms first_compare_ms p95_graph_ms "
                               "p95_solve_ms p95_compare_ms total_graph_builds total_graph_hits peak_graph_bytes "
                               "total_passes total_folded total_differences first_joints_ms p95_joints_ms "
                               + " ".join("total_" + key for key in JOINTS))
        key = f"{scene}/{values['initial']}/{op}"
        if key in performance or values["n"] <= 0:
            raise ValueError(f"结构性能样本重复或为空 {key}")
        # 同基准删除记录只扩展性能矩阵，跨阶段行为仍按原 27 组比较。
        if key in MATRIX:
            behavior[key] = {k: values.pop(k) for k in ("initial", "final", "removed", "changed", "groups", "fracture")}
        performance[key] = values
    if performance.keys() != (MATRIX | FLOOR_HISTORY):
        raise ValueError(f"结构性能场景不匹配 {sorted((MATRIX | FLOOR_HISTORY) ^ performance.keys())}")
    for line in re.findall(r"StockPerf drill (.*)", log):
        values = _fields(line, "cuts through boxes volume_cm3 connected warmup n first_ms median_ms p95_ms max_ms")
        key = "drill/through" if values["through"] else f"drill/{values['cuts']}"
        if key in behavior or not values["n"]:
            raise ValueError(f"切削样本重复或为空 {key}")
        behavior[key] = {k: values.pop(k) for k in ("cuts", "through", "volume_cm3", "connected")}
        performance[key] = values
    if behavior.keys() != (MATRIX | DRILLS):
        raise ValueError("切削场景不完整")
    # 保留旧千件结构计时以及独立的全接面、组合展开/解码结果，不能与固定输入矩阵混算。
    for name, line in re.findall(r"StockPerf (trim|post|collapse|contact|assembly) (.*)", log):
        values = _fields(line, "warmup n median_ms p95_ms max_ms")
        if name == "assembly":
            values.update(_fields(line, "count decode_median_ms decode_p95_ms decode_max_ms pages payload_bytes peak_output_bytes"))
        elif name == "contact":
            values.update(_fields(line, "count updated spatial_index_bytes"))
        else:
            values.update(_fields(line, "initial final changed domain peak_visible_bytes"))
        size = values["count"] if "count" in values else values["initial"]
        performance[f"stock/{name}/{size}"] = values
    return behavior, performance


def _summary(rows):
    elapsed = [row["elapsed_ms"] for row in rows]
    result = dict(n=len(rows), first_ms=elapsed[0], median_ms=median(elapsed), max_ms=max(elapsed))
    for key in rows[0]:
        # 容量取组内峰值。体素工作区按单件单次对照计，不累加各次临时内存。
        if key in ("layout_bytes", "work_bytes", "graph_bytes"):
            result["peak_" + key] = max(row[key] for row in rows)
            continue
        # 冷启动或求解差异可能只发生一次，不能用分位数代替累计次数。
        if key.startswith(("layout_", "floor_", "batch_", "joint_")) or key in (
                "graph_builds", "graph_hits", "passes", "folded", "differences"):
            result["total_" + key] = sum(row[key] for row in rows)
            continue
        values = sorted(row[key] for row in rows)
        label = "p95_ms" if key == "elapsed_ms" else "p95_" + key
        result[label] = values[math.ceil(.95*len(values))-1]
    return result


def _voxel(logs):
    samples = defaultdict(list)
    for role, log in logs.items():
        for line in re.findall(r"StockPerf voxel (.*)", log):
            status = re.search(r"\bstatus=(\w+)\b", line)
            if not status:
                raise ValueError(f"{role} 体素对照缺少状态")
            values = _fields(line, "before ordered first scene after cells boxes components changed elapsed_ms box_ms "
                                   "encode_ms edit_ms label_ms merge_ms verify_ms work_bytes")
            group = f"{role}/voxel/status={status[1]}/" + "/".join(
                f"{key}={values.pop(key)}" for key in ("before", "ordered", "first", "scene"))
            samples[group].append(values)
    return {key: _summary(rows) for key, rows in samples.items()}


def _traffic(log, with_rpc):
    # 与 journey_logs.report_page_bytes 一样，先逐页对齐 RPC，再剔除空场景的首次同步。
    pages = re.findall(r"building page player=\S+ seq=\d+ base=(-?\d+) rev=(\d+).*? bytes=(\d+)", log)
    sizes = re.findall(r"Sent RPC: .*?::ClientPage \[([\d.]+) bytes\]", log)
    if with_rpc and (not pages or len(pages) != len(sizes)):
        raise ValueError("建筑页与 RPC 计数不符")
    traffic = {}
    for i, (base, rev, size) in enumerate(pages):
        if rev == "0":
            continue
        key = "Server/snapshot" if base == "-1" else "Server/delta"
        data = traffic.setdefault(key, dict(pages=0, payload_bytes=0))
        data["pages"] += 1
        data["payload_bytes"] += int(size)
        if with_rpc:
            data["rpc_bytes"] = data.get("rpc_bytes", 0) + float(sizes[i])
    return traffic


def _network(logs, case, with_rpc):
    server = logs["Server"]
    states, poses = {}, {}
    for rev, count, crc, pose in re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+) pose=(\w+)", server):
        if rev != "0":
            states[rev] = dict(parts=int(count), crc=crc)
            poses[rev] = pose
    if set(map(int, states)) != set(range(1, BUILDING[case]+1)):
        raise ValueError(f"{case} 权威版本缺失")

    samples, operations, receipts = defaultdict(list), [], []
    performance = {}
    for role, log in logs.items():
        applied = False
        for phase, line in re.findall(r"StockPerf sample phase=(\w+) (.*)", log):
            tags = _fields(line, "action pattern rev result")
            if phase == "replica" and tags["rev"] > 0:
                applied = True
            group = f"{role}/{phase}/action={tags['action']}/pattern={tags['pattern']}/result={tags['result']}"
            if phase in ("authority", "replica", "reply"):
                # 空快照、首放、原位重编组常是同一类动作，用修订号区分。
                group += f"/rev={tags['rev']}"
            fields = "world elapsed_ms"
            if phase != "reply":
                fields += (" contacts_ms structure_ms commit_ms copy_ms copied copy_bytes scanned pairs "
                           "nodes edges rounds validate_ms install_ms old_pairs floor_visits floor_removed "
                           "graph_ms solve_ms compare_ms graph_builds graph_hits graph_bytes passes folded differences "
                           "joints_ms " + " ".join(JOINTS))
            if phase in ("authority", "replica"):
                fields += " install_grid_ms make_body_ms register_box_ms enable_body_ms notify_body_ms boxes"
            if " layout_builds=" in line:
                fields += (" layout_builds layout_hits layout_pairs layout_bytes layout_discarded "
                           "batch_checks batch_members batch_prior batch_nearby batch_existing batch_accepted batch_new")
                layers = _fields(line, "layers")["layers"]
                if layers > 1:
                    group += f"/layers={layers}"
            samples[group].append(_fields(line, fields))
            if phase == "authority" and role == "Server":
                op = tags | _fields(line, "added updated retired reused skipped shortage risk plan fracture before_stock after_stock")
                if op["result"] and op["before_stock"] != op["after_stock"]:
                    raise ValueError(f"{case} 施工被拒绝后库存改变 {op}")
                # 竞建胜方不固定。保留是否结算，具体扣料由 verify_race 按胜负核验。
                if case == "UnifiedRace":
                    op["charged"] = op.pop("before_stock") != op.pop("after_stock")
                operations.append(op)
        if role != "Server":
            if not applied:
                raise ValueError(f"{case} {role} 缺少副本采样")
            frame = re.search(r"StockPerf client (.*)", log)
            if frame:
                performance[f"{role}/frames"] = _fields(frame[1], "count frames median_ms p95_ms max_ms process_peak_rss")
            # 玩家编号、先入场的一端与竞建胜方之间没有固定对应关系。逐端约束由 verify_results 检查。
            marker = f"StockUI OK case={case}" if case in SINGLE_BUILDER else f"{case} OK"
            match = re.search(rf"Network{marker} (.*)", log)
            if not match:
                raise ValueError(f"{case} {role} 缺少建造结果")
            receipts.append(sorted((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", match[1])
                                   if k not in ("player", "first", "recovered")))
    if not operations or not receipts:
        raise ValueError(f"{case} 缺少专服采样或客户端收据")
    if case == "UnifiedRace":
        operations.sort(key=lambda op: tuple(op.values()))
    behavior = dict(states=states, operations=operations, receipts=sorted(receipts))
    performance.update({key: _summary(rows) for key, rows in samples.items()})
    performance.update(_traffic(server, with_rpc))
    return behavior, poses, performance


def capture(session, case, clients, output, config):
    """调用方已核对当轮各端状态。每个独立目录、每个场景只允许写一次。"""
    # 客户端在结束后仍可能逐帧预览。读取时只取完整行，行内缺字段仍由下方校验拒绝。
    logs = {role: read_log(session / f"{role}.log").rpartition("\n")[0] for role in ("Server", *clients)}
    config = config.copy()
    prefixes = {"engine": "LogInit: Engine Version: ", "build": "LogInit: Build Configuration: "}
    if case in BUILDING:
        prefixes.update(terrain="GalaxyHaven home ready: ", placement="GalaxyHaven placement tuning ")
    for name, prefix in prefixes.items():
        match = re.search(re.escape(prefix) + r"(.+)", logs["Server"])
        if not match:
            raise ValueError(f"{case} 缺少运行配置信息 {name}")
        config[name] = match[1].strip()
    try:
        if case == "BuildingServer":
            behavior, performance = _matrix(logs["Server"])
            poses = {}
        elif case in BUILDING:
            behavior, poses, performance = _network(logs, case, config["build_traffic"])
        else:
            raise ValueError(f"不支持的建造场景 {case}")
        performance.update(_voxel(logs))
        # 非采样时段也会触发支撑对照。告警与采样可能重合，单独记录，不相加。
        for role, log in logs.items():
            warnings = len(re.findall(r"StockPerf support nodes=\d+ edges=\d+ differences=[1-9]\d*", log))
            if warnings:
                performance[f"{role}/support"] = dict(support_warnings=warnings)
            joint_warnings = len(re.findall(r"StockPerf joint upper=\d+ lower=\d+ mismatch", log))
            if joint_warnings:
                performance[f"{role}/joints"] = dict(joint_warnings=joint_warnings)
    except KeyError as exc:
        raise ValueError(f"{case} 缺少采样字段 {exc}") from exc
    data = dict(case=case, config=config, behavior=behavior, poses=poses, performance=performance)
    if case in GROUPS:
        rays = re.findall(r"StockPerf group_ray=(\S+)", logs["Client1"])
        if len(rays) != 1 or (config.get("replay") and rays[0] != config["replay"][case]):
            raise ValueError(f"{case} 首放射线或施工端不符")
        data["group_ray"] = rays[0]
        if config.get("replay"):
            probes = re.findall(r"StockPerf stack (.+)", logs["Client1"])
            plans = re.findall(r"StockPerf sample phase=preview (.*? layers=[248] .*)", logs["Client1"])
            if len(probes) != 3 or len(plans) != 3:
                raise ValueError(f"{case} 叠建采样不完整")
            stacks = []
            for layers, probe, plan in zip((2, 4, 8), probes, plans):
                try:
                    row = _fields(probe, "layers result added skipped shortage problem partition")
                    sample = _fields(plan, "layers plan batch_prior")
                except KeyError as exc:
                    raise ValueError(f"{case} 缺少叠建字段 {exc}") from exc
                if row["layers"] != layers or sample["layers"] != layers or not sample["batch_prior"]:
                    raise ValueError(f"{case} 未覆盖 {layers} 组请求中的前组支撑")
                stacks.append(row | {"plan": sample["plan"]})
            behavior["stacks"] = stacks
    content = json.dumps(data, ensure_ascii=False, allow_nan=False, indent=2)
    output.mkdir(parents=True, exist_ok=True)
    path = output / f"{case}.json"
    with path.open("x", encoding="utf-8") as file:
        file.write(content + "\n")
    return path


def load(folder):
    cases = {}
    for path in sorted(folder.glob("*.json")):
        data = json.loads(read_log(path))
        if not isinstance(data, dict) or data.get("case") != path.stem or (
                path.stem not in BUILDING and path.stem != "BuildingServer"):
            raise ValueError(f"建造场景与文件不符 {path}")
        if not all(isinstance(data.get(k), dict) and data[k] for k in ("config", "behavior", "performance")):
            raise ValueError(f"基线数据不完整 {path}")
        if path.stem == "BuildingServer":
            required = MATRIX | DRILLS
            if "switches" in data["config"]:
                required |= FLOOR_HISTORY
            if data["behavior"].keys() != (MATRIX | DRILLS) or not required.issubset(data["performance"]):
                raise ValueError(f"结构性能场景不完整 {path}")
        elif not all(data["behavior"].get(k) for k in ("states", "operations", "receipts")):
            raise ValueError(f"联机行为缺失 {path}")
        cases[path.stem] = data
    if not cases:
        raise ValueError(f"没有建造基线 {folder}")
    expected = sorted(cases)
    switches = cases[expected[0]]["config"].get("switches")
    # 只在采集接头指标的轮次要求对应开关。P7 的对照数据没有此项，不能推定其值。
    keys = set(SWITCHES)
    if not any("total_joint_hits" in row for case in cases.values() for row in case["performance"].values()):
        keys.remove("GH_NO_JOINT_CACHE")
    if switches is not None and (not isinstance(switches, dict) or switches.keys() != keys
                                 or not all(isinstance(value, bool) for value in switches.values())):
        raise ValueError(f"建造实验开关不完整 {folder}")
    for data in cases.values():
        if data["config"]["cases"] != expected:
            raise ValueError(f"采集未完成或混入其他场景 {folder}")
        if data["config"].get("switches") != switches:
            raise ValueError(f"同一目录内实验开关不同 {folder}")
    return cases, switches


def report(cases, switches):
    """整轮判定，单个场景不要求同时触发切削和分支折叠。"""
    voxels = Counter()
    joints = Counter()
    folded = differences = warnings = 0
    solved_groups = folded_groups = 0
    for case, data in cases.items():
        for group, row in data["performance"].items():
            status = re.search(r"/voxel/status=(\w+)/", group)
            if status:
                voxels[status[1]] += row["n"]
            solved_groups += row.get("total_passes", 0) > 0
            folded_groups += row.get("total_folded", 0) > 0
            folded += row.get("total_folded", 0)
            differences += row.get("total_differences", 0)
            warnings += row.get("support_warnings", 0)
            if "total_joint_hits" in row:
                joints.update({key: row["total_" + key] for key in JOINTS})
            joints["warnings"] += row.get("joint_warnings", 0)
            if ((status and status[1] == "mismatch") or row.get("total_differences") or row.get("support_warnings")
                    or row.get("total_joint_differences") or row.get("joint_warnings")):
                print("  对照差异", case, group)

    def verdict(name, covered, failed):
        if failed:
            return "存在差异", False
        if covered:
            return "已覆盖，未发现结算差异", True
        if switches is None:
            return "未记录开关且无有效样本", True
        return ("已开启但未覆盖", False) if switches[name] else ("关闭", True)

    completed = voxels["exact"] + voxels["layout"]
    voxel, voxel_ok = verdict("GH_VOXEL_COMPARE", completed, voxels["mismatch"])
    support, support_ok = verdict("GH_SUPPORT_COMPARE", folded, differences or warnings)
    print("  体素切削", voxel, f"完成 {completed}/{sum(voxels.values())} 刀", dict(voxels))
    if voxels["layout"]:
        print("  材料占据相同但分盒或顺序不同，不能直接替换", voxels["layout"])
    print("  支撑折叠", support, f"触发折叠 {folded_groups}/{solved_groups} 个求解分组",
          f"folded={folded} differences={differences} warnings={warnings}")
    joint_ok = not (joints["joint_differences"] or joints["warnings"])
    if switches and "GH_NO_JOINT_CACHE" in switches:
        hits, checks = joints["joint_hits"], joints["joint_checks"]
        builds = sum(joints[key] for key in ("joint_cold", "joint_geometry", "joint_cuts", "joint_direct"))
        print(f"  接头计算 {builds} 次，复用 {hits} 次，逐边复核 {checks} 次", dict(joints))
        if switches["GH_SUPPORT_COMPARE"] and not switches["GH_NO_JOINT_CACHE"] and (not hits or checks != hits):
            print("  接头对照未覆盖全部命中或没有命中样本")
            joint_ok = False
    return voxel_ok and support_ok and joint_ok


def compare(baseline, candidate, *, subset=False):
    left, before = load(baseline)
    right, after = load(candidate)
    if subset:
        if not right.keys() <= left.keys():
            raise ValueError(f"基准缺少本轮场景 {sorted(right.keys() - left.keys())}")
        print("仅比较本轮实测场景", *sorted(right))
        print("未复测", *sorted(left.keys() - right.keys()))
        left = {case: left[case] for case in right}
    elif left.keys() != right.keys():
        raise ValueError(f"场景集合不同 {sorted(left.keys() ^ right.keys())}")
    if before is None or after is None:
        print("历史基线未记录实验开关，需另行核对耗时条件", before or "未知", "→", after or "未知")
    elif before != after:
        print("实验开关不同，请按 A/B 条件解读耗时", before, "→", after)

    def conditions(data):
        config = data["config"] | dict(versions=None, switches=None)
        if subset:
            config.pop("cases")
            if "replay" in config:
                config["replay"] = {case: config["replay"][case] for case in right}
        return config

    ok = True
    for case, a in left.items():
        b = right[case]
        if conditions(a) != conditions(b):
            raise ValueError(f"{case} 运行条件不同 {a['config']} / {b['config']}")
        print(case)
        for key in sorted(a["behavior"].keys() | b["behavior"].keys()):
            x, y = a["behavior"].get(key), b["behavior"].get(key)
            if x != y:
                ok = False
                if isinstance(x, list) and isinstance(y, list):
                    i = next((i for i, pair in enumerate(zip(x, y)) if pair[0] != pair[1]), min(len(x), len(y)))
                    key, x, y = f"{key}[{i}]", x[i:i+1], y[i:i+1]
                print("  行为差异", key, x, "→", y)
        # 常规选址的跨轮姿态差异单列。固定射线重放还要求跨轮一致。
        if a["poses"] != b["poses"]:
            if a["config"].get("replay"):
                ok = False
            print("  请复核姿态摘要", a["poses"], "→", b["poses"])
        for group in sorted(a["performance"].keys() | b["performance"].keys()):
            x, y = a["performance"].get(group, {}), b["performance"].get(group, {})
            stats = [f"{k}={x.get(k, '缺')}→{y.get(k, '缺')}" for k in sorted(x.keys() | y.keys())
                     if x.get(k) != y.get(k) or k in ("n", "p95_ms", "pages", "rpc_bytes")]
            print(" ", group, *stats)
    print("建造离散行为一致，姿态提示需另行复核" if ok else "建造行为不一致")
    print("基准轮", baseline)
    left_ok = report(left, before)
    print("对照轮", candidate)
    right_ok = report(right, after)
    return ok and left_ok and right_ok


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--subset", action="store_true", help="按本轮实测用例从完整基线取对照，列出未复测项")
    args = parser.parse_args()
    try:
        passed = compare(args.baseline, args.candidate, subset=args.subset)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.error(str(error))
    raise SystemExit(0 if passed else 1)
