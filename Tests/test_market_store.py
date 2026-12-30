"""执行专服真实 SQL，验证挂单、成交、退货、区域收购与角色写入不可分割。"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import csv
from pathlib import Path
import re
import sqlite3

from test_home_store import SQLiteStoreCase, sql


class MarketStoreTest(SQLiteStoreCase):
    def setUp(self):
        super().setUp()
        self.db.execute(sql("CREATE TABLE IF NOT EXISTS Market"))
        for index in ("OpenLots", "VisibleLots", "RegionSales"):
            self.db.execute(sql("CREATE INDEX IF NOT EXISTS " + index))
        insert = "INSERT INTO Market(seller,revision,product,quantity,price,created,expires"
        self.listing = sql(insert + ")")
        self.region = sql(insert + ",region")
        self.buy = sql("UPDATE Market SET buyer")
        self.claim = sql("UPDATE Market SET settled")
        select = "SELECT id,product,quantity,price,expires,seller=?1,buyer IS NOT NULL FROM Market WHERE id"
        self.read = sql(select + " IN")
        self.lot = sql(select + "=")
        self.sold = sql("SELECT COALESCE(SUM(quantity)")

    def test_production_and_market_catalogs(self):
        root = Path(__file__).resolve().parents[1]
        def table(name):
            with (root / "GameData" / name).open(encoding="utf-8-sig") as stream:
                return list(csv.DictReader(stream))

        rules = (root / "Config/DefaultGame.ini").read_text(encoding="utf-8")
        materials = dict(re.findall(r'Rules=\(Id=(\d+),Key="(\w+)",bStackable=True\)', rules))
        items = {row["Id"] for row in table("Items/Items.csv")}
        crops = {"Grain", "Egg", "Flour"}
        self.assertTrue(crops | {"Seed"} <= {key for i, key in materials.items() if i in items})
        shops = [row for row in table("Economy/Shops.csv") if row["Enabled"] == "On"]
        self.assertTrue(any(row["Item"] == "Seed" and row["Kind"] == "Buy" for row in shops))
        self.assertFalse(any(row["Item"] in crops and row["Kind"] == "Sell" for row in shops))
        inputs = table("Economy/RecipeInputs.csv")
        mill = next(row for row in table("Economy/Recipes.csv") if row["Product"] == "Flour")
        self.assertEqual((mill["Enabled"], mill["Station"], mill["Quantity"]), ("On", "Mill", "1"))
        self.assertEqual([(r["Material"], r["Quantity"]) for r in inputs if r["OwnerId"] == mill["Id"]],
                         [("Grain", "2")])
        quotes = re.findall(r'RegionalDemand=\(PlanetId="(\w+)",Item="(\w+)",UnitPrice=(\d+)\)', rules)
        for key in crops:
            offers = [(planet, int(price)) for planet, item, price in quotes if item == key]
            self.assertCountEqual([planet for planet, _ in offers], ["C", "A1", "A2", "B1"])
            self.assertGreater(len({price for _, price in offers}), 1)
            self.assertTrue(all(price >= 3 for _, price in offers))

    def post(self, rev=1, payload=b"escrow", owner="a", now=1):
        fields = (owner, rev, 148, 4, 3, now, now + 86400, 8, 64)
        return self.apply(self.db, self.listing, fields, owner, payload)

    def test_lookup_and_refresh_use_indexes(self):
        # 区域销售与玩家订单共表，已结历史增长不应放大查单、刷新和挂单成本。
        def plan(stmt, fields):
            rows = self.db.execute("EXPLAIN QUERY PLAN " + stmt, fields)
            details = " ".join(row[-1] for row in rows)
            self.assertNotIn("SCAN Market", details)
            return details

        view = plan(self.read, ("a", 2))
        self.assertIn("OpenLots", view)
        self.assertIn("VisibleLots", view)
        self.assertIn("PRIMARY KEY", plan(self.lot, ("a", 1)))
        self.assertIn("RegionSales", plan(self.sold, ("C", 3600, 148)))
        plan(self.listing, ("a", 1, 148, 4, 3, 1, 86401, 8, 64))
        plan(self.region, ("a", 1, 148, 1, 3, 1, 3600, "C", 0, 60))
        self.assertTrue(self.post())
        self.assertTrue(self.post(owner="b"))
        own, other = self.db.execute(self.read, ("a", 2)).fetchall()
        self.assertEqual(self.db.execute(self.lot, ("a", 1)).fetchone(), own)
        self.assertEqual(self.db.execute(self.lot, ("a", 2)).fetchone(), other)
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 2, 0, 0), "a", b"queued"))
        self.assertIsNone(self.db.execute(self.lot, ("a", 1)).fetchone())
        self.assertEqual(self.db.execute(self.read, ("a", 2)).fetchall(), [other])

    def test_single_purchase_and_claim_after_restart(self):
        self.assertTrue(self.post())
        self.assertFalse(self.apply(self.db, self.buy, (1, "a", 2), "a", b"self"))

        def buy(name):
            with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
                return self.apply(db, self.buy, (1, name, 2), name, b"grain+4 balance-12")

        with ThreadPoolExecutor(2) as pool:
            self.assertEqual(sum(pool.map(buy, ("b", "c"))), 1)
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute(self.read, ("b", 3)).fetchall(), [])
            self.assertEqual(db.execute(self.read, ("a", 3)).fetchall(), [(1, 148, 4, 3, 86401, 1, 1)])
            self.assertFalse(self.apply(db, self.claim, (1, "a", 4, 0, 0), "a", b"stale cancel"))
            self.assertFalse(self.apply(db, self.claim, (1, "b", 4, 1, 1), "b", b"steal"))
            self.assertTrue(self.apply(db, self.claim, (1, "a", 86402, 1, 1), "a", b"balance+12"))
            self.assertFalse(self.apply(db, self.claim, (1, "a", 86403, 1, 1), "a", b"duplicate"))
            self.assertEqual(db.execute(self.read, ("a", 86404)).fetchall(), [])
            self.assertCountEqual([p for p, in db.execute("SELECT data FROM Characters")],
                                  [b"balance+12", b"grain+4 balance-12"])
            self.assertEqual(db.execute("SELECT quantity*price,sold,settled FROM Market").fetchone(), (12, 2, 86402))

    def test_rollback_and_expiry(self):
        with self.assertRaises(sqlite3.IntegrityError):
            self.post(payload=None)
        self.assertTrue(self.post())
        with self.assertRaises(sqlite3.IntegrityError):
            self.post(payload=b"replay")
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.buy, (1, "b", 2), "b", None)
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.claim, (1, "a", 2, 0, 0), "a", None)
        self.assertFalse(self.apply(self.db, self.claim, (1, "a", 86400, 0, 1), "a", b"early"))
        self.assertEqual(len(self.db.execute(self.read, ("b", 86400)).fetchall()), 1)
        self.assertEqual(self.db.execute(self.read, ("b", 86401)).fetchall(), [])
        self.assertFalse(self.apply(self.db, self.buy, (1, "b", 86401), "b", b"expired"))
        self.assertEqual(self.db.execute("SELECT data FROM Characters").fetchall(), [(b"escrow",)])
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 86401, 0, 1), "a", b"returned"))
        self.assertFalse(self.apply(self.db, self.claim, (1, "a", 86402, 0, 1), "a", b"duplicate"))

    def test_limits_and_cancel(self):
        for rev in range(1, 9):
            for owner in "abcdefgh":
                self.assertTrue(self.post(rev, owner=owner))
        self.assertFalse(self.post(9))
        self.assertFalse(self.post(owner="i"))
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 2, 0, 0), "a", b"cancelled"))
        self.assertFalse(self.apply(self.db, self.claim, (1, "a", 3, 0, 0), "a", b"refund twice"))
        self.assertFalse(self.apply(self.db, self.buy, (1, "b", 3), "b", b"late"))
        self.assertTrue(self.post(9, now=3))
        self.assertTrue(self.post(owner="i", now=86401))
        self.assertFalse(self.post(10, now=86401))  # 到期未领仍占卖家额度

    def test_shared_quota_and_price_expiry(self):
        def sell(rev, amount, used, now=12, payload=b"paid", owner="a", planet="C"):
            fields = (owner, rev, 149, amount, 5 - used // 20, now, 3600, planet, used, 60)
            return self.apply(self.db, self.region, fields, owner, payload)

        with self.assertRaises(sqlite3.IntegrityError):
            sell(1, 1, 0, payload=None)
        self.assertFalse(sell(1, 20, 0))  # 不允许用首份高价绕过按份报价
        self.assertTrue(sell(1, 1, 0))
        self.assertFalse(sell(1, 1, 0, owner="b"))
        for used in range(1, 59):
            self.assertTrue(sell(used + 1, 1, used, owner="b"))
        self.assertFalse(sell(60, 1, 59, now=3600))
        self.assertTrue(sell(60, 1, 59))
        self.assertFalse(sell(61, 1, 60))
        self.assertTrue(sell(61, 1, 0, planet="A1"))
        self.assertEqual(self.db.execute("SELECT SUM(quantity*price) FROM Market WHERE region='C'").fetchone(), (240,))
        self.assertEqual(self.db.execute(self.read, ("a", 18)).fetchall(), [])
        for key, amount in [(("C", 3600, 149), 60), (("A1", 3600, 149), 1),
                            (("C", 7200, 149), 0), (("C", 3600, 148), 0)]:
            self.assertEqual(self.db.execute(self.sold, key).fetchone(), (amount,))
