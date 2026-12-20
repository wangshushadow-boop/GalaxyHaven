#include "Inventory/GHInventoryComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSurveyBagTest, "GalaxyHaven.Inventory.SurveyPack",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHSurveyBagTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    using namespace GH::Inventory;
    FGHInventorySnapshot Stock;
    Stock.Revision = 1;
    Stock.Bag.Init(0,ResourceCount);
    Stock.Chest.Init(0,ResourceCount);
    Stock.Bag[Soil] = 100;
    Stock.Bag[Metal] = 1;
    Stock.Layout.Initialize(Stock.Bag);
    auto& Bag = Stock.Layout;
    // 只记录数组长度和实际元素大小。复制量按事务路径推算，不包含分配器余量。
    UE_LOG(LogTemp, Display, TEXT("Inventory plan arrays bag=%d chest=%d slots=%d amountBytes=%d slotBytes=%d"),
        Stock.Bag.Num(), Stock.Chest.Num(), Bag.Slots.Num(), int32(sizeof(int32)), int32(sizeof(FGHBagSlot)));
    const auto Find = [&Bag](EEntry Entry)
    {
        return Bag.Slots.IndexOfByPredicate([Entry](const FGHBagSlot& Slot){return Slot.Item()==Entry;});
    };
    const auto Fill = [&]()
    {
        while (Bag.FreeSlot() != INDEX_NONE)
            if (!Bag.Move(Find(EEntry::Soil),Bag.FreeSlot(),1,Bag.Version)) return false;
        return true;
    };
    const auto Same = [&](const FGHInventorySnapshot& Old)
    {
        if (Old.Bag != Stock.Bag || Old.Chest != Stock.Chest || Old.Revision != Stock.Revision || Old.Layout.Version != Bag.Version ||
            Old.Layout.NextInstance != Bag.NextInstance || Old.Layout.Slots.Num() != Bag.Slots.Num()) return false;
        for (int32 I = 0; I < Bag.Slots.Num(); ++I)
        {
            const auto& A = Old.Layout.Slots[I];
            const auto& B = Bag.Slots[I];
            if (A.Type != B.Type || A.Count != B.Count || A.InstanceId != B.InstanceId) return false;
        }
        return true;
    };
    for (int32 I = 0; I < ResourceCount; ++I)
        TestTrue(TEXT("材料双向映射"), MaterialIndex(MaterialEntries[I]) == I);
    TestTrue(TEXT("旧建造和穿戴编号隔离"), MaterialIndex(EEntry::Foundation) == ResourceCount &&
        !CanDrop(EEntry::Foundation) && CanDrop(EEntry::Plank) && WearSlot(EEntry::Brick) == INDEX_NONE);
    const int32 WornPack = WearSlot(EEntry::Pack);
    const uint64 OriginalId = Bag.Slots[WornPack].InstanceId;
    TestTrue(TEXT("初始不可操作扩展格"), Bag.Capacity() == Cells &&
        !Bag.Move(Find(EEntry::Soil),BagSlot(Cells),1,Bag.Version));
    if (!TestTrue(TEXT("拆分至满基础格"),Fill())) return false;
    TestTrue(TEXT("满格只允许接收已有且未达上限的材料"),Stock.CanReceiveMaterial(Soil) &&
        !Stock.CanReceiveMaterial(Plank) && !Stock.CanReceiveMaterial(ResourceCount));
    FAmounts Grant{};
    Grant[Plank] = 1;
    auto Before = Stock;
    TestTrue(TEXT("普通规划拒绝空差量"), !Stock.PlanMaterials({}) && Same(Before));
    TestTrue(TEXT("满格拒绝新材料且保留原堆"), !Stock.PlanMaterials(Grant) && Same(Before));
    TestTrue(TEXT("满格拒绝生成装备"), !Stock.PlanMaterials({},true) && Same(Before));
    FAmounts Cost{};
    Cost[Plank] = Cost[Metal] = -1;

    // 拆出的最后一份泥土让位给木板，木板和金属各两份。扣料后两堆均在，成品仍无处可放。
    FAmounts Prepare{};
    Prepare[Soil] = -1;
    Prepare[Plank] = 2;
    Prepare[Metal] = 1;
    if (!TestTrue(TEXT("满格扣料腾位后可新增材料"), Stock.PlanMaterials(Prepare) && Bag.FreeSlot() == INDEX_NONE &&
        Stock.Quantity(Plank) == 2 && Stock.Quantity(Metal) == 2 && Bag.NextInstance == Before.Layout.NextInstance + 1))
        return false;
    const auto Full = Stock;
    TestTrue(TEXT("扣料后仍满格，拒绝制作并保留双版本和所有堆"), !Stock.PlanMaterials(Cost,true) && Same(Full));

    FAmounts Spend{};
    Spend[Metal] = -1;
    if (!TestTrue(TEXT("金属余一份且仍满格"), Stock.PlanMaterials(Spend) && Bag.FreeSlot() == INDEX_NONE)) return false;
    const auto Tight = Stock;
    const int32 MetalSlot = Find(EEntry::Metal);
    for (uint64 InvalidId : {uint64(0), uint64(MAX_uint64)})
    {
        Bag.NextInstance = InvalidId;
        const auto Exhausted = Stock;
        TestTrue(TEXT("扣料腾位后无可用实例号，整个候选不变"), !Stock.PlanMaterials(Cost,true) && Same(Exhausted));
    }
    Stock = Tight;
    TestTrue(TEXT("金属用尽，原格放入新装备且双版本只增加一次"), Stock.PlanMaterials(Cost,true) &&
        Stock.Quantity(Plank) == 1 && Stock.Quantity(Metal) == 0 && Bag.Slots.IsValidIndex(MetalSlot) &&
        Find(EEntry::SurveyPack) == MetalSlot && Bag.Slots[MetalSlot].InstanceId == Tight.Layout.NextInstance &&
        Bag.NextInstance == Tight.Layout.NextInstance + 1 && Stock.Revision == Tight.Revision + 1 &&
        Bag.Version == Tight.Layout.Version + 1 && Bag.FreeSlot() == INDEX_NONE);

    Stock = MoveTemp(Before);
    if (!TestTrue(TEXT("整理后补领木板"),Bag.Sort(Bag.Version) && Stock.PlanMaterials(Grant))) return false;
    Before = Stock;
    if (!TestTrue(TEXT("制作新件"), Stock.PlanMaterials(Cost,true) && Stock.Quantity(Plank) == 0 &&
        Stock.Quantity(Metal) == 0 && Find(EEntry::SurveyPack) != INDEX_NONE && Stock.Revision == Before.Revision + 1 &&
        Bag.Version == Before.Layout.Version + 1 && Bag.NextInstance == Before.Layout.NextInstance + 1)) return false;
    const uint64 SurveyId = Bag.Slots[Find(EEntry::SurveyPack)].InstanceId;
    Before = Stock;
    TestTrue(TEXT("拒绝重复制作"), !Stock.PlanMaterials({},true) && Same(Before));
    if (!TestTrue(TEXT("换上勘探背包"),Stock.PlanSurveyPack(true) && Bag.Capacity()==Cells+BonusCells &&
        Bag.SurveyEquipped() && Bag.Worn()==255 && Find(EEntry::Pack)!=INDEX_NONE)) return false;
    TestTrue(TEXT("实例随替换保留"),OriginalId != SurveyId && SurveyId != 0 &&
        Bag.Slots[WornPack].InstanceId == SurveyId && Bag.Slots[Find(EEntry::Pack)].InstanceId == OriginalId);
    if (!TestTrue(TEXT("拆分至满扩展格"),Fill())) return false;
    Before = Stock;
    TestTrue(TEXT("拒绝重复穿戴或满包卸装"), !Stock.PlanSurveyPack(true) && !Stock.PlanSurveyPack(false) &&
        !Bag.Move(Find(EEntry::Pack),WornPack,1,Bag.Version) && Same(Before));
    if (!TestTrue(TEXT("整理后将两份移到扩展格"), Bag.Sort(Bag.Version) &&
        Bag.Move(Find(EEntry::Soil),BagSlot(Cells),1,Bag.Version) &&
        Bag.Move(Find(EEntry::Soil),BagSlot(Cells+1),1,Bag.Version))) return false;
    if (!TestTrue(TEXT("缩容后物品搬回可用格"), Stock.PlanSurveyPack(false) && Bag.Capacity()==Cells &&
        !Bag.Slots[BagSlot(Cells)].Count && !Bag.Slots[BagSlot(Cells+1)].Count && Bag.Worn()==223)) return false;
    for (int32 I = 0; I < 100; ++I)
        if (!TestTrue(TEXT("重复穿脱不叠加"), Stock.PlanSurveyPack(true) && Bag.Capacity()==Cells+BonusCells &&
            Stock.PlanSurveyPack(false) && Bag.Capacity()==Cells)) return false;
    if (!TestTrue(TEXT("整理合并材料"), Bag.Sort(Bag.Version) && Find(EEntry::Soil) != INDEX_NONE &&
        Find(EEntry::SurveyPack) != INDEX_NONE)) return false;
    TestTrue(TEXT("多轮移动后数量守恒"), Bag.Slots[Find(EEntry::Soil)].Count == 100 &&
        Stock.Quantity(Soil) == 100 && Bag.Slots[Find(EEntry::SurveyPack)].InstanceId == SurveyId);
    Stock.Revision = MAX_int32;
    Before = Stock;
    TestTrue(TEXT("版本上限拒绝"), !Stock.PlanSurveyPack(true) && !Stock.PlanMaterials(Grant) && Same(Before));
    return true;
}
#endif
