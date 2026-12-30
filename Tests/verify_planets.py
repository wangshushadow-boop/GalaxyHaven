"""在一台专服和两个独立客户端上验收星球生成、竞采、重连，输出各尺度的原始指标。"""
import argparse
import json
import math
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from journey_logs import read_log
from journey_session import wait_for_tests
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Scripts"))
import workspace

ROOT = workspace.ROOT


# 星球用例在 UE 内等待 300 秒，另给进程启动和结果写入留出时间。
PLANET_TIMEOUT = 330

# 两个银河种子使用相同的星位和尺度，另测干旱家园。
CASES = {"home": ("H1", 200, "Home", 2026), "arid": ("H1", 240, "Arid", 3141),
         "a2": ("A2", 500, "Forest", 2026),
         **{f"c{d}": ("C", d, "Hub", 2026) for d in (800, 1000, 1200)},
         **{str(d): ("A1", d, "Forest", 2026) for d in (400, 500, 600)},
         **{f"b{d}": ("B1", d, "CopperHill", 2026) for d in (400, 500, 600)}}
CASES.update({f"{key}-3141": (planet, size, template, 3141)
              for key, (planet, size, template, seed) in CASES.items() if seed == 2026})
METRIC = re.compile(r"LogTemp: Display: GalaxyHaven (?:planet perf )?(select|field|scene|update|join|forest|route|stream|plaza) (.*)")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def metrics(text):
    values = {}
    for key, line in METRIC.findall(text):
        row = {}
        for name, value in re.findall(r"(\w+)=(\S+)", line):
            row[name] = (int(value) if value.isdigit() else
                         float(value) if re.fullmatch(r"\d+\.\d+", value) else value)
        values.setdefault(key, []).append(row)
    return values


def one(text, pattern):
    found = re.findall(pattern, text)
    require(len(found) == 1, f"应有且仅有一条记录 {pattern}，实际 {len(found)}")
    return found[0]


def check_landings(logs, seed):
    # 票据槽由启动器分配。重连仍用第一槽，但 UE 玩家编号、控制器和区域批次均属于新连接。
    server = logs["Server"]
    first, _, reopened = server.partition("GalaxyHaven home close terrain=2")
    visits = [("Client1", first, 0, "0"), ("Client2", first, 1, "0")]
    if "Reopen" in logs:
        visits.append(("Reopen", reopened, 0, "2"))
    require(server.count("GalaxyHaven landing: up=") == server.count("GalaxyHaven building ready ") ==
            server.count("ResourceLanding ") == len(visits), "专服安全降落、碰撞确认或落点采样次数不符")

    def position(text, player):
        return one(text, rf"ResourceLanding galaxy={seed} player={player} x=([-\d.]+) y=([-\d.]+) z=([-\d.]+) controller=(\S+)")

    def natural(text, controller, area):
        return one(text, rf"GalaxyHaven landing region player={re.escape(controller)} region={area} natural=([0-9a-f]{{8}})\b")

    players = set()
    for name, session, slot, revision in visits:
        text = logs[name]
        actor, build, terrain, area, crc, player, batch = one(session,
            r"GalaxyHaven building ready player=(\S+) rev=(\d+) terrain=(\d+) parts=\d+ region=([1-9]\d*) "
            rf"crc=([0-9a-f]{{8}}) id=(\d+) slot={slot} batch=([1-9]\d*)\b")
        require((build, terrain) == ("0", revision) and (revision, player) not in players,
                name + " 入场修订或玩家身份不符")
        players.add((revision, player))
        require(text.count("ResourceLanding ") == 1, name + " 落点采样次数不符")
        *origin, owner = position(session, player)
        *xyz, local = position(text, player)
        require(owner == actor and math.dist(tuple(map(float, origin)), tuple(map(float, xyz))) <= 5.,
                name + " 玩家身份或落点与专服不一致")
        require(natural(session, actor, area) == natural(text, local, area), name + " 降落区域天然地形不一致")
        # 换区或追平可能产生多次确认，只接受专服放行该玩家所用的区域与批次。
        confirmed = one(text, rf"GalaxyHaven landing confirmed region={area} rev=(\d+) terrain=(\d+) "
                              rf"crc=([0-9a-f]{{8}}) player={re.escape(local)} batch={batch}\b")
        require(confirmed == (build, terrain, crc), name + " 降落区域修订或碰撞不一致")


