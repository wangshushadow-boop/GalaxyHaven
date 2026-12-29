"""从实际注册表生成调参索引。运行不带参数的脚本检查遗漏或失效的条目。"""
import argparse
from collections import namedtuple
import csv
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Source"
TABLES = SOURCE / "GalaxyHavenGameplay/Public/Debug"
CATALOG = ROOT / "Tests/debug_parameter_catalog.json"
Parameter = namedtuple("Parameter", "id key label domain unit default low high step integer policy")

# 仅检查允许引用调参键的数值列，避免把标签、资源名、备注等文本计为引用。
# 远程表按手持类型和物品规则解析动态绑定，其余行间约束由 UE 的目录校验负责。
BOW_FIELDS = ("Bonus", "DrawMs", "HoldMs", "SpeedCmS", "Bundle", "Wood", "ArrowEffect",
              "PoisonPower", "PoisonDurationMs", "PoisonIntervalMs", "PoisonMaxStacks",
              "FirePower", "FireDurationMs", "FireIntervalMs")
BOW_ALIASES = {"Damage": "Power", "Capacity": "Quiver", "RangeCm": "Range", "RadiusCm": "Radius",
               "HeightCm": "Height", "BackToleranceDeg": "BackTolerance", "SpeedCmS": "Speed"}
BUSINESS_FIELDS = {
    "Building/FacilityCosts": ("Quantity",),
    "Combat/Effects": ("Value",),
    "Combat/Skills": ("LearnPrice", "DurationMs", "Speed"),
    "Economy/RecipeInputs": ("Quantity",),
    "Economy/Recipes": ("Quantity", "DurationMs"),
    "Economy/Shops": ("Quantity", "UnitPrice"),
    "Items/Weapons": ("ReachCm", "HalfAngleDeg", "OffsetMs"),
    "Items/RangedWeapons": ("Damage", "IntervalMs", "Capacity", "ReloadMs", "RangeCm", "RadiusCm",
                            "HeightCm", "BackToleranceDeg", *BOW_FIELDS),
    "World/LootEntries": ("Weight",),
    "World/Monsters": ("Health", "Power", "RespawnMs"),
    "World/Quests": ("Target", "Reward"),
}
INTEGER = re.compile(r"-?[0-9]+")
DECIMAL = re.compile(r"-?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)")

