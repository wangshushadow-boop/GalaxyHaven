"""GalaxyHaven 开发入口。依赖路径相对于项目根目录，不改变已有仓库的分支。"""
import argparse
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "GalaxyHaven.uproject"
TARGETS = {"editor": "GalaxyHavenEditor", "game": "GalaxyHaven",
           "client": "GalaxyHavenClient", "server": "GalaxyHavenServer"}


def run(*args):
    print("+", *args, flush=True)
    subprocess.run(args, check=True, cwd=ROOT)


def git(path, *args):
    return subprocess.check_output(
        ["git", "-C", path, *args], text=True).strip()


def resolve(config, variable):
    return (ROOT / Path(os.environ.get(variable) or config["path"]).expanduser()).resolve()


def prepare_tools(config, locked, setup):
    path = resolve(config, "GAMETOOLS_ROOT")
    revision = config["revision"]
    if not re.fullmatch("[0-9a-f]{40}", revision) or config["build_type"] != "static":
        raise ValueError("GameTools 需要完整提交号和 static 构建类型")
    if not path.exists() and setup:
        # 仅对新克隆的目录设置初始版本，已有仓库始终保留本地工作。
        run("git", "clone", "--no-checkout", config["repository"], path)
        run("git", "-C", path, "checkout", "--detach", revision)
    if not (path / ".git").exists() or not (path / "CMakeLists.txt").is_file():
        raise ValueError(f"缺少可构建的 GameTools 仓库 {path}，请运行 ./Scripts/setup.sh 或检查 GAMETOOLS_ROOT")
    head = git(path, "rev-parse", "HEAD")
    dirty = bool(git(path, "status", "--porcelain", "--untracked-files=normal"))
    print(f"GameTools {path} @ {head}" + ("（有本地改动）" if dirty else ""))
    if head != revision or dirty:
        if locked:
            raise ValueError(f"锁定模式需要干净的 GameTools 工作树及提交 {revision}")
        print("开发模式使用本地工作树，与锁定版本存在差异。", file=sys.stderr)
    return path


def build_tools(path):
    build = ROOT / "Intermediate" / "GameTools" / "Linux"
    install = ROOT / "BuildArtifacts" / "GameTools" / "Linux"
    run("cmake", "-S", path, "-B", build, "-DCMAKE_BUILD_TYPE=Release",
        "-DBUILD_TESTING=ON")
    run("cmake", "--build", build, "--config", "Release", "--parallel")
    run("ctest", "--test-dir", build, "-C", "Release", "--output-on-failure", "--no-tests=error")
    run("cmake", "--install", build, "--config", "Release", "--prefix", install)


def engine(config):
    root = resolve(config, "UE_ROOT") / "Engine"
    version = root / "Build" / "Build.version"
    if not version.is_file():
        raise ValueError(f"未找到 {version}，请准备 UE 源码并设置 UE_ROOT")
    info = json.loads(version.read_text(encoding="utf-8-sig"))
    actual = f"{info['MajorVersion']}.{info['MinorVersion']}"
    if actual != config["version"]:
        raise ValueError(f"UE 版本为 {actual}，项目要求 {config['version']}")
    return root


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="action", required=True)
    setup = commands.add_parser("setup")
    build = commands.add_parser("build")
    for command in (setup, build):
        command.add_argument("--locked", action="store_true", help="严格校验 GameTools 版本和本地改动")
    build.add_argument("target", nargs="?", default="all", choices=["tools", "all", *TARGETS])
    launch = commands.add_parser("run")
    launch.add_argument("mode", choices=["editor", "client", "server"])
    launch.add_argument("--address", default="127.0.0.1:7777", help="客户端连接地址")
    args = parser.parse_args()
    if sys.platform != "linux" or platform.machine() != "x86_64":
        raise ValueError("当前游戏构建脚本仅支持 Linux x86_64")
    # 使用 YAML 1.2 的 JSON 子集，保持 Python 标准库即可读取。
    config = json.loads((ROOT / "dependencies.yaml").read_text(encoding="utf-8"))
    if args.action == "run":
        editor = engine(config["unreal"]) / "Binaries/Linux/UnrealEditor"
        if not editor.is_file():
            raise ValueError("请先编译 UnrealEditor 和 GalaxyHavenEditor")
        modes = {"editor": [], "server": ["/Engine/Maps/Entry", "-server", "-log", "-port=7777"],
                 "client": [args.address, "-game", "-log"]}
        run(editor, PROJECT, *modes[args.mode])
        return
    tools = prepare_tools(config["gametools"], args.locked, args.action == "setup")
    if args.action == "setup":
        print("GameTools 就绪。UE 源码路径", resolve(config["unreal"], "UE_ROOT"))
        return
    build_tools(tools)
    if args.target == "tools":
        return
    script = engine(config["unreal"]) / "Build/BatchFiles/Linux/Build.sh"
    selected = TARGETS.values() if args.target == "all" else [TARGETS[args.target]]
    for name in selected:
        run("bash", script, name, "Linux", "Development", f"-Project={PROJECT}", "-WaitMutex")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        sys.exit(f"GalaxyHaven 构建或启动失败 — {exc}")