def check_population(text, planet):
    rows = re.findall(r"\bWildPopulation [^\r\n]+", text)
    targets = re.findall(r"GalaxyHaven wildlife target=(\d+)", text)
    if planet == "C":
        require(not rows and not targets, "主星不应启动野怪布群")
        return
    expected = {"A2": {"6101"}, "B1": {"6102"}}.get(planet, {"6101", "6102"})
    require(rows and len(targets) == 1, f"{planet} 缺少唯一的初始种群目标或登记记录")
    initial = int(targets[0])
    for row in rows:
        counts = dict(re.findall(r" species(\d+)=(\d+)", row))
        target, present, missing = (int(one(row, rf" {key}=(\d+)")) for key in ("target", "present", "missing"))
        require(target == initial and f" planet={planet} " in row and set(counts) == expected and
                sum(map(int, counts.values())) == present and present + missing == target,
                f"{planet} 野外物种或数量不符 {row}")
        alive, down = (int(one(row, rf" {key}=(\d+)")) for key in ("alive", "down"))
        require(alive + down == present, f"{planet} 存活和倒地数量与登记数不符 {row}")
    # 倒地的野兽仍占登记槽位，复活另由 WildPopulation 验证。
    require(target > 0 and missing == 0 and all(int(n) > 0 for n in counts.values()),
            f"{planet} 布群未完成或有物种缺失 {rows[-1]}")


def collect(folder, names, case, serial):
    planet, size, template, _ = CASES[case]
    logs = {name: read_log(folder / f"{name}.log") for name in names}
    report = {name: metrics(text) for name, text in logs.items()}
    server = report["Server"]
    check_landings(logs, CASES[case][3])
    check_population(logs["Server"], planet)
    description = one(logs["Server"], r"LogTemp: Display: GalaxyHaven planet (id=.*)")
    require(description.startswith(f"id={planet} ") and f" diameter={size} template={template} " in description,
            f"启动参数不符 {description}")
    surface = one(logs["Client1"], r"LogTemp: Display: GalaxyHaven home ready: .*? crc=(\w+)")
    result = r" OK tree=(\d+) wood=(\d+) rev=2 samples=([1-9]\d*) crc=(\w+)"
    tree, wood, samples, digest = one(logs["Server"], "LogTemp: Display: ServerResourceRace" + result)
    gains, wins = 0, [0, 0]
    for name, text in logs.items():
        require(one(text, r"LogTemp: Display: GalaxyHaven planet (id=.*)") == description, name + " 初始数据不一致")
        checksums = re.findall(r"LogTemp: Display: GalaxyHaven home ready: .*? crc=(\w+)", text)
        require(checksums and set(checksums) == {surface}, name + " 几何校验失败")
        if name.startswith("Client"):
            require(f'gh.GrassDensity = "{int(name == "Client2")}"' in text, name + " 林下装饰密度未生效")
            target, gain, count, crc = one(text, "LogTemp: Display: NetworkResourceRace" + result)
            require((target, count, crc) == (tree, samples, digest), name + " 地形修订不一致")
            gains += int(gain)
            for i in range(2):
                wins[i] += int(one(text, rf"LogTemp: Display: NetworkResourceRace result round={i} won=([01])"))
        elif name != "Server":
            restored = one(text, r"LogTemp: Display: NetworkResourceRestore OK tree=(\d+) rev=2 samples=(\d+) crc=(\w+)")
            require(restored == (tree, samples, digest), name + " 恢复结果不一致")
    require(gains == int(wood) > 0 and wins == [1, 1], "两轮竞争必须各成功一次，且木材总量守恒")
    require([r["op"] for r in server["update"]] == ["chop", "brush"], "专服提交次数不符")
    require([row["rev"] for row in server["join"]] == ([0, 0, 2] if "Reopen" in names else [0, 0]),
            "入场修订或人数不符")
    if "Reopen" in names:
        require([(s["reopen"], s["rev"]) for s in server["scene"]] == [(0, 0), (1, 2)], "未完成空服重开")
        require(server["scene"][0]["living"] - server["scene"][1]["living"] ==
                sum(r["trees_removed"] for r in server["update"]), "重开后的存活树数不符")
    forest = server["forest"][0]
    zones = ("bed", "bank", "wet", "sparse", "bare")
    require(sum(forest[k] for k in zones) == forest["samples"] and
            abs(sum(forest[k + "_m2"] for k in zones) - math.pi * size ** 2) < .05 and
            sum(forest[k + "_trees"] for k in zones[1:]) == forest["trees"] == server["scene"][0]["living"],
            "生态分区面积或树数不符")
    require(all(0 <= s["trunks"] <= s["living"] for s in server["scene"]), "驻留树干超过全星存活树数")
    if template in ("Forest", "CopperHill"):
        routes = {row["kind"]: row for row in server["route"]}
        require(set(routes) == {"wood", "copper"} and
                all(r["length_m"] > 0 and r[k] > 0 for k, r in routes.items()), "森林模板路线没有有效收益")
        grove = routes["wood"]
        require(grove["length_m"] <= .4 * size and grove["trees"] >= 2 and
                0 < grove["reachable"] <= grove["trees"] and grove["wood"] == grove["reachable"] * int(wood),
                "木材路线超长或终点可采量不符")
    report.update(planet=description, surface=surface, edited=digest, tree=int(tree), wood=gains,
                  galaxy_seed=CASES[case][3], server_serial=serial)
    (folder / "metrics.json").write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    print(case, description, "scene_ms", [report[n]["scene"][0]["scene_ms"] for n in names],
          "join_bytes", [r["out_bytes"] for r in server["join"]], flush=True)


