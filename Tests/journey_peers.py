"""检查双端分工、角色状态、资产变更和地表一致性。"""
import math
import os
import re

from journey_building import BUILDING, drill_revisions, verify_blueprint, verify_building
from journey_catalog import VERSION_ERRORS, published_version, verify_version
from journey_logs import read_log, report_hit_samples, report_hit_traffic, report_page_bytes, verify_debug

ROLES = {
    "AllItems": (r"NetworkAllItems OK capacity=(\d+)", ["35", "35"]),
    "FacilityVariant": (r"NetworkFacilityVariant OK first=(\d) facility=8091 recipe=2097 brick=(\d+)\b", [("0", "0"), ("1", "2")]),
    "QuestVariant": (r"NetworkQuestVariant OK first=(\d) hits=2 quest=5091 monster=6091 table=7091 brick=2 balance=137\b", ["0", "1"]),
    "SkillVariant": (r"NetworkSkillVariant OK driver=(\d) balance=(\d+) skill=3091", [("0", "0"), ("1", "11")]),
    "ItemVariant": (r"NetworkItemVariant OK driver=(\d) entry=128 window=110-165", ["0", "1"]),
    "JourneyIsolation": (r"NetworkJourneyIsolation OK driver=(\d) hp=60 order=(\d)", [("0", "0"), ("1", "1")]),
    "Catalog": (r"NetworkCatalog OK driver=(\d) balance=(\d+) planks=(\d+)", [("0", "0", "0"), ("1", "13", "3")]),
    "CatalogReject": (r"NetworkCatalogReject OK driver=(\d) rejected=11", ["0", "1"]),
    "BlockBridge": (r"NetworkBlockBridge OK .* deck=3 groups=1 stone=\d+ shots=(\d+)\b", ["2", "2"]),
    # 两个桥墩在修复前各受一发，修复后木墩两发、石墩五发才会断开。
    "BlockRepair": (r"NetworkBlockRepair OK .* deck=3 groups=1 stone=\d+ shots=(\d+)\b", ["3", "6"]),
    "WorkPose": (r"WorkPose (local|remote) OK", ["local", "remote"]),
    "PlayerSettings": (r"NetworkPlayerSettings OK fov=(\d+)", ["106", "83"]),
    "Hotbar": (r"NetworkHotbar OK slot8=(Beam|Roof)", ["Beam", "Roof"]),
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
    "ArcheryQuiver": (r"NetworkArcheryQuiver OK driver=(\d) shots=1", ["0", "1"]),
    "Archery": (r"NetworkArchery OK driver=(\d) shots=2 hp=40", ["0", "1"]),
    "ArcheryInterrupt": (r"NetworkArcheryInterrupt OK driver=(\d) shots=0", ["0", "1"]),
    "Mount": (r"NetworkMount OK driver=(\d)", ["0", "1"]),
    "BeastAI": (r"NetworkBeastAI OK first=(\d) hits=(\d+)", [("0", "0"), ("1", "6")]),
    "Guard": (r"NetworkGuard OK first=(\d) serial=\d+ applied=5 hp=95", ["0", "1"]),
    "MultiHit": (r"NetworkMultiHit OK first=(\d) serial=\d+ applied=40 hp=80", ["0", "1"]),
    "Traversal": (r"NetworkTraversal (local|remote) OK", ["local", "remote"]),
}


def verify_wildlife(session):
    """按编号依次匹配权威轨迹。客户端可以跳过服务端采样，但是不能自行生成位置。"""
    routes = {}
    surfaces = set()
    for actor in ("Server", "Client1", "Client2"):
        data = read_log(session / f"{actor}.log")
        surface = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not surface:
            return False
        surfaces.add(surface[1])
        if actor == "Server":
            targets = re.findall(r"GalaxyHaven wildlife target=(\d+)", data)
            if len(targets) != 1 or not 10 <= int(targets[0]) <= 20:
                return False
            count = int(targets[0])
        elif f"NetworkWildlife OK count={count}" not in data:
            return False
        tracks = {}
        for number, xyz in re.findall(r"Wildlife pose id=(\d+) xyz=([0-9.,-]+)", data):
            tracks.setdefault(int(number), []).append(tuple(map(float, xyz.split(","))))
        if set(tracks) != set(range(1, count + 1)):
            print(actor, "野怪编号不完整", tracks.keys())
            return False
        if actor == "Server":
            routes = tracks
            # 本用例不改地形，不能靠重新选点或瞬移通过行走检查。坐标按毫米记录。
            for number, points in routes.items():
                if any(math.dist(points[0], route[0]) < 799.8 for i, route in routes.items() if i < number):
                    print("野怪出生间距不足", number)
                    return False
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


