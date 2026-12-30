"""按玩家、降落区域和快照批次核对三端日志，不依赖连接顺序。"""
import tempfile
import unittest
from pathlib import Path

from verify_planets import CASES, check_landings, check_population, collect_hub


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


class PlanetSitesTest(unittest.TestCase):
    def test_planet_matrix(self):
        for seed in (2026, 3141):
            sites = [(site, diameter) for site, diameter, _, s in CASES.values() if s == seed]
            self.assertEqual({site for site, _ in sites}, {"C", "H1", "A1", "A2", "B1"})
            self.assertEqual({d for site, d in sites if site == "C"}, {800, 1000, 1200})
            self.assertEqual({d for site, d in sites if site == "B1"}, {400, 500, 600})

    def test_hub_metrics(self):
        site = "LogTemp: Display: GalaxyHaven planet id=C version=14 diameter=800 template=Hub landmarks=1234\n"
        tag = "LogTemp: Display: GalaxyHaven planet perf "
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            server = folder / "Server.log"
            samples = "".join(f"{tag}plaza phase={phase} chunks={count} process_mib=100\n"
                              for phase, count in zip(("plaza", "away", "plaza", "away", "plaza", "plaza"),
                                                      (34, 66, 34, 66, 34, 34)))
            server.write_text(site + samples)
            collect_hub(folder, (), 2026, 800, None)
            server.write_text(site + samples.replace("chunks=34", "chunks=70", 1))
            with self.assertRaises(ValueError):
                collect_hub(folder, (), 2026, 800, None)
            clients = ("Client1", "Client2")
            for name in clients:
                (folder / f"{name}.log").write_text(site)
            flight = (site + "GalaxyHaven planet id=B1 version=14 diameter=400 template=CopperHill config=1234\n" +
                      f"{tag}join id=C join_ms=100\n" * 6 +
                      "FirstFlight returned wood=8 coins=4 copper=12 partner_wood=1 partner_coins=102\n")
            server.write_text(flight)
            collect_hub(folder, clients, 2026, 800, 400)
            for phrase in ("copper=12", "diameter=400", "landmarks=1234", "join_ms=100"):
                server.write_text(flight.replace(phrase, phrase.split("=")[0] + "=0"))
                with self.assertRaises(ValueError):
                    collect_hub(folder, clients, 2026, 800, 400)

    def test_species(self):
        initial = "GalaxyHaven wildlife target=4\n"
        row = initial + "WildPopulation round=1 target=4 present=4 alive=4 down=0 missing=0 active=1 planet=B1 algo=v3 species6102=4"
        check_population(row, "B1")
        check_population(row.replace("B1", "A2").replace("6102", "6101"), "A2")
        mixed = row.replace("B1", "A1").replace("6102=4", "6102=3") + " species6101=1"
        check_population(mixed, "A1")
        check_population("", "C")
        with self.assertRaises(ValueError):
            check_population(row, "C")
        partial = "WildPopulation round=0 target=4 present=1 alive=1 down=0 missing=3 planet=A1 species6101=1 species6102=0"
        reduced = "GalaxyHaven wildlife target=30\n" + partial.replace("target=4", "target=30").replace("missing=3", "missing=29")
        complete = mixed.removeprefix(initial)
        for failure in (mixed.replace("6102=3", "6102=4").replace("6101=1", "6101=0"), initial + partial,
                        mixed + "\n" + partial, reduced, reduced + "\n" + complete, complete, mixed.replace("alive=4", "alive=1")):
            with self.assertRaises(ValueError):
                check_population(failure, "A1")
        check_population(initial + partial + "\n" + complete, "A1")
        check_population(mixed.replace("alive=4 down=0", "alive=3 down=1"), "A1")
        for bad in ("", row.replace("6102", "6101"), row.replace("=4", "=0"),
                    row + " species6101=0", row.replace("present=4", "present=5")):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                check_population(bad, "B1")
