#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHHandSlots.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHItemCatalogTest, "GalaxyHaven.Inventory.ItemCatalog",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHItemCatalogTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    TArray<FString> Rows = GetDefault<UGHItemSettings>()->Entries;
    FItemCatalog Catalog;
    if (!TestTrue(TEXT("默认物品目录有效"), BuildItemCatalog(Rows, Catalog).IsEmpty() && Catalog.Version))
        return false;
    const int32 Original = Catalog.Version;
    Rows.Swap(0, Rows.Num()-1);
    TestTrue(TEXT("调整行顺序不改变版本"), BuildItemCatalog(Rows, Catalog).IsEmpty() && Original == Catalog.Version);
    const auto* Metal = FindItem(EEntry::Metal);
    TestTrue(TEXT("材料显示采用目录名，越界不读数组"), Metal && Metal->Label == GH::Inventory::MaterialName(GH::Inventory::Metal) &&
        !*GH::Inventory::MaterialName(-1) && !*GH::Inventory::MaterialName(GH::Inventory::ResourceCount));
    TestTrue(TEXT("基础工具和武器保持原编号"), HandEntry(EGHHeldItem::Sword) == EEntry::Sword &&
        HandItem(EEntry::Dig) == EGHHeldItem::Pickaxe && HandItem(EEntry::Bow) == EGHHeldItem::Bow);
    TestTrue(TEXT("勘探背包只允许装到背槽"), WearSlot(EEntry::SurveyPack) == Cells+5 &&
        WearSlot(EEntry::SurveyPack) == WearSlot(EEntry::Pack) && WearSlot(EEntry::Sword) == INDEX_NONE);
    TestTrue(TEXT("未注册的编号不允许手持或穿戴"), !IsHandItem(EEntry(255)) &&
        HandItem(EEntry(255)) == EGHHeldItem::Empty && WearSlot(EEntry(255)) == INDEX_NONE);

    const FString Variant = TEXT("128|练习长剑|Hand|Sword|PracticeSword|PracticeSword|On");
    Rows.Add(Variant);
    Rows.Add(TEXT("129|练习头盔|Helmet|-|-|-|On"));
    if (!TestTrue(TEXT("新增同类武器改变版本"), BuildItemCatalog(Rows, Catalog).IsEmpty() &&
        Catalog.Version && Original != Catalog.Version)) return false;
    const auto CheckVariant = [&Catalog]()
    {
        const auto* Item = Catalog.Items.Find(EEntry(128));
        return Item && Item->Hand == EGHHeldItem::Sword && Item->Slot == INDEX_NONE && Item->bStarter &&
            Item->Attack == FName(TEXT("PracticeSword")) && Item->Visual == FName(TEXT("PracticeSword"));
    };
    TestTrue(TEXT("同类挥砍行为可绑定独立攻击和外观"), CheckVariant());
    const auto* Helmet = Catalog.Items.Find(EEntry(129));
    TestTrue(TEXT("穿戴变体复用头盔槽"), Helmet && Helmet->Slot == Cells);
    const int32 Version = Catalog.Version;
    const auto Reject = [&](const TCHAR* Reason, const FString& Bad)
    {
        Rows.Add(Bad);
        const FString Error = BuildItemCatalog(Rows, Catalog);
        Rows.Pop();
        TestTrue(Reason, !Error.IsEmpty() && Version == Catalog.Version && Catalog.Items.Num() == Rows.Num() && CheckVariant());
    };
    Reject(TEXT("拒绝重复编号"), Variant);
    Reject(TEXT("拒绝建造保留编号"), TEXT("5|短剑|Hand|Sword|KnightSword|KnightSword|On"));
    Reject(TEXT("拒绝编号越界"), TEXT("192|短剑|Hand|Sword|KnightSword|KnightSword|On"));
    Reject(TEXT("拒绝武器装入头盔槽"), TEXT("130|短剑|Helmet|Sword|KnightSword|KnightSword|On"));
    Reject(TEXT("拒绝未知攻击"), TEXT("130|短剑|Hand|Sword|Missing|KnightSword|On"));
    Reject(TEXT("拒绝未知外观"), TEXT("130|短剑|Hand|Sword|KnightSword|Missing|On"));
    Reject(TEXT("拒绝未实现行为"), TEXT("130|短剑|Hand|Spear|KnightSword|KnightSword|On"));
    Reject(TEXT("不允许变体占用扩容专属背槽"), TEXT("130|试验背包|Pack|-|-|-|On"));
    Reject(TEXT("拒绝未注册穿戴槽"), TEXT("130|练习装备|Other|-|-|-|On"));
    Rows.Add(TEXT("130|练习护甲|Armor|-|-|-|On"));
    Rows.Add(TEXT("131|练习靴|Boots|-|-|-|On"));
    TestTrue(TEXT("初始发放不能挤占预留材料格"), !BuildItemCatalog(Rows, Catalog).IsEmpty() && Version == Catalog.Version);
    Rows.RemoveAt(Rows.Num()-2, 2);
    Rows.Add(TEXT("191|练习护甲|Armor|-|-|-|Off"));
    FItemCatalog Extra;
    TestTrue(TEXT("末尾编号可复用其他槽位且不初始发放"), BuildItemCatalog(Rows, Extra).IsEmpty() &&
        Extra.Items.Contains(EEntry(191)) && Extra.Items[EEntry(191)].Slot == Cells+1 && !Extra.Items[EEntry(191)].bStarter);
    Rows.Pop();
    Rows.RemoveAt(0);
    TestTrue(TEXT("缺失必要条目不发布半张表"), !BuildItemCatalog(Rows, Catalog).IsEmpty() && Version == Catalog.Version);

    FGHBagLayout Bag;
    Bag.Initialize({});
    const bool bVariants = FParse::Param(FCommandLine::Get(),TEXT("GHItemVariantTest"));
    const EEntry Blade = bVariants ? EEntry(128) : EEntry::Sword;
    const int32 Index = Bag.Slots.IndexOfByPredicate([Blade](const auto& Cell){return Cell.Item() == Blade;});
    if (!TestTrue(TEXT("按配置发放到普通背包"), Bag.IsBagSlot(Index) && HandItem(Blade) == EGHHeldItem::Sword))
        return false;
    const int32 Before = Bag.Version;
    TestTrue(TEXT("非法槽位拒绝且装备、库存与版本不变"), !Bag.Move(Index, Cells, 1, Before) &&
        Bag.Version == Before && Bag.Slots[Index].Item() == Blade && Bag.Slots[Index].Count == 1 &&
        Bag.Slots[Cells].Item() == EEntry::Helmet && Bag.Worn() == 255);
    if (bVariants)
    {
        const int32 Origin = Bag.Slots.IndexOfByPredicate([](const auto& Cell){return Cell.Item() == EEntry(129);});
        if (!TestTrue(TEXT("新头盔在普通格独立发放"), Bag.IsBagSlot(Origin))) return false;
        const uint64 Old = Bag.Slots[Cells].InstanceId, NewId = Bag.Slots[Origin].InstanceId;
        TestTrue(TEXT("装到护甲槽被拒且两个实例和版本保持原值"), NewId && Old && Old != NewId &&
            !Bag.Move(Origin, Cells+1, 1, Before) && Bag.Version == Before &&
            Bag.Slots[Origin].InstanceId == NewId && Bag.Slots[Cells+1].Item() == EEntry::Armor);
        TestTrue(TEXT("同槽替换保留实例，换回后不新增装备"), Bag.Move(Origin, Cells, 1, Before) &&
            Bag.Slots[Cells].InstanceId == NewId && Bag.Slots[Origin].InstanceId == Old &&
            Bag.Move(Origin, Cells, 1, Bag.Version) && Bag.Slots[Cells].InstanceId == Old &&
            Bag.Slots[Origin].InstanceId == NewId && Bag.Worn() == 255);
    }
    return true;
}
#endif
