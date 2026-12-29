#include "Production/GHProductionPlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHEquipmentCraftTest, "GalaxyHaven.Inventory.EquipmentCraft",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHEquipmentCraftTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    using namespace GH::Pack;
    using GH::Production::Recipe;
    using R = EGHResult;
    FGHOffers Catalog;
    if (const FString Error = GH::Offers::LoadCatalog(Catalog); !Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    const auto* Trail = Catalog.Recipes.Find(2073);
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        return TestTrue(TEXT("正式目录不发布远行背包配方"), !Trail);
    const auto* Basic = Catalog.Recipes.Find(2002);
    const auto Fiber = GH::Inventory::MaterialIndex(TEXT("Fiber"));
    if (!TestTrue(TEXT("测试配方与原配方同时生效"), Trail && Trail->ProductId == 130 &&
        Basic && Basic->ProductId != Trail->ProductId && Fiber < MaterialCount())) return false;
    const EEntry Large = EEntry(Trail->ProductId), Small = EEntry(Basic->ProductId);
    const int32 Back = WearSlot(Large);
    if (!TestTrue(TEXT("两件装备共用背槽"), IsWearSlot(Back) && Back == WearSlot(Small))) return false;

    FGHInventorySnapshot Bag;
    Bag.Revision = 1;
    Bag.Chest.Init(0, MaterialCount());
    FAmounts Initial{};
    Initial[Soil] = 100;
    Initial[Metal] = 2;
    Initial[Plank] = Initial[Fiber] = 1;
    auto& Layout = Bag.Layout;
    Layout.Initialize(Initial);
    const auto Find = [&Layout](EEntry Item)
    {
        return Layout.Slots.IndexOfByPredicate([Item](const auto& Slot){ return Slot.Item() == Item; });
    };
    const auto Split = [&]()
    {
        const int32 Source = Layout.Slots.IndexOfByPredicate([](const auto& Slot)
            { return Slot.Item() == EEntry::Soil && Slot.Count > 1; });
        if (Source == INDEX_NONE) return false;
        while (Layout.FreeSlot() != INDEX_NONE)
            if (Layout.Slots[Source].Count < 2 ||
                Bag.MoveSlot(Source, Layout.FreeSlot(), 1, Layout.Version) != EChange::Success) return false;
        return true;
    };
    auto Before = Bag;
    const auto Unchanged = [&]
    {
        return FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Bag, &Before, 0);
    };
    TestTrue(TEXT("纤维不足不扣金属或消耗实例号"), Recipe(Trail, Bag, nullptr) == R::Missing && Unchanged());
    auto Invalid = *Trail;
    Invalid.ProductId += 256;
    TestTrue(TEXT("越界的产物编号不会被截断为装备"), Recipe(&Invalid, Bag, nullptr) == R::Invalid && Unchanged());
    Invalid.ProductId = int32(EEntry::Metal);
    TestTrue(TEXT("即时装备制作不能发放材料"), Recipe(&Invalid, Bag, nullptr) == R::Invalid && Unchanged());
    FAmounts Extra{};
    Extra[Fiber] = 2;
    if (!TestTrue(TEXT("备足纤维"), Bag.PlanMaterials(Extra) == EChange::Success)) return false;
    {
        // 同一批材料也可以制作其他部位的装备，使用独立候选验证初始头盔的替换。
        const auto* Helmet = FindItem(TEXT("PracticeHelmet"));
        if (!TestTrue(TEXT("练习头盔已在初始背包"), Helmet && Layout.IsBagSlot(Find(Helmet->Entry)))) return false;
        auto Headgear = *Trail;
        Headgear.ProductId = int32(Helmet->Entry);
        auto Candidate = Bag;
        TestTrue(TEXT("初始拥有的装备也阻止重复制作"), Recipe(&Headgear, Candidate, nullptr) == R::Already);
        Candidate.Layout.Slots[Find(Helmet->Entry)] = FGHBagSlot();
        const uint64 Instance = Candidate.Layout.NextInstance;
        if (!TestTrue(TEXT("不扩容的装备也能制作"), Recipe(&Headgear, Candidate, nullptr) == R::Success)) return false;
        const int32 From = Candidate.Layout.Slots.IndexOfByPredicate([Instance](const auto& Slot)
            { return Slot.InstanceId == Instance; });
        TestTrue(TEXT("新实例换入头部槽位且容量不变"), Candidate.PlanEquipment(From, true) == EChange::Success &&
            Candidate.Layout.Slots[WearSlot(EEntry::Helmet)].InstanceId == Instance && Candidate.Layout.Capacity() == Cells);
    }
    if (!TestTrue(TEXT("两种材料扣除后都还有余量，拆分泥土占满普通格"), Split())) return false;
    Before = Bag;
    TestTrue(TEXT("满包无法放入成品，所有原料和版本不变"), Recipe(Trail, Bag, nullptr) == R::NoRoom && Unchanged());

    if (!TestTrue(TEXT("整理腾出制作空间"), Layout.Sort(Layout.Version))) return false;
    Before = Bag;
    const uint64 LargeId = Layout.NextInstance;
    if (!TestTrue(TEXT("一次结算原料和配方指定的独立实例"), Recipe(Trail, Bag, nullptr) == R::Success &&
        Bag.Quantity(Fiber) == 1 && Bag.Quantity(Metal) == 1 && Layout.Has(Large) && !Layout.Has(Small) &&
        Layout.Slots[Find(Large)].InstanceId == LargeId && Layout.NextInstance == LargeId + 1 &&
        Bag.Revision == Before.Revision + 1 && Layout.Version == Before.Layout.Version + 1)) return false;
    Before = Bag;
    TestTrue(TEXT("已有该物品时即使材料不足也优先拒绝重复制作"),
        Recipe(Trail, Bag, nullptr) == R::Already && Unchanged());
    if (!TestTrue(TEXT("穿戴远行背包增加四格"), Bag.PlanEquipment(Find(Large), true) == EChange::Success &&
        Layout.Slots[Back].InstanceId == LargeId && Layout.BonusSlots() == 4 && Layout.Capacity() == Cells + 4))
        return false;
    const uint64 SmallId = Layout.NextInstance;
    if (!TestTrue(TEXT("同槽不同物品仍可制作"), Recipe(Basic, Bag, nullptr) == R::Success && Layout.Has(Small) &&
        Layout.Slots[Find(Small)].InstanceId == SmallId && !Bag.Quantity(Plank) && !Bag.Quantity(Metal))) return false;
    if (!TestTrue(TEXT("拆分材料填满扩展格"), Split())) return false;
    Before = Bag;
    TestTrue(TEXT("穿戴中仍不可重复制作"), Recipe(Trail, Bag, nullptr) == R::Already && Unchanged());
    TestTrue(TEXT("缩容空间不足时换装和卸下均完整回滚"),
        Bag.PlanEquipment(Find(Small), true) == EChange::NoSlot && Unchanged() &&
        Bag.PlanEquipment(Back, false) == EChange::NoSlot && Unchanged());

    // 保留一份材料在即将失效的格位，验证换装时真实迁移。
    if (!TestTrue(TEXT("腾出搬移空间"), Layout.Sort(Layout.Version) &&
        Bag.MoveSlot(Find(EEntry::Soil), BagSlot(Cells + 3), 1, Layout.Version) == EChange::Success)) return false;
    const auto Contents = Layout.Materials();
    if (!TestTrue(TEXT("换为两格背包后迁移材料并保留两件实例"),
        Bag.PlanEquipment(Find(Small), true) == EChange::Success &&
        Layout.BonusSlots() == 2 && Layout.Capacity() == Cells + 2 && Layout.Slots[Back].InstanceId == SmallId &&
        !Layout.Slots[BagSlot(Cells + 3)].Count && Layout.Has(Large) && Layout.Slots[Find(Large)].InstanceId == LargeId &&
        Contents && Layout.Materials() == Contents)) return false;
    TestTrue(TEXT("卸下装备恢复基础容量，所有物品仍在背包"),
        Bag.PlanEquipment(Back, false) == EChange::Success && !Layout.BonusSlots() && Layout.Capacity() == Cells &&
        !(Layout.Worn() & (1 << (Back - Cells))) && Layout.IsBagSlot(Find(Large)) && Layout.IsBagSlot(Find(Small)) &&
        Layout.Slots[Find(Small)].InstanceId == SmallId && Layout.Slots[Find(Large)].InstanceId == LargeId &&
        Layout.Materials() == Contents);
    return true;
}
#endif
