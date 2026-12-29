"""离线验证业务键覆盖检查，不改动项目表格与索引。"""
import csv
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

    def test_offer_configuration(self):
        # 同一材料可同时拥有独立的买价、卖价和投入数量，不占用编译期参数。
        folder = self.root / "Config"
        folder.mkdir()
        (folder / "DefaultGame.ini").write_text(
            '[/Script/GalaxyHavenGameplay.GHOfferTuning]\n'
            '+Bindings=(Key="Fiber.Sell",Field=SellPrice,Material="Fiber",Label="纤维售价")\n'
            '+Bindings=(Key="Fiber.Buy",Field=BuyPrice,Material="Fiber",Label="纤维买价")\n'
            '+Bindings=(Key="Fiber.Cost",Field=CraftInput,Material="Fiber",Label="纤维用量")\n', encoding="utf-8")
        with patch.object(catalog, "ROOT", self.root):
            bindings = list(catalog.offer_bindings())
        values = {"Fiber.Sell": "1", "Fiber.Buy": "3", "Fiber.Cost": "2"}
        rows = list(catalog.offer_definitions(bindings, values))
        self.assertFalse(values)
        self.assertEqual([(r["key"], r["domain"]) for r in rows],
                         [("Fiber.Buy", "Economy"), ("Fiber.Cost", "Crafting"), ("Fiber.Sell", "Economy")])

    def test_bad_offer_binding(self):
        binding = dict(Key="New.Time", Field="WorkDuration", Material="Fiber", Label="加工时长")
        for field, value in (("Key", "12"), ("Field", "Any"), ("Material", ""), ("Label", "")):
            with self.subTest(field=field), self.assertRaises(AssertionError):
                row = {**binding, field: value}
                list(catalog.offer_definitions([row], {row["Key"]: "10"}))
        for value in ("9", "600001", "10.5"):
            with self.subTest(value=value), self.assertRaises(AssertionError):
                list(catalog.offer_definitions([binding], {"New.Time": value}))
        with self.assertRaises(AssertionError):
            list(catalog.offer_definitions([binding, binding], {"New.Time": "10"}))

    def test_item_fixture_has_independent_prices(self):
        folder = catalog.ROOT / "Tests/GameData/ItemVariant"

        def read(name):
            with (folder / (name + ".csv")).open(encoding="utf-8-sig", newline="") as stream:
                return list(csv.DictReader(stream))

        defaults = {r["Key"]: r["Value"] for r in read("Business")}
        rows = list(catalog.offer_definitions(read("OfferBindings"), defaults))
        self.assertFalse(defaults)
        self.assertEqual({r["key"] for r in rows},
                         {r[field] for table, fields in catalog.BUSINESS_FIELDS.items()
                          if table.startswith(("Building/", "Economy/"))
                          for r in read(table.split("/")[-1]) for field in fields
                          if r[field] != "-" and not r[field].isdigit()})
        price = next(r for r in rows if r["key"] == "Economy.BuyFiberPrice")
        self.assertEqual((price["material"], price["offerField"]), ("Fiber", "BuyPrice"))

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
