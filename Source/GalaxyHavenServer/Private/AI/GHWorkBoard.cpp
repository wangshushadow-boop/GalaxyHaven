#include "AI/GHWorkBoard.h"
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
    bool IsLiveWorker(const AGHPlanetCharacter* Worker, const UWorld* World, int32 Life)
    {
        return IsValid(Worker) && Worker->GetWorld() == World && Worker->HasAuthority() &&
            !Worker->IsActorBeingDestroyed() && !Worker->GetController() &&
            Worker->Health() > 0 && Worker->Actions().Life() == Life;
    }
}

// 回执可能比工人或设施活得更久。失效的弱引用仍须指向当时的同一实例。
bool FWorkTicket::operator==(const FWorkTicket& Other) const
{
    return JobId == Other.JobId && Session.HasSameIndexAndSerialNumber(Other.Session) &&
        Worker.HasSameIndexAndSerialNumber(Other.Worker) && WorkerLife == Other.WorkerLife &&
        Station.HasSameIndexAndSerialNumber(Other.Station) && Scene.HasSameIndexAndSerialNumber(Other.Scene) &&
        Action == Other.Action && DefinitionId == Other.DefinitionId && PlaceId == Other.PlaceId && OrderId == Other.OrderId &&
        ExpiresAt == Other.ExpiresAt && Employer.HasSameIndexAndSerialNumber(Other.Employer) &&
        EmployerLife == Other.EmployerLife && EmployerControl == Other.EmployerControl &&
        Binding == Other.Binding && bDispatched == Other.bDispatched;
}

bool FWorkClaim::operator==(const FWorkClaim& Other) const
{
    return JobId == Other.JobId && Serial == Other.Serial && Worker.HasSameIndexAndSerialNumber(Other.Worker) &&
        WorkerLife == Other.WorkerLife && ExpiresAt == Other.ExpiresAt;
}

bool FGHWorkBoard::IsAuthorized(const FWorkTicket& Ticket) const
{
    const auto* Current = World.Get();
    const auto* State = Current ? Current->GetGameState<AGHGalaxyGameState>() : nullptr;
    auto* Station = Ticket.Station.Get();
    const auto* Session = Ticket.Session.Get();
    const auto* Employer = Ticket.Employer.Get();
    if (!State || Current->GetTimeSeconds() >= Ticket.ExpiresAt ||
        !Ticket.Scene.IsValid() || State->Planet().Scene() != Ticket.Scene.Get() || !Ticket.Scene->IsReady() ||
        Ticket.Scene->IsActorBeingDestroyed() || !Session || Session->BindingId() != Ticket.Binding ||
        GH::Players::FindOnlineSession(Employer, Current) != Session || !Employer->MatchesControl(Ticket.EmployerControl) ||
        Employer->Health() <= 0 || Employer->Actions().Life() != Ticket.EmployerLife ||
        !IsLiveWorker(Ticket.Worker.Get(), Current, Ticket.WorkerLife) ||
        !Station || Station->IsActorBeingDestroyed() || Station->GetWorld() != Current || !Station->Serves(*Session))
        return false;

    const auto& J = Session->State();
    if (Ticket.bDispatched && (!J.Production.Farm.bHired || !Station->InRange(*Employer) ||
        !GH::Home::Allowed(*Employer, EGHHomeRight::Manage))) return false;
    const auto* Place = J.Production.Find(Ticket.PlaceId);
    if (!Place || !IsValid(J.Camp) || Place->Order.Id != Ticket.OrderId ||
        GH::Production::OrderStation(J, Ticket.PlaceId) != Station) return false;
    if (Ticket.Action == EGHAction::Collect)
        return GH::Production::CanCollectOrder(Place->Order.Stage) && Ticket.DefinitionId == Place->Order.DefinitionId;
    return Ticket.Action == EGHAction::StartRecipe && !Place->bLost && GH::Production::IsOrderIdle(Place->Order.Stage);
}

TOptional<FWorkTicket> FGHWorkBoard::Authorize(UGHPlayerSession& Session, AGHPlanetCharacter& Worker,
    AGHFieldStation& Station, EGHAction Action, int32 DefinitionId, double LifetimeSeconds, int32 PlaceId,
    const FWorkSnapshot* Dispatch)
{
    auto* Current = World.Get();
    auto* State = Current ? Current->GetGameState<AGHGalaxyGameState>() : nullptr;
    if (!State || !IsValid(&Session) || !IsValid(&Worker) || !IsValid(&Station) || LastJob == MAX_uint64 ||
        DefinitionId <= 0 || !FMath::IsFinite(LifetimeSeconds) || LifetimeSeconds <= 0.) return {};

    const double Until = Current->GetTimeSeconds() + LifetimeSeconds;
    const auto& Production = Session.State().Production;
    // 营地可同时办理本地工单和多台已损毁设施的退料，后者必须明确原工位。
    const auto* Place = PlaceId != INDEX_NONE ? Production.Find(PlaceId) :
        Station.FloorId ? Production.Owned(Station) : Production.Find(0);
    const auto* PC = Cast<APlayerController>(Session.GetOwner());
    auto* Employer = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    if (!Place || !IsValid(Employer) || (Dispatch && (Place->Id || Action != EGHAction::StartRecipe ||
        Dispatch->OrderId != Place->Order.Id || Dispatch->OrderStage != Place->Order.Stage))) return {};
    FWorkTicket Ticket{LastJob + 1, &Session, &Worker, Worker.Actions().Life(), &Station,
        State->Planet().Scene(), Action, DefinitionId, Place->Order.Id, Until, Place->Id,
        Employer, Employer->Actions().Life(), Employer->ControlId(), Session.BindingId(), Dispatch != nullptr};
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
    return Job && Job->Work.Ticket == Ticket && !Job->Work.Claim.Serial && !Job->Receipt;
}

