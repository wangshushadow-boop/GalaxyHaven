"""同局联调的日志反例，可独立于 UE 运行。"""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import verify_journey as journey

from journey_peers import verify_results


def landing(player, slot, revision):
    return (f"GalaxyHaven building ready player=PC_{player} rev={revision} terrain=0 "
            f"parts={14 if revision else 0} region=1 crc=1122ffaa id={player} slot={slot} batch=1")


WORLD = "terrain=0 seed=4073212345 surface=08b137af fixed=13"
TOTALS = "build=3 wood=496 peerWood=501 " + WORLD
OWNER = "build=3 wood=496 order=1 pack=7100000000000000123 layout=5 inventory=7 " + WORLD
LOGS = {
    "Server": [
        landing(17, 0, 0),
        "ServerBridgeWorkshop built build=2 bridge=7 floor=8 wood=496",
        landing(21, 1, 2),
        "ServerBridgeWorkshop hit build=3 floor=8 order=1 wood=494 peerWood=501",
        "ServerBridgeWorkshop refund order=1",
        "ServerBridgeWorkshop snapshot " + TOTALS,
        "ServerBridgeWorkshop offline",
        landing(25, 0, 3),
        "ServerBridgeWorkshop OK " + TOTALS,
    ],
    "Client1": ["NetworkBridgeWorkshop ready floor=8 wood=496",
                "NetworkBridgeWorkshop OK role=owner player=17 " + OWNER],
    "Client2": ["NetworkBridgeWorkshop joined floor=8 wood=500",
                "NetworkBridgeWorkshop OK role=observer player=21 build=3 wood=501 order=0 "
                "pack=0 layout=2 inventory=2 " + WORLD],
    "Client1Return": ["NetworkBridgeWorkshop OK role=return player=25 " + OWNER],
}


for name, first in (("Server", 1), ("Client1", 1), ("Client2", 2), ("Client1Return", 3)):
    LOGS[name].extend(["GalaxyHaven home ready: radius=120m chunks=12 crc=abcd mesh=def0",
                       "GalaxyHaven placement tuning depth=2,3"])
    LOGS[name].extend(f"GalaxyHaven building state rev={r} parts={7 if r == 1 else 14} crc=abc{r} pose=def{r}"
                      for r in range(first, 4))


