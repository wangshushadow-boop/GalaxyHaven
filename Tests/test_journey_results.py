"""用小型日志验证联机验收的成功与拒绝路径，无需启动引擎。"""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

from journey_building import BUILDING_CRC, verify_blueprint, verify_building
from journey_peers import verify_results


SCENE = "GalaxyHaven home ready: radius=100m chunks=364 crc=a mesh=b\n"


class JourneyResultsTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.session = Path(folder.name)

    def write(self, actor, text):
        (self.session / f"{actor}.log").write_text(text, encoding="utf-8")

    def check(self, case):
        with redirect_stdout(StringIO()):
            return verify_results(self.session, case, ("Client1", "Client2"))

    def test_platform_door_geometry(self):
        # 从四块地基和居中门洞推算离散摘要。即使三端同时把门洞向右移一格，也必须报错。
        base = 0
        for part in range(1, 5):
            base = zlib.crc32(struct.pack("<11i", part, part, part, 0, 0, 511, 0, 0, 0, 0, 0), base)
        wall = zlib.crc32(struct.pack("<11i", 5, 1, 6, 1, 2, 511, 0, 0, 0, 5, 36 * 21), base)

        def digest(left):
            mask = bytes(int(8 <= x < 28 and y < 13 and not (left <= x < left + 8 and y < 11))
                         for y in range(21) for x in range(36))
            return f"{zlib.crc32(mask, wall):08x}"

        self.assertEqual(digest(14), BUILDING_CRC["Platform"])
        self.assertNotEqual(digest(15), BUILDING_CRC["Platform"])

    def test_roles_and_surface_must_both_match(self):
        self.write("Server", SCENE)
        self.write("Client1", SCENE + "NetworkTraversal local OK")
        self.write("Client2", SCENE + "NetworkTraversal remote OK")
        self.assertTrue(self.check("Traversal"))
        self.write("Client2", SCENE + "NetworkTraversal local OK")
        self.assertFalse(self.check("Traversal"))
        self.write("Client2", SCENE.replace("crc=a", "crc=c") + "NetworkTraversal remote OK")
        self.assertFalse(self.check("Traversal"))

    def test_item_version_on_both_clients(self):
        self.write("Server", SCENE + "Item catalog version=42\n" + "".join(
            f"Equipment authority entry={item} version=42 accepted=1\n" for item in (128, 40, 128)))
        self.write("Client1", SCENE + "NetworkItemVariant OK driver=0 entry=128 window=110-165 version=42")
        other = SCENE + "NetworkItemVariant OK driver=1 entry=128 window=110-165 version=42"
        self.write("Client2", other)
        self.assertTrue(self.check("ItemVariant"))
        self.write("Client2", other.replace("version=42", "version=43"))
        self.assertFalse(self.check("ItemVariant"))

    def test_replay_checks_every_receipt(self):
        records = "".join(f"Journey id={i} action=0 owner={player} result=0 replay=0 "
                          "revision=2 inventory=3 layout=4 order=1 \n"
                          for player in ("a", "b") for i in range(1, 33))
        self.write("Server", records)
        self.assertTrue(self.check("TransactionReplay"))
        self.write("Server", records.replace("inventory=3", "inventory=4", 1))
        self.assertFalse(self.check("TransactionReplay"))

    def test_house_visitors_need_complete_trips_and_final_snapshot(self):
        common = SCENE + "GalaxyHaven placement tuning sample\n"
        states = [f"building state rev={i} parts=201 crc=a pose=b\n" for i in range(1, 78)]
        self.write("Server", common + "".join(states) +
                   "ServerHouseScene OK active=191 walls=37 decks=18 roofs=9 stairs=2 rollback=2 rev=77\n")

        def visit(player):
            return common + states[-1] + "".join(
                f"NetworkThreeStoreyHouse walk player={player} step={i} position=x\n" for i in range(21)
            ) + f"NetworkThreeStoreyHouse trip player={player} levels=1,2,3,2,1 remote=3 pieces=191\n" \
                f"NetworkThreeStoreyHouse OK player={player} revision=77\n"

        self.write("Client1", visit(256))
        other = visit(257)
        with redirect_stdout(StringIO()):
            self.write("Client2", other)
            self.assertTrue(verify_building(self.session, "ThreeStoreyHouse"))
            for invalid in (visit(256), other.replace("step=17", "step=16"),
                            other.replace("pose=b", "pose=c"), states[0] + other):
                self.write("Client2", invalid)
                self.assertFalse(verify_building(self.session, "ThreeStoreyHouse"))

    def test_spiral_requires_all_landings(self):
        states = SCENE + "GalaxyHaven placement tuning sample\n"
        states += "building state rev=1 parts=1 crc=a pose=b\nbuilding state rev=2 parts=37 crc=c pose=d\n"
        self.write("Server", states)
        for player in (1, 2):
            trip = "".join(f"NetworkSpiralSteps walk player={player} step={i} position=x\n" for i in range(10))
            trip += f"NetworkSpiralSteps trip player={player} levels=1,2,1 remote=2 pieces=37\n"
            trip += f"NetworkSpiralSteps OK player={player} revision=2\n"
            self.write(f"Client{player}", states + trip)
        with redirect_stdout(StringIO()):
            self.assertTrue(verify_building(self.session, "SpiralSteps"))
            self.write("Client2", states + trip.replace("step=8", "step=7"))
            self.assertFalse(verify_building(self.session, "SpiralSteps"))

    def test_assembly_refit_checks_local_billing_and_remote_groups(self):
        states = SCENE + "GalaxyHaven placement tuning sample\n"
        states += "".join(f"building state rev={i} parts={i} crc=a pose=b\n" for i in (1, 2, 3))
        self.write("Server", states)
        report = "NetworkAssemblyRefit OK player={} builder={} revision=3 active=2 retired=1 wood={} stone={} layers=2"
        self.write("Client1", states + report.format(256, 1, 2, 1))
        with redirect_stdout(StringIO()):
            self.write("Client2", states + report.format(257, 0, 0, 0))
            self.assertTrue(verify_building(self.session, "AssemblyRefit"))
            for invalid in (report.format(256, 0, 0, 0), report.format(257, 0, 0, 1),
                            report.format(257, 0, 0, 0).replace("layers=2", "layers=1")):
                self.write("Client2", states + invalid)
                self.assertFalse(verify_building(self.session, "AssemblyRefit"))

    def test_three_supports_check_break_order_and_roles(self):
        states = SCENE + "GalaxyHaven placement tuning sample\n"
        states += "".join(f"building state rev={i} parts={min(5, i)} crc=a pose=b\n" for i in range(1, 8))
        self.write("Server", states)
        report = "NetworkMultiSupport OK player={} builder={} revision=7 parts=5 contacts=3 cuts=2,1 remaining=4 wood={}"
        wheel = "NetworkMultiSupport wheel player=256 indices=0,1,2,0,2 selected=3\n"
        self.write("Client1", states + wheel + report.format(256, 1, 5))
        with redirect_stdout(StringIO()):
            self.write("Client2", states + report.format(257, 0, 0))
            self.assertTrue(verify_building(self.session, "MultiSupport"))
            self.write("Client2", states + report.format(257, 0, 0).replace("cuts=2,1", "cuts=1,0"))
            self.assertFalse(verify_building(self.session, "MultiSupport"))

    def test_assembly_recovery_checks_billing_and_privacy(self):
        states = SCENE + "GalaxyHaven placement tuning sample\n"
        states += "".join(f"building state rev={i} parts={n} crc=a pose=b\n"
                          for i, n in enumerate((1, 129, 130, 130), 1))
        bill = "blueprint committed root=2 added=128 kept=0 stone=128 rev=2 inventory=3 siteRev=1\n"
        bill += "blueprint committed root=2 added=1 kept=128 stone=1 rev=3 inventory=4 siteRev=2\n"
        self.write("Server", states + bill)
        report = "NetworkAssemblyRecovery OK player={} builder={} revision=4 parts=130 upload=7139 pages=2 siteRev={} recoveries={}"
        window = "NetworkAssemblyWindow OK player=256 members=1024 depth=320 bytes=58900 pages=15 cancellations=1\n"
        advance = "NetworkAssemblyAdvance OK player=256 confirms=1 batches=2 revision=3\n"
        self.write("Client1", states + window + advance + report.format(256, 1, 3, 1))
        with redirect_stdout(StringIO()):
            self.write("Client2", states + report.format(257, 0, 0, 0))
            self.assertTrue(verify_building(self.session, "AssemblyRecovery"))
            self.write("Client1", states + window + report.format(256, 1, 3, 1))
            self.assertFalse(verify_building(self.session, "AssemblyRecovery"))
            self.write("Client1", states + window + advance + report.format(256, 1, 3, 1))
            self.write("Client2", states + report.format(257, 0, 3, 0))
            self.assertFalse(verify_building(self.session, "AssemblyRecovery"))
            self.write("Client2", states + report.format(257, 0, 0, 0))
            self.write("Server", states + bill.replace("stone=1 ", "stone=2 "))
            self.assertFalse(verify_building(self.session, "AssemblyRecovery"))

    def test_co_build_requires_both_players(self):
        states = SCENE + "GalaxyHaven placement tuning sample\n"
        states += "".join(f"building state rev={i} parts=22 crc=a pose=b\n" for i in range(1,14))
        self.write("Server", states)

        def trip(player, jobs):
            prefix = "NetworkCoBuildHouse "
            return (states + "".join(f"{prefix}walk player={player} step={i} position=x\n" for i in range(18)) +
                    "".join(f"{prefix}built player={player} step={i}\n" for i in jobs) +
                    f"{prefix}checked player={player} rev=12 lower=solid top=open\n" +
                    f"{prefix}checked player={player} rev=13 lower=solid top=patched\n" +
                    f"{prefix}trip player={player} levels=1,2,3,2,1 remote=3 pieces=22\n" +
                    f"{prefix}OK player={player} revision=13\n")

        with redirect_stdout(StringIO()):
            self.write("Client1", trip(256, range(3,12)))
            self.write("Client2", trip(257, (2,13)))
            self.assertTrue(verify_building(self.session, "CoBuildHouse"))
            self.write("Client2", trip(257, ()))
            self.assertFalse(verify_building(self.session, "CoBuildHouse"))

    def test_module_fit_needs_swap_ground_and_attached_hotbar(self):
        states = SCENE + "GalaxyHaven placement tuning sample\n"
        states += "".join(f"building state rev={i} parts={i-int(i>3)} crc=a pose=b\n" for i in range(1,7))
        self.write("Server", states)
        with redirect_stdout(StringIO()):
            self.write("Client1", states + "NetworkModuleFit OK count=5 rev=6")
            self.assertFalse(verify_building(self.session, "ModuleFit"))
            self.write("Client1", states + "NetworkModuleFit OK count=5 rev=6 ground=bag attached=hotbar")
            self.assertTrue(verify_building(self.session, "ModuleFit"))
            self.write("Client1", states)
            self.assertFalse(verify_building(self.session, "ModuleFit"))

    def test_open_height_requires_two_real_trips(self):
        common = SCENE + "GalaxyHaven placement tuning sample\n"
        common += "".join(f"building state rev={i} parts=69 crc=a pose=b\n" for i in range(1, 35))
        self.write("Server", common)

        def visit(player):
            return common + "".join(
                f"NetworkOpenHeight walk player={player} step={i} position=x\n" for i in range(58)
            ) + f"NetworkOpenHeight trip player={player} levels=1..8..1 remote=8 pieces=69\n" + (
                f"NetworkOpenHeight OK player={player} revision=34\n")

        self.write("Client1", visit(256))
        with redirect_stdout(StringIO()):
            self.write("Client2", visit(257))
            self.assertTrue(verify_building(self.session, "OpenHeight"))
            for invalid in (visit(256), visit(257).replace("step=57", "step=56"),
                            visit(257).replace("remote=8", "remote=7")):
                self.write("Client2", invalid)
                self.assertFalse(verify_building(self.session, "OpenHeight"))

    def test_blueprint_handle_stays_private(self):
        handle, site = "a" * 32, "b" * 32
        self.write("Client1", f"NetworkBlueprint private handle={handle} site={site} digest=77")
        self.write("Client2", "")
        saved = []
        self.assertTrue(verify_blueprint(self.session, "BlueprintCapture", saved))
        self.assertEqual(saved, [handle, site, "77"])
        self.write("Client2", handle)
        with redirect_stdout(StringIO()):
            self.assertFalse(verify_blueprint(self.session, "BlueprintCapture", saved))
        self.assertEqual(saved, [handle, site, "77"])


if __name__ == "__main__":
    unittest.main()
