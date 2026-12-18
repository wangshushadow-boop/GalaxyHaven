#include "Building/GHBuildingSync.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingReplica.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingSyncTest, "GalaxyHaven.GameTools.BuildingPages",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBuildingSyncTest::RunTest(const FString&)
{
    using namespace GH::Building;
    TestEqual(TEXT("初次登录先取快照"), NextBase(INDEX_NONE, 0, 32), INDEX_NONE);
    TestEqual(TEXT("快照发送期间有新操作仍逐笔追平"), NextBase(5, 7, 32), 5);
    TestEqual(TEXT("历史窗口边界仍可读取最旧增量"), NextBase(5, 37, 32), 5);
    TestEqual(TEXT("超过历史窗口一笔改发新快照"), NextBase(5, 38, 32), INDEX_NONE);
    FDelivery Delivery{7, 8};
    TestTrue(TEXT("中间页只确认收到，不能提前提交或请求快照"),
        Delivery.Confirm(7, true, false) == EAck::More && Delivery.Revision == 8);
    TestTrue(TEXT("末笔收到但未应用，立即切回完整快照"),
        Delivery.Confirm(7, false, false) == EAck::Snapshot && Delivery.Revision == INDEX_NONE &&
        !Delivery.bRetriedSnapshot);
    Delivery.Base = NextBase(Delivery.Revision, 8, 32);
    Delivery.Revision = 8;
    TestTrue(TEXT("末笔无后续版本也可补齐"),
        Delivery.Base == INDEX_NONE && Delivery.Confirm(8, false, false) == EAck::Complete);
    TestTrue(TEXT("首份快照中途校验失败，允许重试一次"),
        Delivery.Confirm(7, true, true) == EAck::Snapshot && Delivery.Revision == INDEX_NONE &&
        Delivery.bRetriedSnapshot);
    Delivery.Revision = 8;
    TestTrue(TEXT("重试快照的中间页不能重置失败次数"),
        Delivery.Confirm(7, true, false) == EAck::More && Delivery.bRetriedSnapshot);
    TestTrue(TEXT("第二份快照失败，明确终止等待"),
        Delivery.Confirm(7, false, true) == EAck::Failed && Delivery.Revision == 8);
    FDelivery Reconnected{INDEX_NONE, 8};
    TestTrue(TEXT("新连接独立计数，重试成功重置失败次数"),
        Reconnected.Confirm(7, false, true) == EAck::Snapshot);
    Reconnected.Revision = 8;
    TestTrue(TEXT("重试快照完整提交后，下次仍可重试"),
        Reconnected.Confirm(8, false, false) == EAck::Complete && !Reconnected.bRetriedSnapshot &&
        Reconnected.Confirm(7, false, true) == EAck::Snapshot);
    FInbox Inbox;
    FGHBuildingPage Page;
    TestTrue(TEXT("空快照只需一页"), Inbox.Append(Page) == EPage::Complete);

    // 32 个整页再加一个尾页。最后一条记录引用首页地基，验证跨页引用与提交时机。
    constexpr int32 Count = PageSize * 32 + 1;
    Page.Total = Page.Revision = Count;
    TArray<FGHPlacedPart> Current;
    int32 Version = INDEX_NONE;
    for (int32 Start = 0; Start < Count; Start += PageSize)
    {
        Page.Offset = Start;
        Page.Records.Reset();
        const int32 End = FMath::Min(Count, Start + PageSize);
        for (int32 I = Start; I < End; ++I)
        {
            auto& Part = Page.Records.AddDefaulted_GetRef();
            Part.Revision = Part.Id = I + 1;
            Part.FloorId = I == Count - 1 ? 1 : Part.Id;
            Part.Kind = uint8(I == Count - 1 ? EPart::Post : EPart::Foundation);
            Part.FoundationDepth = 40;
            Part.Floor = FTransform(FVector(500. * (Part.FloorId - 1), 0., 0.));
        }
        const auto Status = Inbox.Append(Page);
        if (Start == 0)
        {
            const auto Reject = [&](const TCHAR* Label, auto Change)
            {
                auto Bad = Page;
                Bad.Offset = PageSize;
                Change(Bad);
                TestTrue(Label, Inbox.Append(Bad) == EPage::Invalid && Inbox.Records.Num() == PageSize);
            };
            Reject(TEXT("重复首页"), [](auto& P) { P.Offset = 0; });
            Reject(TEXT("中间丢页"), [](auto& P) { P.Offset += PageSize; });
            Reject(TEXT("混入别的快照"), [](auto& P) { ++P.Revision; });
            Reject(TEXT("基线变化"), [](auto& P) { P.Base = 0; });
            Reject(TEXT("总数变化"), [](auto& P) { --P.Total; });
            Reject(TEXT("空页不能推进非空快照"), [](auto& P) { P.Records.Reset(); });
            Reject(TEXT("单页超限"), [](auto& P) { P.Records.AddDefaulted(); });
        }
        if (End < Count)
            TestTrue(TEXT("尾页到达前继续收集"), Status == EPage::More && Inbox.Records.Num() == End);
        else
            TestTrue(TEXT("到达尾页后才能整批校验"), Status == EPage::Complete && Inbox.Records.Num() == Count);
    }
    TestTrue(TEXT("整批生效且引用首页"), ApplyRecords(Current, Version, Inbox.Base, Inbox.Revision,
        Inbox.Records) == EApply::Applied && Version == Count && Current.Num() == Count && Current.Last().FloorId == 1);
    auto Removed = Page.Records.Last();
    Removed.Revision = Count + 1;
    Removed.bRemoved = true;
    TestTrue(TEXT("传输期间的后续删除可衔接到快照"), ApplyRecords(Current, Version, Count, Count + 1,
        {Removed}) == EApply::Applied && Current.Last().bRemoved && !Inbox.Records.Last().bRemoved);
    return true;
}
#endif
