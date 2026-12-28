#include "Planet/GHGroundTransfer.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    EGroundTransfer TransferToGround(AGHPlanetCharacter& Pawn, const FTransform& Anchor, bool bIncludeCenter)
    {
        if (!Pawn.HasAuthority() || Anchor.ContainsNaN()) return EGroundTransfer::Blocked;
        auto* World = Pawn.GetWorld();
        const FVector Origin = Anchor.GetLocation();
        const FVector Up = (Origin - HomeCenter).GetSafeNormal();
        if (Up.IsNearlyZero()) return EGroundTransfer::Blocked;

        // 两圈候选共用一次查询。覆盖最远探地射线、着地后的胶囊和脚下余量。
        constexpr double OuterCm = 500.;
        const FVector Probe = Up * 1000.;
        const auto* Capsule = Pawn.GetCapsuleComponent();
        const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
        const double Lift = HalfHeight + 12.;
        const auto* State = World->GetGameState<AGHGalaxyGameState>();
        auto* Scene = State ? State->Home().Scene() : nullptr;
        // 训练场等已安装的 HomeSurface 不依赖星球区块。先请求目的地区块，再检查当前碰撞。
        const bool bAreaReady = Scene && Scene->IsReady() &&
            Scene->EnsureMovement(Origin + Probe, Origin - Probe, OuterCm + Lift + HalfHeight);

        const FCollisionQueryParams Query(SCENE_QUERY_STAT(GroundTransfer), true, &Pawn);
        for (int32 I = bIncludeCenter ? 0 : 1; I <= 16; ++I)
        {
            const FVector Side = Anchor.GetRotation().GetRightVector().RotateAngleAxis(45. * I, Up);
            const FVector Point = Origin + Side * (I == 0 ? 0. : I <= 8 ? 220. : OuterCm);
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit, Point + Probe, Point - Probe, ECC_Visibility, Query) ||
                !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) ||
                Up.Dot(Hit.ImpactNormal) < .8) continue;
            const FVector Target = Hit.ImpactPoint + Up * Lift;
            if (World->OverlapBlockingTestByChannel(Target, Anchor.GetRotation(), Capsule->GetCollisionObjectType(),
                Capsule->GetCollisionShape(), Query, FCollisionResponseParams(Capsule->GetCollisionResponseToChannels())) ||
                !Pawn.TeleportTo(Target, Anchor.Rotator())) continue;
            auto* Move = Pawn.GetCharacterMovement();
            Move->StopMovementImmediately();
            Move->SetGravityDirection((HomeCenter - Pawn.GetActorLocation()).GetSafeNormal());
            Move->bForceNextFloorCheck = true;
            Pawn.ForceNetUpdate();
            return EGroundTransfer::Moved;
        }
        return bAreaReady ? EGroundTransfer::Blocked : EGroundTransfer::Waiting;
    }
}
