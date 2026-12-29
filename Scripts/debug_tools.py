"""本机调试窗口的可选外部适配器。只转交参数，不执行指令。"""
import json
import math
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import secrets
import time
import webbrowser

WEB = Path(__file__).with_name("DebugWeb")


def unique(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("字段重复")
    return result


def world_args(root, name):
    if not name:
        return []
    if not name.isalnum() and not name.replace("-", "").replace("_", "").isalnum():
        raise ValueError("新世界预设名仅允许文字、数字、横线和下划线")
    path = root / "Saved/DebugTools/Presets" / (name + ".json")
    if path.stat().st_size > 262144:
        raise ValueError("预设过大")
    preset = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique)
    if preset.get("schemaVersion") != 1:
        raise ValueError("预设版本不兼容")
    groups = [g for g in preset["groups"] if g.get("domain") == "World" and g.get("scope") == "World"]
    if len(groups) != 1:
        raise ValueError("需要一组新世界参数")
    values = groups[0]["values"]
    args = []
    rules = {"World.TerrainSeed": (0, 4294967295, "GHDebugTerrainSeed"),
             "World.DiameterM": (1, 2147483647, "GHDebugDiameter")}
    if not values or not values.keys() <= rules.keys():
        raise ValueError("未知的新世界字段")
    for key, value in values.items():
        low, high, flag = rules[key]
        if type(value) not in (float, int) or not low <= value <= high or value != int(value):
            raise ValueError(f"{key} 必须为 {low} 至 {high} 之间的整数")
        args.append(f"-{flag}={int(value)}")
    return args


def read_json(path):
    # UE 在 Windows 上替换同名文件时，旧文件消失与新文件可读之间可能隔开一瞬。
    for delay in (.005, .01, .02, .04, None):
        try:
            return json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique)
        except (FileNotFoundError, PermissionError):
            if delay is None:
                raise
            time.sleep(delay)


class Bridge:
    def __init__(self, folder):
        self.folder = folder
        self.inflight = None

    def state(self):
        return read_json(self.folder / "state.json")

    def apply(self, batch):
        if not isinstance(batch, dict) or set(batch) != {"base", "values"}:
            raise ValueError("请求格式错误")
        values = batch["values"]
        if type(batch["base"]) is not int or not 0 <= batch["base"] <= 2147483647:
            raise ValueError("基版无效")
        if not isinstance(values, dict) or not 1 <= len(values) <= 64:
            raise ValueError("请提交 1 至 64 项参数")
        if any(len(k) > 100 or (v is not None and (type(v) not in (int, float) or not math.isfinite(v)))
               for k, v in values.items()):
            raise ValueError("参数类型无效")
        result = self.folder / "response.json"
        if self.inflight and (not result.exists() or read_json(result)["id"] != self.inflight):
            raise ValueError("上一请求尚未确认")
        # 每个桥只有一个串行写入者。先消费已确认的旧回执，避免轮询与 UE 替换同名文件争用。
        result.unlink(missing_ok=True)
        tag = secrets.token_hex(12)
        temp = self.folder / "request.tmp"
        session = self.state()["session"]
        temp.write_text(json.dumps(dict(batch, id=tag, session=session), allow_nan=False), encoding="utf-8")
        temp.replace(self.folder / "request.json")
        self.inflight = tag
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if result.exists():
                answer = read_json(result)
                if answer["id"] == tag:
                    self.inflight = None
                    return answer
            time.sleep(.05)
        raise TimeoutError("等待客户端回执超时，请先核对状态")


def server(bridge):
    token = secrets.token_urlsafe(32)

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, status, data, kind="application/json"):
            content = data if isinstance(data, bytes) else json.dumps(data, allow_nan=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", kind + "; charset=utf-8")
            self.send_header("Content-Length", str(len(content)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Referrer-Policy", "no-referrer")
            self.send_header("Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'; style-src 'self' 'unsafe-inline'")
            self.end_headers()
            self.wfile.write(content)

        def handle_api(self):
            if self.headers.get("Host") != authority or self.headers.get("Origin", origin) != origin:
                return self.reply(403, {})
            if self.command == "GET" and self.path in assets:
                return self.reply(200, *assets[self.path])
            if not secrets.compare_digest(self.headers.get("X-GH-Session", "").encode(), token.encode()):
                return self.reply(403, {})
            try:
                if self.command == "GET" and self.path == "/api/state":
                    return self.reply(200, bridge.state())
                if self.command == "POST" and self.path == "/api/apply":
                    length = int(self.headers.get("Content-Length", "0"))
                    if not 0 < length <= 16384 or self.headers.get_content_type() != "application/json":
                        return self.reply(400, {})
                    batch = json.loads(self.rfile.read(length).decode("utf-8"), object_pairs_hook=unique)
                    return self.reply(200, bridge.apply(batch))
                return self.reply(404, {})
            except (ValueError, OverflowError, KeyError) as error:
                return self.reply(400, {"detail": str(error)})
            except OSError:
                return self.reply(503, {"detail": "等待游戏客户端连接或确认"})

        do_GET = do_POST = handle_api

        def setup(self):
            super().setup()
            self.connection.settimeout(6)

    kinds = {".html": "text/html", ".css": "text/css", ".js": "text/javascript"}
    assets = {"/" + path.name: (path.read_bytes(), kinds[path.suffix])
              for path in WEB.iterdir() if path.suffix in kinds}
    assets["/"] = assets["/index.html"]
    http = HTTPServer(("127.0.0.1", 0), Handler)
    authority = f"127.0.0.1:{http.server_port}"
    origin = "http://" + authority
    return http, origin + "/#" + token


def serve(bridge, client):
    http, url = server(bridge)
    with http:
        http.timeout = .5
        webbrowser.open_new(url)
        while client.poll() is None:
            http.handle_request()
