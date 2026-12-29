#include "Production/GHProductionPlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHDataTables.h"
#include "Data/GHOfferCatalog.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Misc/AutomationTest.h"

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
    if (!GH::Data::UseItemFixture())
    {
        for (const auto& Line : Catalog.Recipes.Entries)
            if (Line.Kind == EGHOfferKind::Craft && !TestNotNull(TEXT("正式配方产物可穿戴"), Line.EquipmentProduct()))
                return false;
        return true;
    }
    const auto* Variant = FindItem(TEXT("TrailPack"));
    if (!TestNotNull(TEXT("读取测试背包定义"), Variant)) return false;
    const auto* Larger = Catalog.Recipes.Entries.FindByPredicate([Variant](const auto& Line)
        { return Line.EquipmentProduct() == Variant; });
    const auto* Smaller = Catalog.Recipes.Entries.FindByPredicate([Variant](const auto& Line)
    {
        const auto* Product = Line.EquipmentProduct();
        return Product && !Product->bStarter && Product->Slot == EWearSlot::Pack &&
            Product->ExtraSlots != Variant->ExtraSlots;
    });
    if (!TestTrue(TEXT("测试配方提供两种不同容量的背包"), Larger && Smaller)) return false;
    if (Variant->ExtraSlots < Smaller->EquipmentProduct()->ExtraSlots) Swap(Larger, Smaller);
    const auto* Big = Larger->EquipmentProduct();
    const auto* Little = Smaller->EquipmentProduct();
    const EEntry Large = Big->Entry, Small = Little->Entry;
    const int32 Back = WearSlot(Large);
    if (!TestTrue(TEXT("两件装备共用背槽"), Back == BackSlot && Back == WearSlot(Small))) return false;

    FGHInventorySnapshot Bag;
    Bag.Revision = 1;
    Bag.Chest.Init(0, MaterialCount());
    // 按实际配方备料。大背包每种投入多备一份，确保满格时不会因消耗整堆腾位。
    FAmounts Expected{};
    Expected[Soil] = Total;
    for (const auto* Line : {Larger, Smaller})
        for (const auto& Input : Line->Inputs)
            Expected[Input.Item] += Input.Quantity.Get(nullptr) + int32(Line == Larger);
    const auto Shortage = Larger->Inputs[0].Item;
    FAmounts Initial = Expected;
    Initial[Shortage] = 0;
    const auto CheckCost = [&](const FGHOffer& Line)
    {
        for (const auto& Input : Line.Inputs) Expected[Input.Item] -= Input.Quantity.Get(nullptr);
        return Bag.Layout.Materials() == Expected;
    };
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
    TestTrue(TEXT("缺一种材料时不扣其他原料或消耗实例号"), Recipe(Larger, Bag, nullptr) == R::Missing && Unchanged());
    auto Invalid = *Larger;
    Invalid.ProductId += MAX_uint8 + 1;
    TestTrue(TEXT("越界的产物编号不会被截断为装备"), Recipe(&Invalid, Bag, nullptr) == R::Invalid && Unchanged());
    Invalid.ProductId = int32(EEntry::Metal);
    TestTrue(TEXT("即时装备制作不能发放材料"), Recipe(&Invalid, Bag, nullptr) == R::Invalid && Unchanged());
    FAmounts Extra{};
    Extra[Shortage] = Expected[Shortage];
    if (!TestTrue(TEXT("补齐缺少的材料"), Bag.PlanMaterials(Extra) == EChange::Success)) return false;
    {
        // 同一批材料也可以制作其他部位的装备，使用独立候选验证初始头盔的替换。
        const auto* Helmet = FindItem(TEXT("PracticeHelmet"));
        if (!TestTrue(TEXT("练习头盔已在初始背包"), Helmet && Layout.IsBagSlot(Find(Helmet->Entry)))) return false;
        auto Headgear = *Larger;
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
    if (!TestTrue(TEXT("拆分泥土占满普通格"), Split())) return false;
    Before = Bag;
    TestTrue(TEXT("满包无法放入成品，所有原料和版本不变"), Recipe(Larger, Bag, nullptr) == R::NoRoom && Unchanged());

    if (!TestTrue(TEXT("整理腾出制作空间"), Layout.Sort(Layout.Version) == EChange::Success)) return false;
    Before = Bag;
    const uint64 LargeId = Layout.NextInstance;
    if (!TestTrue(TEXT("一次结算原料和配方指定的独立实例"), Recipe(Larger, Bag, nullptr) == R::Success &&
        CheckCost(*Larger) && Layout.Has(Large) && !Layout.Has(Small) &&
        Layout.EquipmentSource(Large) == Find(Large) && Layout.Slots[Find(Large)].InstanceId == LargeId && Layout.NextInstance == LargeId + 1 &&
        Bag.Revision == Before.Revision + 1 && Layout.Version == Before.Layout.Version + 1)) return false;
    Before = Bag;
    TestTrue(TEXT("已有该物品时拒绝重复制作"),
        Recipe(Larger, Bag, nullptr) == R::Already && Unchanged());
    if (!TestTrue(TEXT("穿戴大背包按定义扩容"), Bag.PlanEquipment(Find(Large), true) == EChange::Success &&
        Layout.EquipmentSource(Large) == Back && Layout.Slots[Back].InstanceId == LargeId &&
        Layout.BonusSlots() == Big->ExtraSlots && Layout.Capacity() == Cells + Big->ExtraSlots))
        return false;
    const uint64 SmallId = Layout.NextInstance;
    if (!TestTrue(TEXT("同槽不同物品仍可制作"), Recipe(Smaller, Bag, nullptr) == R::Success && Layout.Has(Small) &&
        Layout.Slots[Find(Small)].InstanceId == SmallId && CheckCost(*Smaller))) return false;
    if (!TestTrue(TEXT("拆分材料填满扩展格"), Split())) return false;
    Before = Bag;
    TestTrue(TEXT("穿戴中仍不可重复制作"), Recipe(Larger, Bag, nullptr) == R::Already && Unchanged());
    TestTrue(TEXT("缩容空间不足时换装和卸下均完整回滚"),
        Bag.PlanEquipment(Find(Small), true) == EChange::NoSlot && Unchanged() &&
        Bag.PlanEquipment(Back, false) == EChange::NoSlot && Unchanged());

    // 保留一份材料在即将失效的格位，验证换装时真实迁移。
    const int32 LastSlot = BagSlot(Layout.Capacity() - 1);
    if (!TestTrue(TEXT("腾出搬移空间"), Layout.Sort(Layout.Version) == EChange::Success &&
        Bag.MoveSlot(Find(EEntry::Soil), LastSlot, 1, Layout.Version) == EChange::Success)) return false;
    const auto Contents = Layout.Materials();
    if (!TestTrue(TEXT("换为小背包后迁移材料并保留两件实例"),
        Bag.PlanEquipment(Find(Small), true) == EChange::Success &&
        Layout.BonusSlots() == Little->ExtraSlots && Layout.Capacity() == Cells + Little->ExtraSlots && Layout.Slots[Back].InstanceId == SmallId &&
        !Layout.Slots[LastSlot].Count && Layout.Has(Large) && Layout.Slots[Find(Large)].InstanceId == LargeId &&
        Contents && Layout.Materials() == Contents)) return false;
    TestTrue(TEXT("卸下装备恢复基础容量，所有物品仍在背包"),
        Bag.PlanEquipment(Back, false) == EChange::Success && !Layout.BonusSlots() && Layout.Capacity() == Cells &&
        !(Layout.Worn() & (1 << (Back - Cells))) && Layout.IsBagSlot(Find(Large)) && Layout.IsBagSlot(Find(Small)) &&
        Layout.Slots[Find(Small)].InstanceId == SmallId && Layout.Slots[Find(Large)].InstanceId == LargeId &&
        Layout.Materials() == Contents);
    return true;
}
#endif
