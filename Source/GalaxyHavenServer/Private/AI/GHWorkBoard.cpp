#include "AI/GHWorkBoard.h"
#include "Components/CapsuleComponent.h"
#include "Data/GHOfferCatalog.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Home/GHHome.h"
#include "GameFramework/PlayerController.h"
#include "Players/GHPlayerSession.h"
#include "Journey/GHJourneyPlans.h"
#include "Inventory/GHInventoryComponent.h"
#include "Facility/GHFieldStation.h"
#include "Production/GHProductionPlans.h"
#include "Players/GHOnlineSession.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "SmartObjectSubsystem.h"
#include "TimerManager.h"

namespace
{
    bool IsLiveWorker(const AGHPlanetCharacter* Worker, const UWorld* World, const FGHActionEpoch& Epoch)
    {
        return IsValid(Worker) && Worker->GetWorld() == World && Worker->HasAuthority() &&
            !Worker->IsActorBeingDestroyed() && !Worker->GetController() &&
            Worker->Health() > 0 && FGHActionEpoch(*Worker) == Epoch;
    }
}

// 回执可能比工人或设施活得更久。失效的弱引用仍须指向当时的同一实例。
bool FWorkTicket::operator==(const FWorkTicket& Other) const
{
    return JobId == Other.JobId && Employer == Other.Employer &&
        Worker.HasSameIndexAndSerialNumber(Other.Worker) && WorkerEpoch == Other.WorkerEpoch &&
        Station.HasSameIndexAndSerialNumber(Other.Station) && Scene.HasSameIndexAndSerialNumber(Other.Scene) &&
        Action == Other.Action && DefinitionId == Other.DefinitionId && PlaceId == Other.PlaceId && OrderId == Other.OrderId &&
        ExpiresAt == Other.ExpiresAt && bDispatched == Other.bDispatched;
}

bool FWorkClaim::operator==(const FWorkClaim& Other) const
{
    return JobId == Other.JobId && Serial == Other.Serial && Worker.HasSameIndexAndSerialNumber(Other.Worker) &&
        WorkerLife == Other.WorkerLife && ExpiresAt == Other.ExpiresAt;
}

FGHWorkBoard* FGHWorkBoard::Find(UWorld* World)
{
    if (!World || World->GetNetMode() != NM_DedicatedServer) return nullptr;
    auto* System = World->GetSubsystem<UGHWorkSubsystem>();
    return System ? &System->Board() : nullptr;
}

bool FGHWorkBoard::IsAuthorized(const FWorkTicket& Ticket) const
{
    const auto* Current = World.Get();
    const auto* State = Current ? Current->GetGameState<AGHGalaxyGameState>() : nullptr;
    auto* Station = Ticket.Station.Get();
    const auto* Session = Ticket.Employer.Session.Get();
    const auto* Employer = GH::Home::AuthorizedPlayer(Ticket.Employer, EGHHomeRight::Manage);
    if (!State || Current->GetTimeSeconds() >= Ticket.ExpiresAt ||
        !Ticket.Scene.IsValid() || State->Planet().Scene() != Ticket.Scene.Get() || !Ticket.Scene->IsReady() ||
        Ticket.Scene->IsActorBeingDestroyed() || !Employer || Employer->Health() <= 0 ||
        GH::Players::FindOnlineSession(Employer, Current) != Session ||
        !IsLiveWorker(Ticket.Worker.Get(), Current, Ticket.WorkerEpoch) ||
        !Station || Station->IsActorBeingDestroyed() || Station->GetWorld() != Current ||
        !Station->IsAreaActive() || !Station->Serves(*Session))
        return false;

    const auto& J = Session->State();
    if (Ticket.bDispatched && (!J.Production.Farm.bHired || !Station->InRange(*Employer))) return false;
    const auto* Place = J.Production.Find(Ticket.PlaceId);
    if (!Place || !IsValid(J.Camp) || Place->Order.Id != Ticket.OrderId ||
        GH::Production::OrderStation(J, Ticket.PlaceId) != Station) return false;
    if (Ticket.Action == EGHAction::Collect)
        return GH::Production::CanCollectOrder(Place->Order.Stage) && Ticket.DefinitionId == Place->Order.DefinitionId;
    return Ticket.Action == EGHAction::StartRecipe && !Place->bLost && GH::Production::IsOrderIdle(Place->Order.Stage);
}

