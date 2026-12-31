"""用最小日志片段检查野兽采样口径、联机配对和同条件对照。"""
from copy import deepcopy
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

import verify_wild_cost as cost
from verify_wild_cost import capture, compare, summarize


SCENE = """LogInit: Engine Version: 5.9.0-0+UE5
GalaxyHaven planet id=H1 version=12 seed=70435876 diameter=200 template=Home config=01234567 candidate=0 material=fe102345 landmarks=873019fe environment=032dee14 trees=420
GalaxyHaven home ready: radius=100m chunks=364 crc=2d8891fe mesh=2d8891fe
"""
PARAMS = "mode=Blocked count=10 seed=2026 warmup=30 samples=2"
SERVER = SCENE + f"""GalaxyHaven GalaxySeed=2026 Planets=26 Routes=25
WildCostRun {PARAMS} build=Development-Editor platform=Win64
WildCostAI catalog=17 params=Wildlife.DetectionCm:1000,Wildlife.LeashCm:2600 species=6101:2,6102:2
WildCostScene route=ring32-v1 crc=123 count=10 near=9 walls=12 herd=441
WildCostStep step=1 advanceUs=24 senseUs=1 decisionUs=3 pathUs=5 candidates=20 rays=1 spacing=9 sweeps=8 requests=1 pending=1 stale=1 budget=0 expanded=2 invalidated=2 chasing=9 blocked=3 chaseRequests=1 chaseBlocked=2
WildCostStep step=2 advanceUs=6 senseUs=2 decisionUs=3 pathUs=0 candidates=20 rays=2 spacing=8 sweeps=7 requests=3 pending=0 stale=0 budget=1 expanded=7 invalidated=4 chasing=9 blocked=1 chaseRequests=2 chaseBlocked=0
WildCostNet player=8 bytes=3200 relevantMin=10 relevantMax=10 samples=2 flushes=5 elapsedUs=200000
WildCostNet player=7 bytes=3100 relevantMin=10 relevantMax=10 samples=2 flushes=5 elapsedUs=200000
WildCost OK {PARAMS}
"""
EARLY = SCENE + """NetworkWildCost ready count=10
NetworkWildCost OK player=7 late=0 first=10 total=10 far=9900 fullMs=0
"""
LATE = SCENE + "NetworkWildCost OK player=8 late=1 first=6 total=10 far=9800 fullMs=29\n"


