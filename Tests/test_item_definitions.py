"""离线核对物品定义与各业务表的引用。UE 导入器负责校验行结构和烘焙资产。"""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_debug_catalog import ROOT, business_defaults, default_rules, ranged_bindings, read_rows as rows

DATA = ROOT / "GameData"
VARIANT = ROOT / "Tests/GameData/ItemVariant"


class ItemDefinitionsTest(unittest.TestCase):
    def test_progression_unlocks(self):
        quests = {r["Id"]: r for r in rows(DATA / "World/Quests.csv") if r["Enabled"] == "On"}
        skills = {r["Id"]: r for r in rows(DATA / "Combat/Skills.csv") if r["Enabled"] == "On"}
        recipes = {r["Id"]: r for r in rows(DATA / "Economy/Recipes.csv") if r["Enabled"] == "On"}
        for row in (*skills.values(), *recipes.values()):
            if row["RequiredQuest"] != "0":
                self.assertIn(row["RequiredQuest"], quests, row["Name"])
        for gate, route in (("3004", "Gather"), ("3005", "Defeat")):
            skill = skills[gate]
            goal = quests[skill["RequiredQuest"]]
            self.assertEqual((goal["Behavior"], quests[goal["Prerequisite"]]["Behavior"]), (route, route))
            self.assertGreaterEqual(int(goal["Reward"]), int(skill["LearnPrice"]))
            self.assertEqual(skill["Behavior"], "Dash")
            self.assertGreater(int(skill["Speed"]) * int(skill["DurationMs"]), 0)
        pack = recipes["2013"]
        goal = quests[pack["RequiredQuest"]]
        self.assertEqual((goal["Behavior"], goal["Material"]), ("Craft", "Plank"))
        self.assertEqual((pack["Kind"], pack["Station"]), ("Craft", "Portable"))
        rule = next(r for r in default_rules() if r["Key"] == pack["Product"])
        self.assertEqual(int(rule["ExtraSlots"]), 6)
        self.assertEqual(next(r for r in rows(DATA / "Items/Items.csv") if r["Id"] == rule["Id"])["bStarter"], "false")

    def test_first_voyage(self):
        starters = {r["Id"] for r in rows(DATA / "Items/Items.csv") if r["bStarter"] == "true"}
        self.assertTrue({"19", "40", "41"} <= starters)
        self.assertFalse({"140", "141", "142", "143", "144"} & starters)
        guide, = [r for r in rows(DATA / "World/Quests.csv") if r["Id"] == "5010"]
        self.assertEqual(tuple(guide[k] for k in ("Enabled", "Behavior", "Material", "Target", "Reward")),
                         ("On", "Gather", "Wood", "5", "10"))
        wood = {r["TemplateId"]: int(r["TreeWood"]) for r in rows(DATA / "World/PlanetTemplates.csv")}
        self.assertEqual((wood["Hub"], wood["Forest"], wood["CopperHill"]), (0, 5, 3))
        defaults = business_defaults()
        dash, = [r for r in rows(DATA / "Combat/Skills.csv") if r["Id"] == "3001"]
        sale, = [r for r in rows(DATA / "Economy/Shops.csv") if r["Id"] == "1002"]
        self.assertEqual((sale["Kind"], sale["Item"], sale["PlanetId"]), ("Sell", "Wood", ""))
        self.assertEqual(int(defaults[dash["LearnPrice"]]), int(guide["Reward"]))
        batch = int(defaults[sale["Quantity"]])
        self.assertEqual((5 + wood["Forest"] - batch, batch * int(defaults[sale["UnitPrice"]])), (8, 4))

    def catalog(self, items, rules):
        slots = {int(row["Id"]): row["Slot"] for row in items}
        guns = {int(row["Id"]) for row in items if row["Hand"] == "Firearm"}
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
            gun = item in guns
            self.assertEqual(slots[item] == "Hand", gun, key)
            style = rule.get("GunStyle", "None")
            self.assertTrue(style, key)
            self.assertEqual(style != "None", gun, key)
            heavy = rule.get("bHeavyHit", "false").lower()
            self.assertIn(heavy, ("true", "false") if gun else ("false",), key)
            self.assertEqual(stackable, slots[item] == "Bag", key)
            self.assertGreaterEqual(extra, 0, key)
            self.assertLessEqual(extra, 16 if slots[item] == "Pack" else 0, key)
            by_key[key] = (item, stackable, extra)
        required = guns | {item for item, slot in slots.items() if slot in ("Bag", "Pack")}
        self.assertFalse(required - seen, f"材料、背包或枪械缺少规则 {required - seen}")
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
        rules = list(default_rules())
        catalog, slots = self.catalog(rows(DATA / "Items/Items.csv"), rules)
        ranged_bindings(DATA / "Items", rules, business_defaults())
        self.check_references(catalog, slots, DATA, (
            ("Economy/Shops", "Item"), ("Economy/Recipes", "Product"),
            ("Economy/RecipeInputs", "Material"), ("Building/FacilityCosts", "Material"),
            ("World/LootEntries", "Material")))

    def test_scout_shares_style_only(self):
        rules = rows(VARIANT / "Rules.csv")
        by_key = {r["Key"]: r for r in rules}
        scout = by_key["Scout"]
        self.assertEqual((scout["Id"], scout["GunStyle"]), ("177", "Rifle"))
        self.assertEqual(scout["GunStyle"], by_key["Rifle"]["GunStyle"])
        bound = ranged_bindings(VARIANT, rules, business_defaults())
        self.assertIn("Rifle.Damage", bound)
        self.assertFalse(any(key.startswith("Scout.") for key in bound))
        profile = next(r for r in rows(VARIANT / "RangedWeapons.csv") if r["ItemId"] == scout["Id"])
        self.assertEqual((profile["Damage"], profile["Capacity"]), ("13", "17"))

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
