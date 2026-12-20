"""离线验证业务键覆盖检查，不改动项目表格与索引。"""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_debug_catalog as catalog


class DebugCatalogTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.table = self.root / "GameData/World/Monsters.csv"
        self.table.parent.mkdir(parents=True)
        self.keys = {"Training.MaxHealth": "120"}

    def check_health(self, rows):
        self.table.write_text("Name,Label,Health,Comment\n" + rows, encoding="utf-8-sig")
        with patch.object(catalog, "ROOT", self.root), patch.object(
                catalog, "BUSINESS_FIELDS", {"World/Monsters": ("Health",)}):
            catalog.check_references(self.keys)

    def test_shared_key_and_literal(self):
        self.check_health("A,甲,Training.MaxHealth,\nB,乙,Training.MaxHealth,\nC,丙,180,Camera.BaseFovDeg\n")

    def test_text_is_not_a_binding(self):
        with self.assertRaisesRegex(AssertionError, "没有业务表引用.*Training.MaxHealth"):
            self.check_health("A,Training.MaxHealth,180,Training.MaxHealth\n")

    def test_reject_unknown_setting_or_blank(self):
        for value in ("Training.Typo", "Camera.BaseFovDeg", ""):
            with self.subTest(value=value), self.assertRaisesRegex(AssertionError, "Monsters.csv 第 3 行 Health"):
                self.check_health(f"A,甲,Training.MaxHealth,\nB,乙,{value},\n")

    def test_duplicate_business_key(self):
        table = self.root / "GameData/Tuning/Business.csv"
        table.parent.mkdir()
        table.write_text("Name,Key,Value,Comment\nA,Training.MaxHealth,120,\nB,Training.MaxHealth,140,\n",
                         encoding="utf-8")
        with patch.object(catalog, "ROOT", self.root), self.assertRaisesRegex(AssertionError, "重复"):
            catalog.business_defaults()

    def test_ranged_placeholders_are_limited_to_the_weapon_type(self):
        folder = self.root / "GameData/Items"
        folder.mkdir()
        rows = folder / "RangedWeapons.csv"
        with patch.object(catalog, "ROOT", self.root), patch.object(
                catalog, "BUSINESS_FIELDS", {"Items/RangedWeapons": ("Damage", "ReloadMs", "Wood")}):
            header = "ItemId,Damage,ReloadMs,Wood\n"
            rows.write_text(header + "41,Bow.Power,-,1\n142,18,2200,-\n", encoding="utf-8")
            catalog.check_references({"Bow.Power": "20"})
            for bad in ("41,20,-,-", "142,18,-,-", "142,-,2200,-"):
                rows.write_text(header + bad + "\n", encoding="utf-8")
                with self.assertRaisesRegex(AssertionError, "RangedWeapons.csv"):
                    catalog.check_references({})

    def test_business_formats_and_range(self):
        for key, value in (("Training.MaxHealth", "1.5"), ("Training.MaxHealth", "-1"),
                           ("Dash.SpeedCmS", "1e3"), ("Dash.SpeedCmS", "nan")):
            with self.subTest(key=key, value=value), self.assertRaisesRegex(AssertionError, key):
                catalog.generate({**catalog.business_defaults(), key: value})


if __name__ == "__main__":
    unittest.main()
