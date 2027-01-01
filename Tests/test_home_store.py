"""在真实 SQLite 连接上执行专服使用的语句，覆盖抢租、封存、失败回滚、回收和再出租。"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
from pathlib import Path
import re
import sqlite3
import subprocess
import sys
import tempfile
import unittest

PLAYERS = Path(__file__).resolve().parents[1] / "Source/GalaxyHavenServer/Private/Players"


def sql(prefix):
    for file in ("GHCharacterStore.cpp", "GHHomeStore.cpp", "GHMarketStore.cpp", "GHFarmStore.cpp",
                 "GHCoopStore.cpp", "GHGuildLedger.cpp"):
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
        self.read_world = sql("SELECT crc,world")

    def snapshot(self, db, planet, revision, owner="pilot", limit=64):
        return db.execute(self.read_world, (planet, revision, owner, limit)).fetchone()

    def test_world_length_checked_before_fetch(self):
        # 使用小预算覆盖同一条参数化查询的边界，避免为回归测试创建大档。
        self.db.execute(self.deed, ("H2", 1, "pilot", "", 0, "Home", 99, b"world", 41, 0, "", 10))
        self.assertEqual(self.snapshot(self.db, "H2", 1, limit=5), (41, b"world"))
        self.assertIsNone(self.snapshot(self.db, "H2", 1, limit=4))
        for data, crc in ((b"", 0), (b"x", None), ("text", 1), (None, None)):
            with self.subTest(data=data):
                self.db.execute("UPDATE Homes SET world=?,crc=? WHERE id='H2'", (data, crc))
                self.assertIsNone(self.snapshot(self.db, "H2", 1))

    def test_race_and_replay(self):
        def rent(who):
            with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
                return self.apply(db, self.deed, ("H2", 1, who, "", 0, "Home", 99, b"initial", 41, 0, "", 10), who, b"paid")

        with ThreadPoolExecutor(2) as pool:
            self.assertEqual(sum(pool.map(rent, ("pilot", "guest"))), 1)
        winner = self.db.execute(self.read, ("H2",)).fetchone()[1]
        self.assertFalse(rent(winner))
        self.assertEqual(self.db.execute("SELECT name,data FROM Characters").fetchall(), [(winner, b"paid")])

    def test_change_rechecks_old_deadline_before_charge(self):
        lease = ("H2", 1, "pilot", "", 0, "Home", 99, b"initial", 41, 0, "", 10)
        self.assertTrue(self.apply(self.db, self.deed, lease, "pilot", b"rent"))
        for until, gate in [(199, ""), (0, ""), (99, "A1")]:
            change = ("H2", 2, "pilot", "", 0, "Home", until, None, None, 0, gate)
            for now in (99, 100):
                self.assertFalse(self.apply(self.db, self.deed, (*change, now), "pilot", b"charged"))
        self.assertEqual(self.db.execute("SELECT data FROM Characters").fetchone(), (b"rent",))
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone()[0], 1)
        self.assertTrue(self.apply(self.db, self.deed, (*change, 98), "pilot", b"gate"))

    def test_uncertain_clock_freezes_rent_only(self):
        self.db.execute(self.deed, ("H2", 1, "pilot", "guest", 2, "Home", 99, b"world", 41, 0, "", 10))
        self.db.execute(self.deed, ("H3", 1, "pilot", "", 0, "Home", 0, b"land", 42, 0, "", 10))
        self.assertEqual(self.db.execute(sql("UPDATE Homes SET frozen=1")).rowcount, 1)
        self.assertIsNone(self.snapshot(self.db, "H2", 1))
        self.assertEqual(self.snapshot(self.db, "H3", 1), (42, b"land"))
        for until in (0, 199):
            update = ("H2", 2, "pilot", "", 0, "Home", until, None, None, 0, "", 12)
            self.assertFalse(self.apply(self.db, self.deed, update, "pilot", b"changed"))
        self.db.execute(self.deed, ("H2", 2, "pilot", "", 0, "Home", 99, None, None, 1, "", 99))
        self.assertEqual(self.db.execute("SELECT world,sealed,frozen FROM Homes WHERE id='H2'").fetchone(),
                         (b"world", 1, 0))

    def test_expiry_survives_restart(self):
        lease = ("H2", 1, "pilot", "guest", 2, "Home", 99, b"terrain", 41, 0, "", 10)
        self.assertTrue(self.apply(self.db, self.deed, lease, "pilot", b"paid"))
        # 自然到期只更新产权，不依赖玩家在线或角色存档。
        self.db.execute(self.deed, ("H2", 2, "pilot", "", 0, "Home", 99, None, None, 1, "", 10))
        self.assertEqual(self.db.execute(self.change).fetchone(), (1,))
        # 撤离时允许写回最后的世界快照，不能因此重新开放世界。
        self.db.execute(self.world, ("H2", 2, b"evacuated", 42))
        self.db.close()
        with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
            sealed = (2, "pilot", "", 0, "Home", 99, 1, "", 0)
            self.assertEqual(db.execute(self.read, ("H2",)).fetchone(), sealed)
            for guest, access, until in (("", 0, 99), ("", 0, 199), ("", 0, 0), ("guest", 2, 99)):
                with self.subTest(guest=guest, until=until):
                    change = ("H2", 3, "pilot", guest, access, "Home", until, None, None, 0, "", 10)
                    self.assertFalse(self.apply(db, self.deed, change, "pilot", b"changed"))
            self.assertEqual(db.execute(self.read, ("H2",)).fetchone(), sealed)
            self.assertIsNone(self.snapshot(db, "H2", 2))
            self.assertEqual(db.execute("SELECT crc,world FROM Homes WHERE id='H2'").fetchone(), (42, b"evacuated"))
            self.assertEqual(db.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"paid")

    def test_expiry_survives_failed_seal_and_crash(self):
        self.db.execute(self.deed, ("H2", 1, "pilot", "guest", 2, "Home", 99, b"terrain", 41, 0, "", 10))
        self.db.close()
        expiry = str(self.path) + ".expiry"
        write = sql("INSERT INTO HomeExpiry")
        # 主库拒绝封存后立刻退出，不执行清理或重试。
        command = """
