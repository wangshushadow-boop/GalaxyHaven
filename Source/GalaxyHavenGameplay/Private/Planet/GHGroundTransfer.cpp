#include "Planet/GHGroundTransfer.h"
#include "Building/GHBuildingSync.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

bool AGHPlanetCharacter::PrepareTransfer(const FBox& Area)
{
    if (!HasAuthority() || !GetController()) return false;
    if (TransferUntil <= GetWorld()->GetTimeSeconds() || !TransferArea.IsInsideOrOn(Area))
    {
        // 为移动中的同伴留一米余量。每次尝试仍按实际目标重查落点和重叠。
        TransferArea = Area.ExpandBy(100.);
        TransferUntil = GetWorld()->GetTimeSeconds() + 10.;
        bTransferReady = false;
        ClientPrepareTransfer(++TransferId, TransferArea.Min, TransferArea.Max);
    }
    const auto* Sync = GetController()->FindComponentByClass<UGHBuildingSync>();
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    return bTransferReady && Sync && Sync->Ready() && Sync->Covers(Area) && State &&
        State->Planet().IsCurrentSite(Sync->TerrainRevision(), Sync->BuildingRevision(), Area);
}

void AGHPlanetCharacter::ClientPrepareTransfer_Implementation(uint32 Id, FVector Min, FVector Max)
{
    TransferId = Id;
    TransferArea = FBox(Min, Max);
    TransferUntil = GetWorld()->GetTimeSeconds() + 10.;
    bTransferReady = false;
}

void AGHPlanetCharacter::ServerTransferReady_Implementation(uint32 Id)
{
    if (Id == TransferId && TransferUntil > GetWorld()->GetTimeSeconds()) bTransferReady = true;
}

namespace GH::Planet
{
    bool IsGroundHit(const FHitResult& Hit, FVector Up, double MinUp)
    {
        return Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) &&
            Up.Dot(Hit.ImpactNormal) >= MinUp;
    }

    bool TraceGround(const UWorld& World, FHitResult& Hit, FVector Start, FVector End,
        const FCollisionQueryParams& Query, FVector Up, double MinUp)
    {
        return World.LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query) &&
            IsGroundHit(Hit, Up, MinUp);
    }

    bool CapsuleFits(const UWorld& World, const UCapsuleComponent& Capsule, FVector Center, FQuat Rotation,
        const FCollisionQueryParams& Query)
    {
        return !World.OverlapBlockingTestByChannel(Center, Rotation, Capsule.GetCollisionObjectType(),
            Capsule.GetCollisionShape(), Query, FCollisionResponseParams(Capsule.GetCollisionResponseToChannels()));
    }

    EGroundTransfer TransferToGround(AGHPlanetCharacter& Pawn, const FTransform& Anchor, bool bIncludeCenter)
    {
        if (!Pawn.HasAuthority() || Anchor.ContainsNaN()) return EGroundTransfer::Blocked;
        auto* World = Pawn.GetWorld();
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!State) return EGroundTransfer::Waiting;
        const auto& Coordinates = State->Planet().Frame();
        const FVector Origin = Anchor.GetLocation();
        const FVector Up = Coordinates.UpAt(Origin);
        if (Up.IsNearlyZero()) return EGroundTransfer::Blocked;

        // 两圈候选共用一次查询。覆盖最远探地射线、着地后的胶囊和脚下余量。
        constexpr double OuterCm = 500.;
        const bool bRespawn = !Pawn.Health() && State->Planet().Role() == EGHPlanetRole::Resource;
        const FVector Probe = Up * (bRespawn ? PlateauProbeM * 100. : 1000.);
        const auto* Capsule = Pawn.GetCapsuleComponent();
        const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
        const double Lift = HalfHeight + GroundClearanceCm;
        auto* Scene = State->Planet().Scene();
        const FBox Area = (FBox(ForceInit) + (Origin + Probe) + (Origin - Probe)).ExpandBy(OuterCm + Lift + HalfHeight);
        const bool bAreaReady = Scene && Scene->EnsureArea(Area, 0.);
        if (Pawn.GetController() && Pawn.GetController()->GetNetConnection() &&
            (!Pawn.PrepareTransfer(Area) || !bAreaReady)) return EGroundTransfer::Waiting;

        const FCollisionQueryParams Query(SCENE_QUERY_STAT(GroundTransfer), true, &Pawn);
        for (int32 I = bIncludeCenter ? 0 : 1; I <= 16; ++I)
        {
            const FVector Side = Anchor.GetRotation().GetRightVector().RotateAngleAxis(45. * I, Up);
            const FVector Point = Origin + Side * (I == 0 ? 0. : I <= 8 ? 220. : OuterCm);
            FHitResult Hit;
            if (!TraceGround(*World, Hit, Point + Probe, Point - Probe, Query, Up, .8)) continue;
            const FVector Target = Hit.ImpactPoint + Up * Lift;
            if (!CapsuleFits(*World, *Capsule, Target, Anchor.GetRotation(), Query) ||
                !Pawn.TeleportTo(Target, Anchor.Rotator())) continue;
            auto* Move = Pawn.GetCharacterMovement();
            Move->StopMovementImmediately();
            Move->SetGravityDirection(Coordinates.GravityAt(Pawn.GetActorLocation()));
            Move->bForceNextFloorCheck = true;
            Pawn.ForceNetUpdate();
            return EGroundTransfer::Moved;
        }
        return bAreaReady ? EGroundTransfer::Blocked : EGroundTransfer::Waiting;
    }
}