bool FGHWorkBoard::Revoke(UGHPlayerSession& Session, uint64 JobId)
{
    Sweep();
    auto* Job = Jobs.Find(JobId);
    if (!Job || Job->Work.Ticket.Session.Get() != &Session || Job->Receipt || Job->bExecuting) return false;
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
        Job->Work.Ticket.Session.Get() != &Session || Job->Work.Ticket.bDispatched || !IsValid(&Worker)) return {};
    auto Ticket = Job->Work.Ticket;
    Ticket.Worker = &Worker;
    Ticket.WorkerLife = Worker.Actions().Life();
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
    if (Ticket.Worker.Get() != &Worker || !IsAuthorized(Ticket)) return {};
    for (const auto& Pair : Jobs)
        if (!Pair.Value.Receipt && Pair.Value.Work.Claim.Worker.Get() == &Worker) return {};

    // 代工沿用雇主点击开工时的版本，不能在路上改用新背包或新报价。
    if (Ticket.bDispatched)
    {
        if (!FGHWorkSlots::Arrived(*Ticket.Station.Get(), Worker)) return {};
    }
    else
    {
        const auto& Session = *Ticket.Session.Get();
        const auto* Inventory = UGHInventoryComponent::ForPlayer(*Ticket.Employer.Get());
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
    Job->Work.Claim = {JobId, ++LastClaim, &Worker, Ticket.WorkerLife, Until};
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
    if (!Job || Job->Work.Claim != Claim || Job->Slot || !IsAuthorized(Job->Work.Ticket))
    {
        if (Slot) Slots.Release(*Slot);
        return false;
    }
    if (!Slot) Job->Work.Claim = {};
    else Job->Slot = Slot;
    return Slot.IsSet();
}

void FGHWorkBoard::FreeSlot(FJob& Job)
{
    if (!Job.Slot) return;
    const auto Handle = *Job.Slot;
    Job.Slot.Reset();
    Slots.Release(Handle);
}

bool FGHWorkBoard::Release(const FWorkClaim& Claim)
{
    Sweep();
    auto* Job = Jobs.Find(Claim.JobId);
    if (!Job || !Claim.Serial || Job->Work.Claim != Claim || Job->Receipt || Job->bExecuting) return false;
    Job->Work.Claim = {};
    FreeSlot(*Job);
    return true;
}

TOptional<EGHResult> FGHWorkBoard::BeginSubmission(const FWorkTicket& Ticket, const FWorkSnapshot& Snapshot,
    const FWorkClaim& Claim)
{
    Sweep();
    auto* Job = Jobs.Find(Ticket.JobId);
    // 同号不同内容不能夺走真正持有者的工位，也不能读取之前的回执。
    if (!Job || !Claim.Serial || !Ticket.Session.IsValid() || Ticket.Session->BindingId() != Ticket.Binding ||
        Job->Work.Ticket != Ticket || Job->Work.Claim != Claim ||
        Job->Work.Snapshot != Snapshot) return EGHResult::Stale;
    if (Job->Receipt) return *Job->Receipt;
    if (Job->bExecuting) return EGHResult::Busy;
    // Sweep 释放其他工位时会同步派发事件，解引用前再确认本次授权仍有效。
    if (!IsAuthorized(Ticket) || !Job->Slot || !Slots.IsOccupied(*Job->Slot, *Ticket.Station.Get(), *Claim.Worker.Get()))
    {
        Release(Claim);
        return EGHResult::Stale;
    }
    // 视线复核和库存提交都可能触发同步回调。先占有执行权，阻止重复提交或转交此票。
    Job->bExecuting = true;
    if (Ticket.bDispatched && (!Ticket.Station->InReach(*Ticket.Employer.Get()) || !IsAuthorized(Ticket) ||
        !FGHWorkSlots::Arrived(*Ticket.Station.Get(), *Claim.Worker.Get())))
    {
        FinishSubmission(Ticket.JobId, EGHResult::Stale);
        return EGHResult::Stale;
    }
    return {};
}

void FGHWorkBoard::FinishSubmission(uint64 JobId, EGHResult Result)
{
    // 提交中的同步回调可能新建工单或重置场景，不能沿用先前的容器指针。
    if (auto* Completed = Jobs.Find(JobId))
    {
        Completed->Receipt = Result;
        Completed->bExecuting = false;
        FreeSlot(*Completed);
    }
}

void FGHWorkBoard::Sweep()
{
    if (Jobs.IsEmpty() || !World.IsValid()) return;
    const double Now = World->GetTimeSeconds();
    TArray<FSmartObjectClaimHandle, TInlineAllocator<4>> Released;
    for (auto It = Jobs.CreateIterator(); It; ++It)
    {
        auto& Job = It.Value();
        if (Job.bExecuting) continue;
        const auto& Ticket = Job.Work.Ticket;
        // 已完成的任务保留原回执，不用新工单阶段重判已完成的操作。
        const bool bExpired = Job.Receipt ?
            Now >= Ticket.ExpiresAt || !GH::Players::IsOnlineSession(Ticket.Session.Get(), World.Get()) ||
                Ticket.Session->BindingId() != Ticket.Binding :
            !IsAuthorized(Ticket);
        if (bExpired)
        {
            if (Job.Slot) Released.Add(*Job.Slot);
            It.RemoveCurrent();
        }
        else if (!Job.Receipt && Job.Work.Claim.Serial && Now >= Job.Work.Claim.ExpiresAt)
        {
            Job.Work.Claim = {};
            if (Job.Slot) Released.Add(*Job.Slot);
            Job.Slot.Reset();
        }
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