class WildCostTest(unittest.TestCase):
    def capture(self, server=SERVER, late=LATE):
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            for name, log in (("Server", server), ("Client1", EARLY), ("Client2", late)):
                (folder / f"{name}.log").write_text(log, encoding="utf-8")
            return capture(folder, "Blocked", 10, 2026, 30, 2)

    def test_full_window_and_late_join(self):
        config, data = self.capture()
        self.assertEqual(config["routeCrc"], 123)
        self.assertEqual(config["ai"], dict(catalog=17, params={"Wildlife.DetectionCm": 1000, "Wildlife.LeashCm": 2600},
                                            species={"6101": 2, "6102": 2}))
        self.assertEqual(data["stats"]["advanceUs"], dict(p50=6, p95=24, max=24, total=30))
        self.assertEqual(data["stats"]["pathUs"]["p50"], 0)
        self.assertEqual(data["stats"]["invalidated"]["total"], 6)
        self.assertEqual(data["staleRate"], .25)
        self.assertEqual(data["load"], dict(chaseShare=.9, groupSteps=2, longestGroupSteps=2,
                                            blockedSteps=1, blockedStepShare=.5))
        self.assertEqual(data["connections"]["initial"]["bytes"], 3100)
        self.assertEqual(data["connections"]["initial"]["bytesPerSecond"], 15500)
        self.assertEqual(data["connections"]["late"]["first"], 6)
        self.assertEqual(data["connections"]["late"]["bytes"], 3200)

    def test_network_flush_window(self):
        # 同一帧补两个模拟步，仍有一次完整的网络刷新。
        _, data = self.capture(SERVER.replace("flushes=5", "flushes=1"))
        self.assertEqual(data["connections"]["late"]["flushes"], 1)
        for field, value in (("flushes=5", "flushes=4"), ("elapsedUs=200000", "elapsedUs=100000")):
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.capture(SERVER.replace(field, value, 1))

    def test_no_requests_has_no_rate(self):
        patrol = SERVER.replace("chasing=9", "chasing=0").replace("stale=1", "stale=0")
        patrol = patrol.replace("requests=1", "requests=0").replace("requests=3", "requests=0")
        patrol = patrol.replace("chaseRequests=1", "chaseRequests=0").replace("chaseRequests=2", "chaseRequests=0")
        patrol = patrol.replace("chaseBlocked=2", "chaseBlocked=0").replace("budget=1", "budget=0")
        self.assertIsNone(summarize(patrol, "Patrol", 10, 2)[1])
        with self.assertRaises(ValueError):
            summarize(patrol, "Hunt", 10, 2)
        with self.assertRaises(ValueError):
            summarize(patrol.replace("chasing=0", "chasing=9"), "Blocked", 10, 2)

    def test_insufficient_load(self):
        for server in (SERVER.replace("chasing=9", "chasing=1"),
                       SERVER.replace("chaseBlocked=2", "chaseBlocked=0"),
                       SERVER.replace("chaseRequests=1", "chaseRequests=0").replace("chaseRequests=2", "chaseRequests=0")):
            with self.assertRaises(ValueError):
                self.capture(server=server)

    def test_incomplete_or_unrelated_results(self):
        for old, new in (("step=2", "step=1"), ("step=2", "step=3"), ("WildCost OK", "WildCost ERROR"),
                         ("advanceUs=6", "advanceUs=-1"), ("stale=1", "stale=2"), ("walls=12", "walls=0"),
                         ("player=8", "player=7"), ("relevantMin=10", "relevantMin=9"),
                         ("relevantMax=10 samples=2", "relevantMax=10 samples=1"),
                         ("flushes=5", "flushes=0"), ("elapsedUs=200000", "elapsedUs=0"),
                         ("WildCostAI", "MissingAI"), ("catalog=17", "catalog=0"),
                         ("DetectionCm:1000", "DetectionCm:nan"), ("LeashCm", "DetectionCm"),
                         ("6101:2", "6101:1"), ("6102:2", "6101:2"),
                         ("warmup=30", "warmup=0"), ("GalaxySeed=2026", "GalaxySeed=2027")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                self.capture(server=SERVER.replace(old, new))
        for old, new in (("crc=2d8891fe", "crc=1"), ("player=8", "player=7"), ("late=1", "late=0"),
                         ("first=6", "first=0"), ("total=10", "total=9"), ("far=9800", "far=3500")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.capture(late=LATE.replace(old, new))

    def test_identical_conditions_only(self):
        config, case = self.capture()
        config["machine"] = {"node": "dev"}
        key = "Blocked/10"
        current = dict(config=config, cases={key: case})
        baseline = deepcopy(current)
        baseline["cases"][key]["stats"]["advanceUs"]["p95"] += 4
        baseline["cases"][key]["connections"]["late"]["player"] = 19
        diff = compare(current, baseline)[key]
        self.assertEqual(diff["stats"]["advanceUs"]["p95"], -4)
        self.assertEqual(diff["connections"]["late"]["bytes"], 0)
        self.assertEqual(diff["connections"]["late"]["bytesPerSecond"], 0)
        for old, new in (("catalog=17", "catalog=18"), ("DetectionCm:1000", "DetectionCm:900"),
                         ("6102:2", "6102:3")):
            changed, _ = self.capture(SERVER.replace(old, new))
            with self.subTest(old=old), self.assertRaises(ValueError):
                compare(current, dict(baseline, config={**config, "ai": changed["ai"]}))
        for field in ("machine", "build", "seed", "warmup", "samples", "surface", "routeCrc"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                compare(current, dict(baseline, config={**config, field: None}))
        baseline["cases"][key]["scene"]["herd"] += 1
        with self.assertRaises(ValueError):
            compare(current, baseline)
        with self.assertRaises(ValueError):
            compare(current, dict(baseline, cases={}))

    def test_late_join_order_and_cleanup_on_timeout(self):
        args = SimpleNamespace(port=8441, seed=2026, warmup=30, steps=120)
        children = [Mock() for _ in range(3)]
        for proc in children:
            proc.poll.return_value = None

        def wait(path, marker, processes, timeout):
            if path.name == "Client1.log":
                self.assertEqual(processes, children[:2])
                self.assertIn("ready count=10", marker)
                return
            self.assertEqual(processes, children)
            self.assertTrue(all(not proc.terminate.called for proc in children))
            raise TimeoutError

        with tempfile.TemporaryDirectory() as temp, patch.object(cost.subprocess, "Popen", side_effect=children) as start, \
                patch.object(cost.workspace, "wait_for_server", return_value="127.0.0.1:8441"), \
                patch.object(cost, "wait_marker", side_effect=wait), patch.object(cost, "wait_for_tests", return_value=True):
            with self.assertRaises(TimeoutError):
                cost.run_case("Editor", Path(temp) / "session", "Hunt", 10, args)
        server, first, late = [call.args[0] for call in start.call_args_list]
        self.assertIn("/Engine/Maps/Entry?GalaxySeed=2026", server)
        self.assertIn("-GHWildCostMode=Hunt", server)
        self.assertNotIn("-GHWildCostLate", first)
        self.assertIn("-GHWildCostLate", late)
        for proc in children:
            proc.terminate.assert_called_once()
            proc.wait.assert_called_once()


if __name__ == "__main__":
    unittest.main()
