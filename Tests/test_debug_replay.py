"""用内存中的调参桥验证录制顺序和拒绝路径，不启动引擎。"""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Scripts"))
from debug_replay import replay


class TestReplay(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "test.jsonl"
        self.client = Mock()
        self.client.poll.return_value = None
        self.bridge = Mock()
        self.key = "Movement.SprintSpeedCmS"
        self.item = dict(key=self.key, domain="Movement", policy="下一步", local=False,
                         integer=False, revision=0, value=700, baseline=700)
        self.state = dict(session=3, writer=True, build="dev", seed=2026, parameters=[self.item])
        self.bridge.state.return_value = self.state
        self.bridge.apply.side_effect = self.apply
        self.time = 0.
        self.calls = []

    def record(self, value=760, revision=1, status="Applied", at=0):
        return dict(time=at, build="dev", seed=2026, values={self.key: value}, baseline={self.key: 700},
                    revision=revision, status=status)

    def apply(self, batch):
        self.calls.append((self.time, batch))
        self.assertEqual(batch["base"], self.item["revision"])
        value = batch["values"][self.key]
        value = self.item["baseline"] if value is None else value
        changed = self.item["value"] != value
        self.item["value"] = value
        self.item["revision"] += int(changed)
        return dict(status="Applied" if changed else "Unchanged", revision=self.item["revision"])

    def sleep(self, seconds):
        self.time += seconds

    def run_records(self, *rows):
        self.path.write_text("\n".join(json.dumps(row) for row in rows), encoding="utf-8-sig")
        with patch("debug_replay.time.monotonic", lambda: self.time), patch("debug_replay.time.sleep", self.sleep):
            return replay(self.bridge, self.path, self.client)

    def test_order_wait_and_reset(self):
        self.bridge.state.side_effect = [FileNotFoundError()] + [self.state] * 7
        count = self.run_records(self.record(at=.2), self.record(status="Unchanged", at=.3),
                                 self.record(700, revision=2, at=.5))
        self.assertEqual(count, 3)
        self.assertEqual([round(t, 2) for t, _ in self.calls], [.3, .4, .6])
        self.assertEqual(self.calls[-1][1], {"base": 1, "values": {self.key: None}})
        self.assertEqual(self.item["value"], 700)

    def test_preflight_mismatch_has_no_partial_writes(self):
        for field, value in [("seed", 9), ("build", "other"), ("baseline", {self.key: 5}),
                             ("revision", 9), ("values", {self.key: True}),
                             ("command", "Heal"), ("time", -1), ("values", {self.key: float("nan")})]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "第 2"):
                self.run_records(self.record(), dict(self.record(775, 2), **{field: value}))
        self.bridge.apply.assert_not_called()

    def test_observer_can_only_replay_local_values(self):
        self.state["writer"] = False
        with self.assertRaisesRegex(ValueError, "写权限"):
            self.run_records(self.record())
        self.bridge.apply.assert_not_called()
        self.item["local"] = True
        self.assertEqual(self.run_records(self.record()), 1)

    def test_first_mismatch_stops_later_requests(self):
        self.bridge.apply.side_effect = None
        self.bridge.apply.return_value = dict(status="Denied", revision=0)
        with self.assertRaisesRegex(ValueError, "第 1 笔 0.250s.*status.*Denied"):
            self.run_records(self.record(at=.25), self.record(800, 2, at=.5))
        self.assertEqual(self.bridge.apply.call_count, 1)

    def test_effective_value_is_checked(self):
        def divergent(batch):
            reply = self.apply(batch)
            self.item["value"] -= 1
            return reply

        self.bridge.apply.side_effect = divergent
        with self.assertRaisesRegex(ValueError, "SprintSpeedCmS 生效值.*759"):
            self.run_records(self.record())

    def test_client_exit_or_session_change_aborts(self):
        self.client.poll.return_value = 1
        with self.assertRaisesRegex(ValueError, "已退出"):
            self.run_records(self.record())
        self.client.poll.return_value = None
        self.bridge.state.side_effect = [self.state, dict(self.state, session=4)]
        with self.assertRaisesRegex(ValueError, "会话"):
            self.run_records(self.record())
        self.bridge.apply.assert_not_called()

    def test_duplicate_key_rejected(self):
        self.path.write_text('{"time":0,"time":1}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "字段重复"):
            replay(self.bridge, self.path, self.client)
        self.bridge.apply.assert_not_called()


if __name__ == "__main__":
    unittest.main()
