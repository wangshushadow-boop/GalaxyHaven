#include "Building/GHBuildingSync.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingReplica.h"
#include "Building/GHBuildingWire.h"
#include "Home/GHHomeWorld.h"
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

    // 带旋转的横杆在网络上重建 W 后和服务器仍是相同朝向。改变真实方向须拒收。
    {
        TArray<FGHPlacedPart> Rods;
        auto& Rod = Rods.AddDefaulted_GetRef();
        Rod.Id = Rod.FloorId = Rod.Revision = 1;
        Rod.Kind = EPart::Module;
        Rod.Spec.Shape = EGHShape::Rod2;
        Rod.Spec.Material = 1;
        Rod.Spec.Finish = 1;
        Rod.Spec.StartCm = .125;
        Rod.Spec.EndCm = 187.5;
        Rod.Twist = FQuat(FVector::RightVector,1.5*UE_DOUBLE_PI);
        const auto Batch = EncodeBuildings(INDEX_NONE,1,Rods,{});
        FInbox Received;
        TestTrue(TEXT("同步包完整保留材质、表面处理及两端截短位置"),Batch->Packets.Num() == 1 &&
            DecodeBuildings(Received,INDEX_NONE,1,Batch->Packets[0].Bytes,{}) == EPage::Complete &&
            Received.Records.Num() == 1 && Received.Records[0].Spec == Rod.Spec);
        FGHBuildingPage Rotated;
        Rotated.Revision = 1;
        int32 Offset = 0, Word = 0;
        FillBuildingPage(Rotated,Rods,PageSize,Offset,Word);
        auto& Q = Rotated.Records[0].Twist;
        Q = FQuat(-Q.X,-Q.Y,-Q.Z,FMath::Sqrt(1.-Q.Y*Q.Y));
        TestTrue(TEXT("横杆网络重建等价旋转"), FInbox().Append(Rotated) == EPage::Complete);
        auto BadLength = Rotated;
        BadLength.Records[0].Spec.EndCm += .5;
        TestTrue(TEXT("篡改截短位置导致摘要不匹配"), FInbox().Append(BadLength) == EPage::Invalid);
        Q = FQuat::Identity;
        TestTrue(TEXT("错误旋转拒收"), FInbox().Append(Rotated) == EPage::Invalid);
    }

    // 32 个整页和尾页，末件引用首页的方材。
    constexpr int32 Count = PageSize * 32 + 1;
    TArray<FGHPlacedPart> Current;
    int32 Version = INDEX_NONE;
    TArray<FGHPlacedPart> Outgoing;
    for (int32 I = 0; I < Count; ++I)
    {
        auto& Part = Outgoing.AddDefaulted_GetRef();
        Part.Revision = Part.Id = I + 1;
        Part.FloorId = I == Count - 1 ? 1 : Part.Id;
        Part.Kind = EPart::Module;
        Part.Spec.Shape = EGHShape::Cube;
        Part.Spec.Material = 1;
        Part.LocalCm.Z = 10;
        Part.Contacts = 1;
        Part.Floor = FTransform(FVector(500. * (Part.FloorId - 1), 0., 0.));
        if (I == Count - 1)
        {
            Part.HostId = 1;
            Part.Contacts = 0;
            Part.LocalCm.Z = 30;
        }
    }
    {
        const auto Batch = EncodeBuildings(INDEX_NONE, Count, Outgoing, {});
        TArray<uint8> Expected, Saved, Partial;
        FMemoryWriter Baseline(Expected);
        int32 Revision = Count, Packets = Batch->Packets.Num();
        Baseline << Revision << Packets;
        for (auto& Packet : Batch->Packets) Baseline << Packet.Bytes;
        GH::Home::FWorldWriter Full(Saved), Short(Partial);
        Full.ArMaxSerializeSize = Expected.Num();
        Short.ArMaxSerializeSize = Expected.Num() - 1;
        TestTrue(TEXT("刚好写满的家园建筑与整批联网数据逐字节一致"),
            SaveBuildings(Full, Count, Outgoing) && Full.Tell() == Expected.Num() && Saved == Expected);
        TestTrue(TEXT("少一字节时停止打包且不会扩容到上限外"),
            !SaveBuildings(Short, Count, Outgoing) && Short.IsError() && Partial.Num() < Expected.Num());
    }
    int32 End = 0, Word = 0;
    while (End < Count)
    {
        const int32 Start = End;
        Page = {};
        Page.Revision = Count;
        FillBuildingPage(Page, Outgoing, PageSize, End, Word);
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
