"""按模块、验证级别或指定场景调度规则库、专服和独立客户端。"""
import argparse
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import sqlite3
from contextlib import closing
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "Scripts"), str(ROOT / "Tests")]
import workspace
from journey_building import BUILDING, BUILDING_SERVER, GROUPS, SINGLE_BUILDER
from journey_logs import read_log
from journey_peers import verify_results
from journey_plan import EFFECT_CASES, PLAYER_SAVE_CASES, SUITES, WORK_CASES, select_cases, sessions
from journey_session import run_batch, wait_for_marker, wait_for_tests

QUICK_CASES = ("Server", "JourneyIsolation", "Catalog", "TransactionReplay")
JOURNEY = ("AirCombo", "HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel", "ArcheryInput", "Firearms", "ArcheryParty", "WildArchery", "ArcheryQuiver", "Archery", "ArcheryInterrupt", "WeaponArt", "PoseMix", "ProductionPose", "CraftAndWear", "HarvestRace", "FightAndLoot", "QuestTradeSkill", "TransactionReplay", "Mill", "BridgeWorkshop",
           "Actions", "Mount", "BeastAI", "PackHunt", "FieldHunt", "GatherQuest", "GatherOff", *WORK_CASES, "Guard", "MultiHit", "JourneyIsolation", "Catalog", "CatalogReject")
RECOVERY = ("FlightRecovery", "HomeTransfer")
PUBLIC_CASES = ("AntiGravity", *PLAYER_SAVE_CASES, "Freight", "CharacterStore", "PlanetTravel", "FlightRecovery", "HubProtection", "FieldProtection", "Plaza", "A2Restore")
NETWORK_CASES = ("AntiGravity", "Freight", "PlanetTravel", *RECOVERY, "PlayerSettings", "PoseFallback", "WorkPose", "ToolPose", "Arrival", "Traversal", "Gait", "Climb", "PackActions", "Terrain", "HomeReopen", "FieldPack", "Hotbar", "Wildlife")
ITEM_RULES = ("Inventory.ItemCatalog", "Inventory.ItemReferences", "Inventory.EquipmentCraft")
SERVER = (*ITEM_RULES, "Server.Expedition", "Server.Guild", "Server.Frontier", "Server.CoopRecovery", "Planet.GravityCell", "Server.SaveIsolation", "Server.CalendarRecovery", "Server.HomeRights", "Server.Farm", "Server.MarketTrade", "Inventory.Layout", "Inventory.EquipmentSlots", "Server.Philox", "Server.PlanetTravel", "Server.TrainingFight", "Server.OrderLoss",
          "Server.TerrainReceipts", "Server.ProductionPose", "Server.JourneyRoutes", "Journey.CatalogRules")


DEBUG_CASES = ("DebugSave", "HitDebug", "DebugAnimation", "DebugAnimationJoin", "DebugDisabled", "DebugWorld", "DebugCatalog", "DebugRace", "DebugServer", "DebugLocal", "DebugAuthority", "DebugPlacement", "DebugLateJoin",
               "DebugCombat", "DebugMovement", "DebugSprint", "DebugInspect", "DebugPreset", "DebugDomains", "DebugCommands", "DebugReplay", "CatalogLateJoin")


SERVER_CASES = {
    "HubProtection": ("Server.PlanetProtection", "Server.Growth"),
    **{case: (f"Server.{case}",) for case in PLAYER_SAVE_CASES},
    "CharacterStore": ("Server.CharacterStore",),
    "Plaza": ("Server.Plaza",),
    "FieldProtection": ("Server.PlanetProtection",),
    "Server": SERVER,
    "DebugServer": ("Data.Tables", "Data.BusinessDefaults", "Data.RegionalDemand", "Debug.Contract", "Server.DebugAuthority",
                    "Debug.Movement", "Debug.CombatRules", "Debug.JourneyRules", "Debug.Structure",
                    "Debug.World", "Server.TrainingFight"),
    "TrainingServer": ("Server.TrainingFight",),
    "ContactServer": ("Server.MeleeContact",),
    "ItemServer": (*ITEM_RULES, "Server.MeleeContact"),
    "SkillServer": ("Skills.Catalog", "Server.SkillGrant", "Server.CombatGuard", "Server.JourneyRoutes", "Server.TrainingFight"),
    "FacilityServer": ("Data.Tables", "Server.WorkSelection",
                       "GameTools.Blast", "GameTools.BlockMaterial", "GameTools.BlueprintRules", "Journey.CatalogRules",
                       "Server.OrderLoss", "Server.JourneyRoutes", "Debug.JourneyRules", "Server.ProductionPose"),
    "QuestServer": ("Quests.Catalog", "Progress.Settlement", "Progress.RewardDelivery", "Server.QuestRewards", "Debug.JourneyRules",
                    "Server.GatherCredit", "Server.TrainingFight", "Server.Philox", "Server.JourneyRoutes", "Journey.CatalogRules"),
    "WildServer": ("Server.WildFight", "Server.WildTacticTree", "Server.WildTacticSimulation", "Server.SurfacePath",
                   "Server.PackCoordinator", "Planet.SurfaceSites", "Server.WildDistribution", "Server.WildPopulation"),
    "FieldHuntServer": ("Quests.Catalog", "Server.QuestRewards"),
    "BuildingServer": BUILDING_SERVER,
}