def collect_hub(folder, clients, seed, size, hill):
    logs = {name: read_log(folder / f"{name}.log") for name in ("Server", *clients)}
    descriptions = {}
    for name, text in logs.items():
        rows = re.findall(r"GalaxyHaven planet (id=C [^\r\n]+)", text)
        require(rows and len(set(rows)) == 1 and f" diameter={size} template=Hub " in rows[0],
                f"{name} 主星尺寸或重建摘要不符")
        descriptions[name] = rows[0]
    require(len(set(descriptions.values())) == 1, "主星种子、候选、环境、地标或材料摘要不一致")
    server = logs["Server"]
    require(not re.search(r"WildPopulation .* planet=C ", server), "主星出现野外种群")
    data = {name: metrics(text) for name, text in logs.items()}
    if hill:
        require(re.search(rf"GalaxyHaven planet id=B1 .*? diameter={hill} template=CopperHill ", server),
                "首航铜丘尺寸不匹配")
        arrivals = [r for r in data["Server"].get("join", []) if r["id"] == "C"]
        require(len(arrivals) == 6 and all(r["join_ms"] > 0 for r in arrivals), "未完成双端六次主星入场")
        copper = one(server, r"FirstFlight returned wood=8 coins=4 copper=([1-9]\d*) partner_wood=1 partner_coins=102\b")
        data["returned"] = {"wood": 8, "coins": 4, "copper": int(copper), "partner_wood": 1, "partner_coins": 102}
    else:
        samples = data["Server"].get("plaza", [])
        require([r["phase"] for r in samples] == ["plaza", "away", "plaza", "away", "plaza", "plaza"],
                "未完成两次远端订阅、回收和主星重开")
        base = samples[0]["chunks"]
        require(base > 0 and all((r["chunks"] > base if r["phase"] == "away" else r["chunks"] == base)
                                 and r["process_mib"] > 0 for r in samples), "主星区块未回落或缺少内存记录")
    data.update(galaxy_seed=seed, planet=descriptions["Server"])
    (folder / "metrics.json").write_text(json.dumps(data, indent=2, ensure_ascii=False), encoding="utf-8")


