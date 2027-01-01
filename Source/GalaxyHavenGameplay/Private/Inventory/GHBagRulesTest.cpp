#include "Inventory/GHInventoryComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/GHItemRows.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHEquipmentSlotsTest, "GalaxyHaven.Inventory.EquipmentSlots",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHEquipmentSlotsTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    using namespace GH::Inventory;
    const FItemDefinition* Expansion = nullptr;
    for (const auto& Pair : ItemCatalog().Items)
        if (Pair.Value.ExtraSlots > 0)
        {
            Expansion = &Pair.Value;
            break;
        }
    if (!TestNotNull(TEXT("目录中存在扩容装备"), Expansion)) return false;
    const EEntry Product = Expansion->Entry;
    FGHInventorySnapshot Stock;
    Stock.Revision = 1;
    Stock.Chest.Init(0, GH::Inventory::MaterialCount());
    FAmounts Initial{};
    Initial[Soil] = Total;
    Initial[Metal] = 1;
    auto& Bag = Stock.Layout;
    Bag.Initialize(Initial);
    {
        auto Restored = Bag;
        const FGHBagSlot Cargo(EEntry::Plank, 3, Restored.NextInstance++);
        const int32 Last = BagSlot(Cells + MaxBonusCells - 1);
        Restored.Slots[Last] = Cargo;
        const int32 Free = Restored.FreeSlot();
        if (!TestTrue(TEXT("缩容后原堆栈无损移入可见空位"), Free != INDEX_NONE && !Restored.ValidSlots() &&
            Restored.RestoreCapacity() && Restored.ValidSlots() && Restored.Slots[Free] == Cargo &&
            !Restored.Slots[Last].Count && Restored.Version == Bag.Version + 1)) return false;
        Restored.Slots[WearSlot(EWearSlot::Helmet)] = Cargo;
        TestFalse(TEXT("拒绝穿戴位与物品类型不符"), Restored.ValidSlots());
        Restored = Bag;
        for (int32 I = 0; I < Restored.Capacity(); ++I)
            if (!Restored.Slots[BagSlot(I)].Count)
                Restored.Slots[BagSlot(I)] = FGHBagSlot(EEntry::Wood, 1, Restored.NextInstance++);
        Restored.Slots[Last] = Cargo;
        const auto Full = Restored.Slots;
        TestTrue(TEXT("满包无法缩容时不改写原格"), !Restored.RestoreCapacity() && Restored.Slots == Full);
    }
    // 只记录数组长度和实际元素大小。复制量按事务路径推算，不包含分配器余量。
    UE_LOG(LogTemp, Display, TEXT("Inventory plan arrays chest=%d slots=%d amountBytes=%d slotBytes=%d"),
        Stock.Chest.Num(), Bag.Slots.Num(), int32(sizeof(int32)), int32(sizeof(FGHBagSlot)));
    const auto Find = [&Bag](EEntry Entry)
    {
        return Bag.Slots.IndexOfByPredicate([Entry](const FGHBagSlot& Slot){return Slot.Item()==Entry;});
    };
    const auto Fill = [&]()
    {
        const int32 Source = Bag.Slots.IndexOfByPredicate([](const auto& Cell)
            { return Cell.Item() == EEntry::Soil && Cell.Count > 1; });
        if (Source == INDEX_NONE) return false;
        while (Bag.FreeSlot() != INDEX_NONE)
            if (Bag.Slots[Source].Count <= 1 || Bag.Move(Source,Bag.FreeSlot(),1,Bag.Version) != EChange::Success) return false;
        return true;
    };
    const auto Same = [&](const FGHInventorySnapshot& Old)
    {
        return Old.Chest == Stock.Chest && Old.Revision == Stock.Revision &&
            Old.Layout.Version == Bag.Version && Old.Layout.NextInstance == Bag.NextInstance && Old.Layout.Slots == Bag.Slots;
    };
    for (int32 I = 0; I < GH::Inventory::MaterialCount(); ++I)
        TestTrue(TEXT("材料双向映射"), MaterialIndex(MaterialEntries()[I]) == I);
    TestTrue(TEXT("建材快捷项和穿戴编号隔离"), MaterialIndex(EEntry::Stock) == ResourceCount &&
        !CanDrop(EEntry::Stock) && CanDrop(EEntry::Plank) && WearSlot(EEntry::Brick) == INDEX_NONE);
    TestTrue(TEXT("手持物和穿戴格不可丢弃，仅材料可废弃"), !Bag.CanDropSlot(Find(EEntry::Soil), EEntry::Soil)
        && Bag.CanDropSlot(Find(EEntry::Soil), EEntry::Empty, true) && !Bag.CanDropSlot(BackSlot, EEntry::Empty)
        && CanDrop(EEntry::Sword) && !CanDrop(EEntry::Sword, true));
    const int32 WornPack = WearSlot(Expansion->Slot);
    if (!TestTrue(TEXT("扩容装备可穿在背部"), WornPack == BackSlot)) return false;
    const uint64 OriginalId = Bag.Slots[WornPack].InstanceId;
    const int32 BaseCapacity = Bag.Capacity();
    const int32 ExpandedCapacity = Cells + Expansion->ExtraSlots;
    const uint8 OriginalWorn = Bag.Worn();
    {
        const uint8 Conflict[] = {uint8(EEntry::Pack), uint8(Product)};
        const uint8 Wear[] = {uint8(EEntry::Armor), uint8(Product)};
        auto Gear = FGHInventorySnapshot::PlanLoadout(Wear);
        if (!TestTrue(TEXT("配置穿戴按目录扩容，不领取初始物资，同部位冲突整套拒绝"),
            Gear && Gear->ValidSlots() && Gear->Capacity() == ExpandedCapacity &&
            Gear->Slots[BackSlot].Item() == Product && !Gear->Has(EEntry::Sword) &&
            !FGHInventorySnapshot::PlanLoadout(Conflict))) return false;

        FGHInventorySnapshot Trial;
        Trial.Revision = 1;
        Trial.Layout = MoveTemp(*Gear);
        auto& Layout = Trial.Layout;
        for (int32 I = 0; I < Cells; ++I)
            Layout.Slots[I] = FGHBagSlot(EEntry::Soil, 1, Layout.NextInstance++);
        const auto Full = Layout;
        TestTrue(TEXT("仅扩展格有空位时，卸包缩容失败保留全部物品、编号和版本"),
            Layout.FreeSlot() == BagSlot(Cells) && Trial.PlanEquipment(BackSlot, false) == EChange::NoSlot &&
            Layout.Slots == Full.Slots && Layout.NextInstance == Full.NextInstance &&
            Layout.Version == Full.Version && Trial.Revision == 1);
        Layout.Slots[0] = {};
        TestTrue(TEXT("腾出一格后重试，原背包实例只移入该格一次"),
            Trial.PlanEquipment(BackSlot, false) == EChange::Success && Layout.ValidSlots() &&
            Layout.Slots[0] == Full.Slots[BackSlot] && !Layout.Slots[BackSlot].Count &&
            Layout.Capacity() == Cells && Trial.Quantity(Soil) == Cells - 1 && Trial.Revision == 2);
    }
    TestTrue(TEXT("初始不可操作扩展格"), Bag.Capacity() == Cells &&
        Bag.Move(Find(EEntry::Soil),BagSlot(Cells),1,Bag.Version) == EChange::Invalid);
    const auto InitialState = Stock;
    for (const auto Invalid : {EEntry::Wood, EEntry::Sword, EEntry(17)})
        TestTrue(TEXT("装备产出拒绝材料、手持物和未知编号"),
            Stock.PlanMaterials({}, EGrant::Materials, Invalid) == EChange::Invalid && Same(InitialState));
    for (int32 Invalid : {int32(INDEX_NONE), Bag.FreeSlot(), Find(EEntry::Soil), Find(EEntry::Sword), BagSlot(Cells)})
        TestTrue(TEXT("穿戴拒绝越界、空格、非穿戴件和锁定格"),
            Stock.PlanEquipment(Invalid, true) == EChange::Invalid && Same(InitialState));
    TestTrue(TEXT("穿戴中的同编号装备不能重复制作"),
        Stock.PlanMaterials({}, EGrant::Materials, EEntry::Helmet) == EChange::Already && Same(InitialState));
    if (!TestTrue(TEXT("非扩容装备穿脱也各推进一次库存和布局版本"),
        Stock.PlanEquipment(Cells, false) == EChange::Success && Stock.PlanEquipment(Find(EEntry::Helmet), true) == EChange::Success &&
        Stock.Revision == InitialState.Revision + 2 && Bag.Version == InitialState.Layout.Version + 2 &&
        Bag.Slots == InitialState.Layout.Slots && !Bag.BonusSlots())) return false;
    if (!TestTrue(TEXT("拆分至满基础格"),Fill())) return false;
    TestTrue(TEXT("满格只允许接收已有且未达上限的材料"),Stock.CanReceiveMaterial(Soil) &&
        !Stock.CanReceiveMaterial(Plank) && !Stock.CanReceiveMaterial(ResourceCount));
    FAmounts Grant{};
    Grant[Plank] = 1;
    auto Before = Stock;
    {
        // 满包缺两种退料。移走单堆只能空出一格，合并泥土一次就能空出多格。
        FAmounts Items{};
        Items[Wood] = 1;
        Items[IronOre] = 2;
        TArray<int32> Refund(Items.data(), MaterialCount());
        Stock.Revision = Bag.Version = LastRegularVersion - 1;
        const auto Split = Stock;
        TestTrue(TEXT("仅剩一次整理仍可接收两种退料，试算不改布局和实例"),
            Stock.CanDeliver(Refund) && Same(Split));
        Bag.Version = LastRegularVersion;
        TestFalse(TEXT("不占用交付预留版整理"), Stock.CanDeliver(Refund));
        --Bag.Version;
        Refund[Soil] = Stock.Limit(Soil);
        TestFalse(TEXT("整理后仍需移走泥土，剩一步不能接收"), Stock.CanDeliver(Refund));
        --Bag.Version;
        TestTrue(TEXT("整理只耗格位版本，之后还能清掉整堆泥土"), Stock.CanDeliver(Refund));
        Stock = Split;
        Refund.Init(0, MaterialCount());
        Refund[Soil] = Stock.Limit(Soil) - Initial[Soil] + 1;
        TestTrue(TEXT("移走一小堆就能交付时不强制整理"), Stock.CanDeliver(Refund) && Same(Split));
        Stock.Revision = LastRegularVersion;
        Refund = TArray<int32>(Items.data(), MaterialCount());
        TestTrue(TEXT("库存仅剩交付版仍可先整理，再完整领取并保留原料"),
            Stock.CanDeliver(Refund) && Bag.Sort(Bag.Version) == EChange::Success && Stock.CanDeliver(Refund) &&
            Stock.PlanMaterials(Items, EGrant::Delivery) == EChange::Success &&
            Stock.Revision == MAX_int32 && Bag.Version == MAX_int32 && Stock.Quantity(Soil) == Initial[Soil] &&
            Stock.Quantity(Wood) == 1 && Stock.Quantity(IronOre) == 2 && Bag.NextInstance == Split.Layout.NextInstance + 2);
        Stock = Before;
    }
    const int32 SoilSlot = Find(EEntry::Soil);
    for (int32 BadCount : {-1, 0, MAX_int32})
    {
        Bag.Slots[SoilSlot].Count = BadCount;
        const auto Invalid = Stock;
        TestTrue(TEXT("无效材料堆或多堆合计溢出时拒绝结算"), !Bag.Materials() &&
            Stock.PlanMaterials(Grant) == EChange::Invalid && Same(Invalid));
    }
    Stock = Before;
    TestTrue(TEXT("普通规划拒绝空差量"), Stock.PlanMaterials({}) == EChange::Invalid && Same(Before));
    FAmounts MixedDelta{};
    MixedDelta[Soil] = -1;
    MixedDelta[Metal] = -2;
    TestTrue(TEXT("金属不足时不扣泥土"), Stock.PlanMaterials(MixedDelta) == EChange::Insufficient && Same(Before));
    MixedDelta[Metal] = Stock.Limit(Metal);
    TestTrue(TEXT("金属超限时不扣泥土"), Stock.PlanMaterials(MixedDelta) == EChange::NoCapacity && Same(Before));
    TestTrue(TEXT("满格拒绝新材料且保留原堆"), Stock.PlanMaterials(Grant) == EChange::NoSlot && Same(Before));
    TestTrue(TEXT("满格拒绝生成装备"), Stock.PlanMaterials({}, EGrant::Materials, Product) == EChange::NoSlot && Same(Before));
    FAmounts Cost{};
    Cost[Plank] = Cost[Metal] = -1;

    // 拆出的最后一份泥土让位给木板，木板和金属各两份。扣料后两堆均在，成品仍无处可放。
    FAmounts Prepare{};
    Prepare[Soil] = -1;
    Prepare[Plank] = 2;
    Prepare[Metal] = 1;
    if (!TestTrue(TEXT("满格扣料腾位后可新增材料"), Stock.PlanMaterials(Prepare) == EChange::Success && Bag.FreeSlot() == INDEX_NONE &&
        Stock.Quantity(Soil) == Initial[Soil] - 1 && Stock.Quantity(Plank) == 2 && Stock.Quantity(Metal) == 2 &&
        Stock.Revision == Before.Revision + 1 && Bag.Version == Before.Layout.Version + 1 &&
        Bag.NextInstance == Before.Layout.NextInstance + 1))
        return false;
    const auto Full = Stock;
    TestTrue(TEXT("扣料后仍满格，拒绝制作并保留双版本和所有堆"),
        Stock.PlanMaterials(Cost, EGrant::Materials, Product) == EChange::NoSlot && Same(Full));

    FAmounts Spend{};
    Spend[Metal] = -1;
    if (!TestTrue(TEXT("金属余一份且仍满格"), Stock.PlanMaterials(Spend) == EChange::Success && Bag.FreeSlot() == INDEX_NONE)) return false;
    const auto Tight = Stock;
    const int32 MetalSlot = Find(EEntry::Metal);
    for (uint64 InvalidId : {uint64(0), uint64(MAX_uint64)})
    {
        Bag.NextInstance = InvalidId;
        const auto Exhausted = Stock;
        TestTrue(TEXT("扣料腾位后无可用实例号，整个候选不变"),
            Stock.PlanMaterials(Cost, EGrant::Materials, Product) == EChange::Exhausted && Same(Exhausted));
    }
    Stock = Tight;
    TestTrue(TEXT("金属用尽，原格放入新装备且双版本只增加一次"), Stock.PlanMaterials(Cost, EGrant::Materials, Product) == EChange::Success &&
        Stock.Quantity(Plank) == 1 && Stock.Quantity(Metal) == 0 && Bag.Slots.IsValidIndex(MetalSlot) &&
        Find(Product) == MetalSlot && Bag.Slots[MetalSlot].InstanceId == Tight.Layout.NextInstance &&
        Bag.NextInstance == Tight.Layout.NextInstance + 1 && Stock.Revision == Tight.Revision + 1 &&
        Bag.Version == Tight.Layout.Version + 1 && Bag.FreeSlot() == INDEX_NONE);

    Stock = MoveTemp(Before);
    if (!TestTrue(TEXT("整理后补领木板"),Bag.Sort(Bag.Version) == EChange::Success && Stock.PlanMaterials(Grant) == EChange::Success)) return false;
    Before = Stock;
    if (!TestTrue(TEXT("制作新件"), Stock.PlanMaterials(Cost, EGrant::Materials, Product) == EChange::Success && Stock.Quantity(Plank) == 0 &&
        Stock.Quantity(Metal) == 0 && Find(Product) != INDEX_NONE && Stock.Revision == Before.Revision + 1 &&
        Bag.Version == Before.Layout.Version + 1 && Bag.NextInstance == Before.Layout.NextInstance + 1)) return false;
    const uint64 ProductId = Bag.Slots[Find(Product)].InstanceId;
    Before = Stock;
    TestTrue(TEXT("拒绝重复制作"), Stock.PlanMaterials({}, EGrant::Materials, Product) == EChange::Already && Same(Before));
    auto Direct = Stock;
    TestTrue(TEXT("格位穿戴成功"), Direct.MoveSlot(Find(Product),WornPack,1,Bag.Version) == EChange::Success);
    if (!TestTrue(TEXT("按物品配置扩容"), Stock.PlanEquipment(Find(Product), true) == EChange::Success &&
        Bag.Capacity() == ExpandedCapacity && Bag.BonusSlots() == Expansion->ExtraSlots &&
        Bag.Worn() == OriginalWorn && Find(EEntry::Pack) != INDEX_NONE)) return false;
    TestTrue(TEXT("营地与格位穿戴产生相同布局和双版本"), Same(Direct) &&
        Stock.Revision == Before.Revision+1 && Bag.Version == Before.Layout.Version+1);
    TestTrue(TEXT("普通挪格只推进布局版本"), Direct.MoveSlot(Find(EEntry::Pack),Bag.FreeSlot(),1,Bag.Version) == EChange::Success &&
        Direct.Revision == Stock.Revision && Direct.Layout.Version == Bag.Version+1);
    TestTrue(TEXT("实例随替换保留"),OriginalId != ProductId && ProductId != 0 &&
        Bag.Slots[WornPack].InstanceId == ProductId && Bag.Slots[Find(EEntry::Pack)].InstanceId == OriginalId);
    if (!TestTrue(TEXT("拆分至满扩展格"),Fill())) return false;
    Before = Stock;
    TestTrue(TEXT("拒绝重复穿戴或满包卸装"), Stock.PlanEquipment(Find(Product), true) == EChange::Already &&
        Stock.PlanEquipment(WornPack, false) == EChange::NoSlot &&
        Bag.Move(Find(EEntry::Pack),WornPack,1,Bag.Version) == EChange::NoSlot && Same(Before));
    const int32 Last = BagSlot(ExpandedCapacity - 1);
    if (!TestTrue(TEXT("整理后将一份移到最后一个扩展格"), Bag.Sort(Bag.Version) == EChange::Success &&
        Bag.Move(Find(EEntry::Soil), Last, 1, Bag.Version) == EChange::Success)) return false;
    const auto Expanded = Bag.Materials();
    TestTrue(TEXT("扩展格材料计入总量"), Expanded && (*Expanded)[Soil] == Initial[Soil] && Stock.Quantity(Soil) == Initial[Soil]);
    if (!TestTrue(TEXT("缩容后物品搬回可用格"), Stock.PlanEquipment(WornPack, false) == EChange::Success &&
        Bag.Capacity() == BaseCapacity && !Bag.Slots[Last].Count && !Bag.Slots[WornPack].Count &&
        Bag.Materials() == Expanded)) return false;
    for (int32 I = 0; I < 100; ++I)
        if (!TestTrue(TEXT("重复穿脱不叠加"), Stock.PlanEquipment(Find(Product), true) == EChange::Success &&
            Bag.Capacity() == ExpandedCapacity && Stock.PlanEquipment(WornPack, false) == EChange::Success &&
            Bag.Capacity() == BaseCapacity)) return false;
    if (!TestTrue(TEXT("整理合并材料"), Bag.Sort(Bag.Version) == EChange::Success && Find(EEntry::Soil) != INDEX_NONE &&
        Find(Product) != INDEX_NONE)) return false;
    TestTrue(TEXT("多轮移动后数量守恒"), Bag.Slots[Find(EEntry::Soil)].Count == Initial[Soil] &&
        Stock.Quantity(Soil) == Initial[Soil] && Bag.Slots[Find(Product)].InstanceId == ProductId);
    Stock.Revision = Bag.Version = LastRegularVersion;
    Before = Stock;
    TestTrue(TEXT("最后一次入库留给在途工单"), !Stock.CanReceiveMaterial(Plank) &&
        Stock.PlanMaterials(Grant) == EChange::Exhausted && Same(Before) &&
        Stock.PlanMaterials(Grant,EGrant::Delivery) == EChange::Success && Stock.Revision == MAX_int32 && Bag.Version == MAX_int32);
    Before = Stock;
    TestTrue(TEXT("版本上限、过期请求和工单受阻使用独立结果"),
        InventoryResult(EChange::Exhausted) == EGHResult::InventoryLimit &&
        InventoryResult(EChange::Stale) == EGHResult::Stale &&
        InventoryResult(EChange::DeliveryBlocked) == EGHResult::DeliveryBlocked);
    TestTrue(TEXT("版本上限拒绝"), Stock.PlanEquipment(Find(Product), true) == EChange::Exhausted &&
        Stock.PlanMaterials(Grant) == EChange::Exhausted && Same(Before));
    return true;
}
#endif
