"""按玩家、降落区域和快照批次核对三端日志，不依赖连接顺序。"""
import unittest

from verify_planets import check_landings


class PlanetLandingTest(unittest.TestCase):
    def setUp(self):
        self.logs = {"Server": ""}
        for n, name in enumerate(("Client2", "Client1", "Reopen"), 1):
            terrain = 2 if name == "Reopen" else 0
            if terrain:
                self.logs["Server"] += "GalaxyHaven home close terrain=2 build=0\n"
            slot = int(name == "Client2")
            position = f"ResourceLanding galaxy=2026 player={n} x={n}00.10 y=3.5 z=-123.45 controller=P{n}\n"
            natural = f"GalaxyHaven landing region player=P{n} region=1 natural=ab00000{n}\n"
            self.logs["Server"] += (
                natural + "GalaxyHaven landing: up=...\n"
                f"GalaxyHaven building ready player=P{n} rev=0 terrain={terrain} parts=0 region=1 "
                f"crc=cf00000{n} id={n} slot={slot} batch=2\n" + position)
            self.logs[name] = (
                natural + f"GalaxyHaven landing confirmed region=1 rev=0 terrain={terrain} "
                f"crc=cf00000{n} player=P{n} batch=2\n" + position.replace(".10", ".50")).replace(f"P{n}", "Local")

    def test_reverse_order_and_reopen(self):
        check_landings(self.logs, 2026)
        del self.logs["Reopen"]
        self.logs["Server"] = self.logs["Server"].split("GalaxyHaven home close")[0]
        check_landings(self.logs, 2026)

    def test_region_retry_and_reused_controller(self):
        # 放弃区域 1，区域 2 的旧批次也未放行。只核对与专服最终批次对应的确认。
        self.logs["Client2"] = ("GalaxyHaven landing region player=Local region=1 natural=00000000\n"
                                "GalaxyHaven landing confirmed region=2 rev=0 terrain=0 crc=00000000 player=Local batch=1\n"
                                + self.logs["Client2"].replace("region=1", "region=2"))
        server = self.logs["Server"]
        self.logs["Server"] = server.replace("region=1", "region=2", 2).replace("P3", "P2")
        check_landings(self.logs, 2026)

    def test_reject_swapped_digests(self):
        for fields in (("ab",), ("cf",), ("ab", "cf")):
            logs = self.logs.copy()
            for prefix in fields:
                a, b = prefix + "000001", prefix + "000002"
                logs["Client1"] = logs["Client1"].replace(b, a)
                logs["Client2"] = logs["Client2"].replace(a, b)
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                check_landings(logs, 2026)

    def test_reject_mismatch(self):
        for name, old, new in (("Client1", "2026", "2027"), ("Client1", "200.50", "250.50"),
                               ("Client2", "player=1", "player=2"), ("Client2", "controller=Local", "controller=Other"),
                               ("Client2", "region=1", "region=2"), ("Client1", "batch=2", "batch=1"),
                               ("Reopen", "cf000003", "cf000001"), ("Reopen", "300.50", "200.50"),
                               ("Reopen", "player=3", "player=2"), ("Reopen", "terrain=2", "terrain=0"),
                               ("Server", "home close", "missing"), ("Server", "id=3 slot=0", "id=3 slot=1"),
                               ("Server", "id=2 slot=0", "id=1 slot=0"), ("Server", "rev=0 terrain=2", "rev=0 terrain=1")):
            with self.subTest(name=name, value=old), self.assertRaises(ValueError):
                check_landings({**self.logs, name: self.logs[name].replace(old, new)}, 2026)
