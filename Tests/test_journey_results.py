"""用小型日志验证联机验收的成功与拒绝路径，无需启动引擎。"""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import tempfile
import unittest

from journey_building import verify_blueprint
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
