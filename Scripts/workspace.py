"""GalaxyHaven 开发入口。依赖路径相对于项目根目录，不改变已有仓库的分支。"""
import argparse
from contextlib import contextmanager, nullcontext
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import secrets
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "GalaxyHaven.uproject"
TOOLS_CONFIG = "Release"
TARGETS = {"editor": "GalaxyHavenEditor", "game": "GalaxyHaven",
           "client": "GalaxyHavenClient", "server": "GalaxyHavenServer"}


class Win64:
    name = "Win64"
    editor = "UnrealEditor.exe"
    launcher = ()
    build_script = "Build.bat"
    # UBT 按安装目录匹配工具集系列，实际补丁版本由 UBT 校验。
    msvc = "14.44.35207"
    build_options = ("-2022", f"-CompilerVersion={msvc}")

    @classmethod
    def cmake_options(cls, unreal):
        return ["-G", "Visual Studio 17 2022", "-A", "x64", "-T", f"v143,version={cls.msvc}"]


class Linux:
    name = "Linux"
    editor = "UnrealEditor"
    launcher = ("bash",)
    build_script = "Linux/Build.sh"
    build_options = ("-buildubt",)
    clang = "20.1.8"
    toolchain = f"v26_clang-{clang}-rockylinux8"

    @classmethod
    def cmake_options(cls, unreal):
        default = unreal / "Engine/Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64" / cls.toolchain
        sdk = Path(os.environ.get("LINUX_MULTIARCH_ROOT") or default).expanduser().resolve()
        root = sdk / "x86_64-unknown-linux-gnu"
        compiler = root / "bin/clang++"
        if not compiler.is_file():
            raise ValueError(f"缺少 {compiler}，请安装 {cls.toolchain} 或设置 LINUX_MULTIARCH_ROOT")
        version = subprocess.check_output([compiler, "--version"], text=True)
        if not re.search(rf"clang version {re.escape(cls.clang)}\b", version):
            raise ValueError(f"需要 Clang {cls.clang}，当前为 {version.strip()}")

        # 规则库和测试程序均使用 UE SDK 的系统头文件与静态 libc++。
        libs = f'"{root}/lib64/libc++.a" "{root}/lib64/libc++abi.a"'
        return [
            f"-DCMAKE_BUILD_TYPE={TOOLS_CONFIG}",
            f"-DCMAKE_CXX_COMPILER={compiler}",
            f"-DCMAKE_SYSROOT={root}",
            "-DCMAKE_CXX_FLAGS=-stdlib=libc++",
            "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -nostdlib++",
            f"-DCMAKE_CXX_STANDARD_LIBRARIES={libs}",
        ]


def host_platform():
    if platform.machine().lower() in ("amd64", "x86_64"):
        if sys.platform == "win32":
            return Win64
        if sys.platform == "linux":
            return Linux
    raise ValueError("仅支持 Windows x64 和 Linux x86_64 原生构建")


def run(*args, environment=None):
    print("+", *args, flush=True)
    with environment or nullcontext() as env:
        subprocess.run(args, check=True, cwd=ROOT, env=env)


def git(path, *args):
    return subprocess.check_output(
        ["git", "-C", path, *args], text=True).strip()


def resolve(config, variable):
    return (ROOT / Path(os.environ.get(variable) or config["path"]).expanduser()).resolve()


def check_published(path, repository, revision):
    # 临时裸仓只使用配置仓库的分支。借用本地对象，既能验证分支祖先，也不改本地引用。
    with tempfile.TemporaryDirectory() as remote:
        git(ROOT, "clone", "--quiet", "--bare", "--no-tags", "--no-local", "--reference", path,
            "--", repository, remote)
        if not git(remote, "for-each-ref", "--count=1", "--format=%(objectname)",
                   f"--contains={revision}", "refs/heads/"):
            raise ValueError(f"GameTools {revision} 不在配置仓库的任何远端分支上")


def prepare_tools(config, locked, setup=False, *, update=False):
    path = resolve(config, "GAMETOOLS_ROOT")
    revision = config["revision"]
    if not re.fullmatch("[0-9a-f]{40}", revision) or config["build_type"] != "static":
        raise ValueError("GameTools 需要完整提交号和 static 构建类型")
    if not path.exists() and setup:
        # 仅对新克隆的目录设置初始版本，已有仓库始终保留本地工作。
        run("git", "clone", "--no-checkout", config["repository"], path)
        run("git", "-C", path, "checkout", "--detach", revision)
    if not (path / ".git").exists() or not (path / "CMakeLists.txt").is_file():
        raise ValueError(f"缺少可构建的 GameTools 仓库 {path}，请运行 Scripts/workspace.py setup 或检查 GAMETOOLS_ROOT")
    head = git(path, "rev-parse", "HEAD")
    dirty = bool(git(path, "status", "--porcelain", "--untracked-files=normal"))
    print(f"GameTools {path} @ {head}" + ("（有本地改动）" if dirty else ""))
    if update:
        if dirty:
            raise ValueError("更新依赖锁需要干净的 GameTools 工作树")
        check_published(path, config["repository"], head)
        revision = head
    elif head != revision or dirty:
        if locked:
            raise ValueError(f"锁定模式需要干净的 GameTools 工作树及提交 {revision}")
        print("开发模式使用本地工作树，与锁定版本存在差异。", file=sys.stderr)
    return path, revision


