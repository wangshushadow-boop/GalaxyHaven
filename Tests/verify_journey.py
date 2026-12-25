"""逐例重启专用服和两个独立图形客户端，验证动作、营地、背包和建造。"""
import argparse
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "Scripts"), str(ROOT / "Tests")]
import workspace
from journey_building import BLUEPRINT, BUILDING, BUILDING_SERVER, SIEGE, SINGLE_BUILDER, STRUCTURE_LOSSES
from journey_logs import read_log
from journey_peers import verify_results

QUICK_CASES = ("Server", "JourneyIsolation", "Catalog", "TransactionReplay")
JOURNEY = ("AirCombo", "HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel", "ArcheryInput", "Firearms", "ArcheryParty", "WildArchery", "ArcheryQuiver", "Archery", "ArcheryInterrupt", "WeaponArt", "PoseMix", "ProductionPose", "CraftAndWear", "HarvestRace", "FightAndLoot", "QuestTradeSkill", "TransactionReplay", "Mill",
           "Actions", "Mount", "BeastAI", "Guard", "MultiHit", "JourneyIsolation", "Catalog", "CatalogReject")
PREVIOUS = ("PlayerSettings", "PoseFallback", "WorkPose", "ToolPose", "Traversal", "PackActions", "Terrain", "FieldPack", "Hotbar", "BlockBridge", "BlockRepair", "Wildlife")
SERVER = ("Inventory.Layout", "Inventory.SurveyPack", "Server.Philox", "Server.TrainingFight", "Server.OrderLoss",
          "Server.ProductionPose", "Server.JourneyRoutes", "Journey.CatalogRules")


DEBUG_CASES = ("DebugSave", "HitDebug", "DebugAnimation", "DebugAnimationJoin", "DebugDisabled", "DebugWorld", "DebugCatalog", "DebugRace", "DebugServer", "DebugLocal", "DebugAuthority", "DebugPlacement", "DebugLateJoin",
               "DebugCombat", "DebugMovement", "DebugSprint", "DebugInspect", "DebugPreset", "DebugDomains", "DebugCommands", "DebugReplay", "CatalogLateJoin")


SERVER_CASES = {
    "Server": SERVER,
    "DebugServer": ("Data.Tables", "Data.BusinessDefaults", "Debug.Contract", "Server.DebugAuthority",
                    "Debug.Movement", "Debug.CombatRules", "Debug.JourneyRules", "Debug.Structure",
                    "Debug.World", "Server.TrainingFight"),
    "TrainingServer": ("Server.TrainingFight",),
    "ContactServer": ("Server.MeleeContact",),
    "ItemServer": ("Inventory.ItemCatalog", "Server.MeleeContact"),
    "SkillServer": ("Skills.Catalog", "Server.JourneyRoutes", "Server.TrainingFight"),
    "FacilityServer": ("Data.Tables", "GameTools.WallCatalog", "GameTools.WallReplacement",
                       "GameTools.Blast", "GameTools.BlockMaterial", "GameTools.BlueprintRules", "Journey.CatalogRules",
                       "Server.OrderLoss", "Server.JourneyRoutes", "Debug.JourneyRules", "Server.ProductionPose"),
    "QuestServer": ("Quests.Catalog", "Server.QuestRewards", "Debug.JourneyRules",
                    "Server.TrainingFight", "Server.Philox", "Server.JourneyRoutes", "Journey.CatalogRules"),
    "WildServer": ("Server.WildFight",),
    "BuildingServer": BUILDING_SERVER,
}


