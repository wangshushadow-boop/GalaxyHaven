"""用专服原始 SQL 验证公会账目分页、身份隔离和批次原子性。"""
from contextlib import closing
import sqlite3

from test_home_store import SQLiteStoreCase, sql


class GuildLedgerTest(SQLiteStoreCase):
    def setUp(self):
        super().setUp()
        self.db.execute(sql("CREATE TABLE IF NOT EXISTS GuildLedger"))
        self.append = sql("INSERT INTO GuildLedger")
        self.read = sql("SELECT seq,actor,planet")

    def test_history_after_restart(self):
        for seq in range(1, 20):
            actor = "pilot" if seq < 10 else "guest"
            self.db.execute(self.append, (1, seq, seq + 1, actor, "C", 800 + seq, 16, 0, 1, seq, 0))
        self.db.execute(self.append, (2, 1, 24, "guest", "C", 850, 16, 0, 1, 1, 0))
        with closing(sqlite3.connect(self.path)) as db:
            pages = [db.execute(self.read, (1, max(1, end - 7), end)).fetchall() for end in (19, 11, 3)]
            self.assertEqual([len(page) for page in pages], [8, 8, 3])
            self.assertEqual([r[0] for page in pages for r in page], list(range(19, 0, -1)))
            self.assertEqual(pages[0][0][1], "guest")
            self.assertEqual(pages[-1][-1][1], "pilot")
            self.assertEqual(len(db.execute(self.read, (2, 1, 8)).fetchall()), 1)

    def test_arrivals_rollback_and_replay(self):
        self.db.execute(sql("CREATE TABLE IF NOT EXISTS Coop("))
        self.db.execute(sql("INSERT INTO Coop("), (1, 1, 0, b"flying"))

        def deliver(second):
            self.db.execute("BEGIN IMMEDIATE")
            with self.db:
                self.db.execute(sql("UPDATE Coop SET"), (1, 2, 0, b"arrived"))
                self.db.execute(self.append, (1, 1, 2, "pilot", "A1", 850, 19, 0, 8, 8, 0))
                self.db.execute(self.append, (second, 1, 2, "guest", "B1", 850, 19, 0, 4, 4, 0))

        with self.assertRaises(sqlite3.IntegrityError):
            deliver(1)
        read_state = sql("SELECT revision,crc,data FROM Coop")
        self.assertEqual(self.db.execute(read_state, (1,)).fetchone()[2], b"flying")
        self.assertEqual(self.db.execute(self.read, (1, 1, 8)).fetchall(), [])
        deliver(2)
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute(self.append, (1, 2, 2, "pilot", "A1", 850, 19, 0, 8, 8, 0))
        self.assertEqual(self.db.execute(read_state, (1,)).fetchone()[2], b"arrived")
        self.assertEqual(self.db.execute("SELECT sum(quantity) FROM GuildLedger").fetchone(), (12,))