def update_tools_lock(file, original, revision):
    # 仅替换目标字段，保留原文件的缩进、换行和其他依赖。
    config = json.loads(original)
    old = config["gametools"]["revision"]
    if old == revision:
        if file.read_bytes() != original:
            raise ValueError("构建期间依赖配置已变化，取消更新")
        return
    config["gametools"]["revision"] = revision
    for match in re.finditer(old.encode(), original):
        updated = original[:match.start()] + revision.encode() + original[match.end():]
        if json.loads(updated) == config:
            break
    else:
        raise ValueError("无法定位 gametools.revision")

    pending = file.with_name(file.name + ".lock")
    stream = pending.open("xb")
    try:
        with stream:
            stream.write(updated)
        if file.read_bytes() != original:
            raise ValueError("构建期间依赖配置已变化，取消更新")
        pending.replace(file)
    except BaseException:
        pending.unlink(missing_ok=True)
        raise
    print(f"GameTools 依赖锁已更新 {old} -> {revision}")


def check_tools_install(path, install, manifest, revision):
    # 本次 CMake 安装清单使用完整路径。目录里可能还留有上次安装的旧文件。
    installed = {Path(line).as_posix() for line in manifest.read_text(encoding="utf-8").splitlines()}
    include = re.compile(r'^\s*#\s*include\s*[<"](gametools/[^>"]+)[>"]', re.MULTILINE)
    missing = []
    sources = (file for tree in ("Source", "Tests") for file in (ROOT / tree).rglob("*"))
    for source in sorted(sources):
        if source.suffix.lower() not in (".cpp", ".h", ".hpp", ".inl", ".cxx", ".cc") or not source.is_file():
            continue
        for header in include.findall(source.read_text(encoding="utf-8-sig")):
            file = install / "include" / header
            if file.as_posix() not in installed or not file.is_file():
                missing.append(f"  {source.relative_to(ROOT).as_posix()} -> {header}")
    if missing:
        head = git(path, "rev-parse", "HEAD")
        raise ValueError(f"GameTools 本次安装缺少以下头文件，锁定 {revision}，实际 {head}，"
                         f"安装目录 {install}\n" + "\n".join(missing))


def install_tools(build, install, host):
    # GameTools 强制刷新安装文件。仅当 UE 消费的文件内容完全相同时保留旧时间戳，
    # 避免 UBT 因重复安装而重新编译 Gameplay 或重新链接。
    archive = "GameTools.lib" if host.name == "Win64" else "libGameTools.a"
    files = [install / "lib" / archive, *(install / "include/gametools").rglob("*")]
    previous = {file: (file.stat().st_mtime_ns, hashlib.sha256(file.read_bytes()).digest())
                for file in files if file.is_file() and not file.is_symlink()}
    run("cmake", "--install", build, "--config", TOOLS_CONFIG, "--prefix", install)
    for file, (mtime, digest) in previous.items():
        if not file.is_file() or file.is_symlink():
            continue
        current = file.stat()
        if hashlib.sha256(file.read_bytes()).digest() != digest:
            file.touch()
        elif current.st_mtime_ns != mtime:
            os.utime(file, ns=(current.st_atime_ns, mtime))


@contextmanager
def exclusive_lock(path, conflict):
    with path.open("a+b") as lock:
        try:
            if sys.platform == "win32":
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            raise ValueError(conflict) from exc
        yield


def build_lock(host):
    # 快速启动和完整构建共用缓存与安装包，直到 UBT 使用完安装包才能释放。
    path = ROOT / "Intermediate" / "GameTools" / host.name / ".build.lock"
    path.parent.mkdir(parents=True, exist_ok=True)
    return exclusive_lock(path, f"无法取得构建锁，请检查是否正在构建 {host.name}")