def run_case(editor, case, port, lag_ms=0, variance_ms=0, max_fps=0, build_traffic=False, quick=False):
    args = (port, lag_ms, variance_ms, max_fps, build_traffic, quick)
    if case in ("Catalog", "CatalogLateJoin"):
        # 容量覆盖最大单笔用料 4。晚加入后通过交易占用空间，验证第二单的领取边界。
        tuning = secrets.token_hex(16).upper()
        path = ROOT / "Saved/Automation" / tuning / "DefaultTuning.ini"
        path.parent.mkdir(parents=True)
        # 刻意保留两个旧业务键，验证它们不能覆盖 CSV，同文件中的合法设置依旧生效。
        path.write_bytes(b"[Tuning]\nEconomy.BuyMetalPrice=19\nCrafting.OrderPlanks=3\nInventory.WoodLimit=4\n"
                         if case == "Catalog" else b"[Tuning]\nInventory.MaterialLimit=4\n")
        return run_session(editor, case, *args, tuning=tuning)
    if case == "SharedRules":
        # 三个进程各用独立设置，关闭 F10。两个客户端的移动、建造费均故意与专服不同。
        tuning = {}
        for name, walk, cost, fov in (("Server", 615, 3, 91), ("Client1", 510, 1, 97), ("Client2", 555, 2, 101)):
            tuning[name] = secrets.token_hex(16).upper()
            path = ROOT / "Saved/Automation" / tuning[name] / "DefaultTuning.ini"
            path.parent.mkdir(parents=True)
            path.write_text(f"[Tuning]\nMovement.WalkSpeedCmS={walk}\nInventory.ChestCost={cost}\n"
                            f"Camera.BaseFovDeg={fov}\n", encoding="utf-8")
        return run_session(editor, case, *args, tuning=tuning)
    if case == "PlayerSettings":
        profile = secrets.token_hex(16).upper()
        if not run_session(editor, case, *args, settings=profile):
            return False
        return run_session(editor, case, *args, settings=profile, reload_settings=True)
    if case == "DebugSave":
        # 两次启动使用相同的隔离配置，保留文件供排错。真实仓库不接受测试数据。
        tuning = secrets.token_hex(16).upper()
        path = ROOT / "Saved/Automation" / tuning / "DefaultTuning.ini"
        path.parent.mkdir(parents=True)
        path.write_bytes(b"[Tuning]\nBuilding.DecorTurnDeg=60\n")
        if not run_session(editor, case, *args, tuning=tuning):
            return False
        expected = ["[Tuning]", "Building.DecorTurnDeg=60", "Building.FoundationTurnDeg=45",
                    "Building.RepeatSeconds=0.35", "Building.SnapEnterCm=18", "Building.SnapExitCm=22",
                    "Camera.BaseFovDeg=103", "World.DiameterM=210"]
        if path.read_text(encoding="utf-8").splitlines() != expected:
            print("写入配置不符", path, path.read_text(encoding="utf-8"))
            return False
        print("已验证配置，关闭调试工具重启一服双端", path, flush=True)
        return run_session(editor, "TuningRestart", *args, tuning=tuning)
    if case not in BLUEPRINT and case != "BlueprintLibrary":
        return run_session(editor, case, *args)
    # 每轮独立的测试档位。重开用例在全部进程退出后沿用两名玩家各自的目录。
    profiles = {name: secrets.token_hex(16).upper() for name in ("Client1", "Client2")}
    base = ROOT / "Saved/Building/Blueprints"
    if any((base / slot).exists() for slot in profiles.values()):
        raise RuntimeError("蓝图测试档位已存在")
    saved = []
    try:
        if case == "BlueprintReload" and not run_session(editor, "BlueprintCapture", *args, profiles, saved):
            return False
        if case == "BlueprintMill" and not run_session(editor, "BlueprintMillReady", *args, profiles, saved):
            return False
        return run_session(editor, case, *args, profiles, saved)
    finally:
        # 只移除本轮自动化在新档位生成的文件。
        for slot in profiles.values():
            folder = base / slot
            if folder.is_dir():
                for path in folder.glob("*.json"):
                    path.unlink()
                if not any(folder.iterdir()):
                    folder.rmdir()


