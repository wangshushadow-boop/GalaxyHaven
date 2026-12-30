"""以正式数据试算首租路线。手动执行时间是假设，真实达成时长由专服记录。"""
import csv
import math
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]


def rows(path, key="Id"):
    with (ROOT / "GameData" / f"{path}.csv").open(encoding="utf-8-sig") as f:
        return {r[key]: r for r in csv.DictReader(f) if r.get("Enabled", "On") == "On"}


class EconomyTest(unittest.TestCase):
    def test_first_rent(self):
        settings = (ROOT / "Config/DefaultGame.ini").read_text(encoding="utf-8")
        goal = int(re.search(r"^FirstRentGoal=(\d+)$", settings, re.M)[1])
        params = rows("Tuning/Business", "Key")

        def value(key):
            return int(params[key]["Value"] if key in params else key)

        quests = rows("World/Quests")
        shops = rows("Economy/Shops", "Name")
        timber = rows("World/PlanetTemplates", "TemplateId")["Forest"]
        saw = rows("Economy/Recipes")["2001"]
        cost = rows("Economy/RecipeInputs", "Name")["SawPlank_Wood"]
        skill = rows("Combat/Skills")["3001"]
        freight = quests["5011"]
        self.assertEqual((freight["Origin"], freight["Destination"], freight["Material"]), ("A1", "B1", "Plank"))
        self.assertEqual((cost["Material"], saw["Station"], saw["Product"]), ("Wood", "Mill", "Plank"))

        def sale(name, units):
            offer = shops[name]
            self.assertEqual((offer["Kind"], offer["PlanetId"]), ("Sell", ""))
            batch = value(offer["Quantity"])
            return (units // batch) * batch * value(offer["UnitPrice"])

        cargo = value(freight["Target"])
        pay = value(freight["Reward"])
        retail = cargo * value(shops["BuySinglePlank"]["UnitPrice"])
        self.assertEqual((cargo, pay, pay - sale("SellPlank", cargo), pay - retail), (3, 24, 9, -3))

        # 不计开局赠送与掉落。C → A1 → C 交首航、学疾步，回 A1 采木制板，经 C 送至 B1，再讨伐。
        gather, craft, hunt = ("5010", "5012"), ("5014", "5015"), ("5001", "5013")
        for a, b in (gather, craft, hunt):
            self.assertEqual(quests[b]["Prerequisite"], a)
        self.assertGreaterEqual(value(quests["5010"]["Reward"]), value(skill["LearnPrice"]))
        trees = sum(math.ceil(value(quests[i]["Target"]) / int(timber["TreeWood"])) for i in gather)
        orders = sum(math.ceil(value(quests[i]["Target"]) / value(saw["Quantity"])) for i in craft)
        wood = trees * int(timber["TreeWood"]) - orders * value(cost["Quantity"])
        planks = orders * value(saw["Quantity"]) - cargo
        self.assertEqual((orders, orders * value(cost["Quantity"]), planks), (4, 8, 1))
        self.assertGreaterEqual(wood, 0)
        balance = sum(value(quests[i]["Reward"]) for i in (*gather, *craft, *hunt)) - value(skill["LearnPrice"])
        balance += pay + sale("SellPlank", planks) + sale("SellWood", wood)
        kills = sum(value(quests[i]["Target"]) for i in hunt)
        seconds = 5 * 30 + trees * 45 + kills * 90 + orders * value(saw["DurationMs"]) / 1000
        self.assertGreaterEqual(balance, goal)
        if __name__ == "__main__":
            print(f"按航班 30 秒/段，伐木 45 秒/棵，讨伐 90 秒/只，加工按配方估算。"
                  f"合计 {seconds:g} 秒，净得 {balance} 星币，首租目标 {goal} 星币。")


if __name__ == "__main__":
    unittest.main()
