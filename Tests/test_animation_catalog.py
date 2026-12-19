"""离线核对动作清单，资源授权包和 UE 均可缺省。"""
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Scripts"))
import prepare_work_animations as animations


class AnimationCatalogTest(unittest.TestCase):
    def setUp(self):
        self.manifest = json.loads((ROOT / "Scripts/animations.json").read_text(encoding="utf-8"))

    def test_mapping(self):
        table = animations.mapping(self.manifest)
        self.assertEqual((ROOT / animations.MAPPING).read_text(encoding="utf-8"), table)
        self.assertEqual({c["id"] for c in self.manifest["clips"]},
                         {"Mine", "Pickup", "Place", "Carry", "Roll", "Strike1", "Strike2", "Strike3", "Heavy",
                          "HitFront", "HitBack", "HitLeft", "HitRight"})
        for clip in self.manifest["clips"]:
            self.assertNotIn(clip["sourcePack"], table)
            self.assertNotIn(clip["source"], table)
            self.assertEqual("/Game/" + clip["output"] in table, not clip.get("disabled"))
            self.assertTrue(clip["fallback"])

    def test_bake_report(self):
        report = ROOT / "Saved/Logs/GHAnimationBake.json"
        if not report.is_file():
            self.skipTest("本机尚未准备可选动作")
        rows = json.loads(report.read_text(encoding="utf-8"))
        for clip in self.manifest["clips"]:
            if clip["id"] not in rows:
                continue  # 允许仅安装一个来源包。
            with self.subTest(clip=clip["id"]):
                row = rows[clip["id"]]
                self.assertNotIn("error", row)
                self.assertEqual(row["asset_type"], clip["type"])
                self.assertLessEqual(row["root_cm"], .01)
                self.assertEqual({p for p in row["dependencies"] if p.startswith("/Game/")},
                                 {"/Game/" + self.manifest["targetSkeleton"]})
                if clip.get("disabled"):
                    self.assertEqual(row["disabled"], clip["disabled"])
                    continue
                self.assertTrue((ROOT / "Content" / (clip["output"] + ".uasset")).is_file())
                if clip["contact"] is not None:
                    hand = "hand_l" if clip["id"] == "Strike2" else "hand_r"
                    forward = row["forward_cm"][hand]
                    self.assertAlmostEqual(forward.index(max(forward)) / row["frames"], clip["contact"], places=5)

    def test_reject_bad_entries(self):
        clips = self.manifest["clips"]
        original = clips[0]
        for bad in (dict(type="Montage"), dict(id="Carry"), dict(output="../Content/Test"),
                    dict(mask="Missing"), dict(range=[1, 0]), dict(loop="false"), dict(contact=0),
                    dict(contact=1), dict(blendIn=-.1), dict(blendOut=1.1), dict(blendIn=.5, blendOut=.6),
                    dict(blendOut=True), dict(source="../Content/Mine"), dict(retarget="Direct")):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                clips[0] = {**original, **bad}
                animations.mapping(self.manifest)


if __name__ == "__main__":
    unittest.main()