def server_flags(case, automation, server_tests, build_traffic):
    flags = []
    if case in STRUCTURE_LOSSES:
        flags.extend([f"-GHLosses={STRUCTURE_LOSSES[case]}", f"-ExecCmds={automation} ^GalaxyHaven.Server.StructureLoss$"])
    if build_traffic and case in BUILDING:
        flags.append("-LogCmds=LogNetTraffic Log")
    if case in ("LateJoin", "Joint", "JointBridge", "PlacementReplay"):
        flags.append("-GHBuildPageSize=1")
    if case == "BlueprintRoots":
        flags.append("-GHFailFootingOnce")
        # 先单独测地形撤锚。BlueprintRootImpact 另用正常阈值测下一步残件砸落。
        flags.append("-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:FoundationImpactSpeed=10000")
    if case == "BlueprintImpact":
        flags.append("-GHBlueprintImpact")
    if case == "BuildingServer":
        flags.append("-GHProfilePlacement")
    if case == "SnapPlacement":
        # 只改专用服参数，客户端必须收到与本地默认值不同的档宽和上限。
        flags.append("-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:BuildSettings=(LiftStepCm=18,MaxLiftSteps=4)")
    if case in ("SkillServer", "SkillVariant"):
        flags.append("-GHSkillVariantTest")
    if case in ("QuestServer", "QuestVariant"):
        flags.append("-GHQuestVariantTest")
    if case in ("Catalog", "CatalogReject", "CatalogLateJoin"):
        flags.append("-GHJourneyCatalogTest")
    if case == "Catalog":
        flags.append("-GHExpandedCatalog")
    if case == "FacilityVariant":
        flags.extend(["-GHFacilityVariantTest", "-GHJourneyTest", "-GHWildPeace"])
    if case == "WallVariant":
        flags.append("-GHWallVariantTest")
    if case in JOURNEY or case in ("CatalogLateJoin", "SkillVariant", "QuestVariant"):
        flags.append("-GHJourneyTest")
    if case == "ArcheryInterrupt":
        flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.Archery$")
    if case == "ArcheryParty":
        flags.append("-GHArcheryParty")
    if case == "ArcheryQuiver":
        flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.ArcheryQuiver$")
    if case == "WildArchery":
        flags.append("-GHWildArchery")
    elif case in ("WildCombat", "HitControl"):
        flags.append("-GHWildCombatTest")
    elif case in ("AirCombo", "HitFeedback", "HitDebug", "HitRace", "MeleeInput", "MeleeCancel", "Actions", "PoseMix", "ArcheryInput", "Firearms", "ArcheryParty", "ArcheryQuiver", "Archery", "ArcheryInterrupt", "WeaponArt"):
        flags.append("-GHArcheryRange")
    elif case in JOURNEY or case in ("SkillVariant", "QuestVariant", "WorkPose", "ToolPose", "PoseFallback", "Wildlife",
                                     "PlayerSettings", "Hotbar", "PlacementInput", "DragWall", "BatchPlacement", "ThreeStorey"):
        # 伤害断言、纯游荡轨迹和持续操作界面的用例需要隔离随机袭击。
        flags.append("-GHWildPeace")
    if case == "Wildlife":
        flags.append("-GHTraceWildlife")
    if case in ("TrainingServer", "SkillServer", "Guard", "MultiHit", "HitDebug"):
        flags.append("-GHCombatTraining")
    if case in ("BlueprintMill", "BlueprintMillReady"):
        flags.extend(["-GHJourneyTest", "-GHBuildPageSize=1", "-GHWildPeace", "-GHBlueprintMill"])
    elif case == "BlueprintRace":
        flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1", "-GHWildPeace"])
    elif case in SIEGE or case in BLUEPRINT:
        flags.extend(["-GHFullBag", "-GHBuildPageSize=1", "-GHWildPeace"])
    if case in ("OpenHeight", "ModuleFit", "AssemblyRecovery", "AssemblyRefit", "MultiSupport", "CoBuildHouse", "SpiralSteps"):
        flags.extend(["-GHFullBag", "-GHWildPeace"])
    if case == "BlockRepair":
        flags.extend(["-GHBlockTestStone", "-GHBuildPageSize=1"])
    if case == "ThreeStoreyHouse":
        flags.extend(["-GHKeepHouse", "-GHWildPeace", "-GHBuildPageSize=16",
                      f"-ExecCmds={automation} ^GalaxyHaven.Server.HouseScene$"])
    if case == "HomeReopen":
        flags.extend(["-GHKeepReopenedHome", "-GHBuildPageSize=2",
                      f"-ExecCmds={automation} ^GalaxyHaven.Server.HomeScene$"])
    if case in ("FieldPack", "Hotbar", "PlayerSettings"):
        flags.append("-GHFullBag")
    if case == "AllItems":
        flags.extend(["-GHAllItems", "-GHWildPeace"])
    if server_tests:
        flags.append(f"-ExecCmds={automation} " + "+".join("^GalaxyHaven." + t + "$" for t in server_tests))
    return flags