def run_case(editor, case, port, lag_ms=0, variance_ms=0, max_fps=0, build_traffic=False, quick=False, baseline=None,
             following=()):
    args = (port, lag_ms, variance_ms, max_fps, build_traffic, quick, baseline)
    if case in ("CharacterStore", *PLAYER_SAVE_CASES):
        run_id = secrets.token_hex(16).upper()
        folder = ROOT / "Saved/Automation" / run_id
        folder.mkdir(parents=True)
        try:
            if case in PLAYER_SAVE_CASES:
                return run_session(editor, case, *args, restart=(run_id, 1))
            for step in range(3):
                if step:
                    # 第二轮模拟主库未写入封存，第三轮恢复写入。仅操作本次测试专服的隔离存档。
                    with closing(sqlite3.connect(folder / "2026.sqlite", isolation_level=None)) as db:
                        db.execute("CREATE TRIGGER skip_seal BEFORE UPDATE OF sealed ON Homes "
                                   "WHEN NEW.sealed=1 BEGIN SELECT RAISE(IGNORE); END" if step == 1 else
                                   "DROP TRIGGER skip_seal")
                if not run_session(editor, case, *args, restart=(run_id, step)):
                    return False
            return True
        finally:
            shutil.rmtree(folder)
    if case == "A2Restore":
        from verify_planets import run as run_planet
        try:
            run_planet(editor, "a2", port, restore=True)
            return True
        except (ValueError, OSError) as error:
            print(case, error)
            return False
    if case in ("Catalog", "CatalogLateJoin"):
        # 容量覆盖最大单笔用料 4。晚加入后通过交易占用空间，验证第二单的领取边界。
        tuning = secrets.token_hex(16).upper()
        path = ROOT / "Saved/Automation" / tuning / "DefaultTuning.ini"
        path.parent.mkdir(parents=True)
        path.write_bytes(b"[Tuning]\nInventory.WoodLimit=4\n"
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
        path.write_bytes(b"[Tuning]\nBuilding.ContactSkinCm=0.75\n")
        if not run_session(editor, case, *args, tuning=tuning):
            return False
        expected = ["[Tuning]", "Building.ContactSkinCm=0.75", "Building.MovePixels=7",
                    "Building.ReachCm=1500", "Building.SnapEnterCm=18", "Building.SnapExitCm=22",
                    "Camera.BaseFovDeg=103", "World.DiameterM=210"]
        if path.read_text(encoding="utf-8").splitlines() != expected:
            print("写入配置不符", path, path.read_text(encoding="utf-8"))
            return False
        print("已验证配置，关闭调试工具重启一服双端", path, flush=True)
        return run_session(editor, "TuningRestart", *args, tuning=tuning)
    if case not in BUILDING and case != "BlueprintLibrary":
        return run_session(editor, case, *args, following=following)
    # 每轮独立的测试档位。重开用例在全部进程退出后沿用两名玩家各自的目录。
    profiles = {name: secrets.token_hex(16).upper() for name in ("Client1", "Client2")}
    base = ROOT / "Saved/Building/Blueprints"
    if any((base / slot).exists() for slot in profiles.values()):
        raise RuntimeError("蓝图测试档位已存在")
    try:
        if case in ("StockHouseCraft", "UnifiedRace"):
            # 整屋只加快采集。争建只在专服缩小施工范围，使同一机位能命中界内外地面。
            tuning = secrets.token_hex(16).upper()
            path = ROOT / "Saved/Automation" / tuning / "DefaultTuning.ini"
            path.parent.mkdir(parents=True)
            try:
                path.write_bytes(b"[Tuning]\nBuilding.ReachCm=1200\n" if case == "UnifiedRace" else
                                 b"[Tuning]\nHarvest.WoodYield=400\nHarvest.ResourceCooldownMs=500\n")
                return run_session(editor, case, *args, profiles, tuning=tuning)
            finally:
                path.unlink(missing_ok=True)
                if not any(path.parent.iterdir()):
                    path.parent.rmdir()
        return run_session(editor, case, *args, profiles, following=following)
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
    # 旧建造、战斗样本保留在显式测试家园，公共流程使用正式默认入口。
    flags = []
    if case in ("FieldProtection", "Freight", "AntiGravity", "RewardReconnect"):
        flags.append("-GHPlanet=A1")
    elif case not in PUBLIC_CASES:
        flags.extend(["-GHTestHome", "-GHPlanet=H1"])
    if build_traffic and case in BUILDING:
        flags.append("-LogCmds=LogNetTraffic Log")
    if case in ("SkillServer", "SkillVariant"):
        flags.append("-GHSkillVariantTest")
    if case in ("QuestServer", "QuestVariant"):
        flags.append("-GHQuestVariantTest")
    if case == "GatherQuest":
        flags.append("-GHGatherQuest")
    if case in ("Catalog", "CatalogReject", "CatalogLateJoin"):
        flags.append("-GHJourneyCatalogTest")
    if case == "Catalog":
        flags.append("-GHExpandedCatalog")
    if case == "BridgeWorkshop":
        flags.extend(["-GHAllItems", f"-ExecCmds={automation} ^GalaxyHaven.Server.BridgeWorkshop$"])
    if case == "FacilityVariant":
        flags.extend(["-GHFacilityVariantTest", "-GHJourneyTest", "-GHWildPeace"])
    if case in JOURNEY or case in ("CatalogLateJoin", "SkillVariant", "QuestVariant", "PoisonArchery"):
        flags.append("-GHJourneyTest")
    if case in RECOVERY:
        flags.extend(["-GHWildPeace", f"-ExecCmds={automation} ^GalaxyHaven.Server.FlightRecovery$"])
        if case == "HomeTransfer":
            flags.append("-GHPlanetTemplate=Arid")
    if case == "Freight":
        flags.extend(["-GHWildPeace", f"-ExecCmds={automation} ^GalaxyHaven.Server.Freight$"])
    if case == "PlanetTravel":
        flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.FirstFlight$")
    if case == "ArcheryInterrupt":
        flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.Archery$")
    if case == "ArcheryParty":
        flags.append("-GHArcheryParty")
    if case in ("ItemVariant", "RiposteKill"):
        # 只放宽本场正式持剑的招架窗，避免双端按网络到达时间猜 100 毫秒边界。
        flags.extend(["-GHArcheryRange",
                      "-ini:Game:[/Script/GalaxyHavenGameplay.GHTrainingRules]:Guard=(DurationMs=4000,ParryMs=4000)"])
    if case == "ArcheryQuiver":
        flags.append(f"-ExecCmds={automation} ^GalaxyHaven.Server.ArcheryQuiver$")
    if case in WORK_CASES:
        flags.extend([f"-GH{case}", f"-ExecCmds={automation} ^GalaxyHaven.Server.{WORK_CASES[case]}$"])
    if case == "PackHunt":
        flags.extend(["-GHPackHunt", "-GHPlatformStock", f"-ExecCmds={automation} ^GalaxyHaven.Server.PackHunt$"])
    elif case in ("FieldHunt", "FieldHuntServer"):
        flags.append("-GHFieldHunt")
        if case == "FieldHunt":
            flags.extend(["-GHFieldTargets", f"-ExecCmds={automation} ^GalaxyHaven.Server.FieldHunt$"])
    elif case in ("WildArchery", "PoisonArchery"):
        flags.append("-GHWildArchery")
    elif case == "FireArchery":
        flags.extend(["-GHFireFloor=1", "-GHAllItems", "-GHWildPeace", "-GHTraceBuildSync"])
    elif case in ("WildCombat", "HitControl"):
        flags.append("-GHWildCombatTest")
    elif case in ("AirCombo", "HitFeedback", "HitDebug", "HitRace", "MeleeInput", "MeleeCancel", "Actions", "PoseMix", "ArcheryInput", "Firearms", "ArcheryParty", "ArcheryQuiver", "Archery", "ArcheryInterrupt", "WeaponArt"):
        flags.append("-GHArcheryRange")
    elif case in JOURNEY or case in ("SkillVariant", "QuestVariant", "WorkPose", "ToolPose", "PoseFallback", "Wildlife",
                                     "PlayerSettings", "Hotbar", "PlanetTravel"):
        # 伤害断言、纯游荡轨迹、晚加入等待和持续操作界面的用例需要隔离随机袭击。
        flags.append("-GHWildPeace")
    if case == "Wildlife":
        flags.append("-GHTraceWildlife")
    if case in ("TrainingServer", "SkillServer", "Guard", "MultiHit", "HitDebug"):
        flags.append("-GHCombatTraining")
    if case in BUILDING:
        flags.append("-GHWildPeace")
        if case in ("StockEdit", "StockFall", "StockHouseFull"):
            flags.append("-GHAllItems")
        elif case not in ("StockHouse", "StockHouseCraft"):
            flags.append("-GHFullBag")
        if case=="StockFall":
            flags.append("-ini:Game:[/Script/GalaxyHavenGameplay.GHGalaxyGameState]:ImpactSpeed=300")
        if case in ("UnifiedRace", "StockEdit"):
            flags.append("-GHBuildPageSize=1")
    if case in ("WorkPose", "DebugPlacement", "Climb"):
        flags.extend(["-GHFullBag", "-GHWildPeace"])
    if case == "BuildingServer":
        flags.append("-GHFireFloor=1")
    if case == "HomeReopen":
        flags.extend(["-GHKeepReopenedHome", "-GHBuildPageSize=1",
                      f"-ExecCmds={automation} ^GalaxyHaven.Server.HomeScene$"])
    if case in ("FieldPack", "Hotbar", "PlayerSettings"):
        flags.append("-GHFullBag")
    if case in ("AllItems", "Firearms", "AntiGravity"):
        flags.append("-GHAllItems")
    if case in ("AllItems", "AntiGravity"):
        flags.append("-GHWildPeace")
    if case in ("Mill", "FacilityVariant"):
        flags.append("-GHPlatformStock")
    if server_tests:
        flags.append(f"-ExecCmds={automation} " + "+".join("^GalaxyHaven." + t + "$" for t in server_tests))
    return flags


def run_session(editor, case, port, lag_ms, variance_ms, max_fps, build_traffic, quick=False, baseline=None,
                profiles=None, tuning=None, settings=None, reload_settings=False, following=(), flight=None, restart=None):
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
    effect_test = case in EFFECT_CASES
    ticket = secrets.token_hex(32) if effect_test or (case in DEBUG_CASES and case != "DebugDisabled") else None
    second = secrets.token_hex(32) if case == "DebugRace" else None
    server_tests = SERVER_CASES.get(case)
    clients = () if server_tests else ("Client1",) if case in SINGLE_BUILDER or case == "Freight" else ("Client1", "Client2")
    if case == "FireArchery":
        clients += ("Client3",)
    players = workspace.player_tickets(1 if case in RECOVERY or restart else len(clients))
    if case == "BridgeWorkshop":
        clients += ("Client1Return",)
    batch = [case, *following]

    def start(name, *flags):
        path = session / f"{name}.log"
        args = [editor, workspace.PROJECT, *flags, "-unattended", "-nosplash", "-nosound", "-NoLiveCoding",
                "-NoPause", f"-abslog={path}",
                "-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False"]
        # 在同时编译其他目标的开发机上，独立客户端不必争用 UBT 的平台探测锁。
        if os.environ.get("GH_TEST_MULTIPROCESS") == "1":
            args.append("-Multiprocess")
        if following:
            args.append("-GHJourneyBatch=" + "+".join(batch))
        if case in ("ItemServer", "ItemVariant", "AllItems", "CraftAndWear", "RiposteKill"):
            args.append("-GHItemVariantTest")
        if name.startswith("Client") and "-GHTestHome" in server_options:
            args.append("-GHTestHome")
        if case == "PlanetTravel" and name == "Client2":
            args.append("-GHSecondPlayer")
        if settings and name.startswith("Client"):
            args.append("-GHSettingsTest=" + settings)
            if name == "Client2":
                args.append("-GHSecondPlayer")
            if reload_settings:
                args.append("-GHReloadSettings")
        if tuning and (case not in ("Catalog", "UnifiedRace") or name == "Server"):
            args.append("-GHTestTuning=" + (tuning[name] if isinstance(tuning, dict) else tuning))
        if profiles and name in profiles:
            args.append("-GHBlueprintProfile=" + profiles[name])
        if case in ("Archery", "ArcheryInterrupt", "ArcheryParty", "ArcheryInput", "WildArchery", "ArcheryQuiver",
                    "PoisonArchery", "FireArchery"):
            args.append("-LogCmds=LogGHArchery Verbose")
        if case in ("MeleeInput", "MeleeCancel", "Actions", "TrainingServer", "ContactServer", "HitControl", "HitFeedback", "HitDebug", "HitRace"):
            if case == "HitFeedback" and name == "Server" and os.environ.get("GH_HIT_TRAFFIC") == "1":
                args.append("-LogCmds=LogGHMelee Verbose,LogNetTraffic Log")
            elif case != "HitFeedback" or os.environ.get("GH_HIT_SOAK") != "1":
                args.append("-LogCmds=LogGHMelee Verbose")
        if case == "HitRace" and name == "Client2":
            args.append("-GHHitLateJoin")
        if case in ("Catalog", "CatalogReject", "SkillVariant", "FacilityVariant", "BridgeWorkshop") and name == "Client2":
            args.append("-GHJourneyObserver")
        if case == "PoseFallback" and name == "Client2":
            args.append("-GHNoPoseClips")
        if case == "DebugInspect" and os.environ.get("GH_POSE_BUDGET") == "1":
            args.append("-GHPoseBudget")
        if name.startswith("Client") and (case == "Hotbar" or (
                case in ("Gait", "Climb", "AirCombo", "HitFeedback", "HitControl", "MeleeInput", "MeleeCancel", "PoseMix", "WorkPose", "WeaponArt", "Archery", "ArcheryInput", "Firearms", "ArcheryParty", "WildArchery", "PackActions") and os.environ.get("GH_POSE_FRAMES") == "1")):
            args.append(f"-GHPoseFrames={session / name}")
            if case == "HitFeedback":
                args.append("-GHDebugTools")
        if name.startswith("Client") and os.environ.get("GH_PROFILE_POSE") == "1":
            args.append("-GHProfilePose")
        if name.startswith("Client") and os.environ.get("GH_PROFILE_UI") == "1":
            args.extend(["-trace=cpu,frame,bookmark,slate", f"-tracefile={session / name}.utrace"])
        if case in ("DebugDisabled", "DebugInspect", "DebugLocal", "DebugPlacement"):
            args.append("-LogCmds=LogNetTraffic Log")
        if case in BUILDING or case in ("BuildingServer", "HomeReopen", "Terrain", "BridgeWorkshop"):
            args.append("-GHTraceBuildSync")
            if baseline and (case in BUILDING or case == "BuildingServer"):
                args.append("-GHBuildBaseline")
        if case == "HitFeedback" and os.environ.get("GH_HIT_SOAK") == "1":
            args.append("-GHHitSoak")
        if case in ("HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel"):
            if os.environ.get("GH_HIT_AUDIO") == "1" and name == "Client1":
                args.remove("-nosound")
                if case == "HitFeedback" and os.environ.get("GH_POSE_FRAMES") == "1":
                    args.extend(["-NonRealtimeAudio", f"-GHHitMix={session / 'Client1-Hit.wav'}"])
            if os.environ.get("GH_HIT_LOSS") == "1":
                args.append("-PktLoss=2")
        if lag_ms and not server_tests and case not in RECOVERY:
            args.append(f"-PktLag={lag_ms}")
            if variance_ms:
                args.append(f"-PktLagVariance={variance_ms}")
        if ticket or case in ("QuestServer", "FacilityServer"):
            extra, env = workspace.debug_launch(name, players, ticket if name in ("Server", "Client1") else second)
            args.extend(extra)
            if name == "Server" and not effect_test:
                args.append("-GHWildPeace")
                if case != "DebugSave":
                    args.append("-GHCombatTraining")
                if second:
                    env["GH_DEBUG_TICKET_2"] = second
                    args.append("-GHDebugRace")
        else:
            returning = name == "Client1Return" or ((restart or case in RECOVERY) and name.startswith("Client"))
            env = workspace.player_env("Client1" if returning else name, players)
        process = subprocess.Popen(args, cwd=ROOT, env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        processes.append(process)
        return process, path

    try:
        server_options = server_flags(case, automation, server_tests, build_traffic)
        for other in following:
            if (other in SINGLE_BUILDER) != (case in SINGLE_BUILDER) or server_options != server_flags(
                    other, automation, SERVER_CASES.get(other), build_traffic):
                raise ValueError(f"启动参数不一致，无法共用进程 {case} / {other}")
        seed = 2026
        if restart:
            run_id, step = restart
            names = "visitor+pilot" if not step else "pilot+visitor"
            server_options.extend([f"-GHCharacters={names}", f"-GHSaveTest={run_id}", f"-GHSaveStep={step}", "-GHWildPeace"])
        if flight:
            seed, hub, hill = flight
            server_options.append(f"-GHPlanetDiameter={hub}")
            if hill:
                server_options.append(f"-GHTestDiameterB1={hill}")
        server, log = start("Server", f"/Engine/Maps/Entry?GalaxySeed={seed}", "-server", "-nullrhi",
                            f"-port={port}", "-MULTIHOME=127.0.0.1", *server_options)
        address = workspace.wait_for_server(server, log)
        if restart or case in RECOVERY:
            if case in RECOVERY:
                # 延迟客户端确认，分别覆盖落地提交前后断线。
                test, visits, extra = "FlightRecovery", 4, (f"-PktLag={max(lag_ms, 250)}",)
            else:
                test, visits, extra = case, 2 if case == "RewardReconnect" else int(bool(step)), ()
            for visit in range(1, visits + 1):
                client, _ = start(f"Client{visit}", address, "-game", "-windowed", "-RenderOffscreen",
                                  "-ResX=1000", "-ResY=720", *extra)
                if visit == visits:
                    break
                if not wait_for_marker(log, f"{test} offline={visit}", [server], timeout=150):
                    return False
                if client.poll() is None:
                    client.terminate()
                client.wait(timeout=30)
                processes.remove(client)
            return wait_for_tests([(log, f"GalaxyHaven.Server.{test}")], processes, timeout=180 if restart else 150)
        if case == "HomeReopen" and not wait_for_marker(log, "ServerReopen ready", processes):
            return False
        if server_tests:
            tests = [(log, "GalaxyHaven." + t) for t in server_tests]
        else:
            test = "GalaxyHaven.Network." + case
            server_case = {"PlanetTravel": "FirstFlight", "Freight": "Freight", "ArcheryInterrupt": "Archery", "ArcheryQuiver": "ArcheryQuiver",
                           "FieldHunt": "FieldHunt", "PackHunt": "PackHunt", **WORK_CASES,
                           "HomeReopen": "HomeScene", "BridgeWorkshop": "BridgeWorkshop"}.get(case)
            tests = [(log, "GalaxyHaven.Server." + server_case)] if server_case else []
            limit = f"t.MaxFPS {max_fps}," if max_fps else ""
            late_terrain = case == "Terrain" and os.environ.get("GH_TERRAIN_LATE_JOIN") == "1"
            for client in clients:
                display = ["-ResX=1000", "-ResY=720"]
                if case == "BridgeWorkshop" and client == "Client1":
                    display.append("-TestExit=Automation Test Queue Empty")
                if client == "Client1Return":
                    # 旧进程退出与权威会话解绑缺一不可。乙、专服继续运行，甲复用原凭据。
                    owner_test = (session / "Client1.log", test)
                    if not wait_for_tests([owner_test], [p for p in processes if p is not owner], timeout=150):
                        return False
                    tests.remove(owner_test)
                    try:
                        if owner.wait(timeout=30) != 0:
                            return False
                    except subprocess.TimeoutExpired:
                        print("原客户端未退出")
                        return False
                    processes.remove(owner)
                    if not wait_for_marker(log, "ServerBridgeWorkshop offline", processes):
                        return False
                    display.append("-GHWorkshopReturn")
                if client == "Client3":
                    # 脱落后才连接，独立核对没有收到逐跳增量的客户端。
                    if not wait_for_tests(tests, processes):
                        return False
                    tests.clear()
                    display.append("-GHFireLate")
                if baseline and case in GROUPS:
                    # 首端先完成落地，施工者和观察者不会因连接时序交换。
                    if client == "Client2":
                        deadline = time.monotonic() + 90
                        while time.monotonic() < deadline and all(p.poll() is None for p in processes):
                            if "GalaxyHaven landing:" in read_log(log):
                                break
                            time.sleep(.25)
                        else:
                            print(case, "等待施工端落地失败")
                            return False
                    elif ray := baseline[1].get("replay", {}).get(case):
                        display.append(f"-GHGroupRay={ray}")
                if case in ("StockHouseFull", "StockHouseCraft", "UnifiedGUI"):
                    if os.environ.get("GH_TEST_WIDE") == "1":
                        display = ["-ResX=1920", "-ResY=1080", "-culture=en"]
                    elif case == "UnifiedGUI":
                        display = ["-ResX=900", "-ResY=600"]  # 与运行游戏.bat 的双端窗口一致
                    display.append(f"-GHBuildFrames={session / case}")
                if case in ("Arrival", "Traversal", "Terrain", "ArcheryInput"):
                    # 窗口移动、界面缩放都不应改变屏幕准星和鼠标射线的对应关系。
                    display = (["-ResX=1280", "-ResY=720"] if client == "Client1" else
                               ["-ResX=1600", "-ResY=900"]) + ["-WinX=143", "-WinY=81"]
                if case == "Hotbar" and os.environ.get("GH_HOTBAR_WIDE") == "1":
                    display = (["-ResX=1280", "-ResY=720"] if client == "Client1" else
                               ["-ResX=1920", "-ResY=1080", "-GHDebugTools"])
                if late_terrain and client == "Client1":
                    display.append("-TerrainFirst")
                process, path = start(client, address, "-game", "-d3d11" if sys.platform == "win32" else "-vulkan",
                                "-windowed", "-RenderOffscreen", *display,
                                f"-GameUserSettingsIni={session / client}.ini", f"-ExecCmds={limit}{automation} ^{test}$")
                tests.append((path, test))
                if client == "Client1":
                    owner = process
                    if late_terrain or case in ("Wildlife", "DebugLateJoin", "DebugAnimationJoin", "HitRace",
                                               "CatalogLateJoin", "FacilityVariant", "BridgeWorkshop"):
                        if not wait_for_marker(path, f"Network{case} ready", processes):
                            return False
        if following:
            return run_batch(session, batch, clients, processes)
        if not wait_for_tests(tests, processes, timeout=450 if case in ("PlanetTravel", "Freight") else 190):
            return False
        if os.environ.get("GH_HIT_LOSS") == "1" and case in ("HitFeedback", "HitControl", "HitRace", "MeleeInput", "MeleeCancel"):
            for name in ("Server", *clients):
                if "PktLoss set to 2" not in read_log(session / f"{name}.log"):
                    print(name, "未确认 2% 丢包已生效")
                    return False
            print("三端均已确认 2% 丢包", flush=True)
        if lag_ms and not server_tests and case not in RECOVERY:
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
        if flight:
            from verify_planets import collect_hub
            collect_hub(session, clients, seed, hub, hill)
        if not verify_results(session, case, clients, ticket=ticket, second=second, build_traffic=build_traffic):
            return False
        if baseline:
            from building_baseline import capture
            output, config = baseline
            try:
                print("建造基线", capture(session, case, clients, output, config), flush=True)
            except (ValueError, OSError) as error:
                print(case, "未保存建造基线", error, flush=True)
                return False
        return True
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
        for process in processes:
            try:
                process.wait(timeout=30)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cases", nargs="*")
    parser.add_argument("--suite", choices=SUITES, help="选择模块，默认执行 L2")
    parser.add_argument("--level", choices=range(4), type=int, help="0 规则库、1 专服、2 核心联机、3 全套 UE")
    parser.add_argument("--changed-since", metavar="TAG", help="按本地标签筛选受影响用例，L1、L2 需两仓同名标签")
    parser.add_argument("--plan", action="store_true", help="只列出组件或启动分组，不创建会话")
    parser.add_argument("--reuse", action=argparse.BooleanOptionalAction, help="相邻可隔离用例共用进程，L2 默认开启")
    parser.add_argument("--quick", action="store_true",
                        help="自动化就绪后立即查找执行进程，未指定用例时只跑 " + " ".join(QUICK_CASES))
    parser.add_argument("--port", type=int, default=8441)
    parser.add_argument("--lag-ms", type=int, default=0, help="专服与每个客户端分别增加的发包延迟（毫秒）")
    parser.add_argument("--variance-ms", type=int, default=0, help="发包延迟的上下浮动量（毫秒）")
    parser.add_argument("--max-fps", type=int, default=0, help="客户端帧率上限，零表示沿用引擎设置")
    parser.add_argument("--build-traffic", action="store_true", help="从专服日志统计建筑增量与快照 RPC 的字节数")
    parser.add_argument("--build-baseline", type=Path, metavar="DIR", help="将通过验收的建造用例逐一写入新基线目录")
    parser.add_argument("--build-replay", type=Path, metavar="DIR", help="重放已采集的组合首放射线并采样多组叠建预览")
    args = parser.parse_args()
    if args.build_replay and not args.build_baseline:
        parser.error("--build-replay 需要 --build-baseline 指定新的采集目录")
    if not 0 <= args.variance_ms <= args.lag_ms or args.max_fps < 0:
        parser.error("帧率与延迟不能为负数，浮动量需介于零和发包延迟之间")
    if args.suite and (args.cases or args.build_replay):
        parser.error("--suite 与显式用例和 --build-replay 分开使用")
    if not args.suite and (args.level is not None or args.changed_since):
        parser.error("--level 和 --changed-since 需要指定 --suite")
    if args.suite and args.level is None:
        args.level = 2
    if args.level == 3 and args.changed_since:
        parser.error("L3 始终完整验收，请移除 --changed-since")
    if args.level == 0 and (args.build_traffic or args.lag_ms or args.max_fps):
        parser.error("L0 不使用联机或帧率参数")
    if args.build_baseline and args.suite and (args.suite != "building" or args.level == 0):
        parser.error("建造基线只支持 building 的 L1 至 L3")
    isolated = args.build_baseline or args.build_traffic or args.lag_ms or args.level in (0, 1, 3)
    if isolated and args.reuse:
        parser.error("规则库、专服、完整验收及基线、流量和延迟采集不支持 --reuse")
    reuse = not isolated and (args.level == 2 if args.reuse is None else args.reuse)
    config = json.loads(read_log(ROOT / "dependencies.yaml"))
    tools = workspace.resolve(config["gametools"], "GAMETOOLS_ROOT")
    root = workspace.resolve(config["unreal"], "UE_ROOT")
    local = ROOT.parent / "ThirdPart/UnrealEngine"
    if not os.environ.get("UE_ROOT") and not (root / "Engine").is_dir() and (local / "Engine").is_dir():
        root = local
    scenarios = ("Server", *PLAYER_SAVE_CASES, "HubProtection", "FieldProtection", "ContactServer", "TrainingServer", "WildServer", "FieldHuntServer", "WildCombat", *JOURNEY, *EFFECT_CASES, *NETWORK_CASES)
    if args.suite:
        try:
            cases = select_cases(args.suite, args.level, args.changed_since, ROOT, tools)
        except ValueError as error:
            parser.error(str(error))
        print(f"{args.suite} L{args.level}", "变更基准 " + args.changed_since if args.changed_since else "全部所选用例")
        if not cases:
            print("本级无匹配改动，未执行任何测试")
            sys.exit(0)
        if args.level == 0:
            command = ["cmake", "-DONLY=" + ",".join(cases), "-P", "build.cmake"]
            print(tools, *command, flush=True)
            if args.plan:
                sys.exit(0)
            try:
                workspace.ensure_cmake(root)
                sys.exit(subprocess.call(command, cwd=tools))
            except (OSError, ValueError) as error:
                parser.error(str(error))
        args.quick = True
    elif args.build_baseline:
        cases = args.cases or (sorted(GROUPS) if args.build_replay else ("BuildingServer", *BUILDING))
    else:
        cases = args.cases or (QUICK_CASES if args.quick else scenarios)
    if "A2Restore" in cases and (args.lag_ms or args.max_fps or args.build_traffic):
        parser.error("A2Restore 沿用星球固定验收参数，不接受延迟、限帧或建造流量参数")
    for case in cases:
        if case not in (*scenarios, "A2Restore", *DEBUG_CASES, *BUILDING, *SERVER_CASES, "ItemVariant", "AllItems", "SkillVariant",
                        "QuestVariant", "FacilityVariant", "BlueprintLibrary", "SharedRules"):
            parser.error(f"未知测试 {case}")
    if args.build_baseline:
        from building_baseline import SWITCHES, load, report
        supported = ("BuildingServer", *BUILDING)
        if args.suite == "building":
            cases = [case for case in cases if case in supported]
        if not set(cases).issubset(supported) or len(set(cases)) != len(cases):
            parser.error("建造基线仅接受不重复的用例 " + " ".join(supported))
        rays = {}
        if args.build_replay:
            if not set(cases).issubset(GROUPS):
                parser.error("仅支持组合射线重放 " + " ".join(sorted(GROUPS)))
            try:
                source, _ = load(args.build_replay)
                for case in cases:
                    ray = source[case]["group_ray"]
                    if not re.fullmatch(r"[-+0-9.eE]+(?:_[-+0-9.eE]+){5}", ray):
                        parser.error(f"{case} 射线格式无效")
                    rays[case] = ray
            except (KeyError, OSError, ValueError, TypeError) as error:
                parser.error(f"不能读取组合首放射线 {error}")
    groups = sessions(cases, reuse)
    print(f"{len(cases)} 个场景，{len(groups)} 次会话调度", flush=True)
    if args.plan:
        for group in groups:
            print("共用进程" if len(group) > 1 else "独立会话", *group)
        sys.exit(0)
    host = workspace.host_platform()
    binary = root / "Engine/Binaries" / host.name / host.editor
    workspace.ensure_world_data(binary, test_home=any(case not in PUBLIC_CASES for case in cases))
    baseline = None
    if args.build_baseline:
        versions = {}
        for name, path in (("GalaxyHaven", ROOT), ("GameTools", tools)):
            revision = workspace.git(path, "rev-parse", "HEAD")
            versions[name] = revision + ("+dirty" if workspace.git(path, "status", "--porcelain") else "")
        try:
            args.build_baseline.mkdir(parents=True, exist_ok=False)
        except OSError as error:
            parser.error(f"请指定新的建造基线目录 {error}")
        baseline = args.build_baseline, dict(versions=versions, cases=sorted(cases), platform=host.name, seed=2026,
            switches={name: os.environ.get(name) == "1" for name in SWITCHES},
            lag_ms=args.lag_ms, variance_ms=args.variance_ms, max_fps=args.max_fps,
            build_traffic=args.build_traffic, quick=args.quick, wide=os.environ.get("GH_TEST_WIDE") == "1")
        if rays:
            baseline[1]["replay"] = rays
    failed = []
    started = time.monotonic()
    for group in groups:
        start = time.monotonic()
        print("启动", *group, flush=True)
        if not run_case(binary, group[0], args.port, args.lag_ms, args.variance_ms, args.max_fps,
                        args.build_traffic, args.quick, baseline, group[1:]):
            failed.append("+".join(group))
        print(f"会话耗时 {time.monotonic()-start:.1f} 秒", *group, flush=True)
    if baseline and not failed:
        try:
            if not report(*load(args.build_baseline)):
                failed.append("建造对照")
        except (OSError, ValueError, KeyError, TypeError) as error:
            parser.error(str(error))
    print(f"共 {len(groups)} 次调度，耗时 {time.monotonic()-started:.1f} 秒，失败组", failed)
    sys.exit(bool(failed))
