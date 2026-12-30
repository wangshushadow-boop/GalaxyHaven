"""在两个相互独立的本机联机世界中，分别录制、回放并对照参数。"""
import argparse
from contextlib import contextmanager
import http.client as http_module
import json
import math
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import tempfile
from threading import Thread
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Scripts"))
import debug_tools
from debug_replay import replay
import workspace


@contextmanager
def live(editor, port, record=False, visible=False, world=None, observer=None):
    folder = Path(tempfile.mkdtemp(dir=workspace.log_directory(), prefix="DebugBridge-"))
    print(folder, flush=True)
    token, bridge = secrets.token_hex(32), secrets.token_hex(16)
    players = workspace.player_tickets()
    connection = debug_tools.Bridge(ROOT / "Saved/DebugTools/Bridge" / bridge)
    children = []

    def start(name, *args):
        flags, env = workspace.debug_launch(name, players, token if name != "Client2" else None,
                                            auto_open=visible and name == "Client1")
        common = ["-NoLiveCoding", "-nosplash", "-nosound", "-NoPause", f"-abslog={folder / name}.log",
                  "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        if world:
            common.append("-GHTestHome")
        if os.environ.get("GH_TEST_MULTIPROCESS") == "1":
            common.append("-Multiprocess")
        if not visible:
            common.append("-unattended")
        proc = subprocess.Popen([editor, workspace.PROJECT, *args, *flags, *common], env=env,
                                cwd=ROOT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        children.append(proc)
        return proc

    try:
        server = start("Server", "/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-nullrhi", f"-port={port}",
                       "-MULTIHOME=127.0.0.1", "-GHWildPeace", *debug_tools.world_args(ROOT, world))
        address = workspace.wait_for_server(server, folder / "Server.log")
        for name, x in (("Client1", 20), ("Client2", 960)):
            options = [] if visible else ["-RenderOffscreen"]
            if name == "Client2" and observer:
                options.append(f"-GHDebugBridge={observer.folder.name}")
            if name == "Client1":
                options.append(f"-GHDebugBridge={bridge}")
                if record:
                    options.append("-GHDebugRecord")
            start(name, address, "-game", "-windowed", "-d3d11" if sys.platform == "win32" else "-vulkan",
                  f"-WinX={x}", "-WinY=60", "-ResX=900", "-ResY=600", "-ExecCmds=t.MaxFPS 60",
                  f"-GameUserSettingsIni={folder / name}.ini", *options)
        deadline = time.monotonic() + 160
        while time.monotonic() < deadline:
            if any(p.poll() is not None for p in children):
                raise RuntimeError("联调进程提前退出")
            if (connection.folder / "state.json").is_file():
                logs = [(folder / f"{n}.log").read_text(encoding="utf-8", errors="replace")
                        if (folder / f"{n}.log").exists() else "" for n in ("Server", "Client1", "Client2")]
                if all("GalaxyHaven home ready" in data for data in logs) and logs[0].count("GalaxyHaven landing") >= 2:
                    assert all(token not in data for data in logs)
                    assert connection.state()["writer"] and logs[0].count("GHDebug grant session=") == 1
                    crc = [re.search(r"home ready: .*?crc=(\w+)", data)[1] for data in logs]
                    assert len(set(crc)) == 1, crc
                    print("两端落地，三端 CRC", crc[0], "地表种子", connection.state()["seed"], flush=True)
                    yield connection, children[1], folder
                    return
            time.sleep(.25)
        raise TimeoutError("等待两个客户端落地或调参快照超时")
    finally:
        for proc in reversed(children):
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=30)


@contextmanager
def test_world():
    """只为本次进程创建预设，不覆盖已有同名文件。"""
    folder = ROOT / "Saved/DebugTools/Presets"
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=workspace.log_directory(), prefix="GHSeed-") as temp:
        name = Path(temp).name
        path = folder / (name + ".json")
        values = {"World.TerrainSeed": 20261219, "World.DiameterM": 204}
        with path.open("x", encoding="utf-8") as f:
            json.dump({"schemaVersion": 1, "name": name, "groups": [
                {"domain": "World", "scope": "World", "values": values}]}, f)
        try:
            yield name
        finally:
            path.unlink(missing_ok=True)


def verify_world(editor, port):
    with test_world() as name, live(editor, port, world=name) as (bridge, _, folder):
        state = bridge.state()
        assert state["seed"] == 20261219
        for actor in ("Server", "Client1", "Client2"):
            log = (folder / (actor + ".log")).read_text(encoding="utf-8", errors="replace")
            assert "home ready: radius=102m " in log
        key = "World.TerrainSeed"
        assert bridge.apply({"base": 0, "values": {key: 42}})["status"] == "Applied"
        pending = bridge.state()
        assert pending["seed"] == state["seed"]
        item = next(p for p in pending["parameters"] if p["key"] == key)
        assert item["baseline"] == state["seed"] and item["value"] == 42
        print("新世界直径 204m，候选种子 42 不影响本局", flush=True)
    return True