def wait_for_tests(tests, processes):
    """仅在每一个预期的自动化测试都明确成功时返回成功。"""
    deadline = time.monotonic() + (300 if any(name.endswith((".OpenHeight", ".CoBuildHouse")) for _, name in tests) else 190)
    failed = False
    while tests and time.monotonic() < deadline:
        for path, name in tests.copy():
            data = read_log(path) if path.exists() else ""
            match = re.search(r"Test Completed\. Result=\{(\w+)\}.*Path=\{" + re.escape(name) + r"\}", data)
            if match:
                print(path.name, name, match[1], flush=True)
                if match[1] != "Success":
                    # 同一专服的独立规则测试继续收集失败，联机双方依赖对端，失败后直接退出。
                    if len(processes) != 1:
                        return False
                    failed = True
                tests.remove((path, name))
            elif "No automation tests matched" in data:
                return False
        if tests and any(p.poll() is not None for p in processes):
            return False
        time.sleep(.5)
    if tests:
        print("超时", tests)
        return False
    return not failed


def run_session(editor, case, port, lag_ms, variance_ms, max_fps, build_traffic, quick=False,
                profiles=None, saved=None, tuning=None, settings=None, reload_settings=False):
    if case == "DebugWorld":
        from verify_debug_bridge import verify_world
        return verify_world(editor, port)
    if case == "DebugCatalog":
        from verify_debug_bridge import verify_catalog
        return verify_catalog(editor, port)
    if case == "DebugReplay":
        from verify_debug_bridge import verify
        return verify(editor, port)
    session = Path(tempfile.mkdtemp(dir=workspace.log_directory(), prefix=f"P01-{case}-"))
    print(session, flush=True)
    # UE 5.9 要求 Now 独立成句。放在 RunTests 后面会跳过该条测试命令。
    automation = "Automation Now;RunTests" if quick else "Automation RunTests"
    processes = []
    ticket = secrets.token_hex(32) if case in DEBUG_CASES and case != "DebugDisabled" else None
    second = secrets.token_hex(32) if case == "DebugRace" else None
    server_tests = SERVER_CASES.get(case)

    def start(name, *flags):
        path = session / f"{name}.log"
        args = [editor, workspace.PROJECT, *flags, "-unattended", "-nosplash", "-nosound", "-NoLiveCoding",
                "-NoPause", f"-abslog={path}",
                "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        # 在同时编译其他目标的开发机上，独立客户端不必争用 UBT 的平台探测锁。
        if os.environ.get("GH_TEST_MULTIPROCESS") == "1":
            args.append("-Multiprocess")
        if case in STRUCTURE_LOSSES:
            args.append(f"-GHLossSession={session}")
        if case in ("ItemServer", "ItemVariant"):
            args.append("-GHItemVariantTest")
        if settings and name.startswith("Client"):
            args.append("-GHSettingsTest=" + settings)
            if name == "Client2":
                args.append("-GHSecondPlayer")
            if reload_settings:
                args.append("-GHReloadSettings")
        if tuning and (case != "Catalog" or name == "Server"):
            args.append("-GHTestTuning=" + (tuning[name] if isinstance(tuning, dict) else tuning))
        if profiles and name in profiles:
            args.append("-GHBlueprintProfile=" + profiles[name])
            if name == "Client1":
                args.append("-GHBlueprintWriter")
                if case == "BlueprintReload":
                    args.extend(["-GHPreviousBlueprint=" + saved[0], "-GHPreviousSite=" + saved[1],
                                 "-GHPreviousDigest=" + saved[2]])
        if case in ("Archery", "ArcheryInterrupt", "ArcheryParty", "ArcheryInput", "WildArchery", "ArcheryQuiver"):
            args.append("-LogCmds=LogGHArchery Verbose")
        if case in ("MeleeInput", "MeleeCancel", "Actions", "TrainingServer", "ContactServer", "HitControl", "HitFeedback", "HitDebug", "HitRace"):
            if case == "HitFeedback" and name == "Server" and os.environ.get("GH_HIT_TRAFFIC") == "1":
                args.append("-LogCmds=LogGHMelee Verbose,LogNetTraffic Log")
            elif case != "HitFeedback" or os.environ.get("GH_HIT_SOAK") != "1":
                args.append("-LogCmds=LogGHMelee Verbose")
        if case == "HitRace" and name == "Client2":
            args.append("-GHHitLateJoin")
        if case in ("Catalog", "CatalogReject", "SkillVariant", "FacilityVariant") and name == "Client2":
            args.append("-GHJourneyObserver")
        if case == "PoseFallback" and name == "Client2":
            args.append("-GHNoPoseClips")
        if case == "DebugInspect" and os.environ.get("GH_POSE_BUDGET") == "1":
            args.append("-GHPoseBudget")
        if name.startswith("Client") and (case == "Hotbar" or (
                case in ("AirCombo", "HitFeedback", "HitControl", "MeleeInput", "MeleeCancel", "PoseMix", "WorkPose", "WeaponArt", "Archery", "ArcheryInput", "Firearms", "ArcheryParty", "WildArchery", "PackActions") and os.environ.get("GH_POSE_FRAMES") == "1")):
            args.append(f"-GHPoseFrames={session / name}")
            if case == "HitFeedback":
                args.append("-GHDebugTools")
        if name.startswith("Client") and os.environ.get("GH_PROFILE_POSE") == "1":
            args.append("-GHProfilePose")
        if case in ("DebugDisabled", "DebugInspect", "DebugLocal", "DebugPlacement"):
            args.append("-LogCmds=LogNetTraffic Log")
        if case in BUILDING or case in ("BuildingServer", "BlockBridge", "BlockRepair"):
            args.append("-GHTraceBuildSync")
        if case in ("BuildingServer", "BlueprintPlace", "BlueprintCollapse"):
            args.append("-GHBlueprintLoad")
        # 仅在明确请求的战斗实测中启用声音和实际包丢失，其他场景沿用原有启动方式。
        if case == "HitFeedback" and os.environ.get("GH_HIT_SOAK") == "1":
            args.append("-GHHitSoak")
        if case in ("HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel"):
            if os.environ.get("GH_HIT_AUDIO") == "1" and name == "Client1":
                args.remove("-nosound")
                if case == "HitFeedback" and os.environ.get("GH_POSE_FRAMES") == "1":
                    args.extend(["-NonRealtimeAudio", f"-GHHitMix={session / 'Client1-Hit.wav'}"])
            if os.environ.get("GH_HIT_LOSS") == "1":
                args.append("-PktLoss=2")
        if lag_ms and not server_tests:
            args.append(f"-PktLag={lag_ms}")
            if variance_ms:
                args.append(f"-PktLagVariance={variance_ms}")
        env = None
        if ticket or case in ("QuestServer", "FacilityServer"):
            extra, env = workspace.debug_launch(name, ticket if name != "Client2" else second)
            args.extend(extra)
            if name == "Server":
                args.append("-GHWildPeace")
                if case != "DebugSave":
                    args.append("-GHCombatTraining")
                if second:
                    env["GH_DEBUG_TICKET_2"] = second
                    args.append("-GHDebugRace")
        process = subprocess.Popen(args, cwd=ROOT, env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, path

    try:
        flags = server_flags(case, automation, server_tests, build_traffic)
        server, log = start("Server", "/Engine/Maps/Entry?GalaxySeed=2026", "-server", "-nullrhi",
                            f"-port={port}", "-MULTIHOME=127.0.0.1", *flags)
        address = workspace.wait_for_server(server, log)
        if case in ("HomeReopen", "ThreeStoreyHouse"):
            deadline = time.monotonic() + 130
            while time.monotonic() < deadline and server.poll() is None:
                data = read_log(log)
                # 住宅测试等两人入场后才结束，需先等建成标志再启动客户端。
                if case == "ThreeStoreyHouse":
                    if "ServerHouseScene OK" in data:
                        break
                    if re.search(r"Result=\{Fail\}.*Path=\{GalaxyHaven.Server.HouseScene\}", data):
                        return False
                elif "ServerReopen ready" in data and re.search(
                        r"Result=\{Success\}.*Path=\{GalaxyHaven.Server.HomeScene\}", data):
                    break
                time.sleep(.5)
            else:
                print(case, "专服现场未准备好")
                return False
        clients = ()
        if server_tests:
            tests = [(log, "GalaxyHaven." + t) for t in server_tests]
        else:
            test = "GalaxyHaven.Network." + case
            server_case = {"ArcheryInterrupt": "Archery", "ArcheryQuiver": "ArcheryQuiver"}.get(case)
            tests = [(log, "GalaxyHaven.Server." + server_case)] if server_case else []
            if case == "ThreeStoreyHouse":
                tests.append((log, "GalaxyHaven.Server.HouseScene"))
            if case in STRUCTURE_LOSSES:
                tests.append((log, "GalaxyHaven.Server.StructureLoss"))
            clients = ("Client1",) if case in SINGLE_BUILDER else ("Client1", "Client2")
            limit = f"t.MaxFPS {max_fps}," if max_fps else ""
            for client in clients:
                display = ["-ResX=1000", "-ResY=720"]
                if case == "ModuleFit":
                    if os.environ.get("GH_TEST_WIDE") == "1":
                        display = ["-ResX=1920", "-ResY=1080", "-culture=en"]
                    display.append(f"-GHBuildFrames={session / 'ModuleFit'}")
                if case in ("Traversal", "Terrain", "ArcheryInput"):
                    # 窗口移动、界面缩放都不应改变屏幕准星和鼠标射线的对应关系。
                    display = (["-ResX=1280", "-ResY=720"] if client == "Client1" else
                               ["-ResX=1600", "-ResY=900"]) + ["-WinX=143", "-WinY=81"]
                if case == "Hotbar" and os.environ.get("GH_HOTBAR_WIDE") == "1":
                    display = (["-ResX=1280", "-ResY=720"] if client == "Client1" else
                               ["-ResX=1920", "-ResY=1080", "-GHDebugTools"])
                _, path = start(client, address, "-game", "-d3d11" if sys.platform == "win32" else "-vulkan",
                                "-windowed", "-RenderOffscreen", *display,
                                f"-GameUserSettingsIni={session / client}.ini", f"-ExecCmds={limit}{automation} ^{test}$")
                tests.append((path, test))
                if case in ("LateJoin", "PlacementReplay", "BlueprintRecovery", "Wildlife", "DebugLateJoin", "DebugAnimationJoin",
                            "HitRace", "CatalogLateJoin", "FacilityVariant") and client == "Client1":
                    deadline = time.monotonic() + 130
                    while time.monotonic() < deadline:
                        progress = read_log(path) if path.exists() else ""
                        if f"Network{case} ready" in progress:
                            break
                        if "No automation tests matched" in progress or "Test Completed. Result={Fail" in progress:
                            print(client, case, "准备晚加入现场失败")
                            return False
                        if any(p.poll() is not None for p in processes):
                            return False
                        time.sleep(.5)
                    else:
                        print("等待晚加入现场超时")
                        return False
        if not wait_for_tests(tests, processes):
            return False
        if os.environ.get("GH_HIT_LOSS") == "1" and case in ("HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel"):
            for name in ("Server", *clients):
                if "PktLoss set to 2" not in read_log(session / f"{name}.log"):
                    print(name, "未确认 2% 丢包已生效")
                    return False
            print("三端均已确认 2% 丢包", flush=True)
        if lag_ms and not server_tests:
            for name in ("Server", *clients):
                path = session / f"{name}.log"
                log_text = read_log(path)
                if variance_ms and f"PktLagVariance set to {variance_ms}" not in log_text:
                    print(path.name, "未确认发包抖动已启用")
                    return False
                if f"PktLag set to {lag_ms}" not in log_text:
                    print(path.name, "未确认延迟模拟已启用")
                    return False
            print(f"专用服和客户端均已启用发包延迟 {lag_ms} 毫秒", flush=True)
        return verify_results(session, case, clients, ticket=ticket, second=second,
                              saved=saved, build_traffic=build_traffic)
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=30)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("cases", nargs="*")
    parser.add_argument("--quick", action="store_true",
                        help="自动化就绪后立即查找执行进程，未指定用例时只跑 " + " ".join(QUICK_CASES))
    parser.add_argument("--port", type=int, default=8441)
    parser.add_argument("--lag-ms", type=int, default=0, help="专服与每个客户端分别增加的发包延迟（毫秒）")
    parser.add_argument("--variance-ms", type=int, default=0, help="发包延迟的上下浮动量（毫秒）")
    parser.add_argument("--max-fps", type=int, default=0, help="客户端帧率上限，零表示沿用引擎设置")
    parser.add_argument("--build-traffic", action="store_true", help="从专服日志统计建筑增量与快照 RPC 的字节数")
    args = parser.parse_args()
    if not 0 <= args.variance_ms <= args.lag_ms or args.max_fps < 0:
        parser.error("帧率与延迟不能为负数，浮动量需介于零和发包延迟之间")
    root = Path(os.environ.get("UE_ROOT", ROOT.parent / "UnrealEngine"))
    host = workspace.host_platform()
    binary = root / "Engine/Binaries" / host.name / host.editor
    scenarios = ("Server", "ContactServer", "TrainingServer", "WildServer", "WildCombat", *JOURNEY, *PREVIOUS)
    failed = []
    cases = args.cases or (QUICK_CASES if args.quick else scenarios)
    if args.quick:
        print("快速回归", *cases, flush=True)
    for case in cases:
        if case not in (*scenarios, *DEBUG_CASES, *BUILDING, "ItemServer", "ItemVariant", "AllItems", "SkillServer", "SkillVariant",
                        "QuestServer", "QuestVariant", "FacilityServer", "FacilityVariant",
                        "BuildingServer", "HomeReopen", "BlueprintLibrary", "DebugBlueprint", "SharedRules"):
            parser.error(f"未知测试 {case}")
        # 蓝图参数与单件建造共用同一组授权、版本和双端回归。
        if not run_case(binary, "DebugPlacement" if case == "DebugBlueprint" else case, args.port,
                        args.lag_ms, args.variance_ms, args.max_fps, args.build_traffic, args.quick):
            failed.append(case)
    print("失败用例", failed)
    sys.exit(bool(failed))
