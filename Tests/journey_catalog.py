"""核对专服发布的业务目录、交易记录和双端使用的版本。"""
import csv
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
VERSION_ERRORS = {
    "QuestVariant": "委托版本与专服不一致",
    "SkillVariant": "技能版本与专服不一致",
    "ItemVariant": "物品版本与专服不一致",
    "Catalog": "两端目录版本不一致",
    "CatalogReject": "两端目录版本不一致",
    "FacilityVariant": "两端目录版本不一致",
}


def catalog_size(fixture, *tables):
    """按正式表和当次附加的测试表计算启用行数，增加游戏内容后仍能核对目录完整性。"""
    count = 0
    for table in tables:
        source = ROOT / "GameData" / f"{table}.csv"
        extra = ROOT / "Tests" / "GameData" / fixture / source.name
        for path in (source, extra) if extra.exists() else (source,):
            with path.open(encoding="utf-8-sig", newline="") as stream:
                count += sum(row.get("Enabled", "On") == "On" for row in csv.DictReader(stream))
    return count


def published_version(case, data):
    """只在条数和专服裁决都符合预期时，返回客户端应使用的版本。"""
    if case == "QuestVariant":
        quests = catalog_size(case, "World/Quests")
        monsters = catalog_size(case, "World/Monsters")
        tables = catalog_size(case, "World/LootTables")
        published = re.search(rf"Quest catalog version=([1-9]\d*) quests={quests} monsters={monsters} tables={tables} "
                              r"monsterVersion=[1-9]\d* lootVersion=[1-9]\d*\b", data)
        if not published:
            print("专服委托、怪物或掉落表条数或版本不符")
            return None
        serial = published[1]
        grants = re.findall(r"Quest defeat player=(\d+) encounter=(\d+) monster=6091 table=7091 "
                            r"version=(\d+) quest=5091 progress=1 pending=1\b", data)
        if (len(grants) != 2 or grants[0][0] == grants[1][0] or grants[0][1:] != grants[1][1:]
                or data.count("Quest defeat player=") != 2):
            print("同场贡献者或个人掉落次数不符", grants)
            return None
        # 每人并行接两单、交一单，战利品依次经历满包、入包、重复领取拒绝。
        events = re.findall(r"Journey id=\d+ action=(9|12|13) owner=(\S+) result=(\d+) replay=0\b", data)
        owners = {owner for _, owner, _ in events}
        if len(owners) != 2:
            return None
        for owner in owners:
            awards = [(op, result) for op, who, result in events if who == owner and (op == "13" or result == "0")]
            if awards != [("9", "0"), ("9", "0"), ("13", "4"), ("13", "0"), ("13", "7"), ("12", "0")]:
                print("专服委托或领取次数不符", owner, awards)
                return None
        return serial
    if case == "SkillVariant":
        skills = catalog_size(case, "Combat/Skills")
        published = re.search(rf"Skill catalog version=([1-9]\d*) entries={skills}\b", data)
        if not published:
            print("专服技能条数不符")
            return None
        serial = published[1]
        # 18 学习、19 施放。两次位移学习、一次被动学习、一次轻步，重放不能再次提交。
        accepted = re.findall(
            rf"Journey id=(\d+) action=(18|19) owner=(\S+) result=0 replay=(\d) revision=(\d+) "
            rf".*? definition=(\d+) catalog={serial}\b", data)
        steps = [(action, replay, skill) for _, action, _, replay, _, skill in accepted]
        if steps != [("18", "0", "3091"), ("18", "1", "3091"), ("18", "0", "3092"),
                     ("18", "0", "3093"), ("18", "1", "3093"), ("19", "0", "3091"), ("19", "1", "3091")]:
            print("技能学习、施放或回执重放不符", accepted)
            return None
        if len({row[2] for row in accepted}) != 1:
            print("其他玩家也成功学习或施放了技能")
            return None
        for previous, current in zip(accepted, accepted[1:]):
            if current[3] == "1" and (current[0], current[4]) != (previous[0], previous[4]):
                print("技能重放未沿用原请求编号和日志版本", previous, current)
                return None
        return serial
    if case == "ItemVariant":
        published = re.search(r"Item catalog version=([1-9]\d*)", data)
        if not published:
            print("物品目录未发布")
            return None
        serial = published[1]
        equipped = re.findall(rf"Equipment authority entry=(128|40) version={serial} accepted=1\b", data)
        if equipped != ["128", "40", "128"]:
            print("同类武器换装顺序或版本不符", equipped)
            return None
        return serial
    if case in ("Catalog", "CatalogReject", "FacilityVariant"):
        fixture = case if case == "FacilityVariant" else "JourneyCatalog"
        shops = catalog_size(fixture, "Economy/Shops") + (64 if case == "Catalog" else 0)
        recipes = catalog_size(fixture, "Economy/Recipes")
        facilities = catalog_size(fixture, "Building/Facilities")
        published = re.search(rf"Offers shops=([1-9]\d*)/{shops} recipes=([1-9]\d*)/{recipes} "
                              rf"facilities=([1-9]\d*)/{facilities}\b", data)
        if not published:
            print("未找到条数正确的商品、配方和设施目录")
            return None
        shop_version, recipe_version, facility_version = published.groups()
        if case == "FacilityVariant":
            decisions = re.findall(r"Journey id=\d+ action=(\d+) owner=\S+ result=(\d+) replay=0 "
                                   r".* definition=(2097|8091) catalog=(\d+)\b", data)
            if decisions != [("28", "1", "2097", recipe_version), ("8", "0", "8091", facility_version),
                             ("28", "0", "2097", recipe_version)]:
                print("错站拒绝、设施建造或开工裁决不符", decisions)
                return None
            if len(re.findall(r"Journey ready owner=\S+ order=1 revision=\d+ definition=2097\b", data)) != 1:
                print("砖坊完工次数错误")
                return None
        if case == "Catalog":
            accepted = re.findall(r"Journey id=\d+ action=(\d+) owner=\S+ result=0 replay=0 "
                                  r".* definition=(1091|2091) catalog=(\d+)\b", data)
            if accepted != [("27", "1091", shop_version), ("28", "2091", recipe_version)]:
                print("商品与配方没有各自使用对应的目录版本", accepted)
                return None
        if case == "CatalogReject":
            stale = re.findall(r"Journey id=\d+ action=27 owner=(\S+) result=2 replay=0 "
                               rf".* definition=1091 catalog={recipe_version}\b", data)
            if len(stale) != 2 or stale[0] == stale[1] or shop_version == recipe_version:
                print("未验证两名玩家用配方版本交易时均被拒绝")
                return None
            remote = re.findall(r"Journey id=\d+ action=27 owner=(\S+) result=1 replay=0 "
                                rf".* definition=1012 catalog={shop_version}\b", data)
            if sorted(remote) != sorted(stale):
                print("未验证同两名玩家提交有效版本的异星收购时均被拒绝")
                return None
        return published.groups()


def verify_version(case, actor, data, serial):
    versions = ("shops=%s recipes=%s facilities=%s" % serial if isinstance(serial, tuple) else f"version={serial}")
    if not re.search(rf"Network{case} OK .* {versions}\b", data):
        print(actor, VERSION_ERRORS[case])
        return False
    if case == "Catalog" and not re.search(r"Catalog pagination pagesTurned=[1-9]\d*", data):
        print(actor, "未通过分页访问末页商品")
        return False
    return True