def run(editor, case, port, *, restore=False, serial=False):
    planet, size, template, seed = CASES[case]
    if planet == "C":
        from verify_journey import run_session
        require(run_session(editor, "Plaza", port, 0, 0, 60, False, quick=True,
                            flight=(seed, size, None)), f"{case} 广场重开及远端窗口未通过")
        require(run_session(editor, "PlanetTravel", port, 0, 0, 60, False, quick=True,
                            flight=(seed, size, size // 2)), f"{case} 首航未通过")
        return
    folder = Path(tempfile.mkdtemp(prefix=f"Planet-{case}-", dir=workspace.log_directory()))
    print(folder, flush=True)
    processes = {}
    players = workspace.player_tickets()

    def start(name, *flags):
        path = folder / f"{name}.log"
        command = [editor, workspace.PROJECT, *flags, "-unattended", "-nosplash", "-nosound",
                   "-NoLiveCoding", "-NoPause", "-Multiprocess", f"-abslog={path}",
                   "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        if planet == "H1":
            command.append("-GHTestHome")
        env = workspace.player_env("Client1" if name == "Reopen" else name, players)
        processes[name] = subprocess.Popen(command, cwd=ROOT, env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        return path

    def client(name, test):
        density = int(name != "Client1")
        rhi = "-d3d11" if sys.platform == "win32" else "-vulkan"
        log = start(name, address, "-game", rhi, "-windowed", "-RenderOffscreen", "-ResX=900", "-ResY=600",
                    f"-GameUserSettingsIni={folder / name}.ini",
                    f"-ExecCmds=t.MaxFPS 60,gh.GrassDensity {density},Automation Now;RunTests ^{test}$",
                    *([] if name == "Reopen" else ["-TestExit=Automation Test Queue Empty"]))
        return log, test

    try:
        test = "GalaxyHaven.Server.ResourceRace"
        options = [f"-GHPlanetTemplate={template}"] if template == "Arid" else []
        if restore:
            options.append("-GHResourceRestore")
        if not serial:
            options.append("-useperfthreads")
        log = start("Server", f"/Engine/Maps/Entry?GalaxySeed={seed}", "-server", "-nullrhi",
                    "-MULTIHOME=127.0.0.1", f"-port={port}", "-GHWildPeace", *options,
                    f"-GHPlanet={planet}", f"-GHPlanetDiameter={size}", f"-ExecCmds=Automation Now;RunTests ^{test}$")
        server = processes["Server"]
        address = workspace.wait_for_server(server, log)
        tests = [client(n, "GalaxyHaven.Network.ResourceRace") for n in ("Client1", "Client2")]
        # 布群有独立的换巢重试周期，不能用竞采完成时碰巧收到的最后一行判定。
        deadline = time.monotonic() + PLANET_TIMEOUT
        while not re.search(r"WildPopulation [^\r\n]+ missing=0 ", read_log(log)):
            require(server.poll() is None and time.monotonic() < deadline and
                    any(processes[n].poll() is None for n in ("Client1", "Client2")),
                    f"{planet} 初始布群未能完成")
            time.sleep(.25)
        check_population(read_log(log), planet)
        # 重开模式下专服要等新玩家站稳才结束测试，先让竞采双端自动退出。
        if not restore:
            tests.append((log, test))
        require(wait_for_tests(tests, [server], timeout=PLANET_TIMEOUT), "双端竞采未通过")
        if restore:
            deadline = time.monotonic() + 90
            while "GalaxyHaven home close terrain=2" not in read_log(log):
                require(time.monotonic() < deadline and server.poll() is None, "未等到空服卸载")
                time.sleep(.25)
            require(wait_for_tests([(log, test), client("Reopen", "GalaxyHaven.Network.ResourceRestore")],
                                   [server], timeout=PLANET_TIMEOUT), "空服重开后未追平")
        collect(folder, processes, case, serial)
    finally:
        for process in reversed(processes.values()):
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cases", nargs="*", help="可选 " + "、".join(CASES) + "，默认全部")
    parser.add_argument("--port", type=int, default=18176)
    parser.add_argument("--restore", action="store_true", help="双端离服后重连检查树号、地形与碰撞")
    parser.add_argument("--serial", action="store_true", help="用引擎专服默认串行策略作性能对照")
    args = parser.parse_args()
    config = json.loads((ROOT / "dependencies.yaml").read_text(encoding="utf-8"))["unreal"]
    host = workspace.host_platform()
    editor = workspace.engine(workspace.resolve(config, "UE_ROOT"), config) / "Binaries" / host.name / host.editor
    workspace.ensure_world_data(editor, any(case in ("home", "arid") for case in args.cases or CASES))
    for case in args.cases or CASES:
        if case not in CASES:
            parser.error("未知场景 " + case)
        run(editor, case, args.port, restore=args.restore, serial=args.serial)