TOptional<FWorkTicket> FGHWorkBoard::Authorize(const FGHActorAuthority& Employer, AGHPlanetCharacter& Worker,
    AGHFieldStation& Station, EGHAction Action, int32 DefinitionId, double LifetimeSeconds, int32 PlaceId,
    const FWorkSnapshot* Dispatch)
{
    auto* Current = World.Get();
    auto* State = Current ? Current->GetGameState<AGHGalaxyGameState>() : nullptr;
    const auto* Session = Employer.BoundSession();
    if (!State || !Session || !IsValid(&Worker) || !IsValid(&Station) || LastJob == MAX_uint64 ||
        DefinitionId <= 0 || !FMath::IsFinite(LifetimeSeconds) || LifetimeSeconds <= 0.) return {};

    const double Until = Current->GetTimeSeconds() + LifetimeSeconds;
    const auto& Production = Session->State().Production;
    // 营地可同时办理本地工单和多台已损毁设施的退料，后者必须明确原工位。
    const auto* Place = PlaceId != INDEX_NONE ? Production.Find(PlaceId) :
        Station.FloorId ? Production.Owned(Station) : Production.Find(0);
    if (!Place || (Dispatch && (Place->Id || Action != EGHAction::StartRecipe ||
        Dispatch->OrderId != Place->Order.Id || Dispatch->OrderStage != Place->Order.Stage))) return {};
    FWorkTicket Ticket{LastJob + 1, Employer, &Worker, FGHActionEpoch(Worker), &Station,
        State->Planet().Scene(), Action, DefinitionId, Place->Order.Id, Until, Place->Id, Dispatch != nullptr};
    if (!FMath::IsFinite(Until) || !IsAuthorized(Ticket)) return {};
    if (Action == EGHAction::StartRecipe)
    {
        const auto Selection = GH::Journey::SelectDefinition(*State, Action, DefinitionId);
        if (!Selection.Line || Selection.Result != EGHResult::Success ||
            !Station.SupportsRecipe(Selection.Line->FacilityId)) return {};
    }
    if (Station.FloorId && !Station.HasSupport()) return {};
    auto& Work = Jobs.Add(++LastJob).Work;
    Work.Ticket = Ticket;
    if (Dispatch) Work.Snapshot = *Dispatch;
    if (Jobs.Num() == 1) ActivityChanged.ExecuteIfBound();
    return Ticket;
}

bool FGHWorkBoard::IsApproaching(const FWorkTicket& Ticket) const
{
    const auto* Job = Jobs.Find(Ticket.JobId);
    return Job && Job->Work.Ticket == Ticket && !Job->Work.Claim.Serial && !Job->Receipt && IsAuthorized(Ticket);
}

// 同台工人接近时按派工顺序让路，避免两个胶囊在到站半径外互相顶住。让路不占工位。
bool FGHWorkBoard::ShouldYield(const FWorkTicket& Ticket) const
{
    const auto* Worker = Ticket.Worker.Get();
    if (!Worker || Jobs.Num() < 2) return false;
    const double Clearance = 5. * Worker->GetCapsuleComponent()->GetScaledCapsuleRadius();
    for (const auto& Pair : Jobs)
    {
        const auto& Prior = Pair.Value.Work.Ticket;
        if (Pair.Value.Receipt || !Prior.bDispatched || Prior.JobId >= Ticket.JobId || Prior.Station != Ticket.Station)
            continue;
        const auto* Other = Prior.Worker.Get();
        if (Other && FVector::DistSquared(Other->GetActorLocation(), Worker->GetActorLocation()) <= FMath::Square(Clearance) &&
            IsAuthorized(Prior)) return true;
    }
    return false;
}

