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
        for index in ("SellerOrders", "VisibleLots", "RegionSales", "BuyerOrders"):
            self.db.execute(sql("CREATE INDEX IF NOT EXISTS " + index))
        insert = "INSERT INTO Market(seller,revision,product,quantity,price,created,expires"
        self.listing = sql(insert + ",origin")
        self.region = sql(insert + ",region")
        self.buy = sql("UPDATE Market SET buyer=?2,sold=?3 WHERE")
        self.ship = sql("UPDATE Market SET buyer=?2,sold=?3,destination")
        self.expire = sql("UPDATE Market SET expired=1 WHERE expired=0 AND buyer IS NULL AND settled IS NULL AND expires")
        self.arrivals = sql("UPDATE Market SET arrived")
        self.receive = sql("UPDATE Market SET received")
        self.claim = sql("UPDATE Market SET settled")
        self.pickup = sql("UPDATE Market SET pending")
        select = sql("SELECT id,product,quantity,price,expires")
        self.read = select + sql("id IN (SELECT id FROM Market")
        self.lot = select + sql("id=?2 AND ((settled")
        self.sold = sql("SELECT COALESCE(SUM(quantity)")

    def test_incompatible_market_refuses_station_orders(self):
        with closing(sqlite3.connect(":memory:")) as db:
            db.execute("CREATE TABLE Market(id INTEGER PRIMARY KEY,seller TEXT,buyer TEXT,settled INTEGER,due INTEGER,received INTEGER)")
            db.execute(sql("CREATE TABLE IF NOT EXISTS Market"))
            for index in ("SellerOrders", "BuyerOrders"):
                with self.assertRaisesRegex(sqlite3.OperationalError, "pending"):
                    db.execute(sql("CREATE INDEX IF NOT EXISTS " + index))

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
        fields = (owner, rev, 148, 4, 3, now, now + 86400, 8, 64, "A1")
        return self.apply(self.db, self.listing, fields, owner, payload)

    def test_lookup_and_refresh_use_indexes(self):
        # 区域销售与玩家订单共表，已结历史增长不应放大查单、刷新和挂单成本。
        def plan(stmt, fields):
            rows = self.db.execute("EXPLAIN QUERY PLAN " + stmt, fields)
            details = " ".join(row[-1] for row in rows)
            self.assertNotIn("SCAN Market", details)
            return details

        view = plan(self.read, ("a", 2))
        self.assertIn("SellerOrders", view)
        self.assertIn("VisibleLots", view)
        self.assertIn("BuyerOrders", view)
        self.assertIn("VisibleLots", plan(self.expire, (2,)))
        self.assertIn("BuyerOrders", plan(self.arrivals, ("b", 32)))
        self.assertIn("BuyerOrders", plan(self.ship, (1, "b", 2, "C", 3, 30, 8)))
        self.assertIn("PRIMARY KEY", plan(self.lot, ("a", 1)))
        self.assertIn("RegionSales", plan(self.sold, ("C", 3600, 148)))
        plan(self.listing, ("a", 1, 148, 4, 3, 1, 86401, 8, 64, "A1"))
        plan(self.region, ("a", 1, 148, 1, 3, 1, 3600, "C", 0, 60))
        self.assertTrue(self.post())
        self.assertTrue(self.post(owner="b"))
        own, other = self.db.execute(self.read, ("a", 2)).fetchall()
        self.assertEqual(self.db.execute(self.lot, ("a", 1)).fetchone(), own)
        self.assertEqual(self.db.execute(self.lot, ("a", 2)).fetchone(), other)
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 2, 0, 0, 0), "a", b"returned"))
        self.assertIsNone(self.db.execute(self.lot, ("a", 1)).fetchone())
        self.assertEqual(self.db.execute(self.read, ("a", 2)).fetchall(), [other])

    def test_single_purchase_and_claim_after_restart(self):
        self.assertTrue(self.post())
        self.assertFalse(self.apply(self.db, self.buy, (1, "a", 2, "A1"), "a", b"self"))
        self.assertFalse(self.apply(self.db, self.buy, (1, "b", 2, "B1"), "b", b"teleport"))

        def buy(name):
            with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
                return self.apply(db, self.buy, (1, name, 2, "A1"), name, b"grain+4 balance-12")

        with ThreadPoolExecutor(2) as pool:
            self.assertEqual(sum(pool.map(buy, ("b", "c"))), 1)
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute(self.read, ("b", 3)).fetchall(), [])
            self.assertEqual(db.execute(self.read, ("a", 3)).fetchall(),
                             [(1, 148, 4, 3, 86401, 1, 1, "A1", "", 0, 0, 0, 0, 0)])
            self.assertFalse(self.apply(db, self.claim, (1, "a", 4, 0, 0, 0), "a", b"stale cancel"))
            self.assertFalse(self.apply(db, self.claim, (1, "b", 4, 1, 1, 0), "b", b"steal"))
            self.assertTrue(self.apply(db, self.claim, (1, "a", 86402, 1, 1, 0), "a", b"balance+12"))
            self.assertFalse(self.apply(db, self.claim, (1, "a", 86403, 1, 1, 0), "a", b"duplicate"))
            self.assertEqual(db.execute(self.read, ("a", 86404)).fetchall(), [])
            self.assertCountEqual([p for p, in db.execute("SELECT data FROM Characters")],
                                  [b"balance+12", b"grain+4 balance-12"])
            self.assertEqual(db.execute("SELECT quantity*price,sold,settled FROM Market").fetchone(), (12, 2, 86402))

    def test_shipping_survives_settlement_restart_and_clock_rollback(self):
        self.assertTrue(self.post())
        ship = (1, "b", 2, "B1", 5, 60, 8)
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.ship, ship, "b", None)
        self.assertIsNone(self.db.execute("SELECT buyer FROM Market").fetchone()[0])
        self.assertTrue(self.apply(self.db, self.ship, ship, "b", b"balance-17"))
        self.assertFalse(self.apply(self.db, self.ship, ship, "b", b"charged twice"))
        self.assertFalse(self.apply(self.db, self.buy, (1, "c", 3, "A1"), "c", b"double sale"))
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 3, 1, 1, 0), "a", b"balance+12"))
        self.db.close()
        with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
            for actor in ("a", "c"):
                self.assertIsNone(db.execute(self.lot, (actor, 1)).fetchone())
                self.assertFalse(self.apply(db, self.receive, (1, actor, 62, 0), actor, b"stolen"))
            db.execute(self.arrivals, ("b", 61))
            row = db.execute(self.lot, ("b", 1)).fetchone()
            self.assertEqual(row, (1, 148, 4, 3, 86401, 0, 1, "A1", "B1", 5, 62, 0, 0, 0))
            self.assertEqual(db.execute(self.read, ("b", 61)).fetchall(), [row])
            self.assertFalse(self.apply(db, self.receive, (1, "b", 61, 0), "b", b"early"))
            # 已过预计到站时间仍须先落库确认，失败时不得开放签收。
            self.assertFalse(self.apply(db, self.receive, (1, "b", 63, 0), "b", b"unconfirmed"))
            db.execute("BEGIN")
            db.execute(self.arrivals, ("b", 62))
            db.rollback()
            self.assertFalse(self.apply(db, self.receive, (1, "b", 62, 0), "b", b"rollback"))
            db.execute(self.arrivals, ("b", 62))
            self.assertEqual(db.execute(self.lot, ("b", 1)).fetchone()[-3], 1)
            with self.assertRaises(sqlite3.IntegrityError):
                self.apply(db, self.receive, (1, "b", 62, 0), "b", None)
            self.assertEqual(db.execute("SELECT data FROM Characters WHERE name='b'").fetchone(), (b"balance-17",))

        def receive(_):
            with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
                return self.apply(db, self.receive, (1, "b", 55, 0), "b", b"bag+4")

        with ThreadPoolExecutor(2) as pool:
            self.assertEqual(sum(pool.map(receive, range(2))), 1)
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute(self.read, ("b", 90)).fetchall(), [])
            self.assertEqual(db.execute("SELECT settled,received FROM Market").fetchone(), (3, 55))

    def test_shipping_limit_and_receipt_before_seller_claim(self):
        for rev in range(1, 9):
            self.assertTrue(self.post(rev))
            self.assertTrue(self.apply(self.db, self.ship, (rev, "b", 2, "C", 3, 30, 8), "b", b"paid"))
        self.assertTrue(self.post(owner="c"))
        self.assertFalse(self.apply(self.db, self.ship, (9, "b", 33, "C", 3, 30, 8), "b", b"over limit"))
        self.db.execute(self.arrivals, ("b", 32))
        self.assertTrue(self.apply(self.db, self.receive, (1, "b", 32, 4), "b", b"full bag"))
        self.assertFalse(self.apply(self.db, self.pickup, (1, "a", 0, 4), "a", b"steal"))
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 33, 1, 1, 0), "a", b"balance+12"))
        self.assertIsNone(self.db.execute(self.lot, ("a", 1)).fetchone())
        self.assertFalse(self.apply(self.db, self.ship, (9, "b", 33, "C", 3, 30, 8), "b", b"over limit"))
        with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
            self.assertEqual(db.execute(self.read, ("b", 22)).fetchall()[0][-3:-1], (1, 4))
            self.assertFalse(self.apply(db, self.receive, (1, "b", 22, 0), "b", b"double receipt"))
            with self.assertRaises(sqlite3.IntegrityError):
                self.apply(db, self.pickup, (1, "b", 1, 4), "b", None)
            self.assertTrue(self.apply(db, self.pickup, (1, "b", 1, 4), "b", b"bag+3"))
            self.assertFalse(self.apply(db, self.pickup, (1, "b", 0, 4), "b", b"stale"))
            self.assertTrue(self.apply(db, self.pickup, (1, "b", 0, 1), "b", b"bag+4"))
            self.assertIsNone(db.execute(self.lot, ("b", 1)).fetchone())
        self.assertFalse(self.apply(self.db, self.ship, (9, "b", 33, "A1", 3, 30, 8), "b", b"local"))
        self.assertTrue(self.apply(self.db, self.ship, (9, "b", 33, "C", 3, 30, 8), "b", b"paid"))

    def test_returns_remain_at_origin_until_collected(self):
        for rev in range(1, 9):
            self.assertTrue(self.post(rev))
        for lot, now, expired in [(1, 2, 0), (2, 86401, 1)]:
            self.assertTrue(self.apply(self.db, self.claim, (lot, "a", now, 0, expired, 3), "a", b"bag+1"))
            self.assertFalse(self.apply(self.db, self.buy, (lot, "b", 3, "A1"), "b", b"resale"))
            self.assertIsNone(self.db.execute(self.lot, ("b", lot)).fetchone())
            self.assertFalse(self.apply(self.db, self.pickup, (lot, "b", 0, 3), "b", b"steal"))
        self.assertFalse(self.post(9))
        for lot in (1, 2):
            self.assertTrue(self.apply(self.db, self.pickup, (lot, "a", 1, 3), "a", b"bag+3"))
            self.assertFalse(self.apply(self.db, self.pickup, (lot, "a", 1, 1), "a", b"no change"))
            self.assertFalse(self.apply(self.db, self.pickup, (lot, "a", 2, 1), "a", b"increase"))
            self.assertTrue(self.apply(self.db, self.pickup, (lot, "a", 0, 1), "a", b"bag+4"))
            self.assertFalse(self.apply(self.db, self.pickup, (lot, "a", 0, 1), "a", b"twice"))
            self.assertIsNone(self.db.execute(self.lot, ("a", lot)).fetchone())
        self.assertTrue(self.post(9))

    def test_rollback_and_expiry(self):
        with self.assertRaises(sqlite3.IntegrityError):
            self.post(payload=None)
        self.assertTrue(self.post())
        with self.assertRaises(sqlite3.IntegrityError):
            self.post(payload=b"replay")
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.buy, (1, "b", 2, "A1"), "b", None)
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.claim, (1, "a", 2, 0, 0, 0), "a", None)
        self.assertFalse(self.apply(self.db, self.claim, (1, "a", 86400, 0, 1, 0), "a", b"early"))
        self.assertEqual(len(self.db.execute(self.read, ("b", 86400)).fetchall()), 1)
        self.assertEqual(self.db.execute(self.read, ("b", 86401)).fetchall(), [])
        self.assertFalse(self.apply(self.db, self.buy, (1, "b", 86401, "A1"), "b", b"expired"))
        self.assertEqual(self.db.execute("SELECT data FROM Characters").fetchall(), [(b"escrow",)])
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 86401, 0, 1, 0), "a", b"returned"))
        self.assertFalse(self.apply(self.db, self.claim, (1, "a", 86402, 0, 1, 0), "a", b"duplicate"))

    def test_expired_listing_never_reopens(self):
        self.assertTrue(self.post())
        self.assertTrue(self.post(2, now=2))
        self.assertEqual(self.db.execute(self.expire, (86401,)).rowcount, 1)
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.claim, (1, "a", 86401, 0, 1, 0), "a", None)
        self.db.close()
        with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
            for now in (86400, 1):
                self.assertEqual(db.execute(self.expire, (now,)).rowcount, 0)
                self.assertEqual([row[0] for row in db.execute(self.read, ("b", now))], [2])
                self.assertFalse(self.apply(db, self.buy, (1, "b", now, "A1"), "b", b"paid"))
                self.assertFalse(self.apply(db, self.ship, (1, "b", now, "C", 5, 60, 8), "b", b"sent"))
                self.assertFalse(self.apply(db, self.claim, (1, "a", now, 0, 0, 0), "a", b"cancelled"))
            self.assertEqual(db.execute(self.lot, ("a", 1)).fetchone()[-1], 1)
            self.assertTrue(self.apply(db, self.claim, (1, "a", 1, 0, 1, 0), "a", b"returned"))
            self.assertFalse(self.apply(db, self.claim, (1, "a", 1, 0, 1, 0), "a", b"returned again"))
            self.assertTrue(self.apply(db, self.buy, (2, "b", 86401, "A1"), "b", b"paid"))
            self.assertEqual(db.execute(self.expire, (86402,)).rowcount, 0)

    def test_limits_and_cancel(self):
        for rev in range(1, 9):
            for owner in "abcdefgh":
                self.assertTrue(self.post(rev, owner=owner))
        self.assertFalse(self.post(9))
        self.assertFalse(self.post(owner="i"))
        self.assertTrue(self.apply(self.db, self.claim, (1, "a", 2, 0, 0, 0), "a", b"cancelled"))
        self.assertFalse(self.apply(self.db, self.claim, (1, "a", 3, 0, 0, 0), "a", b"refund twice"))
        self.assertFalse(self.apply(self.db, self.buy, (1, "b", 3, "A1"), "b", b"late"))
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
