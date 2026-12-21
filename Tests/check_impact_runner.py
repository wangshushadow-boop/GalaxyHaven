"""无需 UE，检查一服双端撞击验收的判据、启动参数和异常清理。"""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Scripts"))
import check_impact as runner


def logs(case="WeakHit"):
    strong = case == "Impact"
    miss = case == "MissHit"
    test = "Impact" if strong else "WeakHit"
    revision = 6 if strong else 5
    states = "".join(f"LogTemp: Display: GalaxyHaven building state rev={r} parts={min(r, 3)} crc={r:08x}\n"
                     for r in range(1, revision + 1))
    peak = "impulse=159433.7 threshold=" + ("15507.7 queued=1" if strong else "1723076.9 queued=0")
    if miss:
        server = states + "LogTemp: Display: GalaxyHaven release group=3 impulse=1534615.4 applied=1534615.4 limit=1534615.4\n"
    else:
        server = states + f"LogTemp: Display: GalaxyHaven impact source=3 target=2 {peak} rev=5\n"
        if strong:
            server += "LogTemp: Display: GalaxyHaven impact step targets=1 pending=0 rev=6\n"

    def client(player):
        if miss:
            marker = f"NetworkImpact MissingAuthorityContact player={player} rev=5 groups=1"
            result = "Error: Test Completed. Result={Fail}"
        else:
            marker = (f"NetworkImpact OK player={player} rev={revision} groups={1 + strong} "
                      f"source=3 target=2 broken={int(strong)} {peak}")
            result = "Display: Test Completed. Result={Success}"
        error = "LogAutomationController: Error: NetworkImpact 没有收到权威接触记录\n" if miss else ""
        return (states + f"LogTemp: Display: {marker}\nLogAutomationController: {result} Name={{{test}}} "
                f"Path={{GalaxyHaven.Network.{test}}}\n" + error)

    return server, client(256), client(257)


