"""从实际注册表生成调参索引。运行不带参数的脚本检查遗漏或失效的条目。"""
import argparse
import csv
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Source"
TABLES = SOURCE / "GalaxyHavenGameplay/Public/Debug"
CATALOG = ROOT / "Tests/debug_parameter_catalog.json"

# 关联回归入口。命中源码位置只证明存在消费点，实测范围另见验证记录。
SCENARIOS = {
    "Archery": "Archery",
    "Camera": "DebugLocal", "BuildInput": "ContinuousPlacement", "Placement": "DebugPlacement",
    "Movement": "DebugSprint", "Mount": "Mount", "Melee": "Actions", "Combat": "DebugCombat",
    "Building": "BlockRepair", "Physics": "Impact", "World": "DebugDomains", "Audio": "Actions",
    "Wildlife": "Wildlife", "Terrain": "Terrain", "Economy": "DebugDomains",
    "Crafting": "Mill", "Inventory": "PackActions", "Journey": "TransactionReplay",
    "Vitals": "Guard", "Dash": "QuestTradeSkill", "Training": "TrainingServer", "Quest": "QuestTradeSkill",
    "Presentation": "DebugLocal", "Network": "DebugCatalog", "TerrainUI": "Terrain", "Harvest": "HarvestRace",
    "Loot": "FightAndLoot",
}
LIMITS = [
    ["需要新世界", "生成器版本、直径和地表种子", "地形校验由专服和两端共同完成，生成器版本由构建决定"],
    ["固定协议", "积木网格大小、接头布局和序列化容量", "修改协议和碰撞生成后重新构建并回归"],
    ["重算受限", "承载重算会导致坍塌、同材质已有受损格", "拒绝整批，清理风险后可重新提交"],
    ["重建受限", "已有物体的质量、碰撞形状", "刚体惯量、约束和睡眠状态尚无原地迁移路径"],
    ["规划", "未接入的天气、完整音频混音和载具系统", "随实际消费者新增"],
]


def definitions(path, business):
    for line in path.read_text(encoding="utf-8").splitlines():
        include = re.fullmatch(r'#include "Debug/(\w+\.inl)"', line)
        if include:
            yield from definitions(TABLES / include[1], business)
        if line.startswith("GH_PARAM("):
            fields = [f.strip() for f in re.sub(r'TEXT\("([^"]*)"\)', r"\1", line[9:-1]).split(",")]
            assert len(fields) == 11, line
            ident, key, label, domain, unit, default, low, high, step, integer, policy = fields
            if default == "GH_CSV":
                assert key in business, f"缺少业务默认值 {key}"
                default = business.pop(key)
                if integer == "true":
                    assert re.fullmatch(r"-?\d+", default), key
            assert float(low) <= float(default) <= float(high) and float(step) > 0, line
            assert integer in ("true", "false")
            yield dict(id=ident, key=key, label=label, domain=domain, unit=unit, policy=policy,
                       definition=path.name, scenario="Archery" if path.name == "GHArcheryParams.inl"
                       else "ArcheryParty" if path.name == "GHTrainingArcheryParams.inl"
                       else "WildArchery" if path.name == "GHWildArcheryParams.inl"
                       else "HitDebug" if path.name == "GHHitFeedbackParams.inl"
                       else "MeleeCancel" if ident in ("MeleeNoticeMs", "TimeoutMs")
                       else "MeleeInput" if key.startswith("Melee.")
                       else "DebugAnimation" if path.name == "GHAnimationParams.inl"
                       else "DebugServer" if policy == "重算" else SCENARIOS[domain])


def generate():
    business = {}
    with (ROOT / "GameData/Tuning/Business.csv").open(encoding="utf-8-sig", newline="") as stream:
        for row in csv.DictReader(stream):
            key = row["Key"]
            assert key not in business, f"重复业务键 {key}"
            business[key] = row["Value"]
    rows = list(definitions(TABLES / "GHParams.inl", business))
    assert not business, f"未绑定或重复定义的业务默认值 {list(business)}"
    for field in ("id", "key"):
        assert len({r[field] for r in rows}) == len(rows), f"{field} 重复"
    sources = {}
    for module in ["GalaxyHavenClient", "GalaxyHavenGameplay", "GalaxyHavenServer"]:
        for p in sorted((SOURCE / module).rglob("*")):
            if p.name == "GHOptions.inl":
                # 玩家偏好通过注册项的第九列指定项目默认值。
                sources[p.relative_to(SOURCE).as_posix()] = " ".join(
                    "EGHParam::" + line.split(",")[8].strip().rstrip(")")
                    for line in p.read_text(encoding="utf-8").splitlines() if line.startswith("GH_OPTION("))
                continue
            if p.suffix not in (".cpp", ".h") or "Tests" in p.parts or "Test" in p.name:
                continue
            if p.name in ("GHDebugTuning.cpp", "GHProjectTuning.cpp", "GHDebug.h", "GHParamId.h"):
                continue
            sources[p.relative_to(SOURCE).as_posix()] = p.read_text(encoding="utf-8-sig")
    for row in rows:
        pattern = re.compile(r"\b(?:EGHParam|P)::" + row["id"] + r"\b")
        row["consumers"] = [name for name, text in sources.items() if pattern.search(text) or
                            (row["definition"] == "GHMoveParams.inl" and
                             re.search(r"\b" + row["id"] + r"\b", text))]
    return {"version": 1, "parameters": rows, "limits": LIMITS}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true")
    data = generate()
    if parser.parse_args().write:
        CATALOG.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    assert data == json.loads(CATALOG.read_text(encoding="utf-8")), "调参索引过期，使用 --write 更新并检查差异"
    missing = [row["key"] for row in data["parameters"] if not row["consumers"]]
    print(len(data["parameters"]), "项注册参数，缺少静态引用", missing)
    if missing:
        raise SystemExit(1)
