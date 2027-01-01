"""无需 UE 即可检查模块、构建目标和依赖锁的基本一致性。"""
import argparse
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Source"
sys.path.insert(0, str(ROOT / "Scripts"))
import workspace
sys.path.insert(0, str(ROOT / "Tests"))
from module_boundaries import PLAY, CLIENT, SERVER, ToolsBoundaryTest, build_violations, game_violations, tools_violations


class BoundaryTest(unittest.TestCase):
    def test_module_dependencies(self):
        project = json.loads((ROOT / "GalaxyHaven.uproject").read_text())
        for module in project["Modules"]:
            name = module["Name"]
            with self.subTest(module=name):
                rules = (SOURCE / name / f"{name}.Build.cs").read_text(encoding="utf-8-sig")
                self.assertEqual([], build_violations(name, rules, module.get("AdditionalDependencies", [])))

    def test_dependency_scope(self):
        private = 'PrivateDependencyModuleNames.Add("GameTools");'
        self.assertEqual([], build_violations(PLAY, private))
        self.assertTrue(build_violations(PLAY, private, [CLIENT]))
        for line in ('PublicDependencyModuleNames.AddRange(new[] { "GameTools" });',
                     'PublicIncludePathModuleNames.Add("GameTools");',
                     'PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));',
                     'PrivateIncludePaths.Add("../GameTools/Private");',
                     'DynamicallyLoadedModuleNames.Add("GalaxyHavenServer");'):
            with self.subTest(line=line):
                self.assertTrue(build_violations(PLAY, private + line))

    def test_dynamic_and_public_references(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for scope in ("Public", "Private"):
                (root / PLAY / scope).mkdir(parents=True)
            (root / PLAY / "Private/OnlyHere.h").write_text('#include <gametools/math/grid.hpp>')
            header = root / PLAY / "Public/Export.h"
            header.write_text(
                'const char* Label = "GalaxyHavenServer"; // /Script/GalaxyHavenClient.X\n'
                'const auto Msg = TEXT("GALAXYHAVENCLIENT_API");\n'
                'LoadObject<UClass>(nullptr, TEXT("/Script/GalaxyHavenGameplay.GHBag"));\n'
                'FModuleManager::LoadModuleChecked<IModuleInterface>(\n  FName(TEXT("galaxyhavenserver")));\n'
                'LoadObject<UClass>(nullptr, TEXT("/Script/GalaxyHavenClient.GHUISubsystem"));\n'
                '#include <gametools/math/grid.hpp>\n#include "OnlyHere.h"\n')
            errors = game_violations(root)
            self.assertEqual([5, 6, 7, 8], sorted(int(e.split(":")[1].split()[0]) for e in errors), errors)

    def test_game_sources(self):
        self.assertEqual([], game_violations(SOURCE))

    def test_server_domain_cycle(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            server = root / SERVER / "Private"
            for name in ("Request", "Production", "Worker"):
                (server / name).mkdir(parents=True)
                (server / name / f"{name}.h").touch()
            (server / "Request/Run.cpp").write_text('#include "Production/Production.h"')
            (server / "Production/Run.cpp").write_text('#include <Worker.h>')
            entry = server / "Worker/Run.cpp"
            entry.write_text('#include "Worker.h"\n// #include "Request/Request.h"')
            self.assertEqual([], game_violations(root))
            entry.write_text('#include "../Request/Request.h"')
            errors = game_violations(root)
            self.assertEqual(len(errors), 1)
            for name in ("Request", "Production", "Worker"):
                self.assertIn(name, errors[0])

    def test_tools_headers(self):
        tools = json.loads((ROOT / "dependencies.yaml").read_text())["gametools"]
        self.assertEqual([], tools_violations(workspace.resolve(tools, "GAMETOOLS_ROOT")))

    def test_forbidden_includes(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            def write(module, path, code=""):
                file = root / module / path
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(code, encoding="utf-8")
            write(PLAY, "Public/GHCommon.h", '#include "Remote/GHMenu.h"\nLoadModule(TEXT("GalaxyHavenServer"));')
            write(PLAY, "Private/GHInternal.h", '#include <gametools/math/grid.hpp>')
            write(CLIENT, "Private/Remote/GHMenu.h", '#include "GHCommon.h"\n # include <GHHost.h>')
            write(SERVER, "Private/GHHost.h", '// #include "GHMenu.h"\n#include "GHInternal.h"')
            write(SERVER, "Private/Tests/Example.inl",
                  '/* #include "GHMenu.h" */\n#include "../../../GalaxyHavenClient/Private/New.h"\n'
                  'class GALAXYHAVENCLIENT_API FBad;\n#include <gametools/math/grid.hpp>')
            errors = game_violations(root)
            self.assertEqual(len(errors), 7, errors)
            for key in ("GHCommon.h:1", "GHCommon.h:2", "GHMenu.h:2", "GHHost.h:2", "Example.inl:2", "Example.inl:3", "Example.inl:4"):
                self.assertTrue(any(key in error for error in errors), key)


class LayoutTest(unittest.TestCase):
    def test_data_checks_bindings_before_editor(self):
        for flags in ([], ["--check"]):
            with patch.object(sys, "argv", ["workspace.py", "data", *flags]), \
                    patch.object(workspace, "run", side_effect=ValueError("绑定错误")) as run:
                with self.assertRaisesRegex(ValueError, "绑定错误"):
                    workspace.main()
                run.assert_called_once_with(sys.executable, "-B", ROOT / "Tests/check_debug_catalog.py")

    def test_log_directory_on_fresh_checkout(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(workspace, "ROOT", Path(temp)):
            logs = Path(temp) / "Saved/Logs"
            self.assertFalse(logs.exists())
            self.assertEqual(workspace.log_directory(), logs)
            previous = logs / "previous.log"
            previous.touch()
            self.assertTrue((workspace.log_directory() / previous.name).is_file())

    def test_modules(self):
        project = json.loads((ROOT / "GalaxyHaven.uproject").read_text())
        modules = {m["Name"]: m for m in project["Modules"]}
        shared = {"GalaxyHaven", "GalaxyHavenGameplay"}
        client, server = "GalaxyHavenClient", "GalaxyHavenServer"
        self.assertEqual(set(modules), shared | {client, server})
        for name in modules:
            self.assertTrue((SOURCE / name / (name + ".Build.cs")).is_file())
        for kind in ("Client", "Server", "Editor", "Game"):
            expected = shared | ({client} if kind == "Client" else
                                 {server} if kind == "Server" else {server, client})
            enabled = {n for n, m in modules.items() if kind in m.get("TargetAllowList", [kind])}
            self.assertEqual(enabled, expected)
            suffix = "" if kind == "Game" else kind
            rules = (SOURCE / f"GalaxyHaven{suffix}.Target.cs").read_text(encoding="utf-8")
            self.assertIn("TargetType." + kind + ";", rules)
            self.assertEqual(set(re.findall(r'"(GalaxyHaven\w*)"', rules)), expected)

    def test_dependencies(self):
        config = json.loads((ROOT / "dependencies.yaml").read_text())
        self.assertRegex(config["gametools"]["revision"], r"^[a-f0-9]{40}$")
        self.assertEqual(config["gametools"]["build_type"], "static")
        self.assertEqual(config["gametools"]["path"], "../GameTools")
        self.assertEqual(config["unreal"]["path"], "../UnrealEngine")
        self.assertFalse((ROOT / ".gitmodules").exists())
        self.assertTrue((SOURCE / "ThirdParty/GameTools/GameTools.Build.cs").is_file())


class ToolsDependencyTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.tools = self.root / "GameTools"
        (self.tools / ".git").mkdir(parents=True)
        (self.tools / "CMakeLists.txt").touch()
        self.config = {"path": str(self.tools), "revision": "a" * 40, "build_type": "static", "repository": "remote"}
        self.file = self.root / "dependencies.yaml"
        self.dependencies = {"unreal": {"path": "UE", "revision": "a" * 40}, "gametools": self.config}
        self.original = (json.dumps(self.dependencies) + "\r\n").encode()
        self.file.write_bytes(self.original)
        self.candidate = "b" * 40
        self.clean = [self.candidate, ""]
        self.install = self.root / "install"
        self.manifest = self.root / "install_manifest.txt"
        self.source = self.root / "Source"
        self.source.mkdir()

    def test_lock(self):
        with patch.object(workspace, "resolve", return_value=self.tools), redirect_stdout(StringIO()):
            with self.assertRaisesRegex(ValueError, "完整提交号"):
                workspace.prepare_tools(dict(self.config, revision="abc"), True, False)
            for head, dirty in (("b" * 40, ""), ("a" * 40, " M README.md")):
                with patch.object(workspace, "git", side_effect=[head, dirty]), \
                     self.assertRaisesRegex(ValueError, "锁定模式"):
                    workspace.prepare_tools(self.config, True, False)
                with patch.object(workspace, "git", side_effect=[head, dirty]), redirect_stderr(StringIO()) as err:
                    self.assertEqual(workspace.prepare_tools(self.config, False), (self.tools, "a" * 40))
                    self.assertIn("开发模式", err.getvalue())
            with patch.object(workspace, "git", side_effect=["a" * 40, ""]):
                self.assertEqual(workspace.prepare_tools(self.config, True), (self.tools, "a" * 40))

    def test_published_branch(self):
        # 临时本地远端。候选可以是分支祖先，仅存在于本地或标签中不能锁定。
        def git(*args):
            return workspace.git(self.tools, *args)

        git("init", "-q")
        commit = ("-c", "user.name=Test", "-c", "user.email=test@example.org",
                  "commit", "--no-gpg-sign", "--allow-empty", "-qm")
        git("add", "CMakeLists.txt")
        git(*commit, "base")
        base = git("rev-parse", "HEAD")
        git(*commit, "published")
        remote = self.root / "remote.git"
        git("clone", "-q", "--bare", ".", remote)
        git(*commit, "local")
        local = git("rev-parse", "HEAD")
        checkout = self.root / "fresh"
        with patch.object(workspace, "ROOT", self.root), patch.object(workspace, "resolve", return_value=checkout), \
                redirect_stdout(StringIO()):
            cfg = dict(self.config, repository=remote.name, revision=base)
            workspace.check_published(self.tools, remote.name, base)
            self.assertEqual(workspace.prepare_tools(cfg, locked=True, setup=True), (checkout, base))
        with self.assertRaisesRegex(ValueError, "远端分支"):
            workspace.check_published(self.tools, remote, local)
        git("push", "-q", remote, "HEAD:refs/tags/only")
        with self.assertRaisesRegex(ValueError, "远端分支"):
            workspace.check_published(self.tools, remote, local)

    def test_update_lock_arguments(self):
        for args in (["build"], ["build", "tools"], ["build", "client"], ["setup"],
                     ["galaxy"], ["build", "all", "--locked"]):
            with patch.object(sys, "argv", ["workspace.py", *args, "--update-lock"]), \
                    redirect_stderr(StringIO()), self.assertRaises(SystemExit) as error:
                workspace.main()
            self.assertEqual(error.exception.code, 2)

    def build_all(self, states, *, publish=None, build=None, target=None):
        with patch.object(sys, "argv", ["workspace.py", "build", "all", "--update-lock"]), \
             patch.object(workspace, "resolve", return_value=self.tools), redirect_stdout(StringIO()), \
             patch.multiple(workspace, ROOT=self.root, engine=Mock(return_value=self.root), ensure_world_data=Mock(), prepare_noise=Mock(),
                            prepare_random123=Mock(), prepare_mannequin=Mock()), \
             patch.object(workspace, "git", side_effect=states), \
             patch.object(workspace, "check_published", side_effect=publish) as remote, \
             patch.object(workspace, "build_tools", side_effect=build) as tools, \
             patch.object(workspace, "build_target", side_effect=target) as targets:
            workspace.main()
        remote.assert_called_once_with(self.tools, "remote", self.candidate)
        self.assertEqual(tools.call_args.args[-1], self.candidate)
        self.assertEqual([c.args[2] for c in targets.call_args_list], list(workspace.TARGETS.values()))

    def test_update_lock(self):
        self.build_all(self.clean * 2)
        self.config["revision"] = self.candidate
        expected = (json.dumps(self.dependencies) + "\r\n").encode()
        self.assertEqual(self.file.read_bytes(), expected)
        with patch.object(Path, "replace") as replace:
            self.build_all(self.clean * 2)
            replace.assert_not_called()

    def test_failed_build_keeps_lock(self):
        for reason, states, steps in (
            ("干净", [self.candidate, "?? new.hpp"], {}),
            ("未推送", self.clean, {"publish": ValueError("未推送")}),
            ("缺少头文件", self.clean, {"build": ValueError("缺少头文件")}),
            ("锁定模式", self.clean + ["c" * 40, ""], {}),
            ("锁定模式", self.clean + [self.candidate, " M header.hpp"], {}),
        ):
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                self.build_all(states, **steps)
            self.assertEqual(self.file.read_bytes(), self.original)
        for i, name in enumerate(workspace.TARGETS):
            with self.subTest(target=name), self.assertRaisesRegex(ValueError, "目标失败"):
                self.build_all(self.clean, target=[None] * i + [ValueError("目标失败")])
            self.assertEqual(self.file.read_bytes(), self.original)

    def test_concurrent_edit_kept(self):
        pending = self.root / "dependencies.yaml.lock"
        pending.write_bytes(b"other")
        with self.assertRaises(FileExistsError):
            workspace.update_tools_lock(self.file, self.original, self.candidate)
        self.assertEqual(self.file.read_bytes(), self.original)
        self.assertEqual(pending.read_bytes(), b"other")
        pending.unlink()
        new = self.original + b"\n"
        with self.assertRaisesRegex(ValueError, "配置已变化"):
            self.build_all(self.clean * 2, build=lambda *args: self.file.write_bytes(new))
        self.assertEqual(self.file.read_bytes(), new)
        self.assertFalse(pending.exists())

    def test_installed_headers(self):
        (self.source / "Attack.cpp").write_text('#include <gametools/combat/hit_window.hpp>\n')
        (self.source / "Tests").mkdir()
        (self.source / "Tests/Check.h").write_text('  # include "gametools/voxel/footprint.hpp"\n')
        (self.root / "Tests").mkdir()
        (self.root / "Tests/Consumer.cpp").write_text('#include <gametools/combat/hit_window.hpp>\n')
        hit = self.install / "include/gametools/combat/hit_window.hpp"
        area = self.install / "include/gametools/voxel/footprint.hpp"
        hit.parent.mkdir(parents=True)
        area.parent.mkdir(parents=True)
        # 旧头文件仍在磁盘，新头文件只在清单。两种缺口都应报告。
        hit.touch()
        self.manifest.write_text(f"{area.as_posix()}\n", encoding="utf-8")
        with patch.object(workspace, "ROOT", self.root), patch.object(workspace, "git", return_value="b" * 40):
            with self.assertRaises(ValueError) as failure:
                workspace.check_tools_install(self.tools, self.install, self.manifest, self.config["revision"])
            for detail in ("Attack.cpp", "Tests/Check.h", "Tests/Consumer.cpp", "hit_window.hpp", "footprint.hpp",
                           self.config["revision"], "b" * 40, str(self.install)):
                self.assertIn(detail, str(failure.exception))
            self.manifest.write_text(f"{area.as_posix()}\n{hit}\n", encoding="utf-8")
            area.touch()
            workspace.check_tools_install(self.tools, self.install, self.manifest, self.config["revision"])


class WorkspaceTest(unittest.TestCase):
    def test_seed_range(self):
        for seed in ("0", "2026", "4294967295"):
            self.assertEqual(workspace.seed_value(seed), seed)
        for seed in ("", "-1", "4294967296", "42?other", "+1"):
            with self.assertRaises(argparse.ArgumentTypeError):
                workspace.seed_value(seed)

    def test_native_platforms(self):
        for system, machine, expected in (("win32", "AMD64", "Win64"), ("linux", "x86_64", "Linux")):
            with patch.object(sys, "platform", system), patch("platform.machine", return_value=machine):
                self.assertEqual(workspace.host_platform().name, expected)
        with patch("platform.machine", return_value="arm64"), self.assertRaises(ValueError):
            workspace.host_platform()

    @patch.object(workspace, "run")
    def test_build_targets(self, run):
        scripts = ROOT / "Engine/Build/BatchFiles"
        for name in workspace.TARGETS.values():
            workspace.build_target(ROOT / "Engine", workspace.Win64, name)
            self.assertEqual(run.call_args.args[:4], (scripts / "Build.bat", name, "Win64", "Development"))
            workspace.build_target(ROOT / "Engine", workspace.Linux, name)
            self.assertEqual(run.call_args.args[:5], ("bash", scripts / "Linux/Build.sh", name, "Linux", "Development"))

    @patch.object(workspace, "run_server")
    @patch.object(workspace, "run")
    @patch.object(workspace, "engine", return_value=ROOT / "Engine")
    @patch.object(Path, "is_file", return_value=True)
    def test_launch(self, exists, engine, run, server):
        for host, binary in ((workspace.Win64, "UnrealEditor.exe"), (workspace.Linux, "UnrealEditor")):
            editor = ROOT / "Engine/Binaries" / host.name / binary
            with patch.object(workspace, "host_platform", return_value=host):
                for mode, flag in (("editor", None), ("client", "-game"), ("server", "-server")):
                    with patch.object(sys, "argv", ["workspace.py", "run", mode]):
                        workspace.main()
                    command = (server if mode == "server" else run).call_args.args
                    self.assertEqual(command[:2], (editor, workspace.PROJECT))
                    if flag:
                        self.assertIn(flag, command)
                with patch.object(sys, "argv", ["workspace.py", "run", "server", "--seed", "0"]):
                    workspace.main()
                self.assertIn("/Engine/Maps/Entry?GalaxySeed=0", server.call_args.args)
                self.assertIn("-server", server.call_args.args)

    @patch.object(workspace, "run_multiplayer")
    @patch.object(workspace, "ensure_world_data")
    @patch.object(workspace, "engine", return_value=ROOT / "Engine")
    @patch.object(Path, "is_file", return_value=True)
    def test_debug_sessions_never_open_live_characters(self, exists, engine, prepare, launch):
        for option in ([], ["--debug-window"], ["--debug-web"], ["--debug-record"], ["--debug-replay", "test.jsonl"],
                       ["--training"], ["--all-items"], ["--planet", "H1"], ["--diameter", "500"]):
            with self.subTest(option=option), patch.object(sys, "argv", ["workspace.py", "run", "multiplayer", *option]):
                workspace.main()
                flags = launch.call_args.args[1]
                self.assertEqual(any(flag.startswith("-GHCharacters=") for flag in flags), not option)

    @patch.object(workspace, "run_server")
    @patch.object(workspace, "run")
    @patch.object(workspace, "engine", return_value=ROOT / "Engine")
    @patch.object(Path, "is_file", return_value=True)
    def test_planet_launch(self, exists, engine, run, server):
        def launch(mode, *args):
            with patch.object(sys, "argv", ["workspace.py", "run", mode, *args]):
                workspace.main()
            command = (server if mode == "server" else run).call_args.args
            return [arg for arg in command if str(arg).startswith("-GHPlanet")]

        # 脚本只检查命令行格式。星球是否可登陆、允许的模板和直径由专服目录判断。
        self.assertEqual(launch("server", "--diameter", "210"), ["-GHPlanetDiameter=210"])
        self.assertEqual(launch("server", "--planet", "A2", "--planet-template", "Forest", "--diameter", "500"),
                         ["-GHPlanet=A2", "-GHPlanetTemplate=Forest", "-GHPlanetDiameter=500"])
        self.assertEqual(launch("server", "--planet", "D6"), ["-GHPlanet=D6"])
        self.assertNotIn("-GHTestHome", server.call_args.args)
        launch("server", "--planet", "H1", "--planet-template", "Arid")
        self.assertIn("-GHTestHome", server.call_args.args)
        launch("client", "--test-home")
        self.assertIn("-GHTestHome", run.call_args.args)
        for args in (("client", "--planet", "A2"), ("server", "--diameter", "4294967496"),
                     ("server", "--planet", "A2 -GHAllItems"), ("server", "--planet-template", ""),
                     ("multiplayer", "--debug-world", "home", "--planet", "A2"),
                     ("multiplayer", "--debug-world", "home", "--diameter", "205")):
            with self.assertRaises(SystemExit), redirect_stderr(StringIO()):
                launch(*args)

    def test_preset_diameter_uses_server_catalog(self):
        import debug_tools
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "Saved/DebugTools/Presets/home.json"
            path.parent.mkdir(parents=True)

            def launch(diameter):
                group = {"domain": "World", "scope": "World", "values": {"World.DiameterM": diameter}}
                path.write_text(json.dumps({"schemaVersion": 1, "groups": [group]}), encoding="utf-8")
                return debug_tools.world_args(Path(root), "home")

            self.assertEqual(launch(500), ["-GHDebugDiameter=500"])
            for value in (0, -1, 200.5, True, 2 ** 31):
                with self.subTest(value=value), self.assertRaises(ValueError):
                    launch(value)

    def test_launch_builds_tools_before_editor(self):
        steps = []
        with patch.object(sys, "argv", ["workspace.py", "run", "editor", "--build-if-needed"]), \
                patch.object(workspace, "engine", return_value=ROOT / "Engine"), \
                patch.object(Path, "is_file", return_value=True), \
                patch.object(workspace, "prepare_tools", return_value=(ROOT, "a" * 40)), \
                patch.object(workspace, "build_lock"), \
                patch.object(workspace, "build_tools", side_effect=lambda *a, **kw: steps.append("tools")) as tools, \
                patch.object(workspace, "ensure_world_data", side_effect=lambda *a: steps.append("data")), \
                patch.object(workspace, "build_target", side_effect=lambda *a: steps.append("editor")), \
                patch.object(workspace, "run", side_effect=lambda *a: steps.append("run")):
            workspace.main()
            self.assertFalse(tools.call_args.kwargs["verify"])
            self.assertEqual(steps, ["tools", "editor", "data", "run"])
            steps.clear()
            tools.side_effect = ValueError("构建失败")
            with self.assertRaisesRegex(ValueError, "构建失败"):
                workspace.main()
            self.assertEqual(steps, [])

    @patch("subprocess.Popen")
    def test_multiplayer(self, popen):
        with tempfile.TemporaryDirectory() as directory, patch.object(workspace, "ROOT", Path(directory)):
            server = Mock()
            server.poll.return_value = None

            def launch(args, cwd, env, **options):
                if "-server" in args:
                    self.assertTrue(options.get("start_new_session") or options.get("creationflags"))
                    Path(args[-1].split("=", 1)[1]).write_bytes(
                        b"LogTrace: Control listening on port 1985\n"
                        b"LogNet: Name:GameNetDriver Def:GameNetDriver IpNetDriver_0 IpNetDriver listening on port 7778\r\n")
                    return server
                return Mock()

            popen.side_effect = launch
            workspace.run_multiplayer("UE", ["/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-log", "-port=7777"])
            commands = [call.args[0] for call in popen.call_args_list]
            host, first, second = commands
            self.assertNotIn("-GHSecondPlayer", first)
            self.assertIn("-GHSecondPlayer", second)
            self.assertIn("-MULTIHOME=127.0.0.1", host)
            self.assertEqual(len({args[-1] for args in commands}), 3)
            for client in (first, second):
                self.assertEqual(client[2:4], ["127.0.0.1:7778", "-game"])
            settings = {arg for client in (first, second) for arg in client[4:]
                        if arg.startswith("-GameUserSettingsIni=")}
            self.assertEqual(len(settings), 2)
            server.terminate.assert_not_called()
            server.wait.assert_not_called()

    def acknowledge_stop(self, popen):
        def saved(timeout):
            request = Path(popen.call_args_list[0].kwargs["env"]["GH_SERVER_STOP_FILE"])
            self.assertTrue(request.exists())
            request.with_suffix(".ok").write_bytes(b"ok")
            return 0
        return saved

    @patch.object(workspace, "wait_for_server", return_value="127.0.0.1:7779")
    @patch("subprocess.Popen")
    def test_last_window_stops_server(self, popen, ready):
        server, first, last = Mock(), Mock(), Mock()
        server.poll.return_value = None
        popen.side_effect = [server, first, last]

        def request():
            return Path(popen.call_args_list[0].kwargs["env"]["GH_SERVER_STOP_FILE"])

        def close_window():
            self.assertFalse(request().exists())
            return 0

        first.wait.side_effect = last.wait.side_effect = close_window
        server.wait.side_effect = self.acknowledge_stop(popen)
        with tempfile.TemporaryDirectory() as directory, patch.object(workspace, "ROOT", Path(directory)), \
             patch.dict(os.environ, {"GH_SERVER_STOP_FILE": "stale"}):
            workspace.run_multiplayer("UE", ["-server", "-GHCharacters=a+b"], play_clients=2)
            self.assertTrue(request().is_relative_to(directory))
        for call in popen.call_args_list[1:]:
            self.assertNotIn("GH_SERVER_STOP_FILE", call.kwargs["env"])
        first.wait.assert_called_once()
        last.wait.assert_called_once()
        server.kill.assert_not_called()

    def test_server_stop_timeout(self):
        server = Mock()
        server.poll.return_value = None
        server.wait.side_effect = [subprocess.TimeoutExpired("UE", 30), 1]
        with tempfile.TemporaryDirectory() as directory, self.assertRaisesRegex(ValueError, "未能正常关闭"):
            workspace.stop_server(server, Path(directory))
        server.kill.assert_called_once()
        self.assertEqual(server.wait.call_count, 2)

    def test_stop_requires_success_and_complete_receipt(self):
        server = Mock()
        for code, receipt in ((0, None), (0, b""), (0, b"o"), (1, b"ok")):
            with self.subTest(code=code, receipt=receipt), tempfile.TemporaryDirectory() as directory:
                server.poll.return_value = server.wait.return_value = code
                if receipt is not None:
                    (Path(directory) / "stop.ok").write_bytes(receipt)
                with self.assertRaisesRegex(ValueError, "异常退出" if code else "未确认正常停服"):
                    workspace.stop_server(server, Path(directory))
        server.kill.assert_not_called()

    def test_standalone_interrupt_waits_for_save(self):
        # 真实子进程延迟回执，确认启动器等待落库期间仍保留本次会话。
        child = """
import os, pathlib, time
stop = pathlib.Path(os.environ["GH_SERVER_STOP_FILE"])
limit = time.monotonic() + 5
while not stop.exists() and time.monotonic() < limit:
    time.sleep(.01)
time.sleep(.35)
assert stop.exists() and pathlib.Path(".galaxyhaven/7777.session").exists()
stop.with_suffix(".ok").write_bytes(b"ok")
"""
        with tempfile.TemporaryDirectory() as directory, patch.object(workspace, "ROOT", Path(directory)), \
             patch.object(Path, "home", return_value=Path(directory)), patch.object(workspace, "time") as clock:
            clock.sleep.side_effect = KeyboardInterrupt
            workspace.run_server(sys.executable, "-c", child, environment=workspace.standalone_env("server", 7777, 1))
            self.assertFalse((Path(directory) / ".galaxyhaven/7777.session").exists())

    @patch("subprocess.Popen")
    @patch.object(workspace, "wait_for_server", return_value="127.0.0.1:7779")
    @patch.object(workspace, "engine", return_value=ROOT / "Engine")
    @patch.object(Path, "is_file", return_value=True)
    @patch.object(workspace, "host_platform", return_value=workspace.Win64)
    def test_single_client(self, host_platform, exists, engine, ready, popen):
        for mode in ("play", "building"):
            for auto_open in (False, True):
                with self.subTest(mode=mode, auto_open=auto_open):
                    popen.reset_mock()
                    self.check_single_client(mode, popen, auto_open)
        popen.reset_mock()
        self.check_single_client("play", popen, False, all_items=True)

    def check_single_client(self, mode, popen, auto_open, all_items=False):
        server, client = Mock(), Mock()
        server.poll.return_value = None
        server.wait.side_effect = self.acknowledge_stop(popen)
        client.wait.return_value = 0
        popen.side_effect = [server, client]
        options = ["--debug-window", "--training"] if auto_open else []
        if all_items:
            options.append("--all-items")
        with tempfile.TemporaryDirectory() as directory, patch.object(workspace, "ROOT", Path(directory)), \
             patch.object(workspace, "ensure_world_data"), \
             patch.object(sys, "argv", ["workspace.py", "run", mode, "--seed", "2026", *options]):
            (Path(directory) / "dependencies.yaml").write_bytes((ROOT / "dependencies.yaml").read_bytes())
            (Path(directory) / "Config").mkdir()
            (Path(directory) / "Config/DefaultGame.ini").write_bytes((ROOT / "Config/DefaultGame.ini").read_bytes())
            workspace.main()
        host, player = [call.args[0] for call in popen.call_args_list]
        self.assertEqual("-GHPlanet=H1" in host, mode == "building")
        self.assertEqual("-GHFullBag" in host, mode == "building")
        self.assertEqual("-GHAllItems" in host, all_items)
        self.assertNotIn("-GHAllItems", player)
        self.assertIn("/Engine/Maps/Entry?GalaxySeed=2026", host)
        persistent = mode == "play" and not auto_open and not all_items
        for command in (host, player):
            self.assertEqual("-GHTestHome" in command, mode == "building")
            self.assertEqual("-GHCharacters=local1+local2" in command, command is host and persistent)
            self.assertEqual("-GHDebugTools" in command, not persistent)
            self.assertEqual("-GHDebugWindow" in command, auto_open and command is player)
            self.assertEqual("-GHCombatTraining" in command, auto_open and command is host)
        tickets = [call.kwargs["env"].get("GH_DEBUG_TICKET") for call in popen.call_args_list]
        self.assertEqual(tickets[0], tickets[1])
        self.assertEqual(bool(tickets[0]), not persistent)
        self.assertIn("-MULTIHOME=127.0.0.1", host)
        self.assertIn("-server", host)
        self.assertNotIn("-GHFullBag", player)
        self.assertEqual(player[2:4], ["127.0.0.1:7779", "-game"])
        client.wait.assert_called_once()
        server.wait.assert_called_once_with(timeout=30)
        server.terminate.assert_not_called()
        server.kill.assert_not_called()

    @patch.object(workspace, "run")
    def test_planet_maps(self, run):
        with tempfile.TemporaryDirectory() as temp, patch.object(workspace, "ROOT", Path(temp)):
            (Path(temp) / "Config").mkdir()
            (Path(temp) / "Config/DefaultGame.ini").write_text(
                '+Planets=(Id="H2",Role=Home,HomeSlot=2)\n+Planets=(Id="A1",Templates=("Forest"))\n')
            maps = Path(temp) / "Content/GalaxyHaven/PlanetHosts"
            maps.mkdir(parents=True)
            (maps / "GH_H1.umap").touch()
            workspace.ensure_world_data("Editor")
            self.assertEqual(run.call_count, 2)
            self.assertIn("-run=GHImportData", run.call_args.args)
            self.assertNotIn("-CheckOnly", run.call_args.args)
            run.reset_mock()
            (maps / "Live").mkdir()
            (maps / "Live/GH_A1.umap").touch()
            (maps / "Live/GH_H2.umap").touch()
            workspace.ensure_world_data("Editor")
            self.assertEqual(run.call_count, 2)
            self.assertIn("-run=GHImportData", run.call_args.args)
            workspace.import_data("Editor", check=True)
            self.assertIn("-CheckOnly", run.call_args.args)
            self.assertNotIn("-GHTestHome", run.call_args.args)
            workspace.import_data("Editor", check=True, test_home=True)
            self.assertIn("-CheckOnly", run.call_args.args)
            self.assertIn("-GHTestHome", run.call_args.args)

    def test_server_not_ready(self):
        server = Mock()
        server.poll.return_value = 1
        with self.assertRaisesRegex(ValueError, "提前退出"):
            workspace.wait_for_server(server, ROOT / "Server.log")
        server.poll.return_value = None
        with self.assertRaisesRegex(ValueError, "超时"):
            workspace.wait_for_server(server, ROOT / "Server.log", timeout=0)

    @patch.object(workspace, "run")
    def test_reject_wrong_clang(self, run):
        with patch.object(Path, "is_file", return_value=True), \
             patch("subprocess.check_output", return_value="clang version 20.1.2"), \
             self.assertRaisesRegex(ValueError, "Clang 20.1.8"):
            workspace.build_tools(ROOT, workspace.Linux, ROOT, "a" * 40)
        run.assert_not_called()

    def test_reinstall_preserves_only_identical_inputs(self):
        with tempfile.TemporaryDirectory() as temp:
            install = Path(temp)
            archive = install / "lib/GameTools.lib"
            header = install / "include/gametools/example.hpp"
            for file in (archive, header):
                file.parent.mkdir(parents=True)
                file.write_bytes(b"old")
                os.utime(file, (1000000000, 1000000000))

            def reinstall(*args):
                archive.write_bytes(b"old")
                header.write_bytes(b"new")
                os.utime(header, (1000000000, 1000000000))

            with patch.object(workspace, "run", side_effect=reinstall):
                workspace.install_tools(install / "build", install, workspace.Win64)
            self.assertEqual(archive.stat().st_mtime, 1000000000)
            self.assertNotEqual(header.stat().st_mtime, 1000000000)
            self.assertEqual(header.read_bytes(), b"new")

    def test_build_lock(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(workspace, "ROOT", Path(temp)):
            with workspace.build_lock(workspace.Win64), self.assertRaisesRegex(ValueError, "构建锁"):
                with workspace.build_lock(workspace.Win64):
                    self.fail("同一平台必须串行构建")
            with workspace.build_lock(workspace.Win64):
                pass

    def test_tools_cache(self):
        def cache(flags):
            with patch.dict(os.environ, CXXFLAGS=flags):
                return workspace.tools_build_dir(ROOT, workspace.Win64, [])

        with tempfile.TemporaryDirectory() as temp, patch.object(workspace, "ROOT", Path(temp).resolve()):
            initial = cache("/DFIRST")
            probe = initial / "probe.obj"
            probe.touch()
            self.assertEqual(initial, cache("/DFIRST"))
            self.assertTrue(probe.exists())
            self.assertEqual(initial, cache("/DSECOND"))
            self.assertFalse(probe.exists())
            (initial / ".galaxyhaven-build").unlink()
            probe.touch()
            with self.assertRaisesRegex(ValueError, "归属"):
                cache("/DTHIRD")
            self.assertTrue(probe.exists())

    @patch.object(workspace, "check_tools_install")
    @patch.object(workspace, "run")
    def test_shared_build_steps(self, run, check):
        for host in (workspace.Win64, workspace.Linux):
            run.reset_mock()
            with tempfile.TemporaryDirectory() as temp, patch.object(workspace, "ROOT", Path(temp).resolve()), \
                    patch.object(workspace.shutil, "which", return_value="cmake"), \
                    patch.object(host, "cmake_options", return_value=["-DTEST_OPTION=ON"]):
                workspace.build_tools(ROOT, host, ROOT, "a" * 40, verify=False)
                quick = [call.args for call in run.call_args_list]
                self.assertEqual([args[1] for args in quick], ["-S", "--build", "--install"])
                self.assertIn("-DBUILD_TESTING=OFF", quick[0])
                check.assert_called_once()
                check.reset_mock()
                run.reset_mock()
                workspace.build_tools(ROOT, host, ROOT, "a" * 40)
            configure, build, test, install, game, game_build, game_test = [call.args for call in run.call_args_list]
            self.assertIn("-DTEST_OPTION=ON", configure)
            self.assertIn("-UGAMETOOLS_BUILD_*", configure)
            self.assertIn("-DBUILD_TESTING=ON", configure)
            self.assertEqual(quick[1], build)
            self.assertEqual(build[:2], ("cmake", "--build"))
            self.assertEqual(test[:2], ("ctest", "--test-dir"))
            self.assertEqual(install[:2], ("cmake", "--install"))
            self.assertEqual(build[2], test[2])
            self.assertEqual(build[2], install[2])
            self.assertEqual(install[-1], Path(temp).resolve() / "BuildArtifacts/GameTools" / host.name)
            check.assert_called_with(ROOT, install[-1], build[2] / "install_manifest.txt", "a" * 40)
            self.assertIn("-DTEST_OPTION=ON", game)
            self.assertIn(f"-DGAMETOOLS_INSTALL={install[-1]}", game)
            self.assertEqual(game_build[2], game_test[2])
            self.assertEqual(game_test[:2], ("ctest", "--test-dir"))
            check.reset_mock()


if __name__ == "__main__":
    unittest.main()
