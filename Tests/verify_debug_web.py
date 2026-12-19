"""使用真实浏览器验证调参页交互。测试 HTTP 服务与游戏共用，权威结果使用确定性样例。"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from threading import Thread

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Scripts"))
import debug_tools


class Fixture:
    def __init__(self):
        self.log = []
        self.camera = dict(domain="Camera", key="Camera.BaseFovDeg", label="地表视野", policy="本机",
                           unit="°", min=45, max=140, value=90, baseline=90, step=1,
                           integer=False, local=True, revision=0)
        self.placement = dict(domain="Placement", key="Building.SnapEnterCm", label="吸附进入",
                              policy="下次选位", unit="cm", min=0, max=50, value=10, baseline=10,
                              step=1, integer=False, local=False, revision=0)

    def state(self):
        return dict(session=1, writer=len(self.log) < 4, last={}, parameters=[self.camera, self.placement])

    def apply(self, batch):
        self.log.append(batch)
        p = self.camera if self.camera["key"] in batch["values"] else self.placement
        if len(self.log) == 3:
            # 模拟另一个已获授权的工具抢先应用一组新值。
            self.placement.update(value=11, revision=1)
        if p["revision"] != batch["base"]:
            return dict(request=len(self.log), status="Stale", detail="版本已变化")
        p["revision"] += 1
        n = batch["values"][p["key"]]
        p["value"] = p["baseline"] if n is None else n
        return dict(request=len(self.log), status="Applied", detail="")


# 在临时页面加入驱动脚本，只走用户实际可用的输入与按钮。
DRIVER = r"""
(async () => {
    const q = sel => document.querySelector(sel);
    async function waitFor(check, description) {
        for (let i=0; i<125; ++i) {
            if (check()) return;
            await new Promise(resolve => setTimeout(resolve, 20));
        }
        throw Error(description);
    }
    function edit(selector, number) {
        const field = q(selector);
        field.value = number;
        field.dispatchEvent(new Event("input", {bubbles:true}));
    }
    try {
        await waitFor(() => q(".exact"), "首组没有输入框");
        if (location.hash || q(".exact").value !== "90") throw Error("会话清理或初始值错误");
        edit(".exact", 160);
        if (!q("#apply").disabled) throw Error("越界仍可提交");
        edit(".slider", 100);
        if (q(".exact").value !== "100") throw Error("滑块和输入框未联动");
        q("#apply").click();
        await waitFor(() => q(".values").textContent.includes("当前 100"), "提交后值未更新");
        q(".reset").click();
        q("#apply").click();
        await waitFor(() => q(".values").textContent.includes("当前 90"), "未恢复基线");
        edit("#search", "吸附");
        edit(".exact", 14);
        q("#apply").click();
        await waitFor(() => !q("#rebase").hidden, "未提示版本冲突");
        if (!q("#apply").disabled || !q("#changes").textContent.includes("11  →  14"))
            throw Error("冲突时未展示原草稿与新值");
        q("#rebase").click();
        q("#apply").click();
        await waitFor(() => q(".values").textContent.includes("当前 14"), "人工核对后未生效");
        if (!q(".exact").disabled || !q(".slider").disabled || !q(".reset").disabled)
            throw Error("授权撤销后全服字段仍可修改");
        document.body.dataset.test = "passed";
    } catch (error) {
        document.body.dataset.test = "failed-" + error.message;
    }
})();
"""


def browser():
    options = [os.environ.get("GH_WEB_BROWSER"), shutil.which("google-chrome"),
               shutil.which("chromium"), shutil.which("msedge"),
               r"C:\Program Files\Google\Chrome\Application\chrome.exe",
               r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"]
    for item in options:
        if item and Path(item).is_file():
            return item
    raise RuntimeError("需要 Chrome、Chromium 或 Edge，可设置 GH_WEB_BROWSER 指定可执行文件")


def run(folder):
    site = folder / "site"
    site.mkdir()
    for name in ("app.js", "style.css", "index.html"):
        shutil.copyfile(debug_tools.WEB / name, site / name)
    page = site / "index.html"
    page.write_text(page.read_text(encoding="utf-8").replace(
        "</head>", '<script src="/exercise.js" defer></script></head>'), encoding="utf-8")
    (site / "exercise.js").write_text(DRIVER, encoding="utf-8")
    fixture = Fixture()
    previous = debug_tools.WEB
    try:
        debug_tools.WEB = site
        server, url = debug_tools.server(fixture)
    finally:
        debug_tools.WEB = previous

    class Entry(server.RequestHandlerClass):
        def do_GET(self):
            if self.path != "/start":
                return super().do_GET()
            self.send_response(302)
            self.send_header("Location", url)
            self.end_headers()

    server.RequestHandlerClass = Entry
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        command = [browser(), "--headless", "--disable-gpu", "--no-first-run", "--no-default-browser-check",
                   "--disable-background-networking", "--disable-component-update", "--disable-sync",
                   f"--user-data-dir={folder / 'profile'}", "--virtual-time-budget=12000", "--dump-dom",
                   url.split("/#")[0] + "/start"]
        result = subprocess.run(command, capture_output=True, timeout=45,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        dom = result.stdout.decode("utf-8", errors="replace")
        if result.returncode or 'data-test="passed"' not in dom:
            detail = dom.partition('data-test="')[2].partition('"')[0]
            raise RuntimeError(f"浏览器测试未通过，退出码 {result.returncode}，{detail or '未完成页面交互'}")
        assert fixture.log == [
            {"base": 0, "values": {"Camera.BaseFovDeg": 100}},
            {"base": 1, "values": {"Camera.BaseFovDeg": None}},
            {"base": 0, "values": {"Building.SnapEnterCm": 14}},
            {"base": 1, "values": {"Building.SnapEnterCm": 14}},
        ]
        print("调参网页真浏览器通过，已核对会话、滑块、数字输入、恢复、筛选、冲突与只读权限")
    finally:
        server.shutdown()
        worker.join()
        server.server_close()


if __name__ == "__main__":
    base = ROOT / "Saved" / "Tests"
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base, prefix="DebugWeb-") as work:
        run(Path(work))
