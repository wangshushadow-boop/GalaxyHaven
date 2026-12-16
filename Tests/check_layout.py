"""无需 UE 即可检查模块、构建目标和依赖锁的基本一致性。"""
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Source"


class LayoutTest(unittest.TestCase):
    def test_modules(self):
        project = json.loads((ROOT / "GalaxyHaven.uproject").read_text())
        modules = {m["Name"]: m for m in project["Modules"]}
        shared = {"GalaxyHaven", "GalaxyHavenGameplay"}
        client, server = "GalaxyHavenClient", "GalaxyHavenServer"
        self.assertEqual(set(modules), shared | {client, server})
        for name in modules:
            self.assertTrue((SOURCE / name / (name + ".Build.cs")).is_file())
        for kind in ("Client", "Server", "Editor", "Game"):
            expected = shared | ({client} if kind == "Client" else
                                 {server} if kind == "Server" else {server, client})
            enabled = {n for n, m in modules.items() if kind in m.get("TargetAllowList", [kind])}
            self.assertEqual(enabled, expected)
            suffix = "" if kind == "Game" else kind
            rules = (SOURCE / f"GalaxyHaven{suffix}.Target.cs").read_text()
            self.assertIn("TargetType." + kind + ";", rules)
            self.assertEqual(set(re.findall(r'"(GalaxyHaven\w*)"', rules)), expected)

    def test_dependencies(self):
        config = json.loads((ROOT / "dependencies.yaml").read_text())
        self.assertRegex(config["gametools"]["revision"], r"^[a-f0-9]{40}$")
        self.assertEqual(config["gametools"]["build_type"], "static")
        self.assertEqual(config["gametools"]["path"], "../GameTools")
        self.assertEqual(config["unreal"]["path"], "../UnrealEngine")
        self.assertFalse((ROOT / ".gitmodules").exists())
        self.assertTrue((SOURCE / "ThirdParty/GameTools/GameTools.Build.cs").is_file())


if __name__ == "__main__":
    unittest.main()
