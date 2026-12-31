"""用专服实际 SQL 验证协作版本、角色快照和个人收支的原子性。"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import sqlite3

from test_home_store import SQLiteStoreCase, sql


class CoopStoreTest(SQLiteStoreCase):
    def setUp(self):
        super().setUp()
        for table in ("Coop(", "CoopLedger("):
            self.db.execute(sql("CREATE TABLE IF NOT EXISTS " + table))
        self.first = sql("INSERT INTO Coop(")
        self.update = sql("UPDATE Coop SET")
        self.read = sql("SELECT revision,crc,data FROM Coop")
        self.log = sql("INSERT INTO CoopLedger(")

    def commit(self, db, topic, version, player="", coins=0, record=b"paid"):
        db.execute("BEGIN IMMEDIATE")
        with db:
            db.execute(self.first if version == 1 else self.update, (topic, version, 0, bytes([version])))
            if db.execute(self.change).fetchone() != (1,):
                db.rollback()
                return False
            if player:
                db.execute(self.log, (topic, version, player, "C", 1, 800, coins, ""))
                db.execute(self.persist, (player, self.version, 0, record))
            return True

    def test_missing_and_stale_revisions(self):
        self.assertFalse(self.commit(self.db, 1, 2))
        self.assertTrue(self.commit(self.db, 1, 1))
        with self.assertRaises(sqlite3.IntegrityError):
            self.commit(self.db, 1, 1)
        self.assertFalse(self.commit(self.db, 1, 3, "pilot", 30))
        self.assertTrue(self.commit(self.db, 2, 1, "pilot", -4))
        self.assertTrue(self.commit(self.db, 1, 2))
        self.assertFalse(self.commit(self.db, 1, 2, "pilot", 30))
        self.assertEqual(self.db.execute("SELECT topic, coins FROM CoopLedger").fetchall(), [(2, -4)])

    def test_failed_payout_and_restart(self):
        self.commit(self.db, 0, 1)
        with self.assertRaises(sqlite3.IntegrityError):
            self.commit(self.db, 0, 2, "pilot", 30, None)
        self.assertEqual(self.db.execute(self.read, (0,)).fetchone(), (1, 0, b"\x01"))
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM CoopLedger").fetchone(), (0,))
        with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
            self.assertTrue(self.commit(db, 0, 2, "pilot", 30))
            self.assertFalse(self.commit(db, 0, 2, "pilot", 30))
            self.assertTrue(self.commit(db, 0, 3, "guest", 30))
        self.assertEqual(self.db.execute("SELECT SUM(coins) FROM CoopLedger").fetchone(), (60,))
        self.assertEqual(self.db.execute("SELECT count(*) FROM Characters").fetchone(), (2,))

    def test_same_prize_has_one_winner(self):
        self.commit(self.db, 2, 1, "pilot", -4)
        self.commit(self.db, 2, 2, "guest", -4)
        self.commit(self.db, 2, 3)

        def claim(_):
            with closing(sqlite3.connect(self.path, isolation_level=None)) as db:
                return self.commit(db, 2, 4, "pilot", 8)

        with ThreadPoolExecutor(8) as pool:
            self.assertEqual(sum(pool.map(claim, range(16))), 1)
        self.assertEqual(self.db.execute("SELECT COUNT(*), SUM(coins) FROM CoopLedger").fetchone(), (3, 0))
        self.assertEqual(self.db.execute(self.read, (2,)).fetchone()[0], 4)

    def test_expiry_outlives_interrupted_main_transaction(self):
        """强制中断主库事务，重开两个文件，只有尚未兑现的原版本能使用到期记录。"""
        import subprocess
        import sys

        expiry = str(self.path) + ".expiry"
        checkpoint = sql("INSERT INTO CoopRecovery(")
        lookup = sql("SELECT revision,observed,seats FROM CoopRecovery")
        with closing(sqlite3.connect(expiry, isolation_level=None)) as log:
            log.execute(sql("CREATE TABLE IF NOT EXISTS CoopRecovery("))
        self.commit(self.db, 2, 1)
        cmd = """
import os, sqlite3, sys
path, expiry, checkpoint, update = sys.argv[1:]
log = sqlite3.connect(expiry, isolation_level=None)
log.execute("PRAGMA synchronous=FULL")
log.execute(checkpoint, (2, 1, 1045, 0))
db = sqlite3.connect(path, isolation_level=None)
db.execute("BEGIN IMMEDIATE")
db.execute(update, (2, 2, 0, b'end'))
os._exit(9)
"""
        child = subprocess.run([sys.executable, "-c", cmd, str(self.path), expiry, checkpoint, self.update])
        self.assertEqual(child.returncode, 9)
        with closing(sqlite3.connect(expiry, isolation_level=None)) as log:
            self.assertEqual(self.db.execute(self.read, (2,)).fetchone()[0], 1)
            self.assertEqual(log.execute(lookup, (2,)).fetchone(), (1, 1045, 0))
            self.assertTrue(self.commit(self.db, 2, 2))
            self.assertFalse(self.commit(self.db, 2, 2))
            log.execute(checkpoint, (2, 3, 1260, 0))
            log.execute(checkpoint, (2, 3, 1100, 0))
            log.execute(checkpoint, (2, 1, 1400, 0))
            self.assertEqual(log.execute(lookup, (2,)).fetchone(), (3, 1260, 0))
            log.execute(checkpoint, (0, 1, 700, 3))
            self.assertEqual(log.execute(lookup, (0,)).fetchone(), (1, 700, 3))
            self.assertIsNone(log.execute(lookup, (1,)).fetchone())
