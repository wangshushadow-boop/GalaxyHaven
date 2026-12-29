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
            return catalog.read_rows(folder / (name + ".csv"))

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

    def test_ranged_bindings_follow_hand_and_rule_key(self):
        folder = self.root / "GameData/Items"
        folder.mkdir()
        (folder / "Items.csv").write_text("Id,Hand\n175,Bow\n176,Firearm\n177,Firearm\n178,Sword\n", encoding="utf-8")
        config = self.root / "Config"
        config.mkdir()
        (config / "DefaultGame.ini").write_text(
            '[/Script/GalaxyHavenGameplay.GHItemRules]\n'
            '+Rules=(Id=176,Key="Pistol",GunStyle=Rifle)\n'
            '+Rules=(Id=177,Key="Scout",GunStyle=Rifle)\n', encoding="utf-8")
        rows = folder / "RangedWeapons.csv"
        data = ("ItemId,Damage,ReloadMs,Wood\n175,Bow.Power,-,Bow.Wood\n"
                "176,Pistol.Damage,Pistol.ReloadMs,-\n177,13,1850,-\n")
        defaults = {"Bow.Power": "20", "Bow.Wood": "1", "Pistol.Damage": "18", "Pistol.ReloadMs": "2200"}
        with patch.object(catalog, "ROOT", self.root), patch.object(
                catalog, "BUSINESS_FIELDS", {"Items/RangedWeapons": ("Damage", "ReloadMs", "Wood")}):
            rows.write_text(data, encoding="utf-8")
            self.assertEqual(catalog.check_references(defaults), defaults.keys())
            for old, bad in (("Bow.Wood", "-"), ("-,Bow.Wood", "0,Bow.Wood"),
                             ("Pistol.Damage", "18"), ("Pistol.Damage", "Pistol.ReloadMs"),
                             ("Pistol.ReloadMs", "-"), ("13", "-"), ("13", "13.5"), ("13", "1001"),
                             ("13", "Pistol.Damage"), ("1850,-", "1850,1"), ("177", "178"),
                             ("177", "176"), ("177,13,1850,-", "")):
                rows.write_text(data.replace(old, bad), encoding="utf-8")
                with self.subTest(old=old, bad=bad), self.assertRaisesRegex(AssertionError, "RangedWeapons.csv"):
                    catalog.check_references(defaults)

    def test_firearm_consumers_follow_ranged_bindings(self):
        business = catalog.business_defaults()
        guns = [row for row in catalog.generate(business)["parameters"]
                if row["domain"] == "Firearms" and row["key"] in business]
        self.assertTrue(guns)
        for row in guns:
            self.assertIn("GalaxyHavenGameplay/Private/Combat/GHRangedWeapons.cpp", row["consumers"], row["key"])

    def test_gun_constants_cannot_shadow_other_domains(self):
        (self.root / "Items.csv").write_text("Id,Hand\n179,Firearm\n", encoding="utf-8")
        (self.root / "RangedWeapons.csv").write_text("ItemId,IntervalMs\n179,140.5\n", encoding="utf-8")
        with patch.object(catalog, "BUSINESS_FIELDS", {"Items/RangedWeapons": ("IntervalMs",)}):
            self.assertFalse(catalog.ranged_bindings(self.root, [dict(Id="179", Key="Scout")], {}))
            with self.assertRaisesRegex(AssertionError, r"Bow\.IntervalMs"):
                catalog.ranged_bindings(self.root, [dict(Id="179", Key="Bow")], {})

    def test_business_formats_and_range(self):
        for key, value in (("Training.MaxHealth", "1.5"), ("Training.MaxHealth", "-1"),
                           ("Dash.SpeedCmS", "1e3"), ("Dash.SpeedCmS", "nan")):
            with self.subTest(key=key, value=value), self.assertRaisesRegex(AssertionError, key):
                catalog.generate({**catalog.business_defaults(), key: value})


if __name__ == "__main__":
    unittest.main()