class ImpactRunnerTest(unittest.TestCase):
    def test_strong_weak_and_expected_rejection(self):
        for case in runner.CASES:
            with self.subTest(case=case):
                runner.check_logs(case, *logs(case))

    def test_reject_wrong_mass_even_when_clients_agree(self):
        for case, threshold in (("Impact", "15507.7"), ("WeakHit", "1723076.9"), ("MissHit", "1534615.4")):
            with self.subTest(case=case), self.assertRaises(ValueError):
                bad = (text.replace(threshold, str(float(threshold) + 10)) for text in logs(case))
                runner.check_logs(case, *bad)

    def test_count_and_peak_are_per_target(self):
        server, a, b = logs()
        server += "LogTemp: Display: GalaxyHaven impact source=3 target=2 impulse=1001.0 threshold=1723076.9 queued=0 rev=5\n"
        server += "LogTemp: Display: GalaxyHaven impact source=3 target=1 impulse=300000.0 threshold=1956831.6 queued=0 rev=5\n"
        self.assertIn("接触 2 次", runner.check_logs("WeakHit", server, a, b))

    def test_weak_requires_actual_eligible_hit(self):
        server, a, b = logs()
        for old, new in (("source=3", "source=9"), ("target=2", "target=1"), ("159433.7", "1000.0"),
                         ("159433.7", "1723076.9"), ("1723076.9", "3000000.0"), ("queued=0", "queued=1"),
                         ("queued=0 rev=5", "queued=0 rev=4"), ("queued=0 rev=5", "queued=0")):
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                runner.check_logs("WeakHit", server.replace(old, new), a, b)

    def test_strong_requires_queued_hit_and_fracture(self):
        server, a, b = logs("Impact")
        for old, new in (("queued=1", "queued=0"), ("159433.7", "15507.6"), ("impact step", "no step")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                runner.check_logs("Impact", server.replace(old, new), a, b)

    def test_both_clients_must_match_the_authority(self):
        server, a, b = logs()
        for old, new in (("257", "256"), ("159433.7", "160000.0"), ("target=2", "target=1"),
                         ("Success", "Fail"), ("WeakHit", "Impact"), ("Test Completed.", ""),
                         ("00000002", "deadbeef"), ("rev=3", "rev=6"), ("parts=2", "parts=1")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                runner.check_logs("WeakHit", server, a, b.replace(old, new))
        with self.assertRaises(ValueError):
            runner.check_logs("WeakHit", server.replace("00000002", "deadbeef"), a, b)

    def test_miss_must_be_the_specific_weak_hit_failure(self):
        server, a, b = logs("MissHit")
        _, false_a, false_b = logs()
        for bad in (b.replace("MissingAuthorityContact", "Timeout"), b + "LogTemp: Error: unexpected\n", false_b):
            with self.assertRaises(ValueError):
                runner.check_logs("MissHit", server, a, bad)
        with self.assertRaises(ValueError):
            runner.check_logs("WeakHit", server, false_a, false_b)
        with self.assertRaises(ValueError):
            runner.check_logs("MissHit", server.replace("1534615.4", "9629.0"), a, b)
        with self.assertRaises(ValueError):
            runner.check_logs("MissHit", server + logs()[0].splitlines()[-1], a, b)

    def test_controller_replay_cannot_duplicate_or_replace_original_evidence(self):
        server, a, b = logs("MissHit")
        state = next(line for line in b.splitlines() if "building state rev=4" in line)
        marker = next(line for line in b.splitlines() if "MissingAuthorityContact" in line)
        replay = "".join("[2026.12.18-10.28.48:080][ 87]LogAutomationController: LogTemp: " +
                         line.split("Display: ")[1] + " [log]\n" for line in (state, marker))
        runner.check_logs("MissHit", server, a, b + replay)
        for original in (state, marker):
            with self.assertRaises(ValueError):
                runner.check_logs("MissHit", server, a, b.replace(original, "") + replay)
            with self.assertRaises(ValueError):
                runner.check_logs("MissHit", server, a, b + replay + original)
        with self.assertRaises(ValueError):
            runner.check_logs("MissHit", server, a, b + replay + "LogAutomationController: Error: unexpected\n")

    def test_launcher_uses_actual_port_and_cleans_up_on_partial_failure(self):
        server, first = Mock(), Mock()
        server.poll.return_value = first.poll.return_value = None
        with tempfile.TemporaryDirectory() as tmp, patch.object(runner.workspace, "ROOT", Path(tmp)), \
                patch.object(runner.workspace, "wait_for_server", return_value="127.0.0.1:9001"), \
                patch.object(runner.subprocess, "Popen", side_effect=[server, first, OSError()]) as launch, \
                patch("builtins.print"), self.assertRaises(OSError):
            runner.run_case("Editor", "MissHit", 9000)
        command = launch.call_args_list[0].args[0]
        self.assertIn("-port=9000", command)
        self.assertIn("-MULTIHOME=127.0.0.1", command)
        for call in launch.call_args_list:
            self.assertIn("-Multiprocess", call.args[0])
            self.assertEqual(call.kwargs["creationflags"], getattr(runner.subprocess, "CREATE_NO_WINDOW", 0))
        config = next(arg for arg in command if str(arg).startswith("-ini:Game:"))
        self.assertIn("ImpactSpeed=100000", config)
        self.assertIn("BlastSpeed=7500", config)
        self.assertIn("MaxImpulseSpeed=7500", config)
        for call in launch.call_args_list[1:]:
            self.assertIn("127.0.0.1:9001", call.args[0])
            self.assertIn("-ExecCmds=Automation RunTests GalaxyHaven.Network.WeakHit", call.args[0])
            self.assertIn("-GHTraceBuildSync", call.args[0])
        for process in (server, first):
            process.terminate.assert_called_once()
            process.wait.assert_called_once()


if __name__ == "__main__":
    unittest.main()