def tools_build_dir(path, host, options):
    # 每个平台复用一个目录。只有 CMake 首次配置读取的参数变化时才重建。
    env = {name: os.environ.get(name, "") for name in (
        "CXX", "CXXFLAGS", "LDFLAGS", "CL", "_CL_", "CMAKE_TOOLCHAIN_FILE",
        "CMAKE_GENERATOR", "CMAKE_GENERATOR_PLATFORM", "CMAKE_GENERATOR_TOOLSET")}
    inputs = json.dumps([str(path), options, env, shutil.which("cmake")], sort_keys=True)
    signature = hashlib.sha256(inputs.encode()).hexdigest()
    build = ROOT / "Intermediate" / "GameTools" / host.name / "current"
    marker = build / ".galaxyhaven-build"
    if build.resolve() != build or marker.is_symlink() or (build / ".git").exists():
        raise ValueError(f"构建路径异常，已保留 {build}")
    if build.exists():
        previous = marker.read_text(encoding="ascii") if marker.is_file() else ""
        if not re.fullmatch("[0-9a-f]{64}", previous):
            raise ValueError(f"无法确认构建目录归属，已保留 {build}")
        if previous == signature:
            return build
        shutil.rmtree(build)
    build.mkdir(parents=True)
    marker.write_text(signature, encoding="ascii")
    return build


def ensure_cmake(unreal):
    bundled = unreal / "Engine/Extras/ThirdPartyNotUE/CMake/bin"
    if not shutil.which("cmake"):
        if not shutil.which("cmake", path=str(bundled)):
            raise ValueError("找不到 CMake，请安装 CMake 或检查 UE_ROOT")
        os.environ["PATH"] = str(bundled) + os.pathsep + os.environ.get("PATH", "")


def build_tools(path, host, unreal, revision, *, verify=True):
    options = host.cmake_options(unreal)
    ensure_cmake(unreal)
    build = tools_build_dir(path, host, options)
    install = ROOT / "BuildArtifacts" / "GameTools" / host.name

    def build_and_test(source, output, *args):
        run("cmake", "-S", source, "-B", output, *options, "-DCMAKE_CXX_STANDARD=20", *args)
        run("cmake", "--build", output, "--config", TOOLS_CONFIG, "--parallel")
        if verify:
            run("ctest", "--test-dir", output, "-C", TOOLS_CONFIG, "--output-on-failure", "--no-tests=error")

    # 清除模块开关覆盖，沿用 GameTools 默认的全部模块。
    build_and_test(path, build, "-UGAMETOOLS_BUILD_*", f"-DBUILD_TESTING={'ON' if verify else 'OFF'}")
    install_tools(build, install, host)
    check_tools_install(path, install, build / "install_manifest.txt", revision)
    if not verify:
        return
    # 让 CMake 的缓存也指向这次安装的聚合库，提前验证 UE 用到的接口。
    build_and_test(ROOT / "Tests", build / "GameTests", f"-DGAMETOOLS_INSTALL={install}",
                   f"-DGameTools_DIR={install / 'lib/cmake/GameTools'}")
    return build / "GameTests"


def export_galaxy(binaries, host, seed, homes):
    from galaxy_preview import render

    program = (binaries / TOOLS_CONFIG / "galaxy_export.exe" if host.name == "Win64"
               else binaries / "galaxy_export")
    atlas = json.loads(subprocess.check_output([program, seed, homes], cwd=ROOT))
    preview = render(atlas)
    output = ROOT / "Saved" / "Galaxy" / f'galaxy-{atlas["seed"]}-{int(homes)}'
    output.parent.mkdir(parents=True, exist_ok=True)
    output.with_suffix(".json").write_text(json.dumps(atlas, ensure_ascii=False, indent=2), encoding="utf-8")
    output.with_suffix(".svg").write_text(preview, encoding="utf-8")
    print("星表", output.with_suffix(".json"))
    print("星图", output.with_suffix(".svg"))


def seed_value(value):
    if not re.fullmatch(r"[0-9]+", value) or int(value) > 0xffffffff:
        raise argparse.ArgumentTypeError("种子须为 0～4294967295 的十进制整数")
    return str(int(value))


def engine(unreal, config):
    root = unreal / "Engine"
    version = root / "Build" / "Build.version"
    if not version.is_file():
        raise ValueError(f"未找到 {version}，请准备 UE 源码并设置 UE_ROOT")
    info = json.loads(version.read_text(encoding="utf-8-sig"))
    actual = f"{info['MajorVersion']}.{info['MinorVersion']}"
    if actual != config["version"]:
        raise ValueError(f"UE 版本为 {actual}，项目要求 {config['version']}")
    return root


def prepare_noise():
    # 单头文件依赖只进入构建缓存，离线重建仍校验内容。
    header = ROOT / "BuildArtifacts/FastNoiseLite/FastNoiseLite.h"
    digest = "47a29750dfe13d15651febd235f3c26b1cc57af7c6e26583b838fd7ab5215dc2"
    if header.is_file() and hashlib.sha256(header.read_bytes()).hexdigest() == digest:
        return
    url = "https://raw.githubusercontent.com/Auburn/FastNoiseLite/v1.1.1/Cpp/FastNoiseLite.h"
    with urlopen(url, timeout=30) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError("FastNoiseLite 1.1.1 的 SHA-256 校验失败")
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_bytes(data)


