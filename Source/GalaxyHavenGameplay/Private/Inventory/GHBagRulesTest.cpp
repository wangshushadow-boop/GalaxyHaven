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
        if (Old.Bag != Stock.Bag || Old.Revision != Stock.Revision || Old.Layout.Version != Bag.Version ||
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
    TestTrue(TEXT("满格拒绝新材料且保留原堆"), !Stock.PlanMaterials(Grant) && Same(Before));
    TestTrue(TEXT("满格拒绝生成装备"), !Stock.PlanMaterials({},true) && Same(Before));
    if (!TestTrue(TEXT("整理后补领木板"),Bag.Sort(Bag.Version) && Stock.PlanMaterials(Grant))) return false;
    FAmounts Cost{};
    Cost[Plank] = Cost[Metal] = -1;
    if (!TestTrue(TEXT("制作新件"), Stock.PlanMaterials(Cost,true) && Stock.Quantity(Plank) == 0 &&
        Stock.Quantity(Metal) == 0 && Find(EEntry::SurveyPack) != INDEX_NONE)) return false;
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