bool FGHWorkBoard::Revoke(UGHPlayerSession& Session, uint64 JobId)
{
    Sweep();
    auto* Job = Jobs.Find(JobId);
    if (!Job || Job->Work.Ticket.Employer.BoundSession() != &Session || Job->Receipt || Job->bExecuting) return false;
    const auto Slot = Job->Slot;
    Jobs.Remove(JobId);
    if (Slot) Slots.Release(*Slot);
    if (Jobs.IsEmpty()) Reset();
    return true;
}

TOptional<FWorkTicket> FGHWorkBoard::Reassign(UGHPlayerSession& Session, uint64 JobId, AGHPlanetCharacter& Worker)
{
    Sweep();
    auto* Job = Jobs.Find(JobId);
    if (!Job || Job->Receipt || Job->bExecuting || Job->Work.Claim.Serial ||
        Job->Work.Ticket.Employer.BoundSession() != &Session || Job->Work.Ticket.bDispatched || !IsValid(&Worker)) return {};
    auto Ticket = Job->Work.Ticket;
    Ticket.Worker = &Worker;
    Ticket.WorkerEpoch = FGHActionEpoch(Worker);
    if (!IsAuthorized(Ticket)) return {};
    Job->Work.Ticket = Ticket;
    return Ticket;
}

TOptional<FWorkAssignment> FGHWorkBoard::TryClaim(uint64 JobId, AGHPlanetCharacter& Worker)
{
    Sweep();
    auto* Job = Jobs.Find(JobId);
    if (!Job || Job->Receipt || Job->bExecuting || Job->Work.Claim.Serial || LastClaim == MAX_uint64) return {};
    const auto& Ticket = Job->Work.Ticket;
    if (Ticket.Worker.Get() != &Worker || !IsAuthorized(Ticket) || !Ticket.Station->InRange(Worker)) return {};
    for (const auto& Pair : Jobs)
        if (!Pair.Value.Receipt && Pair.Value.Work.Claim.Worker.Get() == &Worker) return {};

    // 代工沿用雇主点击开工时的版本，不能在路上改用新背包或新报价。
    if (Ticket.bDispatched)
    {
        if (!FGHWorkSlots::Arrived(*Ticket.Station.Get(), Worker)) return {};
    }
    else
    {
        const auto& Session = *Ticket.Employer.Session.Get();
        const auto* Inventory = UGHInventoryComponent::ForPlayer(*Ticket.Employer.Actor.Source.Get());
        if (!Inventory) return {};
        const auto& Bag = Inventory->GetSnapshot();
        const auto& J = Session.State();
        const auto* Place = J.Production.Find(Ticket.PlaceId);
        if (!Place) return {};
        FWorkSnapshot Snapshot{J.Revision, Bag.Revision, Bag.Layout.Version, Place->Order.Id, Place->Order.Stage};
        if (Ticket.Action == EGHAction::StartRecipe)
        {
            const auto& Game = *World->GetGameState<AGHGalaxyGameState>();
            const auto Selection = GH::Journey::SelectDefinition(Game, Ticket.Action, Ticket.DefinitionId);
            if (Selection.Result != EGHResult::Success) return {};
            Snapshot.CatalogVersion = Selection.Version;
            Snapshot.PriceVersion = GH::Offers::QuoteVersion(Ticket.Action, World.Get(), Selection.Version);
        }
        Job->Work.Snapshot = Snapshot;
    }
    // 等工位的短期认领不得跨过授权截止时刻。
    const double Until = FMath::Min(Ticket.ExpiresAt, World->GetTimeSeconds() + 5.);
    Job->Work.Claim = {JobId, ++LastClaim, &Worker, Ticket.WorkerEpoch.Life, Until};
    return Job->Work;
}

