#include "Inventory/GHItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHItemRows.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHItemCatalogTest, "GalaxyHaven.Inventory.ItemCatalog",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHItemCatalogTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    FItemRows Rows;
    if (!TestTrue(TEXT("从原生数据表读取物品、近战、远程和外观"), LoadItemRows(Rows).IsEmpty())) return false;
    FItemCatalog Catalog;
    if (!TestTrue(TEXT("默认物品目录有效"), BuildItemCatalog(Rows, Catalog).IsEmpty() && Catalog.Version))
        return false;
    const int32 Original = Catalog.Version;
    const int32 WeaponVersion = Catalog.Weapons.Version;
    Rows.Items.Swap(0, Rows.Items.Num()-1);
    Rows.Weapons.Swap(0, Rows.Weapons.Num()-1);
    Rows.Ranged.Swap(0, Rows.Ranged.Num()-1);
    Rows.Visuals.Swap(0, Rows.Visuals.Num()-1);
    TestTrue(TEXT("四张表重排行不改变版本"), BuildItemCatalog(Rows, Catalog).IsEmpty() && Original == Catalog.Version);
    for (const auto& Pair : Catalog.Items)
        if (Pair.Value.Hand == EGHHeldItem::Sword)
            TestTrue(TEXT("正式剑默认不吸血"), Catalog.Weapons.Rows.FindChecked(Pair.Value.Attack).DrainBp == 0);
    const int32 Rifle = Rows.Ranged.IndexOfByPredicate([](const auto& Row){return Row.ItemId == int32(EEntry::Rifle);});
    if (!TestTrue(TEXT("步枪有独立的远程定义"), Rifle != INDEX_NONE)) return false;
    auto Changed = Rows;
    Changed.Ranged[Rifle].Comment = TEXT("不参与战斗");
    TestTrue(TEXT("远程注释不改版本"), BuildItemCatalog(Changed, Catalog).IsEmpty() && Original == Catalog.Version);
    Changed.Ranged[Rifle].RangeCm = TEXT("Bow.Range");
    TestTrue(TEXT("拒绝步枪借用长弓射程并保留旧目录"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("RangeCm")) &&
        Original == Catalog.Version && Catalog.Ranged.FindChecked(EEntry::Rifle).RangeCm == EGHParam::RifleRangeCm);
    Changed = Rows;
    Changed.Ranged[Rifle].Bonus = TEXT("Bow.Bonus");
    TestTrue(TEXT("枪械不能使用蓄力加成"), BuildItemCatalog(Changed, Catalog).Contains(TEXT("Bonus")));
    Changed = Rows;
    Changed.Ranged[Rifle].ItemId = int32(EEntry::Bow);
    TestTrue(TEXT("同一物品不能绑定多组远程参数"), !BuildItemCatalog(Changed, Catalog).IsEmpty());
    Changed.Ranged.RemoveAt(Rifle);
    TestTrue(TEXT("缺失步枪时不能发布半张表"), !BuildItemCatalog(Changed, Catalog).IsEmpty() &&
        Catalog.Ranged.Num() == 4 && Original == Catalog.Version);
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
    if (!TestTrue(TEXT("重新载入默认表和独立变体"), LoadItemRows(Rows, TEXT("ItemVariant/Items")).IsEmpty()))
        return false;
    const auto* Metal = FindItem(EEntry::Metal);
    TestTrue(TEXT("材料显示采用目录名，越界不读数组"), Metal && Metal->Label == GH::Inventory::MaterialName(GH::Inventory::Metal) &&
        !*GH::Inventory::MaterialName(-1) && !*GH::Inventory::MaterialName(GH::Inventory::ResourceCount));
    TestTrue(TEXT("基础工具和武器保持原编号"), HandItem(EEntry::Sword) == EGHHeldItem::Sword &&
        HandItem(EEntry::Fill) == EGHHeldItem::Shovel && HandItem(EEntry::Tunnel) == EGHHeldItem::Drill &&
        HandItem(EEntry::Gun) == EGHHeldItem::BlockGun && HandItem(EEntry::Bow) == EGHHeldItem::Bow && !FindItem(EEntry(17)));
    TestTrue(TEXT("勘探背包只允许装到背槽"), WearSlot(EEntry::SurveyPack) == Cells+5 &&
        WearSlot(EEntry::SurveyPack) == WearSlot(EEntry::Pack) && WearSlot(EEntry::Sword) == INDEX_NONE);
    TestTrue(TEXT("未注册的编号不允许手持或穿戴"), !IsHandItem(EEntry(255)) &&
        HandItem(EEntry(255)) == EGHHeldItem::Empty && WearSlot(EEntry(255)) == INDEX_NONE);

    if (!TestTrue(TEXT("新增同类武器改变版本"), BuildItemCatalog(Rows, Catalog).IsEmpty() &&
        Catalog.Version && Original != Catalog.Version)) return false;
    const auto CheckVariant = [&Catalog]()
    {
        const auto* Item = Catalog.Items.Find(EEntry(128));
        return Item && Item->Hand == EGHHeldItem::Sword && Item->Slot == INDEX_NONE && Item->bStarter &&
            Item->Attack == FName(TEXT("PracticeSword")) && Item->Visual == FName(TEXT("PracticeSword")) &&
            Catalog.Weapons.Rows.FindChecked(Item->Attack).DrainBp == 2000;
    };
    TestTrue(TEXT("同类挥砍行为可绑定独立攻击和外观"), CheckVariant());
    const auto* Helmet = Catalog.Items.Find(EEntry(129));
    TestTrue(TEXT("穿戴变体复用头盔槽"), Helmet && Helmet->Slot == Cells);
    const int32 Version = Catalog.Version;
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
    Sword.Id = 130;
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
    Reject(TEXT("不允许变体占用扩容专属背槽"), Armor);
    Armor.Slot = TEXT("Other");
    Reject(TEXT("拒绝未注册穿戴槽"), Armor);
    Armor.Slot = TEXT("Armor");
    Armor.Label = TEXT("练习护甲");
    Changed = Rows;
    for (int32 Id = 150; Id <= 191; ++Id)
    {
        Armor.Id = Id;
        Changed.Items.Add(Armor);
    }
    TestTrue(TEXT("初始发放不能挤占预留材料格"),
        BuildItemCatalog(Changed, Catalog).Contains(TEXT("bStarter")) && Version == Catalog.Version);
    Armor.Id = 191;
    Armor.bStarter = false;
    Rows.Items.Add(Armor);
    FItemCatalog Extra;
    TestTrue(TEXT("末尾编号可复用其他槽位且不初始发放"), BuildItemCatalog(Rows, Extra).IsEmpty() &&
        Extra.Items.Contains(EEntry(191)) && Extra.Items[EEntry(191)].Slot == Cells+1 && !Extra.Items[EEntry(191)].bStarter);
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
    TArray<int32> Totals;
    Totals.Init(0,GH::Inventory::ResourceCount);
    Bag.Initialize(Totals);
    const bool bVariants = FParse::Param(FCommandLine::Get(),TEXT("GHItemVariantTest"));
    const EEntry Blade = bVariants ? EEntry(128) : EEntry::Sword;
    const int32 Index = Bag.Slots.IndexOfByPredicate([Blade](const auto& Cell){return Cell.Item() == Blade;});
    if (!TestTrue(TEXT("按配置发放到普通背包"), Bag.IsBagSlot(Index) && HandItem(Blade) == EGHHeldItem::Sword))
        return false;
    const int32 Before = Bag.Version;
    TestTrue(TEXT("非法槽位拒绝且装备、库存与版本不变"), Bag.Move(Index, Cells, 1, Before) == EChange::Invalid &&
        Bag.Version == Before && Bag.Slots[Index].Item() == Blade && Bag.Slots[Index].Count == 1 &&
        Bag.Slots[Cells].Item() == EEntry::Helmet && Bag.Worn() == 255);
    if (bVariants)
    {
        const int32 Origin = Bag.Slots.IndexOfByPredicate([](const auto& Cell){return Cell.Item() == EEntry(129);});
        if (!TestTrue(TEXT("新头盔在普通格独立发放"), Bag.IsBagSlot(Origin))) return false;
        const uint64 Old = Bag.Slots[Cells].InstanceId, NewId = Bag.Slots[Origin].InstanceId;
        TestTrue(TEXT("装到护甲槽被拒且两个实例和版本保持原值"), NewId && Old && Old != NewId &&
            Bag.Move(Origin, Cells+1, 1, Before) == EChange::Invalid && Bag.Version == Before &&
            Bag.Slots[Origin].InstanceId == NewId && Bag.Slots[Cells+1].Item() == EEntry::Armor);
        TestTrue(TEXT("同槽替换保留实例，换回后不新增装备"), Bag.Move(Origin, Cells, 1, Before) == EChange::Success &&
            Bag.Slots[Cells].InstanceId == NewId && Bag.Slots[Origin].InstanceId == Old &&
            Bag.Move(Origin, Cells, 1, Bag.Version) == EChange::Success && Bag.Slots[Cells].InstanceId == Old &&
            Bag.Slots[Origin].InstanceId == NewId && Bag.Worn() == 255);
    }
    return true;
}
#endif