def prepare_random123():
    # 仅含服务端代码的目标需要计数器随机数。离线重建也核对原始压缩包。
    archive = ROOT / "BuildArtifacts/random123.zip"
    if not archive.is_file():
        with urlopen("https://codeload.github.com/DEShawResearch/random123/zip/refs/tags/v1.14.0",
                     timeout=30) as response:
            data = response.read()
    else:
        data = archive.read_bytes()
    if hashlib.sha256(data).hexdigest() != "65583398d24067bf8c3d9541d625866540cc94a6cf1a4c8ef8fe31b7cf0e04a4":
        raise ValueError("Random123 v1.14.0 的 SHA-256 校验失败")
    if not archive.is_file():
        archive.parent.mkdir(parents=True, exist_ok=True)
        archive.write_bytes(data)
    with zipfile.ZipFile(archive) as source:
        for name in source.namelist():
            relative = name.removeprefix("random123-1.14.0/")
            if name.endswith("/") or not (relative.startswith("include/Random123/") or relative == "LICENSE"):
                continue
            dest = archive.parent / "Random123" / relative
            content = source.read(name)
            if not dest.is_file() or dest.read_bytes() != content:
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(content)


def prepare_mannequin(unreal):
    # UE 模板的包路径固定为 /Game/Characters/Mannequins。在本地准备，避免把引擎素材提交进仓库。
    source = unreal / "Templates/TemplateResources/High/Characters/Content/Mannequins"
    dest = ROOT / "Content/Characters/Mannequins"
    for path in ("Meshes/SKM_Quinn_Simple.uasset", "Anims/Unarmed/ABP_Unarmed.uasset"):
        if not (source / path).is_file():
            raise ValueError(f"未找到 UE 第三人称模板资源 {source / path}，请检查 UE_ROOT 和引擎依赖")
    for folder in ("Meshes", "Rigs", "Materials", "Textures", "Anims/Unarmed"):
        for asset in (source / folder).rglob("*.uasset"):
            if asset.parent.name == "Attack" or asset.stem in ("MM_Dash", "MM_WallJump"):
                continue
            target = dest / asset.relative_to(source)
            if not target.exists():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(asset, target)


def build_target(root, host, name, *options):
    script = root / "Build/BatchFiles" / host.build_script
    run(*host.launcher, script, name, host.name, "Development", f"-Project={PROJECT}",
        "-WaitMutex", *host.build_options, *options)


NO_MCP = "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"
TEST_FLAGS = ("-unattended", "-nosplash", "-nosound", "-NoLiveCoding", "-NoPause", NO_MCP)


def find_editor(*, commandlet=False):
    config = json.loads((ROOT / "dependencies.yaml").read_text(encoding="utf-8"))
    unreal = resolve(config["unreal"], "UE_ROOT")
    local = ROOT.parent / "ThirdPart/UnrealEngine"
    if not os.environ.get("UE_ROOT") and not (unreal / "Engine").is_dir() and (local / "Engine").is_dir():
        unreal = local
    host = host_platform()
    binary = "UnrealEditor-Cmd.exe" if commandlet and host is Win64 else host.editor
    editor = engine(unreal, config["unreal"]) / "Binaries" / host.name / binary
    if not editor.is_file():
        raise ValueError("请先编译 UnrealEditor 和 GalaxyHavenEditor")
    return editor


def stop_processes(processes, timeout=30):
    items = list(processes.values()) if isinstance(processes, dict) else list(processes)
    for proc in reversed(items):
        if proc.poll() is None:
            proc.terminate()
    for proc in items:
        try:
            proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def wait_for_server(server, log, timeout=120):
    # 引擎可能在首选端口被占用时改用相邻端口，只连接本次启动的服务端。
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if server.poll() is not None:
            raise ValueError(f"联调服务端提前退出，请检查 {log}")
        if log.is_file():
            match = re.search(rb"GameNetDriver .*IpNetDriver listening on port (\d+)\r?\n", log.read_bytes())
            if match:
                return "127.0.0.1:" + match[1].decode("ascii")
        time.sleep(0.25)
    raise ValueError(f"等待联调服务端监听超时，请检查 {log}")


def character_names(value):
    names = value.lower().split(",")
    if len(names) != 2 or len(set(names)) != 2 or any(not re.fullmatch("[a-z0-9_-]{1,32}", n) for n in names):
        raise argparse.ArgumentTypeError("请指定两个不同的角色编号，用英文逗号分隔。限 1 至 32 位字母、数字、下划线或短横线")
    return "+".join(names)


def player_tickets(count=2):
    return {f"Client{i+1}": secrets.token_hex(32) for i in range(count)}


