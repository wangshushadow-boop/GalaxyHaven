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
    def catalog(self, items, rules):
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
        self.assertLessEqual(sum(slot == "Bag" for slot in slots.values()), 16, "材料超过库存上限")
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
        catalog, slots = self.catalog(rows(DATA / "Items/Items.csv"), default_rules())
        self.check_references(catalog, slots, DATA, (
            ("Economy/Shops", "Item"), ("Economy/Recipes", "Product"),
            ("Economy/RecipeInputs", "Material"), ("Building/FacilityCosts", "Material"),
            ("World/LootEntries", "Material")))

    def test_item_variant(self):
        # 测试目录完全独立，正式目录可使用相同编号、键和容量，也可用满材料名额。
        catalog, slots = self.catalog(rows(VARIANT / "Items.csv"), rows(VARIANT / "Rules.csv"))
        for key, slot in (("PracticeHelmet", "Helmet"), ("TrailPack", "Pack"), ("Fiber", "Bag")):
            self.assertEqual(slots[catalog[key][0]], slot)
        pack, _, bonus = catalog["TrailPack"]
        self.assertGreater(bonus, catalog["SurveyPack"][2])
        self.assertGreater(catalog["SurveyPack"][2], 0)
        self.check_references(catalog, slots, VARIANT, (
            ("Shops", "Item"), ("Recipes", "Product"), ("RecipeInputs", "Material"),
            ("FacilityCosts", "Material"), ("LootEntries", "Material"), ("OfferBindings", "Material")))
        shops = {r["Id"]: r for r in rows(VARIANT / "Shops.csv")}
        recipes = {r["Id"]: r for r in rows(VARIANT / "Recipes.csv")}
        fiber = shops["2073"]
        self.assertEqual((fiber["Kind"], fiber["Item"], fiber["UnitPrice"]),
                         ("Buy", "Fiber", "Economy.BuyFiberPrice"))
        bindings = {r["Key"]: r for r in rows(VARIANT / "OfferBindings.csv")}
        defaults = {r["Key"]: r["Value"] for r in rows(VARIANT / "Business.csv")}
        binding = bindings[fiber["UnitPrice"]]
        self.assertEqual((binding["Field"], binding["Material"], defaults[binding["Key"]]),
                         ("BuyPrice", fiber["Item"], "1"))
        self.assertEqual(recipes["2073"]["Product"], str(pack), "测试商品和配方必须同号")
        self.assertEqual(recipes["2074"]["Product"], "Fiber")
        self.assertTrue(any(cost["OwnerId"] == "2073" and cost["Material"] == "Fiber" and
                            int(cost["Quantity"]) == int(fiber["Quantity"])
                            for cost in rows(VARIANT / "RecipeInputs.csv")))
        self.assertTrue(any(r["Material"] == "Fiber" for r in rows(VARIANT / "FacilityCosts.csv")))
        self.assertTrue(any(r["Material"] == "Fiber" for r in rows(VARIANT / "LootEntries.csv")))
        for child, field, parent in (("RecipeInputs", "OwnerId", "Recipes"),
                                     ("FacilityCosts", "OwnerId", "Facilities"),
                                     ("LootEntries", "TableId", "LootTables"),
                                     ("Monsters", "TableId", "LootTables"),
                                     ("Quests", "MonsterId", "Monsters")):
            required = {r[field] for r in rows(VARIANT / (child + ".csv"))}
            available = {r["Id"] for r in rows(VARIANT / (parent + ".csv"))}
            self.assertFalse(required - available, f"{child} 缺少对应的 {parent} 行")


if __name__ == "__main__":
    unittest.main()
