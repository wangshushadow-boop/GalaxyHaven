#include "AI/GHWorkApproach.h"
#include "Facility/GHFieldStation.h"
#include "Players/GHPlayerSession.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Settings/GHRuleDefaults.h"
#include "Planet/GHPlanetCharacter.h"

UGHWorkApproach::UGHWorkApproach()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
    PrimaryComponentTick.bAllowTickOnDedicatedServer = true;
}

UGHWorkApproach* UGHWorkApproach::Start(const FWorkTicket& Work)
{
    auto* Worker = Work.Worker.Get();
    if (!Worker || !Work.bDispatched) return nullptr;
    auto* Walk = NewObject<UGHWorkApproach>(Worker);
    Walk->Ticket = Work;
    Walk->Origin = Worker->GetActorLocation();
    Walk->RegisterComponent();
    auto* Employer = Work.Employer.Player();
    if (!IsValid(Walk) || !Walk->IsRegistered() || !Employer || !Work.Worker.IsValid() || Worker->GetController())
        return nullptr;
    Employer->GetController()->OnPossessedPawnChanged.AddDynamic(Walk, &ThisClass::OnEmployerChanged);
    Worker->GetCharacterMovement()->AddTickPrerequisiteComponent(Walk);
    return Walk;
}

bool UGHWorkApproach::Finish(AGHPlanetCharacter* Arrived)
{
    // 到站回调可以同步销毁工人。先取走委托，EndPlay 不能再发第二次中断。
    auto Complete = MoveTemp(OnFinished);
    OnFinished.Unbind();
    return Complete.IsBound() && Complete.Execute(Ticket, Arrived);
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
    auto* Move = Worker->GetCharacterMovement();
    if (Worker->GetController())
    {
        Move->bRunPhysicsWithNoController = false;
        DestroyComponent();
        return;
    }

    // 清障后由雇主重新发起。按原授权到期，不在途中反复申请或改换目标。
    auto* Board = bReturning ? nullptr : FGHWorkBoard::Find(GetWorld());
    const bool bActive = bReturning ? Worker->Health() > 0 && FGHActionEpoch(*Worker) == Ticket.WorkerEpoch :
        OnFinished.IsBound() && Board && Board->IsApproaching(Ticket);
    Elapsed += Delta;
    if (Elapsed >= 4.f || !bActive)
    {
        Worker->Destroy();
        return;
    }

    // 先完成开工手势，再走回出发处。
    if (bReturning && Elapsed < GH::Defaults::AnimOperateMs / 1000.f) return;
    const FVector Goal = bReturning ? Origin : FGHWorkSlots::WorkPoint(*Ticket.Station.Get());
    const FVector Direction = FGHWorkSlots::ApproachDelta(*Worker, Goal);
    if (!Direction.IsZero())
    {
        Worker->AddMovementInput(Direction.GetSafeNormal(), 1.f, true);
        return;
    }
    if (!Move->IsMovingOnGround()) return;
    Move->StopMovementImmediately();
    if (!bReturning)
    {
        bReturning = true;
        Elapsed = 0.f;
        if (Finish(Worker)) return;
    }
    if (IsValid(Worker) && !Worker->GetController()) Worker->Destroy();
}

void UGHWorkApproach::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Session = Ticket.Employer.Session.Get())
        if (auto* Owner = Cast<AController>(Session->GetOwner()))
            Owner->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::OnEmployerChanged);
    if (Reason == EEndPlayReason::Destroyed || Reason == EEndPlayReason::RemovedFromWorld) Finish(nullptr);
    Super::EndPlay(Reason);
}
