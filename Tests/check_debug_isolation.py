"""不启动 UE、不开放端口。检查启动参数、环境作用域、Web 适配层及发布入口源码。"""
import contextlib
from email.message import Message
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Scripts"))
import debug_tools
import workspace


class LaunchTest(unittest.TestCase):
    def launch(self, enabled):
        # 临时目录和进程替身让测试在没有引擎的机器上也能运行。
        with (tempfile.TemporaryDirectory() as folder,
              patch.object(workspace, "ROOT", Path(folder)),
              patch.object(workspace, "wait_for_server", return_value="127.0.0.1:9123"),
              patch.object(workspace.subprocess, "Popen") as start,
              contextlib.redirect_stdout(io.StringIO()) as output):
            args = ["-server"] if enabled else ["-server", "-GHCharacters=pilot+guest"]
            workspace.run_multiplayer("editor", args, debug_window=enabled)
        self.assertEqual(start.call_count, 3)
        calls = [(list(map(str, c.args[0])), c.kwargs.get("env", {})) for c in start.call_args_list]
        self.assertIn("-MULTIHOME=127.0.0.1", calls[0][0])
        self.assertIn("127.0.0.1:9123", calls[1][0])
        self.assertIn("127.0.0.1:9123", calls[2][0])
        return calls, output.getvalue()

    def test_normal_launch(self):
        with patch.dict(os.environ, {"GH_DEBUG_TICKET": "old", "GH_DEBUG_TICKET_2": "old2"}):
            calls, _ = self.launch(False)
        for args, env in calls:
            self.assertFalse(any(k.startswith("GH_DEBUG_TICKET") for k in env))
            self.assertFalse(any(a.startswith("-GHDebug") for a in args))
            self.assertNotIn("-GHDebugWindow", args)
            self.assertNotIn("-GHCombatTraining", args)

    def test_ticket_scope(self):
        with patch.dict(os.environ, {"GH_DEBUG_TICKET": "old"}):
            first, log = self.launch(True)
            second, _ = self.launch(True)
            self.assertEqual(os.environ["GH_DEBUG_TICKET"], "old")
        secret = first[0][1]["GH_DEBUG_TICKET"]
        self.assertTrue(secret and secret != "old")
        self.assertNotEqual(secret, second[0][1]["GH_DEBUG_TICKET"])
        self.assertEqual(first[1][1]["GH_DEBUG_TICKET"], secret)
        self.assertNotIn("GH_DEBUG_TICKET", first[2][1])
        self.assertNotIn(secret, log)
        for index, (args, _) in enumerate(first):
            self.assertIn("-GHDebugTools", args)
            self.assertEqual("-GHDebugWindow" in args, index == 1)
            self.assertNotIn(secret, " ".join(args))
            self.assertFalse(any(arg.startswith("-GHDebugBridge") for arg in args))