def web_roundtrip(bridge):
    http, url = debug_tools.server(bridge)
    worker = Thread(target=http.serve_forever, daemon=True)
    worker.start()
    origin, token = url.split("/#")
    headers = {"X-GH-Session": token, "Origin": origin, "Content-Type": "application/json"}

    def send(path, data=None, expected=200, extra=None):
        with http_client() as client:
            client.request("POST" if data else "GET", path, json.dumps(data) if data else None,
                           {**headers, **(extra or {})})
            response = client.getresponse()
            raw = response.read()
            assert response.status == expected, (response.status, raw[:120])
            return json.loads(raw) if "json" in response.getheader("Content-Type") else raw

    @contextmanager
    def http_client():
        client = http_module.HTTPConnection("127.0.0.1", http.server_port, timeout=9)
        try:
            yield client
        finally:
            client.close()

    try:
        assert send("/")
        send("/api/state", expected=403, extra={"X-GH-Session": "invalid"})
        send("/api/state", expected=403, extra={"Origin": "http://localhost:9"})
        assert send("/api/state")["writer"]
        def apply(values, base=0):
            return send("/api/apply", {"base": base, "values": values})["status"]
        assert apply({"Camera.BaseFovDeg": 100}) == "Applied"
        assert apply({"Building.SnapEnterCm": 21, "Building.SnapExitCm": 18}) == "Invalid"
        assert apply({"Building.SnapEnterCm": 14, "Building.SnapExitCm": 20}) == "Applied"
        assert apply({"Building.SnapEnterCm": 8}) == "Stale"
        assert apply({"Building.SnapEnterCm": None, "Building.SnapExitCm": None}, 1) == "Applied"
        assert apply({"Camera.BaseFovDeg": None}, 1) == "Applied"
        print("Web 页面、会话、来源、原子拒绝、旧版与复位检查通过", flush=True)
    finally:
        http.shutdown()
        worker.join()
        http.server_close()


def verify_catalog(editor, port):
    """走生产桥，逐项检查权限、越界拒绝、生效版本、第二端隔离或复制、复位。"""
    observer = debug_tools.Bridge(ROOT / "Saved/DebugTools/Bridge" / secrets.token_hex(16))

    def read(bridge, key, value, revision):
        deadline = time.monotonic() + 5
        actual = None
        while time.monotonic() < deadline:
            try:
                actual = next(p for p in bridge.state()["parameters"] if p["key"] == key)
                if actual["revision"] == revision and math.isclose(actual["value"], value, abs_tol=1.e-7):
                    return
            except FileNotFoundError:
                pass
            time.sleep(.03)
        raise AssertionError((key, value, revision, actual))

    with live(editor, port, observer=observer) as (bridge, _, _):
        rows = bridge.state()["parameters"]
        expected = json.loads((ROOT / "Tests/debug_parameter_catalog.json").read_text(encoding="utf-8"))
        assert {p["key"] for p in rows} == {p["key"] for p in expected["parameters"]}
        versions = {}
        failures = []
        for index, item in enumerate(rows, 1):
            key, domain = item["key"], item["domain"]
            rev = versions.get(domain, 0)
            baseline = item["baseline"]

            def apply(value):
                changes = {key: value}
                if key == "Network.OutVarianceMs":
                    changes["Network.OutLagMs"] = None if value is None else 20
                return bridge.apply({"base": rev, "values": changes})

            assert apply(item["max"] + 1)["status"] == "Invalid", key
            read(bridge, key, baseline, rev)
            for delta in (item["step"], -item["step"]):
                value = baseline + delta
                if item["min"] <= value <= item["max"]:
                    reply = apply(value)
                    if reply["status"] == "Applied":
                        break
            else:
                failures.append(key)
                print("无可用单步", key, flush=True)
                continue
            rev += 1
            read(bridge, key, value, rev)
            read(observer, key, baseline if item["local"] else value, 0 if item["local"] else rev)
            assert apply(None)["status"] == "Applied", key
            rev += 1
            read(bridge, key, baseline, rev)
            read(observer, key, baseline, 0 if item["local"] else rev)
            versions[domain] = rev
            if index % 20 == 0 or index == len(rows):
                print(f"已核对 {index}/{len(rows)} 项", flush=True)
        assert not observer.state()["writer"]
        assert not failures, failures
    return True


def verify(editor, port):
    with live(editor, port, record=True) as (bridge, _, folder):
        web_roundtrip(bridge)
        data = (folder / "Client1.log").read_text(encoding="utf-8", errors="replace")
        recording = re.search(r"GHDebug recording .+[/\\]([^/\\\r\n]+\.jsonl)", data)[1]
        path = ROOT / "Saved/DebugTools/Records" / recording
        assert len(path.read_text(encoding="utf-8-sig").splitlines()) == 4
    with live(editor, port) as (bridge, client, _):
        assert replay(bridge, path, client) == 4
    return True


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--visible-seconds", type=int, default=0)
    parser.add_argument("--debug-world")
    parser.add_argument("--port", type=int, default=8771)
    args = parser.parse_args()
    host = workspace.host_platform()
    editor = Path(os.environ["UE_ROOT"]) / "Engine/Binaries" / host.name / host.editor
    if args.visible_seconds:
        with live(editor, args.port, visible=True, world=args.debug_world) as (service, client, folder):
            deadline = time.monotonic() + args.visible_seconds
            while time.monotonic() < deadline and client.poll() is None and not (folder / "finish").exists():
                time.sleep(.5)
    else:
        verify(editor, args.port)
