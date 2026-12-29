"""离线核对物品定义与各业务表的引用。UE 导入器负责校验行结构和烘焙资产。"""
import csv
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "GameData"
VARIANT = ROOT / "Tests/GameData/ItemVariant"


def rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream))


def default_rules():
    # UE 的 +Rules 项可重复，逐行保留才能发现重复编号和键。
    section = ""
    for line in (ROOT / "Config/DefaultGame.ini").read_text(encoding="utf-8-sig").splitlines():
        line = line.strip()
        if line.startswith("["):
            section = line
        if section == "[/Script/GalaxyHavenGameplay.GHItemRules]" and line.startswith("+Rules="):
            fields = line.removeprefix("+Rules=(").removesuffix(")").split(",")
            yield {name.strip(): value.strip().strip('"')
                   for name, value in (field.split("=", 1) for field in fields)}


class ItemDefinitionsTest(unittest.TestCase):
    def catalog(self, variant=False):
        items = rows(DATA / "Items/Items.csv")
        rules = list(default_rules())
        if variant:
            items += rows(VARIANT / "Items.csv")
            rules += rows(VARIANT / "Rules.csv")
        slots = {int(row["Id"]): row["Slot"] for row in items}
        self.assertEqual(len(slots), len(items), "Items 存在重复编号")
        self.assertTrue(all(0 <= item <= 255 for item in slots), "物品编号超出传输范围")
        by_key = {}
        seen, names = set(), set()
        for rule in rules:
            item, key = int(rule["Id"]), rule["Key"]
            self.assertIn(item, slots, key)
            self.assertNotIn(item, seen, key)
            seen.add(item)
            self.assertRegex(key, r"^[A-Za-z][A-Za-z0-9_]{0,63}$")
            self.assertNotIn(key.lower(), names)
            names.add(key.lower())
            flag = rule.get("bStackable", "false").lower()
            self.assertIn(flag, ("true", "false"), key)
            stackable = flag == "true"
            extra = int(rule.get("ExtraSlots", 0))
            self.assertNotEqual(slots[item], "Hand", key)
            self.assertEqual(stackable, slots[item] == "Bag", key)
            self.assertGreaterEqual(extra, 0, key)
            self.assertLessEqual(extra, 16 if slots[item] == "Pack" else 0, key)
            by_key[key] = (item, stackable, extra)
        required = {item for item, slot in slots.items() if slot in ("Bag", "Pack")}
        self.assertFalse(required - seen, f"材料或背包缺少规则 {required - seen}")
        return by_key, slots

    def check_references(self, catalog, slots, root, tables):
        for table, field in tables:
            for row in rows(root / (table + ".csv")):
                key = row[field]
                with self.subTest(table=table, row=row["Name"], key=key):
                    if key.isascii() and key.isdecimal():
                        item = int(key)
                        self.assertIn(item, slots)
                    else:
                        self.assertIn(key, catalog)
                        item = catalog[key][0]
                    craft = field == "Product" and row["Kind"] == "Craft"
                    self.assertNotEqual(slots[item], "Hand")
                    self.assertEqual(slots[item] == "Bag", not craft, "便携制作产出装备，其余引用材料")

    def test_item_references(self):
        catalog, slots = self.catalog()
        self.assertEqual(catalog["Wood"], (0, True, 0))
        self.assertEqual(catalog["Pack"], (28, False, 0))
        self.assertEqual(catalog["SurveyPack"], (34, False, 2))
        self.check_references(catalog, slots, DATA, (
            ("Economy/Shops", "Item"), ("Economy/Recipes", "Product"),
            ("Economy/RecipeInputs", "Material"), ("Building/FacilityCosts", "Material"),
            ("World/LootEntries", "Material")))

    def test_item_variant(self):
        catalog, slots = self.catalog(variant=True)
        self.assertEqual(catalog["PracticeHelmet"], (129, False, 0))
        self.assertEqual(catalog["TrailPack"], (130, False, 4))
        self.assertEqual(catalog["Fiber"], (131, True, 0))
        self.check_references(catalog, slots, VARIANT, (("Recipes", "Product"), ("RecipeInputs", "Material")))
        self.assertIn("130", {row["Product"] for row in rows(VARIANT / "Recipes.csv")})


if __name__ == "__main__":
    unittest.main()
