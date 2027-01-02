#include "Players/GHPlayerSession.h"
#include "Facility/GHFieldStation.h"
#include "Inventory/GHInventoryComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHBusinessValidation.h"
#include "Production/GHOrderRules.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHOrderLossTest, "GalaxyHaven.Server.OrderLoss",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHOrderLossTest::RunTest(const FString&)
{
    using namespace GH::Inventory;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;
    auto* Owner = World->SpawnActor<AActor>();
    auto* Mill = World->SpawnActor<AGHFieldStation>();
    ON_SCOPE_EXIT
    {
        if (IsValid(Mill)) Mill->Destroy();
        if (IsValid(Owner)) Owner->Destroy();
    };
    if (!TestTrue(TEXT("创建工单与设施"), Owner && Mill)) return false;
    FGHJournal Last;
    Last.Revision = MAX_int32 - 3;
    TestTrue(TEXT("营地开工预留完工和领取版本"), Last.CanAdvance(EGHAction::StartRecipe));
    Last.Production.Places.AddDefaulted_GetRef().Id = 1;
    TestFalse(TEXT("个人设施还需为失厂留一次写入"), Last.CanAdvance(EGHAction::StartRecipe));
    Last.Production.Places.Pop();
    Last.Production.Places[0].Order.Stage = EGHOrder::Ready;
    Last.Revision = MAX_int32 - 1;
    TestTrue(TEXT("待领时采集和击败结算不能消耗最后一个版本"),
        !Last.CanAdvance(EGHAction::Harvest) && !Last.CanAdvance() && Last.CanAdvance(EGHAction::Collect));
    TestFalse(TEXT("方材加工不能占用工单领取的日志版本"), Last.CanAdvance(EGHAction::StockCraft));
    auto* Job = NewObject<UGHPlayerSession>(Owner);
    Job->RegisterComponent();
    Job->RestorePlayer({});
    auto& J = Job->Journal;
    // 同一玩家两台同型设施与营地并行。每个工位第一单都编号 1，计时、失厂与交付按实例隔离。
    {
        auto* First = World->SpawnActor<AGHFieldStation>();
        auto* Second = World->SpawnActor<AGHFieldStation>();
        ON_SCOPE_EXIT
        {
            if (IsValid(First)) First->Destroy();
            if (IsValid(Second)) Second->Destroy();
        };
        if (!TestTrue(TEXT("创建并行工位"), First && Second)) return false;
        First->SetMillFloor(*Job, MAX_int32, 8091, {MAX_int32});
        Second->SetMillFloor(*Job, MAX_int32 - 1, 8091, {MAX_int32 - 1});
        Job->InstallMill(*First);
        Job->InstallMill(*Second);
        const auto Start = [&](int32 PlaceId)
        {
            FGHProductionOrder Order;
            Order.Stage = EGHOrder::Running;
            Order.Id = 1;
            Order.FacilityId = PlaceId ? 8091 : 0;
            Order.DurationMs = 60000;
            Order.Inputs.Init(0, MaterialCount());
            Order.Outputs.Init(0, MaterialCount());
            Order.Inputs[Wood] = 1;
            Order.Outputs[Brick] = 2;
            Job->CommitOrder(PlaceId, MoveTemp(Order));
        };
        auto& Jobs = J.Production;
        if (!TestTrue(TEXT("同型设施分配独立编号"), Jobs.Places.Num() == 3 &&
            Jobs.Owned(*First) && Jobs.Owned(*Second) && Jobs.Owned(*First)->Id != Jobs.Owned(*Second)->Id)) return false;
        const int32 A = Jobs.Owned(*First)->Id, B = Jobs.Owned(*Second)->Id;
        Start(0);
        Start(A);
        Start(B);
        Job->Work.Finish(*Job, B, 2);
        if (!TestTrue(TEXT("三单计时互不覆盖，错号回调无效"), Job->Work.Timers.Num() == 3 &&
            First->IsOperating() && Second->IsOperating() && GH::Production::ReservedRevisions(Jobs, {}) == 8))
            return false;

        FGHJournal Remote;
        Remote.Production.AddAway(*Jobs.Find(A));
        Remote.Production.AddAway(*Jobs.Find(B));
        auto& Local = Remote.Production.Places[0].Order;
        Local = Jobs.Places[0].Order;
        FGHInventorySnapshot Edge;
        Edge.Layout.Initialize({});
        Edge.Revision = LastRegularVersion - 1;
        const auto Pending = Remote.PendingGrants();
        TestTrue(TEXT("异星工单不可在本地领取，仍和本地工单共用写入预算"),
            !Remote.Production.Find(A) && Pending.Check(Edge) == EChange::DeliveryBlocked &&
            GH::Production::ReservedRevisions(Remote.Production, {}) == 8);
        auto Collected = Remote.Production.Places[0];
        Collected.Order.Stage = EGHOrder::Collected;
        const auto Outstanding = Remote.PendingGrants(&Collected);
        TestTrue(TEXT("本地领取只释放本地预留，两个异星工单仍需要两次写入"),
            Outstanding.Orders.Num() == 2 && Outstanding.Check(Edge) == EChange::Success);
        --Edge.Revision;
        TestTrue(TEXT("余下三个版本可分别结算三单"), Pending.Check(Edge) == EChange::Success);
        Edge.MaterialLimit = 5;
        TestTrue(TEXT("同类成品累计超限时仍需预留腾挪机会"), Pending.Check(Edge) == EChange::DeliveryBlocked);

        First->Destroy();
        if (!TestTrue(TEXT("单厂拆除不影响其他同号工单"), Jobs.Find(A)->Order.Stage == EGHOrder::Refund &&
            !Job->Work.Timers.Contains(A) && Job->Work.Timers.Contains(B) && Job->Work.Timers.Contains(0) &&
            Second->IsOperating() && Jobs.Find(B)->Order.Stage == EGHOrder::Running)) return false;
        FGHSessionSnapshot Paused;
        Job->ReleasePlayer(Paused);
        if (!TestTrue(TEXT("只保存仍在工作的工位，暂停时释放计时与台面"), Job->Work.Timers.IsEmpty() &&
            !Second->IsOperating() && !Paused.Production.Contains(A) && Paused.Production.Contains(B) &&
            Paused.Production[B].Station.Get() == Second && Paused.Production[B].Remaining > 0 &&
            Paused.Production.Contains(0) && Paused.Production[0].Remaining > 0)) return false;
        Second->Destroy();
        Job->RestorePlayer(MoveTemp(Paused));
        if (!TestTrue(TEXT("异步失厂只复核原工单，营地恢复计时"), Jobs.Find(A)->Order.Stage == EGHOrder::Refund &&
            Jobs.Find(B)->Order.Stage == EGHOrder::Refund && Jobs.Places[0].Order.Stage == EGHOrder::Running &&
            Job->Work.Timers.Num() == 1 && Job->Work.Timers.Contains(0))) return false;
        auto& CampOrder = Jobs.Places[0].Order;
        CampOrder.HomeId = TEXT("H2");
        const int32 BeforeFinish = J.Revision;
        Job->Work.Finish(*Job, 0, CampOrder.Id);
        Job->Work.Finish(*Job, 0, CampOrder.Id);
        if (!TestTrue(TEXT("失去原家园管理权后，公共工位的迟到回调只退料一次"),
            CampOrder.Stage == EGHOrder::Refund && CampOrder.Consumed(Wood) == 1 &&
            J.Revision == BeforeFinish + 1 && Job->Work.Timers.IsEmpty())) return false;
        Job->ReleasePlayer(Paused);
        Job->RestorePlayer({});
    }
    J.Production.Places.AddDefaulted_GetRef().Id = 1;
    const auto Site = [&]() -> FGHWorkplace& { return J.Production.Places[1]; };
    Mill->SetMillFloor(*Job, MAX_int32,8091,{MAX_int32,MAX_int32-1});
    Site().Order.Id = 7;
    Site().bLost = false;
    Site().Station = Mill;
    Site().Order.Stage = EGHOrder::Running;
    Site().Order.DurationMs = 2000;
    Site().Order.DefinitionId = 2097;
    Site().Order.FacilityId = Mill->FacilityId;
    Site().Order.Inputs.Init(0, GH::Inventory::MaterialCount());
    Site().Order.Outputs.Init(0, GH::Inventory::MaterialCount());
    Site().Order.Inputs[Wood] = 1;
    Site().Order.Inputs[Metal] = 1;
    Site().Order.Outputs[Brick] = 2;
    Job->Work.Start(*Job, Site());
    TestTrue(TEXT("加工保护整个安装面"), Mill->IsOperating() &&
        AGHFieldStation::InUse(*World,MAX_int32) && AGHFieldStation::InUse(*World,MAX_int32-1));
    Job->Work.Stop(*Job, Site());
    Site().Order.Stage = EGHOrder::Ready;
    TestTrue(TEXT("停机待领仍占用安装面"), !Mill->IsOperating() && AGHFieldStation::InUse(*World,MAX_int32));
    Site().Order.Stage = EGHOrder::Collected;
    Job->Work.Start(*Job, Site());
    TestFalse(TEXT("领取后解除保护"), AGHFieldStation::InUse(*World,MAX_int32-1));
    Site().Order.Stage = EGHOrder::Running;
    Job->Work.Start(*Job, Site());
    // 安装平台已不存在，设施轮询前到达完工时间。旧计时器重入也只能退料一次。
    Job->Work.Finish(*Job, Site().Id, Site().Order.Id);
    Job->Work.Finish(*Job, Site().Id, Site().Order.Id);
    TestTrue(TEXT("加工中失去平台仅退原料"), Site().Order.Stage == EGHOrder::Refund &&
        !Site().Station && !AGHFieldStation::InUse(*World,MAX_int32-1) && Site().Order.Id == 7 && J.Revision == 2 &&
        Site().Order.FacilityId == 8091 && Site().Order.Consumed(Wood) == 1 && Site().Order.Consumed(Metal) == 1);
    FGHInventorySnapshot Bag;
    FAmounts Initial{};
    Initial[Metal] = 2;
    Bag.Layout.Initialize(Initial);
    Bag.MaterialLimit = 2;
    Bag.Revision = 1;
    const int32 MetalSlot = Bag.Layout.Slots.IndexOfByPredicate([](const FGHBagSlot& Slot) {
        return Slot.Item() == GH::Pack::EEntry::Metal;
    });
    if (!TestTrue(TEXT("拆成两堆金属，退款时须按合计数量复核容量"),
        Bag.MoveSlot(MetalSlot, Bag.Layout.FreeSlot(), 1, Bag.Layout.Version) == EChange::Success &&
        Bag.Revision == 1 && Bag.Quantity(Metal) == 2)) return false;
    const auto RefusedIntact = [&]()
    {
        const auto Old = Bag;
        return GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::NoRoom &&
            Bag.Revision == Old.Revision && Bag.Layout.Version == Old.Layout.Version &&
            Bag.Layout.NextInstance == Old.Layout.NextInstance && Bag.Layout.Slots == Old.Layout.Slots;
    };
    const auto Before = Bag;
    TestTrue(TEXT("金属装不下时不提前退木材，工单可重领"), RefusedIntact() && Site().Order.Stage == EGHOrder::Refund);
    Bag.MaterialLimit = 3;
    Bag.Revision = Bag.Layout.Version = LastRegularVersion;
    FAmounts Delta{};
    Delta[Wood] = 1;
    TestTrue(TEXT("普通入包不能占用交付预留版本"), Bag.PlanMaterials(Delta) == EChange::Exhausted &&
        Bag.Layout.Slots == Before.Layout.Slots && Bag.Layout.NextInstance == Before.Layout.NextInstance &&
        Bag.Revision == LastRegularVersion && Bag.Layout.Version == LastRegularVersion);
    TestTrue(TEXT("腾出空间后一次退齐原料，不发成品"),
        GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::Success &&
        Bag.Revision == MAX_int32 && Bag.Layout.Version == MAX_int32 &&
        Bag.Quantity(Wood) == 1 && Bag.Quantity(Metal) == 3 && Bag.Quantity(Brick) == 0);
    Site().Order.Id = 8;
    Site().bLost = false;
    Site().Station = Mill;
    Site().Order.Stage = EGHOrder::Running;
    Job->Work.Start(*Job, Site());
    Job->Work.Stop(*Job, Site());
    Site().Order.Stage = EGHOrder::Ready;
    // 已完工时由设施真实轮询发现支撑丢失。随后到达的旧完成回调不能覆盖工单。
    Mill->Tick(.1f);
    Job->Work.Finish(*Job, Site().Id, Site().Order.Id);
    TestTrue(TEXT("完工后保留原工单和成品"), Site().Order.Stage == EGHOrder::Ready && Site().Order.Id == 8 &&
        !Site().Station && !AGHFieldStation::InUse(*World,MAX_int32-1) && !IsValid(Mill) && Site().Order.Produced(Brick) == 2 && J.Revision == 3);
    Bag = Before;
    Delta = {};
    Delta[Brick] = 1;
    if (!TestTrue(TEXT("失厂后成品容量不足，保留整单"), Bag.PlanMaterials(Delta) == EChange::Success &&
        RefusedIntact() && Site().Order.Stage == EGHOrder::Ready && Site().Order.Produced(Brick) == 2)) return false;
    Delta[Brick] = -1;
    if (!TestTrue(TEXT("移走已有砖块腾出容量"), Bag.PlanMaterials(Delta) == EChange::Success)) return false;
    const int32 Revision = Bag.Revision;
    const int32 Version = Bag.Layout.Version;
    TestTrue(TEXT("完工后失厂只按快照发成品，不退原料"),
        GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::Success && Bag.Revision == Revision + 1 &&
        Bag.Layout.Version == Version + 1 &&
        Bag.Quantity(Brick) == 2 && Bag.Quantity(Wood) == 0 && Bag.Quantity(Metal) == 2);

    // 主动拆除绕过设施轮询。同帧内分别覆盖拆除先到和工单已经完工两种顺序。
    for (const bool bReadyFirst : {false, true})
    {
        Mill = World->SpawnActor<AGHFieldStation>();
        auto* Other = World->SpawnActor<AGHFieldStation>();
        ON_SCOPE_EXIT
        {
            if (IsValid(Other)) Other->Destroy();
        };
        if (!TestTrue(TEXT("创建同一物主、同种定义的两台设施"), Mill && Other)) return false;
        Mill->SetMillFloor(*Job, MAX_int32, 8091, {MAX_int32, MAX_int32 - 1});
        Other->SetMillFloor(*Job, MAX_int32 - 2, 8091, {MAX_int32 - 2});
        Site().bLost = false;
        Site().Station = Mill;
        Site().Order.Stage = EGHOrder::Running;
        const int32 Id = ++Site().Order.Id;
        Job->Work.Start(*Job, Site());
        const int32 Started = J.Revision;
        const int32 Facility = J.FacilityChanged;
        Other->Destroy();
        if (!TestTrue(TEXT("同定义的其他实例销毁不影响工单"), !IsValid(Other) && Site().Station == Mill &&
            J.Revision == Started && J.FacilityChanged == Facility && Site().Order.Stage == EGHOrder::Running &&
            Mill->IsOperating() && AGHFieldStation::InUse(*World, MAX_int32 - 1))) return false;
        if (bReadyFirst)
        {
            // 本夹具没有真实平台，用原完工规则准备拆除前的待领状态。
            Job->Work.Stop(*Job, Site());
            Site().Order.Stage = GH::Production::FinishOrder(Site().Order.Stage, true);
            ++J.Revision;
            if (!TestTrue(TEXT("完工停机后仍保护台面"), Site().Order.Stage == EGHOrder::Ready &&
                !Mill->IsOperating() && AGHFieldStation::InUse(*World, MAX_int32 - 1))) return false;
        }
        const int32 BeforeDestroy = J.Revision;
        Mill->Destroy();
        const auto Expected = bReadyFirst ? EGHOrder::Ready : EGHOrder::Refund;
        if (!TestTrue(TEXT("主动拆除同步解绑并仅发布一次失厂"), !IsValid(Mill) && !Site().Station &&
            Site().Order.Stage == Expected && J.Revision == BeforeDestroy + 1 && J.FacilityChanged == J.Revision &&
            !Job->Work.Timers.Contains(Site().Id) &&
            !AGHFieldStation::InUse(*World, MAX_int32) && !AGHFieldStation::InUse(*World, MAX_int32 - 1))) return false;
        Job->Work.Finish(*Job, Site().Id, Site().Order.Id);
        Job->Work.Finish(*Job, Site().Id, Site().Order.Id);
        TestTrue(TEXT("迟到完工不重复升版、不覆盖快照"), J.Revision == BeforeDestroy + 1 &&
            Site().Order.Id == Id && Site().Order.FacilityId == 8091 && Site().Order.Stage == Expected &&
            Site().Order.Consumed(Wood) == 1 && Site().Order.Consumed(Metal) == 1 && Site().Order.Produced(Brick) == 2);
        Bag = Before;
        Bag.MaterialLimit = 3;
        TestTrue(TEXT("拆除后按先后顺序只发一次原料或成品"),
            GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::Success &&
            GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::NotReady && Bag.Revision == Before.Revision + 1 &&
            Bag.Quantity(Wood) == (bReadyFirst ? 0 : 1) && Bag.Quantity(Metal) == (bReadyFirst ? 2 : 3) &&
            Bag.Quantity(Brick) == (bReadyFirst ? 2 : 0));
    }
    // 同一工单离线时释放设施，在重连时根据失厂前的阶段恢复。再次交接不应再次升版。
    for (const bool bReady : {false, true})
    {
        Mill = World->SpawnActor<AGHFieldStation>();
        if (!TestNotNull(TEXT("创建离线工单设施"), Mill)) return false;
        Mill->SetMillFloor(*Job, MAX_int32, 8091, {MAX_int32});
        Site().bLost = false;
        Site().Station = Mill;
        Site().Order.Stage = bReady ? EGHOrder::Ready : EGHOrder::Running;
        const int32 Id = ++Site().Order.Id;
        const int32 Previous = J.Revision;
        Job->Work.Start(*Job, Site());
        FGHSessionSnapshot Saved;
        Job->ReleasePlayer(Saved);
        if (!TestTrue(TEXT("离线先解除保护并停机"), !Mill->IsOperating() &&
            !AGHFieldStation::InUse(*World, MAX_int32) && Saved.Production.FindChecked(1).Station.Get() == Mill)) return false;
        Mill->Destroy();
        Job->RestorePlayer(MoveTemp(Saved));
        FGHSessionSnapshot Again;
        Job->ReleasePlayer(Again);
        Job->RestorePlayer(MoveTemp(Again));
        const auto Expected = bReady ? EGHOrder::Ready : EGHOrder::Refund;
        if (!TestTrue(TEXT("离线失厂重连两次只登记一次，保持工单阶段和编号"), !Site().Station &&
            J.Revision == Previous + 1 && J.FacilityChanged == J.Revision && Site().Order.Id == Id &&
            Site().Order.Stage == Expected && !Job->Work.Timers.Contains(Site().Id))) return false;
        Bag = Before;
        Delta = {};
        Delta[Brick] = 1;
        if (bReady && !TestTrue(TEXT("先占用成品容量"), Bag.PlanMaterials(Delta) == EChange::Success)) return false;
        TestTrue(TEXT("重连后满包拒绝保留工单"), RefusedIntact() && Site().Order.Stage == Expected);
        Bag.MaterialLimit = 3;
        TestTrue(TEXT("恢复容量后只交付一次原料或成品"),
            GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::Success &&
            GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::NotReady &&
            Bag.Quantity(Wood) == (bReady ? 0 : 1) && Bag.Quantity(Metal) == (bReady ? 2 : 3) &&
            Bag.Quantity(Brick) == (bReady ? 3 : 0));
    }
    // 再次交接后使用组件真实写入入口。两种退料都超限时至少要分两次清理。
    FGHSessionSnapshot Offline;
    Job->ReleasePlayer(Offline);
    Offline.Journal.Production.Places[1].Order.Stage = EGHOrder::Refund;
    auto* Inventory = NewObject<UGHInventoryComponent>(Owner);
    Inventory->RegisterComponent();
    Inventory->RestorePlayer({});
    FGHPlayerInventory Data;
    Inventory->ReleasePlayer(Data);
    auto& Saved = Data.Snapshot;
    FAmounts Held{};
    Held[Wood] = Saved.WoodLimit - 1;
    Held[Metal] = Saved.MaterialLimit - 1;
    Saved.Layout.Initialize(Held);
    Saved.Revision = Saved.Layout.Version = LastRegularVersion - 2;
    Inventory->RestorePlayer(MoveTemp(Data));
    Job->RestorePlayer(MoveTemp(Offline));
    const auto& Current = Inventory->GetSnapshot();
    const auto Original = Current;
    FText Error;
    Delta = {};
    Delta[Wood] = Delta[Metal] = 1;
    TestTrue(TEXT("只剩一次整理机会时不能同时占满两种退料容量"),
        !Inventory->ApplyMaterials(Delta, Current.Revision, Error) &&
        FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Current, &Original, 0));
    Delta[Wood] = 0;
    if (!TestTrue(TEXT("还能移走一堆时允许临时占用一种退料容量"),
        Inventory->ApplyMaterials(Delta, Current.Revision, Error) && Current.ChangesLeft() == 1)) return false;
    TestTrue(TEXT("调参也占用库存版本，只有能直接整单退款的新限额可用"),
        !GH::Debug::ValidateLimits(Current, J, Current.WoodLimit + 1, Current.MaterialLimit).IsEmpty() &&
        GH::Debug::ValidateLimits(Current, J, Current.WoodLimit, Current.MaterialLimit + 1).IsEmpty());
    const auto Blocked = Current;
    Inventory->ChangeInventory([&] { return Inventory->Snapshot.Layout.Sort(Current.Layout.Version); });
    auto Extra = Current;
    bool bCommitted = false;
    Delta = {};
    Delta[Brick] = 1;
    TestTrue(TEXT("只整理布局和直接写入都不能挤掉最后的清理机会"),
        !Inventory->ApplyMaterials(Delta, Current.Revision, Error) &&
        FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Current, &Blocked, 0));
    if (!TestTrue(TEXT("背包本身可放入砖块"), Extra.PlanMaterials(Delta) == EChange::Success)) return false;
    auto Stale = Extra;
    TestTrue(TEXT("旧请求和占用工单容量分别返回过期和交付受阻，均不提交"),
        Inventory->CommitSnapshot(MoveTemp(Stale), Current.Revision - 1, Current.Layout.Version,
            [&] { bCommitted = true; }) == EGHResult::Stale &&
        Inventory->CommitSnapshot(MoveTemp(Extra), Current.Revision, Current.Layout.Version,
            [&] { bCommitted = true; }) == EGHResult::DeliveryBlocked &&
        !bCommitted && FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Current, &Blocked, 0));
    Delta = {};
    Delta[Metal] = -1;
    if (!TestTrue(TEXT("可以用最后一次普通写入腾出容量"),
        Inventory->ApplyMaterials(Delta, Current.Revision, Error) && !Current.ChangesLeft())) return false;
    FGHInventoryReservation Settled;
    auto Refund = Site().Order;
    auto Received = Current;
    TestTrue(TEXT("真实库存和工单一次提交，失厂退料不会再次入包"),
        GH::Production::CollectOrder(Refund, Received) == EGHResult::Success &&
        Inventory->CommitSnapshot(MoveTemp(Received), Current.Revision, Current.Layout.Version,
            [&] { Job->CommitOrder(1, MoveTemp(Refund)); }, EGrant::Delivery, &Settled) == EGHResult::Success &&
        Current.Revision == MAX_int32 && Current.Layout.Version == MAX_int32 &&
        Current.Quantity(Wood) == Current.WoodLimit && Current.Quantity(Metal) == Current.MaterialLimit &&
        Site().Order.Stage == EGHOrder::Collected && GH::Production::CollectOrder(Site().Order, Bag) == EGHResult::NotReady);
    return true;
}
#endif