bool FGHWorkBoard::TryOccupy(const FWorkClaim& Claim)
{
    Sweep();
    auto* Job = Jobs.Find(Claim.JobId);
    if (!Job || !Claim.Serial || Job->Work.Claim != Claim || Job->Receipt || Job->bExecuting || Job->Slot ||
        !IsAuthorized(Job->Work.Ticket)) return false;
    auto& Station = *Job->Work.Ticket.Station.Get();
    auto& Worker = *Claim.Worker.Get();
    TOptional<FSmartObjectClaimHandle> Slot;
    if (Worker.Actions().Allows(EGHMotion::Interact))
        Slot = Slots.TryOccupy(Station, Worker);
    // UE 会同步派发占位事件。返回时重新找认领，避免回调撤权后仍持有工位。
    Job = Jobs.Find(Claim.JobId);
    if (Job && Job->Work.Claim == Claim && !Job->Slot && !Job->Receipt && !Job->bExecuting)
    {
        Job->Slot = Slot;
        if (Slot && IsAuthorized(Job->Work.Ticket) && ClaimCurrent(*Job) &&
            Station.InRange(Worker) && Worker.Actions().Allows(EGHMotion::Interact)) return true;
        Job->Work.Claim = {};
        Job->Slot.Reset();
    }
    if (Slot) Slots.Release(*Slot);
    return false;
}

bool FGHWorkBoard::Release(const FWorkClaim& Claim)
{
    Sweep();
    auto* Job = Jobs.Find(Claim.JobId);
    if (!Job || !Claim.Serial || Job->Work.Claim != Claim || Job->Receipt || Job->bExecuting) return false;
    const auto Slot = Job->Slot;
    Job->Work.Claim = {};
    Job->Slot.Reset();
    if (Slot) Slots.Release(*Slot);
    return true;
}

// 在工作票有效的前提下，派出的农工必须留在工位，UE 也必须仍承认本次占用。
bool FGHWorkBoard::ClaimCurrent(const FJob& Job) const
{
    const auto& Ticket = Job.Work.Ticket;
    const auto& Station = *Ticket.Station.Get();
    const auto& Worker = *Ticket.Worker.Get();
    return World->GetTimeSeconds() < Job.Work.Claim.ExpiresAt &&
        (!Ticket.bDispatched || FGHWorkSlots::Arrived(Station, Worker)) &&
        (!Job.Slot || Slots.IsOccupied(*Job.Slot, Station, Worker));
}

bool FGHWorkBoard::IsExecuting(const FWorkTicket& Ticket) const
{
    const auto* Job = Jobs.Find(Ticket.JobId);
    return Job && Job->bExecuting && Job->Work.Ticket == Ticket && Job->Slot && IsAuthorized(Ticket) && ClaimCurrent(*Job);
}

EGHResult FGHWorkBoard::Submit(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot, const FWorkClaim& Claim,
    TFunctionRef<EGHResult()> Execute)
{
    Sweep();
    auto* Job = Jobs.Find(Ticket.JobId);
    // 同号不同内容不能夺走真正持有者的工位，也不能读取之前的回执。
    if (!Job || !Claim.Serial || !Ticket.Employer.BoundSession() || Job->Work.Ticket != Ticket ||
        Job->Work.Claim != Claim || Job->Work.Snapshot != Snapshot) return EGHResult::Stale;
    if (Job->Receipt)
        return GH::Players::IsOnlineSession(Ticket.Employer.BoundSession(), World.Get()) ? *Job->Receipt : EGHResult::Stale;
    if (Job->bExecuting) return EGHResult::Busy;
    // Sweep 释放其他工位时会同步派发事件，解引用前再确认本次授权仍有效。
    if (!Job->Slot || !IsAuthorized(Ticket) || !ClaimCurrent(*Job))
    {
        Release(Claim);
        return EGHResult::Stale;
    }
    // 视线复核和库存提交都可能触发同步回调。先占有执行权，阻止重复提交或转交此票。
    const uint64 ThroughJob = LastJob;
    Job->bExecuting = true;
    const bool bReady = !Ticket.bDispatched || (Ticket.Station->InReach(*Ticket.Employer.Actor.Source.Get()) && IsExecuting(Ticket));
    const auto Result = bReady ? Execute() : EGHResult::Stale;

    // 提交中的同步回调可能新建工单或重置场景，不能沿用先前的容器指针。
    if (auto* Completed = Jobs.Find(Ticket.JobId))
    {
        Completed->Receipt = Result;
        Completed->bExecuting = false;
        // 先清退同台竞争者，再归还交互位。提交回调中新发的票与已有回执不受影响。
        Sweep(Result == EGHResult::Success && Ticket.Action == EGHAction::StartRecipe ? Ticket.Station.Get() : nullptr,
            ThroughJob);
    }
    return Result;
}