class WorkshopTest(unittest.TestCase):
    def test_session(self):
        # 运行真实调度与日志核对。用进程替身分别模拟正常退出和未解绑的旧连接。
        for offline in (True, False):
            with self.subTest(offline=offline), tempfile.TemporaryDirectory() as directory, redirect_stdout(StringIO()):
                visits, tickets = [], {}

                def launch(args, *, env, **kwargs):
                    path = Path(next(arg[8:] for arg in args if str(arg).startswith("-abslog=")))
                    name = path.stem
                    visits.append(name)
                    self.assertIn("-GHTraceBuildSync", args)
                    proc = Mock()
                    proc.poll.return_value = None
                    proc.wait.return_value = 0
                    if name == "Server":
                        tickets.update(zip(("Client1", "Client2"), env["GH_PLAYER_TICKETS"].split(",")))
                        self.assertNotEqual(*tickets.values())
                        self.assertIn("-GHAllItems", args)
                        self.assertNotIn("-GHPlatformStock", args)
                        self.assertNotIn("-GHFullBag", args)
                        self.assertTrue(any(str(a).endswith("^GalaxyHaven.Server.BridgeWorkshop$") for a in args))
                    else:
                        slot = "Client1" if name == "Client1Return" else name
                        self.assertEqual(env["GH_PLAYER_TICKET"], tickets[slot])
                        self.assertNotIn("GH_PLAYER_TICKETS", env)
                        self.assertEqual("-GHJourneyObserver" in args, name == "Client2")
                        self.assertEqual("-GHWorkshopReturn" in args, name == "Client1Return")
                        self.assertEqual("-TestExit=Automation Test Queue Empty" in args, name == "Client1")
                    role = "Server" if name == "Server" else "Network"
                    rows = LOGS[name] + [f"Test Completed. Result={{Success}} Path={{GalaxyHaven.{role}.BridgeWorkshop}}"]
                    if name == "Server" and not offline:
                        rows = rows[:6] + ["Test Completed. Result={Fail}"]
                    path.write_text("\n".join(rows) + "\n", encoding="utf-8")
                    return proc

                with patch.object(journey.workspace, "log_directory", return_value=directory), \
                        patch.object(journey.workspace, "wait_for_server", return_value="127.0.0.1:7812"), \
                        patch.object(journey.subprocess, "Popen", side_effect=launch):
                    self.assertEqual(journey.run_case("editor", "BridgeWorkshop", 7812, quick=True), offline)
                self.assertEqual(visits, ["Server", "Client1", "Client2"] + (["Client1Return"] if offline else []))

    def check(self, actor=None, rows=None):
        with tempfile.TemporaryDirectory() as folder, redirect_stdout(StringIO()):
            for name, original in LOGS.items():
                data = rows if actor == name else original
                (Path(folder) / f"{name}.log").write_text("".join(
                    f"[2026.04.11][32]LogTemp: Display: {line}\n" for line in data), encoding="utf-8")
            return verify_results(Path(folder), "BridgeWorkshop", ("Client1", "Client2", "Client1Return"))

    def test_visits_and_single_settlement(self):
        self.assertTrue(self.check())
        self.assertTrue(self.check("Client2", [row.replace("pack=0", "pack=12345") for row in LOGS["Client2"]]))
        rows = LOGS["Server"]
        for invalid in (rows[:4] + rows[5:], rows[:5] + rows[4:], rows[:6] + rows[7:],
                        rows[:6] + [rows[7], rows[6]] + rows[8:], rows + [rows[8]]):
            self.assertFalse(self.check("Server", invalid))
        self.assertFalse(self.check("Client1Return", []))
        self.assertFalse(self.check("Client2", [r for r in LOGS["Client2"] if "state rev=2 " not in r]))
        self.assertFalse(self.check("Client2", LOGS["Client2"][::-1]))

    def test_mismatches(self):
        for actor, index, old, new in (
                ("Client2", -1, "crc=abc3", "crc=abc2"), ("Client1Return", -1, "pose=def3", "pose=def2"),
                ("Server", 1, "bridge=7", "bridge=6"), ("Server", 2, "rev=2", "rev=1"),
                ("Server", 3, "floor=8", "floor=9"), ("Server", 3, "wood=494", "wood=496"),
                ("Server", 3, "peerWood=501", "peerWood=500"), ("Server", 4, "order=1", "order=2"),
                ("Server", 5, "wood=496", "wood=498"), ("Server", 7, "slot=0", "slot=1"),
                ("Server", 7, "parts=14", "parts=13"), ("Server", 8, "peerWood=501", "peerWood=500"),
                ("Server", 8, "fixed=13", "fixed=14"), ("Client1", 0, "wood=496", "wood=500"),
                ("Client2", 0, "wood=500", "wood=501"), ("Client2", 1, "order=0", "order=1"),
                ("Client2", 1, "pack=0", "pack=7100000000000000123"), ("Client2", 1, "08b137af", "18b137af"),
                ("Client2", 1, "inventory=2", "inventory=7"), ("Client2", 1, "wood=501", "wood=496"),
                ("Client1Return", 0, "player=25", "player=17"), ("Client1Return", 0, "role=return", "role=owner"),
                ("Client1Return", 0, "0123", "0124"), ("Client1Return", 0, "inventory=7", "inventory=8"),
                ("Client1Return", 0, "layout=5", "layout=4"), ("Client1Return", 0, "4073212345", "4073212346")):
            with self.subTest(actor=actor, field=old):
                rows = LOGS[actor].copy()
                rows[index] = rows[index].replace(old, new)
                self.assertFalse(self.check(actor, rows))


if __name__ == "__main__":
    unittest.main()