def player_env(name, players):
    # 专服拿本局名单，每个客户端只能继承自己的凭据。调试授权单独分配。
    env = os.environ.copy()
    for key in ("GH_PLAYER_TICKETS", "GH_PLAYER_TICKET", "GH_DEBUG_TICKET", "GH_DEBUG_TICKET_2", "GH_SERVER_STOP_FILE"):
        env.pop(key, None)
    if name == "Server":
        env["GH_PLAYER_TICKETS"] = ",".join(players.values())
    else:
        env["GH_PLAYER_TICKET"] = players[name]
    return env


@contextmanager
def standalone_env(mode, port, slot):
    # 分开启动时没有共同的父进程。凭据仅供同一本机用户重连，不进入工程、日志或启动参数。
    path = Path.home() / ".galaxyhaven" / f"{port}.session"
    if mode == "client":
        try:
            players = json.loads(path.read_text(encoding="ascii"))
        except FileNotFoundError:
            raise ValueError(f"本机端口 {port} 没有可用的玩家槽，请先运行 run server") from None
        yield player_env(f"Client{slot}", players)
        return

    # 锁随启动器退出释放。只有新服取得锁，才可替换异常退出遗留的旧凭据。
    path.parent.mkdir(mode=0o700, exist_ok=True)
    with exclusive_lock(path.with_suffix(".lock"), f"本机端口 {port} 已有会话"):
        players = player_tickets()
        with tempfile.NamedTemporaryFile("w", encoding="ascii", dir=path.parent, delete=False) as out:
            json.dump(players, out)
        Path(out.name).replace(path)
        try:
            yield player_env("Server", players)
        finally:
            path.unlink(missing_ok=True)


def debug_launch(name, players, ticket, *, auto_open=False):
    """仅本次专服和获授权的进程继承凭据。普通游戏进程不启用调试服务。"""
    env = player_env(name, players)
    if ticket:
        env["GH_DEBUG_TICKET"] = ticket
    args = ["-GHDebugTools", f"-GHDebugInstance={name}"]
    if auto_open:
        args.append("-GHDebugWindow")
    return args, env


def log_directory():
    # 新检出的工程尚未启动过 UE，联机脚本要先准备好各场景的日志父目录。
    logs = ROOT / "Saved/Logs"
    logs.mkdir(parents=True, exist_ok=True)
    return logs


def choose_clients():
    print("\n本机全物品测试，按 B 建造，按 J 进入营地工作台，按 Tab 查看背包")
    print("[1] 启动一个客户端")
    print("[2] 启动两个客户端，连接同一颗星球")
    while True:
        answer = input("请选择客户端数量，直接回车默认 1 个：").strip() or "1"
        if answer in ("1", "2"):
            return int(answer)
        print("请输入 1 或 2。")


def server_session():
    session = Path(tempfile.mkdtemp(prefix="NetDebug-", dir=log_directory()))
    print("本次联调日志", session, flush=True)
    return session


def start_server(args, env, session):
    # Ctrl+C 由启动器处理，避免终端同时中断 UE 的保存流程。
    group = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {"start_new_session": True}
    env["GH_SERVER_STOP_FILE"] = str(session / "stop")
    log = session / "Server.log"
    return subprocess.Popen([*args, f"-abslog={log}"], cwd=ROOT, env=env, **group), log


def stop_server(server, session):
    # Windows 的 terminate 会跳过 UE 模块析构，必须让专服自己完成存档和关服。
    try:
        if server.poll() is None:
            (session / "stop").touch()
        if server.wait(timeout=30) != 0:
            raise ValueError(f"专服异常退出，请检查 {session / 'Server.log'}")
        receipt = session / "stop.ok"
        if not receipt.is_file() or receipt.read_bytes() != b"ok":
            raise ValueError(f"专服未确认正常停服，请检查存档和 {session / 'Server.log'}")
    except (OSError, subprocess.TimeoutExpired) as error:
        if server.poll() is None:
            server.kill()
            server.wait()
        raise ValueError(f"专服未能正常关闭，请检查 {session / 'Server.log'}") from error


def run_server(*args, environment):
    session = server_session()
    with environment as env:
        server, _ = start_server(args, env, session)
        try:
            while server.poll() is None:
                time.sleep(.25)
        except KeyboardInterrupt:
            print("正在保存并关闭专服……", flush=True)
        stop_server(server, session)


