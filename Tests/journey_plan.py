"""选择本轮规则库组件或 UE 场景。进程启动、结果判定与基线采集由调用方负责。"""
from __future__ import annotations

from pathlib import Path
import subprocess
from typing import NamedTuple

from journey_building import BUILDING, GROUPS

EFFECT_CASES = ("RiposteKill", "PoisonArchery", "FireArchery")
WORK_CASES = {"WorkOrder": "WorkBoard", "WorkTravel": "WorkTravel"}
# 使用隔离存档，一个角色在同一专服完成，可用原槽重登。
PLAYER_SAVE_CASES = ("ShipPilot", "FarmAuthority", "WorkTransfer", "RewardReconnect")


class _Suite(NamedTuple):
    tools: tuple[str, ...]
    server: tuple[str, ...]
    core: tuple[str, ...]
    extra: tuple[str, ...]


SUITES = {
    "extensions": _Suite(
        ("Skill", "Equipment", "Inventory", "Crafting", "Economy", "Math", "Planet", "Terrain", "Voxel", "Quest", "Resource"),
        ("SkillServer", "ItemServer", "QuestServer", "HubProtection"),
        ("SkillVariant", "CraftAndWear", "A2Restore", "GatherQuest", "GatherOff", "CharacterStore", "Freight", "AntiGravity", *PLAYER_SAVE_CASES),
        ("TransactionReplay", "ItemVariant", "PackActions", "FieldPack")),
    "building": _Suite(
        ("Building", "Destruction", "Math", "Voxel"),
        ("BuildingServer",),
        ("PlacementInput", "BatchPlacement", "StockGroup128", "StockGroup129", "StockEdit"),
        (*BUILDING, "HomeReopen", "BridgeWorkshop")),
    "combat": _Suite(
        ("Combat", "Action", "Attributes", "Skill"),
        ("TrainingServer", "ContactServer"),
        ("MeleeInput", "ArcheryInput"),
        ("SkillServer", "SkillVariant", "WildServer", "AirCombo", "MeleeCancel", "Guard", "MultiHit", "HitControl",
         "HitFeedback", "HitRace", "Actions", "WeaponArt", "Archery", "ArcheryParty", "ArcheryQuiver",
         "ArcheryInterrupt", "Firearms", "WildArchery", "WildCombat", "RewardReconnect", *EFFECT_CASES)),
    "work": _Suite(
        ("Action", "Planet", "Inventory", "Crafting"),
        ("FacilityServer", "WildServer"),
        (*WORK_CASES, "HomeTransfer"),
        ("WorkTransfer", "FarmAuthority", "Mill", "FacilityVariant", "CraftAndWear", "HubProtection")),
    "inventory": _Suite(
        ("Inventory", "Equipment", "Crafting", "Economy", "Action"),
        ("Server", "ItemServer"),
        ("Hotbar", "FieldPack"),
        ("PackActions", "ItemVariant", "AllItems", "CraftAndWear", "TransactionReplay", "Mill", "Catalog",
         "WorkOrder", "BridgeWorkshop", "WorkTransfer", "SkillServer", "ArcheryQuiver", "ArcheryInterrupt",
         "HomeReopen", "HomeTransfer", "CharacterStore", "HubProtection", "FacilityVariant", "Terrain")),
}

# 仅登记启动条件相同、不读写跨场次档案、能在新世界独立开始的用例。
_BATCHES = ({"PlacementInput", "ContinuousPlacement", "BatchPlacement"}, set(GROUPS))


def sessions(cases, reuse):
    """仅合并相邻且明确允许共用进程的场景，保持调用者要求的顺序。"""
    groups = []
    for case in cases:
        if reuse and groups and any(case in pool and groups[-1][0] in pool for pool in _BATCHES):
            groups[-1].append(case)
        else:
            groups.append([case])
    return groups


def _changes(repo: Path, tag: str) -> set[str]:
    # 不折叠重命名，跨模块移动时旧、新目录各算一次。分开读取索引和工作树，包含未跟踪源码。
    paths = set()
    for args in (("diff", "--cached", "--name-only", "--no-renames", "-z", f"refs/tags/{tag}^{{commit}}", "--"),
                 ("diff", "--name-only", "--no-renames", "-z", "--"),
                 ("ls-files", "--others", "--exclude-standard", "-z")):
        try:
            names = subprocess.check_output(["git", "-C", repo, *args])
        except (OSError, subprocess.CalledProcessError) as error:
            raise ValueError(f"无法读取 {repo} 相对标签 {tag} 的改动") from error
        paths.update(p for p in names.decode("utf-8", errors="replace").split("\0") if p and not p.endswith(".md"))
    return paths


def select_cases(suite: str, level: int, changed_since: str | None, root: Path, tools: Path) -> list[str]:
    """L0 选 GameTools 组件，L1 专服，L2 加核心联机，L3 始终整套。空列表表示本级没有匹配项。"""
    spec = SUITES[suite]
    if level == 3:
        return list(dict.fromkeys(spec.server + spec.extra + spec.core))
    cases = (spec.tools, spec.server, spec.server + spec.core)[level]
    if changed_since is None:
        return list(cases)

    rules = _changes(tools, changed_since)
    game = _changes(root, changed_since) if level else set()
    known = {name.lower() for group in SUITES.values() for name in group.tools}
    modules = set()
    for path in rules:
        parts = path.split("/")
        if len(parts) < 3 or parts[0] != "modules" or parts[1] not in known:
            return list(cases)
        modules.add(parts[1])
    if level == 0:
        return [name for name in cases if name.lower() in modules]

    # 多套专服场景共用战斗与物品，联机落地还需要地形。不能只按 L0 的直接依赖筛选。
    shared = {"inventory", "math", "equipment", "combat", "action", "attributes"}
    if level == 2:
        shared.update(("planet", "terrain", "voxel"))
    if modules & shared or any(name.lower() in modules for name in spec.tools):
        return list(cases)
    client = False
    for path in game:
        parts = path.split("/")
        if len(parts) < 5 or parts[0] != "Source" or parts[2] != "Private":
            return list(cases)
        area = parts[3].lower()
        if area not in SUITES:
            return list(cases)
        # 建造和战斗的私有实现通常独立。火箭点燃建筑与共用物品栏跨越两者。
        if {area, suite} == {"building", "combat"} and not parts[-1].startswith(("GHArrow", "GHBuildingFire")):
            continue
        if parts[1] != "GalaxyHavenClient":
            return list(cases)
        client = True
    return list(spec.core) if client and level == 2 else []