import os, sqlite3, sys
_, world, expiry, create, write, deed = sys.argv
db = sqlite3.connect(world, isolation_level=None)
db.execute("PRAGMA query_only=ON")
log = sqlite3.connect(expiry, isolation_level=None)
log.execute(create)
log.execute(write, ("H2", 1, 99))
try:
    db.execute(deed, ("H2", 2, "pilot", "", 0, "Home", 99, None, None, 1, "", 10))
except sqlite3.OperationalError as error:
    if "readonly" in str(error):
        os._exit(73)
    raise
"""
        result = subprocess.run([sys.executable, "-c", command, self.path, expiry,
                                 sql("CREATE TABLE IF NOT EXISTS HomeExpiry"), write, self.deed], timeout=15)
        self.assertEqual(result.returncode, 73)
        with closing(sqlite3.connect(expiry, isolation_level=None)) as log, \
                closing(sqlite3.connect(self.path, isolation_level=None)) as db:
            read = sql("SELECT revision,until FROM HomeExpiry WHERE id=")
            self.assertIsNone(log.execute(read, ("H3",)).fetchone())
            revision, until = log.execute(read, ("H2",)).fetchone()
            self.assertEqual(db.execute(self.read, ("H2",)).fetchone(),
                             (revision, "pilot", "guest", 2, "Home", until, 0, "", 0))
            # 回拨到截止时间之前，仍按已记录的产权版本封存。
            self.assertGreater(until, 98)
            seal = ("H2", revision + 1, "pilot", "", 0, "Home", until, None, None, 1, "", 10)
            db.execute(self.deed, seal)
            self.assertEqual(db.execute(self.read, ("H2",)).fetchone(), (2, "pilot", "", 0, "Home", 99, 1, "", 0))
            db.execute(self.deed, ("H2", 3, "", "", 0, "", 0, None, None, 0, "", 10))
            db.execute(self.deed, ("H2", 4, "guest", "", 0, "Arid", 99, b"new", 42, 0, "", 10))
            # 即使新租约截止时间相同，重放旧记录也不能封存新租约。
            db.execute(self.deed, seal)
            self.assertEqual(db.execute(self.change).fetchone(), (0,))
            self.assertEqual(self.snapshot(db, "H2", 4, "guest"), (42, b"new"))
            log.execute(write, ("H2", 4, 99))
            log.execute(write, ("H2", revision, until))
            self.assertEqual(log.execute(read, ("H2",)).fetchone(), (4, 99))

    def test_gate_atomic_build_replay_and_expiry(self):
        self.db.execute(self.deed, ("H2", 1, "pilot", "", 0, "Home", 99, b"terrain", 41, 0, "", 10))
        gate = ("H2", 2, "pilot", "", 0, "Home", 99, None, None, 0, "A1", 10)
        with self.assertRaises(sqlite3.IntegrityError):
            self.apply(self.db, self.deed, gate, "pilot", None)
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone()[-2], "")
        self.assertTrue(self.apply(self.db, self.deed, gate, "pilot", b"paid"))
        self.assertFalse(self.apply(self.db, self.deed, gate, "pilot", b"replayed"))
        with closing(sqlite3.connect(self.path)) as db:
            self.assertEqual(db.execute(self.read, ("H2",)).fetchone()[-2], "A1")
            self.assertEqual(self.snapshot(db, "H2", 2), (41, b"terrain"))
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("UPDATE Homes SET sealed=1")
        self.db.execute(self.deed, ("H2", 3, "pilot", "", 0, "Home", 99, None, None, 1, "", 10))
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone()[-2], "")

    def test_sealed_constraints(self):
        self.db.execute(self.deed, ("H2", 1, "pilot", "", 0, "Home", 99, b"initial", 41, 0, "", 10))
        invalid = [("", "guest", 2, 99, 0), ("", "", 0, 99, 1), ("pilot", "", 0, 0, 1), ("pilot", "guest", 0, 99, 1),
                   ("pilot", "", 1, 99, 1), ("pilot", "", 0, 99, 2)]
        for fields in invalid:
            with self.subTest(fields=fields), self.assertRaises(sqlite3.IntegrityError):
                self.db.execute("UPDATE Homes SET owner=?,guest=?,access=?,until=?,sealed=? WHERE id='H2'", fields)

    def test_rollback_and_recycle(self):
        lease = ("H2", 1, "pilot", "", 0, "Home", 99, b"initial", 41, 0, "", 10)

        def commit(stmt, fields, payload=b"paid"):
            return self.apply(self.db, stmt, fields, "pilot", payload)

        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.deed, lease, None)
        self.assertIsNone(self.db.execute(self.read, ("H2",)).fetchone())
        self.assertFalse(commit(self.deed, (*lease[:7], None, None, 0, "", 10)))
        self.assertTrue(commit(self.deed, lease))
        self.assertEqual(self.snapshot(self.db, "H2", 1), (41, b"initial"))
        self.assertTrue(commit(self.world, ("H2", 1, b"terrain", 42), b"built"))
        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.world, ("H2", 1, b"unpaid", 43), None)
        self.assertTrue(commit(self.deed, ("H2", 2, "pilot", "guest", 2, "Home", 100, None, None, 0, "", 10), b"renewed"))
        self.assertFalse(commit(self.world, ("H2", 1, b"stale", 44)))
        with closing(sqlite3.connect(self.path)) as other:
            self.assertEqual(self.snapshot(other, "H2", 2), (42, b"terrain"))
            self.assertEqual(other.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"renewed")
        self.assertFalse(commit(self.deed, ("H2", 3, "", "", 0, "", 0, None, None, 0, "", 10)))
        sealed = ("H2", 3, "pilot", "", 0, "Home", 73, None, None, 1, "", 10)
        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.deed, sealed, None)
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone(), (2, "pilot", "guest", 2, "Home", 100, 0, "", 0))
        self.assertTrue(commit(self.deed, sealed, b"sealed"))
        closed = ("H2", 4, "", "", 0, "", 0, None, None, 0, "", 10)
        with self.assertRaises(sqlite3.IntegrityError):
            commit(self.deed, closed, None)
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone(), (3, "pilot", "", 0, "Home", 73, 1, "", 0))
        self.assertIsNone(self.snapshot(self.db, "H2", 3))
        self.assertTrue(commit(self.deed, closed, b"recovered"))
        self.assertFalse(commit(self.deed, closed, b"duplicate"))
        self.assertFalse(commit(self.deed, lease))
        self.assertFalse(commit(self.world, ("H2", 3, b"stale", 42)))
        self.assertIsNone(self.snapshot(self.db, "H2", 4, ""))
        self.assertEqual(self.db.execute("SELECT crc,world FROM Homes WHERE id='H2'").fetchone(), (None, None))
        new = ("H2", 5, "guest", "", 0, "Arid", 200)
        self.assertFalse(self.apply(self.db, self.deed, (*new, None, None, 0, "", 10), "guest", b"rented"))
        self.assertTrue(self.apply(self.db, self.deed, (*new, b"new", 44, 0, "", 10), "guest", b"rented"))
        self.assertEqual(self.db.execute(self.read, ("H2",)).fetchone(), (*new[1:], 0, "", 0))
        self.assertEqual(self.snapshot(self.db, "H2", 5, "guest"), (44, b"new"))
        self.assertEqual(self.db.execute(sql("SELECT version,crc,data"), ("pilot",)).fetchone()[2], b"recovered")
        self.assertFalse(commit(self.deed, ("H3", 4, "pilot", "", 0, "Home", 0, b"initial", 41, 0, "", 10)))