# 关联回归入口。命中源码位置只证明存在消费点，实测范围另见验证记录。
SCENARIOS = {
    "Archery": "Archery",
    "Firearms": "Firearms",
    "Camera": "DebugLocal", "BuildInput": "ContinuousPlacement", "Placement": "DebugPlacement",
    "Movement": "DebugSprint", "Mount": "Mount", "Melee": "Actions", "Combat": "DebugCombat",
    "Building": "StockEdit", "Physics": "StockFall", "World": "DebugDomains", "Audio": "Actions",
    "Wildlife": "Wildlife", "Terrain": "Terrain", "Economy": "DebugDomains",
    "Crafting": "Mill", "Facility": "FacilityVariant", "Inventory": "PackActions", "Journey": "TransactionReplay",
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


def read_rows(path, fields=()):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        for field in fields:
            assert field in (reader.fieldnames or ()), f"{path.name} 缺少列 {field}"
        return list(reader)


def business_defaults():
    values = {}
    for row in read_rows(ROOT / "GameData/Tuning/Business.csv"):
        key = row["Key"]
        assert key and key not in values, f"业务键为空或重复 {key!r}"
        values[key] = row["Value"]
    return values


def firearm_fields():
    # 各枪型的同名字段共用取值范围，未注册的枪也使用该列的约束。
    registered, limits = {}, {}
    for _, param in parameter_rows(TABLES / "GHParams.inl"):
        registered[param.key] = param.domain == "Firearms" and param.default == "GH_CSV"
        if not registered[param.key]:
            continue
        field = param.key.rsplit(".", 1)[-1]
        limit = (float(param.low), float(param.high), param.integer == "true")
        previous = limits.setdefault(field, limit)
        assert previous == limit, f"枪械字段 {field} 的取值范围不一致"
    return registered, limits


def ranged_bindings(folder, rules, business):
    # 同一外观可以服务多把武器，只有规则的 Key 决定该枪可以引用的参数。
    pending = {r["Id"]: r["Hand"] for r in read_rows(folder / "Items.csv") if r["Hand"] in ("Bow", "Firearm")}
    keys = {r["Id"]: r["Key"] for r in rules}
    registered, limits = firearm_fields()
    fields = BUSINESS_FIELDS["Items/RangedWeapons"]
    bound = set()
    for row in read_rows(folder / "RangedWeapons.csv", ("ItemId", *fields)):
        item = row["ItemId"]
        source = f"RangedWeapons.csv ItemId={item}"
        hand = pending.pop(item, None)
        assert hand, f"{source} 重复或未定义远程物品"
        gun = hand == "Firearm"
        assert not gun or keys.get(item), f"{source} 缺少枪械规则"
        for field in fields:
            value = row[field] or ""
            if (gun and field in BOW_FIELDS) or (not gun and field == "ReloadMs"):
                assert value == "-", f"{source} {field} 需要 -"
                continue
            key = f"{keys[item]}.{field}" if gun else "Bow." + BOW_ALIASES.get(field, field)
            if gun and key not in registered and key not in business:
                assert field in limits, f"{source} 缺少枪械字段 {field} 的取值范围"
                low, high, integer = limits[field]
                assert DECIMAL.fullmatch(value) and low <= float(value) <= high and (
                    not integer or float(value).is_integer()), f"{source} {field} 需要有效数值常量"
                continue
            assert not gun or registered.get(key), f"{source} {key} 不是枪械参数"
            assert value == key and key in business, f"{source} {field} 需要已注册的 {key}"
            bound.add(key)
    assert not pending, f"RangedWeapons.csv 缺少物品 {sorted(pending)}"
    return bound


def check_references(business):
    referenced, ranged = set(), set()
    for table, fields in BUSINESS_FIELDS.items():
        if table == "Items/RangedWeapons":
            ranged = ranged_bindings(ROOT / "GameData/Items", default_rules(), business)
            referenced.update(ranged)
            continue
        for line, row in enumerate(read_rows(ROOT / "GameData" / (table + ".csv"), fields), 2):
            for field in fields:
                value = row[field] or ""
                if table == "Economy/Recipes" and field == "DurationMs" and value == "-" and row["Kind"] == "Craft":
                    continue
                if DECIMAL.fullmatch(value):
                    continue
                assert value in business, (
                    f"{table}.csv 第 {line} 行 {field}={value!r} 需要数值或已注册的 CSV 业务键")
                referenced.add(value)
    missing = business.keys() - referenced
    assert not missing, f"没有业务表引用的 CSV 参数 {sorted(missing)}"
    return ranged


def parameter_rows(path):
    for line in path.read_text(encoding="utf-8").splitlines():
        include = re.fullmatch(r'#include "Debug/(\w+\.inl)"', line)
        if include:
            yield from parameter_rows(TABLES / include[1])
        if line.startswith("GH_PARAM("):
            fields = [f.strip() for f in re.sub(r'TEXT\("([^"]*)"\)', r"\1", line[9:-1]).split(",")]
            assert len(fields) == 11, line
            yield path, Parameter(*fields)


def definitions(path, business):
    for path, fields in parameter_rows(path):
        ident, key, label, domain, unit, default, low, high, step, integer, policy = fields
        if default == "GH_CSV":
            assert key in business, f"缺少业务默认值 {key}"
            default = business.pop(key)
            # 与导入器的 std::from_chars 固定小数格式保持一致。
            number = INTEGER if integer == "true" else DECIMAL
            assert number.fullmatch(default or ""), f"Business.csv {key} 数值格式错误 {default!r}"
        assert float(low) <= float(default) <= float(high) and float(step) > 0, (
            f"{key} 默认值 {default} 应在 [{low}, {high}] 内且步长 {step} 须为正")
        assert integer in ("true", "false")
        yield dict(id=ident, key=key, label=label, domain=domain, unit=unit, policy=policy,
                   definition=path.name, scenario="Archery" if path.name == "GHArcheryParams.inl"
                   else "ArcheryParty" if path.name == "GHTrainingArcheryParams.inl"
                   else "WildArchery" if path.name == "GHWildArcheryParams.inl"
                   else "HitDebug" if path.name == "GHHitFeedbackParams.inl"
                   else "Climb" if ident in ("MoveJump", "MoveClimb")
                   else "MeleeCancel" if ident in ("MeleeNoticeMs", "TimeoutMs")
                   else "MeleeInput" if key.startswith("Melee.")
                   else "DebugAnimation" if path.name == "GHAnimationParams.inl"
                   else "DebugServer" if policy == "重算" else SCENARIOS[domain])


def config_rows(section_name, array):
    # UE 数组项可重复，逐行保留才能发现重复编号和键。
    section = ""
    prefix = f"+{array}="
    for line in (ROOT / "Config/DefaultGame.ini").read_text(encoding="utf-8-sig").splitlines():
        line = line.strip()
        if line.startswith("["):
            section = line
        if section == f"[/Script/GalaxyHavenGameplay.{section_name}]" and line.startswith(prefix):
            fields = re.findall(r'(\w+)\s*=\s*(?:"([^"]+)"|(-?\w+))', line.removeprefix(prefix))
            row = {name: text or token for name, text, token in fields}
            assert len(row) == len(fields), f"重复配置字段 {line}"
            yield row


def default_rules():
    return config_rows("GHItemRules", "Rules")


def offer_bindings():
    for row in config_rows("GHOfferTuning", "Bindings"):
        assert row.keys() == {"Key", "Field", "Material", "Label"}, f"报价参数声明无效 {row}"
        yield row


def offer_definitions(bindings, business):
    # 与 UE 一样按键名排序。参数编号只有同一套配置的客户端与专服之间能互用。
    for row in sorted(bindings, key=lambda r: r["Key"]):
        key, field, material, label = (row[name] for name in ("Key", "Field", "Material", "Label"))
        assert field in ("BuyPrice", "SellPrice", "BuyQuantity", "SellQuantity", "WorkOutput",
                         "WorkDuration", "WorkInput", "CraftInput", "FacilityInput"), f"{key} 调参用途无效"
        trade = field.startswith(("Buy", "Sell"))
        domain = "Economy" if trade else "Facility" if field == "FacilityInput" else "Crafting"
        price, duration = field.endswith("Price"), field == "WorkDuration"
        low, high = (1, 100000) if price else (10, 600000) if duration else (1, 2048)
        assert re.fullmatch(r"[a-zA-Z][a-zA-Z0-9_.]{0,99}", key), f"报价调参键格式无效 {key}"
        assert material and label and key in business, f"报价声明不完整或缺少业务默认值 {key}"
        value = business.pop(key)
        assert INTEGER.fullmatch(value or "") and low <= int(value) <= high, f"Business.csv {key} 应为 [{low}, {high}] 内的整数"
        yield dict(id=key, key=key, label=label, domain=domain, unit="星币" if price else "ms" if duration else "份",
                   policy="下次交易" if trade else "下次开工", offerField=field, material=material,
                   definition="DefaultGame.ini", scenario=SCENARIOS[domain])


def generate(business=None):
    if business is None:
        business = business_defaults()
    unused = business.copy()
    rows = list(definitions(TABLES / "GHParams.inl", unused))
    rows.extend(offer_definitions(offer_bindings(), unused))
    assert not unused, f"未绑定或重复定义的业务默认值 {list(unused)}"
    ranged = check_references(business)
    for field in ("id", "key"):
        assert len({r[field].casefold() for r in rows}) == len(rows), f"{field} 重复"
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
    # 每个源文件只扫描一次，保留原先的路径顺序和移动快照成员识别规则。
    consumers = {row["id"]: [] for row in rows}
    moves = {row["id"] for row in rows if row["definition"] == "GHMoveParams.inl"}
    for name, text in sources.items():
        used = set(re.findall(r"\b(?:EGHParam|P)::(\w+)", text))
        used.update(moves.intersection(re.findall(r"\b\w+\b", text)))
        if name.endswith("/GHRangedWeapons.cpp") and "Debug::Find(" in text:
            # 只有实际绑定到表格的枪械键，且源码仍读取同名列，才计入动态消费点。
            fields = set(re.findall(r'TEXT\("(\w+)"\),\s*&\w+::\1\b', text))
            used.update(r["id"] for r in rows if r["domain"] == "Firearms" and r["key"] in ranged
                        and r["key"].split(".")[-1] in fields)
        for ident in used.intersection(consumers):
            consumers[ident].append(name)
    for row in rows:
        target = consumers[row["id"]]
        if "offerField" in row:
            for name, text in sources.items():
                if name.endswith("/GHOfferCatalog.cpp") and "F::" + row["offerField"] in text:
                    if name not in target:
                        target.append(name)
        row["consumers"] = sorted(target)
    return {"version": 1, "parameters": rows, "limits": LIMITS}


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("配置检查需要启用 Python 断言，请关闭优化模式")
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    business = business_defaults()
    data = generate(business)
    count = len(data["parameters"])
    print(f"注册参数 {count} 项，业务 CSV 已引用 {len(business)} 项，非业务 {count - len(business)} 项")
    missing = [row["key"] for row in data["parameters"] if not row["consumers"]]
    print("缺少静态引用", missing)
    if missing:
        raise SystemExit(1)
    if args.write:
        CATALOG.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    assert data == json.loads(CATALOG.read_text(encoding="utf-8")), "调参索引过期，使用 --write 更新并检查差异"
