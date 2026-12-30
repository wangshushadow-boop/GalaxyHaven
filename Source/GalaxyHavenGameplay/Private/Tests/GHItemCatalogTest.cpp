#include "Inventory/GHItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHDataTables.h"
#include "Data/GHItemRows.h"
#include "Inventory/GHBagSlots.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHItemCatalogTest, "GalaxyHaven.Inventory.ItemCatalog",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHItemCatalogTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    FItemRows Rows;
    FItemCatalog Catalog;
    const bool bVariants = GH::Data::UseItemFixture();
    if (!bVariants)
    {
        if (!TestTrue(TEXT("原生物品、武器和外观表与运行时目录一致"), LoadItemRows(Rows).IsEmpty() &&
            BuildItemCatalog(Rows, Catalog).IsEmpty() && Catalog.Version && Catalog.Version == ItemCatalogVersion())) return false;
#if WITH_EDITOR
        const auto* Runtime = &ItemCatalog();
        const FString Result = GH::Data::ValidateItems([Runtime]() -> FString
        {
            return &ItemCatalog() != Runtime && ItemCatalogVersion() == Runtime->Version ? TEXT("Rejected") : TEXT("WrongCatalog");
        });
        TestTrue(TEXT("跨表校验读取候选物品，拒绝后恢复运行时目录"), Result == TEXT("Rejected") && &ItemCatalog() == Runtime);
#endif
    }
    // 变体测试在同一份可控样例中移除、再加回练习剑，正式目录可以使用相同编号或键。
    if (!TestTrue(TEXT("读取独立变体样例"), LoadItemRows(Rows, true).IsEmpty())) return false;
    Rows.Items.RemoveAll([](const auto& Row){ return Row.Id == 128; });
    if (!TestTrue(TEXT("未追加练习剑的样例有效"), BuildItemCatalog(Rows, Catalog).IsEmpty())) return false;
    const int32 Original = Catalog.Version;
    const int32 IndexVersion = Catalog.IndexVersion;
    const auto RifleEntry = Catalog.ByKey.FindChecked(TEXT("Rifle"));
    const auto ScoutEntry = Catalog.ByKey.FindChecked(TEXT("Scout"));
    const int32 ScoutIndex = Catalog.Ranged.FindChecked(ScoutEntry).MagazineIndex;
    const auto OriginalMaterials = Catalog.Materials;
    const int32 WeaponVersion = Catalog.Weapons.Version;
    Rows.Items.Swap(0, Rows.Items.Num()-1);
    Rows.Rules.Swap(0, Rows.Rules.Num()-1);
    Rows.Weapons.Swap(0, Rows.Weapons.Num()-1);
    Rows.Ranged.Swap(0, Rows.Ranged.Num()-1);
    Rows.Visuals.Swap(0, Rows.Visuals.Num()-1);
    TestTrue(TEXT("物品、规则与武器表重排不改变版本"), BuildItemCatalog(Rows, Catalog).IsEmpty() &&
        Original == Catalog.Version && IndexVersion == Catalog.IndexVersion && Catalog.Materials == OriginalMaterials &&
        Catalog.Materials[GH::Inventory::Metal] == EEntry::Metal);
    for (const auto& Pair : ItemCatalog().Items)
    {
        const auto& Item = Pair.Value;
        if (!Item.ExtraSlots) continue;
        TestTrue(TEXT("扩容背包由规则指定背槽和容量"), FindItem(Item.Key) == &Item &&
            FindItem(FString::FromInt(int32(Item.Entry))) == &Item && !Item.bStackable &&
            Item.Slot == EWearSlot::Pack && GH::Inventory::MaterialIndex(Item.Key) == GH::Inventory::ResourceCount);
    }
    TestTrue(TEXT("物品键精确匹配，十进制编号不得截断"), FindItem(TEXT("Wood")) == FindItem(EEntry::Wood) &&
        GH::Inventory::MaterialIndex(TEXT("0")) == GH::Inventory::Wood &&
        WearSlot(EEntry::Sword) == INDEX_NONE &&
        !FindItem(TEXT("wood")) && !FindItem(TEXT("17")) && !FindItem(TEXT("256")) && !FindItem(TEXT("0x20")));
    for (const auto& Pair : Catalog.Items)
        if (Pair.Value.Hand == EGHHeldItem::Sword)
            TestTrue(TEXT("样例基础剑不吸血"), Catalog.Weapons.Rows.FindChecked(Pair.Value.Attack).DrainBp == 0);
    const auto& Scout = Catalog.Ranged.FindChecked(ScoutEntry);
    TestTrue(TEXT("扩展枪共用表现，独立分配弹匣与参数，重排不改变下标"),
        Catalog.Items.FindChecked(ScoutEntry).GunStyle == Catalog.Items.FindChecked(RifleEntry).GunStyle &&
        ScoutIndex >= 0 && ScoutIndex < Catalog.MagazineCount && Scout.MagazineIndex == ScoutIndex &&
        ScoutIndex != Catalog.Ranged.FindChecked(RifleEntry).MagazineIndex &&
        Scout.Damage.Get(nullptr) == 13 && Scout.Capacity.Get(nullptr) == 17 &&
        Catalog.Ranged.FindChecked(EEntry::Bow).MagazineIndex == INDEX_NONE);
    const int32 Rifle = Rows.Ranged.IndexOfByPredicate([RifleEntry](const auto& Row){return Row.ItemId == int32(RifleEntry);});
    if (!TestTrue(TEXT("步枪有独立的远程定义"), Rifle != INDEX_NONE)) return false;
    auto Changed = Rows;
    Changed.Ranged[Rifle].Comment = TEXT("不参与战斗");
    TestTrue(TEXT("远程注释不改版本"), BuildItemCatalog(Changed, Catalog).IsEmpty() && Original == Catalog.Version);
    Changed.Ranged[Rifle].RangeCm = TEXT("Bow.Range");
    TestTrue(TEXT("拒绝步枪借用长弓射程并保留旧目录"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("RangeCm")) &&
        Original == Catalog.Version && Catalog.Ranged.FindChecked(RifleEntry).RangeCm.Key == EGHParam::RifleRangeCm);
    Changed = Rows;
    Changed.Ranged[Rifle].Bonus = TEXT("Bow.Bonus");
    TestTrue(TEXT("枪械不能使用蓄力加成"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("Bonus")));
    Changed = Rows;
    Changed.Ranged[Rifle].ItemId = int32(EEntry::Bow);
    TestTrue(TEXT("同一物品不能绑定多组远程参数"), !BuildItemCatalog(Changed, Catalog).IsEmpty());
    Changed.Ranged.RemoveAt(Rifle);
    TestTrue(TEXT("缺失步枪时不能发布半张表"), !BuildItemCatalog(Changed, Catalog).IsEmpty() &&
        Catalog.Ranged.Num() == Rows.Ranged.Num() && Original == Catalog.Version);
    const int32 ScoutRow = Rows.Ranged.IndexOfByPredicate([ScoutEntry](const auto& Row){return Row.ItemId == int32(ScoutEntry);});
    const int32 ScoutRule = Rows.Rules.IndexOfByPredicate([ScoutEntry](const auto& Row){return Row.Id == int32(ScoutEntry);});
    Changed = Rows;
    for (const auto* Invalid : {TEXT("256"), TEXT("0"), TEXT("1.5"), TEXT("Rifle.Capacity")})
    {
        Changed.Ranged[ScoutRow].Capacity = Invalid;
        TestTrue(TEXT("拒绝越界、非整数及串用其他枪的容量"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("Capacity")) &&
            Catalog.Version == Original);
    }
    Changed = Rows;
    Changed.Rules[ScoutRule].GunStyle = EGHFirearmStyle::None;
    TestTrue(TEXT("枪械不可缺少表现"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("GunStyle")));
    Changed.Rules[ScoutRule].GunStyle = EGHFirearmStyle::Pistol;
    TestTrue(TEXT("替换表现不改攻击和弹匣"), BuildItemCatalog(Changed, Catalog).IsEmpty() &&
        Catalog.Version != Original && Catalog.Ranged.FindChecked(ScoutEntry).MagazineIndex == ScoutIndex &&
        Catalog.Ranged.FindChecked(ScoutEntry).Damage.Get(nullptr) == 13);
    Changed = Rows;
    Changed.Rules[ScoutRule].bHeavyHit = true;
    TestTrue(TEXT("重击规则独立于枪型"), BuildItemCatalog(Changed, Catalog).IsEmpty() &&
        Catalog.Version != Original && Catalog.Ranged.FindChecked(ScoutEntry).bHeavyHit);
    Changed = Rows;
    Changed.Visuals[0].Scale = .66f;
    TestTrue(TEXT("仅外观变化也会更新版本"), BuildItemCatalog(Changed, Catalog).IsEmpty() && Original != Catalog.Version);
    Changed = Rows;
    Changed.Weapons[0].ReachCm = TEXT("169");
    TestTrue(TEXT("仅攻击变化也会更新版本"), BuildItemCatalog(Changed, Catalog).IsEmpty() && Original != Catalog.Version);
    Changed = Rows;
    auto* Practice = Changed.Weapons.FindByPredicate([](const auto& Row) { return Row.Key == TEXT("PracticeSword"); });
    if (!TestNotNull(TEXT("练习剑有独立攻击参数"), Practice)) return false;
    Practice->DrainBp = 10000;
    const FName PracticeKey(*Practice->Key);
    if (!TestTrue(TEXT("吸血可达百分之百，单独修改比例更新武器和物品版本"),
        BuildItemCatalog(Changed, Catalog).IsEmpty() && Catalog.Weapons.Version != WeaponVersion &&
        Catalog.Version != Original && Catalog.Weapons.Rows.FindChecked(PracticeKey).DrainBp == 10000)) return false;
    const int32 FullDrainVersion = Catalog.Version;
    for (int32 Invalid : {-1, 10001})
    {
        Practice->DrainBp = Invalid;
        TestTrue(TEXT("吸血比例越界时拒绝整批并保留上版"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("DrainBp")) &&
            Catalog.Version == FullDrainVersion && Catalog.Weapons.Rows.FindChecked(PracticeKey).DrainBp == 10000);
    }
    if (!TestTrue(TEXT("重新载入完整变体样例"), LoadItemRows(Rows, true).IsEmpty()))
        return false;
    const auto* Metal = FindItem(EEntry::Metal);
    TestTrue(TEXT("材料显示采用目录名，越界不读数组"), Metal && Metal->Label == GH::Inventory::MaterialName(GH::Inventory::Metal) &&
        !*GH::Inventory::MaterialName(-1) && !*GH::Inventory::MaterialName(GH::Inventory::ResourceCount));
    TestTrue(TEXT("基础工具和武器保持原编号"), HandItem(EEntry::Sword) == EGHHeldItem::Sword &&
        HandItem(EEntry::Fill) == EGHHeldItem::Shovel && HandItem(EEntry::Tunnel) == EGHHeldItem::Drill &&
        HandItem(EEntry::Gun) == EGHHeldItem::BlockGun && HandItem(EEntry::Bow) == EGHHeldItem::Bow && !FindItem(EEntry(17)));
    TestTrue(TEXT("未注册的编号不允许手持或穿戴"), !IsHandItem(EEntry(255)) &&
        HandItem(EEntry(255)) == EGHHeldItem::Empty && WearSlot(EEntry(255)) == INDEX_NONE);

    if (!TestTrue(TEXT("新增同类武器改变版本"), BuildItemCatalog(Rows, Catalog).IsEmpty() &&
        Catalog.Version && Original != Catalog.Version)) return false;
    const auto CheckVariant = [&Catalog]()
    {
        const auto* Item = Catalog.Items.Find(EEntry(128));
        return Item && Item->Hand == EGHHeldItem::Sword && !Item->IsWearable() && Item->bStarter &&
            Item->Attack == FName(TEXT("PracticeSword")) && Item->Visual == FName(TEXT("PracticeSword")) &&
            Catalog.Weapons.Rows.FindChecked(Item->Attack).DrainBp == 2000;
    };
    TestTrue(TEXT("同类挥砍行为可绑定独立攻击和外观"), CheckVariant());
    const int32 PackRule = Rows.Rules.IndexOfByPredicate([](const auto& Row){return Row.Key == TEXT("TrailPack");});
    const int32 FiberRule = Rows.Rules.IndexOfByPredicate([](const auto& Row){return Row.Key == TEXT("Fiber");});
    if (!TestTrue(TEXT("变体包含背包、材料和头盔规则"), PackRule != INDEX_NONE && FiberRule != INDEX_NONE &&
        Catalog.ByKey.Contains(TEXT("PracticeHelmet")))) return false;
    const auto Helmet = Catalog.ByKey.FindChecked(TEXT("PracticeHelmet"));
    const auto Trail = EEntry(Rows.Rules[PackRule].Id);
    const auto Fiber = EEntry(Rows.Rules[FiberRule].Id);
    const auto& Pack = Catalog.Items.FindChecked(Trail);
    if (!TestTrue(TEXT("可穿戴变体可选填键名，背包独立配置容量"),
        Catalog.Items.FindChecked(Helmet).Slot == EWearSlot::Helmet && Pack.Slot == EWearSlot::Pack &&
        Pack.ExtraSlots == Rows.Rules[PackRule].ExtraSlots && !Pack.bStarter && !Pack.bStackable)) return false;
    TArray<EEntry> Expected;
    for (const auto& Row : Rows.Items)
        if (Row.Slot == TEXT("Bag")) Expected.Add(EEntry(Row.Id));
    Expected.Sort();
    const int32 FiberIndex = Expected.IndexOfByKey(Fiber);
    const auto& Material = Catalog.Items.FindChecked(Fiber);
    if (!TestTrue(TEXT("普通材料按编号分配下标"), Material.bStackable && !Material.bStarter && FiberIndex != INDEX_NONE &&
        Material.Material == FiberIndex && Catalog.Materials == Expected)) return false;
    const int32 Version = Catalog.Version;
    FItemCatalog Other;
    Changed = Rows;
    Changed.Rules[PackRule].ExtraSlots = Pack.ExtraSlots == MaxBonusCells ? MaxBonusCells - 1 : MaxBonusCells;
    TestTrue(TEXT("扩容改变物品版本但不改变材料和弹匣下标"), BuildItemCatalog(Changed, Other).IsEmpty() &&
        Other.Version != Version && Other.IndexVersion == Catalog.IndexVersion);
    Changed = Rows;
    Changed.Rules[FiberRule].Key = TEXT("Fiber_2");
    TestTrue(TEXT("同数量材料替换也必须更新存档下标版本"), BuildItemCatalog(Changed, Other).IsEmpty() &&
        Other.Version != Version && Other.IndexVersion != Catalog.IndexVersion);
    const auto RejectRule = [&](const TCHAR* Reason)
    {
        TestTrue(Reason, !BuildItemCatalog(Changed, Catalog).IsEmpty() && Catalog.Version == Version && CheckVariant());
        Changed = Rows;
    };
    Changed.Rules[FiberRule].Key = TEXT("wood");
    RejectRule(TEXT("拒绝仅大小写不同的重复键"));
    Changed.Rules[FiberRule].Key = TEXT("132");
    RejectRule(TEXT("纯数字键与编号冲突"));
    Changed.Rules[FiberRule].bStackable = false;
    RejectRule(TEXT("材料必须可堆叠"));
    Changed.Rules[FiberRule].ExtraSlots = 1;
    RejectRule(TEXT("普通材料不能扩容"));
    Changed.Rules[PackRule].bStackable = true;
    RejectRule(TEXT("扩容背包不能堆叠"));
    Changed.Rules[PackRule].ExtraSlots = 0;
    TestTrue(TEXT("无扩容的背包也使用同一槽位"), BuildItemCatalog(Changed, Other).IsEmpty() &&
        Other.Items.FindChecked(Trail).Slot == EWearSlot::Pack && !Other.Items.FindChecked(Trail).ExtraSlots);
    for (int32 Invalid : {-1, MaxBonusCells + 1})
    {
        Changed.Rules[PackRule].ExtraSlots = Invalid;
        RejectRule(TEXT("拒绝负数和超过上限的扩容"));
    }
    Changed.Rules.RemoveAt(FiberRule);
    RejectRule(TEXT("新增材料缺少规则"));
    Changed.Rules.Add(Rows.Rules[PackRule]);
    RejectRule(TEXT("拒绝重复规则编号"));
    const auto* FiberRow = Rows.Items.FindByPredicate([Fiber](const auto& Row){ return Row.Id == int32(Fiber); });
    if (!TestNotNull(TEXT("纤维有独立物品行"), FiberRow)) return false;
    TArray<int32> Spare;
    for (int32 Id = 191; Id >= 128; --Id)
        if (!Catalog.Items.Contains(EEntry(Id))) Spare.Add(Id);
    if (!TestTrue(TEXT("留有可测试的扩展编号"), !Spare.IsEmpty())) return false;
    for (int32 Id : Spare)
    {
        Changed.Items.Add_GetRef(*FiberRow).Id = Id;
        auto& Rule = Changed.Rules.Add_GetRef(Rows.Rules[FiberRule]);
        Rule.Id = Id;
        Rule.Key += FString::FromInt(Id);
        const int32 Count = Expected.Num() + Changed.Items.Num() - Rows.Items.Num();
        if (Count == GH::Inventory::ResourceCount)
            TestTrue(TEXT("材料数达到上限仍可加载"), BuildItemCatalog(Changed, Other).IsEmpty() &&
                Other.Materials.Num() == Count);
        if (Count > GH::Inventory::ResourceCount) break;
    }
    RejectRule(TEXT("拒绝超过材料数量上限"));
    for (int32 Invalid : {17, 128, Spare[0]})
    {
        auto& Rule = Changed.Rules.AddDefaulted_GetRef();
        Rule.Id = Invalid;
        Rule.Key = TEXT("Invalid");
        RejectRule(TEXT("拒绝给保留编号、近战武器和不存在的物品配置规则"));
    }
    const auto Reject = [&](const TCHAR* Reason, const FGHItemRow& Bad)
    {
        Rows.Items.Add(Bad);
        const FString Error = BuildItemCatalog(Rows, Catalog);
        Rows.Items.Pop();
        TestTrue(Reason, !Error.IsEmpty() && Version == Catalog.Version &&
            Catalog.Items.Num() == Rows.Items.Num() && CheckVariant());
    };
    const auto* Variant = Rows.Items.FindByPredicate([](const FGHItemRow& Row) { return Row.Id == 128; });
    if (!TestNotNull(TEXT("测试 CSV 包含练习剑"), Variant)) return false;
    FGHItemRow Sword = *Variant;
    Reject(TEXT("拒绝重复编号"), Sword);
    Sword.Id = 5;
    Reject(TEXT("拒绝建造保留编号"), Sword);
    Sword.Id = 17;
    Reject(TEXT("拒绝未分配的工具编号"), Sword);
    Sword.Id = 192;
    Reject(TEXT("拒绝编号越界"), Sword);
    Sword.Id = Spare[0];
    Sword.Slot = TEXT("Helmet");
    Reject(TEXT("拒绝武器装入头盔槽"), Sword);
    Sword.Slot = TEXT("Hand");
    Sword.Attack = TEXT("Missing");
    Reject(TEXT("拒绝未知攻击"), Sword);
    Sword.Attack = TEXT("KnightSword");
    Sword.Visual = TEXT("Missing");
    Reject(TEXT("拒绝未知外观"), Sword);
    Sword.Visual = TEXT("KnightSword");
    Sword.Hand = TEXT("Spear");
    Reject(TEXT("拒绝未实现行为"), Sword);
    auto Armor = Sword;
    Armor.Hand = Armor.Visual = Armor.Attack = TEXT("-");
    Armor.Slot = TEXT("Pack");
    Reject(TEXT("扩容背包必须配置规则"), Armor);
    Armor.Slot = TEXT("Other");
    Reject(TEXT("拒绝未注册穿戴槽"), Armor);
    Armor.Slot = TEXT("Armor");
    Armor.Label = TEXT("练习护甲");
    Changed = Rows;
    for (int32 Id : Spare)
    {
        Armor.Id = Id;
        Changed.Items.Add(Armor);
    }
    TestTrue(TEXT("初始发放不能挤占预留材料格"),
        BuildItemCatalog(Changed, Catalog).Contains(TEXT("bStarter")) && Version == Catalog.Version);
    Armor.Id = Spare[0];
    Armor.bStarter = false;
    Rows.Items.Add(Armor);
    FItemCatalog Extra;
    TestTrue(TEXT("扩展编号可复用其他槽位且不初始发放"), BuildItemCatalog(Rows, Extra).IsEmpty() &&
        Extra.Items.FindChecked(EEntry(Armor.Id)).Slot == EWearSlot::Armor && !Extra.Items.FindChecked(EEntry(Armor.Id)).bStarter);
    Rows.Items.Pop();
    // 交叉引用必须查本批候选行，即使已缓存的运行时表中存在同名攻击或外观。
    Changed = Rows;
    Changed.Weapons.RemoveAll([](const auto& Row) { return Row.Key == TEXT("PracticeSword"); });
    TestTrue(TEXT("缺失变体攻击时保留上版"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("Attack")) &&
        Catalog.Version == Version && CheckVariant());
    Changed = Rows;
    Changed.Visuals[0].Scale = 0.f;
    TestTrue(TEXT("外观比例越界时保留上版"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("WeaponVisuals")) &&
        Catalog.Version == Version && CheckVariant());
    Changed = Rows;
    Changed.Visuals[0].Mesh = TEXT("../InvalidMesh");
    TestTrue(TEXT("拒绝错误模型名"), !BuildItemCatalog(Changed, Catalog).IsEmpty() && Catalog.Version == Version);
    Rows.Items.RemoveAll([](const FGHItemRow& Row) { return Row.Id == 0; });
    TestTrue(TEXT("缺失必要条目不发布半张表"), !BuildItemCatalog(Rows, Catalog).IsEmpty() && Version == Catalog.Version);

    using GH::Inventory::EChange;
    FGHBagLayout Bag;
    Bag.Initialize({});
    if (!bVariants)
    {
        for (const auto& Pair : ItemCatalog().Items)
            TestTrue(TEXT("普通开局仅发放配置的随身物品"), Bag.Has(Pair.Key) == Pair.Value.bStarter);
        TestTrue(TEXT("首航可采木、讨伐，默认不开测试武器变体"), Bag.Has(EEntry::Tunnel) &&
            Bag.Has(EEntry::Sword) && Bag.Has(EEntry::Bow) && Bag.FreeSlot() != INDEX_NONE &&
            !Bag.Has(EEntry(140)) && !Bag.Has(EEntry(142)) && !Bag.Has(EEntry(143)) && !Bag.Has(EEntry(144)));
        return true;
    }
    TestTrue(TEXT("测试场景使用完整独立样例"), ItemCatalogVersion() == Version &&
        GH::Inventory::MaterialCount() == Expected.Num() && MaterialIndex(Fiber) == FiberIndex &&
        GH::Inventory::MaterialIndex(TEXT("Fiber")) == FiberIndex && MaterialEntries()[FiberIndex] == Fiber &&
        Bag.Has(ScoutEntry) && Bag.Has(RifleEntry) &&
        FindItem(TEXT("TrailPack")) == FindItem(Trail) && !Bag.Has(Trail) && !Bag.Has(Fiber));
    const EEntry Blade = EEntry(128);
    const int32 Index = Bag.Slots.IndexOfByPredicate([Blade](const auto& Cell){return Cell.Item() == Blade;});
    if (!TestTrue(TEXT("按配置发放到普通背包"), Bag.IsBagSlot(Index) && HandItem(Blade) == EGHHeldItem::Sword))
        return false;
    constexpr int32 HeadSlot = WearSlot(EWearSlot::Helmet);
    constexpr int32 BodySlot = WearSlot(EWearSlot::Armor);
    const int32 Before = Bag.Version;
    TestTrue(TEXT("非法槽位拒绝且装备、库存与版本不变"), Bag.Move(Index, HeadSlot, 1, Before) == EChange::Invalid &&
        Bag.Version == Before && Bag.Slots[Index].Item() == Blade && Bag.Slots[Index].Count == 1 &&
        Bag.Slots[HeadSlot].Item() == EEntry::Helmet && Bag.Worn() == 255);
    {
        const int32 Origin = Bag.Slots.IndexOfByPredicate([Helmet](const auto& Cell){return Cell.Item() == Helmet;});
        if (!TestTrue(TEXT("新头盔在普通格独立发放"), Bag.IsBagSlot(Origin))) return false;
        const uint64 Old = Bag.Slots[HeadSlot].InstanceId, NewId = Bag.Slots[Origin].InstanceId;
        TestTrue(TEXT("装到护甲槽被拒且两个实例和版本保持原值"), NewId && Old && Old != NewId &&
            Bag.Move(Origin, BodySlot, 1, Before) == EChange::Invalid && Bag.Version == Before &&
            Bag.Slots[Origin].InstanceId == NewId && Bag.Slots[BodySlot].Item() == EEntry::Armor);
        TestTrue(TEXT("同槽替换保留实例，换回后不新增装备"), Bag.Move(Origin, HeadSlot, 1, Before) == EChange::Success &&
            Bag.Slots[HeadSlot].InstanceId == NewId && Bag.Slots[Origin].InstanceId == Old &&
            Bag.Move(Origin, HeadSlot, 1, Bag.Version) == EChange::Success && Bag.Slots[HeadSlot].InstanceId == Old &&
            Bag.Slots[Origin].InstanceId == NewId && Bag.Worn() == 255);
    }
    return true;
}
#endif
