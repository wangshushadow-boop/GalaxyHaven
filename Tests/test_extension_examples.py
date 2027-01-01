"""扩展示例须保持可运行，复用物品引用检查和联机测试的实际数据。"""
import re
import unittest
from unittest.mock import patch

from journey_plan import select_cases
from test_item_definitions import DATA, ROOT, VARIANT, rows
from verify_journey import run_case, server_flags
from verify_planets import CASES


class ExtensionTest(unittest.TestCase):
    def extension(self, directory, table, number):
        base = DATA / table
        additions = rows(VARIANT.parent / directory / base.name)
        self.assertFalse({r["Id"] for r in additions} & {r["Id"] for r in rows(base)})
        row, = [r for r in additions if r["Id"] == number]
        self.assertEqual(row["Enabled"], "On")
        return row

    def test_passive(self):
        skill = self.extension("SkillVariant", "Combat/Skills.csv", "3093")
        self.assertEqual(skill["Behavior"], "TestPassive")
        self.assertGreater(int(skill["LearnPrice"]), 0)
        for key in ("CostId", "CooldownId", "DurationMs", "Speed"):
            self.assertEqual(skill[key], "0")

    def test_pack_recipe(self):
        recipe, = [r for r in rows(VARIANT / "Recipes.csv") if r["Id"] == "2073"]
        self.assertEqual((recipe["Enabled"], recipe["Kind"], recipe["Product"]), ("On", "Craft", "130"))
        inputs = [(r["Material"], r["Quantity"]) for r in rows(VARIANT / "RecipeInputs.csv") if r["OwnerId"] == "2073"]
        self.assertCountEqual(inputs, [("Fiber", "2"), ("Metal", "1")])

    def test_planet(self):
        # 与 A1 的对照场使用相同直径、地貌和种子。星位只由目录决定。
        planet, size, template, seed = CASES["a2"]
        self.assertEqual((planet, *CASES[str(size)]), ("A2", "A1", size, template, seed))
        config = (ROOT / "Config/DefaultGame.ini").read_text(encoding="utf-8-sig")
        self.assertNotIn('Id="H1"', config)
        self.assertNotIn('Role=TestHome', config)
        profile = (ROOT / "Config/TestHome.ini").read_text(encoding="utf-8-sig")
        self.assertIn('Id="H1",Role=TestHome,HomeSlot=1,Templates=("Home","Arid")', profile)
        policies = re.findall(r'^\+Policies=\(Key="(\w+)"', config, re.M)
        self.assertIn("Compact", policies)
        self.assertIn('+DirectoriesToAlwaysCook=(Path="/Game/GalaxyHaven/PlanetHosts/Live")', config)
        self.assertNotIn('+DirectoriesToAlwaysCook=(Path="/Game/GalaxyHaven/PlanetHosts")', config)
        homes = re.findall(r'^\+Planets=\(Id="(H\d+)",Role=Home,HomeSlot=(\d+),(.+)\)$', config, re.M)
        self.assertCountEqual([name for name, _, _ in homes], ["H2", "H3"])
        for name, slot, definition in homes:
            self.assertEqual(name, f"H{slot}")
            self.assertIn('Templates=("Home","Arid")', definition)
            self.assertIn('Streaming="Compact"', definition)
        sites = {}
        for name in ("A1", planet, "B1"):
            line, = re.findall(rf'^\+Planets=\(Id="{name}",(.+)\)$', config, re.M)
            sites[name] = dict(re.findall(r'(\w+)=\(?"?(\w+)', line))
            site = sites[name]
            self.assertLessEqual(int(site["MinDiameterM"]), size)
            self.assertLessEqual(size, int(site["MaxDiameterM"]))
            self.assertIn(site["Streaming"], policies)
            self.assertEqual(site["Templates"], "CopperHill" if name == "B1" else template)
        self.assertEqual({site["Streaming"] for site in sites.values()}, {"Wide"})
        self.assertNotIn("WildMonsterIds", sites["A1"])
        self.assertEqual((sites["A2"]["WildMonsterIds"], sites["B1"]["WildMonsterIds"]), ("6101", "6102"))
        templates = {r["TemplateId"]: r for r in rows(DATA / "World/PlanetTemplates.csv")}
        forest, hill = templates[template], templates[sites["B1"]["Templates"]]
        self.assertEqual(forest["MinCopper"], hill["MinCopper"])
        self.assertLess(int(forest["CopperMaxGrade"]), int(hill["CopperMaxGrade"]))
        self.assertLess(int(hill["CopperMaxGrade"]), 1200)
        local, = [r for r in rows(DATA / "Economy/Shops.csv") if r["Id"] == "1012"]
        self.assertEqual(tuple(local[k] for k in ("PlanetId", "Kind", "Item", "Quantity", "UnitPrice")),
                         ("A2", "Sell", "Stone", "2", "1"))
        with patch("verify_planets.run") as run:
            self.assertTrue(run_case("editor", "A2Restore", 7812))
            run.assert_called_once_with("editor", "a2", 7812, restore=True)

    def test_optional_gather(self):
        quest = self.extension("GatherQuest", "World/Quests.csv", "5291")
        self.assertEqual(tuple(quest[k] for k in ("Behavior", "MonsterId", "Material", "Target", "Reward")),
                         ("Gather", "0", "Metal", "5", "75"))
        for case in ("GatherQuest", "GatherOff"):
            self.assertEqual("-GHGatherQuest" in server_flags(case, "", None, False), case == "GatherQuest")

    def test_changed_rules(self):
        tools = ROOT.parent / "GameTools"
        for module, file in (("Economy", "trade"), ("Math", "grid"), ("Quest", "progress")):
            path = f"modules/{module.lower()}/src/{file}.cpp"
            with self.subTest(path=path), patch("journey_plan._changes",
                    side_effect=lambda repo, tag: {path} if repo == tools else set()):
                self.assertEqual(select_cases("extensions", 0, "base", ROOT, tools), [module])
                for level in (1, 2):
                    self.assertEqual(select_cases("extensions", level, "base", ROOT, tools),
                                     select_cases("extensions", level, None, ROOT, tools))
        with patch("journey_plan._changes", return_value=set()):
            for level in range(3):
                self.assertEqual(select_cases("extensions", level, "base", ROOT, tools), [])

    def test_suite(self):
        cases = select_cases("extensions", 2, None, ROOT, ROOT.parent / "GameTools")
        self.assertEqual(cases, ["SkillServer", "ItemServer", "QuestServer", "HubProtection", "SkillVariant",
                                 "CraftAndWear", "A2Restore", "GatherQuest", "GatherOff", "CharacterStore", "Freight",
                                 "AntiGravity", "ShipPilot", "FarmAuthority", "WorkTransfer", "RewardReconnect"])


if __name__ == "__main__":
    unittest.main()
