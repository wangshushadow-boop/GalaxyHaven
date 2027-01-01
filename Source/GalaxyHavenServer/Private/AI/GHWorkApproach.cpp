#include "AI/GHWorkApproach.h"
#include "Facility/GHFieldStation.h"
#include "Players/GHPlayerSession.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/GHRuleDefaults.h"
#include "Planet/GHPlanetCharacter.h"

UGHWorkApproach::UGHWorkApproach()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    PrimaryComponentTick.bAllowTickOnDedicatedServer = true;
}

UGHWorkApproach* UGHWorkApproach::Start(const FWorkTicket& Work, const GH::AI::FWorkRoute& Path)
{
    auto* Worker = Work.Worker.Get();
    if (!Worker || !Work.bDispatched || !Work.Station.IsValid() ||
        FGHWorkSlots::WorkPoint(*Work.Station.Get()) != Path.Goal || Worker->FindComponentByClass<UGHWorkApproach>())
        return nullptr;
    auto* Walk = NewObject<UGHWorkApproach>(Worker);
    Walk->Ticket = Work;
    Walk->Route = Path;
    Walk->RegisterComponent();
    auto* Employer = Work.Employer.Player();
    auto* Board = Work.Worker.IsValid() ? FGHWorkBoard::Find(Worker->GetWorld()) : nullptr;
    if (!IsValid(Walk) || !Walk->IsRegistered() || !Employer || !Board || !Board->IsApproaching(Work))
    {
        if (IsValid(Walk)) Walk->DestroyComponent();
        return nullptr;
    }
    Employer->GetController()->OnPossessedPawnChanged.AddDynamic(Walk, &ThisClass::OnEmployerChanged);
    Worker->GetCharacterMovement()->AddTickPrerequisiteComponent(Walk);
    return Walk;
}

bool UGHWorkApproach::Finish(AGHPlanetCharacter* Arrived)
{
    // 到站回调可以同步销毁工人。先取走委托，EndPlay 不能再发第二次中断。
    auto Complete = MoveTemp(OnFinished);
    OnFinished.Unbind();
    if (Complete.IsBound() && Complete.Execute(Ticket, Arrived)) return true;
    auto* Session = Ticket.Employer.BoundSession();
    auto* Board = Session ? FGHWorkBoard::Find(Session->GetWorld()) : nullptr;
    if (Board) Board->Revoke(*Session, Ticket.JobId);
    return false;
}

void UGHWorkApproach::OnEmployerChanged(APawn* OldPawn, APawn* NewPawn)
{
    if (!OnFinished.IsBound() || OldPawn != Ticket.Employer.Actor.Source.Get() || OldPawn == NewPawn) return;
    if (auto* Worker = Ticket.Worker.Get(); Worker && !Worker->GetController()) Worker->Destroy();
}

void UGHWorkApproach::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(GHWorkerApproach);
    Super::TickComponent(Delta, Type, Tick);
    auto* Worker = Ticket.Worker.Get();
    if (!Worker) return;
#if WITH_DEV_AUTOMATION_TESTS
    const double StartTime = ObserveStep ? FPlatformTime::Seconds() : 0.;
    const FVector Position = Worker->GetActorLocation();
    ON_SCOPE_EXIT
    {
        if (ObserveStep) ObserveStep(Route, Position, FPlatformTime::Seconds() - StartTime);
    };
#endif
    auto* Move = Worker->GetCharacterMovement();
    if (Worker->GetController())
    {
        Move->bRunPhysicsWithNoController = false;
        DestroyComponent();
        return;
    }

    // 去程由原票到期时间约束。返程不再持票，单独限制离场时间，受阻由路线提前终止。
    auto* Board = bReturning ? nullptr : FGHWorkBoard::Find(GetWorld());
    const bool bActive = bReturning ? Worker->Health() > 0 && FGHActionEpoch(*Worker) == Ticket.WorkerEpoch :
        OnFinished.IsBound() && Board && Board->IsApproaching(Ticket) &&
        FGHWorkSlots::WorkPoint(*Ticket.Station.Get()) == Route.Goal;
    if (bReturning) Elapsed += Delta;
    if (!bActive || Elapsed >= FWorkTicket::LifetimeSeconds)
    {
        Worker->Destroy();
        return;
    }

    if (Board && Move->IsMovingOnGround() && Board->ShouldYield(Ticket))
    {
        Move->StopMovementImmediately();
        return;
    }
    // 先完成开工手势，再走回出发处。
    if (bReturning && Elapsed < GH::Defaults::AnimOperateMs / 1000.f) return;
    const auto Step = Route.Advance(*Worker, Delta);
    if (Step == GH::AI::FWorkRoute::EStep::Moving) return;
    if (!bReturning && Step == GH::AI::FWorkRoute::EStep::Arrived && FGHWorkSlots::Arrived(*Ticket.Station.Get(), *Worker))
    {
        bReturning = true;
        Route.ReturnHome();
        if (Finish(Worker)) return;
    }
    if (IsValid(Worker) && !Worker->GetController()) Worker->Destroy();
}

void UGHWorkApproach::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Session = Ticket.Employer.Session.Get())
        if (auto* Owner = Cast<AController>(Session->GetOwner()))
            Owner->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnEmployerChanged);
    if (!bReturning && (Reason == EEndPlayReason::Destroyed || Reason == EEndPlayReason::RemovedFromWorld)) Finish(nullptr);
    Super::EndPlay(Reason);
}
