#include "AI/GHWorkRoute.h"
#include "AI/GHWorkSlots.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Facility/GHFieldStation.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace GH::AI
{
    // 直行优先，受阻才探两侧。每条候选均按角色胶囊和地面连续性检查整段。
    TOptional<FVector> FWorkRoute::Probe(const UWorld& World, FVector From, const AGHPlanetCharacter* Walker)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (Walker) ++Replans;
#endif
        const auto Frame = Planet::FrameFor(&World);
        const auto Delta = Frame.TangentDelta(From, Goal);
        if (!Delta) return {};
        const auto* Capsule = (Walker ? Walker : GetDefault<AGHPlanetCharacter>())->GetCapsuleComponent();
        const auto Side = Frame.UpAt(From).Cross(*Delta).GetSafeNormal() * (4. * Capsule->GetScaledCapsuleRadius());
        for (int32 Sign : {0, 1, -1})
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(GHWorkerPathProbe);
#if WITH_DEV_AUTOMATION_TESTS
            ++Probes;
#endif
            const FVector Corner = (From + Goal) * .5 + Side * Sign;
            const FVector Points[] = {Frame.ToLocal(From), Frame.ToLocal(Sign ? Corner : Goal), Frame.ToLocal(Goal)};
            const auto Path = Planet::SampleWalkablePath(World, MakeArrayView(Points, Sign ? 3 : 2), Walker);
            if (Path.IsEmpty()) continue;
            bPastTurn = false;
            Turn.Reset();
            if (Sign) Turn = Corner;
            return Path[0];
        }
        return {};
    }

    AGHPlanetCharacter* FWorkRoute::Spawn(AGHFieldStation& Station)
    {
        auto* World = Station.GetWorld();
        if (!World || World->GetNetMode() != NM_DedicatedServer || !Station.IsAreaActive() ||
            Station.ReachCm() < GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight())
            return nullptr;
        const auto Frame = Planet::FrameFor(World);
        Goal = FGHWorkSlots::WorkPoint(Station);
        for (const auto Side : {-Station.GetActorRightVector(), Station.GetActorForwardVector(), -Station.GetActorForwardVector()})
        {
            const auto Start = Probe(*World, Goal + Side * 280., nullptr);
            if (!Start) continue;
            const FVector Up = Frame.UpAt(*Start);
            const FVector Center = *Start + Up * Planet::GroundClearanceCm;
            const auto Facing = FRotationMatrix::MakeFromZX(Up, Turn.Get(Goal) - Center).Rotator();
            FActorSpawnParameters Params;
            Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
            auto* Worker = World->SpawnActor<AGHPlanetCharacter>(Center, Facing, Params);
            if (!IsValid(Worker))
            {
                if (!IsValid(&Station) || Station.IsActorBeingDestroyed()) return nullptr;
                continue;
            }
            Origin = *Start - Up * Worker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            auto* Move = Worker->GetCharacterMovement();
            Move->bRunPhysicsWithNoController = true;
            Move->SetMovementMode(MOVE_Falling);
            return Worker;
        }
        return nullptr;
    }

    FWorkRoute::EStep FWorkRoute::Advance(AGHPlanetCharacter& Worker, float Delta)
    {
        auto* Move = Worker.GetCharacterMovement();
        const bool bTurning = Turn && !bPastTurn;
        const auto Direction = FGHWorkSlots::ApproachDelta(Worker, bTurning ? *Turn : Goal);
        if (!Direction) return EStep::Blocked;
        if (Direction->IsZero())
        {
            if (!Move->IsMovingOnGround()) return EStep::Moving;
            Move->StopMovementImmediately();
            if (!bTurning) return EStep::Arrived;
            bPastTurn = true;
            BestDistance = TNumericLimits<double>::Max();
            return EStep::Moving;
        }

        // 每段行程最多重查一次，正常行走不探路。忽略自身胶囊，保留其他角色的阻挡。
        const double Distance = Direction->Size();
        if (Distance + 1. < BestDistance)
        {
            BestDistance = Distance;
            Stalled = 0.f;
        }
        else if ((Stalled += Delta) >= .4f)
        {
            Move->StopMovementImmediately();
            const auto Feet = Worker.GetActorLocation() + Move->GetGravityDirection() *
                Worker.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            if (bRetried || !Probe(*Worker.GetWorld(), Feet, &Worker)) return EStep::Blocked;
            bRetried = true;
            BestDistance = TNumericLimits<double>::Max();
            return EStep::Moving;
        }
        Worker.AddMovementInput(*Direction / Distance, 1.f, true);
        return EStep::Moving;
    }

    void FWorkRoute::ReturnHome()
    {
        Goal = Origin;
        bPastTurn = bRetried = false;
        BestDistance = TNumericLimits<double>::Max();
    }
}
