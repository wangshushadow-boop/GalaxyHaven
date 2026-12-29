"""按真实专服、双端状态和个人仓库收据核对方材建造。"""
import re

from journey_logs import read_log

SINGLE_BUILDER = {"PlacementInput", "ContinuousPlacement", "BatchPlacement", "BlueprintLibrary"}
GROUPS = {"StockGroup": 144, "StockGroup128": 128, "StockGroup129": 129}
BUILDING = {"PlacementInput": 1, "ContinuousPlacement": 2, "BatchPlacement": 1,
            "UnifiedGUI": 1, "UnifiedRace": 2, "StockHouse": 2, "StockHouseFull": 3, "StockHouseCraft": 1,
            **dict.fromkeys(GROUPS, 2), "StockEdit": 3, "StockFall": 4}
BUILDING_SERVER = (
    "Planet.ChunkDemand", "Server.ProductionPose", "Server.HomeScene", "Server.Stock",
    *("Building.Stock"+name for name in ("Geometry", "Support", "Fit", "Ground", "Structure", "Fall", "Perf", "Damage", "Replica")),
    *("GameTools."+name for name in (
        "Construction", "AssemblyGroups", "AssemblyEdit", "AssemblyRefit", "AssemblyBounds",
        "BlueprintRules", "BlockMaterial", "BuildingPages", "BuildingReplica", "Blast", "Impact", "Winch", "GridSupport", "WallSupport")))


def verify_race(session):
    server = read_log(session / "Server.log")
    peers = [read_log(session / f"Client{i}.log") for i in (1, 2)]
    roles = {}
    for text in peers:
        result = re.findall(r"NetworkUnifiedRace OK player=(\d+) first=([01]) won=([01]) revision=2 parts=2 "
                            r"cubes=([01]) replay=1 tamper=1 stale=1 recovered=([01]) inventory_stale=1 hit_stale=1 range=1\b", text)
        if len(result) != 1:
            return False
        player, builder, won, cubes, recovered = map(int, result[0])
        old = re.findall(rf"NetworkUnifiedRace expired player={player} op=[1-9]\d* retained=63 evicted=64 revision=2\b", text)
        if len(old) != won or cubes != won or recovered != 1-builder:
            return False
        if won:
            roles["winner"] = roles.get("winner", 0)+1
        roles[player] = builder
    if sum(text.count("NetworkUnifiedRace rejected category=1 layout=1 rev=0 unchanged=1") for text in peers) != 1:
        return False
    retired = re.findall(r"building decision player=(\S+) op=(\d+) target=0 kind=(\d+) expected=0 "
                         r"terrain=\d+ result=10 id=0 rev=0 replay=0\b", server)
    if len({p for p, *_ in retired}) != 1 or [(op, kind) for _, op, kind in retired] != [("1", "0"), ("2", "1")]:
        return False
    decisions = re.findall(r"building decision player=(\S+) op=(\d+) target=1 .* expected=1 terrain=\d+ "
                           r"result=(\d+) id=(\d+) rev=2 replay=([01])\b", server)
    first = [(p, op, status, part) for p, op, status, part, replay in decisions if replay == "0"]
    if (roles.pop("winner", 0) != 1 or len({p for p, *_ in first}) != 2 or
            sorted((status, part) for _, _, status, part in first) != [("0", "2"), ("9", "0"), ("9", "0"), ("9", "0")] or
            server.count("building committed id=2 ") != 1):
        return False
    denials = re.findall(r"building decision player=(\S+) op=(\d+) target=(\d+) kind=1 expected=2 terrain=\d+ "
                         r"result=(\d+) id=0 rev=2 replay=0\b", server)
    if len(denials) != 6:
        return False
    for p in {p for p, *_ in first}:
        original = next(row for row in first if row[0] == p)
        # 竞建后新号重提旧版占用一号。重放和查询不占号，随后依次拒绝库存、命中点和界外地面。
        op = int(original[1])
        if [(int(n)-op, int(target), int(result)) for player, n, target, result in denials if player == p] != [
                (2, 2, 9), (3, 2, 9), (4, 0, 2)]:
            return False
        if decisions.count((*original, "1")) != 1 or decisions.count((*original[:2], "10", "0", "1")) != 1:
            return False
    return sorted(roles.values()) == [0, 1]


