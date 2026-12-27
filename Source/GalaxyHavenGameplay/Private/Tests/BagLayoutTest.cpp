#include "Inventory/GHBagSlots.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBagLayoutTest,"GalaxyHaven.Inventory.Layout",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBagLayoutTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    using GH::Inventory::EChange;
    FGHBagLayout Bag;
    TArray<int32> Totals;
    Totals.Init(0,GH::Inventory::ResourceCount);
    Totals[GH::Inventory::Wood] = 5;
    Bag.Initialize(Totals);
    const auto Count = [&](EEntry Item)
    {
        int64 N = 0;
        for (const auto& Slot : Bag.Slots)
            if (Slot.Item() == Item) N += Slot.Count;
        return N;
    };
    const int32 First = Bag.Version;
    const auto Initial = Bag;
    const TArray<int32> Short{1,0,0,0,0};
    Bag.Initialize(Short);
    TestTrue(TEXT("材料快照不完整时不能覆盖现有背包"),Bag.Reconcile(Short) == EChange::Invalid &&
        Bag.Slots == Initial.Slots && Bag.NextInstance == Initial.NextInstance && Bag.Version == First);
    TestTrue(TEXT("默认穿戴八件"),Bag.Worn()==255 && Bag.Slots.Num()==Total);
    for (auto Weapon : {EEntry::Sword,EEntry::Bow})
    {
        TestTrue(TEXT("初始背包各有一件武器"),Count(Weapon)==1 && IsHandItem(Weapon));
        const int32 Slot = Bag.Slots.IndexOfByPredicate([Weapon](const FGHBagSlot& Cell){ return Cell.Item()==Weapon; });
        TestTrue(TEXT("武器只占普通格"),Bag.IsBagSlot(Slot) &&
            Bag.Move(Slot,Cells,1,First) == EChange::Invalid && Count(Weapon)==1);
    }
    TestTrue(TEXT("不接受负数"),Bag.Move(0,2,-1,First) == EChange::Invalid);
    TestTrue(TEXT("不接受越界"),Bag.Move(Total,2,1,First) == EChange::Invalid);
    TestTrue(TEXT("不能替换穿戴件"),Bag.Move(0,Cells,5,First) == EChange::Invalid);
    const int32 Drill = Bag.Slots.IndexOfByPredicate([](const FGHBagSlot& Cell){ return Cell.Item()==EEntry::Tunnel; });
    if (!TestTrue(TEXT("初始钻机数量和格位"),Drill == 8 && Count(EEntry::Tunnel)==1)) return false;
    TestTrue(TEXT("不允许半堆覆盖工具"),Bag.Move(0,Drill,2,First) == EChange::Invalid);
    TestTrue(TEXT("拒绝后数量版本不变"),Bag.Version==First && Count(EEntry::Wood)==5);
    const uint64 MainId = Bag.Slots[0].InstanceId;
    TestTrue(TEXT("分出两份"),Bag.Move(0,2,2,First) == EChange::Success);
    const uint64 SplitId = Bag.Slots[2].InstanceId;
    TestTrue(TEXT("同类拆出的两堆可独立定位"),MainId && SplitId && MainId != SplitId &&
        Bag.Slots[0].InstanceId == MainId);
    TestTrue(TEXT("拒绝重复操作"),Bag.Move(0,2,2,First) == EChange::Stale);
    TestTrue(TEXT("跨格互换保留堆编号"),Bag.Move(2,Drill,2,Bag.Version) == EChange::Success &&
        Bag.Slots[2].Item()==EEntry::Tunnel &&
        Bag.Slots[Drill].InstanceId == SplitId);
    Totals[0] = 4;
    TestTrue(TEXT("从后堆消耗且不改变工具位置"),Bag.Reconcile(Totals) == EChange::Success &&
        Bag.Slots[0].Count==3 && Bag.Slots[Drill].Count==1 &&
        Bag.Slots[2].Item()==EEntry::Tunnel);
    TestTrue(TEXT("合并保留目标堆编号和总数"),Bag.Move(Drill,0,1,Bag.Version) == EChange::Success && Bag.Slots[0].Count==4 &&
        Count(EEntry::Wood)==4 && Bag.Slots[0].InstanceId==MainId);
    TestTrue(TEXT("整堆移动到空格保留编号"),Bag.Move(0,Drill,4,Bag.Version) == EChange::Success &&
        Bag.Slots[Drill].InstanceId==MainId && Bag.Move(Drill,0,4,Bag.Version) == EChange::Success &&
        Bag.Slots[0].InstanceId==MainId);
    TestTrue(TEXT("卸下头盔"),Bag.Move(Cells,Drill,1,Bag.Version) == EChange::Success && Bag.Worn()==254);
    TestTrue(TEXT("手套不能装到头盔槽"),Bag.Move(Cells+2,Cells,1,Bag.Version) == EChange::Invalid);
    TestTrue(TEXT("重新穿戴"),Bag.Move(Drill,Cells,1,Bag.Version) == EChange::Success && Bag.Worn()==255);
    Totals[1] = MAX_int32;
    if (!TestTrue(TEXT("大堆可入包"),Bag.Reconcile(Totals) == EChange::Success)) return false;
    const int32 Soil = Bag.Slots.IndexOfByPredicate([](const FGHBagSlot& Slot){return Slot.Item()==EEntry::Soil;});
    while (Bag.FreeSlot() != INDEX_NONE)
        if (!TestTrue(TEXT("大量材料拆分"),Bag.Move(Soil,Bag.FreeSlot(),1,Bag.Version) == EChange::Success)) return false;
    const int32 FullVersion = Bag.Version;
    const int32 MainStack = Bag.Slots[Soil].Count;
    Totals[2] = 1;
    TestTrue(TEXT("满格不自动合并拆开的材料堆"),Bag.Reconcile(Totals) == EChange::NoSlot && Bag.Version==FullVersion &&
        Bag.Slots[Soil].Count==MainStack && Count(EEntry::Stone)==0 && Count(EEntry::Soil)==MAX_int32);
    TestFalse(TEXT("不能用旧版本整理"),Bag.Sort(First));
    TestTrue(TEXT("手动整理后可以存入新材料"),Bag.Sort(Bag.Version) && Bag.Reconcile(Totals) == EChange::Success &&
        Count(EEntry::Soil)==MAX_int32 &&
        Count(EEntry::Stone)==1 && Bag.Worn()==255 && Bag.FreeSlot()!=INDEX_NONE);
    Bag.Version = GH::Inventory::LastRegularVersion;
    const auto Before = Bag;
    TestTrue(TEXT("移动与整理不会占用最后一次工单入库版本"),
        Bag.Move(0,Bag.FreeSlot(),1,Bag.Version) == EChange::Exhausted && !Bag.Sort(Bag.Version) &&
        Bag.Slots == Before.Slots && Bag.NextInstance == Before.NextInstance && Bag.Version == Before.Version);
    return true;
}
#endif
