"""同一组 UE 进程内串行执行可隔离的联机场景。"""
from collections import defaultdict
import re
import time

from journey_logs import log_window, read_log
from journey_peers import verify_results


_RESULT = re.compile(r"Test Completed\. Result=\{(\w+)\}.*?Path=\{([^}]+)\}")


def wait_for_marker(path, marker, processes, timeout=130):
    """等负责该阶段的进程确认现场，失败或提前退出时禁止启动下一端。"""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline and all(p.poll() is None for p in processes):
        data = read_log(path) if path.exists() else ""
        if "No automation tests matched" in data or "Test Completed. Result={Fail" in data:
            break
        if marker in data:
            return True
        time.sleep(.5)
    print(path.name, "未等到", marker)
    return False


def wait_for_tests(tests, processes, *, starts=None, timeout=190):
    """每份日志只读新增的完整行。换图前还须等客户端自动化队列排空。"""
    pending = defaultdict(set)
    for path, name in tests:
        pending[path].add(name)
    offsets = dict(starts or {})
    ready = set()
    for path in pending:
        offsets.setdefault(path, 0)
    failed = False
    deadline = time.monotonic() + timeout
    while pending and time.monotonic() < deadline:
        for path, offset in offsets.items():
            if not path.exists():
                continue
            with path.open("rb") as stream:
                stream.seek(offset)
                chunk = stream.read()
            end = chunk.rfind(b"\n")+1
            if not end:
                continue
            offsets[path] += end
            for line in chunk[:end].decode("utf-8", errors="replace").splitlines():
                if "GHJourney batch ready cases=" in line:
                    ready.add(path)
                if "No automation tests matched" in line or "GHJourney batch failed" in line:
                    print(path.name, line)
                    return False
                if path not in pending:
                    continue
                match = _RESULT.search(line)
                if match and match[2] in pending[path]:
                    print(path.name, match[2], match[1], flush=True)
                    if match[1] != "Success":
                        if len(processes) != 1:
                            return False
                        failed = True
                    pending[path].remove(match[2])
                if not pending[path] and (starts is None or "Automation Test Queue Empty" in line):
                    del pending[path]
        if pending:
            if any(p.poll() is not None for p in processes):
                print("进程提前退出，尚未完成", dict(pending))
                return False
            time.sleep(.25)
    if pending:
        print("等待自动化结果或队列清空超时", dict(pending))
    if starts and not any(starts.values()) and ready != starts.keys():
        print("共用进程支持未就绪，请核对 Editor 构建或使用 --no-reuse", *sorted(starts.keys()-ready))
        return False
    return not pending and not failed


def run_batch(session, cases, clients, processes):
    """先核对旧世界，再由专服通知所有客户端切换。同批任一环节失败即停止。"""
    server = session / "Server.log"
    starts = dict.fromkeys([server, *(session / f"{name}.log" for name in clients)], 0)
    for step, case in enumerate(cases):
        if step:
            starts = {path: path.stat().st_size for path in starts}
            server.with_suffix(f".log.next-{step}").touch(exist_ok=False)
        tests = [(session / f"{name}.log", f"GalaxyHaven.Network.{case}") for name in clients]
        if not wait_for_tests(tests, processes, starts=starts):
            print("未完成", case, "其余场景未执行", *cases[step+1:])
            return False
        with log_window(starts):
            if not verify_results(session, case, clients):
                print("业务核对失败", case, "其余场景未执行", *cases[step+1:])
                return False
        print("通过", case, flush=True)
    return True