def check_structures(logs, revision, *, first=None):
    """核对已安装的每一版构件和姿态。晚加入者从当前快照开始，不要求补齐历史。"""
    scenes, tuning, expected = set(), set(), {}
    for actor, text in logs.items():
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", text)
        settings = re.search(r"GalaxyHaven placement tuning (.+)", text)
        if not scene or not settings:
            print(actor, "缺少场景或选位参数")
            return {}
        scenes.add(scene[1])
        tuning.add(settings[1].strip())
        rows = re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+) pose=(\w+)(?: voxel=(\w+))?", text)
        trace = [(int(r), int(n), crc, pose, voxel) for r,n,crc,pose,voxel in rows if int(r)]
        if not trace or trace[-1][0] != revision or any(a[0] > b[0] for a,b in zip(trace, trace[1:])):
            print(actor, "版本序列不符", trace)
            return {}
        for row in trace:
            if expected.setdefault(row[0], row) != row:
                print(actor, "几何或记录校验值不符", row, expected[row[0]])
                return {}
        start = first[actor] if first else 1 if actor == "Server" else None
        if start and {r for r, *_ in trace} != set(range(start, revision + 1)):
            print(actor, "施工记录不完整", trace)
            return {}
    if len(scenes)!=1 or len(tuning)!=1:
        print("场景或选位参数不同", scenes, tuning)
        return {}
    return {r: row[1] for r, row in expected.items()}


def verify_building(session, case):
    actors = ["Server", "Client1"]
    if case not in SINGLE_BUILDER:
        actors.append("Client2")
    logs = [read_log(session / f"{actor}.log") for actor in actors]
    revision = BUILDING[case]
    first = dict.fromkeys(actors, 1) if case == "StockHouseFull" else None
    counts = check_structures(dict(zip(actors, logs)), revision, first=first)
    if not counts:
        return False
    if case == "StockHouseFull" and counts != {1: 265, 2: 265, 3: 266}:
        print("整屋拆补前后记录应含一条已拆记录和一条新件", counts)
        return False
    parts = counts[revision]
    if case in SINGLE_BUILDER:
        return f"NetworkStockUI OK case={case} rev={revision}" in logs[1]
    if case == "UnifiedRace":
        return parts == 2 and verify_race(session)
    if case == "StockFall" and not re.search(r"debris split group=5 .*members=2 groups=2",logs[0]):
        return False
    if case in ("StockHouse", "StockHouseCraft") and any(marker in logs[0] for marker in (
            "full bag player=", "-GHAllItems", "-GHFullBag", "-GHPlatformStock")):
        return False
    if case == "StockHouseCraft":
        supplies = re.findall(r"StockHouseCraft harvested=[1-9]\d* crafted=(\d+) woodLeft=\d+\b", "\n".join(logs[1:]))
        if supplies != [str(parts)]:
            print("现场加工数量与房屋成员数不符", supplies, parts)
            return False
    if case in ("UnifiedGUI", "StockHouseFull", "StockHouseCraft"):
        for suffix in (("stock","ready","placed") if case == "UnifiedGUI" else ("house", "upstairs")):
            path = session / f"{case}-{suffix}.png"
            if not path.is_file() or path.stat().st_size < 1024:
                print("缺少实机画面",path)
                return False
    roles = {}
    for data in logs[1:]:
        if case in GROUPS:
            pattern = rf"player=(\d+) builder=([01]) revision=2 parts={GROUPS[case]} nested=2 cubes=(\d+)"
        elif case == "StockEdit":
            pattern = r"player=(\d+) builder=([01]) rev=3 rod=([01]) wood=(\d+)"
        elif case == "StockFall":
            pattern = r"player=(\d+) builder=([01]) revision=4 parts=6 weak=2 strong=2 groups=3 broken=1"
        else:
            count = "" if case=="UnifiedGUI" else f"parts={parts} "
            pattern = rf"player=(\d+) rev={revision} {count}paid=(\d+)"
            if case in ("StockHouseFull", "StockHouseCraft"):
                pattern += f" floor=20 door=1 stair=1 walk=1 return=1 window=14 replaced={int(case == 'StockHouseFull')}"
            elif case == "StockHouse":
                pattern += " crafted=5"
        found = re.findall(rf"Network{case} OK {pattern}\b",data)
        if len(found)!=1:
            print("缺少唯一建造结果", case,found)
            return False
        player, role, *values = map(int,found[0])
        if case in GROUPS:
            if parts != GROUPS[case] or values != [parts*role]:
                return False
        elif case=="StockEdit":
            if parts!=1 or values!=[role,10*role]:
                return False
        elif case=="StockFall":
            if parts!=6:
                return False
        elif case == "StockHouse":
            if not 2 <= role <= 5:
                return False
        elif case in ("StockHouseFull", "StockHouseCraft"):
            if player not in (1, 2) or role != (265 if player == 1 else int(case == "StockHouseFull")):
                return False
            steps = re.findall(rf"LogTemp: Display: House walk player={player} waypoint=(\d+) ", data)
            # 出生点在房屋后侧时，另走两个绕行点，再走完整的十个进出点。
            if len(steps) not in (10, 12) or list(map(int, steps)) != list(range(len(steps))):
                print(case, player, "实际进门、上楼和返回日志不完整", steps)
                return False
            role = int(player == 1)
        else:
            if role not in (0,parts) or not parts:
                return False
            role = int(role>0)
        roles[player]=role
    if case == "StockHouse":
        return len(roles) == 2 and sum(roles.values()) == parts
    return sorted(roles.values())==[0,1]
