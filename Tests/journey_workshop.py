"""交叉核对造桥建厂、退料和同服重连。玩家槽标识原号，UE 编号标识本次连接。"""
import re

from journey_building import check_structures
from journey_logs import read_log


# 七件桥、七根台面，破坏一根后仍保留拆除记录。
WORLD = r"(terrain=0 seed=\d+ surface=[0-9a-f]{8} fixed=13)"
TOTALS = rf"build=3 wood=(\d+) peerWood=(\d+) {WORLD}"


def _result(role):
    # 初始版本均为 1。甲建厂、开工、退料、换装各写一次，两次施工只改库存。乙只采一次木。
    versions = "layout=2 inventory=2" if role == "observer" else "layout=5 inventory=7"
    return rf"OK role={role} player=(\d+) build=3 wood=(\d+) order=(\d+) pack=(\d+) {versions} {WORLD}"


def _landing(revision, slot):
    return (rf"GalaxyHaven building ready player=\S+ rev={revision} terrain=0 parts={14 if revision else 0} region=[1-9]\d* "
            rf"crc=[0-9a-f]{{8}} id=(\d+) slot={slot} batch=[1-9]\d*")


def _events(logs, actor, *patterns):
    tag = "ServerBridgeWorkshop" if actor == "Server" else "NetworkBridgeWorkshop"
    prefix = rf"GalaxyHaven building ready |{tag} " if actor == "Server" else f"{tag} "
    rows = re.findall(rf"\b(?:{prefix})[^\r\n]*", logs[actor])
    if len(rows) != len(patterns):
        raise ValueError(f"{actor} 应有 {len(patterns)} 条记录，实际 {len(rows)}")
    events = []
    for row, pattern in zip(rows, patterns):
        match = re.fullmatch(pattern, row.strip().removeprefix(tag + " "))
        if not match:
            raise ValueError(f"{actor} 记录或顺序不符 {row}")
        events.append(tuple(int(v) if v.isdigit() else v for v in match.groups()))
    return events


def verify_workshop(session):
    try:
        visits = {"Server": 1, "Client1": 1, "Client2": 2, "Client1Return": 3}
        logs = {name: read_log(session / f"{name}.log") for name in visits}
        if check_structures(logs, 3, first=visits) != {1: 7, 2: 14, 3: 14}:
            return False
        first, built, second, hit, refund, before, _, restored, after = _events(
            logs, "Server", _landing(0, 0),
            r"built build=2 bridge=7 floor=([89]|1[0-4]) wood=(\d+)", _landing(2, 1),
            r"hit build=3 floor=(\d+) order=([1-9]\d*) wood=(\d+) peerWood=(\d+)",
            r"refund order=(\d+)", "snapshot " + TOTALS, "offline", _landing(3, 0), "OK " + TOTALS)
        ready, owner = _events(logs, "Client1", r"ready floor=(\d+) wood=(\d+)", _result("owner"))
        joined, peer = _events(logs, "Client2", r"joined floor=(\d+) wood=(\d+)", _result("observer"))
        returned, = _events(logs, "Client1Return", _result("return"))
    except (OSError, ValueError) as error:
        print("BridgeWorkshop", error)
        return False

    ids = first + second + restored
    if ids != (owner[0], peer[0], returned[0]) or len(set(ids)) != 3:
        print("重连身份或旁观者不符", ids)
        return False
    floor, wood = built
    order, = refund
    peer_wood = joined[1] + 1
    # 甲用四木建厂，工单再扣两木，失稳后只退工单。乙独立采木一次。
    if (ready != (floor, wood) or joined != (floor, wood + 4) or
            hit != (floor, order, wood - 2, peer_wood) or before[:2] != (wood, peer_wood)):
        print("建厂、采集或退料与工单不符", built, hit, refund, before)
        return False
    if before != after or before[-1] != owner[-1] or before[-1] != peer[-1]:
        print("破坏后的现场或库存未保持", before, after)
        return False
    if (owner[1:] != returned[1:] or owner[1:3] != (wood, order) or peer[1:3] != (peer_wood, 0) or
            not owner[3] or owner[3] == peer[3]):
        print("私人库存、背包实例或工单归属不符", owner, peer, returned)
        return False
    return True