class WebTest(unittest.TestCase):
    def setUp(self):
        self.bridge = Mock()
        # 使用实际请求处理函数，将监听器和返回流替换为内存对象。
        with patch.object(debug_tools, "HTTPServer") as listener:
            listener.return_value.server_port = 8123
            _, url = debug_tools.server(self.bridge)
        address, handler = listener.call_args.args
        self.assertEqual(address, ("127.0.0.1", 0))
        self.origin, self.token = url.split("/#")
        self.handler = handler

    def send(self, *, token=None, host="127.0.0.1:8123", origin=None, body=b"{}"):
        request = object.__new__(self.handler)
        request.command, request.path = "POST", "/api/apply"
        request.rfile = io.BytesIO(body)
        request.headers = Message()
        request.headers["Host"] = host
        request.headers["Origin"] = origin or self.origin
        request.headers["Content-Type"] = "application/json"
        request.headers["Content-Length"] = str(len(body))
        if token:
            request.headers["X-GH-Session"] = token
        request.reply = lambda status, data: status
        return request.handle_api()

    def test_local_authorization(self):
        self.assertEqual(self.send(), 403)
        self.assertEqual(self.send(token="expired"), 403)
        self.assertEqual(self.send(token=self.token, origin="http://other.invalid"), 403)
        self.assertEqual(self.send(token=self.token, host="other.invalid"), 403)
        self.assertEqual(self.send(token=self.token, body=b" " * 16385), 400)
        self.assertEqual(self.send(token=self.token, body=b'{"base":0,"base":1}'), 400)
        self.bridge.apply.assert_not_called()
        self.assertEqual(self.send(token=self.token, body=b'{"base":0,"values":{"Camera.BaseFovDeg":100}}'), 200)
        self.bridge.apply.assert_called_once_with({"base": 0, "values": {"Camera.BaseFovDeg": 100}})

    def test_bridge_uses_active_session_and_one_outstanding_request(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            bridge = debug_tools.Bridge(root)
            state = root / "state.json"
            response = root / "response.json"
            state.write_text('{"session":42}', encoding="utf-8")
            response.write_text('{"id":"old"}', encoding="utf-8")
            bridge.inflight = "pending"
            batch = {"base": 1, "values": {"Camera.BaseFovDeg": 100}}
            with self.assertRaisesRegex(ValueError, "尚未确认"):
                bridge.apply(batch)
            self.assertFalse((root / "request.json").exists())
            response.write_text('{"id":"pending"}', encoding="utf-8")

            def confirm(_):
                self.assertFalse(response.exists())
                request = debug_tools.read_json(root / "request.json")
                self.assertEqual(request["session"], 42)
                self.assertEqual(request["base"], 1)
                response.write_text(json.dumps({"id": request["id"], "status": "Applied"}), encoding="utf-8")

            with patch.object(debug_tools.time, "sleep", side_effect=confirm):
                self.assertEqual(bridge.apply(batch)["status"], "Applied")
            self.assertIsNone(bridge.inflight)

    def test_bridge_is_resilient_to_file_replacement(self):
        path = Mock()
        path.read_text.side_effect = [PermissionError(), FileNotFoundError(), '{"session":7}']
        with patch.object(debug_tools.time, "sleep") as nap:
            self.assertEqual(debug_tools.read_json(path)["session"], 7)
            self.assertEqual(nap.call_count, 2)
            path.read_text.side_effect = FileNotFoundError()
            with self.assertRaises(FileNotFoundError):
                debug_tools.read_json(path)

    def test_bridge_only_accepts_parameter_batches(self):
        with tempfile.TemporaryDirectory() as folder:
            bridge = debug_tools.Bridge(Path(folder))
            for body in [
                {"base": 0, "command": "Heal"},
                {"base": 0, "values": {"a": float("nan")}},
                {"base": 0, "values": {"a": True}},
                {"base": 0, "values": {str(i): i for i in range(65)}},
                {"base": -1, "values": {"a": 1}},
            ]:
                with self.assertRaises(ValueError):
                    bridge.apply(body)
            self.assertEqual(list(Path(folder).iterdir()), [])


class ShippingSourceTest(unittest.TestCase):
    """静态检查只核对源码门禁，无法证明实际 Shipping 二进制已通过验收。"""
    def test_entry_points(self):
        def source(module, path, folder="Debug"):
            return (ROOT / "Source" / ("GalaxyHaven" + module) / "Private" / folder / path).read_text(encoding="utf-8")

        rules = source("Gameplay", "GHDebugTuning.cpp")
        self.assertRegex(rules, r"bool Enabled\(\)\s*\{\s*#if UE_BUILD_SHIPPING \|\| UE_BUILD_TEST\s*return false;")
        self.assertRegex(rules, r'#if UE_BUILD_SHIPPING \|\| UE_BUILD_TEST\s+return Reject\(TEXT\("Denied"\)')
        component = source("Gameplay", "GHDebugComponent.cpp")
        for method in ["ServerHello", "ServerApply"]:
            body = component.split("::" + method + "_Implementation", 1)[1].split("\n}", 1)[0]
            self.assertIn("!GH::Debug::Enabled()", body)
            self.assertIn("NM_DedicatedServer", body)
        self.assertIn("!GH::Debug::Enabled()", source("Client", "GHDebugWindowSubsystem.cpp", "UI/Debug"))
        self.assertRegex(source("Client", "Bridge/GHDebugBridge.cpp"),
                         r"void StartBridge\(\)\s*\{\s*#if !UE_BUILD_SHIPPING")
        self.assertRegex(source("Server", "GHDebugAuthority.cpp"),
                         r"void StartAuthority\(\)\s*\{\s*#if !UE_BUILD_SHIPPING")
        self.assertIn("#if !UE_BUILD_SHIPPING", source("Server", "Commands/GHDebugCommands.cpp"))


if __name__ == "__main__":
    unittest.main()
