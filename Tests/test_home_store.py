"""在真实 SQLite 连接上执行专服使用的语句，覆盖抢租、失败回滚、回收和再出租。"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
from pathlib import Path
import re
import sqlite3
import tempfile
import unittest

PLAYERS = Path(__file__).resolve().parents[1] / "Source/GalaxyHavenServer/Private/Players"


def sql(prefix):
    for file in ("GHCharacterStore.cpp", "GHHomeStore.cpp", "GHMarketStore.cpp", "GHFarmStore.cpp"):
        code = (PLAYERS / file).read_text(encoding="utf-8")
        code = re.sub(r'"\)\s+TEXT\("', "", code)
        for statement in re.findall(r'TEXT\("([^"]+)"\)', code):
            if statement.startswith(prefix):
                return statement
    raise AssertionError(prefix)


class SQLiteStoreCase(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "world.sqlite"
        self.db = sqlite3.connect(self.path, isolation_level=None)
        self.addCleanup(self.db.close)
        self.db.execute(sql("CREATE TABLE IF NOT EXISTS Characters"))
        self.persist = sql("INSERT INTO Characters")
        self.change = sql("SELECT changes()")
        code = (PLAYERS / "GHCharacterStore.cpp").read_text(encoding="utf-8")
        self.version = int(re.search(r"SaveVersion = (\d+);", code)[1])

    def apply(self, db, stmt, fields, who, payload):
        db.execute("BEGIN IMMEDIATE")
        with db:
            db.execute(stmt, fields)
            if db.execute(self.change).fetchone()[0] != 1:
                db.rollback()
                return False
            db.execute(self.persist, (who, self.version, 0, payload))
            return True


class FarmLedgerTest(SQLiteStoreCase):
    def test_save_recovery_and_rollback(self):
        self.db.execute(sql("CREATE TABLE IF NOT EXISTS FarmLedger"))
        insert = sql("INSERT INTO FarmLedger")

        def settle(revision, events, data):
            self.db.execute("BEGIN IMMEDIATE")
            with self.db:
                for seq, row in enumerate(events):
                    self.db.execute(insert, ("pilot", "H2", revision, seq, *row))
                self.db.execute(self.persist, ("pilot", self.version, 0, data))

        hired = [("Hire", 10, 0, 0, 0, 40, 0), ("Sow", 10, 1, 1, 0, 0, 0)]
        closed = [("Harvest", 40, 1, 0, 4, 0, 1), ("Feed", 40, 1, 2, 0, 0, 1),
                  ("ReturnFeed", 41, 1, 0, 2, 0, 1)]
        settle(3, hired, b"sown")
        with self.assertRaises(sqlite3.IntegrityError):
            settle(3, hired, b"duplicate")
        with self.assertRaises(sqlite3.IntegrityError):
            settle(4, closed, None)
        self.assertEqual(self.db.execute("SELECT count(*) FROM FarmLedger").fetchone(), (2,))
        self.assertEqual(self.db.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"sown")
        settle(4, closed, b"recovered")
        with closing(sqlite3.connect(self.path)) as db:
            rows = db.execute("SELECT action,at_sec,batch,input,output,cost,recovery FROM FarmLedger "
                              "WHERE player='pilot' AND planet='H2' ORDER BY revision,seq")
            self.assertEqual(rows.fetchall(), hired + closed)
            self.assertEqual(db.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"recovered")


class HomeStoreTest(SQLiteStoreCase):
    def setUp(self):
        super().setUp()
        self.db.execute(sql("CREATE TABLE IF NOT EXISTS Homes"))
        self.deed = sql("INSERT INTO Homes")
        self.world = sql("UPDATE Homes SET world")
        self.read = sql("SELECT revision,owner")
        self.snapshot = sql("SELECT crc,world")

    def test_race_and_replay(self):
        def rent(who):
            with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
                return self.apply(db, self.deed, ("H2", 1, who, "", 0, "Home", 99, b"initial", 41), who, b"paid")

        with ThreadPoolExecutor(2) as pool:
            self.assertEqual(sum(pool.map(rent, ("pilot", "guest"))), 1)
        winner = self.db.execute(self.read, ("H2",)).fetchone()[1]
        self.assertFalse(rent(winner))
        self.assertEqual(self.db.execute("SELECT name,data FROM Characters").fetchall(), [(winner, b"paid")])

    def test_rollback_and_recycle(self):
        lease = ("H2", 1, "pilot", "", 0, "Home", 99, b"initial", 41)
        def commit(stmt, fields, payload=b"paid"):
            return self.apply(self.db, stmt, fields, "pilot", payload)

        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.deed, lease, None)
        self.assertIsNone(self.db.execute(self.read, ("H2",)).fetchone())
        self.assertFalse(commit(self.deed, (*lease[:7], None, None)))
        self.assertTrue(commit(self.deed, lease))
        self.assertEqual(self.db.execute(self.snapshot, ("H2", 1, "pilot")).fetchone(), (41, b"initial"))
        self.assertTrue(commit(self.world, ("H2", 1, b"terrain", 42), b"built"))
        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.world, ("H2", 1, b"unpaid", 43), None)
        self.assertTrue(commit(self.deed, ("H2", 2, "pilot", "guest", 2, "Home", 100, None, None), b"renewed"))
        self.assertFalse(commit(self.world, ("H2", 1, b"stale", 44)))
        with closing(sqlite3.connect(self.path)) as other:
            self.assertEqual(other.execute(self.snapshot, ("H2", 2, "pilot")).fetchone(), (42, b"terrain"))
            self.assertEqual(other.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"renewed")
        closed = ("H2", 3, "", "", 0, "", 0, None, None)
        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.deed, closed, None)
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone()[1], "pilot")
        self.assertTrue(commit(self.deed, closed, b"recovered"))
        self.assertFalse(commit(self.deed, closed, b"duplicate"))
        self.assertFalse(commit(self.deed, lease))
        self.assertFalse(commit(self.world, ("H2", 3, b"stale", 42)))
        self.assertEqual(self.db.execute(self.snapshot, ("H2", 3, "")).fetchone(), (None, None))
        new = ("H2", 4, "guest", "", 0, "Arid", 0)
        self.assertFalse(self.apply(self.db, self.deed, (*new, None, None), "guest", b"bought"))
        self.assertTrue(self.apply(self.db, self.deed, (*new, b"new", 44), "guest", b"bought"))
        self.assertEqual(self.db.execute(self.snapshot, ("H2", 4, "guest")).fetchone(), (44, b"new"))
        self.assertEqual(self.db.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"recovered")
        self.assertFalse(commit(self.deed, ("H3", 4, "pilot", "", 0, "Home", 0, b"initial", 41)))
