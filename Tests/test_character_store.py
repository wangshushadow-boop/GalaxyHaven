"""用游戏实际执行的 SQLite 语句验证进程中断边界。UE 反射读写由 CharacterStore 专服场景验证。"""
from contextlib import closing, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import Mock, patch
import argparse
import re
import sqlite3
import subprocess
import sys
import tempfile
import unittest

import verify_journey as journey
from test_home_store import sql
from verify_journey import workspace


class CharacterStoreTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)

    def test_commit_survives_missing_reply(self):
        source = journey.ROOT / "Source/GalaxyHavenServer/Private/Players/GHCharacterStore.cpp"
        code = source.read_text(encoding="utf-8")
        version = int(re.search(r"SaveVersion = (\d+);", code)[1])
        create = sql("CREATE TABLE IF NOT EXISTS Characters")
        read = sql("SELECT version,crc,data FROM Characters")
        write = sql("INSERT INTO Characters")
        path = self.folder / "world.sqlite"
        with closing(sqlite3.connect(path, isolation_level=None)) as db:
            db.execute(create)
            db.execute(write, ("pilot", version, 123, b"loaded,1,0"))
            db.execute(write, ("guest", version, 456, b"initial,0,0"))
        # 强制停进程，不经 finally/析构。在结算提交前后各断一次。
        command = """
import os, sqlite3, sys
db = sqlite3.connect(sys.argv[1])
db.execute(sys.argv[2], ("pilot", int(sys.argv[4]), 789, b"claimed,1,24"))
if sys.argv[3] == 'after':
    db.commit()
os._exit(73)
"""
        for step, expected in (("before", (version, 123, b"loaded,1,0")), ("after", (version, 789, b"claimed,1,24"))):
            result = subprocess.run([sys.executable, "-c", command, str(path), write, step, str(version)], timeout=15)
            self.assertEqual(result.returncode, 73)
            with closing(sqlite3.connect(path)) as db:
                self.assertEqual(db.execute(read, ("pilot",)).fetchall(), [expected])
                self.assertEqual(db.execute(read, ("guest",)).fetchall(), [(version, 456, b"initial,0,0")])
                self.assertEqual(db.execute(read, ("new",)).fetchall(), [])

    def test_character_names(self):
        self.assertEqual(workspace.character_names("pilot_1,Guest"), "pilot_1+guest")
        for invalid in ("a,A", "a", "a,b,c", "a,", "a,+b", "bad/name,b", "a," + "b"*33):
            self.assertRaises(argparse.ArgumentTypeError, workspace.character_names, invalid)

    def test_reward_reconnect_waits_for_disk_check(self):
        for saved in (False, True):
            with self.subTest(saved=saved), patch.object(journey, "ROOT", self.folder), redirect_stdout(StringIO()), \
                    patch.object(workspace, "log_directory", return_value=self.folder), \
                    patch.object(workspace, "wait_for_server", return_value="127.0.0.1:7777"), \
                    patch.object(journey.subprocess, "Popen", side_effect=lambda *a, **kw: Mock()) as launch, \
                    patch.object(journey, "wait_for_marker", return_value=saved) as offline, \
                    patch.object(journey, "wait_for_tests", return_value=True) as finish:
                self.assertEqual(journey.run_case("Editor", "RewardReconnect", 7777), saved)
                server, *clients = launch.call_args_list
                self.assertIn("-GHPlanet=A1", server.args[0])
                self.assertTrue(any(str(a).startswith("-GHSaveTest=") for a in server.args[0]))
                self.assertIn("-ExecCmds=Automation RunTests ^GalaxyHaven.Server.RewardReconnect$", server.args[0])
                self.assertEqual(offline.call_args.args[1], "RewardReconnect offline=1")
                self.assertEqual(len(clients), 2 if saved else 1)
                self.assertEqual(finish.called, saved)
                for client in clients:
                    self.assertEqual(client.kwargs["env"]["GH_PLAYER_TICKET"], server.kwargs["env"]["GH_PLAYER_TICKETS"])
                self.assertFalse(any((self.folder / "Saved/Automation").iterdir()))

    def test_restart_uses_new_tickets_and_isolated_save(self):
        def start(args, **kwargs):
            if "-server" in args:
                run_id = next(flag.split("=")[1] for flag in map(str, args) if flag.startswith("-GHSaveTest="))
                with closing(sqlite3.connect(self.folder / "Saved/Automation" / run_id / "2026.sqlite")) as db:
                    db.execute("CREATE TABLE IF NOT EXISTS Homes(sealed INTEGER)")
                    db.execute("INSERT INTO Homes VALUES(0)")
                    changed = db.execute("UPDATE Homes SET sealed=1").rowcount
                    self.assertEqual(changed, int("-GHSaveStep=1" not in args))
            return Mock()

        with patch.object(journey, "ROOT", self.folder), redirect_stdout(StringIO()), \
                patch.object(workspace, "log_directory", return_value=self.folder), \
                patch.object(workspace, "wait_for_server", return_value="127.0.0.1:7777"), \
                patch.object(journey.subprocess, "Popen", side_effect=start) as launch, \
                patch.object(journey, "wait_for_tests", return_value=True):
            self.assertTrue(journey.run_case("Editor", "CharacterStore", 7777))
        servers = [call for call in launch.call_args_list if "-server" in call.args[0]]
        self.assertEqual(len(servers), 3)
        self.assertEqual(len({call.kwargs["env"]["GH_PLAYER_TICKETS"] for call in servers}), 3)
        runs = []
        for step, call in enumerate(servers):
            args = call.args[0]
            self.assertIn(f"-GHSaveStep={step}", args)
            self.assertIn("-GHCharacters=pilot+visitor" if step else "-GHCharacters=visitor+pilot", args)
            runs.append(next(a for a in args if str(a).startswith("-GHSaveTest=")))
        self.assertEqual(len(set(runs)), 1)
        self.assertFalse(any((self.folder / "Saved/Automation").iterdir()))