def run_multiplayer(editor, server_args, *, play_clients=None, debug_window=False, debug_web=False, replay=None, record=False):
    session = server_session()
    clients = []

    players = player_tickets(play_clients or 2)
    persistent = any(arg.startswith("-GHCharacters=") for arg in server_args)
    if persistent and (debug_window or debug_web or replay or record):
        raise ValueError("正式角色与调试会话不能混用")
    ticket = None if persistent else secrets.token_hex(32)
    bridge = secrets.token_hex(16) if debug_web or replay else None

    def start(name, *args):
        log = session / f"{name}.log"
        # 联调进程不争用同一 MCP 监听端口，保留用户原有编辑器设置。
        no_mcp = NO_MCP
        if persistent:
            env = player_env(name, players)
        else:
            flags, env = debug_launch(name, players, ticket if name != "Client2" else None,
                                      auto_open=debug_window and name == "Client1")
            args = (*args, *flags)
        if name == "Server":
            return start_server([editor, PROJECT, *args, no_mcp], env, session)
        if "-GHTestHome" in server_args:
            args = (*args, "-GHTestHome")
        if name == "Client2":
            args = (*args, "-GHSecondPlayer")
        if record and name == "Client1":
            args = (*args, "-GHDebugRecord")
        if bridge and name == "Client1":
            args = (*args, f"-GHDebugBridge={bridge}")
        process = subprocess.Popen([editor, PROJECT, *args, no_mcp, f"-abslog={log}"], cwd=ROOT, env=env)
        return process, log

    server, log = start("Server", *server_args, "-MULTIHOME=127.0.0.1")
    try:
        address = wait_for_server(server, log)
        windows = [("-ResX=1280", "-ResY=720")] if play_clients == 1 else [
            ("-ResX=900", "-ResY=600", f"-WinX={x}", "-WinY=60") for x in (20, 960)
        ]
        print(f"本机专服 {address} 已就绪，正在启动 {len(windows)} 个客户端。", flush=True)
        for index, window in enumerate(windows, 1):
            name = f"Client{index}"
            clients.append(start(name, address, "-game", "-d3d11", "-windowed", *window,
                                 f"-GameUserSettingsIni={session / (name + '.ini')}"))
        if play_clients is not None:
            # 启动所有窗口后再等待。关闭其中一个窗口时，另一个仍可继续游戏。
            failed = [log for client, log in clients if client.wait() != 0]
            if failed:
                raise ValueError(f"游戏客户端异常退出，请检查 {failed[0]}")
        elif bridge:
            import debug_tools
            first, _ = clients[0]
            connection = debug_tools.Bridge(ROOT / "Saved/DebugTools/Bridge" / bridge)
            if replay:
                from debug_replay import replay as run_replay
                run_replay(connection, replay, first)
            if debug_web:
                debug_tools.serve(connection, first)
    except (OSError, ValueError, KeyboardInterrupt):
        stop_processes([client for client, _ in clients])
        if server.poll() is None:
            stop_server(server, session)
        raise
    if play_clients is not None:
        stop_server(server, session)


def check_data_sources():
    for source in sorted((ROOT / "GameData").rglob("*.csv")):
        try:
            source.read_text(encoding="utf-8-sig")
        except UnicodeDecodeError as exc:
            raise ValueError(f"{source} 需要保存为 UTF-8") from exc
    # 两种模式均先核对键、真实引用和索引，失败时不会启动 Editor 或写入资产。
    run(sys.executable, "-B", ROOT / "Tests/check_debug_catalog.py")


def import_data(editor, check=False, test_home=False):
    run(editor, PROJECT, "-run=GHImportData", "-unattended", "-nosplash", "-nosound", "-nullrhi",
        "-NoLiveCoding", "-NoPause", "-stdout", "-UTF8Output", "-log=GHImportData.log",
        *(["-CheckOnly"] if check else []), *(["-GHTestHome"] if test_home else []))


