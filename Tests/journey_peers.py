"""检查双端分工、角色状态、资产变更和地表一致性。"""
import math
import os
import re

from journey_building import BUILDING, verify_building
from journey_catalog import VERSION_ERRORS, published_version, verify_version
from journey_logs import read_log, report_hit_samples, report_hit_traffic, report_page_bytes, verify_debug
from journey_plan import EFFECT_CASES

ROLES = {
    "AntiGravity": (r"NetworkAntiGravity OK pilot=(\d)\b", ["0", "1"]),
    "AllItems": (r"NetworkAllItems OK base=[1-9]\d* bonus=[1-9]\d* removed=(1) version=", ["1", "1"]),
    "CraftAndWear": (r"NetworkCraftAndWear OK first=(\d)\b", ["0", "1"]),
    "FacilityVariant": (r"NetworkFacilityVariant OK first=(\d) facility=8091 recipe=2097 brick=(\d+)\b", [("0", "0"), ("1", "2")]),
    "QuestVariant": (r"NetworkQuestVariant OK first=(\d) hits=2 quest=5091 monster=6091 table=7091 brick=2 balance=137\b", ["0", "1"]),
    "GatherQuest": (r"NetworkGatherQuest OK first=(\d) quest=5291 progress=(\d+) metal=(\d+) stored=0 balance=(\d+)\b",
                    [("0", "0", "0", "0"), ("1", "5", "6", "75")]),
    "GatherOff": (r"NetworkGatherOff OK first=(\d) quest=0 progress=0 metal=0 stored=(\d+) balance=(\d+) camp=[67]\b",
                  [("0", "0", "0"), ("1", "1", "20")]),
    "SkillVariant": (r"NetworkSkillVariant OK driver=(\d) balance=(\d+) skill=3091", [("0", "0"), ("1", "8")]),
    "ItemVariant": (r"NetworkItemVariant OK driver=(\d) entry=128 window=110-230 healed=4\+6\b", ["0", "1"]),
    "RiposteKill": (r"NetworkRiposteKill OK driver=(\d) health=52 applied=12 healed=4\+2 loot=(\d)", [("0", "0"), ("1", "1")]),
    "JourneyIsolation": (r"NetworkJourneyIsolation OK driver=(\d) hp=60 order=(\d)", [("0", "0"), ("1", "1")]),
    "Catalog": (r"NetworkCatalog OK driver=(\d) balance=(\d+) planks=(\d+)", [("0", "0", "0"), ("1", "13", "3")]),
    "CatalogReject": (r"NetworkCatalogReject OK driver=(\d) rejected=12", ["0", "1"]),
    # 两个桥墩在修复前各受一发，修复后木墩两发、石墩五发才会断开。
    "WorkPose": (r"WorkPose (local|remote) OK", ["local", "remote"]),
    "PlayerSettings": (r"NetworkPlayerSettings OK fov=(\d+)", ["106", "83"]),
    "Hotbar": (r"NetworkHotbar OK slot8=(Rod1|Rod4)", ["Rod1", "Rod4"]),
    "WeaponArt": (r"NetworkWeaponArt OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "5")]),
    "PoseMix": (r"NetworkPoseMix OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
    "PoseFallback": (r"NetworkPoseFallback (OK)", ["OK", "OK"]),
    "WildCombat": (r"NetworkWildCombat OK attacker=(\d) hits=(\d+) hp=\d+ generation=2",
                   [("0", "0"), ("1", "4")]),
    "Actions": (r"NetworkActions OK first=(\d) won=\d hits=(\d+)", [("0", "0"), ("1", "4")]),
    "HitFeedback": (r"NetworkHitFeedback OK first=(\d) own=2 remote=2 miss=2 hp=40", ["0", "1"]),
    "HitRace": (r"NetworkHitRace OK first=(\d)", ["0", "1"]),
    "HitControl": (r"NetworkHitControl OK attacker=(\d) hits=2 interrupted=1", ["0", "1"]),
    "AirCombo": (r"NetworkAirCombo OK sword=(\d) unarmed=123 light=1234 heavy=1234 clips=ff", ["0", "1"]),
    "MeleeInput": (r"NetworkMeleeInput OK driver=(\d) combo=123 hp=0", ["0", "1"]),
    "MeleeCancel": (r"NetworkMeleeCancel OK driver=(\d) shots=0", ["0", "1"]),
    "Firearms": (r"NetworkFirearms OK driver=(\d) guns=3 hp=48", ["0", "1"]),
    "ArcheryInput": (r"NetworkArcheryInput OK driver=(\d) shots=1 hp=80", ["0", "1"]),
    "ArcheryParty": (r"NetworkArcheryParty OK first=(\d) shots=3 loot=1", ["0", "1"]),
    "WildArchery": (r"NetworkWildArchery OK driver=(\d) shots=2 hp=0", ["0", "1"]),
    "PoisonArchery": (r"NetworkPoisonArchery OK driver=(\d) shots=1 ticks=2 hp=0 loot=(\d)", [("0", "0"), ("1", "1")]),
    "FireArchery": (r"NetworkFireArchery OK player=\d+ builder=(\d) revision=4 shots=1 spent=(\d) ticks=3 group=2 members=2\b",
                    [("0", "0"), ("1", "1")]),
    "PackHunt": (r"NetworkPackHunt OK victim=(\d) target=\d+ warned=2\b", ["0", "1"]),
    "FieldHunt": (r"NetworkFieldHunt OK first=(\d) quest=5191 ready=2 loot=1 table=7101 down=2 generation=\d+ retry=1\b", ["0", "1"]),
    "WorkOrder": (r"NetworkWorkOrder OK first=(\d) owner=\d+ order=(\d+) wood=(\d+) plank=(\d+) cycle=1\b",
                  [("0", "0", "0", "0"), ("1", "1", "2", "1")]),
    "WorkTravel": (r"NetworkWorkTravel OK owner=(\d+) order=1 wood=2\b", None),
    "ArcheryQuiver": (r"NetworkArcheryQuiver OK driver=(\d) shots=1", ["0", "1"]),
    "Archery": (r"NetworkArchery OK driver=(\d) shots=2 hp=40", ["0", "1"]),
    "ArcheryInterrupt": (r"NetworkArcheryInterrupt OK driver=(\d) shots=0", ["0", "1"]),
    "Mount": (r"NetworkMount OK driver=(\d)", ["0", "1"]),
    "BeastAI": (r"NetworkBeastAI OK first=(\d) hits=(\d+)", [("0", "0"), ("1", "6")]),
    "Guard": (r"NetworkGuard OK first=(\d) serial=\d+ applied=5 hp=95", ["0", "1"]),
    "MultiHit": (r"NetworkMultiHit OK first=(\d) serial=\d+ applied=40 hp=80", ["0", "1"]),
    "Traversal": (r"NetworkTraversal (local|remote) OK", ["local", "remote"]),
    "Climb": (r"NetworkClimb (local|remote) OK", ["local", "remote"]),
}


WILD_ID = r"id=(\d+) monster=(\d+) generation=(\d+)"
WILD_XYZ = r"(-?\d+\.\d+,-?\d+\.\d+,-?\d+\.\d+)"


def wildlife_report(data):
    """核对整球预留巢位与本批已激活数量。晚加入不能重抽名额。"""
    targets = re.findall(r"GalaxyHaven wildlife target=(\d+)", data)
    reports = re.findall(r"\bWildPopulation [^\r\n]+", data)
    if len(targets) != 1 or not 20 <= int(targets[0]) <= 30 or not reports:
        print("种群名额或分配记录异常", targets)
        return None
    count = int(targets[0])
    # 补位时每轮只统计新建的外围名额，存活总量则是全场快照。
    quota = min(5, math.ceil(.15 * count))
    priority = near = present = 0
    reach = 0.
    for line in reports:
        batch = dict(re.findall(r"\b(\w+)=(\S+)", line))
        try:
            placed, total = map(int, batch["priority"].split("/"))
            selected = int(batch["selected"])
            present += selected
            priority += placed
            trail = int(batch["trail"])
            near += trail
            if trail:
                reach = float(batch["detectionCm"]) / 100
            if (total != quota or not 0 <= trail <= placed or near > 1 or
                    not trail <= int(batch["trailChecks"]) <= 4 or
                    not 0 <= placed <= selected <= int(batch["eligible"]) <= int(batch["candidates"]) or
                    not 0 <= int(batch["active"]) <= present or
                    int(batch["target"]) != count or present + int(batch["missing"]) != count or
                    int(batch["present"]) != present or int(batch["alive"]) != present or int(batch["down"])):
                print("野怪分配统计异常", line)
                return None
        except (KeyError, ValueError):
            print("野怪分配摘要无效", line)
            return None
    if present != count or not re.fullmatch(WILD_XYZ, batch.get("plateau", "")):
        print("普通地形未满员或缺少台地坐标", reports[-1])
        return None
    print(reports[-1], flush=True)
    return count, quota, priority, near, reach, batch["plateau"]


def wildlife_spawns(data, diameter):
    """用天然巢位复核外围和巢距，再独立核对现场初生实体。"""
    report = wildlife_report(data)
    if not report:
        return None
    count, quota, priority, near, reach, center = report
    rows = re.findall(r"Wildlife site id=(\d+) monster=(\d+) site=(\d+) home=" + WILD_XYZ +
                      r" approachM=(-?\d+\.\d+) sight=([01])", data)
    sites = {int(number): (int(monster), int(site)) for number, monster, site, *_ in rows}
    species = [sites[number][0] for number in sorted(sites)]
    if (len(rows) != count or sorted(sites) != list(range(1, count + 1)) or
            len({site for _, site in sites.values()}) != count or set(species) != {6101, 6102} or
            any(a == b for a, b in zip(species, species[1:]))):
        print("天然巢位编号或物种轮换异常", sites)
        return None

    def radial(xyz):
        # 世界坐标减 Entry 地图星心，长度仍为厘米。
        x, y, z = map(float, xyz.split(","))
        point = x, y, z - 100000
        radius = math.hypot(*point)
        return tuple(v / radius for v in point) if radius else None

    def arc(a, b):
        # 短弧米数 = 基准球直径 × 半圆心角。
        return diameter * math.asin(min(1., math.dist(a, b) / 2))

    plateau = radial(center)
    homes = []
    minimum = maximum = 0
    for number, _, _, xyz, approach, sight in rows:
        direction = radial(xyz)
        if not direction or not plateau:
            return None
        if int(sight) != (near if number == "1" else 0):
            print("主路视线记录与首槽统计不符", number, sight, near)
            return None
        # 坐标按毫米取整，给距离留 2 mm 误差。外围和靠路是软目标，只核实实际达成数。
        if int(number) <= quota:
            distance = arc(direction, plateau)
            inside = 30.002 <= distance <= 44.998
            possible = 29.998 <= distance <= 45.002
            minimum += inside
            maximum += possible
            # 距主路近也可能被遮挡。仅对成功通过视线判定的落点核实弧长上限。
            if int(sight) and not (possible and 0 <= float(approach) <= reach + .001):
                print("首槽主路优先超出外围或发现距离", distance, approach, reach)
                return None
        for unit in homes:
            spacing = arc(direction, unit)
            if spacing < 14.998:
                print("天然巢心短弧不足", number, f"{spacing:.3f} m")
                return None
        homes.append(direction)
    if not minimum <= priority <= maximum:
        print("外围统计与落地记录不符", minimum, maximum, priority)
        return None
    # 该用例两人停留在同一落地区。远处只有巢位，现场生命只发布一次。
    events = re.findall(r"Wildlife (?:birth " + WILD_ID + r" site=(\d+)|pose id=(\d+)) xyz=" + WILD_XYZ, data)
    active, positions = {}, {}
    for number, monster, generation, site, moved, xyz in events:
        point = tuple(map(float, xyz.split(",")))
        if moved:
            positions[int(moved)] = point
            continue
        key = int(number)
        if key in active or sites.get(key) != (int(monster), int(site)) or int(generation) != 1:
            print("活动实体重复或不符合预留槽位", number, monster, site, generation)
            return None
        # 后激活的个体要避开其他兽当前的位置，而非它们最早的出生点。
        if any(math.dist(point, other) < 799.8 for other in positions.values()):
            print("野怪初生间距不足", number, xyz)
            return None
        active[key] = int(monster)
        positions[key] = point
    if not 0 < len(active) < count or re.search(r"Wildlife wake |Wild sleep ", data):
        print("落地区活动数量异常或出现重复唤醒", len(active), count)
        return None
    return sorted((key, monster, 1) for key, monster in active.items())


def verify_wildlife(session):
    """按编号依次匹配权威轨迹。客户端可以跳过服务端采样，但是不能自行生成位置。"""
    routes = {}
    surfaces = set()
    for actor in ("Server", "Client1", "Client2"):
        data = read_log(session / f"{actor}.log")
        planet = re.search(r"GalaxyHaven planet (id=\S+ version=\d+ seed=\d+ diameter=(\d+) template=[^\r\n]+)", data)
        surface = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not planet or not surface:
            return False
        surfaces.add((planet[1], surface[1]))
        if actor == "Server":
            population = wildlife_spawns(data, int(planet[2]))
            if not population:
                return False
            count = len(population)
        else:
            observed = sorted(tuple(map(int, row)) for row in re.findall(r"Wildlife observed " + WILD_ID, data))
            if (observed != population or data.count("NetworkWildlife ready count=") != 1 or
                    f"NetworkWildlife OK count={count}" not in data):
                print(actor, "种群与专服落地记录不一致", observed, population)
                return False
        tracks = {}
        for number, xyz in re.findall(r"Wildlife pose id=(\d+) xyz=" + WILD_XYZ, data):
            tracks.setdefault(int(number), []).append(tuple(map(float, xyz.split(","))))
        if set(tracks) != {number for number, _, _ in population}:
            print(actor, "野怪编号不完整", tracks.keys())
            return False
        if actor == "Server":
            routes = tracks
            # 本用例不改地形，不能靠重新选点或瞬移通过行走检查。坐标按毫米记录。
            for number, points in routes.items():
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


def verify_combat_input(session, case):
    if case in ("MeleeInput", "MeleeCancel"):
        authority = read_log(session / "Server.log")
        released = re.findall(r"Melee server id=(\d+) ms=(\d+) stage=(\d+)", authority)
        if case == "MeleeCancel":
            cancelled = re.findall(r"Melee cancel id=\d+ ms=(\d+)", authority)
            if released or not any(int(ms) >= 3500 for ms in cancelled):
                print("取消场景出招或未保持满蓄至主动取消", released, cancelled)
                return False
        else:
            predicted = []
            for peer in ("Client1", "Client2"):
                data = read_log(session / (peer + ".log"))
                predicted.extend(re.findall(r"Melee client id=(\d+) ms=(\d+) stage=(\d+)", data))
            print("近战编号、按住毫秒、档位", predicted, released)
            if ([n for n, _, _ in predicted] != [n for n, _, _ in released] or
                    [tier for _, _, tier in released] != ["0", "0", "0", "3"]):
                return False
    if case in ("PoseMix", "WeaponArt"):
        ids = []
        for peer in ("Client1", "Client2"):
            data = read_log(session / (peer + ".log"))
            ids.append(re.findall(r"PoseMix combo=(\d) origin=(\d+) seq=\d+ clip=\w+", data))
        expected = ["1", "2", "3", "4"] if case == "WeaponArt" else ["1", "2", "3"]
        if ids[0] != ids[1] or [n for n, _ in ids[0]] != expected:
            print("预测和观察端的出招来源不一致", ids)
            return False
    return True


def pack_hunt_target(data):
    """两只狼分工不同。跨 Actor 复制允许延迟，重叠预警以专服令牌顺序判定。"""
    orders = re.search(r"ServerPackHunt OK pin=(\d+) flank=(\d+) blocked=(\d+) reopened=(\d+)", data)
    if not orders or {orders[1], orders[2]} != {"1", "2"} or int(orders[3]) >= int(orders[4]):
        return None
    held, target, warned, serials = None, None, set(), set()
    for op, member, player, serial in re.findall(
            r"PackHunt (warn|release) member=(\d+)(?: target=(\d+))? serial=(\d+)", data):
        if op == "release":
            if held != (member, serial):
                return None
            held = None
        else:
            if held or serial in serials or (target and target != player):
                return None
            target, held = player, (member, serial)
            warned.add(member)
            serials.add(serial)
    return target if warned == {orders[1], orders[2]} else None


def field_hunt_generation(data):
    """两只同代狼使用不同世界序号。逐个事件核对两人进度和唯一掉落。"""
    rows = re.findall(r"Quest defeat player=(\d+) encounter=(\d+) monster=6101 table=(\d+) version=\d+ "
                      r"quest=5191 progress=(\d+) pending=(\d+) serial=(\d+) drop=(\d) credit=1\b", data)
    if len(rows) != 4 or len({row[1] for row in rows}) != 1:
        return None
    players, killers = set(), set()
    for number in (1, 2):
        event = rows[2 * (number - 1):2 * number]
        pair = {row[0] for row in event}
        if len(pair) != 2 or (players and pair != players):
            return None
        players = pair
        if sorted((row[2], row[6]) for row in event) != [("0", "0"), ("7101", "1")]:
            return None
        for player, _, _, progress, pending, serial, drop in event:
            if progress != str(number) or serial != progress or int(pending) != int(player in killers) + int(drop):
                return None
            if drop == "1":
                killers.add(player)
    return rows[0][1] if killers == players else None


def verify_peers(session, case):
    """确认两端承担不同角色，避免两端只走同一条分支也能通过。"""
    if case == "Mill":
        authority = read_log(session / "Server.log")
        denials = re.findall(r"Drill blocked reason=MillInUse id=(\d+) rev=(\d+)\b", authority)
        protected = []
        refits = []
        released = 0
        for peer in ("Client1", "Client2"):
            data = read_log(session / f"{peer}.log")
            released += len(re.findall(r"NetworkMill collected=1 released=[67] removed=1 wood_return=10 plank=1\b", data))
            protected.extend(re.findall(r"NetworkMill drill protected=1 floor=(\d+) rev=(\d+)\b", data))
            refits.extend(re.findall(r"NetworkMill refit protected=1 floor=(\d+) rev=(\d+) inventory=[1-9]\d*\b", data))
        if released != 1 or len(denials) != 1 or denials != protected or denials != refits:
            print("台面改造和钻切保护、领货后拆除返料结果不符", denials, protected, refits)
            return False
    if case == "PoseFallback":
        for index, peer in enumerate(("Client1", "Client2")):
            data = read_log(session / (peer + ".log"))
            if f"NetworkPoseFallback OK empty={index}" not in data:
                return False
    if case in ("MeleeInput", "MeleeCancel", "PoseMix", "WeaponArt") and not verify_combat_input(session, case):
        return False
    if case == "BlueprintLibrary":
        return "NetworkBlueprintLibrary OK" in read_log(session / "Client1.log")
    if case in BUILDING:
        return verify_building(session, case)
    if case == "Wildlife":
        return verify_wildlife(session)
    if case == "Terrain":
        edits = re.findall(r"LogTemp: Display: GalaxyHaven terrain committed player=(\S+) tool=(\d+)",
                           read_log(session / "Server.log"))
        players = {p for p, _ in edits}
        if len(players) != 2 or any([t for actor, t in edits if actor == p] != ["0", "0", "1"] for p in players):
            return False
        totals = []
        for actor in ("Client1", "Client2"):
            data = read_log(session / f"{actor}.log")
            shapes = re.search(r"region applied .* total=(\d+) rev=6 rocks=(\d+)", data)
            result = re.search(r"NetworkTerrain both players collision OK samples=([1-9]\d*) crc=(\w+) rocks=(\d+)", data)
            if not shapes or not result or shapes.groups() != (result[1], result[3]):
                return False
            if actor == "Client2" and os.environ.get("GH_TERRAIN_LATE_JOIN") == "1":
                first = re.search(r"region applied .* rev=(\d+) ", data)
                if not first or first[1] != "3":
                    return False
            totals.append(result.groups())
        return totals[0] == totals[1]
    if case == "HomeReopen":
        server = read_log(session / "Server.log")
        expected = re.search(r"ServerReopen final (rev=4 terrain=12 samples=[1-9]\d* surface=[0-9a-f]{8} "
                             r"rocks=[1-9]\d* damage=[1-9]\d* edits=[0-9a-f]{8})\b", server)
        if not expected:
            return False
        peers = []
        caught_up = False
        for actor in ("Client1", "Client2"):
            data = read_log(session / f"{actor}.log")
            revisions = re.findall(r"LogTemp: Display: GalaxyHaven region applied .* rev=(\d+) ", data)
            if revisions not in (["11", "12"], ["12"]):
                return False
            caught_up |= revisions == ["11", "12"]
            found = re.search(r"NetworkHomeReopen OK player=(\d+) peer=(\d+) " + re.escape(expected[1]) + r"\b", data)
            if not found:
                return False
            peers.append(found.groups())
        return caught_up and peers[0] == peers[1][::-1] and peers[0][0] != peers[0][1]
    if case not in ROLES:
        return True
    pattern, expected = ROLES[case]
    actual, scenes = [], []
    serial = None
    for actor in ("Server", "Client1", "Client2"):
        data = read_log(session / f"{actor}.log")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene:
            print(actor, "缺少地表校验值")
            return False
        scenes.append(scene[1])
        if case in ("AllItems", "CraftAndWear"):
            if actor == "Server":
                version = re.search(r"Item catalog version=([1-9]\d*)", data)
                if not version or (case == "CraftAndWear" and not verify_pack_orders(data)):
                    return False
                serial = version[1]
                capacities = None
            else:
                pattern_pack = (rf"Pack cycle first=\d small=(\d+) large=(\d+) version={serial} rollback=2\b"
                                if case == "CraftAndWear" else
                                rf"NetworkAllItems OK base=(\d+) bonus=(\d+) removed=1 version={serial}\b")
                pair = re.search(pattern_pack, data)
                if not pair or (capacities and capacities != pair.groups()):
                    return False
                capacities = pair.groups()
                if case == "CraftAndWear" and not 0 < int(pair[1]) < int(pair[2]):
                    return False
        if case in VERSION_ERRORS:
            if actor == "Server":
                serial = published_version(case, data)
                if not serial:
                    return False
            elif not verify_version(case, actor, data, serial):
                return False
        if actor == "Server" and case in ("GatherQuest", "GatherOff") and not verify_gather(data, case == "GatherQuest"):
            print(case, "专服采集、重放或结算归属异常")
            return False
        if case == "JourneyIsolation" and actor == "Server":
            ready = re.search(r"Journey ready owner=(\S+) order=1 revision=(\d+) ", data)
            if not ready:
                return False
            # 同一按压先正常松键，再重放。两次都应携带完工前的个人日志版本。
            events = re.findall(rf"Journey id=(\d+) action=\d+ owner={re.escape(ready[1])} result=0 replay=(\d) "
                                rf"revision={ready[2]} .* reqJournal={int(ready[2])-1} life=\d+ charge=([1-9]\d*) ",
                                data[ready.end():])
            if len(events) != 2 or events[0][1] != "0" or events[1] != (events[0][0], "1", events[0][2]):
                print("工单与松键交错顺序不符", events)
                return False
        if case == "WorkTravel" and actor == "Server" and not verify_work_travel(data):
            print("双工人行程、探路计数、耗时或完工次数异常")
            return False
        if case == "WorkOrder":
            if actor == "Server":
                completed = re.findall(r"ServerWorkBoard OK owner=(\d+) order=1 wood=2 plank=1 retry=1 replay=1 race=1\b", data)
                if len(completed) != 1 or len(re.findall(r"Journey ready owner=\S+ order=1 revision=\d+ definition=2001\b", data)) != 1:
                    print("锯木工单未按原生产时钟完成一次", completed)
                    return False
                serial = completed[0]
            elif not re.search(rf"NetworkWorkOrder OK first=\d owner={serial} ", data):
                print(actor, "工单物主与专服记录不符")
                return False
        if case in ("PackHunt", "FieldHunt"):
            if actor == "Server":
                serial = pack_hunt_target(data) if case == "PackHunt" else field_hunt_generation(data)
                if not serial:
                    print(case, "专服分工、预警顺序或击败结算异常")
                    return False
            else:
                key = "target" if case == "PackHunt" else "generation"
                if not re.search(rf"Network{case} OK .* {key}={serial}\b", data):
                    print(actor, case, "客户端与专服的预警对象或野兽代次不符")
                    return False
        if actor == "Server" and case in ("PoisonArchery", "FireArchery"):
            if re.findall(r"LogGHArchery: Verbose: shoot id=(\d+) power=(\d+)", data) != [("1", "40")]:
                print(case, "专服未确认唯一满蓄射击")
                return False
            if case == "FireArchery":
                late = read_log(session / "Client3.log")
                if (scene[1] not in late or not re.search(r"NetworkFireArchery late player=\d+ revision=4 group=2 members=2\b", late)
                        or not re.search(r"building page player=\S+ seq=1 base=-1 rev=4 offset=0 count=3 total=3\b", data)):
                    print(case, "晚加入端未取得脱落后的完整结构")
                    return False
        if actor == "Server" and case in ("PoisonArchery", "RiposteKill"):
            monster, table = (6101, 7101) if case == "PoisonArchery" else (6001, 7001)
            defeats = re.findall(r"Quest defeat player=\d+ encounter=\d+ monster=(\d+) table=(\d+) version=\d+ "
                                 r"quest=\d+ progress=\d+ pending=(\d+) serial=(\d+) drop=(\d) credit=(\d)", data)
            if defeats != [(str(monster), str(table), "1", "1", "1", "0")]:
                print(case, "击败或掉落次数错误", defeats)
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
            if not matches or (expected is None and len(matches) != 1):
                print(actor, "联机角色记录缺失或重复")
                return False
            actual.append(matches[-1])
    print(case, actual, scenes[0] if len(set(scenes)) == 1 else scenes, flush=True)
    # 未指定固定角色时，只要求两端是不同的工单物主。
    roles_match = len(set(actual)) == 2 if expected is None else sorted(actual) == expected
    return roles_match and len(set(scenes)) == 1


def verify_work_travel(log):
    ready = re.findall(r"Journey ready owner=(\S+) order=1 revision=\d+ definition=2001\b", log)
    if len(set(ready)) != 2 or log.count("Journey ready owner=") != 2:
        return False
    result = re.search(r"ServerWorkTravel OK workers=2 trips=5 cancelled=3 returned=2 probes=(\d+) replans=(\d+) "
                       r"dispatch_us=(\d+\.\d{3}) travel_us=(\d+\.\d{3})(?=\s|$)", log)
    if not result or log.count("ServerWorkTravel OK") != 1:
        return False
    probes, replans = map(int, result.group(1, 2))
    # 五次出发各探 1～9 条路线，五次去程和两次返程均至多重查一次。封路时必须探完三个方向。
    return (1 <= replans <= 7 and 5 + replans + 2 <= probes <= 5 * 9 + 3 * replans and
            all(math.isfinite(us) and us > 0 for us in map(float, result.group(3, 4))))


def verify_gather(log, enabled):
    # 双方分别采矿和伐木。核对专服实际裁决，尤其是同号重放与新号旧代次的区别。
    actions, mines, timeline = {}, [], []
    for key, action, owner, result, replay, journal, inventory, layout, definition in re.findall(
            r"Journey id=(\d+) action=(1|2|9|12|27) owner=(\S+) result=(\d+) replay=(\d) "
            r"revision=(\d+) inventory=(\d+) layout=(\d+) .*?definition=(\d+)\b", log):
        event = (int(action), int(result), int(replay), int(definition))
        actions.setdefault(owner, []).append(event)
        versions = (int(journal), int(inventory), int(layout))
        timeline.append((owner, event, versions))
        if action == "2":
            mines.append((key, versions))
    wood, metal = (1, 0, 0, 0), (2, 0, 0, 0)
    if not enabled:
        if len(timeline) != 5:
            return False
        observer, miner = timeline[0][0], timeline[1][0]
        # 出售后甲依次建箱、存入、采木。乙等第六代后交单被拒，权益版本仍与首轮采木一致。
        order = [(observer, wood), (miner, metal), (miner, (27, 0, 0, 1001)), (miner, wood), (observer, (12, 7, 0, 0))]
        _, inventory, layout = timeline[2][2]
        return (observer != miner and [(who, event) for who, event, _ in timeline] == order and
                timeline[3][2][1:] == (inventory + 3, layout + 3) and timeline[4][2] == timeline[0][2])
    accept = (9, 0, 0, 5291)
    observer = [accept, wood, (12, 7, 0, 0)]
    miner = [accept, metal, (2, 0, 1, 0), (2, 2, 0, 0), (12, 1, 0, 0), metal, (12, 0, 0, 0), (12, 10, 0, 0), wood]
    return (sorted(actions.values()) == [observer, miner] and mines[0] == mines[1] and
            mines[0][1] == mines[2][1] and len({key for key, _ in mines}) == 3)


def verify_pack_orders(log):
    # 剩一格时卸装、拆堆填满后换小包均被拒，二者之间只有一次成功拆堆。
    actions = {}
    for action, owner, result, layout, definition in re.findall(
            r"Journey id=\d+ action=(6|7|27|29) owner=(\S+) result=(\d+) replay=0 .*? layout=(\d+) .*?definition=(\d+) ", log):
        actions.setdefault(owner, []).append((int(action), int(result), int(definition), int(layout)))
    if len(actions) != 2:
        return False
    for steps in actions.values():
        if [(op, result) for op, result, _, _ in steps] != [
                (27, 0), (27, 0), (29, 0), (6, 0), (29, 0), (6, 0), (7, 4), (6, 4), (6, 0), (7, 0)]:
            return False
        remove, swap = (layout for _, result, _, layout in steps if result == 4)
        if swap != remove + 1:
            return False
        crafted = {key for op, _, key, _ in steps if op == 29}
        if len(crafted) != 2 or 0 in crafted or steps[1][2] not in crafted:
            return False
    return True


def verify_replay(log):
    # 每端首次连接后，必须是 32 次成功且不改变资产的重新打开，不能拿无效请求填满窗口。
    authority = read_log(log)
    records = list(re.finditer(r"Journey id=(\d+) action=0 owner=(\S+) result=0 replay=0 "
                               r"revision=(\d+) inventory=(\d+) layout=(\d+) order=1 ", authority))
    owners = {row[2] for row in records}
    if len(owners) != 2:
        print("重复打开缺少玩家", owners)
        return False
    for owner in owners:
        repeated = [row for row in records if row[2] == owner]
        ids = [int(row[1]) for row in repeated]
        if ids != list(range(ids[0], ids[0] + 32)) or len({row.groups()[2:] for row in repeated}) != 1:
            print("重复打开回执或版本不符", owner, ids)
            return False
        # 重放已被挤出缓存的领取请求，不能重新结算或命中缓存。
        name = re.escape(owner)
        collected = re.search(rf"Journey id=(\d+) action=4 owner={name} result=0 replay=0 ",
                              authority[:repeated[0].start()])
        if not collected or int(collected[1]) >= ids[0] or not re.search(
                rf"Journey id={collected[1]} action=4 owner={name} result=2 replay=0 ",
                authority[repeated[-1].end():]):
            print("未拒绝窗口外领取请求", owner)
            return False
    return True


def verify_results(session, case, clients, *, ticket=None, second=None, build_traffic=False):
    """自动化本身通过后，再核对业务日志。仅启动专服的用例没有客户端日志。"""
    log = session / "Server.log"
    if case == "BridgeWorkshop":
        from journey_workshop import verify_workshop
        return verify_workshop(session)
    if case == "ProductionPose":
        pairs = []
        for client in clients:
            detail = read_log(session / f"{client}.log")
            found = re.search(r"NetworkProductionPose OK first=(\d) won=(\d)", detail)
            if not found:
                return False
            pairs.append(found.groups())
        return all(sorted(group) == ["0", "1"] for group in zip(*pairs))
    if case == "TransactionReplay" and not verify_replay(log):
        return False
    if case in ("HarvestRace", "FightAndLoot", "QuestTradeSkill"):
        totals = []
        for client in ("Client1", "Client2"):
            text = read_log(session / (client + ".log"))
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
        return "GalaxyHaven support mismatch" not in read_log(log)
    if build_traffic and case in BUILDING and not report_page_bytes(session / "Server.log"):
        return False
    if case == "SharedRules":
        return all(f"NetworkSharedRules OK walk=615 cost=3 fov={fov}" in
                   read_log(session / f"{client}.log")
                   for client, fov in (("Client1", 97), ("Client2", 101)))
    if case in EFFECT_CASES:
        if not ticket or read_log(log).count("GHDebug grant session=") != 1 or any(
                ticket in read_log(session / f"{actor}.log") for actor in ("Server", *clients)):
            return False
        return verify_peers(session, case)
    if ticket or case in ("TuningRestart", "DebugDisabled", "DebugServer"):
        return verify_debug(session, case, clients, ticket, second)
    if case == "HitFeedback" and os.environ.get("GH_HIT_TRAFFIC") == "1" and not report_hit_traffic(log):
        return False
    if case == "HitFeedback" and os.environ.get("GH_HIT_SOAK") == "1" and not report_hit_samples(session):
        return False
    return verify_peers(session, case)
