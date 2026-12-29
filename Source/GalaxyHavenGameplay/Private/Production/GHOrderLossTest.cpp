#include "Players/GHPlayerSession.h"
#include "Facility/GHFieldStation.h"
#include "Inventory/GHInventoryComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHBusinessValidation.h"
#include "Production/GHProductionPlans.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "TimerManager.h"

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
    Last.Mill = Mill;
    TestFalse(TEXT("个人设施还需为失厂留一次写入"), Last.CanAdvance(EGHAction::StartRecipe));
    Last.Mill = nullptr;
    Last.Order.Stage = EGHOrder::Ready;
    Last.Revision = MAX_int32 - 1;
    TestTrue(TEXT("待领时采集和击败结算不能消耗最后一个版本"),
        !Last.CanAdvance(EGHAction::Harvest) && !Last.CanAdvance() && Last.CanAdvance(EGHAction::Collect));
    TestFalse(TEXT("方材加工不能占用工单领取的日志版本"), Last.CanAdvance(EGHAction::StockCraft));
    auto* Job = NewObject<UGHPlayerSession>(Owner);
    Job->RegisterComponent();
    Job->RestorePlayer({});
    auto& J = Job->Journal;
    Mill->SetMillFloor(*Job, MAX_int32,8091,{MAX_int32,MAX_int32-1});
    J.Order.Id = 7;
    J.Mill = Mill;
    J.Order.Stage = EGHOrder::Running;
    J.Order.DurationMs = 2000;
    J.Order.DefinitionId = 2097;
    J.Order.FacilityId = Mill->FacilityId;
    J.Order.Inputs.Init(0, GH::Inventory::MaterialCount());
    J.Order.Outputs.Init(0, GH::Inventory::MaterialCount());
    J.Order.Inputs[Wood] = 1;
    J.Order.Inputs[Metal] = 1;
    J.Order.Outputs[Brick] = 2;
    Job->StartProduction();
    TestTrue(TEXT("加工保护整个安装面"), Mill->IsOperating() &&
        AGHFieldStation::InUse(*World,MAX_int32) && AGHFieldStation::InUse(*World,MAX_int32-1));
    Job->SetOperating(false);
    J.Order.Stage = EGHOrder::Ready;
    TestTrue(TEXT("停机待领仍占用安装面"), !Mill->IsOperating() && AGHFieldStation::InUse(*World,MAX_int32));
    J.Order.Stage = EGHOrder::Collected;
    Job->StartProduction();
    TestFalse(TEXT("领取后解除保护"), AGHFieldStation::InUse(*World,MAX_int32-1));
    J.Order.Stage = EGHOrder::Running;
    Job->StartProduction();
    // 安装平台已不存在，设施轮询前到达完工时间。旧计时器重入也只能退料一次。
    Job->FinishProduction();
    Job->FinishProduction();
    TestTrue(TEXT("加工中失去平台仅退原料"), J.Order.Stage == EGHOrder::Refund &&
        !J.Mill && !AGHFieldStation::InUse(*World,MAX_int32-1) && J.Order.Id == 7 && J.Revision == 2 &&
        J.Order.FacilityId == 8091 && J.Order.Consumed(Wood) == 1 && J.Order.Consumed(Metal) == 1);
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
        return GH::Production::CollectOrder(J.Order, Bag) == EGHResult::NoRoom &&
            Bag.Revision == Old.Revision && Bag.Layout.Version == Old.Layout.Version &&
            Bag.Layout.NextInstance == Old.Layout.NextInstance && Bag.Layout.Slots == Old.Layout.Slots;
    };
    const auto Before = Bag;
    TestTrue(TEXT("金属装不下时不提前退木材，工单可重领"), RefusedIntact() && J.Order.Stage == EGHOrder::Refund);
    Bag.MaterialLimit = 3;
    Bag.Revision = Bag.Layout.Version = LastRegularVersion;
    FAmounts Delta{};
    Delta[Wood] = 1;
    TestTrue(TEXT("普通入包不能占用交付预留版本"), Bag.PlanMaterials(Delta) == EChange::Exhausted &&
        Bag.Layout.Slots == Before.Layout.Slots && Bag.Layout.NextInstance == Before.Layout.NextInstance &&
        Bag.Revision == LastRegularVersion && Bag.Layout.Version == LastRegularVersion);
    TestTrue(TEXT("腾出空间后一次退齐原料，不发成品"),
        GH::Production::CollectOrder(J.Order, Bag) == EGHResult::Success &&
        Bag.Revision == MAX_int32 && Bag.Layout.Version == MAX_int32 &&
        Bag.Quantity(Wood) == 1 && Bag.Quantity(Metal) == 3 && Bag.Quantity(Brick) == 0);
    J.Order.Id = 8;
    J.Mill = Mill;
    J.Order.Stage = EGHOrder::Running;
    Job->StartProduction();
    Job->SetOperating(false);
    J.Order.Stage = EGHOrder::Ready;
    // 已完工时由设施真实轮询发现支撑丢失。随后到达的旧完成回调不能覆盖工单。
    Mill->Tick(.1f);
    Job->FinishProduction();
    TestTrue(TEXT("完工后保留原工单和成品"), J.Order.Stage == EGHOrder::Ready && J.Order.Id == 8 &&
        !J.Mill && !AGHFieldStation::InUse(*World,MAX_int32-1) && !IsValid(Mill) && J.Order.Produced(Brick) == 2 && J.Revision == 3);
    Bag = Before;
    Delta = {};
    Delta[Brick] = 1;
    if (!TestTrue(TEXT("失厂后成品容量不足，保留整单"), Bag.PlanMaterials(Delta) == EChange::Success &&
        RefusedIntact() && J.Order.Stage == EGHOrder::Ready && J.Order.Produced(Brick) == 2)) return false;
    Delta[Brick] = -1;
    if (!TestTrue(TEXT("移走已有砖块腾出容量"), Bag.PlanMaterials(Delta) == EChange::Success)) return false;
    const int32 Revision = Bag.Revision;
    const int32 Version = Bag.Layout.Version;
    TestTrue(TEXT("完工后失厂只按快照发成品，不退原料"),
        GH::Production::CollectOrder(J.Order, Bag) == EGHResult::Success && Bag.Revision == Revision + 1 &&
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
        J.Mill = Mill;
        J.Order.Stage = EGHOrder::Running;
        const int32 Id = ++J.Order.Id;
        Job->StartProduction();
        const int32 Started = J.Revision;
        const int32 Facility = J.FacilityChanged;
        Other->Destroy();
        if (!TestTrue(TEXT("同定义的其他实例销毁不影响工单"), !IsValid(Other) && J.Mill == Mill &&
            J.Revision == Started && J.FacilityChanged == Facility && J.Order.Stage == EGHOrder::Running &&
            Mill->IsOperating() && AGHFieldStation::InUse(*World, MAX_int32 - 1))) return false;
        if (bReadyFirst)
        {
            // 本夹具没有真实平台，用原完工规则准备拆除前的待领状态。
            World->GetTimerManager().ClearTimer(Job->ProductionTimer);
            Job->SetOperating(false);
            J.Order.Stage = GH::Production::FinishOrder(J.Order.Stage, true);
            ++J.Revision;
            if (!TestTrue(TEXT("完工停机后仍保护台面"), J.Order.Stage == EGHOrder::Ready &&
                !Mill->IsOperating() && AGHFieldStation::InUse(*World, MAX_int32 - 1))) return false;
        }
        const int32 BeforeDestroy = J.Revision;
        Mill->Destroy();
        const auto Expected = bReadyFirst ? EGHOrder::Ready : EGHOrder::Refund;
        if (!TestTrue(TEXT("主动拆除同步解绑并仅发布一次失厂"), !IsValid(Mill) && !J.Mill &&
            J.Order.Stage == Expected && J.Revision == BeforeDestroy + 1 && J.FacilityChanged == J.Revision &&
            !World->GetTimerManager().IsTimerActive(Job->ProductionTimer) &&
            !AGHFieldStation::InUse(*World, MAX_int32) && !AGHFieldStation::InUse(*World, MAX_int32 - 1))) return false;
        Job->FinishProduction();
        Job->FinishProduction();
        TestTrue(TEXT("迟到完工不重复升版、不覆盖快照"), J.Revision == BeforeDestroy + 1 &&
            J.Order.Id == Id && J.Order.FacilityId == 8091 && J.Order.Stage == Expected &&
            J.Order.Consumed(Wood) == 1 && J.Order.Consumed(Metal) == 1 && J.Order.Produced(Brick) == 2);
        Bag = Before;
        Bag.MaterialLimit = 3;
        TestTrue(TEXT("拆除后按先后顺序只发一次原料或成品"),
            GH::Production::CollectOrder(J.Order, Bag) == EGHResult::Success &&
            GH::Production::CollectOrder(J.Order, Bag) == EGHResult::NotReady && Bag.Revision == Before.Revision + 1 &&
            Bag.Quantity(Wood) == (bReadyFirst ? 0 : 1) && Bag.Quantity(Metal) == (bReadyFirst ? 2 : 3) &&
            Bag.Quantity(Brick) == (bReadyFirst ? 2 : 0));
    }
    // 同一工单离线时释放设施，在重连时根据失厂前的阶段恢复。再次交接不应再次升版。
    for (const bool bReady : {false, true})
    {
        Mill = World->SpawnActor<AGHFieldStation>();
        if (!TestNotNull(TEXT("创建离线工单设施"), Mill)) return false;
        Mill->SetMillFloor(*Job, MAX_int32, 8091, {MAX_int32});
        J.Mill = Mill;
        J.Order.Stage = bReady ? EGHOrder::Ready : EGHOrder::Running;
        const int32 Id = ++J.Order.Id;
        const int32 Previous = J.Revision;
        Job->StartProduction();
        FGHSessionSnapshot Saved;
        Job->ReleasePlayer(Saved);
        if (!TestTrue(TEXT("离线先解除保护并停机"), !Mill->IsOperating() &&
            !AGHFieldStation::InUse(*World, MAX_int32) && Saved.Mill.Get() == Mill)) return false;
        Mill->Destroy();
        Job->RestorePlayer(MoveTemp(Saved));
        FGHSessionSnapshot Again;
        Job->ReleasePlayer(Again);
        Job->RestorePlayer(MoveTemp(Again));
        const auto Expected = bReady ? EGHOrder::Ready : EGHOrder::Refund;
        if (!TestTrue(TEXT("离线失厂重连两次只登记一次，保持工单阶段和编号"), !J.Mill &&
            J.Revision == Previous + 1 && J.FacilityChanged == J.Revision && J.Order.Id == Id &&
            J.Order.Stage == Expected && !World->GetTimerManager().IsTimerActive(Job->ProductionTimer))) return false;
        Bag = Before;
        Delta = {};
        Delta[Brick] = 1;
        if (bReady && !TestTrue(TEXT("先占用成品容量"), Bag.PlanMaterials(Delta) == EChange::Success)) return false;
        TestTrue(TEXT("重连后满包拒绝保留工单"), RefusedIntact() && J.Order.Stage == Expected);
        Bag.MaterialLimit = 3;
        TestTrue(TEXT("恢复容量后只交付一次原料或成品"),
            GH::Production::CollectOrder(J.Order, Bag) == EGHResult::Success &&
            GH::Production::CollectOrder(J.Order, Bag) == EGHResult::NotReady &&
            Bag.Quantity(Wood) == (bReady ? 0 : 1) && Bag.Quantity(Metal) == (bReady ? 2 : 3) &&
            Bag.Quantity(Brick) == (bReady ? 3 : 0));
    }
    // 再次交接后使用组件真实写入入口。两种退料都超限时至少要分两次清理。
    FGHSessionSnapshot Offline;
    Job->ReleasePlayer(Offline);
    Offline.Journal.Order.Stage = EGHOrder::Refund;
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
    Inventory->ServerSort(Current.Layout.Version);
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
    auto Refund = J.Order;
    auto Received = Current;
    TestTrue(TEXT("真实库存和工单一次提交，失厂退料不会再次入包"),
        GH::Production::CollectOrder(Refund, Received) == EGHResult::Success &&
        Inventory->CommitSnapshot(MoveTemp(Received), Current.Revision, Current.Layout.Version,
            [&] { Job->CommitOrder(MoveTemp(Refund)); }, EGrant::Delivery) == EGHResult::Success &&
        Current.Revision == MAX_int32 && Current.Layout.Version == MAX_int32 &&
        Current.Quantity(Wood) == Current.WoodLimit && Current.Quantity(Metal) == Current.MaterialLimit &&
        J.Order.Stage == EGHOrder::Collected && GH::Production::CollectOrder(J.Order, Bag) == EGHResult::NotReady);
    return true;
}
#endif