def ensure_world_data(editor, test_home=False):
    """地图存在不能证明表已同步。复用导入器逐字段比较，只保存有差异的资产。"""
    check_data_sources()
    import_data(editor, test_home=test_home)


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="action", required=True)
    setup = commands.add_parser("setup")
    build = commands.add_parser("build")
    data = commands.add_parser("data", help="从 GameData 更新 UE DataTable，检查并补齐缺失的野兽战术树")
    data.add_argument("--test-home", action="store_true", help="额外校验开发家园 H1 地图")
    data.add_argument("--check", action="store_true", help="只校验 CSV、业务引用、DataTable 和野兽战术树，不写资产")
    galaxy = commands.add_parser("galaxy", help="生成 JSON 星表和 SVG 预览")
    galaxy.add_argument("--seed", type=seed_value, default="2026", help="世界种子，0～4294967295")
    galaxy.add_argument("--homes", choices=list("01234"), default="0", help="预览家园数，默认只显示公共星图")
    versions = build.add_mutually_exclusive_group()
    for command in (setup, versions, galaxy):
        command.add_argument("--locked", action="store_true", help="严格校验 GameTools 版本和本地改动")
    versions.add_argument("--update-lock", action="store_true", help="仅 build all 全部通过后锁定已推送的 GameTools 提交")
    build.add_argument("target", nargs="?", choices=["tools", "all", *TARGETS])
    launch = commands.add_parser("run")
    launch.add_argument("mode", choices=["play", "editor", "client", "server", "multiplayer", "building"])
    launch.add_argument("--test-home", action="store_true", help="独立客户端或编辑器显式加载开发家园目录")
    launch.add_argument("--build-if-needed", action="store_true", help="启动前增量编译 GameTools 和游戏模块")
    launch.add_argument("--debug-web", action="store_true", help="额外开启本机 Web 调参页")
    launch.add_argument("--debug-world", help="从指定预设名提取种子和直径，新建测试世界")
    launch.add_argument("--debug-record", action="store_true", help="录制首端已确认的参数修改")
    launch.add_argument("--debug-replay", type=Path, help="从 JSONL 记录重放参数")
    launch.add_argument("--debug-window", action="store_true", help="启动隔离的调试会话并在首端打开调参窗口")
    launch.add_argument("--training", action="store_true", help="本机专服启用战斗训练场")
    launch.add_argument("--all-items", action="store_true", help="本机测试服开局发放全部可用物品")
    launch.add_argument("--clients", choices=("1", "2", "ask"), help="本机游戏窗口数量，默认 1 个，ask 在启动前询问")
    launch.add_argument("--address", default="127.0.0.1:7777", help="分开启动的本机专服和客户端地址")
    launch.add_argument("--characters", type=character_names, help="本机专服的两个稳定角色编号，默认 local1,local2")
    launch.add_argument("--slot", type=int, choices=(1, 2), help="本机客户端玩家槽，重连时沿用，默认 1")
    launch.add_argument("--seed", type=seed_value, help="服务端的银河种子")
    launch.add_argument("--planet", help="公共入口或 H1 测试家园，私人星球须从主星乘船")
    launch.add_argument("--planet-template", help="覆盖星球的默认地貌，须在该星球的可用模板中")
    launch.add_argument("--diameter", type=int, help="指定直径（整米），由专服按星球目录校验")
    args = parser.parse_args()
    update = args.action == "build" and args.update_lock
    if update and args.target != "all":
        parser.error("--update-lock 仅用于 build all")
    host = host_platform()
    # 使用 YAML 1.2 的 JSON 子集，保持 Python 标准库即可读取。
    dependencies = ROOT / "dependencies.yaml"
    original = dependencies.read_bytes()
    config = json.loads(original)
    unreal = resolve(config["unreal"], "UE_ROOT")
    if args.action == "data":
        check_data_sources()
        import_data(find_editor(commandlet=True), args.check, args.test_home)
        return
    if args.action == "run":
        extra_debug = bool(args.debug_web or args.debug_world or args.debug_replay or args.debug_record)
        if extra_debug and args.mode != "multiplayer":
            parser.error("Web、预设世界、录制和回放仅用于本机一服双端")
        args.debug_window |= extra_debug
        if (args.debug_window or args.training) and args.mode not in ("play", "building", "multiplayer"):
            parser.error("--debug-window 和 --training 仅适用于本机联调")
        if args.all_items and args.mode not in ("play", "multiplayer"):
            parser.error("--all-items 仅适用于 run play 或 run multiplayer")
        # UE 专服默认串行执行 ParallelFor。整球区块只读同一份快照，可按区块并行。
        server_flags = ["-useperfthreads"]
        # 每次启动重发临时票。专服按名单绑定独立于票据和端口的角色，测试场与物品注入不写正式档。
        persistent = (args.mode in ("play", "server", "multiplayer") and not args.debug_window and
                      not args.all_items and not args.training and
                      args.planet in (None, "C") and args.diameter is None and not args.planet_template)
        if args.characters and not persistent:
            parser.error("--characters 仅适用于正式主星入口的 play、server 或 multiplayer")
        if persistent:
            server_flags.append("-GHCharacters=" + (args.characters or "local1+local2"))
        if args.training:
            server_flags.append("-GHCombatTraining")
        if args.all_items:
            server_flags.append("-GHAllItems")
        if args.clients is not None and args.mode != "play":
            parser.error("--clients 仅用于 run play")
        if args.slot is not None and args.mode != "client":
            parser.error("--slot 仅用于 run client")
        if args.seed and args.mode not in ("play", "server", "multiplayer", "building"):
            parser.error("只有服务端可以指定银河种子")
        if args.mode == "building" and args.planet is None:
            args.planet = "H1"
        if args.test_home and args.mode not in ("client", "editor"):
            parser.error("独立客户端与编辑器使用 --test-home，专服使用 --planet H1")
        if args.planet == "H1" or args.debug_world:
            server_flags.append("-GHTestHome")
        if args.planet is not None or args.planet_template is not None or args.diameter is not None:
            if args.mode not in ("play", "server", "multiplayer", "building"):
                parser.error("只有服务端可以指定星球、模板与直径")
            if args.debug_world:
                parser.error("--debug-world 已指定家园参数，不能再指定星球、模板与直径")
            for key, value in (("GHPlanet", args.planet), ("GHPlanetTemplate", args.planet_template)):
                if value is not None:
                    if not re.fullmatch(r"[A-Za-z0-9_-]+", value):
                        parser.error("星球与模板编号只接受英文、数字、下划线和短横线")
                    server_flags.append(f"-{key}={value}")
            if args.diameter is not None:
                if not 0 < args.diameter <= 0x7fffffff:
                    parser.error("直径须为 32 位正整数")
                server_flags.append(f"-GHPlanetDiameter={args.diameter}")
        editor = find_editor()
        root = editor.parents[2]
        if args.build_if_needed:
            # 本机专服和客户端共用 Editor 目标。由 UBT 检查依赖，失败时 run 会抛错并阻止启动。
            print("正在增量编译 GameTools 和游戏模块……", flush=True)
            tools, revision = prepare_tools(config["gametools"], locked=False)
            project = json.loads(PROJECT.read_text(encoding="utf-8-sig"))
            modules = [f"-Module={item['Name']}" for item in project["Modules"]
                       if "Editor" in item.get("TargetAllowList", ["Editor"])]
            with build_lock(host):
                build_tools(tools, host, unreal, revision, verify=False)
                build_target(root, host, TARGETS["editor"], "-NoHotReloadFromIDE", "-NoEngineChanges", *modules)
            print("游戏模块已就绪。", flush=True)
        ensure_world_data(editor, args.test_home or "-GHTestHome" in server_flags)
        entry = "/Engine/Maps/Entry" + (f"?GalaxySeed={args.seed}" if args.seed else "")
        if args.mode in ("play", "building"):
            server = [entry, "-server", "-nullrhi", "-port=7777", "-nosplash"]
            if args.mode == "building":
                server.append("-GHFullBag")
            clients = choose_clients() if args.clients == "ask" else int(args.clients or 1)
            run_multiplayer(editor, server + server_flags, play_clients=clients, debug_window=args.debug_window)
        elif args.mode == "multiplayer":
            server = [entry, "-server", "-log", "-port=7777", *server_flags]
            if args.debug_world:
                import debug_tools
                server.extend(debug_tools.world_args(ROOT, args.debug_world))
            run_multiplayer(editor, server, debug_window=args.debug_window,
                            debug_web=args.debug_web, replay=args.debug_replay, record=args.debug_record)
        elif args.mode in ("client", "server"):
            match = re.fullmatch(r"127\.0\.0\.1:([1-9][0-9]{0,4})", args.address)
            if not match or int(match[1]) > 65535:
                parser.error("本机玩家槽仅支持 127.0.0.1:端口")
            port = int(match[1])
            flags = ([args.address, "-game", "-log"] if args.mode == "client" else
                     [entry, "-server", "-log", f"-port={port}", "-MULTIHOME=127.0.0.1",
                      "-ini:Engine:[/Script/OnlineSubsystemUtils.IpNetDriver]:MaxPortCountToTry=0", *server_flags])
            if args.test_home:
                flags.append("-GHTestHome")
            launch = run_server if args.mode == "server" else run
            launch(editor, PROJECT, *flags, environment=standalone_env(args.mode, port, args.slot or 1))
        else:
            run(editor, PROJECT, *(["-GHTestHome"] if args.test_home else []))
        return
    cfg = config["gametools"]
    if args.action == "setup":
        prepare_tools(cfg, args.locked, setup=True)
        prepare_noise()
        print("GameTools 和 FastNoiseLite 就绪。UE 源码路径", unreal)
        return
    with build_lock(host):
        tools, revision = prepare_tools(cfg, args.locked, update=update)
        binaries = build_tools(tools, host, unreal, revision)
        if args.action == "galaxy":
            export_galaxy(binaries, host, args.seed, args.homes)
            return
        args.target = args.target or "all"
        if args.target == "tools":
            return
        root = engine(unreal, config["unreal"])
        prepare_noise()
        if args.target != "client":
            prepare_random123()
        if args.target != "server":
            prepare_mannequin(unreal)
        selected = TARGETS.values() if args.target == "all" else [TARGETS[args.target]]
        for name in selected:
            build_target(root, host, name)
            if name == TARGETS["editor"]:
                ensure_world_data(root / "Binaries" / host.name / host.editor)
        if update:
            prepare_tools(dict(cfg, revision=revision), locked=True)
            update_tools_lock(dependencies, original, revision)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        sys.exit(f"GalaxyHaven 构建或启动失败 — {exc}")