def verify_peers(session, case):
    """确认两端承担不同角色，避免两端只走同一条分支也能通过。"""
    if case == "BlockRepair":
        ends = drill_revisions(session, case)
        if not ends:
            return False
        rebuilt = ends[0] + 2
    if case == "Mill":
        authority = read_log(session / "Server.log")
        denials = re.findall(r"Drill blocked reason=MillInUse id=(\d+) rev=(\d+)\b", authority)
        protected = []
        for peer in ("Client1", "Client2"):
            data = read_log(session / f"{peer}.log")
            protected.extend(re.findall(r"NetworkMill drill protected=1 floor=(\d+) rev=(\d+)\b", data))
        if len(denials) != 1 or denials != protected:
            print("工单保护未唯一命中同一地基版本", denials, protected)
            return False
    if case == "PoseFallback":
        for index, peer in enumerate(("Client1", "Client2")):
            data = read_log(session / (peer + ".log"))
            if f"NetworkPoseFallback OK empty={index}" not in data:
                return False
    if case in ("MeleeInput", "MeleeCancel", "PoseMix", "WeaponArt") and not verify_combat_input(session, case):
        return False
    if case in BUILDING:
        return verify_building(session, case)
    if case == "Wildlife":
        return verify_wildlife(session)
    if case == "HomeReopen":
        server = read_log(session / "Server.log")
        expected = re.search(r"ServerReopen ready (rev=11 terrain=2 samples=[1-9]\d* surface=\w+)", server)
        if not expected:
            return False
        peers = []
        for actor in ("Client1", "Client2"):
            data = read_log(session / f"{actor}.log")
            found = re.search(r"NetworkHomeReopen OK player=(\d+) peer=(\d+) " + re.escape(expected[1]), data)
            if not found:
                return False
            peers.append(found.groups())
        return peers[0] == peers[1][::-1] and peers[0][0] != peers[0][1]
    if case not in ROLES:
        return True
    pattern, expected = ROLES[case]
    actual, scenes = [], []
    serial = None
    final_build = None
    repair_trace = None
    for actor in ("Server", "Client1", "Client2"):
        data = read_log(session / f"{actor}.log")
        scene = re.search(r"GalaxyHaven home ready: (radius=\d+m chunks=\d+ crc=\w+ mesh=\w+)", data)
        if not scene:
            print(actor, "缺少地表校验值")
            return False
        scenes.append(scene[1])
        if case in VERSION_ERRORS:
            if actor == "Server":
                serial = published_version(case, data)
                if not serial:
                    return False
            elif not verify_version(case, actor, data, serial):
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
        if case in ("BlockBridge", "BlockRepair"):
            states = re.findall(r"building state rev=(\d+) parts=(\d+) crc=(\w+) pose=(\w+)", data)
            if not states or (final_build and states[-1] != final_build):
                print(actor, "积木桥终态不同步", states[-1:], final_build)
                return False
            final_build = states[-1]
            if case == "BlockRepair":
                trace = [row for row in states if int(row[0])]
                if actor == "Server":
                    repair_trace = trace
                    if [int(row[0]) for row in trace] != list(range(1, rebuilt + 1)):
                        print("积木桥权威版本缺失")
                        return False
                elif trace != repair_trace or not re.search(rf"NetworkBlockRebuild OK player=\d+ rev={rebuilt}\b", data):
                    print(actor, "未完成抢建、旧射击重放或逐版同步")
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
            if not matches:
                print(actor, "缺少联机角色记录")
                return False
            actual.append(matches[-1])
    print(case, actual, scenes[0] if len(set(scenes)) == 1 else scenes, flush=True)
    return sorted(actual) == expected and len(set(scenes)) == 1


def verify_replay(log):
    # 每端首次连接后，必须是 32 次成功且不改变资产的重新打开，不能拿无效请求填满窗口。
    authority = read_log(log)
    records = re.findall(r"Journey id=(\d+) action=0 owner=(\S+) result=0 replay=0 "
                         r"revision=(\d+) inventory=(\d+) layout=(\d+) order=1 ", authority)
    owners = {row[1] for row in records}
    if len(owners) != 2:
        print("重复打开缺少玩家", owners)
        return False
    for owner in owners:
        repeated = [row for row in records if row[1] == owner]
        ids = [int(row[0]) for row in repeated]
        if ids != list(range(ids[0], ids[0] + 32)) or len({row[2:] for row in repeated}) != 1:
            print("重复打开回执或版本不符", owner, ids)
            return False
    return True


def verify_results(session, case, clients, *, ticket=None, second=None, saved=None, build_traffic=False):
    """自动化本身通过后，再核对业务日志。仅启动专服的用例没有客户端日志。"""
    log = session / "Server.log"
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
    if ticket or case in ("TuningRestart", "DebugDisabled", "DebugServer"):
        return verify_debug(session, case, clients, ticket, second)
    if case in ("BlueprintCapture", "BlueprintReload") and not verify_blueprint(session, case, saved):
        return False
    if case == "HitFeedback" and os.environ.get("GH_HIT_TRAFFIC") == "1" and not report_hit_traffic(log):
        return False
    if case == "HitFeedback" and os.environ.get("GH_HIT_SOAK") == "1" and not report_hit_samples(session):
        return False
    return verify_peers(session, case)
