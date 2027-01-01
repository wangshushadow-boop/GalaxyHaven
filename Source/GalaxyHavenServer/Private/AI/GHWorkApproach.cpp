#include "AI/GHWorkApproach.h"
#include "Facility/GHFieldStation.h"
#include "Players/GHPlayerSession.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/GHRuleDefaults.h"
#include "Journey/GHJourneyService.h"
#include "Planet/GHPlanetCharacter.h"

UGHWorkApproach::UGHWorkApproach()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    PrimaryComponentTick.bAllowTickOnDedicatedServer = true;
}

bool UGHWorkApproach::Start(const FWorkTicket& Work, UGHJourney& Journey, const FGHJourneyRequest& Request)
{
    auto* Worker = Work.Worker.Get();
    auto* Owner = Cast<AController>(Journey.GetOwner());
    if (!Worker || !Work.bDispatched || !Work.Employer.Resolve(Owner)) return false;
    auto* Walk = NewObject<UGHWorkApproach>(Worker);
    Walk->Ticket = Work;
    Walk->Recipient = &Journey;
    Walk->Origin = Worker->GetActorLocation();
    Walk->RegisterComponent();
    auto* Session = Work.Session.Get();
    if (!IsValid(Walk) || !Walk->IsRegistered() || !Session || Session != Journey.BoundSession() ||
        Work.Binding != Session->BindingId() || !Journey.DeferWork(Request)) return false;
    Walk->RequestId = Request.Id;
    Owner->OnPossessedPawnChanged.AddDynamic(Walk, &ThisClass::OnEmployerChanged);
    Worker->GetCharacterMovement()->AddTickPrerequisiteComponent(Walk);
    return true;
}

void UGHWorkApproach::OnEmployerChanged(APawn* OldPawn, APawn* NewPawn)
{
    if (!RequestId || OldPawn != Ticket.Employer.Source.Get() || OldPawn == NewPawn) return;
    if (auto* Worker = Ticket.Worker.Get(); Worker && !Worker->GetController()) Worker->Destroy();
}

void UGHWorkApproach::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(GHWorkerApproach);
    Super::TickComponent(Delta, Type, Tick);
    auto* Worker = Ticket.Worker.Get();
    if (!Worker) return;
    auto* Move = Worker->GetCharacterMovement();
    if (Worker->GetController())
    {
        Move->bRunPhysicsWithNoController = false;
        DestroyComponent();
        return;
    }

    // 清障后由雇主重新发起。按原授权到期，不在途中反复申请或改换目标。
    auto* World = GetWorld();
    auto* Site = Ticket.Station.Get();
    auto* System = World->GetSubsystem<UGHWorkSubsystem>();
    Elapsed += Delta;
    if (Elapsed >= 4.f || Worker->Health() <= 0 || FGHActionEpoch(*Worker) != Ticket.WorkerEpoch || (RequestId &&
        (!Site || !Recipient.IsValid() || !System || !System->Board().IsApproaching(Ticket))))
    {
        Worker->Destroy();
        return;
    }

    // 先完成开工手势，再走回出发处。库存提交可能同步销毁工人，提交期间禁用撤销回调。
    if (!RequestId && Elapsed < GH::Defaults::AnimOperateMs / 1000.f) return;
    const FVector Goal = RequestId ? FGHWorkSlots::WorkPoint(*Site) : Origin;
    const FVector Direction = FGHWorkSlots::ApproachDelta(*Worker, Goal);
    if (!Direction.IsZero())
    {
        Worker->AddMovementInput(Direction.GetSafeNormal(), 1.f, true);
        return;
    }
    if (!Move->IsMovingOnGround()) return;
    Move->StopMovementImmediately();
    if (!RequestId)
    {
        Worker->Destroy();
        return;
    }

    const auto Id = RequestId;
    RequestId = 0;
    const auto Result = FGHProductionService::PerformWork(Ticket.JobId, *Worker);
    if (auto* Journey = Recipient.Get()) FGHJourneyService::FinishWork(*Journey, Ticket, Id, Result);
    if (Result == EGHResult::Success) Elapsed = 0.f;
    else if (IsValid(Worker) && !Worker->GetController()) Worker->Destroy();
}

void UGHWorkApproach::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Journey = Recipient.Get())
    {
        if (auto* Controller = Cast<AController>(Journey->GetOwner()))
            Controller->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnEmployerChanged);
        if (RequestId && (Reason == EEndPlayReason::Destroyed || Reason == EEndPlayReason::RemovedFromWorld))
            FGHJourneyService::FinishWork(*Journey, Ticket, RequestId, EGHResult::Stale);
    }
    Super::EndPlay(Reason);
}