void FGHWorkBoard::Sweep(const AGHFieldStation* StartedAt, uint64 ThroughJob)
{
    if (Jobs.IsEmpty() || !World.IsValid()) return;
    const double Now = World->GetTimeSeconds();
    TArray<FSmartObjectClaimHandle, TInlineAllocator<4>> Released;
    for (auto It = Jobs.CreateIterator(); It; ++It)
    {
        auto& Job = It.Value();
        if (Job.bExecuting) continue;
        const auto& Ticket = Job.Work.Ticket;
        // 换控期间可能暂时没有角色。已提交回执随原绑定保留，读取时再验在线身份。
        const bool bLost = StartedAt && Ticket.JobId <= ThroughJob && Ticket.Station.Get() == StartedAt &&
            Ticket.Action == EGHAction::StartRecipe;
        const bool bRemove = Job.Receipt ? Now >= Ticket.ExpiresAt || !Ticket.Employer.BoundSession() :
            bLost || !IsAuthorized(Ticket);
        if (!Job.Receipt && !bRemove)
        {
            if (!Job.Work.Claim.Serial || ClaimCurrent(Job)) continue;
            Job.Work.Claim = {};
        }
        if (Job.Slot) Released.Add(*Job.Slot);
        Job.Slot.Reset();
        if (bRemove) It.RemoveCurrent();
    }
    // 释放事件可能触发新的工作请求，遍历完成后才能通知 UE。
    for (const auto& Handle : Released) Slots.Release(Handle);
    if (Jobs.IsEmpty()) Reset();
}

void FGHWorkBoard::Reset()
{
    Jobs.Reset();
    ActivityChanged.ExecuteIfBound();
    // 工位表持有全部占位句柄，销毁组件前统一归还。
    Slots.Reset();
    // 同一世界重开场景也不重用旧任务号和认领序号。
}

void UGHWorkSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (IsRunningDedicatedServer()) Collection.InitializeDependency<USmartObjectSubsystem>();
}

void UGHWorkSubsystem::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() != NM_DedicatedServer) return;
    Work.World = &World;
    Work.ActivityChanged.BindUObject(this, &ThisClass::UpdateActivity);
}

void UGHWorkSubsystem::UpdateActivity()
{
    auto* World = GetWorld();
    if (!World) return;
    // 第一张有效授权启动维护，最后一张授权或回执清除后停止。工单计时器仍归玩家会话持有。
    if (Work.Jobs.IsEmpty())
    {
        if (DestroyHandle.IsValid()) World->RemoveOnActorDestroyedHandler(DestroyHandle);
        DestroyHandle.Reset();
        World->GetTimerManager().ClearTimer(CleanupTimer);
    }
    else if (!DestroyHandle.IsValid())
    {
        DestroyHandle = World->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateUObject(this, &ThisClass::ActorDestroyed));
        World->GetTimerManager().SetTimer(CleanupTimer, this, &ThisClass::Sweep, .25f, true);
    }
}

void UGHWorkSubsystem::ActorDestroyed(AActor* Actor)
{
    if (Actor->IsA<AGHHomeScene>())
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || !State->Planet().Scene() || State->Planet().Scene() == Actor) Work.Reset();
        return;
    }
    auto* Station = Cast<AGHFieldStation>(Actor);
    if (Station || Actor->IsA<AGHPlanetCharacter>() || Actor->IsA<APlayerController>()) Work.Sweep();
    if (Station) Work.Slots.Unregister(*Station);
}

void UGHWorkSubsystem::Sweep()
{
    Work.Sweep();
}

void UGHWorkSubsystem::Deinitialize()
{
    // 先关闭新授权入口，释放工位时的同步回调不能在卸载中的世界创建任务。
    Work.World.Reset();
    Work.Reset();
    Work.ActivityChanged.Unbind();
    Super::Deinitialize();
}
