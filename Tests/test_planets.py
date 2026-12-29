"""从三端日志核对落点和各连接自己的区域，不依赖客户端连接顺序。"""
import unittest

from verify_planets import check_landings


class PlanetLandingTest(unittest.TestCase):
    def setUp(self):
        self.logs = {"Server": ""}
        for n, name in enumerate(("Client2", "Client1", "Reopen"), 1):
            terrain = 2 if name == "Reopen" else 0
            position = "" if terrain else f"ResourceLanding galaxy=2026 player={n} x={n}00.10 y=3.5 z=-123.45\n"
            natural = f"GalaxyHaven landing region player=P{n} region=1 natural=ab{n}\n"
            self.logs["Server"] += (
                position + natural + "GalaxyHaven landing: up=...\n"
                f"GalaxyHaven building ready player=P{n} rev=0 terrain={terrain} parts=0 region=1 crc=cf{n}\n")
            self.logs[name] = (position.replace(".10", ".50") + natural.replace(f"P{n}", "Local") +
                               f"GalaxyHaven landing confirmed region=1 rev=0 terrain={terrain} crc=cf{n}\n")

    def test_distinct_regions_and_restore(self):
        check_landings(self.logs, 2026)
        self.logs["Server"] = self.logs["Server"].replace("rev=0 terrain=2", "rev=0 terrain=1")
        with self.assertRaises(ValueError):
            check_landings(self.logs, 2026)

    def test_reject_mismatch(self):
        for name, old, new in (("Client1", "2026", "2027"), ("Client1", "200.50", "250.50"),
                               ("Client2", "player=1", "player=2"), ("Client2", "ab1", "ab2"),
                               ("Reopen", "cf3", "cf1")):
            with self.subTest(name=name, value=old), self.assertRaises(ValueError):
                check_landings({**self.logs, name: self.logs[name].replace(old, new)}, 2026)
